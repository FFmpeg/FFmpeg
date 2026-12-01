/*
 * Discrete wavelet transform
 * Copyright (c) 2007 Kamil Nowosad
 * Copyright (c) 2013 Nicolas Bertrand <nicoinattendu@gmail.com>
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

#include <float.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>

#include "libavutil/common.h"
#include "libavutil/intfloat.h"
#include "libavutil/mem.h"

#include "libavcodec/jpeg2000dwt.c"

#include "libavutil/lfg.h"

#define MAX_W 256

static int test_dwt(int *array, int *ref, int border[2][2], int decomp_levels, int type, int max_diff) {
    int ret, j;
    DWTContext s1={{{0}}}, *s= &s1;
    int64_t err2 = 0;

    ret = ff_jpeg2000_dwt_init(s,  border, decomp_levels, type);
    if (ret < 0) {
        fprintf(stderr, "ff_jpeg2000_dwt_init failed\n");
        return 1;
    }
    ret = ff_dwt_encode(s, array);
    if (ret < 0) {
        fprintf(stderr, "ff_dwt_encode failed\n");
        return 1;
    }
    if (type == FF_DWT97_INT) {
        // pre-scaling to simulate dequantization which places the binary point at 1 bit above from LSB
        for (j = 0; j< s->linelen[decomp_levels-1][0] * s->linelen[decomp_levels-1][1]; j++)
            array[j] = (uint32_t)array[j] << I_PRESHIFT;
    }
    ret = ff_dwt_decode(s, array);
    if (ret < 0) {
        fprintf(stderr, "ff_dwt_encode failed\n");
        return 1;
    }
    for (j = 0; j<MAX_W * MAX_W; j++) {
        if (FFABS(array[j] - (int64_t)ref[j]) > max_diff) {
            fprintf(stderr, "mismatch at %d (%d != %d) decomp:%d border %d %d %d %d\n",
                    j, array[j], ref[j],decomp_levels, border[0][0], border[0][1], border[1][0], border[1][1]);
            return 2;
        }
        err2 += (array[j] - ref[j]) * (int64_t)(array[j] - ref[j]);
        array[j] = ref[j];
    }
    ff_dwt_destroy(s);

    printf("%s, decomp:%2d border %3d %3d %3d %3d milli-err2:%9"PRId64"\n",
           type == FF_DWT53 ? "5/3i" : "9/7i",
           decomp_levels, border[0][0], border[0][1], border[1][0], border[1][1],
           1000*err2 / ((border[0][1] - border[0][0])*(border[1][1] - border[1][0])));

    return 0;
}

static int test_dwtf(float *array, float *ref, int border[2][2], int decomp_levels, float max_diff) {
    int ret, j;
    DWTContext s1={{{0}}}, *s= &s1;
    double err2 = 0;

    ret = ff_jpeg2000_dwt_init(s,  border, decomp_levels, FF_DWT97);
    if (ret < 0) {
        fprintf(stderr, "ff_jpeg2000_dwt_init failed\n");
        return 1;
    }
    ret = ff_dwt_encode(s, array);
    if (ret < 0) {
        fprintf(stderr, "ff_dwt_encode failed\n");
        return 1;
    }
    ret = ff_dwt_decode(s, array);
    if (ret < 0) {
        fprintf(stderr, "ff_dwt_encode failed\n");
        return 1;
    }
    for (j = 0; j<MAX_W * MAX_W; j++) {
        if (FFABS(array[j] - ref[j]) > max_diff) {
            fprintf(stderr, "mismatch at %d (%f != %f) decomp:%d border %d %d %d %d\n",
                    j, array[j], ref[j],decomp_levels, border[0][0], border[0][1], border[1][0], border[1][1]);
            return 2;
        }
        err2 += (array[j] - ref[j]) * (array[j] - ref[j]);
        array[j] = ref[j];
    }
    ff_dwt_destroy(s);

    printf("9/7f, decomp:%2d border %3d %3d %3d %3d err2:%20.3f\n",
           decomp_levels, border[0][0], border[0][1], border[1][0], border[1][1],
           err2 / ((border[0][1] - border[0][0])*(border[1][1] - border[1][0])));

    return 0;
}

static int array[MAX_W * MAX_W];
static int ref  [MAX_W * MAX_W];
static float arrayf[MAX_W * MAX_W];
static float reff  [MAX_W * MAX_W];

/* Exact bitwise comparison when float evaluation uses single precision; under
 * extended-precision evaluation (e.g. i686/x87 where FLT_EVAL_METHOD != 0),
 * the blocked wavefront carries float intermediates in wider registers while
 * the per-column reference stores and reloads them, so allow a tight rounding
 * tolerance. 32-bit x86 always uses the tolerance: the reported i686 Clang
 * FATE failure is not reliably predicted by FLT_EVAL_METHOD, which can report
 * 0 there. */
static int float_match(float a, float b, float input_peak)
{
#if defined(FLT_EVAL_METHOD) && FLT_EVAL_METHOD == 0 && !ARCH_X86_32
    return av_float2int(a) == av_float2int(b);
#else
    /* Use the input scale as a floor: cancellation may leave a small
     * output even when rounding acted on large intermediates. */
    float scale = FFMAX(input_peak, FFMAX(FFABS(a), FFABS(b)));

    return isfinite(a) && isfinite(b) &&
           FFABS(a - b) <= 16 * FLT_EPSILON * scale;
#endif
}

/*
 * Reference 9/7 float synthesis with the original per-column vertical loop.
 * The horizontal pass and the 1-D lifting are the production code, unchanged
 * by the block pass, so this compares only the new blocked vertical path
 * against the scalar per-column schedule.
 */
static void dwt_decode97_float_ref(DWTContext *s, float *t)
{
    int lev;
    int w       = s->linelen[s->ndeclevels - 1][0];
    float *line = s->f_linebuf;
    float *data = t;
    /* position at index O of line range [0-5,w+5] cf. extend function */
    line += 5;

    for (lev = 0; lev < s->ndeclevels; lev++) {
        int lh = s->linelen[lev][0],
            lv = s->linelen[lev][1],
            mh = s->mod[lev][0],
            mv = s->mod[lev][1],
            lp;
        float *l;
        // HOR_SD
        l = line + mh;
        for (lp = 0; lp < lv; lp++) {
            int i, j = 0;
            // copy with interleaving
            for (i = mh; i < lh; i += 2, j++)
                l[i] = data[w * lp + j];
            for (i = 1 - mh; i < lh; i += 2, j++)
                l[i] = data[w * lp + j];

            sr_1d97_float(line, mh, mh + lh);

            for (i = 0; i < lh; i++)
                data[w * lp + i] = l[i];
        }

        // VER_SD
        l = line + mv;
        for (lp = 0; lp < lh; lp++) {
            int i, j = 0;
            // copy with interleaving
            for (i = mv; i < lv; i += 2, j++)
                l[i] = data[w * j + lp];
            for (i = 1 - mv; i < lv; i += 2, j++)
                l[i] = data[w * j + lp];

            sr_1d97_float(line, mv, mv + lv);

            for (i = 0; i < lv; i++)
                data[w * i + lp] = l[i];
        }
    }
}

/* Compare the production decoder against the unfused scalar reference.
 * Reuses arrayf/reff before main() populates them for the round-trip tests. */
static int test_dwt97_decode(int border[2][2], int decomp_levels, AVLFG *prng,
                             size_t alloc_limit)
{
    DWTContext s = { 0 }, ref = { 0 };
    int w, h, ret;
    int first = -1;
    float first_a = 0, first_b = 0, max_diff = 0;
    uint32_t first_ua = 0, first_ub = 0;
    size_t i, n;

    ret = ff_jpeg2000_dwt_init(&s, border, decomp_levels, FF_DWT97);
    if (ret < 0) {
        fprintf(stderr, "ff_jpeg2000_dwt_init failed\n");
        return 1;
    }
    ret = ff_jpeg2000_dwt_init(&ref, border, decomp_levels, FF_DWT97);
    if (ret < 0) {
        fprintf(stderr, "ff_jpeg2000_dwt_init (reference) failed\n");
        ff_dwt_destroy(&s);
        return 1;
    }

    w = s.linelen[decomp_levels - 1][0];
    h = s.linelen[decomp_levels - 1][1];
    n = (size_t)w * h;
    if (n > MAX_W * MAX_W) {
        fprintf(stderr, "test buffer too small: %dx%d\n", w, h);
        ff_dwt_destroy(&s);
        ff_dwt_destroy(&ref);
        return 1;
    }

    for (i = 0; i < n; i++) {
        float v = (av_lfg_get(prng) % 2000001) / 1000000.0f - 1.0f;
        arrayf[i] = reff[i] = v;
    }

    if (alloc_limit)
        av_max_alloc(alloc_limit);
    ret = ff_dwt_decode(&s, arrayf);
    if (alloc_limit)
        av_max_alloc(INT_MAX);
    if (ret < 0) {
        fprintf(stderr, "ff_dwt_decode failed\n");
        ff_dwt_destroy(&s);
        ff_dwt_destroy(&ref);
        return 1;
    }
    dwt_decode97_float_ref(&ref, reff);

    for (i = 0; i < n; i++) {
        float diff = FFABS(arrayf[i] - reff[i]);
        max_diff = FFMAX(max_diff, diff);
        if (!float_match(arrayf[i], reff[i], 1.0f) && first < 0) {
            first = (int)i;
            first_a = arrayf[i];
            first_b = reff[i];
            first_ua = av_float2int(first_a);
            first_ub = av_float2int(first_b);
        }
    }

    if (first >= 0) {
        fprintf(stderr,
                "9/7f decode mismatch: %dx%d border %d %d %d %d levels %d "
                "at %d: %g (0x%08"PRIx32") != %g (0x%08"PRIx32") "
                "(max diff %g)\n",
                w, h, border[0][0], border[0][1], border[1][0], border[1][1],
                decomp_levels, first, first_a, first_ua, first_b, first_ub,
                max_diff);
        ret = 1;
    } else {
        ret = 0;
    }

    ff_dwt_destroy(&s);
    ff_dwt_destroy(&ref);
    return ret;
}

static int test_dwt97_decode_ref(void)
{
    /* Widths below F_DWT_BLOCK (9, 15) exercise the scalar fallback, 16..32
     * cover the first block and all single-block tails, and 33, 47, 48, 64
     * cover multi-block tails. Heights 7..9 cross the height-8 block
     * threshold, explicit multi-block/multi-level cases exercise deeper
     * decompositions, and 64 seeded random cases span 1..MAX_W (840 total). */
    static const int ws[] = { 9, 15,
                              16, 17, 18, 19, 20, 21, 22, 23,
                              24, 25, 26, 27, 28, 29, 30, 31,
                              32, 33, 47, 48, 64 };
    static const int hs[] = { 7, 8, 9 };
    static const struct { int w, h, lev; } multi[] = {
        { 33, 17, 4 }, { 47, 33, 5 }, { 48, 48, 5 },
        { 64, 64, 6 }, { 100, 90, 6 },
    };
    AVLFG prng;
    size_t wi, hi, mi;
    int lev, x0, y0, i, ret, count = 0;
    int border[2][2];

    av_lfg_init(&prng, 2);

    for (wi = 0; wi < FF_ARRAY_ELEMS(ws); wi++) {
        for (hi = 0; hi < FF_ARRAY_ELEMS(hs); hi++) {
            int w = ws[wi], h = hs[hi];
            int maxlev = 0, t = FFMIN(w, h);

            while ((1 << (maxlev + 1)) <= t && maxlev < 6)
                maxlev++;

            for (lev = 1; lev <= maxlev; lev++) {
                for (x0 = 0; x0 <= 1; x0++) {
                    for (y0 = 0; y0 <= 1; y0++) {
                        border[0][0] = x0;
                        border[0][1] = x0 + w;
                        border[1][0] = y0;
                        border[1][1] = y0 + h;

                        ret = test_dwt97_decode(border, lev, &prng, 0);
                        if (ret)
                            return ret;
                        count++;
                    }
                }
            }
        }
    }

    for (mi = 0; mi < FF_ARRAY_ELEMS(multi); mi++) {
        int levs[2] = { 1, multi[mi].lev };
        int li;

        for (li = 0; li < 2; li++) {
            for (x0 = 0; x0 <= 1; x0++) {
                for (y0 = 0; y0 <= 1; y0++) {
                    border[0][0] = x0;
                    border[0][1] = x0 + multi[mi].w;
                    border[1][0] = y0;
                    border[1][1] = y0 + multi[mi].h;

                    ret = test_dwt97_decode(border, levs[li], &prng, 0);
                    if (ret)
                        return ret;
                    count++;
                }
            }
        }
    }

    for (i = 0; i < 64; i++) {
        int w = 1 + (int)(av_lfg_get(&prng) % MAX_W);
        int h = 1 + (int)(av_lfg_get(&prng) % MAX_W);
        int maxlev = 0, t = FFMIN(w, h);

        while ((1 << (maxlev + 1)) <= t && maxlev < 6)
            maxlev++;
        if (maxlev < 1)
            maxlev = 1;

        lev = 1 + (int)(av_lfg_get(&prng) % maxlev);
        x0  = av_lfg_get(&prng) & 1;
        y0  = av_lfg_get(&prng) & 1;

        border[0][0] = x0;
        border[0][1] = x0 + w;
        border[1][0] = y0;
        border[1][1] = y0 + h;

        ret = test_dwt97_decode(border, lev, &prng, 0);
        if (ret)
            return ret;
        count++;
    }

    printf("dwt97_decode_ref: %d cases\n", count);

    return 0;
}

/* The 16-column, 4096-row pass needs 131584 bytes of optional scratch.
 * Cap allocations during synthesis only, forcing the scalar fallback. */
static int test_dwt97_alloc_limit(void)
{
    int border[2][2] = { { 0, 16 }, { 0, 4096 } };
    AVLFG prng;
    int ret;

    av_lfg_init(&prng, 3);
    ret = test_dwt97_decode(border, 1, &prng, 65536);
    if (ret)
        return ret;
    printf("dwt97_alloc_limit: 1 case\n");
    return 0;
}

int main(void) {
    AVLFG prng;
    int i,j;
    int border[2][2];
    int ret, decomp_levels;

    av_lfg_init(&prng, 1);

    ret = test_dwt97_decode_ref();
    if (ret)
        return ret;

    ret = test_dwt97_alloc_limit();
    if (ret)
        return ret;

    for (i = 0; i<MAX_W * MAX_W; i++)
        arrayf[i] = reff[i] = array[i] = ref[i] =  av_lfg_get(&prng) % 2048;

    for (i = 0; i < 100; i++) {
        for (j=0; j<4; j++)
            border[j>>1][j&1] = av_lfg_get(&prng) % MAX_W;
        if (border[0][0] >= border[0][1] || border[1][0] >= border[1][1])
            continue;
        decomp_levels = av_lfg_get(&prng) % FF_DWT_MAX_DECLVLS;

        ret = test_dwt(array, ref, border, decomp_levels, FF_DWT53, 0);
        if (ret)
            return ret;
        ret = test_dwt(array, ref, border, decomp_levels, FF_DWT97_INT, FFMIN(7+5*decomp_levels, 15+3*decomp_levels));
        if (ret)
            return ret;
        ret = test_dwtf(arrayf, reff, border, decomp_levels, 0.05);
        if (ret)
            return ret;
    }

    return 0;
}
