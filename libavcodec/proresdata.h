/*
 * Apple ProRes compatible decoder
 *
 * Copyright (c) 2010-2011 Maxim Poliakovski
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

#ifndef AVCODEC_PRORESDATA_H
#define AVCODEC_PRORESDATA_H

#include <stdint.h>

#include "libavutil/pixfmt.h"

#define FRAME_ID MKBETAG('i', 'c', 'p', 'f')

extern const uint8_t ff_prores_progressive_scan[64];
extern const uint8_t ff_prores_interlaced_scan[64];
extern const uint8_t ff_prores_dc_codebook[7];
extern const uint8_t ff_prores_run_to_cb[16];
extern const uint8_t ff_prores_level_to_cb[10];

#define FIRST_DC_CB 0xB8 // rice_order = 5, exp_golomb_order = 6, switch_bits = 0

/* Keep unfamiliar byte-sized codes for forward compatibility. */
static inline int ff_csp_color_code(unsigned code, int allow_zero)
{
    return code < 256 && (code || allow_zero) ?
           code : AVCOL_PRI_UNSPECIFIED;
}

static inline void ff_mov_csp_translate(enum AVColorPrimaries *primaries,
                                       enum AVColorTransferCharacteristic *trc,
                                       enum AVColorSpace *matrix, int allow_zero)
{
    if (ff_csp_color_code(*primaries, allow_zero) == AVCOL_PRI_UNSPECIFIED)
        *primaries = AVCOL_PRI_UNSPECIFIED;
    if (ff_csp_color_code(*trc, allow_zero) == AVCOL_TRC_UNSPECIFIED)
        *trc = AVCOL_TRC_UNSPECIFIED;
    if (ff_csp_color_code(*matrix, allow_zero) == AVCOL_SPC_UNSPECIFIED)
        *matrix = AVCOL_SPC_UNSPECIFIED;

    if (*primaries == AVCOL_PRI_SMPTE240M)
        *primaries = AVCOL_PRI_SMPTE170M;
    if (*trc == AVCOL_TRC_SMPTE170M || *trc == AVCOL_TRC_BT2020_10 ||
        *trc == AVCOL_TRC_BT2020_12)
        *trc = AVCOL_TRC_BT709;
    /* MOV carries these curves in gama, with an unspecified legacy transfer. */
    if (*trc == AVCOL_TRC_GAMMA22 || *trc == AVCOL_TRC_GAMMA28)
        *trc = AVCOL_TRC_UNSPECIFIED;
    if (*matrix == AVCOL_SPC_BT470BG)
        *matrix = AVCOL_SPC_SMPTE170M;
}

#endif /* AVCODEC_PRORESDATA_H */
