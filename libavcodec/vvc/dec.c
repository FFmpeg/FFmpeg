/*
 * VVC video decoder
 *
 * Copyright (C) 2021 Nuo Mi
 * Copyright (C) 2022 Xu Mu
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

#include "libavcodec/bytestream.h"
#include "libavcodec/codec_internal.h"
#include "libavcodec/decode.h"
#include "libavcodec/hwaccel_internal.h"
#include "libavcodec/hwconfig.h"
#include "libavcodec/internal.h"
#include "libavcodec/profiles.h"
#include "libavutil/container_fifo.h"
#include "libavutil/intmath.h"
#include "libavutil/opt.h"
#include "libavutil/refstruct.h"
#include "libavcodec/aom_film_grain.h"
#include "libavcodec/thread.h"
#include "libavutil/cpu.h"
#include "libavutil/mem.h"
#include "libavutil/thread.h"
#include "libavutil/film_grain_params.h"

#include "dec.h"
#include "ctu.h"
#include "data.h"
#include "filter.h"
#include "refs.h"
#include "thread.h"
#include "config_components.h"

#define TAB_MAX 32

typedef struct Tab {
    void **tab;
    size_t size;
} Tab;

typedef struct TabList {
    Tab tabs[TAB_MAX];
    int nb_tabs;

    int zero;
    int realloc;
} TabList;

#define TL_ADD(t, s) do {                                \
    av_assert0(l->nb_tabs < TAB_MAX);                    \
    l->tabs[l->nb_tabs].tab  = (void**)&fc->tab.t;       \
    l->tabs[l->nb_tabs].size = sizeof(*fc->tab.t) * (s); \
    l->nb_tabs++;                                        \
} while (0)

static void tl_init(TabList *l, const int zero, const int realloc)
{
    l->nb_tabs = 0;
    l->zero = zero;
    l->realloc = realloc;
}

static int tl_free(TabList *l)
{
    for (int i = 0; i < l->nb_tabs; i++)
        av_freep(l->tabs[i].tab);

    return 0;
}

static int tl_create(TabList *l)
{
    if (l->realloc) {
        tl_free(l);

        for (int i = 0; i < l->nb_tabs; i++) {
            Tab *t = l->tabs + i;
            if (!t->size)
                continue;
            *t->tab = l->zero ? av_mallocz(t->size) : av_malloc(t->size);
            if (!*t->tab)
                return AVERROR(ENOMEM);
        }
    }
    return 0;
}

static int tl_zero(TabList *l)
{
    if (l->zero) {
        for (int i = 0; i < l->nb_tabs; i++) {
            Tab *t = l->tabs + i;
            memset(*t->tab, 0, t->size);
        }
    }
    return 0;
}

static void ctu_nz_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCSPS *sps   = fc->ps.sps;
    const VVCPPS *pps   = fc->ps.pps;
    const int ctu_size  = sps ? (1 << sps->ctb_log2_size_y << sps->ctb_log2_size_y) : 0;
    const int ctu_count = pps ? pps->ctb_count : 0;
    const int changed   = fc->tab.sz.ctu_count != ctu_count || fc->tab.sz.ctu_size != ctu_size;

    tl_init(l, 0, changed);

    TL_ADD(units,   ctu_count);
    TL_ADD(ctus,    ctu_count);
    TL_ADD(cp_mv,   sps ? ctu_count * (sps->ctb_size_y / AFFINE_MIN_CU_SIZE) : 0);
    TL_ADD(deblock, ctu_count);
    TL_ADD(db_groups, sps ? ctu_count * (sps->ctb_size_y / VVC_DEBLOCK_STEP) : 0);
    TL_ADD(sao,     ctu_count);
    TL_ADD(alf,     ctu_count);
    TL_ADD(slice_idx, ctu_count);
    TL_ADD(coeffs,    ctu_count * ctu_size * VVC_MAX_SAMPLE_ARRAYS);
}

static void min_cb_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps            = fc->ps.pps;
    const int pic_size_in_min_cb = pps ? pps->min_cb_width * pps->min_cb_height : 0;
    const int changed            = fc->tab.sz.pic_size_in_min_cb != pic_size_in_min_cb;

    tl_init(l, 1, changed);

    TL_ADD(imf,      pic_size_in_min_cb);
    TL_ADD(cu_flags, pic_size_in_min_cb);

    for (int i = LUMA; i <= CHROMA; i++)
        TL_ADD(cb_width[i],  pic_size_in_min_cb);   //is_a0_available requires this
}

static void min_cb_nz_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps            = fc->ps.pps;
    const int pic_size_in_min_cb = pps ? pps->min_cb_width * pps->min_cb_height : 0;
    const int changed            = fc->tab.sz.pic_size_in_min_cb != pic_size_in_min_cb;

    tl_init(l, 0, changed);

    TL_ADD(ipm,  pic_size_in_min_cb);

    for (int i = LUMA; i <= CHROMA; i++) {
        TL_ADD(cqt_depth[i], pic_size_in_min_cb);
        TL_ADD(cb_height[i], pic_size_in_min_cb);
        TL_ADD(cpm[i],       pic_size_in_min_cb);
    }
    // For luma, qp can only change at the CU level, so the qp tab size is related to the CU.
    TL_ADD(qp[LUMA], pic_size_in_min_cb);
}

static void min_pu_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps            = fc->ps.pps;
    const int pic_size_in_min_pu = pps ? pps->min_pu_width * pps->min_pu_height : 0;
    const int changed            = fc->tab.sz.pic_size_in_min_pu != pic_size_in_min_pu;

    tl_init(l, 1, changed);

    TL_ADD(mvf_idx, pic_size_in_min_pu);
}

static void min_tu_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps            = fc->ps.pps;
    const int pic_size_in_min_tu = pps ? pps->min_tu_width * pps->min_tu_height : 0;
    const int changed            = fc->tab.sz.pic_size_in_min_tu != pic_size_in_min_tu;

    tl_init(l, 1, changed);

    TL_ADD(tu_joint_cbcr_residual_flag, pic_size_in_min_tu);

    for (int i = 0; i < VVC_MAX_SAMPLE_ARRAYS; i++) {
        TL_ADD(tu_coded_flag[i], pic_size_in_min_tu);
    }
}

static void deblock_bs_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCSPS *sps   = fc->ps.sps;
    const int ctu_count = fc->ps.pps ? fc->ps.pps->ctb_count : 0;
    int size            = 0;

    if (sps) {
        const int c_end = sps->r->sps_chroma_format_idc ? VVC_MAX_SAMPLE_ARRAYS : 1;

        for (int vertical = 0; vertical < 2; vertical++) {
            for (int c_idx = 0; c_idx < c_end; c_idx++) {
                const int log2_grid = ff_vvc_deblock_grid_log2(sps, c_idx, vertical);
                fc->tab.bs_offset[vertical][c_idx] = size;
                size += (sps->ctb_size_y >> log2_grid) * (sps->ctb_size_y >> MIN_TU_LOG2);
            }
        }
    }

    tl_init(l, 0, fc->tab.sz.ctu_count != ctu_count || fc->tab.bs_size != size);
    fc->tab.bs_size = size;
    TL_ADD(bs, (size_t)ctu_count * size);
}

static void min_tu_nz_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps            = fc->ps.pps;
    const int pic_size_in_min_tu = pps ? pps->min_tu_width * pps->min_tu_height : 0;
    const int changed            = fc->tab.sz.pic_size_in_min_tu != pic_size_in_min_tu;

    tl_init(l, 0, changed);

    for (int i = LUMA; i <= CHROMA; i++) {
        TL_ADD(tb_width[i],  pic_size_in_min_tu);
        TL_ADD(tb_height[i], pic_size_in_min_tu);
    }

    // For chroma, considering the joint CbCr, the QP tab size is related to the TU.
    for (int i = CB; i < VVC_MAX_SAMPLE_ARRAYS; i++)
        TL_ADD(qp[i], pic_size_in_min_tu);
}

static void pixel_buffer_nz_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCSPS *sps    = fc->ps.sps;
    const VVCPPS *pps    = fc->ps.pps;
    const int width      = pps ? pps->width : 0;
    const int height     = pps ? pps->height : 0;
    const int ctu_width  = pps ? pps->ctb_width : 0;
    const int ctu_height = pps ? pps->ctb_height : 0;
    const int chroma_idc = sps ? sps->r->sps_chroma_format_idc : 0;
    const int ps         = sps ? sps->pixel_shift : 0;
    const int c_end      = chroma_idc ? VVC_MAX_SAMPLE_ARRAYS : 1;
    const int changed    = fc->tab.sz.chroma_format_idc != chroma_idc ||
        fc->tab.sz.width != width || fc->tab.sz.height != height ||
        fc->tab.sz.ctu_width != ctu_width || fc->tab.sz.ctu_height != ctu_height ||
        fc->tab.sz.pixel_shift != ps;

    tl_init(l, 0, changed);

    /* Add size 0 tabs for the components beyond c_end, so tl_free() frees
     * tabs allocated under a previous, larger chroma format. */
    for (int c_idx = 0; c_idx < VVC_MAX_SAMPLE_ARRAYS; c_idx++) {
        const int active = c_idx < c_end;
        const int w = active ? width  >> (sps ? sps->hshift[c_idx] : 0) : 0;
        const int h = active ? height >> (sps ? sps->vshift[c_idx] : 0) : 0;
        const int border_pixels = c_idx ? ALF_BORDER_CHROMA : ALF_BORDER_LUMA;
        TL_ADD(sao_pixel_buffer_h[c_idx], (w * 2 * ctu_height) << ps);
        TL_ADD(sao_pixel_buffer_v[c_idx], (h * 2 * ctu_width)  << ps);
        for (int i = 0; i < 2; i++) {
            TL_ADD(alf_pixel_buffer_h[c_idx][i], (w * border_pixels * ctu_height) << ps);
            TL_ADD(alf_pixel_buffer_v[c_idx][i], h * ALF_PADDING_SIZE * ctu_width);
        }
    }
}

static void msm_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps = fc->ps.pps;
    const int w32     = pps ? AV_CEIL_RSHIFT(pps->width,  5) : 0;
    const int h32     = pps ? AV_CEIL_RSHIFT(pps->height, 5) : 0;
    const int changed = AV_CEIL_RSHIFT(fc->tab.sz.width,  5) != w32 ||
        AV_CEIL_RSHIFT(fc->tab.sz.height,  5) != h32;

    tl_init(l, 1, changed);

    for (int i = LUMA; i <= CHROMA; i++)
        TL_ADD(msm[i], w32 * h32);
}

static void ispmf_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCPPS *pps = fc->ps.pps;
    const int w64     = pps ? AV_CEIL_RSHIFT(pps->width,  6) : 0;
    const int h64     = pps ? AV_CEIL_RSHIFT(pps->height, 6) : 0;
    const int changed = AV_CEIL_RSHIFT(fc->tab.sz.width,  6) != w64 ||
        AV_CEIL_RSHIFT(fc->tab.sz.height,  6) != h64;

    tl_init(l, 1, changed);

    TL_ADD(ispmf, w64 * h64);
}

static void ibc_tl_init(TabList *l, VVCFrameContext *fc)
{
    const VVCSPS *sps    = fc->ps.sps;
    const VVCPPS *pps    = fc->ps.pps;
    const int ctu_height = pps ? pps->ctb_height : 0;
    const int ctu_size   = sps ? sps->ctb_size_y : 0;
    const int ps         = sps ? sps->pixel_shift : 0;
    const int chroma_idc = sps ? sps->r->sps_chroma_format_idc : 0;
    const int has_ibc    = sps ? sps->r->sps_ibc_enabled_flag : 0;
    const int changed    = fc->tab.sz.chroma_format_idc != chroma_idc ||
        fc->tab.sz.ctu_height != ctu_height ||
        fc->tab.sz.ctu_size != ctu_size * ctu_size ||
        fc->tab.sz.pixel_shift != ps;

    fc->tab.sz.ibc_buffer_width = ctu_size ? 2 * MAX_CTU_SIZE * MAX_CTU_SIZE / ctu_size : 0;

    tl_init(l, has_ibc, changed);

    for (int i = LUMA; i < VVC_MAX_SAMPLE_ARRAYS; i++) {
        const int hs = sps ? sps->hshift[i] : 0;
        const int vs = sps ? sps->vshift[i] : 0;
        TL_ADD(ibc_vir_buf[i], fc->tab.sz.ibc_buffer_width * ctu_size * ctu_height << ps >> hs >> vs);
    }
}

typedef void (*tl_init_fn)(TabList *l, VVCFrameContext *fc);

static int frame_context_for_each_tl(VVCFrameContext *fc, int (*unary_fn)(TabList *l))
{
    const tl_init_fn init[] = {
        ctu_nz_tl_init,
        min_cb_tl_init,
        min_cb_nz_tl_init,
        min_pu_tl_init,
        min_tu_tl_init,
        min_tu_nz_tl_init,
        deblock_bs_tl_init,
        pixel_buffer_nz_tl_init,
        msm_tl_init,
        ispmf_tl_init,
        ibc_tl_init,
    };

    for (int i = 0; i < FF_ARRAY_ELEMS(init); i++) {
        TabList l;
        int ret;

        init[i](&l, fc);
        ret = unary_fn(&l);
        if (ret < 0)
            return ret;
    }
    return 0;
}

static void free_units(VVCFrameContext *fc)
{
    if (fc->tab.units) {
        for (int i = 0; i < fc->tab.sz.ctu_count; i++)
            ff_vvc_ctu_free_units(fc->tab.units + i);
    }
}

static void pic_arrays_free(VVCFrameContext *fc)
{
    free_units(fc);
    frame_context_for_each_tl(fc, tl_free);
    av_refstruct_pool_uninit(&fc->rpl_tab_pool);
    av_refstruct_pool_uninit(&fc->tab_dmvr_mvf_pool);

    memset(&fc->tab.sz, 0, sizeof(fc->tab.sz));
}

static int pic_arrays_init(VVCContext *s, VVCFrameContext *fc)
{
    const VVCSPS *sps            = fc->ps.sps;
    const VVCPPS *pps            = fc->ps.pps;
    const int ctu_count          = pps->ctb_count;
    const int pic_size_in_min_pu = pps->min_pu_width * pps->min_pu_height;
    const int pic_size_in_col_mvf = AV_CEIL_RSHIFT(pps->width, COL_MVF_LOG2) *
                                    AV_CEIL_RSHIFT(pps->height, COL_MVF_LOG2);

    free_units(fc);

    if (frame_context_for_each_tl(fc, tl_create) < 0)
        goto fail;

    memset(fc->tab.units, 0, sizeof(*fc->tab.units) * ctu_count);

    memset(fc->tab.slice_idx, -1, sizeof(*fc->tab.slice_idx) * ctu_count);

    if (fc->tab.sz.ctu_count != ctu_count) {
        av_refstruct_pool_uninit(&fc->rpl_tab_pool);
        fc->rpl_tab_pool = av_refstruct_pool_alloc(ctu_count * sizeof(RefPicListTab), 0);
        if (!fc->rpl_tab_pool)
            goto fail;
    }

    if (fc->tab.sz.pic_size_in_col_mvf != pic_size_in_col_mvf) {
        av_refstruct_pool_uninit(&fc->tab_dmvr_mvf_pool);
        fc->tab_dmvr_mvf_pool = av_refstruct_pool_alloc(
            pic_size_in_col_mvf * sizeof(MvField), AV_REFSTRUCT_POOL_FLAG_ZERO_EVERY_TIME);
        if (!fc->tab_dmvr_mvf_pool)
            goto fail;
    }

    fc->tab.sz.ctu_count          = pps->ctb_count;
    fc->tab.sz.ctu_size           = 1 << sps->ctb_log2_size_y << sps->ctb_log2_size_y;
    fc->tab.sz.pic_size_in_min_cb = pps->min_cb_width * pps->min_cb_height;
    fc->tab.sz.pic_size_in_min_pu = pic_size_in_min_pu;
    fc->tab.sz.pic_size_in_col_mvf = pic_size_in_col_mvf;
    fc->tab.sz.pic_size_in_min_tu = pps->min_tu_width * pps->min_tu_height;
    fc->tab.sz.width              = pps->width;
    fc->tab.sz.height             = pps->height;
    fc->tab.sz.ctu_width          = pps->ctb_width;
    fc->tab.sz.ctu_height         = pps->ctb_height;
    fc->tab.sz.chroma_format_idc  = sps->r->sps_chroma_format_idc;
    fc->tab.sz.pixel_shift        = sps->pixel_shift;

    return 0;

fail:
    fc->tab.sz.ctu_count = 0;
    pic_arrays_free(fc);
    return AVERROR(ENOMEM);
}

int ff_vvc_per_frame_init(VVCFrameContext *fc)
{
    const H266RawSPS *sps = fc->ps.sps->r;

    fc->sao_mask = 0;
    fc->alf_mask = 0;
    for (int i = 0; i < fc->nb_slices; i++) {
        const H266RawSliceHeader *sh = fc->slices[i]->sh.r;

        if (sps->sps_sao_enabled_flag)
            fc->sao_mask |= sh->sh_sao_luma_used_flag |
                (sh->sh_sao_chroma_used_flag ? (1 << CB) | (1 << CR) : 0);
        if (sps->sps_alf_enabled_flag && sh->sh_alf_enabled_flag) {
            fc->alf_mask |= (1 << LUMA) |
                (sh->sh_alf_cb_enabled_flag << CB) | (sh->sh_alf_cr_enabled_flag << CR);
        }
    }
    return frame_context_for_each_tl(fc, tl_zero);
}

static int min_positive(const int idx, const int diff, const int min_diff)
{
    return diff > 0 && (idx < 0 || diff < min_diff);
}

static int max_negtive(const int idx, const int diff, const int max_diff)
{
    return diff < 0 && (idx < 0 || diff > max_diff);
}

typedef int (*smvd_find_fxn)(const int idx, const int diff, const int old_diff);

static int8_t smvd_find(const VVCFrameContext *fc, const SliceContext *sc, int lx, smvd_find_fxn find)
{
    const H266RawSliceHeader *rsh = sc->sh.r;
    const RefPicList *rpl         = sc->rpl + lx;
    const int poc                 = fc->ref->poc;
    int8_t idx                    = -1;
    int old_diff                  = -1;
    for (int i = 0; i < rsh->num_ref_idx_active[lx]; i++) {
        if (!rpl->refs[i].is_lt) {
            int diff = poc - rpl->refs[i].poc;
            if (find(idx, diff, old_diff)) {
                idx = i;
                old_diff = diff;
            }
        }
    }
    return idx;
}

static void smvd_ref_idx(const VVCFrameContext *fc, SliceContext *sc)
{
    VVCSH *sh = &sc->sh;
    if (IS_B(sh->r)) {
        sh->ref_idx_sym[0] = smvd_find(fc, sc, 0, min_positive);
        sh->ref_idx_sym[1] = smvd_find(fc, sc, 1, max_negtive);
        if (sh->ref_idx_sym[0] == -1 || sh->ref_idx_sym[1] == -1) {
            sh->ref_idx_sym[0] = smvd_find(fc, sc, 0, max_negtive);
            sh->ref_idx_sym[1] = smvd_find(fc, sc, 1, min_positive);
        }
    }
}

static void eps_free(SliceContext *slice)
{
    av_freep(&slice->eps);
    slice->nb_eps = 0;
}

static void slices_free(VVCFrameContext *fc)
{
    if (fc->slices) {
        for (int i = 0; i < fc->nb_slices_allocated; i++) {
            SliceContext *slice = fc->slices[i];
            if (slice) {
                av_refstruct_unref(&slice->ref);
                av_refstruct_unref(&slice->sh.r);
                eps_free(slice);
                av_free(slice);
            }
        }
        av_freep(&fc->slices);
    }
    fc->nb_slices_allocated = 0;
    fc->nb_slices = 0;
}

static int slices_realloc(VVCFrameContext *fc)
{
    void *p;
    const int size = (fc->nb_slices_allocated + 1) * 3 / 2;

    if (fc->nb_slices < fc->nb_slices_allocated)
        return 0;

    p = av_realloc_array(fc->slices, size, sizeof(*fc->slices));
    if (!p)
        return AVERROR(ENOMEM);

    fc->slices = p;
    for (int i = fc->nb_slices_allocated; i < size; i++) {
        fc->slices[i] = av_mallocz(sizeof(*fc->slices[0]));
        if (!fc->slices[i]) {
            fc->nb_slices_allocated = i;
            return AVERROR(ENOMEM);
        }
        fc->slices[i]->slice_idx = i;
    }
    fc->nb_slices_allocated = size;

    return 0;
}

static int get_ep_size(const H266RawSliceHeader *rsh, const GetByteContext *gb,
                       const H2645NAL *nal, const int header_size, const int ep_index)
{
    int size;

    if (ep_index < rsh->num_entry_points) {
        int skipped = 0;
        int64_t start = bytestream2_tell(gb);
        int64_t end = start + rsh->sh_entry_point_offset_minus1[ep_index] + 1;
        while (skipped < nal->skipped_bytes && nal->skipped_bytes_pos[skipped] <= start + header_size) {
            skipped++;
        }
        while (skipped < nal->skipped_bytes && nal->skipped_bytes_pos[skipped] <= end + header_size) {
            end--;
            skipped++;
        }
        size = end - start;
        size = av_clip(size, 0, bytestream2_get_bytes_left(gb));
    } else {
        size = bytestream2_get_bytes_left(gb);
    }
    return size;
}

static int ep_init_cabac_decoder(EntryPoint *ep, GetByteContext *gb, const int size)
{
    int ret;

    av_assert0(size <= bytestream2_get_bytes_left(gb));
    ret = ff_init_cabac_decoder(&ep->cc, gb->buffer, size);
    if (ret < 0)
        return ret;
    bytestream2_skipu(gb, size);
    return 0;
}

static int ep_init(EntryPoint *ep, const int ctu_addr, const int ctu_end,
                   GetByteContext *gb, const int size)
{
    const int ret = ep_init_cabac_decoder(ep, gb, size);

    if (ret < 0)
        return ret;

    ep->ctu_start = ctu_addr;
    ep->ctu_end   = ctu_end;

    for (int c_idx = LUMA; c_idx <= CR; c_idx++)
        ep->pp[c_idx].size = 0;

    return 0;
}

static int slice_init_entry_points(SliceContext *sc,
    VVCFrameContext *fc, const H2645NAL *nal, const CodedBitstreamUnit *unit)
{
    const VVCSH *sh           = &sc->sh;
    const H266RawSlice *slice = unit->content_ref;
    int nb_eps                = sh->r->num_entry_points + 1;
    int ctu_addr              = 0;
    GetByteContext gb;
    int ret;

    if (sc->nb_eps != nb_eps) {
        eps_free(sc);
        sc->eps = av_calloc(nb_eps, sizeof(*sc->eps));
        if (!sc->eps)
            return AVERROR(ENOMEM);
        sc->nb_eps = nb_eps;
    }

    bytestream2_init(&gb, slice->data, slice->data_size);

    for (int i = 0; i < sc->nb_eps; i++)
    {
        const int size    = get_ep_size(sc->sh.r, &gb, nal, slice->header_size, i);
        const int ctu_end = (i + 1 == sc->nb_eps ? sh->num_ctus_in_curr_slice : sh->entry_point_start_ctu[i]);
        EntryPoint *ep    = sc->eps + i;

        ret = ep_init(ep, ctu_addr, ctu_end, &gb, size);
        if (ret < 0)
            return ret;

        for (int j = ep->ctu_start; j < ep->ctu_end; j++) {
            const int rs = sc->sh.ctb_addr_in_curr_slice[j];
            fc->tab.slice_idx[rs] = sc->slice_idx;
        }

        if (i + 1 < sc->nb_eps)
            ctu_addr = sh->entry_point_start_ctu[i];
    }

    return 0;
}

VVCFrameContext *ff_vvc_get_frame_context(VVCLayerContext *layer, uint64_t index)
{
    return &layer->fcs[index % layer->nb_fcs];
}

static VVCFrameContext *last_frame_context(VVCLayerContext *layer)
{
    return ff_vvc_get_frame_context(layer, layer->nb_frames - 1);
}

static int ref_frame(VVCFrame *dst, const VVCFrame *src)
{
    int ret;

    ret = av_frame_ref(dst->frame, src->frame);
    if (ret < 0)
        return ret;

    av_refstruct_replace(&dst->sps, src->sps);
    av_refstruct_replace(&dst->pps, src->pps);

    if (src->needs_fg) {
        ret = av_frame_ref(dst->frame_grain, src->frame_grain);
        if (ret < 0)
            return ret;

        dst->needs_fg = src->needs_fg;
    }

    av_refstruct_replace(&dst->progress, src->progress);

    av_refstruct_replace(&dst->tab_dmvr_mvf, src->tab_dmvr_mvf);

    av_refstruct_replace(&dst->rpl_tab, src->rpl_tab);
    av_refstruct_replace(&dst->rpl, src->rpl);
    av_refstruct_replace(&dst->hwaccel_picture_private,
                          src->hwaccel_picture_private);
    dst->nb_rpl_elems = src->nb_rpl_elems;

    dst->poc       = src->poc;
    dst->layer_id  = src->layer_id;
    dst->ctb_count = src->ctb_count;

    dst->scaling_win = src->scaling_win;
    dst->ref_width   = src->ref_width;
    dst->ref_height  = src->ref_height;

    dst->flags = src->flags;
    dst->sequence = src->sequence;

    return 0;
}

static av_cold void frame_context_free(VVCFrameContext *fc)
{
    slices_free(fc);

    av_refstruct_pool_uninit(&fc->tu_pool);
    av_refstruct_pool_uninit(&fc->cu_pool);

    for (int i = 0; i < FF_ARRAY_ELEMS(fc->DPB); i++) {
        ff_vvc_unref_frame(fc, &fc->DPB[i], ~0);
        av_frame_free(&fc->DPB[i].frame);
        av_frame_free(&fc->DPB[i].frame_grain);
    }

    ff_vvc_frame_thread_free(fc);
    pic_arrays_free(fc);
    av_frame_free(&fc->output_frame);
    ff_vvc_frame_ps_free(&fc->ps);
    ff_vvc_sei_reset(&fc->sei);
}

static av_cold int frame_context_init(VVCFrameContext *fc, const VVCContext *s)
{
    fc->log_ctx = s->avctx;

    if (!s->multilayer) {
        fc->output_frame = av_frame_alloc();
        if (!fc->output_frame)
            return AVERROR(ENOMEM);
    }

    for (int j = 0; j < FF_ARRAY_ELEMS(fc->DPB); j++) {
        fc->DPB[j].frame = av_frame_alloc();
        if (!fc->DPB[j].frame)
            return AVERROR(ENOMEM);

        fc->DPB[j].frame_grain = av_frame_alloc();
        if (!fc->DPB[j].frame_grain)
            return AVERROR(ENOMEM);
    }
    fc->cu_pool = av_refstruct_pool_alloc(sizeof(VVCCodingUnitPage), 0);
    if (!fc->cu_pool)
        return AVERROR(ENOMEM);

    fc->tu_pool = av_refstruct_pool_alloc(sizeof(VVCTransformUnitPage), 0);
    if (!fc->tu_pool)
        return AVERROR(ENOMEM);

    return 0;
}

static int frame_context_setup(VVCFrameContext *fc, VVCContext *s)
{
    VVCLayerContext *l = s->layer;
    int ret;

    // copy refs from the last frame
    if (l->nb_frames && l->nb_fcs > 1) {
        VVCFrameContext *prev = last_frame_context(l);
        for (int i = 0; i < FF_ARRAY_ELEMS(fc->DPB); i++) {
            ff_vvc_unref_frame(fc, &fc->DPB[i], ~0);
            if (prev->DPB[i].frame->buf[0]) {
                ret = ref_frame(&fc->DPB[i], &prev->DPB[i]);
                if (ret < 0)
                    return ret;
            }
        }

        ret = ff_vvc_sei_replace(&fc->sei, &prev->sei);
        if (ret < 0)
            return ret;
    }

    if (IS_CLVSS(s))
        ff_vvc_clear_refs(fc);

    ret = pic_arrays_init(s, fc);
    if (ret < 0)
        return ret;
    ff_vvc_dsp_init(&fc->vvcdsp, fc->ps.sps->bit_depth);
    ff_videodsp_init(&fc->vdsp, fc->ps.sps->bit_depth);
    return 0;
}

/* SEI does not affect decoding, so we ignore the return value */
static void decode_prefix_sei(VVCFrameContext *fc, VVCContext *s)
{
    CodedBitstreamFragment *frame = &s->current_frame;

    for (int i = s->pu_start; i < s->pu_end; i++) {
        const CodedBitstreamUnit *unit = frame->units + i;

        if (unit->type == VVC_PREFIX_SEI_NUT) {
            const H266RawSEI *sei = unit->content;

            if (sei->nal_unit_header.nuh_layer_id == fc->layer_id &&
                ff_vvc_sei_decode(&fc->sei, unit->content_ref, fc) < 0)
                return;
        }
    }
}

static int set_side_data(VVCContext *s, VVCFrameContext *fc)
{
    AVFrame *out = fc->ref->frame;

    return ff_h2645_sei_to_frame(out, &fc->sei.common, AV_CODEC_ID_VVC, s->avctx,
        NULL, fc->ps.sps->bit_depth, fc->ps.sps->bit_depth, fc->ref->poc);
}

static int check_film_grain(VVCContext *s, VVCFrameContext *fc)
{
    int ret;

    fc->ref->needs_fg = (fc->sei.common.film_grain_characteristics &&
        fc->sei.common.film_grain_characteristics->present ||
        fc->sei.common.itut_t35.aom_film_grain.enable) &&
        !(s->avctx->export_side_data & AV_CODEC_EXPORT_DATA_FILM_GRAIN) &&
        !s->avctx->hwaccel;

    if (fc->ref->needs_fg &&
        (fc->sei.common.film_grain_characteristics &&
         fc->sei.common.film_grain_characteristics->present &&
            !ff_h274_film_grain_params_supported(fc->sei.common.film_grain_characteristics->model_id,
                fc->ref->frame->format) ||
            !av_film_grain_params_select(fc->ref->frame))) {
        av_log_once(s->avctx, AV_LOG_WARNING, AV_LOG_DEBUG, &s->film_grain_warning_shown,
            "Unsupported film grain parameters. Ignoring film grain.\n");
        fc->ref->needs_fg = 0;
    }

    if (fc->ref->needs_fg) {
        fc->ref->frame_grain->format = fc->ref->frame->format;
        fc->ref->frame_grain->width  = fc->ref->frame->width;
        fc->ref->frame_grain->height = fc->ref->frame->height;

        ret = ff_thread_get_buffer(s->avctx, fc->ref->frame_grain, 0);
        if (ret < 0)
            return ret;

        return av_frame_copy_props(fc->ref->frame_grain, fc->ref->frame);
    }

    return 0;
}

static int compare_output_frames(const void *a, const void *b)
{
    const VVCFrame *const *pa = a;
    const VVCFrame *const *pb = b;
    const VVCFrame *fa        = *pa;
    const VVCFrame *fb        = *pb;

    if (fa->poc != fb->poc)
        return fa->poc < fb->poc ? -1 : 1;

    return fa->layer_id - fb->layer_id;
}

static int queue_frame(VVCContext *s, AVFrame *frame, unsigned flags)
{
    if (!s->output_fifo) {
        s->output_fifo = av_container_fifo_alloc_avframe(0);
        if (!s->output_fifo)
            return AVERROR(ENOMEM);
    }

    frame->pkt_dts = s->avctx->internal->in_pkt->dts;

    return av_container_fifo_write(s->output_fifo, frame, flags);
}

static int output_layer_frame(VVCContext *s, VVCFrame *frame)
{
    AVFrame *out = frame->needs_fg ? frame->frame_grain : frame->frame;

    if (s->output_layer >= 0 && frame->layer_id != s->output_layer)
        return 0;

    if (frame->flags & VVC_FRAME_FLAG_CORRUPT)
        out->flags |= AV_FRAME_FLAG_CORRUPT;
    if (!(s->avctx->export_side_data & AV_CODEC_EXPORT_DATA_FILM_GRAIN))
        av_frame_remove_side_data(out, AV_FRAME_DATA_FILM_GRAIN_PARAMS);

    return queue_frame(s, out, AV_CONTAINER_FIFO_FLAG_REF);
}

enum BumpMode {
    BUMP_CAPACITY,  // C.5.2.2, after reference marking
    BUMP_REORDER,   // C.5.2.3, after storing the current picture
    BUMP_FLUSH,
};

static int output_frames(VVCContext *s, enum BumpMode mode, const VVCFrame *current)
{
    VVCFrame *frames[VVC_MAX_LAYERS * (VVC_MAX_DPB_SIZE + 1)];
    unsigned nb_frames     = 0;
    unsigned nb_dpb_frames = 0;
    int64_t latency_poc    = INT64_MIN;

    for (int id = 0; id < FF_ARRAY_ELEMS(s->layers); id++) {
        VVCLayerContext *layer = s->layers[id];
        VVCFrameContext *fc;

        if (!layer || !layer->nb_frames)
            continue;

        fc = last_frame_context(layer);
        for (int j = 0; j < FF_ARRAY_ELEMS(fc->DPB); j++) {
            VVCFrame *frame = &fc->DPB[j];
            if (!frame->flags || (mode == BUMP_CAPACITY && frame == current))
                continue;

            nb_dpb_frames++;
            if (!(frame->flags & VVC_FRAME_FLAG_OUTPUT))
                continue;

            frames[nb_frames++] = frame;
            if (mode == BUMP_REORDER && s->max_latency != UINT64_MAX) {
                if ((current->flags & VVC_FRAME_FLAG_OUTPUT) &&
                    (frame->poc > current->poc ||
                     (frame->poc == current->poc && frame->layer_id > current->layer_id)))
                    frame->pic_latency_count++;
                if (frame->pic_latency_count >= s->max_latency)
                    latency_poc = FFMAX(latency_poc, frame->poc);
            }
        }
    }

    if (mode == BUMP_CAPACITY && nb_dpb_frames < s->max_dpb)
        return 0;

    if (mode == BUMP_REORDER && nb_frames <= s->max_reorder && latency_poc == INT64_MIN)
        return 0;

    if (nb_frames > 1)
        qsort(frames, nb_frames, sizeof(*frames), compare_output_frames);

    // C.5.2.4: output all pictures with the lowest POC in layer order.
    for (unsigned i = 0; i < nb_frames;) {
        const int poc = frames[i]->poc;

        if (mode == BUMP_CAPACITY && nb_dpb_frames < s->max_dpb)
            break;

        if (mode == BUMP_REORDER && nb_frames - i <= s->max_reorder && poc > latency_poc)
            break;

        do {
            VVCFrame *frame = frames[i++];
            int ret         = output_layer_frame(s, frame);
            if (ret < 0)
                return ret;

            ff_vvc_unref_frame(last_frame_context(s->layers[frame->layer_id]),
                               frame, VVC_FRAME_FLAG_OUTPUT);
            if (!frame->flags)
                nb_dpb_frames--;
        } while (i < nb_frames && frames[i]->poc == poc);
    }

    return 0;
}

static int frame_start(VVCContext *s, VVCFrameContext *fc, SliceContext *sc)
{
    const VVCPH *ph                 = &fc->ps.ph;
    const H266RawSliceHeader *rsh   = sc->sh.r;
    int ret;

    // 8.3.1 Decoding process for picture order count
    if (!s->temporal_id && !ph->r->ph_non_ref_pic_flag && !(IS_RASL(s) || IS_RADL(s)))
        s->layer->poc_tid0 = ph->poc;

    fc->sei.picture_hash.present = 0;
    fc->sei.frame_field_info.present = 0;
    decode_prefix_sei(fc, s);

    if ((ret = ff_vvc_set_new_ref(s, fc, &fc->frame)) < 0)
        goto fail;

    ret = set_side_data(s, fc);
    if (ret < 0)
        goto fail;

    ret = check_film_grain(s, fc);
    if (ret < 0)
        goto fail;

    if (!s->multilayer) {
        if (!IS_IDR(s))
            ff_vvc_bump_frame(s, fc);

        av_frame_unref(fc->output_frame);

        /* Do not abort the current picture when outputting an earlier one
         * fails: decode and submit it, then report the error afterwards. */
        fc->output_error = ff_vvc_output_frame(s, fc, fc->output_frame,
                                               rsh->sh_no_output_of_prior_pics_flag, 0);
        if (fc->output_error < 0)
            av_frame_unref(fc->output_frame);
    }

    if ((ret = ff_vvc_frame_rpl(s, fc, sc)) < 0)
        goto fail;

    if (s->multilayer) {
        ret = output_frames(s, BUMP_CAPACITY, fc->ref);
        if (ret < 0)
            goto fail;
    }

    if ((ret = ff_vvc_frame_thread_init(fc)) < 0)
        goto fail;
    return 0;
fail:
    if (fc->ref)
        ff_vvc_unref_frame(fc, fc->ref, ~0);
    fc->ref = NULL;
    return ret;
}

static int slice_start(SliceContext *sc, VVCContext *s, VVCFrameContext *fc,
    const CodedBitstreamUnit *unit, const int is_first_slice)
{
    VVCSH *sh = &sc->sh;
    int ret;

    ret = ff_vvc_decode_sh(sh, &fc->ps, unit);
    if (ret < 0)
        return ret;

    if (is_first_slice) {
        ret = frame_start(s, fc, sc);
        if (ret < 0)
            return ret;
    } else if (fc->ref) {
        if (!IS_I(sh->r)) {
            ret = ff_vvc_slice_rpl(s, fc, sc);
            if (ret < 0) {
                av_log(fc->log_ctx, AV_LOG_WARNING,
                       "Error constructing the reference lists for the current slice.\n");
                return ret;
            }
        }
    } else {
        av_log(fc->log_ctx, AV_LOG_ERROR, "First slice in a frame missing.\n");
        return ret;
    }

    if (!IS_I(sh->r))
        smvd_ref_idx(fc, sc);

    return 0;
}

static enum AVPixelFormat get_hw_format(AVCodecContext *avctx, const VVCSPS *sps)
{
#define HWACCEL_MAX CONFIG_VVC_VAAPI_HWACCEL

    enum AVPixelFormat pix_fmts[HWACCEL_MAX + 2], *fmt = pix_fmts;

    switch (sps->pix_fmt) {
    case AV_PIX_FMT_YUV420P:
#if CONFIG_VVC_VAAPI_HWACCEL
        *fmt++ = AV_PIX_FMT_VAAPI;
#endif
        break;
    case AV_PIX_FMT_YUV420P10:
#if CONFIG_VVC_VAAPI_HWACCEL
        *fmt++ = AV_PIX_FMT_VAAPI;
#endif
        break;
    }

    *fmt++ = sps->pix_fmt;
    *fmt = AV_PIX_FMT_NONE;

    return ff_get_format(avctx, pix_fmts);
}

static enum AVPixelFormat get_format(VVCContext *s, const VVCSPS *sps)
{
    if (s->multilayer) {
        const enum AVPixelFormat pix_fmts[] = { sps->pix_fmt, AV_PIX_FMT_NONE };
        return ff_get_format(s->avctx, pix_fmts);
    }

    return get_hw_format(s->avctx, sps);
}

static int export_frame_params(VVCContext *s, const VVCFrameContext *fc)
{
    AVCodecContext *c = s->avctx;
    const VVCSPS *sps = fc->ps.sps;
    const VVCPPS *pps = fc->ps.pps;

    if (c->sw_pix_fmt != sps->pix_fmt || c->coded_width != pps->width ||
        c->coded_height != pps->height || s->format_multilayer != s->multilayer) {
        c->coded_width  = pps->width;
        c->coded_height = pps->height;
        c->sw_pix_fmt   = sps->pix_fmt;
        c->pix_fmt      = get_format(s, sps);
        if (c->pix_fmt < 0)
            return AVERROR_INVALIDDATA;
        s->format_multilayer = s->multilayer;
    }

    c->width  = pps->width  - ((pps->r->pps_conf_win_left_offset + pps->r->pps_conf_win_right_offset) << sps->hshift[CHROMA]);
    c->height = pps->height - ((pps->r->pps_conf_win_top_offset + pps->r->pps_conf_win_bottom_offset) << sps->vshift[CHROMA]);

    return 0;
}

static int frame_setup(VVCFrameContext *fc, VVCContext *s)
{
    int ret = ff_vvc_decode_frame_ps(fc, s);
    if (ret < 0)
        return ret;

    ret = frame_context_setup(fc, s);
    if (ret < 0)
        return ret;

    ret = export_frame_params(s, fc);
    if (ret < 0)
        return ret;

    return 0;
}

static int decode_slice(VVCContext *s, VVCFrameContext *fc, AVBufferRef *buf_ref,
                        const H2645NAL *nal, const CodedBitstreamUnit *unit)
{
    int ret;
    SliceContext *sc;
    const int is_first_slice = !fc->nb_slices;

    if (fc->nb_slices >= VVC_MAX_SLICES)
        return AVERROR_INVALIDDATA;

    ret = slices_realloc(fc);
    if (ret < 0)
        return ret;

    sc = fc->slices[fc->nb_slices];
    av_refstruct_replace(&sc->ref, unit->content_ref);

    if (is_first_slice) {
        s->vcl_unit_type = ff_vvc_get_picture_nal_unit_type(s->cbc, unit->content, s->pu_start, s->pu_end);
        s->temporal_id   = nal->temporal_id;

        ret = frame_setup(fc, s);
        if (ret < 0)
            return ret;
    } else {
        const H266RawSlice *first = fc->slices[0]->ref;
        const H266RawSlice *slice = sc->ref;

        if (slice->ph != first->ph || slice->pps != first->pps) {
            av_log(fc->log_ctx, AV_LOG_ERROR,
                   "Slice does not use the PH and PPS of the first slice.\n");
            return AVERROR_INVALIDDATA;
        }
    }

    ret = slice_start(sc, s, fc, unit, is_first_slice);
    if (ret < 0)
        return ret;

    ret = slice_init_entry_points(sc, fc, nal, unit);
    if (ret < 0)
        return ret;

    if (s->avctx->hwaccel) {
        if (is_first_slice) {
            ret = FF_HW_CALL(s->avctx, start_frame, buf_ref, NULL, 0);
            if (ret < 0)
                return ret;
        }

        ret = FF_HW_CALL(s->avctx, decode_slice,
                         nal->raw_data, nal->raw_size);
        if (ret < 0)
            return ret;
    }

    fc->nb_slices++;

    return 0;
}

static void decode_opi(VVCContext *s, const H266RawOPI *opi)
{
    if (opi->opi_ols_info_present_flag && s->target_ols < 0) {
        s->ols         = opi->opi_ols_idx;
        s->opi_changed = 1;
    }

    if (opi->opi_htid_info_present_flag) {
        s->htid          = FFMAX(opi->opi_htid_plus1 - 1, 0);
        s->htid_from_opi = 1;
        s->opi_changed   = 1;
    }
}

static int decode_nal_unit(VVCContext *s, VVCFrameContext *fc, AVBufferRef *buf_ref,
                           const H2645NAL *nal, const CodedBitstreamUnit *unit)
{
    const int layer_id = nal->nuh_layer_id;
    int ret;

    switch (unit->type) {
    case VVC_VPS_NUT:
    case VVC_SPS_NUT:
    case VVC_PPS_NUT:
        /* vps, sps, sps cached by s->cbc */
        break;
    case VVC_OPI_NUT:
        decode_opi(s, unit->content);
        break;
    case VVC_EOS_NUT:
        s->au_eos |= UINT64_C(1) << layer_id;
        if (s->layers[layer_id])
            s->layers[layer_id]->eos = 1;
        break;
    case VVC_EOB_NUT:
        s->au_eos = UINT64_MAX;
        for (int i = 0; i < FF_ARRAY_ELEMS(s->layers); i++) {
            if (s->layers[i])
                s->layers[i]->eos = 1;
        }
        break;
    case VVC_TRAIL_NUT:
    case VVC_STSA_NUT:
    case VVC_RADL_NUT:
    case VVC_RASL_NUT:
    case VVC_IDR_W_RADL:
    case VVC_IDR_N_LP:
    case VVC_CRA_NUT:
    case VVC_GDR_NUT:
        if (fc) {
            ret = decode_slice(s, fc, buf_ref, nal, unit);
            if (ret < 0)
                return ret;
        }
        break;
    case VVC_PREFIX_APS_NUT:
    case VVC_SUFFIX_APS_NUT:
        ret = ff_vvc_decode_aps(&s->ps, unit);
        if (ret < 0)
            return ret;
        break;
    case VVC_PREFIX_SEI_NUT:
        /* handle by decode_prefix_sei() */
        break;

    case VVC_SUFFIX_SEI_NUT:
        /* SEI does not affect decoding, so we ignore the return value*/
        if (fc && fc->layer_id == layer_id)
            ff_vvc_sei_decode(&fc->sei, unit->content_ref, fc);
        break;
    }

    return 0;
}

static int is_slice_nal_unit(int type)
{
    return type <= VVC_RASL_NUT || (type >= VVC_IDR_W_RADL && type <= VVC_GDR_NUT);
}

static int decode_nal_units(VVCContext *s, VVCFrameContext *fc, AVBufferRef *buf_ref,
                            int start, int end, int layer_id)
{
    const CodedBitstreamH266Context *h266 = s->cbc->priv_data;
    const CodedBitstreamFragment *frame   = &s->current_frame;
    int ret;

    for (; start < end; start++) {
        const H2645NAL *nal            = h266->common.read_packet.nals + start;
        const CodedBitstreamUnit *unit = frame->units + start;

        if (nal->nuh_layer_id != layer_id && is_slice_nal_unit(unit->type))
            break;

        ret = decode_nal_unit(s, fc, buf_ref, nal, unit);
        if (ret < 0)
            return ret;
    }

    return start;
}

static int frame_end(VVCContext *s, VVCFrameContext *fc)
{
    const AVFilmGrainParams *fgp;
    int ret;

    if (fc->ref->needs_fg) {
        av_assert0(fc->ref->frame_grain->buf[0]);
        fgp = av_film_grain_params_select(fc->ref->frame);
        switch (fgp->type) {
        case AV_FILM_GRAIN_PARAMS_NONE:
            av_assert0(0);
            return AVERROR_BUG;
        case AV_FILM_GRAIN_PARAMS_H274:
            ret = ff_h274_apply_film_grain(fc->ref->frame_grain, fc->ref->frame, fgp);
            if (ret < 0)
                return ret;
            break;
        case AV_FILM_GRAIN_PARAMS_AV1:
            ret = ff_aom_apply_film_grain(fc->ref->frame_grain, fc->ref->frame, fgp);
            if (ret < 0)
                return ret;
            break;
        }
    }

    if (!s->avctx->hwaccel && s->avctx->err_recognition & AV_EF_CRCCHECK) {
        VVCSEI *sei = &fc->sei;
        if (sei->picture_hash.present) {
            ret = ff_h274_hash_init(&s->hash_ctx, sei->picture_hash.hash_type);
            if (ret < 0)
                return ret;

            ret = ff_h274_hash_verify(s->hash_ctx, &sei->picture_hash, fc->ref->frame, fc->ps.pps->width, fc->ps.pps->height);
            av_log(s->avctx, ret < 0 ? AV_LOG_ERROR : AV_LOG_DEBUG,
                "Verifying checksum for frame with decode_order %d: %s\n",
                (int)fc->decode_order, ret < 0 ? "incorrect": "correct");
            if (ret < 0 && (s->avctx->err_recognition & AV_EF_EXPLODE))
                return ret;
        }
    }

    return 0;
}

static int wait_delayed_frame(VVCContext *s, AVFrame *output)
{
    VVCLayerContext *l       = s->layer;
    VVCFrameContext *delayed = ff_vvc_get_frame_context(l, l->nb_frames - l->nb_delayed);
    int ret                  = ff_vvc_frame_wait(s, delayed);

    if (!ret) {
        ret = frame_end(s, delayed);
        if (ret >= 0 && delayed->output_error < 0)
            ret = delayed->output_error;
        if (ret >= 0 && output && delayed->output_frame->buf[0])
            av_frame_move_ref(output, delayed->output_frame);
    }
    ff_vvc_mv_pages_free(delayed);
    l->nb_delayed--;

    return ret;
}

static int submit_frame(VVCContext *s, VVCFrameContext *fc, AVFrame *output)
{
    VVCLayerContext *l = s->layer;
    int ret;

    if (s->avctx->hwaccel) {
        if ((ret = FF_HW_SIMPLE_CALL(s->avctx, end_frame)) < 0) {
            av_log(s->avctx, AV_LOG_ERROR,
                   "Hardware accelerator failed to decode picture\n");
            ff_vvc_unref_frame(fc, fc->ref, ~0);
            return ret;
        }
    } else {
        if ((ret = ff_vvc_frame_submit(s, fc)) < 0) {
            ff_vvc_report_frame_finished(fc->ref);
            return ret;
        }
    }

    l->nb_frames++;
    l->nb_delayed++;

    if (l->nb_delayed >= l->nb_fcs || s->avctx->hwaccel)
        return wait_delayed_frame(s, output);

    return 0;
}

static int get_decoded_frame(VVCContext *s, AVFrame *output, int discard)
{
    VVCLayerContext *l = s->layer;
    int ret;

    if (!l || !l->nb_frames)
        return AVERROR_EOF;

    while (l->nb_delayed) {
        ret = wait_delayed_frame(s, output);
        if (ret < 0)
            return ret;
        if (output->buf[0])
            goto output_frame;
    }

    // C.5.2.2: only pictures still waiting in the DPB may be discarded.
    if (discard)
        return AVERROR_EOF;

    ret = ff_vvc_output_frame(s, last_frame_context(l), output, 0, 1);
    if (ret <= 0)
        return ret < 0 ? ret : AVERROR_EOF;

output_frame:
    output->pkt_dts = AV_NOPTS_VALUE;

    return 0;
}

static av_cold void layer_free(VVCLayerContext *layer)
{
    for (int i = 0; i < layer->nb_fcs; i++)
        frame_context_free(&layer->fcs[i]);

    av_freep(&layer->fcs);
    av_free(layer);
}

static int layer_alloc(VVCContext *s, unsigned layer_id)
{
    VVCLayerContext *layer = av_mallocz(sizeof(*layer));
    int ret;

    if (!layer)
        return AVERROR(ENOMEM);

    // Finish each multilayer picture before another layer uses it as a reference.
    layer->nb_fcs = s->multilayer ? 1 : s->frame_delay;
    layer->fcs    = av_calloc(layer->nb_fcs, sizeof(*layer->fcs));
    if (!layer->fcs) {
        av_free(layer);
        return AVERROR(ENOMEM);
    }

    layer->eos                    = 1;
    layer->gdr_recovery_point_poc = INT64_MIN;

    for (int i = 0; i < layer->nb_fcs; i++) {
        VVCFrameContext *fc = &layer->fcs[i];

        fc->layer_id = layer_id;
        ret = frame_context_init(fc, s);
        if (ret < 0) {
            layer_free(layer);
            return ret;
        }
    }

    s->layers[layer_id] = layer;

    return 0;
}

static int drain_layers(VVCContext *s, int discard)
{
    AVFrame *frame;
    int ret;

    if (s->multilayer)
        return discard ? 0 : output_frames(s, BUMP_FLUSH, NULL);
    if (!s->layer || (discard && !s->layer->nb_delayed))
        return 0;

    frame = av_frame_alloc();
    if (!frame)
        return AVERROR(ENOMEM);

    while ((ret = get_decoded_frame(s, frame, discard)) >= 0) {
        ret = queue_frame(s, frame, 0);
        if (ret < 0)
            break;
    }

    av_frame_free(&frame);

    return ret == AVERROR_EOF ? 0 : ret;
}

static void reset_layer(VVCLayerContext *layer)
{
    for (int i = 0; i < layer->nb_fcs; i++) {
        ff_vvc_sei_reset(&layer->fcs[i].sei);
        ff_vvc_flush_dpb(&layer->fcs[i]);
    }

    layer->sps_id_used                    = 0;
    layer->eos                            = 1;
    layer->poc_tid0                       = 0;
    layer->no_output_before_recovery_flag = 0;
    layer->gdr_recovery_point_poc         = INT64_MIN;
}

static int update_dpb(VVCContext *s, uint64_t decode, uint64_t clvss_layers, int discard)
{
    int ret;

    // 7.4.2.4.2: check for a CVSS AU using the incoming OLS.
    if (decode & ~clvss_layers)
        return decode != s->decode_layers ? drain_layers(s, 0) : 0;

    ret = drain_layers(s, discard);
    if (ret < 0)
        return ret;

    for (int id = 0; id < FF_ARRAY_ELEMS(s->layers); id++) {
        VVCLayerContext *layer = s->layers[id];

        if (layer && layer->nb_frames)
            ff_vvc_flush_dpb(last_frame_context(layer));
    }

    return 0;
}

static int select_ols(const VVCContext *s, const H266RawVPS *vps)
{
    int ols = 0;
    int best_score = 0;

    if (s->ols >= 0)
        return s->ols;

    if (!vps)
        return 0;

    // 8.1.1: select the OLS with the most included, then output, layers.
    for (int i = 0; i < vps->total_num_olss; i++) {
        const int nb_layers        = av_popcount64(vps->ols_layers[i]);
        const int nb_output_layers = av_popcount64(vps->ols_output_layers[i]);
        const int score            = VVC_MAX_LAYERS * nb_layers + nb_output_layers;

        if (score > best_score) {
            best_score = score;
            ols        = i;
        }
    }

    return ols;
}

static int setup_layers(VVCContext *s, const H266RawSlice *slice, uint64_t clvss_layers)
{
    const H266RawSPS *sps = slice->sps;
    const H266RawVPS *vps = slice->vps;
    const int discard     = slice->header.sh_no_output_of_prior_pics_flag;
    uint64_t decode       = 0;
    uint64_t output       = 0;
    int multilayer        = 0;
    int max_reorder       = 0;
    int max_dpb           = 0;
    uint64_t max_latency  = UINT64_MAX;
    int htid              = s->htid;
    int ols, ret;

    if (vps && s->vps == vps && !s->opi_changed)
        return clvss_layers ? update_dpb(s, s->decode_layers, clvss_layers, discard) : 0;

    ols = select_ols(s, vps);
    if (vps) {
        uint8_t required[VVC_MAX_LAYERS] = { 0 };
        uint64_t ols_layers, ols_output;
        int ptl_idx, multi_layer_idx;

        if (ols >= vps->total_num_olss || !vps->ols_output_layers[ols]) {
            av_log(s->avctx, AV_LOG_ERROR, "Invalid target OLS %d.\n", ols);
            return AVERROR_INVALIDDATA;
        }

        if (s->avctx->strict_std_compliance >= FF_COMPLIANCE_STRICT) {
            for (int i = 0; i < vps->total_num_olss; i++) {
                if (!vps->ols_output_layers[i]) {
                    av_log(s->avctx, AV_LOG_ERROR, "OLS %d has no output layers.\n", i);
                    return AVERROR_INVALIDDATA;
                }
            }
        }

        ols_layers      = vps->ols_layers[ols];
        ols_output      = vps->ols_output_layers[ols];
        ptl_idx         = vps->vps_ols_ptl_idx[ols];
        multi_layer_idx = vps->multi_layer_ols_idx[ols];
        multilayer      = multi_layer_idx != UINT16_MAX;

        if (htid < 0)
            htid = vps->vps_ptl_max_tid[ptl_idx];

        if (multilayer && !vps->vps_profile_tier_level[ptl_idx].ptl_multilayer_enabled_flag) {
            const int strict = s->avctx->strict_std_compliance >= FF_COMPLIANCE_STRICT;

            av_log(s->avctx, strict ? AV_LOG_ERROR : AV_LOG_WARNING,
                   "OLS %d includes multiple layers with ptl_multilayer_enabled_flag=0.\n", ols);
            if (strict)
                return AVERROR_INVALIDDATA;
        }

        for (int i = vps->vps_max_layers_minus1; i >= 0; i--) {
            const uint64_t mask = UINT64_C(1) << i;
            const int id = vps->vps_layer_id[i];

            if (ols_output & mask) {
                output |= UINT64_C(1) << id;
                required[i] = htid + 1;
            }

            if (!(ols_layers & mask))
                continue;

            decode |= UINT64_C(1) << id;
            s->num_sublayers_in_layer[id] = required[i];

            for (int j = 0; j < i; j++) {
                if (vps->vps_direct_ref_layer_flag[i][j]) {
                    const int max_tid_plus1 = vps->vps_max_tid_il_ref_pics_plus1[i][j];
                    const int nb_sublayers  = FFMIN(required[i], max_tid_plus1);

                    required[j] = FFMAX(required[j], nb_sublayers);
                }
            }
        }

        if (multilayer) {
            const int dpb_idx            = vps->vps_ols_dpb_params_idx[multi_layer_idx];
            const H266DpbParameters *dpb = &vps->vps_dpb_params[dpb_idx];
            int tid                      = vps->vps_dpb_max_tid[dpb_idx];

            if (vps->vps_sublayer_dpb_params_present_flag)
                tid = FFMIN(htid, tid);

            max_reorder = dpb->dpb_max_num_reorder_pics[tid];
            max_dpb     = dpb->dpb_max_dec_pic_buffering_minus1[tid] + 1;
            if (dpb->dpb_max_latency_increase_plus1[tid])
                max_latency = (uint64_t)max_reorder + dpb->dpb_max_latency_increase_plus1[tid] - 1;
        }
    } else {
        const int id = sps->nal_unit_header.nuh_layer_id;

        if (ols > 0)
            return AVERROR_INVALIDDATA;

        if (!s->htid_from_opi)
            htid = FFMAX(htid, sps->sps_max_sublayers_minus1);

        decode = UINT64_C(1) << id;
        output = decode;
        s->num_sublayers_in_layer[id] = htid + 1;
    }

    if (s->output_layer >= 0 && !(output & (UINT64_C(1) << s->output_layer))) {
        av_log(s->avctx, AV_LOG_ERROR, "Layer %d is not an output layer of OLS %d.\n",
               s->output_layer, ols);
        return AVERROR(EINVAL);
    }

    if (s->decode_layers) {
        ret = update_dpb(s, decode, clvss_layers, discard);
        if (ret < 0)
            return ret;
    }

    if (s->decode_layers && s->decode_layers != decode) {
        for (int i = 0; i < FF_ARRAY_ELEMS(s->layers); i++) {
            if (s->layers[i] &&
                (s->multilayer != multilayer || !(decode & (UINT64_C(1) << i)))) {
                layer_free(s->layers[i]);
                s->layers[i] = NULL;
            }
        }
        s->layer = NULL;
    }

    av_refstruct_replace(&s->vps, vps);
    s->ols           = ols;
    s->htid          = htid;
    s->decode_layers = decode;
    s->output_layers = output;
    s->multilayer    = multilayer;
    s->max_reorder   = max_reorder;
    s->max_dpb       = max_dpb;
    s->max_latency   = max_latency;
    s->opi_changed   = 0;

    av_log(s->avctx, AV_LOG_DEBUG,
           "VVC OLS %d, Htid %d, decode/output layer masks %"PRIx64"/%"PRIx64".\n",
           ols, htid, decode, output);

    return 0;
}

static int finish_layer(VVCContext *s, VVCFrameContext *fc, AVFrame *output)
{
    int ret;

    if (!fc || !fc->ft || !fc->ref)
        return 0;

    ret = submit_frame(s, fc, s->multilayer ? NULL : output);
    if (ret < 0) {
        if (s->multilayer)
            ff_vvc_unref_frame(fc, fc->ref, ~0);
        return ret;
    }

    if (s->multilayer) {
        s->au_refs[fc->layer_id] = fc->ref;
        return output_frames(s, BUMP_REORDER, fc->ref);
    }

    return 0;
}

static int can_reuse_layer(const VVCContext *s, const H266RawSlice *slice, int layer_id)
{
    const H266RawSPS *sps = slice->sps;

    if (!s->layers[layer_id] || s->vps != slice->vps || s->opi_changed)
        return 0;

    // A concatenated VPS-less sequence can have more temporal sublayers.
    return slice->vps || (layer_id == sps->nal_unit_header.nuh_layer_id &&
                          (s->htid_from_opi || s->htid >= sps->sps_max_sublayers_minus1));
}

static av_noinline int select_layer(VVCContext *s, int prev_layer, const H2645NAL *nal,
                                    const H266RawSlice *slice, uint64_t clvss_layers)
{
    const H266RawPPS *pps          = slice->pps;
    const H266RawPictureHeader *ph = slice->ph;
    const H266RawVPS *vps          = slice->vps;
    const int layer_id             = nal->nuh_layer_id;
    int num_sublayers;
    int ret;

    if (layer_id <= prev_layer)
        return AVERROR_INVALIDDATA;

    if (prev_layer < 0) {
        ret = setup_layers(s, slice, clvss_layers);
        if (ret < 0)
            return ret;
    } else if (s->vps != vps) {
        return AVERROR_INVALIDDATA;
    }

    if (!(s->decode_layers & (UINT64_C(1) << layer_id)))
        return 0;

    // C.6: a layer that needs none of its sublayers still keeps its IRAP
    // pictures and its GDR pictures with ph_recovery_poc_cnt equal to 0.
    num_sublayers = s->num_sublayers_in_layer[layer_id];
    if (nal->temporal_id >= num_sublayers) {
        const int is_irap = nal->type == VVC_IDR_W_RADL || nal->type == VVC_IDR_N_LP ||
                            nal->type == VVC_CRA_NUT;
        const int is_recovery_gdr = nal->type == VVC_GDR_NUT && !ph->ph_recovery_poc_cnt;

        if (num_sublayers || pps->pps_mixed_nalu_types_in_pic_flag)
            return 0;

        if (!is_irap && !is_recovery_gdr)
            return 0;
    }

    if (!s->layers[layer_id]) {
        ret = layer_alloc(s, layer_id);
        if (ret < 0)
            return ret;
    }

    s->layer = s->layers[layer_id];

    return 1;
}

static VVCFrameContext *next_frame_context(VVCLayerContext *l)
{
    VVCFrameContext *fc = ff_vvc_get_frame_context(l, l->nb_frames);

    l->last_eos = l->eos;
    l->eos      = 0;

    fc->nb_slices    = 0;
    fc->decode_order = l->nb_frames;
    fc->ref          = NULL;

    return fc;
}

// Keep the CLVSS layer mask until the OPI, if present, has been parsed.
static uint64_t start_access_unit(VVCContext *s, const H266RawSlice *slice,
                                  int multilayer_stream, int *prev_layer)
{
    const int layer_id       = slice->header.nal_unit_header.nuh_layer_id;
    const VVCLayerContext *l = s->layers[layer_id];
    const uint64_t mask      = UINT64_C(1) << layer_id;
    const int type           = ff_vvc_get_picture_nal_unit_type(s->cbc, slice, s->pu_start, s->pu_end);
    const int eos            = multilayer_stream ? !!(s->au_eos & mask) : !l || l->eos;
    const int is_idr         = type == VVC_IDR_W_RADL || type == VVC_IDR_N_LP;
    const int is_cra_or_gdr  = type == VVC_CRA_NUT || type == VVC_GDR_NUT;
    const int is_clvss       = is_idr || (is_cra_or_gdr && eos);
    uint64_t clvss_layers    = 0;

    if (multilayer_stream) {
        const CodedBitstreamUnit *first = &s->current_frame.units[s->pu_start];
        const H266RawAUD *aud           = first->type == VVC_AUD_NUT ? first->content : NULL;

        // 7.4.2.2 and 7.4.2.4.3: all pictures of an IRAP or GDR AU
        // have the same NAL unit type and an AUD is mandatory.
        if (aud && aud->aud_irap_or_gdr_flag) {
            if (is_idr)
                clvss_layers = UINT64_MAX;
            else if (is_cra_or_gdr)
                clvss_layers = s->au_eos;
        }

        s->au_eos &= ~mask;
        if (!ff_vvc_is_au_start(&s->au, slice, type, !!aud, is_clvss))
            return 0;
    } else {
        s->au.layers = 0;
        if (is_clvss)
            clvss_layers = mask;
    }

    *prev_layer = -1;
    memset(s->au_refs, 0, sizeof(s->au_refs));

    return clvss_layers;
}

static int vvc_decode_frame(VVCContext *s, AVFrame *output, const AVPacket *pkt, int first_slice)
{
    const CodedBitstreamH266Context *h266 = s->cbc->priv_data;
    const H2645NAL *nals                  = h266->common.read_packet.nals;
    const CodedBitstreamUnit *units       = s->current_frame.units;
    const H266RawSlice *slice             = units[first_slice].content;
    const int multilayer_stream           = slice->vps && slice->vps->vps_max_layers_minus1;
    uint64_t clvss_layers                 = 0;
    int start                             = first_slice;
    int layer_id                          = s->au.layers ? s->au.last_layer : -1;
    int ret;

    if (multilayer_stream || s->au.layers)
        clvss_layers = start_access_unit(s, slice, multilayer_stream, &layer_id);

    if (s->pu_start < first_slice) {
        ret = decode_nal_units(s, NULL, pkt->buf, s->pu_start, first_slice, -1);
        if (ret < 0)
            return ret;
    }

    do {
        const H2645NAL *nal = nals + start;
        VVCFrameContext *fc = NULL;

        if (!multilayer_stream && can_reuse_layer(s, slice, nal->nuh_layer_id))
            ret = nal->temporal_id <= s->htid;
        else
            ret = select_layer(s, layer_id, nal, units[start].content, clvss_layers);
        if (ret < 0)
            return ret;
        if (ret)
            fc = next_frame_context(s->layer);

        layer_id = nal->nuh_layer_id;
        ret = decode_nal_units(s, fc, pkt->buf, start, s->pu_end, layer_id);
        if (ret >= 0 && !multilayer_stream && ret != s->pu_end)
            ret = AVERROR_INVALIDDATA;
        if (ret < 0) {
            if (fc && fc->ref) {
                ff_vvc_report_frame_finished(fc->ref);
                ff_vvc_unref_frame(fc, fc->ref, ~0);
            }
            return ret;
        }
        start = ret;

        ret = finish_layer(s, fc, output);
        if (ret < 0)
            return ret;
    } while (start < s->pu_end);

    if (output->buf[0])
        output->pkt_dts = pkt->dts;

    return 0;
}

static int starts_picture_unit(const CodedBitstreamUnit *unit, int is_slice)
{
    if (is_slice) {
        const H266RawSlice *slice = unit->content;
        return slice->header.sh_picture_header_in_slice_header_flag;
    }

    switch (unit->type) {
    case VVC_OPI_NUT:
    case VVC_DCI_NUT:
    case VVC_VPS_NUT:
    case VVC_SPS_NUT:
    case VVC_PPS_NUT:
    case VVC_PREFIX_APS_NUT:
    case VVC_PH_NUT:
    case VVC_AUD_NUT:
        return 1;
    default:
        return 0;
    }
}

static int find_picture_end(const CodedBitstreamFragment *au, int start, int *first_slice)
{
    int prefix = -1;
    int end;

    *first_slice = -1;
    for (end = start; end < au->nb_units; end++) {
        const CodedBitstreamUnit *unit = &au->units[end];
        const int is_slice             = is_slice_nal_unit(unit->type);

        if (*first_slice >= 0 && starts_picture_unit(unit, is_slice))
            break;
        if (is_slice) {
            if (*first_slice < 0)
                *first_slice = end;
            prefix = -1;
        } else if (*first_slice >= 0 && prefix < 0 &&
                   (unit->type == VVC_PREFIX_SEI_NUT || unit->type == VVC_RSV_NVCL_26 ||
                    unit->type == VVC_UNSPEC_28 || unit->type == VVC_UNSPEC_29)) {
            // 7.4.2.4.4: these NAL units may also occur between slices.
            prefix = end;
        }
    }

    return prefix >= 0 ? prefix : end;
}

static int drain_decoder(VVCContext *s, AVFrame *output)
{
    int ret;

    if (!s->multilayer)
        return get_decoded_frame(s, output, 0);

    s->au.layers = 0;
    ret = output_frames(s, BUMP_FLUSH, NULL);
    if (ret < 0)
        return ret;

    if (s->output_fifo && av_container_fifo_can_read(s->output_fifo))
        return av_container_fifo_read(s->output_fifo, output, 0);

    return AVERROR_EOF;
}

static int vvc_receive_frame(AVCodecContext *avctx, AVFrame *output)
{
    VVCContext *s              = avctx->priv_data;
    AVPacket *pkt              = avctx->internal->in_pkt;
    CodedBitstreamFragment *au = &s->current_frame;
    int ret;

    if (s->output_fifo && av_container_fifo_can_read(s->output_fifo))
        return av_container_fifo_read(s->output_fifo, output, 0);

    for (;;) {
        const int start = s->next_nal;
        int first_slice, end;

        if (!start) {
            av_packet_unref(pkt);
            ret = ff_decode_get_packet(avctx, pkt);
            if (ret == AVERROR_EOF)
                return drain_decoder(s, output);
            if (ret < 0)
                return ret;

            ff_cbs_fragment_reset(au);
            ret = ff_cbs_read_packet(s->cbc, au, pkt);
            if (ret < 0)
                goto fail;
        }

        end         = find_picture_end(au, start, &first_slice);
        s->pu_start = start;
        s->pu_end   = end;
        s->next_nal = end < au->nb_units ? end : 0;

        if (first_slice < 0 || !au->units[first_slice].content)
            ret = decode_nal_units(s, NULL, pkt->buf, start, end, -1);
        else
            ret = vvc_decode_frame(s, output, pkt, first_slice);
        if (ret < 0)
            goto fail;

        if (s->output_fifo && av_container_fifo_can_read(s->output_fifo)) {
            if (output->buf[0]) {
                ret = queue_frame(s, output, 0);
                if (ret < 0) {
                    av_frame_unref(output);
                    goto fail;
                }
            }
            return av_container_fifo_read(s->output_fifo, output, 0);
        }
        if (output->buf[0])
            return 0;
    }

fail:
    s->au.layers = 0;
    s->next_nal  = 0;

    av_log(avctx, AV_LOG_WARNING, "Failed decoding VVC NAL unit.\n");

    return ret;
}

static av_cold void vvc_decode_flush(AVCodecContext *avctx)
{
    VVCContext *s = avctx->priv_data;

    for (int i = 0; i < FF_ARRAY_ELEMS(s->layers); i++) {
        VVCLayerContext *layer = s->layers[i];

        if (!layer)
            continue;

        s->layer = layer;
        while (layer->nb_delayed)
            wait_delayed_frame(s, NULL);

        reset_layer(layer);
    }

    if (s->output_fifo)
        av_container_fifo_drain(s->output_fifo, av_container_fifo_can_read(s->output_fifo));

    s->au       = (H266AUContext) { 0 };
    s->au_eos   = UINT64_MAX;
    s->next_nal = 0;

    s->ols           = s->initial_ols;
    s->htid          = s->initial_htid;
    s->htid_from_opi = s->initial_htid >= 0;
    s->opi_changed   = 1;
}

static av_cold int vvc_decode_free(AVCodecContext *avctx)
{
    VVCContext *s = avctx->priv_data;

    vvc_decode_flush(avctx);
    ff_vvc_executor_free(&s->executor);
    ff_h274_hash_freep(&s->hash_ctx);

    for (int i = 0; i < FF_ARRAY_ELEMS(s->layers); i++) {
        if (s->layers[i])
            layer_free(s->layers[i]);
    }

    av_container_fifo_free(&s->output_fifo);
    av_refstruct_unref(&s->vps);
    ff_cbs_fragment_free(&s->current_frame);
    ff_vvc_ps_uninit(&s->ps);
    ff_cbs_close(&s->cbc);

    return 0;
}

static av_cold void init_default_scale_m(void)
{
    memset(&ff_vvc_default_scale_m, 16, sizeof(ff_vvc_default_scale_m));
}

#define VVC_MAX_DELAYED_FRAMES 16
static av_cold int vvc_decode_init(AVCodecContext *avctx)
{
    VVCContext *s                  = avctx->priv_data;
    static AVOnce init_static_once = AV_ONCE_INIT;
    const int cpu_count            = av_cpu_count();
    const int delayed              = FFMIN(cpu_count, VVC_MAX_DELAYED_FRAMES);
    int thread_count               = avctx->thread_count ? avctx->thread_count : delayed;
    int ret;

    s->avctx  = avctx;
    s->ols    = s->target_ols;
    s->htid   = -1;
    s->au_eos = UINT64_MAX;

    ret = ff_cbs_init(&s->cbc, AV_CODEC_ID_VVC, avctx);
    if (ret)
        return ret;

    if (avctx->extradata_size > 0 && avctx->extradata) {
        ret = ff_cbs_read_extradata_from_codec(s->cbc, &s->current_frame, avctx);
        if (ret < 0)
            return ret;

        for (int i = 0; i < s->current_frame.nb_units; i++) {
            const CodedBitstreamUnit *unit = &s->current_frame.units[i];
            if (unit->type == VVC_OPI_NUT)
                decode_opi(s, unit->content);
        }
    }

    s->initial_ols  = s->ols;
    s->initial_htid = s->htid;
    s->frame_delay  = (avctx->flags & AV_CODEC_FLAG_LOW_DELAY) ? 1 : delayed;

    if (thread_count == 1)
        thread_count = 0;
    s->executor = ff_vvc_executor_alloc(s, thread_count);
    if (!s->executor)
        return AVERROR(ENOMEM);

    ff_thread_once(&init_static_once, init_default_scale_m);

    return 0;
}

#define OFFSET(x) offsetof(VVCContext, x)
#define VD AV_OPT_FLAG_VIDEO_PARAM | AV_OPT_FLAG_DECODING_PARAM

static const AVOption vvc_options[] = {
    { "target_ols",   "Index of the output layer set to decode (-1: from the OPI or VPS)",
        OFFSET(target_ols),   AV_OPT_TYPE_INT, { .i64 = -1 }, -1, VVC_MAX_TOTAL_NUM_OLSS - 1, VD },
    { "output_layer", "nuh_layer_id of the only layer to output (-1: all output layers)",
        OFFSET(output_layer), AV_OPT_TYPE_INT, { .i64 = -1 }, -1, VVC_MAX_LAYERS - 1,         VD },
    { NULL },
};

static const AVClass vvc_decoder_class = {
    .class_name = "VVC decoder",
    .item_name  = av_default_item_name,
    .option     = vvc_options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFCodec ff_vvc_decoder = {
    .p.name         = "vvc",
    .p.long_name    = NULL_IF_CONFIG_SMALL("VVC (Versatile Video Coding)"),
    .p.type         = AVMEDIA_TYPE_VIDEO,
    .p.id           = AV_CODEC_ID_VVC,
    .p.priv_class   = &vvc_decoder_class,
    .priv_data_size = sizeof(VVCContext),
    .init           = vvc_decode_init,
    .close          = vvc_decode_free,
    FF_CODEC_RECEIVE_FRAME_CB(vvc_receive_frame),
    .flush          = vvc_decode_flush,
    .p.capabilities = AV_CODEC_CAP_DR1 | AV_CODEC_CAP_DELAY | AV_CODEC_CAP_OTHER_THREADS,
    .caps_internal  = FF_CODEC_CAP_EXPORTS_CROPPING | FF_CODEC_CAP_INIT_CLEANUP |
                      FF_CODEC_CAP_AUTO_THREADS,
    .p.profiles     = NULL_IF_CONFIG_SMALL(ff_vvc_profiles),
    .hw_configs     = (const AVCodecHWConfigInternal *const []) {
#if CONFIG_VVC_VAAPI_HWACCEL
                    HWACCEL_VAAPI(vvc),
#endif
    NULL
    },
};
