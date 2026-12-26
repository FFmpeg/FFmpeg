/*
 * VVC motion vector decoder
 *
 * Copyright (C) 2023 Nuo Mi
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

#ifndef AVCODEC_VVC_MVS_H
#define AVCODEC_VVC_MVS_H

#include "ctu.h"

#define VVC_MV_BITS 18

void ff_vvc_wrap_mv(Mv *mv);
void ff_vvc_mv_scale(Mv *dst, const Mv *src, int td, int tb);
void ff_vvc_luma_mv_merge_mode(VVCLocalContext *lc, int merge_idx, int ciip_flag, MvField *mv);
void ff_vvc_luma_mv_merge_gpm(VVCLocalContext *lc, const int merge_gpm_idx[2], MvField *mv);
int ff_vvc_luma_mv_merge_ibc(VVCLocalContext *lc, int merge_idx, Mv *mv);
void ff_vvc_mvp(VVCLocalContext *lc, const int *mvp_lx_flag, const int amvr_shift,  MotionInfo *mi);
int ff_vvc_mvp_ibc(VVCLocalContext *lc, int mvp_l0_flag, int amvr_shift, Mv *mv);
void ff_vvc_sb_mv_merge_mode(VVCLocalContext *lc, int merge_subblock_idx, PredictionUnit *pu);
void ff_vvc_affine_mvp(VVCLocalContext *lc, const int *mvp_lx_flag, const int amvr_shift, MotionInfo* mi);
void ff_vvc_store_sb_mvs(VVCLocalContext *lc, PredictionUnit *pu);
void ff_vvc_store_mv(const VVCLocalContext *lc, const MotionInfo *mi);
void ff_vvc_store_mvf(const VVCLocalContext *lc, const MvField *mvf);
void ff_vvc_store_gpm_mvf(const VVCLocalContext *lc, const PredictionUnit* pu);
void ff_vvc_update_hmvp(VVCLocalContext *lc, const MotionInfo *mi);
int ff_vvc_no_backward_pred_flag(const VVCLocalContext *lc);
void ff_vvc_set_mvf(const VVCLocalContext *lc, const int x0, const int y0, const int w, const int h, const MvField *mvf);
void ff_vvc_set_intra_mvf(const VVCLocalContext *lc, bool dmvr, PredFlag pf, bool ciip_flag);

//8.5.2.14 Rounding process for motion vectors
static inline void ff_vvc_round_mv(Mv *mv, const int lshift, const int rshift)
{
    if (rshift) {
        const int offset = (1 << (rshift - 1)) - 1;
        mv->x = ((mv->x + offset + (mv->x < 0)) >> rshift) * (1 << lshift);
        mv->y = ((mv->y + offset + (mv->y < 0)) >> rshift) * (1 << lshift);
    } else {
        mv->x = mv->x * (1 << lshift);
        mv->y = mv->y * (1 << lshift);
    }
}

static inline void ff_vvc_clip_mv(Mv *mv)
{
    mv->x = av_clip_intp2(mv->x, VVC_MV_BITS - 1);
    mv->y = av_clip_intp2(mv->y, VVC_MV_BITS - 1);
}

static inline const MvField *ff_vvc_ctu_mvf(const VVCFrameContext *fc, int x, int y)
{
    const int shift = fc->ps.sps->ctb_log2_size_y;
    const int rs    = (y >> shift) * fc->ps.pps->ctb_width + (x >> shift);

    return fc->tab.ctus[rs].mvf;
}

static inline const MvField *ff_vvc_get_mvf(const VVCFrameContext *fc, int x, int y)
{
    const int idx = (y >> MIN_PU_LOG2) * fc->ps.pps->min_pu_width + (x >> MIN_PU_LOG2);
    return ff_vvc_ctu_mvf(fc, x, y) + fc->tab.mvf_idx[idx];
}

#endif //AVCODEC_VVC_MVS_H
