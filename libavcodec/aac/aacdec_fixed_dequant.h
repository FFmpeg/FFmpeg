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

#ifndef AVCODEC_AAC_AACDEC_FIXED_DEQUANT_H
#define AVCODEC_AAC_AACDEC_FIXED_DEQUANT_H

#include "aacdec_tab.h"

static inline int quantized_magnitude(int coef)
{
    return FFABSU(coef) & (LUT_SIZE - 1);
}

static inline void vector_pow43(int *coefs, int len)
{
    for (int i = 0; i < len; i++) {
        int v = ff_cbrt_tab_fixed[quantized_magnitude(coefs[i])];
        coefs[i] = coefs[i] < 0 ? -v : v;
    }
}

/* 2^0, 2^0.25, 2^0.5, 2^0.75 */
static const int exp2tab[4] = {
    Q31(1.0000000000/2), Q31(1.1892071150/2),
    Q31(1.4142135624/2), Q31(1.6817928305/2)
};

/* Keep one bit of headroom for mid/side stereo. The largest Q13
 * table entry times a Q30 gain fits below bit 62, so only large
 * scalefactors require checking the actual quantized values. */
static int spectral_extra_bits(const SingleChannelElement *sce, int pred_sfb)
{
    const IndividualChannelStream *ics = &sce->ics;
    int idx = 0, window = 0;

    for (int g = 0; g < ics->num_window_groups; g++) {
        for (int i = 0; i < ics->max_sfb; i++, idx++) {
            int scale = -sce->sf_fixed[idx];
            int shift = 34 + 32 - AAC_CORE_EXTRA_BITS - (scale >> 2);
            int maxval = 0;
            int64_t peak;

            /* Noise was already scaled while reading the spectrum. */
            if (sce->band_type[idx] == NOISE_BT || shift <= 0)
                return 0;
            /* Main predictor bands are checked after reconstruction. */
            if (i < pred_sfb || shift >= 32 || sce->band_type[idx] >= NOISE_BT)
                continue;
            for (int w = window; w < window + ics->group_len[g]; w++)
                for (int j = ics->swb_offset[i]; j < ics->swb_offset[i + 1]; j++)
                    maxval = FFMAX(maxval, quantized_magnitude(sce->coeffs_fixed[128 * w + j]));
            peak = (int64_t)ff_cbrt_tab_fixed[maxval] * exp2tab[scale & 3];
            if ((peak + (INT64_C(1) << (shift - 1))) >> shift >= 1 << 30)
                return 0;
        }
        window += ics->group_len[g];
    }
    return AAC_CORE_EXTRA_BITS;
}

static void inline subband_scale(int *dst, int *src, int scale,
                                 int offset, int len, void *log_context)
{
    int ssign = scale < 0 ? -1 : 1;
    int s = FFABS(scale);
    unsigned int round;
    int i, out, c = exp2tab[s & 3];

    s = offset - (s >> 2);

    if (s > 31) {
        for (i=0; i<len; i++) {
            dst[i] = 0;
        }
    } else if (s > 0) {
        round = 1 << (s-1);
        for (i=0; i<len; i++) {
            out = (int)(((int64_t)src[i] * c) >> 32);
            dst[i] = ((int)(out+round) >> s) * ssign;
        }
    } else if (s > -32) {
        s = s + 32;
        round = 1U << (s-1);
        for (i=0; i<len; i++) {
            out = (int)((int64_t)((int64_t)src[i] * c + round) >> s);
            dst[i] = out * (unsigned)ssign;
        }
    } else {
        av_log(log_context, AV_LOG_ERROR, "Overflow in subband_scale()\n");
    }
}

static void noise_scale(int *coefs, int scale, int band_energy, int len)
{
    int s = -scale;
    unsigned int round;
    int i, out, c = exp2tab[s & 3];
    int nlz = FFMAX(av_log2(band_energy) - 14, 0);

    av_assert0(s >= 0);
    c /= band_energy >> nlz;
    s = 21 + nlz - (s >> 2);

    if (s > 31) {
        for (i=0; i<len; i++) {
            coefs[i] = 0;
        }
    } else if (s >= 0) {
        round = s ? 1 << (s-1) : 0;
        for (i=0; i<len; i++) {
            out = (int)(((int64_t)coefs[i] * c) >> 32);
            coefs[i] = -((int)(out+round) >> s);
        }
    }
    else {
        s = s + 32;
        if (s > 0) {
            round = 1 << (s-1);
            for (i=0; i<len; i++) {
                out = (int)((int64_t)((int64_t)coefs[i] * c + round) >> s);
                coefs[i] = -out;
            }
        } else {
            for (i=0; i<len; i++)
                coefs[i] = -(int64_t)coefs[i] * c * (1 << -s);
        }
    }
}

static inline int *DEC_SPAIR(int *dst, unsigned idx)
{
    dst[0] = (idx & 15) - 4;
    dst[1] = (idx >> 4 & 15) - 4;

    return dst + 2;
}

static inline int *DEC_SQUAD(int *dst, unsigned idx)
{
    dst[0] = (idx & 3) - 1;
    dst[1] = (idx >> 2 & 3) - 1;
    dst[2] = (idx >> 4 & 3) - 1;
    dst[3] = (idx >> 6 & 3) - 1;

    return dst + 4;
}

static inline int *DEC_UPAIR(int *dst, unsigned idx, unsigned sign)
{
    dst[0] = (idx & 15) * (1 - (sign & 0xFFFFFFFE));
    dst[1] = (idx >> 4 & 15) * (1 - ((sign & 1) * 2));

    return dst + 2;
}

static inline int *DEC_UQUAD(int *dst, unsigned idx, unsigned sign)
{
    unsigned nz = idx >> 12;

    dst[0] = (idx & 3) * (1 + (((int)sign >> 31) * 2));
    sign <<= nz & 1;
    nz >>= 1;
    dst[1] = (idx >> 2 & 3) * (1 + (((int)sign >> 31) * 2));
    sign <<= nz & 1;
    nz >>= 1;
    dst[2] = (idx >> 4 & 3) * (1 + (((int)sign >> 31) * 2));
    sign <<= nz & 1;
    nz >>= 1;
    dst[3] = (idx >> 6 & 3) * (1 + (((int)sign >> 31) * 2));

    return dst + 4;
}

#endif /* AVCODEC_AAC_AACDEC_FIXED_DEQUANT_H */
