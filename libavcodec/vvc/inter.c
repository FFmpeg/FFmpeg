/*
 * VVC inter prediction
 *
 * Copyright (C) 2022 Nuo Mi
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */
#include "libavutil/frame.h"
#include "libavutil/intreadwrite.h"

#include "data.h"
#include "inter.h"
#include "mvs.h"
#include "refs.h"

// +1 is enough, + 32 for asm alignment
#define PROF_TEMP_OFFSET (MAX_PB_SIZE + 32)
static const int bcw_w_lut[] = {4, 5, 3, 10, -2};

#define HIGHBD_MULTIPLIER(bd) (((bd) + 2) >> 3)

static void subpic_get_rect(VVCRect *r, const VVCFrame *src_frame, const int subpic_idx, const int is_chroma)
{
    const VVCSPS *sps = src_frame->sps;
    const VVCPPS *pps = src_frame->pps;
    const int hs      = sps->hshift[is_chroma];
    const int vs      = sps->vshift[is_chroma];

    r->l = pps->subpic_x[subpic_idx] >> hs;
    r->t = pps->subpic_y[subpic_idx] >> vs;
    r->r = r->l + (pps->subpic_width[subpic_idx]  >> hs);
    r->b = r->t + (pps->subpic_height[subpic_idx] >> vs);
}

// clip to subblock and subpicture process in 8.5.6.3.2 Luma sample interpolation filtering process
static void clip_to_subpic(int *x_off, int *y_off, int *pic_width, int *pic_height, const VVCRect *subpic, const VVCRect *sb, const int dmvr_clip)
{
    const int l = dmvr_clip ? FFMIN(FFMAX(subpic->l, sb->l), subpic->r - 1) : subpic->l;
    const int t = dmvr_clip ? FFMIN(FFMAX(subpic->t, sb->t), subpic->b - 1) : subpic->t;
    const int r = dmvr_clip ? FFMAX(FFMIN(subpic->r, sb->r), subpic->l + 1) : subpic->r;
    const int b = dmvr_clip ? FFMAX(FFMIN(subpic->b, sb->b), subpic->t + 1) : subpic->b;

    *x_off -= l;
    *y_off -= t;
    *pic_width  = r - l;
    *pic_height = b - t;
}

static av_always_inline ptrdiff_t emulated_edge_stride(int width, int pixel_shift)
{
    return FFMIN(PADDED_EDGE_STRIDE(width), EDGE_EMU_BUFFER_STRIDE) << pixel_shift;
}

static av_noinline void emulated_edge_pad(const VVCLocalContext *lc, uint8_t *dst,
    const uint8_t **src, ptrdiff_t *src_stride, int x, int y,
    int block_w, int block_h, int before, int after, int width, int height)
{
    const VVCFrameContext *fc = lc->fc;
    const int ps              = fc->ps.sps->pixel_shift;
    const int extra           = before + after;
    const int w               = block_w + extra;
    const ptrdiff_t stride    = emulated_edge_stride(w, ps);
    const int offset          = before * *src_stride + (before << ps);
    const int buf_offset      = before * stride + (before << ps);

    fc->vdsp.emulated_edge_mc(dst, *src - offset, stride, *src_stride,
        w, block_h + extra, x - before, y - before, width, height);

    *src = dst + buf_offset;
    *src_stride = stride;
}

static av_always_inline void emulated_edge_no_wrap(const VVCLocalContext *lc, uint8_t *dst,
    const uint8_t **src, ptrdiff_t *src_stride,
    int x_off, int y_off, int block_w, int block_h, int extra_before, int extra_after,
    const VVCRect *subpic, const VVCRect *sb, int dmvr_clip)
{
    const int ps = lc->fc->ps.sps->pixel_shift;
    int pic_width, pic_height;

    *src += y_off * *src_stride + x_off * (1 << ps);
    clip_to_subpic(&x_off, &y_off, &pic_width, &pic_height, subpic, sb, dmvr_clip);
    if (dmvr_clip || x_off < extra_before || y_off < extra_before ||
        x_off >= pic_width - block_w - extra_after ||
        y_off >= pic_height - block_h - extra_after)
        emulated_edge_pad(lc, dst, src, src_stride, x_off, y_off, block_w, block_h,
            extra_before, extra_after, pic_width, pic_height);
}

static void emulated_half(const VVCLocalContext *lc, uint8_t *dst, const ptrdiff_t dst_stride,
    const uint8_t *src, const ptrdiff_t src_stride, const int ps,
    int x_off, int y_off, const int block_w, const int block_h,
    const VVCRect *subpic,const VVCRect *half_sb, const int dmvr_clip)
{
    const VVCFrameContext *fc = lc->fc;
    int pic_width, pic_height;

    src += y_off * src_stride + x_off * (1 << ps);

    clip_to_subpic(&x_off, &y_off, &pic_width, &pic_height, subpic, half_sb, dmvr_clip);

    fc->vdsp.emulated_edge_mc(dst, src, dst_stride, src_stride,
        block_w, block_h, x_off, y_off, pic_width, pic_height);
}

static void sb_set_lr(VVCRect *sb, const int l, const int r)
{
    sb->l = l;
    sb->r = r;
}

static void sb_wrap(VVCRect *sb, const int wrap)
{
    sb_set_lr(sb, sb->l + wrap, sb->r + wrap);
}

static void emulated_edge_full(const VVCLocalContext *lc, uint8_t *dst,
    const uint8_t **src, ptrdiff_t *src_stride, const VVCFrame *src_frame,
    int x_sb, int y_sb, int x_off, int y_off, int block_w, int block_h, const int wrap_enabled,
    const int is_chroma, const int extra_before, const int extra_after)
{
    const VVCSPS *sps          = src_frame->sps;
    const VVCPPS *pps          = src_frame->pps;
    const int ps               = sps->pixel_shift;
    const int subpic_idx       = lc->sc->sh.r->curr_subpic_idx;
    const int extra            = extra_before + extra_after;
    const int dmvr_clip        = x_sb != x_off || y_sb != y_off;
    const int dmvr_left        = FFMAX(x_off, x_sb) - extra_before;
    const int dmvr_right       = FFMIN(x_off, x_sb) + block_w + extra_after;
    const int left             = x_off - extra_before;
    const int top              = y_off - extra_before;
    const int pic_width        = pps->width >> sps->hshift[is_chroma];
    const int wrap             = pps->ref_wraparound_offset << (sps->min_cb_log2_size_y - sps->hshift[is_chroma]);
    const ptrdiff_t dst_stride = emulated_edge_stride(block_w + extra, ps);
    VVCRect sb                 = { x_sb - extra_before, y_sb - extra_before, x_sb + block_w + extra_after, y_sb + block_h + extra_after };
    VVCRect subpic;

    subpic_get_rect(&subpic, src_frame, subpic_idx, is_chroma);

    if (!wrap_enabled || (dmvr_left >= 0 && dmvr_right <= pic_width)) {
        emulated_edge_no_wrap(lc, dst, src, src_stride,
            x_off, y_off, block_w, block_h, extra_before, extra_after, &subpic, &sb, dmvr_clip);
        return;
    }
    if (dmvr_right <= 0) {
        sb_wrap(&sb, wrap);
        emulated_edge_no_wrap(lc, dst, src, src_stride,
            x_off + wrap, y_off, block_w, block_h, extra_before, extra_after, &subpic, &sb, dmvr_clip);
        return;
    }
    if (dmvr_left >= pic_width) {
        sb_wrap(&sb, -wrap);
        emulated_edge_no_wrap(lc, dst, src, src_stride,
            x_off - wrap, y_off, block_w, block_h, extra_before, extra_after, &subpic, &sb, dmvr_clip);
        return;
    }

    block_w += extra;
    block_h += extra;

    // half block are wrapped
    if (dmvr_left < 0 ) {
        const int w     = -left;
        VVCRect half_sb = { sb.l + wrap, sb.t, 0 + wrap, sb.b };
        emulated_half(lc, dst, dst_stride, *src, *src_stride, ps,
            left + wrap, top, w, block_h, &subpic, &half_sb, dmvr_clip);

        sb_set_lr(&half_sb, 0, sb.r);
        emulated_half(lc, dst +  (w << ps), dst_stride, *src, *src_stride, ps,
            0, top, block_w - w, block_h, &subpic, &half_sb, dmvr_clip);
    } else {
        const int w     = pic_width - left;
        VVCRect half_sb = { sb.l, sb.t, pic_width, sb.b };
        emulated_half(lc, dst, dst_stride, *src, *src_stride, ps,
            left, top, w, block_h, &subpic, &half_sb, dmvr_clip);

        sb_set_lr(&half_sb, pic_width - wrap, sb.r - wrap);
        emulated_half(lc, dst +  (w << ps), dst_stride, *src, *src_stride, ps,
            pic_width - wrap , top, block_w - w, block_h, &subpic, &half_sb, dmvr_clip);
    }

    *src = dst + extra_before * dst_stride + (extra_before << ps);
    *src_stride = dst_stride;
}

static av_always_inline void emulated_edge(const VVCLocalContext *lc, uint8_t *dst,
    const uint8_t **src, ptrdiff_t *src_stride, const VVCFrame *src_frame,
    int x_sb, int y_sb, int x_off, int y_off,
    int block_w, int block_h, int wrap_enabled, int is_chroma,
    int extra_before, int extra_after)
{
    if (wrap_enabled || x_sb != x_off || y_sb != y_off) {
        emulated_edge_full(lc, dst, src, src_stride, src_frame,
            x_sb, y_sb, x_off, y_off, block_w, block_h, wrap_enabled,
            is_chroma, extra_before, extra_after);
    } else {
        VVCRect subpic;
        subpic_get_rect(&subpic, src_frame, lc->sc->sh.r->curr_subpic_idx, is_chroma);
        emulated_edge_no_wrap(lc, dst, src, src_stride, x_off, y_off, block_w, block_h,
            extra_before, extra_after, &subpic, NULL, 0);
    }
}

#define MC_EMULATED_EDGE(dst, src, src_stride, x_off, y_off)                                                                    \
    emulated_edge(lc, dst, src, src_stride, ref, x_off, y_off, x_off, y_off, block_w, block_h, wrap_enabled, is_chroma,         \
        is_chroma ? CHROMA_EXTRA_BEFORE : LUMA_EXTRA_BEFORE, is_chroma ? CHROMA_EXTRA_AFTER : LUMA_EXTRA_AFTER)

#define MC_EMULATED_EDGE_DMVR(dst, src, src_stride, x_sb, y_sb, x_off, y_off)                                                   \
    emulated_edge(lc, dst, src, src_stride, ref, x_sb, y_sb, x_off, y_off, block_w, block_h, wrap_enabled, is_chroma,           \
        is_chroma ? CHROMA_EXTRA_BEFORE : LUMA_EXTRA_BEFORE, is_chroma ? CHROMA_EXTRA_AFTER : LUMA_EXTRA_AFTER)

#define MC_EMULATED_EDGE_BILINEAR(dst, src, src_stride, x_off, y_off)                                                           \
    emulated_edge(lc, dst, src, src_stride, ref, x_off, y_off, x_off, y_off, pred_w, pred_h, wrap_enabled, 0,                   \
        BILINEAR_EXTRA_BEFORE, BILINEAR_EXTRA_AFTER)

static av_always_inline const uint8_t *affine_src(VVCLocalContext *lc,
    const VVCFrame *ref, const VVCRect *bounds, const uint8_t *src, ptrdiff_t *stride,
    int x, int y, int w, int h, int is_chroma)
{
    const VVCFrameContext *fc = lc->fc;
    const int wrap_enabled    = fc->ps.pps->r->pps_ref_wraparound_enabled_flag;

    if (!wrap_enabled && x >= bounds->l && y >= bounds->t && x < bounds->r && y < bounds->b)
        return src + y * *stride + x * (1 << fc->ps.sps->pixel_shift);

    emulated_edge_full(lc, lc->pred.edge_emu_buffer, &src, stride, ref,
        x, y, x, y, w, h, wrap_enabled, is_chroma,
        is_chroma ? CHROMA_EXTRA_BEFORE : LUMA_EXTRA_BEFORE,
        is_chroma ? CHROMA_EXTRA_AFTER  : LUMA_EXTRA_AFTER);

    return src;
}

// part of 8.5.6.6 Weighted sample prediction process
static int derive_weight_uni(int *denom, int *wx, int *ox,
    const VVCLocalContext *lc, const MvField *mvf, const int c_idx)
{
    const VVCFrameContext *fc = lc->fc;
    const VVCPPS *pps         = fc->ps.pps;
    const VVCSH *sh           = &lc->sc->sh;
    const int weight_flag     = (IS_P(sh->r) && pps->r->pps_weighted_pred_flag) ||
                                  (IS_B(sh->r) && pps->r->pps_weighted_bipred_flag);
    if (weight_flag) {
        const int lx             = mvf->pred_flag - PF_L0;
        const PredWeightTable *w = pps->r->pps_wp_info_in_ph_flag ? &fc->ps.ph.pwt : &sh->pwt;

        *denom = w->log2_denom[c_idx > 0];
        *wx = w->weight[lx][c_idx][mvf->ref_idx[lx]];
        *ox = w->offset[lx][c_idx][mvf->ref_idx[lx]];
    }
    return weight_flag;
}

// part of 8.5.6.6 Weighted sample prediction process
static int derive_weight_bi(int *denom, int *w0, int *w1, int *o,
    const VVCLocalContext *lc, const MvField *mvf, const int c_idx, const int dmvr_flag)
{
    const VVCFrameContext *fc = lc->fc;
    const VVCPPS *pps         = fc->ps.pps;
    const VVCSH *sh           = &lc->sc->sh;
    const int bcw_idx         = mvf->bcw_idx;
    av_assert2(IS_B(sh->r));
    const int weight_flag     = pps->r->pps_weighted_bipred_flag && !dmvr_flag;
    if ((!weight_flag && !bcw_idx) || (bcw_idx && lc->cu->ciip_flag))
        return 0;

    if (bcw_idx) {
        *denom = 2;
        *w1    = bcw_w_lut[bcw_idx];
        *w0    = 8 - *w1;
        *o     = 0;
    } else {
        const PredWeightTable *w = pps->r->pps_wp_info_in_ph_flag ? &fc->ps.ph.pwt : &sh->pwt;

        *denom = w->log2_denom[c_idx > 0];
        *w0    = w->weight[L0][c_idx][mvf->ref_idx[L0]];
        *w1    = w->weight[L1][c_idx][mvf->ref_idx[L1]];
        *o     = w->offset[L0][c_idx][mvf->ref_idx[L0]]
            + w->offset[L1][c_idx][mvf->ref_idx[L1]];
    }
    return 1;
}

static av_always_inline void affine_average(const VVCInterDSPContext *p, uint8_t *dst, ptrdiff_t dst_stride,
    int16_t *const tmp[2], int w, int h, int weighted, int denom, int w0, int w1, int offset)
{
    if (weighted)
        p->w_avg(dst, dst_stride, tmp[L0], tmp[L1], w, h, denom, w0, w1, offset);
    else
        p->avg(dst, dst_stride, tmp[L0], tmp[L1], w, h);
}

static void apply_averaging(uint8_t *dst, const ptrdiff_t dst_stride,
                            const int16_t *src0, const int16_t *src1, int width, int height,
                            const VVCLocalContext *lc, const MvField *mvf, const int c_idx, const int dmvr_flag)
{
    const VVCInterDSPContext *inter = &lc->fc->vvcdsp.inter;
    int denom, w0, w1, o;

    if (derive_weight_bi(&denom, &w0, &w1, &o, lc, mvf, c_idx, dmvr_flag))
        inter->w_avg(dst, dst_stride, src0, src1, width, height, denom, w0, w1, o);
    else
        inter->avg(dst, dst_stride, src0, src1, width, height);
}

#define INTER_FILTER(t, frac)  (is_chroma ? ff_vvc_inter_chroma_filters[t][frac] : ff_vvc_inter_luma_filters[t][frac])

static void mc(VVCLocalContext *lc, int16_t *dst, const VVCFrame *ref, const Mv *mv,
    int x_off, int y_off, const int block_w, const int block_h, const int c_idx)
{
    const VVCFrameContext *fc = lc->fc;
    const PredictionUnit *pu  = &lc->cu->pu;
    const uint8_t *src        = ref->frame->data[c_idx];
    ptrdiff_t src_stride      = ref->frame->linesize[c_idx];
    const int is_chroma       = !!c_idx;
    const int hs              = fc->ps.sps->hshift[c_idx];
    const int vs              = fc->ps.sps->vshift[c_idx];
    const int idx             = av_log2(block_w) - 1;
    const intptr_t mx         = av_zero_extend(mv->x, 4 + hs) << (is_chroma - hs);
    const intptr_t my         = av_zero_extend(mv->y, 4 + vs) << (is_chroma - vs);
    const int hpel_if_idx     = (is_chroma || pu->merge_gpm_flag) ? 0 : pu->mi.hpel_if_idx;
    const int8_t *hf          = INTER_FILTER(hpel_if_idx, mx);
    const int8_t *vf          = INTER_FILTER(hpel_if_idx, my);
    const int wrap_enabled    = fc->ps.pps->r->pps_ref_wraparound_enabled_flag;

    x_off += mv->x >> (4 + hs);
    y_off += mv->y >> (4 + vs);

    MC_EMULATED_EDGE(lc->pred.edge_emu_buffer, &src, &src_stride, x_off, y_off);
    fc->vvcdsp.inter.put[is_chroma][idx][!!my][!!mx](dst, src, src_stride, block_h, hf, vf, block_w);
}

static void mc_uni(VVCLocalContext *lc, uint8_t *dst, const ptrdiff_t dst_stride,
    const VVCFrame *ref, const MvField *mvf, int x_off, int y_off, const int block_w, const int block_h,
    const int c_idx)
{
    const VVCFrameContext *fc = lc->fc;
    const PredictionUnit *pu  = &lc->cu->pu;
    const uint8_t *src        = ref->frame->data[c_idx];
    ptrdiff_t src_stride      = ref->frame->linesize[c_idx];
    const int lx              = mvf->pred_flag - PF_L0;
    const int hs              = fc->ps.sps->hshift[c_idx];
    const int vs              = fc->ps.sps->vshift[c_idx];
    const int idx             = av_log2(block_w) - 1;
    const Mv *mv              = &mvf->mv[lx];
    const int is_chroma       = !!c_idx;
    const intptr_t mx         = av_zero_extend(mv->x, 4 + hs) << (is_chroma - hs);
    const intptr_t my         = av_zero_extend(mv->y, 4 + vs) << (is_chroma - vs);
    const int hpel_if_idx     = is_chroma ? 0 : pu->mi.hpel_if_idx;
    const int8_t *hf          = INTER_FILTER(hpel_if_idx, mx);
    const int8_t *vf          = INTER_FILTER(hpel_if_idx, my);
    const int wrap_enabled    = fc->ps.pps->r->pps_ref_wraparound_enabled_flag;
    int denom, wx, ox;

    x_off += mv->x >> (4 + hs);
    y_off += mv->y >> (4 + vs);

    MC_EMULATED_EDGE(lc->pred.edge_emu_buffer, &src, &src_stride, x_off, y_off);
    if (derive_weight_uni(&denom, &wx, &ox, lc, mvf, c_idx)) {
        fc->vvcdsp.inter.put_uni_w[is_chroma][idx][!!my][!!mx](dst, dst_stride, src, src_stride,
            block_h, denom, wx, ox, hf, vf, block_w);
    } else {
        fc->vvcdsp.inter.put_uni[is_chroma][idx][!!my][!!mx](dst, dst_stride, src, src_stride,
            block_h, hf, vf, block_w);
    }
}

static void mc_bi(VVCLocalContext *lc, uint8_t *dst, const ptrdiff_t dst_stride,
    const VVCFrame *ref0, const VVCFrame *ref1, const MvField *mvf, const MvField *orig_mv,
    const int x_off, const int y_off, const int block_w, const int block_h, const int c_idx,
    const int sb_bdof_flag)
{
    const VVCFrameContext *fc = lc->fc;
    const PredictionUnit *pu  = &lc->cu->pu;
    const int hs              = fc->ps.sps->hshift[c_idx];
    const int vs              = fc->ps.sps->vshift[c_idx];
    const int idx             = av_log2(block_w) - 1;
    const int mult            = HIGHBD_MULTIPLIER(fc->ps.sps->bit_depth);
    const VVCFrame *refs[]    = { ref0, ref1 };
    int16_t *tmp[]            = { lc->pred.tmp + sb_bdof_flag * PROF_TEMP_OFFSET * mult, lc->pred.tmp1 + sb_bdof_flag * PROF_TEMP_OFFSET * mult };
    const int is_chroma       = !!c_idx;
    const int hpel_if_idx     = is_chroma ? 0 : pu->mi.hpel_if_idx;

    for (int i = L0; i <= L1; i++) {
        const Mv *mv           = mvf->mv + i;
        const int mx           = av_zero_extend(mv->x, 4 + hs) << (is_chroma - hs);
        const int my           = av_zero_extend(mv->y, 4 + vs) << (is_chroma - vs);
        const int ox           = x_off + (mv->x >> (4 + hs));
        const int oy           = y_off + (mv->y >> (4 + vs));
        const VVCFrame *ref    = refs[i];
        ptrdiff_t src_stride   = ref->frame->linesize[c_idx];
        const uint8_t *src     = ref->frame->data[c_idx];
        const int8_t *hf       = INTER_FILTER(hpel_if_idx, mx);
        const int8_t *vf       = INTER_FILTER(hpel_if_idx, my);
        const int wrap_enabled = fc->ps.pps->r->pps_ref_wraparound_enabled_flag;

        if (pu->dmvr_flag) {
            const int x_sb = x_off + (orig_mv->mv[i].x >> (4 + hs));
            const int y_sb = y_off + (orig_mv->mv[i].y >> (4 + vs));

            MC_EMULATED_EDGE_DMVR(lc->pred.edge_emu_buffer,  &src, &src_stride, x_sb, y_sb, ox, oy);
        } else {
            MC_EMULATED_EDGE(lc->pred.edge_emu_buffer, &src, &src_stride, ox, oy);
        }
        fc->vvcdsp.inter.put[is_chroma][idx][!!my][!!mx](tmp[i],  src, src_stride, block_h, hf, vf, block_w);
        if (sb_bdof_flag)
            fc->vvcdsp.inter.bdof_fetch_samples(tmp[i], src, src_stride, mx, my, block_w, block_h);
    }
    if (sb_bdof_flag)
        fc->vvcdsp.inter.apply_bdof(dst, dst_stride, tmp[L0], tmp[L1], block_w, block_h);
    else
        apply_averaging(dst, dst_stride, tmp[L0], tmp[L1], block_w, block_h,
                        lc, mvf, c_idx, pu->dmvr_flag);
}

static const int8_t* inter_filter_scaled(const int scale, const int is_chroma, const int is_affine)
{
#define SCALE_THRESHOLD_1 20480
#define SCALE_THRESHOLD_2 28672

    const int i = (scale > SCALE_THRESHOLD_2) + (scale > SCALE_THRESHOLD_1);

    if (!is_chroma) {
        if (!is_affine)
            return &ff_vvc_inter_luma_filters[i + !!i][0][0];   //hpel 1 is not needed for scaled
        return &ff_vvc_inter_luma_filters[VVC_INTER_LUMA_FILTER_TYPE_AFFINE + i][0][0];
    }

    return &ff_vvc_inter_chroma_filters[i][0][0];
}
#define INTER_FILTER_SCALED(scale) inter_filter_scaled(scale, is_chroma, is_affine)

#define SCALED_CHROMA_ADDIN(scale, collocated_flag) (is_chroma ? (collocated_flag ? 0 : 8 * (scale - (1 << 14))) : 0)
// Window offsets are in luma samples; block positions are in component samples.
#define SCALED_REF_SB(off, scaling_off, ref_mv, scale, add, shift) (((((int64_t)(off) << (4 + shift)) - (scaling_off) * (1 << 4)) + ref_mv) * scale + add)
#define SCALED_REF(ref_sb, offset, shift) (FFSIGN(ref_sb) * ((FFABS(ref_sb) + (128 << shift)) >> (8 + shift)) + (offset * (1 << (10 - shift))) + (32 >> is_chroma))
#define SCALED_STEP(scale) ((scale + 8) >> 4)

static void scaled_ref_y_and_step(const VVCLocalContext *lc, const VVCRefPic *refp, const Mv *mv, const int y_off, const int c_idx,
    int64_t *y, int *dy)
{
    const VVCFrameContext *fc = lc->fc;
    const VVCSPS *sps         = fc->ps.sps;
    const int is_chroma       = !!c_idx;
    const int vs              = sps->vshift[c_idx];
    const int top_offset      = fc->ref->scaling_win.top_offset;
    const int addy            = SCALED_CHROMA_ADDIN(refp->scale[1], sps->r->sps_chroma_vertical_collocated_flag);
    const int64_t refy_sb     = SCALED_REF_SB(y_off, top_offset, mv->y, refp->scale[1], addy, vs);

    *y  = SCALED_REF(refy_sb, refp->ref->scaling_win.top_offset, vs);
    *dy = SCALED_STEP(refp->scale[1]);
}

static void scaled_ref_pos_and_step(const VVCLocalContext *lc, const VVCRefPic *refp, const Mv *mv, const int x_off, const int y_off, const int c_idx,
    int *x, int *y, int *dx, int *dy)
{
    const VVCFrameContext *fc = lc->fc;
    const VVCSPS *sps         = fc->ps.sps;
    const int is_chroma       = !!c_idx;
    const int hs              = sps->hshift[c_idx];
    const int left_offset     = fc->ref->scaling_win.left_offset;
    const int addx            = SCALED_CHROMA_ADDIN(refp->scale[0], sps->r->sps_chroma_horizontal_collocated_flag);
    const int64_t refx_sb     = SCALED_REF_SB(x_off, left_offset, mv->x, refp->scale[0], addx, hs);
    int64_t ref_y;

    *x  = SCALED_REF(refx_sb, refp->ref->scaling_win.left_offset, hs);
    *dx = SCALED_STEP(refp->scale[0]);
    scaled_ref_y_and_step(lc, refp, mv, y_off, c_idx, &ref_y, dy);
    *y  = ref_y;
}

static int64_t scaled_ref_end(const int64_t pos, const int size, const int step)
{
    const int64_t end  = SCALED_INT(pos + (int64_t)size * step);
    const int64_t last = SCALED_INT(pos + (int64_t)(size - 1) * step);
    return end + (end == last);
}

int64_t ff_vvc_scaled_ref_y_end(const VVCLocalContext *lc, const VVCRefPic *refp,
                                const Mv *mv, const int y0, const int height, const int c_idx)
{
    const VVCSPS *sps = lc->fc->ps.sps;
    const int vs      = sps->vshift[c_idx];
    int64_t y;
    int dy;

    scaled_ref_y_and_step(lc, refp, mv, y0 >> vs, c_idx, &y, &dy);
    return scaled_ref_end(y, height >> vs, dy) * (1 << vs);
}

static void emulated_edge_scaled(VVCLocalContext *lc, const uint8_t **src, ptrdiff_t *src_stride, int *src_height,
    const VVCFrame *ref, const int x, const int y, const int dx, const int dy, const int w, const int h, const int is_chroma)
{
    const int x_off         = SCALED_INT(x);
    const int y_off         = SCALED_INT(y);
    const int block_w       = scaled_ref_end(x, w, dx) - x_off;
    const int block_h       = *src_height = scaled_ref_end(y, h, dy) - y_off;
    const int wrap_enabled  = 0;

    MC_EMULATED_EDGE(lc->pred.edge_emu_buffer, src, src_stride, x_off, y_off);
}

static void mc_scaled(VVCLocalContext *lc, int16_t *dst, const VVCRefPic *refp, const Mv *mv,
    int x_off, int y_off, const int block_w, const int block_h, const int c_idx)
{
    const VVCFrameContext *fc = lc->fc;
    const PredictionUnit *pu  = &lc->cu->pu;
    const uint8_t *src        = refp->ref->frame->data[c_idx];
    ptrdiff_t src_stride      = refp->ref->frame->linesize[c_idx];
    const int is_affine       = pu->inter_affine_flag;
    const int is_chroma       = !!c_idx;
    const int idx             = av_log2(block_w) - 1;
    const int8_t *hf          = INTER_FILTER_SCALED(refp->scale[0]);
    const int8_t *vf          = INTER_FILTER_SCALED(refp->scale[1]);
    int x, y, dx, dy, src_height;

    scaled_ref_pos_and_step(lc, refp, mv, x_off, y_off, c_idx, &x, &y, &dx, &dy);
    emulated_edge_scaled(lc, &src, &src_stride, &src_height, refp->ref, x, y, dx, dy, block_w, block_h, is_chroma);
    fc->vvcdsp.inter.put_scaled[is_chroma][idx](dst, src, src_stride, src_height, x, y, dx, dy, block_h, hf, vf,
        block_w, lc->pred.scaled_tmp);
}

static void mc_uni_scaled(VVCLocalContext *lc, uint8_t *dst, const ptrdiff_t dst_stride, const VVCRefPic *refp,
    const MvField *mvf, const int x_off, const int y_off, const int block_w, const int block_h, const int c_idx)
{
    const VVCFrameContext *fc = lc->fc;
    const PredictionUnit *pu  = &lc->cu->pu;
    const uint8_t *src        = refp->ref->frame->data[c_idx];
    ptrdiff_t src_stride      = refp->ref->frame->linesize[c_idx];
    const int lx              = mvf->pred_flag - PF_L0;
    const Mv *mv              = &mvf->mv[lx];
    const int is_affine       = pu->inter_affine_flag;
    const int is_chroma       = !!c_idx;
    const int idx             = av_log2(block_w) - 1;
    const int8_t *hf          = INTER_FILTER_SCALED(refp->scale[0]);
    const int8_t *vf          = INTER_FILTER_SCALED(refp->scale[1]);
    int denom, wx, ox, x, y, dx, dy, src_height;

    scaled_ref_pos_and_step(lc, refp, mv, x_off, y_off, c_idx, &x, &y, &dx, &dy);
    emulated_edge_scaled(lc, &src, &src_stride, &src_height, refp->ref, x, y, dx, dy, block_w, block_h, is_chroma);

    if (derive_weight_uni(&denom, &wx, &ox, lc, mvf, c_idx)) {
        fc->vvcdsp.inter.put_uni_w_scaled[is_chroma][idx](dst, dst_stride, src, src_stride, src_height,
            x, y, dx, dy, block_h, denom, wx, ox, hf, vf, block_w, lc->pred.scaled_tmp);
    } else {
        fc->vvcdsp.inter.put_uni_scaled[is_chroma][idx](dst, dst_stride, src, src_stride, src_height,
            x, y, dx, dy, block_h, hf, vf, block_w, lc->pred.scaled_tmp);
    }
}

static av_always_inline void luma_prof_fetch(const VVCInterDSPContext *p, int16_t *tmp,
    const uint8_t *src, ptrdiff_t stride, const int8_t *hf, const int8_t *vf,
    int idx, int mx, int my)
{
    p->put[LUMA][idx][!!my][!!mx](tmp, src, stride, AFFINE_MIN_BLOCK_SIZE, hf, vf, AFFINE_MIN_BLOCK_SIZE);
    p->fetch_samples(tmp, src, stride, mx, my);
}

static void mc_bi_scaled(VVCLocalContext *lc, uint8_t *dst, const ptrdiff_t dst_stride,
   const VVCRefPic *refp0, const VVCRefPic *refp1, const MvField *mvf,
   const int x_off, const int y_off, const int block_w, const int block_h, const int c_idx)
{
    const VVCRefPic *refps[]  = { refp0, refp1 };
    int16_t *tmp[]            = { lc->pred.tmp, lc->pred.tmp1 };

    for (int i = L0; i <= L1; i++) {
        const Mv *mv          = mvf->mv + i;
        const VVCRefPic *refp = refps[i];

        if (refp->is_scaled)
            mc_scaled(lc, tmp[i], refp, mv, x_off, y_off, block_w, block_h, c_idx);
        else
            mc(lc, tmp[i], refp->ref, mv, x_off, y_off, block_w, block_h, c_idx);
    }
    apply_averaging(dst, dst_stride, tmp[L0], tmp[L1], block_w, block_h,
                    lc, mvf, c_idx, lc->cu->pu.dmvr_flag);
}

static av_always_inline void luma_prof_uni(VVCLocalContext *lc, uint8_t *dst, ptrdiff_t dst_stride,
    int16_t *prof_tmp, const VVCFrame *ref, const Mv *mv, const VVCRect *bounds,
    const uint8_t *src, ptrdiff_t stride, int x, int y, int w, int h, int idx, int lx,
    int weighted, int denom, int weight, int offset)
{
    const VVCInterDSPContext *p = &lc->fc->vvcdsp.inter;
    const PredictionUnit *pu    = &lc->cu->pu;
    const int mx                = mv->x & 0xf;
    const int my                = mv->y & 0xf;
    const int8_t *hf            = ff_vvc_inter_luma_filters[VVC_INTER_LUMA_FILTER_TYPE_AFFINE][mx];
    const int8_t *vf            = ff_vvc_inter_luma_filters[VVC_INTER_LUMA_FILTER_TYPE_AFFINE][my];

    src = affine_src(lc, ref, bounds, src, &stride, x + (mv->x >> 4), y + (mv->y >> 4), w, h, 0);
    if (pu->cb_prof_flag[lx]) {
        luma_prof_fetch(p, prof_tmp, src, stride, hf, vf, idx, mx, my);
        if (weighted)
            p->apply_prof_uni_w(dst, dst_stride, prof_tmp, pu->diff_mv_x[lx], pu->diff_mv_y[lx],
                denom, weight, offset);
        else
            p->apply_prof_uni(dst, dst_stride, prof_tmp, pu->diff_mv_x[lx], pu->diff_mv_y[lx]);
    } else if (weighted) {
        p->put_uni_w[LUMA][idx][!!my][!!mx](dst, dst_stride, src, stride, h, denom, weight, offset, hf, vf, w);
    } else {
        p->put_uni[LUMA][idx][!!my][!!mx](dst, dst_stride, src, stride, h, hf, vf, w);
    }
}

static av_always_inline void luma_prof(VVCLocalContext *lc, int16_t *dst, int16_t *prof_tmp,
    const VVCFrame *ref, const Mv *mv, const VVCRect *bounds, const uint8_t *src, ptrdiff_t stride,
    int x, int y, int w, int h, int idx, int lx)
{
    const VVCInterDSPContext *p = &lc->fc->vvcdsp.inter;
    const PredictionUnit *pu    = &lc->cu->pu;
    const int mx                = mv->x & 0xf;
    const int my                = mv->y & 0xf;
    const int8_t *hf            = ff_vvc_inter_luma_filters[VVC_INTER_LUMA_FILTER_TYPE_AFFINE][mx];
    const int8_t *vf            = ff_vvc_inter_luma_filters[VVC_INTER_LUMA_FILTER_TYPE_AFFINE][my];

    src = affine_src(lc, ref, bounds, src, &stride, x + (mv->x >> 4), y + (mv->y >> 4), w, h, 0);
    if (pu->cb_prof_flag[lx]) {
        luma_prof_fetch(p, prof_tmp, src, stride, hf, vf, idx, mx, my);
        p->apply_prof(dst, prof_tmp, pu->diff_mv_x[lx], pu->diff_mv_y[lx]);
    } else {
        p->put[LUMA][idx][!!my][!!mx](dst, src, stride, h, hf, vf, w);
    }
}

static av_always_inline void luma_prof_bi(VVCLocalContext *lc, uint8_t *dst, ptrdiff_t dst_stride,
    int16_t *const tmp[2], int16_t *prof_tmp, VVCRefPic *const refp[2], const MvField *mvf,
    const VVCRect bounds[2], const uint8_t *const src[2], const ptrdiff_t stride[2],
    int x, int y, int w, int h, int idx, int weighted, int denom, int w0, int w1, int offset)
{
    for (int lx = L0; lx <= L1; lx++) {
        const VVCRefPic *ref = refp[lx];
        const Mv *mv        = &mvf->mv[lx];

        if (ref->is_scaled)
            mc_scaled(lc, tmp[lx], ref, mv, x, y, w, h, LUMA);
        else
            luma_prof(lc, tmp[lx], prof_tmp, ref->ref, mv, &bounds[lx], src[lx], stride[lx],
                x, y, w, h, idx, lx);
    }

    affine_average(&lc->fc->vvcdsp.inter, dst, dst_stride, tmp, w, h, weighted, denom, w0, w1, offset);
}

static int pred_get_refs(const VVCLocalContext *lc, VVCRefPic *refp[2], const MvField *mv)
{
    RefPicList *rpl = lc->sc->rpl;

    for (int mask = PF_L0; mask <= PF_L1; mask++) {
        if (mv->pred_flag & mask) {
            const int lx = mask - PF_L0;
            refp[lx] = rpl[lx].refs + mv->ref_idx[lx];
            if (!refp[lx]->ref)
                return AVERROR_INVALIDDATA;
        }
    }
    return 0;
}

#define POS(c_idx, x, y)                                                                            \
        &fc->frame->data[c_idx][((y) >> fc->ps.sps->vshift[c_idx]) * fc->frame->linesize[c_idx] +   \
            (((x) >> fc->ps.sps->hshift[c_idx]) << fc->ps.sps->pixel_shift)]

static void pred_gpm_blk(VVCLocalContext *lc)
{
    const VVCFrameContext *fc = lc->fc;
    const CodingUnit *cu      = lc->cu;
    const PredictionUnit *pu  = &cu->pu;

    const uint8_t angle_idx   = ff_vvc_gpm_angle_idx[pu->gpm_partition_idx];
    const uint8_t weights_idx = ff_vvc_gpm_angle_to_weights_idx[angle_idx];
    const int w               = av_log2(cu->cb_width) - 3;
    const int h               = av_log2(cu->cb_height) - 3;
    const uint8_t off_x       = ff_vvc_gpm_weights_offset_x[pu->gpm_partition_idx][h][w];
    const uint8_t off_y       = ff_vvc_gpm_weights_offset_y[pu->gpm_partition_idx][h][w];
    const uint8_t mirror_type = ff_vvc_gpm_angle_to_mirror[angle_idx];
    const uint8_t *weights;

    const int c_end = fc->ps.sps->r->sps_chroma_format_idc ? 3 : 1;

    int16_t *tmp[2] = {lc->pred.tmp, lc->pred.tmp1};

    for (int c_idx = 0; c_idx < c_end; c_idx++) {
        const int hs         = fc->ps.sps->hshift[c_idx];
        const int vs         = fc->ps.sps->vshift[c_idx];
        const int x          = lc->cu->x0  >> hs;
        const int y          = lc->cu->y0  >> vs;
        const int width      = cu->cb_width >> hs;
        const int height     = cu->cb_height >> vs;
        uint8_t *dst         = POS(c_idx, lc->cu->x0, lc->cu->y0);
        ptrdiff_t dst_stride = fc->frame->linesize[c_idx];

        int step_x = 1 << hs;
        int step_y = VVC_GPM_WEIGHT_SIZE << vs;
        if (!mirror_type) {
            weights = &ff_vvc_gpm_weights[weights_idx][off_y * VVC_GPM_WEIGHT_SIZE + off_x];
        } else if (mirror_type == 1) {
            step_x = -step_x;
            weights = &ff_vvc_gpm_weights[weights_idx][off_y * VVC_GPM_WEIGHT_SIZE + VVC_GPM_WEIGHT_SIZE - 1- off_x];
        } else {
            step_y = -step_y;
            weights = &ff_vvc_gpm_weights[weights_idx][(VVC_GPM_WEIGHT_SIZE - 1 - off_y) * VVC_GPM_WEIGHT_SIZE + off_x];
        }

        for (int i = 0; i < 2; i++) {
            const MvField *mv = pu->gpm_mv + i;
            const int lx      = mv->pred_flag - PF_L0;
            VVCRefPic *refp   = lc->sc->rpl[lx].refs + mv->ref_idx[lx];

            if (!refp->ref)
                return;
            if (refp->is_scaled)
                mc_scaled(lc, tmp[i], refp, mv->mv + lx, x, y, width, height, c_idx);
            else
                mc(lc, tmp[i], refp->ref, mv->mv + lx, x, y, width, height, c_idx);
        }
        fc->vvcdsp.inter.put_gpm(dst, dst_stride, width, height, tmp[0], tmp[1], weights, step_x, step_y);
    }
    return;
}

static int ciip_derive_intra_weight(const VVCLocalContext *lc, const int x0, const int y0,
    const int width, const int height)
{
    const VVCFrameContext *fc = lc->fc;
    const VVCSPS *sps         = fc->ps.sps;
    const int x0b             = av_zero_extend(x0, sps->ctb_log2_size_y);
    const int y0b             = av_zero_extend(y0, sps->ctb_log2_size_y);
    const int available_l     = lc->ctb_left_flag || x0b;
    const int available_u     = lc->ctb_up_flag || y0b;
    int w                     = 1;

    if (available_u && ff_vvc_get_mvf(fc, x0 + width - 1, y0 - 1)->pred_flag == PF_INTRA)
        w++;

    if (available_l && ff_vvc_get_mvf(fc, x0 - 1, y0 + height - 1)->pred_flag == PF_INTRA)
        w++;

    return w;
}

static void pred_regular(VVCLocalContext *lc, const MvField *mvf, const MvField *orig_mvf,
    const int x0, const int y0, const int sbw, const int sbh, const int sb_bdof_flag, const int c_start)
{
    const VVCFrameContext *fc = lc->fc;
    const int c_end           = fc->ps.sps->r->sps_chroma_format_idc ? CR : LUMA;
    VVCRefPic *refp[2];
    MvField mv;

    if (pred_get_refs(lc, refp, mvf) < 0)
        return;

    if (mvf->pred_flag == PF_BI && IS_B(lc->sc->sh.r) &&
        !fc->ps.pps->r->pps_weighted_bipred_flag && !lc->cu->pu.dmvr_flag && !sb_bdof_flag &&
        refp[L0]->ref == refp[L1]->ref && !refp[L0]->is_scaled && !refp[L1]->is_scaled &&
        AV_RN64A(mvf->mv + L0) == AV_RN64A(mvf->mv + L1)) {
        mv           = *mvf;
        mv.pred_flag = PF_L0;
        mvf          = &mv;
    }

    for (int c_idx = c_start; c_idx <= c_end; c_idx++) {
        uint8_t *dst                 = POS(c_idx, x0, y0);
        const ptrdiff_t dst_stride   = fc->frame->linesize[c_idx];
        const int hs                 = fc->ps.sps->hshift[c_idx];
        const int vs                 = fc->ps.sps->vshift[c_idx];
        const int x                  = x0 >> hs;
        const int y                  = y0 >> vs;
        const int w                  = sbw >> hs;
        const int h                  = sbh >> vs;
        const int is_luma            = !c_idx;
        const int do_ciip            = lc->cu->ciip_flag && (is_luma || (w > 2));
        uint8_t *inter               = do_ciip ? lc->pred.ciip_tmp : dst;
        const ptrdiff_t inter_stride = do_ciip ? (MAX_PB_SIZE * sizeof(uint16_t)) : dst_stride;
        const int do_bdof            = is_luma && sb_bdof_flag;

        if (mvf->pred_flag != PF_BI) {
            const int lx = mvf->pred_flag - PF_L0;

            if (refp[lx]->is_scaled) {
                mc_uni_scaled(lc, inter, inter_stride, refp[lx], mvf,
                    x, y, w, h, c_idx);
            } else {
                mc_uni(lc, inter, inter_stride, refp[lx]->ref, mvf,
                    x, y, w, h, c_idx);
            }
        } else {
            if (refp[L0]->is_scaled || refp[L1]->is_scaled) {
                mc_bi_scaled(lc, inter, inter_stride, refp[L0], refp[L1], mvf,
                    x, y, w, h, c_idx);
            } else {
                mc_bi(lc, inter, inter_stride, refp[L0]->ref, refp[L1]->ref, mvf, orig_mvf,
                    x, y, w, h, c_idx, do_bdof);
            }
        }
        if (do_ciip) {
            const int intra_weight = ciip_derive_intra_weight(lc, x0, y0, sbw, sbh);
            fc->vvcdsp.intra.intra_pred(lc, x0, y0, sbw, sbh, c_idx);
            if (!c_idx && lc->sc->sh.r->sh_lmcs_used_flag)
                fc->vvcdsp.lmcs.filter(inter, inter_stride, w, h, &fc->ps.lmcs.fwd_lut);
            fc->vvcdsp.inter.put_ciip(dst, dst_stride, w, h, inter, inter_stride, intra_weight);
        }
    }
}

// 8.5.3.5 Parametric motion vector refinement process
static int parametric_mv_refine(const int *sad, const int stride)
{
    const int sad_minus  = sad[-stride];
    const int sad_center = sad[0];
    const int sad_plus   = sad[stride];
    int dmvc;
    int denom = (( sad_minus + sad_plus) - (sad_center << 1 ) ) << 3;
    if (!denom)
        dmvc = 0;
    else {
        if (sad_minus == sad_center)
            dmvc = -8;
        else if (sad_plus == sad_center)
            dmvc = 8;
        else {
            int num = ( sad_minus - sad_plus ) * (1 << 4);
            int sign_num = 0;
            int quotient = 0;
            int counter = 3;
            if (num < 0 ) {
                num = - num;
                sign_num = 1;
            }
            while (counter > 0) {
                counter = counter - 1;
                quotient = quotient << 1;
                if ( num >= denom ) {
                    num = num - denom;
                    quotient = quotient + 1;
                }
                denom = (denom >> 1);
            }
            if (sign_num == 1 )
                dmvc = -quotient;
            else
                dmvc = quotient;
        }
    }
    return dmvc;
}

#define SAD_ARRAY_SIZE 5
//8.5.3 Decoder-side motion vector refinement process
static void dmvr_mv_refine(VVCLocalContext *lc, MvField *mvf, MvField *orig_mv, int *sb_bdof_flag,
    const VVCFrame *ref0, const VVCFrame *ref1, const int x_off, const int y_off, const int block_w, const int block_h)
{
    const VVCFrameContext *fc = lc->fc;
    const int sr_range        = 2;
    const VVCFrame *refs[]    = { ref0, ref1 };
    int16_t *tmp[]            = { lc->pred.tmp, lc->pred.tmp1 };
    int sad[SAD_ARRAY_SIZE][SAD_ARRAY_SIZE];
    int min_dx, min_dy, min_sad, dx, dy;

    *orig_mv = *mvf;
    min_dx = min_dy = dx = dy = 2;

    for (int i = L0; i <= L1; i++) {
        const int pred_w        = block_w + 2 * sr_range;
        const int pred_h        = block_h + 2 * sr_range;
        const Mv *mv            = mvf->mv + i;
        const int mx            = mv->x & 0xf;
        const int my            = mv->y & 0xf;
        const int ox            = x_off + (mv->x >> 4) - sr_range;
        const int oy            = y_off + (mv->y >> 4) - sr_range;
        const VVCFrame *ref     = refs[i];
        ptrdiff_t src_stride    = ref->frame->linesize[LUMA];
        const uint8_t *src      = ref->frame->data[LUMA];
        const int wrap_enabled  = fc->ps.pps->r->pps_ref_wraparound_enabled_flag;

        MC_EMULATED_EDGE_BILINEAR(lc->pred.edge_emu_buffer, &src, &src_stride, ox, oy);
        fc->vvcdsp.inter.dmvr[!!my][!!mx](tmp[i], src, src_stride, pred_h, mx, my, pred_w);
    }

    min_sad = fc->vvcdsp.inter.sad(tmp[L0], tmp[L1], dx, dy, block_w, block_h);
    min_sad -= min_sad >> 2;
    sad[dy][dx] = min_sad;

    if (min_sad >= block_w * block_h) {
        int dmv[2];
        // 8.5.3.4 Array entry selection process
        for (dy = 0; dy < SAD_ARRAY_SIZE; dy++) {
            for (dx = 0; dx < SAD_ARRAY_SIZE; dx++) {
                if (dx != sr_range || dy != sr_range) {
                    sad[dy][dx] = fc->vvcdsp.inter.sad(lc->pred.tmp, lc->pred.tmp1, dx, dy, block_w, block_h);
                    if (sad[dy][dx] < min_sad) {
                        min_sad = sad[dy][dx];
                        min_dx = dx;
                        min_dy = dy;
                    }
                }
            }
        }
        dmv[0] = (min_dx - sr_range) * (1 << 4);
        dmv[1] = (min_dy - sr_range) * (1 << 4);
        if (min_dx != 0 && min_dx != 4 && min_dy != 0 && min_dy != 4) {
            dmv[0] += parametric_mv_refine(&sad[min_dy][min_dx], 1);
            dmv[1] += parametric_mv_refine(&sad[min_dy][min_dx], SAD_ARRAY_SIZE);
        }

        for (int i = L0; i <= L1; i++) {
            Mv *mv = mvf->mv + i;
            mv->x += (1 - 2 * i) * dmv[0];
            mv->y += (1 - 2 * i) * dmv[1];
            ff_vvc_clip_mv(mv);
        }
    }
    if (min_sad < 2 * block_w * block_h) {
        *sb_bdof_flag = 0;
    }
}

static void set_dmvr_info(VVCFrameContext *fc, const int x0, const int y0,
    const int width, const int height, const MvField *mvf)
{
    const int stride = AV_CEIL_RSHIFT(fc->ps.pps->width, COL_MVF_LOG2);
    const int x1 = AV_CEIL_RSHIFT(x0 + width, COL_MVF_LOG2);
    const int y1 = AV_CEIL_RSHIFT(y0 + height, COL_MVF_LOG2);

    for (int y = AV_CEIL_RSHIFT(y0, COL_MVF_LOG2); y < y1; y++) {
        for (int x = AV_CEIL_RSHIFT(x0, COL_MVF_LOG2); x < x1; x++)
            fc->ref->tab_dmvr_mvf[y * stride + x] = *mvf;
    }
}

static void derive_sb_mv(VVCLocalContext *lc, MvField *mv, MvField *orig_mv, int *sb_bdof_flag,
    const int x0, const int y0, const int sbw, const int sbh)
{
    VVCFrameContext *fc      = lc->fc;
    const PredictionUnit *pu = &lc->cu->pu;

    *orig_mv = *mv = *ff_vvc_get_mvf(fc, x0, y0);
    if (pu->bdof_flag)
        *sb_bdof_flag = 1;
    if (pu->dmvr_flag) {
        VVCRefPic *refp[2];
        if (pred_get_refs(lc, refp, mv) < 0)
            return;
        dmvr_mv_refine(lc, mv, orig_mv, sb_bdof_flag, refp[L0]->ref, refp[L1]->ref, x0, y0, sbw, sbh);
        set_dmvr_info(fc, x0, y0, sbw, sbh, mv);
    }
}

static int same_subblock_motion(const MvField *a, const MvField *b)
{
    if (a->pred_flag != b->pred_flag || a->bcw_idx != b->bcw_idx ||
        a->hpel_if_idx != b->hpel_if_idx || a->ciip_flag != b->ciip_flag)
        return 0;
    for (int i = L0; i <= L1; i++) {
        if (a->pred_flag & (i + 1)) {
            if (a->ref_idx[i] != b->ref_idx[i] ||
                AV_RN64A(a->mv + i) != AV_RN64A(b->mv + i))
                return 0;
        }
    }
    return 1;
}

static int can_merge_subblocks(const VVCLocalContext *lc, int sbw, int sbh)
{
    const CodingUnit *cu     = lc->cu;
    const PredictionUnit *pu = &cu->pu;
    const RefPicList *rpl    = lc->sc->rpl;

    if (!pu->merge_subblock_flag || pu->dmvr_flag || pu->bdof_flag || cu->ciip_flag ||
        sbw != 8 || sbh != 8 || (pu->mi.num_sb_x == 1 && pu->mi.num_sb_y == 1) ||
        lc->fc->ps.pps->r->pps_ref_wraparound_enabled_flag)
        return 0;

    return rpl[L0].refs[0].ref && !rpl[L0].refs[0].is_scaled &&
        (!IS_B(lc->sc->sh.r) ||
         (rpl[L1].refs[0].ref && !rpl[L1].refs[0].is_scaled));
}

static void pred_merged_subblocks(VVCLocalContext *lc, int sbw, int sbh)
{
    const VVCFrameContext *fc  = lc->fc;
    const CodingUnit *cu       = lc->cu;
    const MotionInfo *mi       = &cu->pu.mi;
    const int vertical         = cu->cb_height > cu->cb_width;
    const int outer            = vertical ? mi->num_sb_x : mi->num_sb_y;
    const int inner            = vertical ? mi->num_sb_y : mi->num_sb_x;
    const int stride           = fc->ps.pps->min_pu_width;
    const ptrdiff_t base       = (ptrdiff_t)(cu->y0 >> MIN_PU_LOG2) * stride + (cu->x0 >> MIN_PU_LOG2);
    const MvField *fields      = ff_vvc_ctu_mvf(fc, cu->x0, cu->y0);
    const ptrdiff_t outer_step = vertical ? sbw >> MIN_PU_LOG2 : (sbh >> MIN_PU_LOG2) * stride;
    const ptrdiff_t inner_step = vertical ? (sbh >> MIN_PU_LOG2) * stride : sbw >> MIN_PU_LOG2;

    for (int i = 0; i < outer; i++) {
        for (int j = 0; j < inner;) {
            const ptrdiff_t row = base + i * outer_step;
            const MvField *cur  = fields + fc->tab.mvf_idx[row + j * inner_step];
            int x               = cu->x0 + (vertical ? i : j) * sbw;
            int y               = cu->y0 + (vertical ? j : i) * sbh;
            int end             = j + 1;

            while (end < inner &&
                   same_subblock_motion(cur, fields + fc->tab.mvf_idx[row + end * inner_step]))
                end++;

            if (vertical) {
                const int length = (end - j) * sbh;
                const int height = length > 16 && (length & 15) ? length & ~15 : length;

                pred_regular(lc, cur, cur, x, y, sbw, height, 0, LUMA);
                if (height != length)
                    pred_regular(lc, cur, cur, x, y + height, sbw, length - height, 0, LUMA);
            } else {
                int length = (end - j) * sbw;

                while (length) {
                    const int width = 1 << av_log2(length);
                    pred_regular(lc, cur, cur, x, y, width, sbh, 0, LUMA);
                    x += width;
                    length -= width;
                }
            }
            j = end;
        }
    }
}

static void pred_regular_blk(VVCLocalContext *lc, const int skip_ciip)
{
    const CodingUnit *cu = lc->cu;
    PredictionUnit *pu   = &lc->cu->pu;
    const MotionInfo *mi = &pu->mi;
    MvField mv, orig_mv;
    int sbw, sbh, sb_bdof_flag = 0;

    if (cu->ciip_flag && skip_ciip)
        return;

    sbw = cu->cb_width / mi->num_sb_x;
    sbh = cu->cb_height / mi->num_sb_y;
    if (can_merge_subblocks(lc, sbw, sbh)) {
        pred_merged_subblocks(lc, sbw, sbh);
        return;
    }

    for (int sby = 0; sby < mi->num_sb_y; sby++) {
        for (int sbx = 0; sbx < mi->num_sb_x; sbx++) {
            const int x0 = cu->x0 + sbx * sbw;
            const int y0 = cu->y0 + sby * sbh;

            if (cu->ciip_flag)
                ff_vvc_set_neighbour_available(lc, x0, y0, sbw, sbh);

            derive_sb_mv(lc, &mv, &orig_mv, &sb_bdof_flag, x0, y0, sbw, sbh);
            pred_regular(lc, &mv, &orig_mv, x0, y0, sbw, sbh, sb_bdof_flag, LUMA);
        }
    }
}

static void derive_affine_mvc(MvField *mvc, const MvField *mv, const MvField *mv2)
{
    *mvc = *mv;

    // Due to different pred_flag, one of the motion vectors may have an invalid value.
    // Cast them to an unsigned type to avoid undefined behavior.
    mvc->mv[0].x += (unsigned int)mv2->mv[0].x;
    mvc->mv[0].y += (unsigned int)mv2->mv[0].y;
    mvc->mv[1].x += (unsigned int)mv2->mv[1].x;
    mvc->mv[1].y += (unsigned int)mv2->mv[1].y;
    ff_vvc_round_mv(mvc->mv + 0, 0, 1);
    ff_vvc_round_mv(mvc->mv + 1, 0, 1);
}

static int identical_affine_motion(const VVCLocalContext *lc)
{
    const VVCFrameContext *fc = lc->fc;
    const MotionInfo *mi = &lc->cu->pu.mi;
    const VVCRefPic *ref0, *ref1;

    if (mi->pred_flag != PF_BI || !IS_B(lc->sc->sh.r) ||
        fc->ps.pps->r->pps_weighted_bipred_flag)
        return 0;

    ref0 = lc->sc->rpl[L0].refs + mi->ref_idx[L0];
    ref1 = lc->sc->rpl[L1].refs + mi->ref_idx[L1];
    if (!ref0->ref || ref0->ref != ref1->ref || ref0->is_scaled || ref1->is_scaled)
        return 0;

    return !memcmp(mi->mv[L0], mi->mv[L1], (mi->motion_model_idc + 1) * sizeof(Mv));
}

static void pred_affine_plane(VVCLocalContext *lc, VVCRefPic *const refp[2],
    const MvField *first, int c_idx)
{
    const int sbw                   = AFFINE_MIN_BLOCK_SIZE;
    const int sbh                   = AFFINE_MIN_BLOCK_SIZE;
    const VVCFrameContext *fc       = lc->fc;
    const CodingUnit *cu            = lc->cu;
    const PredictionUnit *pu        = &cu->pu;
    const MotionInfo *mi            = &pu->mi;
    const VVCSPS *sps               = fc->ps.sps;
    const VVCInterDSPContext *inter = &fc->vvcdsp.inter;
    const int is_chroma             = !!c_idx;
    const int hs                    = sps->hshift[c_idx];
    const int vs                    = sps->vshift[c_idx];
    const int mv_shift_x            = 4 + hs;
    const int mv_shift_y            = 4 + vs;
    const int mask_x                = (1 << mv_shift_x) - 1;
    const int mask_y                = (1 << mv_shift_y) - 1;
    const int idx                   = av_log2(sbw) - 1;
    const int before                = is_chroma ? CHROMA_EXTRA_BEFORE : LUMA_EXTRA_BEFORE;
    const int after                 = is_chroma ? CHROMA_EXTRA_AFTER  : LUMA_EXTRA_AFTER;
    const int subpic_idx            = lc->sc->sh.r->curr_subpic_idx;
    const int pixel_size            = 1 << sps->pixel_shift;
    const int is_bi                 = first->pred_flag == PF_BI;
    const int first_lx              = is_bi ? L0 : first->pred_flag - PF_L0;
    const int last_lx               = is_bi ? L1 : first_lx;
    const ptrdiff_t dst_stride      = fc->frame->linesize[c_idx];
    uint8_t *const dst_base         = fc->frame->data[c_idx];
    const int mv_step               = pu->affine_mv_step;
    const int mv_stride             = mi->num_sb_x * mv_step;
    const MvField *base             = ff_vvc_get_mvf(fc, cu->x0, cu->y0);
    const int mv_delta              = vs * mv_stride + hs * mv_step;
    int16_t *const tmp[]            = { lc->pred.tmp, lc->pred.tmp1 };
    int16_t *const prof_tmp         = (is_bi ? lc->pred.prof_tmp : tmp[0]) +
        PROF_TEMP_OFFSET * HIGHBD_MULTIPLIER(sps->bit_depth);
    const uint8_t *src_base[2];
    ptrdiff_t src_stride[2];
    VVCRect bounds[2];
    int denom = 0, w0 = 0, w1 = 0, offset = 0;
    const int weighted = is_bi ?
        derive_weight_bi(&denom, &w0, &w1, &offset, lc, first, c_idx, 0) :
        derive_weight_uni(&denom, &w0, &offset, lc, first, c_idx);

    for (int lx = first_lx; lx <= last_lx; lx++) {
        if (!refp[lx]->is_scaled) {
            const VVCFrame *ref = refp[lx]->ref;
            src_base[lx]   = ref->frame->data[c_idx];
            src_stride[lx] = ref->frame->linesize[c_idx];

            subpic_get_rect(&bounds[lx], ref, subpic_idx, is_chroma);
            bounds[lx].l += before;
            bounds[lx].t += before;
            bounds[lx].r -= sbw + after;
            bounds[lx].b -= sbh + after;
        }
    }

    for (int sby = 0; sby < mi->num_sb_y; sby += 1 << vs) {
        const int y0       = cu->y0 + sby * sbh;
        const int y        = y0 >> vs;
        const MvField *row = base + sby * mv_stride;

        for (int sbx = 0; sbx < mi->num_sb_x; sbx += 1 << hs) {
            const int x0       = cu->x0 + sbx * sbw;
            const int x        = x0 >> hs;
            const MvField *mvf = row + sbx * mv_step;
            uint8_t *dst       = dst_base + y * dst_stride + x * pixel_size;

            if (!is_chroma) {
                if (is_bi) {
                    luma_prof_bi(lc, dst, dst_stride, tmp, prof_tmp, refp, mvf, bounds, src_base, src_stride,
                        x, y, sbw, sbh, idx, weighted, denom, w0, w1, offset);
                } else if (refp[first_lx]->is_scaled) {
                    mc_uni_scaled(lc, dst, dst_stride, refp[first_lx], mvf, x, y, sbw, sbh, LUMA);
                } else {
                    luma_prof_uni(lc, dst, dst_stride, prof_tmp, refp[first_lx]->ref, &mvf->mv[first_lx],
                        &bounds[first_lx], src_base[first_lx], src_stride[first_lx],
                        x, y, sbw, sbh, idx, first_lx, weighted, denom, w0, offset);
                }
                continue;
            }

            for (int lx = first_lx; lx <= last_lx; lx++) {
                const Mv *a        = &mvf->mv[lx];
                const Mv *b        = &(mvf + mv_delta)->mv[lx];
                const int dx       = (a->x + b->x) / 2;
                const int dy       = (a->y + b->y) / 2;
                const int mx       = ((unsigned)dx & mask_x) << (1 - hs);
                const int my       = ((unsigned)dy & mask_y) << (1 - vs);
                const int ox       = x + (dx >> mv_shift_x);
                const int oy       = y + (dy >> mv_shift_y);
                const int8_t *hf   = ff_vvc_inter_chroma_filters[0][mx];
                const int8_t *vf   = ff_vvc_inter_chroma_filters[0][my];
                ptrdiff_t stride   = src_stride[lx];
                const uint8_t *src = affine_src(lc, refp[lx]->ref, &bounds[lx], src_base[lx], &stride,
                    ox, oy, sbw, sbh, 1);

                if (is_bi) {
                    inter->put[CHROMA][idx][!!my][!!mx](tmp[lx], src, stride, sbh, hf, vf, sbw);
                } else if (weighted) {
                    inter->put_uni_w[CHROMA][idx][!!my][!!mx](dst, dst_stride, src, stride, sbh,
                        denom, w0, offset, hf, vf, sbw);
                } else {
                    inter->put_uni[CHROMA][idx][!!my][!!mx](dst, dst_stride, src, stride, sbh, hf, vf, sbw);
                }
            }

            if (is_bi)
                affine_average(inter, dst, dst_stride, tmp, sbw, sbh, weighted, denom, w0, w1, offset);
        }
    }
}

static void pred_affine_blk(VVCLocalContext *lc)
{
    const VVCFrameContext *fc = lc->fc;
    const CodingUnit *cu      = lc->cu;
    const PredictionUnit *pu  = &cu->pu;
    const VVCSPS *sps         = fc->ps.sps;
    const MotionInfo *mi      = &pu->mi;
    const int sbw             = AFFINE_MIN_BLOCK_SIZE;
    const int sbh             = AFFINE_MIN_BLOCK_SIZE;
    const int mv_step         = pu->affine_mv_step;
    const int mv_stride       = mi->num_sb_x * mv_step;
    const MvField *base       = ff_vvc_get_mvf(fc, cu->x0, cu->y0);
    MvField first             = *base;
    VVCRefPic *refp[2]        = { NULL };

    if (pred_get_refs(lc, refp, &first) < 0)
        return;

    if (identical_affine_motion(lc))
        first.pred_flag = PF_L0;

    pred_affine_plane(lc, refp, &first, LUMA);

    if (!sps->r->sps_chroma_format_idc)
        return;

    if (cu->ciip_flag || pu->dmvr_flag ||
        ((first.pred_flag & PF_L0) && refp[L0]->is_scaled) ||
        ((first.pred_flag & PF_L1) && refp[L1]->is_scaled)) {
        const int hs       = sps->hshift[CB];
        const int vs       = sps->vshift[CB];
        const int mv_delta = vs * mv_stride + hs * mv_step;

        for (int sby = 0; sby < mi->num_sb_y; sby += 1 << vs) {
            for (int sbx = 0; sbx < mi->num_sb_x; sbx += 1 << hs) {
                const int x       = cu->x0 + sbx * sbw;
                const int y       = cu->y0 + sby * sbh;
                const MvField *mv = base + sby * mv_stride + sbx * mv_step;
                MvField mvc;

                derive_affine_mvc(&mvc, mv, mv + mv_delta);
                mvc.pred_flag = first.pred_flag;
                pred_regular(lc, &mvc, NULL, x, y, sbw << hs, sbh << vs, 0, CB);
            }
        }
    } else {
        for (int c_idx = CB; c_idx <= CR; c_idx++)
            pred_affine_plane(lc, refp, &first, c_idx);
    }
}

static void predict_inter(VVCLocalContext *lc)
{
    const VVCFrameContext *fc = lc->fc;
    const CodingUnit *cu      = lc->cu;
    const PredictionUnit *pu  = &cu->pu;

    if (pu->merge_gpm_flag)
        pred_gpm_blk(lc);
    else if (pu->inter_affine_flag)
        pred_affine_blk(lc);
    else
        pred_regular_blk(lc, 1);    //intra block is not ready yet, skip ciip

    if (lc->sc->sh.r->sh_lmcs_used_flag && !cu->ciip_flag) {
        uint8_t* dst0 = POS(0, cu->x0, cu->y0);
        fc->vvcdsp.lmcs.filter(dst0, fc->frame->linesize[LUMA], cu->cb_width, cu->cb_height, &fc->ps.lmcs.fwd_lut);
    }
}

static int has_inter_luma(const CodingUnit *cu)
{
    return (cu->pred_mode == MODE_INTER || cu->pred_mode == MODE_SKIP) && cu->tree_type != DUAL_TREE_CHROMA;
}

int ff_vvc_predict_inter(VVCLocalContext *lc, const int rs)
{
    const VVCFrameContext *fc = lc->fc;
    CodingUnit *cu            = fc->tab.units[rs].head;

    while (cu) {
        lc->cu = cu;
        if (has_inter_luma(cu))
            predict_inter(lc);
        cu = cu->next;
    }

    return 0;
}

void ff_vvc_predict_ciip(VVCLocalContext *lc)
{
    av_assert0(lc->cu->ciip_flag);

    //todo: refact out ciip from pred_regular_blk
    pred_regular_blk(lc, 0);
}

#undef POS
