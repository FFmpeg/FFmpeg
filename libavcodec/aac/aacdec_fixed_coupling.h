/*
 * AAC decoder
 * Copyright (c) 2005-2006 Oded Shimon ( ods15 ods15 dyndns org )
 * Copyright (c) 2006-2007 Maxim Gavrilov ( maxim.gavrilov gmail com )
 * Copyright (c) 2008-2013 Alex Converse <alex.converse@gmail.com>
 *
 * AAC LATM decoder
 * Copyright (c) 2008-2010 Paul Kendall <paul@kcbbs.gen.nz>
 * Copyright (c) 2010      Janne Grunau <janne-libav@jannau.net>
 *
 * AAC decoder fixed-point implementation
 * Copyright (c) 2013
 *      MIPS Technologies, Inc., California.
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

#ifndef AVCODEC_AAC_AACDEC_FIXED_COUPLING_H
#define AVCODEC_AAC_AACDEC_FIXED_COUPLING_H

#include "aacdec.h"

static int coupling_shift(int gain)
{
    return FFMIN(30 - ((FFABS(gain) - 1024) >> 3), 63);
}

static void add_coupling(int32_t *dst, const int32_t *src, int gain, int len)
{
    const int shift = coupling_shift(gain);
    const int scale = FFSIGN(gain) * cce_scale_fixed[FFABS(gain) & 7];
    int64_t round;

    if (shift > 62)
        return;
    round = (INT64_C(1) << shift) >> 1;
    /* Large opposite contributions cancel in modular arithmetic. */
    for (int i = 0; i < len; i++)
        dst[i] += (unsigned)(((int64_t)src[i] * scale + round) >> shift);
}

/**
 * Apply dependent channel coupling (applied before IMDCT).
 *
 * @param   index   index into coupling gain array
 */
static void AAC_RENAME(apply_dependent_coupling)(AACDecContext *ac,
                                                 SingleChannelElement *target,
                                                 ChannelElement *cce, int index)
{
    IndividualChannelStream *ics = &cce->ch[0].ics;
    const uint16_t *offsets = ics->swb_offset;
    int *dest = target->coeffs_fixed;
    const int *src = cce->ch[0].coeffs_fixed;
    int g, i, group, idx = 0;
    if (ac->oc[1].m4ac.object_type == AOT_AAC_LTP) {
        av_log(ac->avctx, AV_LOG_ERROR,
               "Dependent coupling is not supported together with LTP\n");
        return;
    }
    aac_match_scale(target, &cce->ch[0]);
    for (g = 0; g < ics->num_window_groups; g++) {
        for (i = 0; i < ics->max_sfb; i++, idx++) {
            if (cce->ch[0].band_type[idx] != ZERO_BT) {
                const int gain = cce->coup.gain[index][idx];
                const int len  = offsets[i + 1] - offsets[i];

                for (group = 0; group < ics->group_len[g]; group++) {
                    int32_t *d = dest + group * 128 + offsets[i];
                    const int32_t *s = src + group * 128 + offsets[i];

                    if (target->spectral_extra &&
                        aac_scaled_peak(d, len, 1, 0) +
                        aac_scaled_peak(s, len, cce_scale_fixed[FFABS(gain) & 7],
                                        coupling_shift(gain)) >= INT32_MAX) {
                        aac_restore_scale(target);
                        aac_restore_scale(&cce->ch[0]);
                    }
                    add_coupling(d, s, gain, len);
                }
            }
        }
        dest += ics->group_len[g] * 128;
        src  += ics->group_len[g] * 128;
    }
}

/**
 * Apply independent channel coupling (applied after IMDCT).
 *
 * @param   index   index into coupling gain array
 */
static void AAC_RENAME(apply_independent_coupling)(AACDecContext *ac,
                                                   SingleChannelElement *target,
                                                   ChannelElement *cce, int index)
{
    add_coupling(target->output_fixed, cce->ch[0].output_fixed, cce->coup.gain[index][0],
                 1024 << (ac->oc[1].m4ac.sbr == 1));
}

#endif /* AVCODEC_AAC_AACDEC_FIXED_COUPLING_H */
