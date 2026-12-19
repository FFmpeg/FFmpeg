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

#ifndef AVCODEC_AAC_AACDEC_FIXED_PREDICTION_H
#define AVCODEC_AAC_AACDEC_FIXED_PREDICTION_H

/* Predictor state is truncated to eight significant bits after
 * intermediate calculations at single precision (30 - 24 = 6). */
static inline SoftFloat flt24_round(SoftFloat x)
{
    x.mant = (x.mant + 31 + ((x.mant >> 6) & 1)) & ~63;
    return av_normalize1_sf(x);
}

static inline int prediction_bands(const AACDecContext *ac, const IndividualChannelStream *ics)
{
    return ac->oc[1].m4ac.object_type == AOT_AAC_MAIN && ics->num_windows == 1
           ? ff_aac_pred_sfb_max[ac->oc[1].m4ac.sampling_index] : 0;
}

/* Use the upper part of the Q13 table for small values: (8x)^(4/3) = 16 x^(4/3).
 * Keep the exponent until after prediction so that even small residuals
 * contribute to the next frame's predictor state. */
static void dequant_predictor(PredictorState *ps, const int *coef, int len, int scale)
{
    SoftFloat gain = flt24_round(av_int2sf(-exp2tab[scale & 3], 30 + 25 - (scale >> 2)));

    for (int i = 0; i < len; i++) {
        int n = quantized_magnitude(coef[i]);

        if (n) {
            int adj = (12 - av_log2(n)) / 3;
            int v = ff_cbrt_tab_fixed[n << (3 * adj)];
            /* Normalize in one step. A Q13 table entry needs at most one right shift. */
            int shift = ONE_BITS - av_log2(v);
            int m = coef[i] < 0 ? -v : v;
            SoftFloat c = { shift < 0 ? m >> 1 : m * (1 << shift),
                            ONE_BITS + 1 - (13 + 4 * adj) - shift };

            ps[i].coef = flt24_round(av_mul_sf(flt24_round(c), gain));
        } else
            ps[i].coef = FLOAT_0;
    }
}

/* The predictor keeps eight significant bits. Apply the rounding
 * bias to the magnitude so truncation is towards zero. */
static inline SoftFloat flt16_quantize(SoftFloat x, unsigned bias)
{
    int sign = x.mant >> 31;
    unsigned mag = (x.mant ^ sign) - sign;

    x.mant = (((mag + bias) & 0xFFC00000U) ^ sign) - sign;
    return x;
}

static inline SoftFloat flt16_round(SoftFloat x)
{
    return flt16_quantize(flt24_round(x), 0x00200000);
}

static inline SoftFloat flt16_even(SoftFloat x)
{
    return flt16_quantize(x, 0x001FFFFF + ((FFABS(x.mant) >> 22) & 1));
}

static inline SoftFloat flt16_trunc(SoftFloat x)
{
    /* Each truncation boundary is even at 24-bit precision. Rounding
     * reaches it exactly half a 24-bit unit (32) before the boundary. */
    return av_normalize1_sf(flt16_quantize(x, 32));
}

static inline SoftFloat predictor_decay(SoftFloat x)
{
    const SoftFloat alpha = {  973078528, 0 };  // 29.0 / 32
    return av_mul_sf(alpha, x);
}

static av_always_inline void update_predictor(SoftFloat *cor, SoftFloat *var,
                                              SoftFloat r, SoftFloat e)
{
    SoftFloat re = flt24_round(av_mul_sf(r, e));
    SoftFloat ee = flt24_round(av_mul_sf(e, e));
    SoftFloat energy = flt24_round(av_add_sf(av_mul_sf(r, r), ee));

    energy.exp--;
    *cor = flt16_trunc(av_add_sf(predictor_decay(*cor), re));
    *var = flt16_trunc(av_add_sf(predictor_decay(*var), energy));
}

static inline SoftFloat predictor_coef(SoftFloat cor, SoftFloat var)
{
    const SoftFloat a = { 1023410176, 0 }; // 61.0 / 64

    return av_gt_sf(var, FLOAT_1) ? av_mul_sf(cor, flt16_even(av_div_sf(a, var))) : FLOAT_0;
}

static av_always_inline void predict(SingleChannelElement *sce, int k, int output_enable)
{
    PredictorState *ps = &sce->predictor_state_fixed[k];
    int *coef = &sce->coeffs_fixed[k];
    const SoftFloat a     = { 1023410176, 0 };  // 61.0 / 64
    SoftFloat   r0 = ps->r0,     r1 = ps->r1;
    SoftFloat e0 = ps->coef, e1, k1, tmp;

    /* With zero residual and both delays zero, the prediction and
     * errors vanish. Correlations and variances still decay. */
    if (!(e0.mant | r0.mant | r1.mant)) {
        ps->cor0 = flt16_trunc(predictor_decay(ps->cor0));
        ps->cor1 = flt16_trunc(predictor_decay(ps->cor1));
        ps->var0 = flt16_trunc(predictor_decay(ps->var0));
        ps->var1 = flt16_trunc(predictor_decay(ps->var1));
        ps->r0 = ps->r1 = FLOAT_0;
        *coef = 0;
        return;
    }

    k1 = predictor_coef(ps->cor0, ps->var0);
    tmp = av_mul_sf(k1, r0);

    if (output_enable) {
        SoftFloat k2 = predictor_coef(ps->cor1, ps->var1);
        SoftFloat pv = flt16_round(av_add_sf(tmp, av_mul_sf(k2, r1)));
        e0 = flt24_round(av_add_sf(e0, pv));
    }

    /* A later DRC cut can bring a large line back into range. Drop
     * the extra precision for the whole spectrum before rounding it. */
    if (sce->spectral_extra && e0.exp > 31 - 2 - AAC_CORE_EXTRA_BITS)
        aac_restore_scale(sce);
    *coef = aac_round_sf(e0, 2 + sce->spectral_extra);
    e1 = flt24_round(av_sub_sf(e0, tmp));

    update_predictor(&ps->cor1, &ps->var1, r1, e1);
    update_predictor(&ps->cor0, &ps->var0, r0, e0);

    tmp = flt24_round(av_sub_sf(r0, flt24_round(av_mul_sf(k1, e0))));
    ps->r1 = flt16_trunc(av_mul_sf(a, tmp));
    ps->r0 = flt16_trunc(av_mul_sf(a, e0));
}

static av_always_inline void reset_predict_state(PredictorState *ps)
{
    ps->r0 = ps->r1 = (SoftFloat){ 0 };
    ps->cor0 = ps->cor1 = (SoftFloat){ 0 };
    ps->var0 = ps->var1 = FLOAT_1;
}

#endif /* AVCODEC_AAC_AACDEC_FIXED_PREDICTION_H */
