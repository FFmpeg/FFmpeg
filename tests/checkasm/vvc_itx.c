/*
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

#include <string.h>

#include "checkasm.h"

#include "libavcodec/vvc/ctu.h"
#include "libavcodec/vvc/dsp.h"

#include "libavutil/intreadwrite.h"
#include "libavutil/mem_internal.h"

static const uint32_t pixel_mask[3] = { 0xffffffff, 0x03ff03ff, 0x0fff0fff };

static const char *const tx_type_name[VVC_N_TX_TYPE] = { "dct2", "dst7", "dct8" };

#define SIZEOF_PIXEL ((bit_depth + 7) / 8)
#define COEFFS       (MAX_TB_SIZE * MAX_TB_SIZE)
#define COEFFS_BYTES (COEFFS * sizeof(int))
#define ROW_BYTES    (MAX_TB_SIZE * sizeof(int))

/* Log2TransformRange, 15 or up to 20 with sps_extended_precision_flag */
static const int log2_ranges[] = { 15, 16, 18, 20 };

/* the first values on either side of what fits in a word */
static const int word_edges[] = { -32769, -32768, 32767, 32768 };

#define rnd_intp2(log2) ((int)(rnd() % (2u << (log2))) - (1 << (log2)))

static void randomize_ints(int *buf, int n, int log2)
{
    for (int i = 0; i < n; i++)
        buf[i] = rnd_intp2(log2);
}

#define randomize_pixels(buf, size)                       \
    do {                                                  \
        uint32_t mask = pixel_mask[(bit_depth - 8) >> 1]; \
        for (int k = 0; k < (size); k += 4)               \
            AV_WN32A((buf) + k, rnd() & mask);            \
    } while (0)

static void check_coeffs(const int *coeffs0, const int *coeffs1)
{
    /* the whole 64x64 block, so a write outside the transformed line fails */
    checkasm_check(int32_t, coeffs0, ROW_BYTES, coeffs1, ROW_BYTES,
                   MAX_TB_SIZE, MAX_TB_SIZE, "coeffs");
}

static void check_itx(const VVCDSPContext *c)
{
    LOCAL_ALIGNED_32(int, coeffs0, [COEFFS]);
    LOCAL_ALIGNED_32(int, coeffs1, [COEFFS]);

    declare_func(void, int *coeffs, ptrdiff_t stride, size_t nz);

    for (int type = 0; type < VVC_N_TX_TYPE; type++) {
        for (int idx = 0; idx < VVC_N_TX_SIZE; idx++) {
            const int size = 2 << idx;

            if (!c->itx.itx[type][idx])
                continue;

            /* residual coding zeroes coefficients past 32 (DCT2) or 16 (DST7, DCT8) */
            const int nz_max = FFMIN(size, type == VVC_DCT2 ? 32 : 16);
            /* the final 64-point sums can overflow an int at range 20 */
            const int n_ranges = FF_ARRAY_ELEMS(log2_ranges) - (size == 64);
            const int n_ins    = n_ranges + 2 * FF_ARRAY_ELEMS(word_edges);

            /* columns use the block width as stride, rows use 1. Each nz is
             * tested under the next power of two up and benchmarked there */
            for (int row = 0; row < 2; row++) {
                for (int nz_hi = 2; nz_hi <= nz_max; nz_hi <<= 1) {
                    if (!check_func(c->itx.itx[type][idx], "vvc_inv_%s_%d_%s_nz%d",
                                    tx_type_name[type], size, row ? "row" : "col", nz_hi))
                        continue;

                    /* every range, then words with one value at a word edge, last
                     * or anywhere, since asm picks its path from all inputs */
                    for (size_t nz = nz_hi > 2 ? nz_hi / 2 + 1 : 1; nz <= nz_hi; nz++) {
                        for (int t = 0; t < n_ins; t++) {
                            const int       edge   = t - n_ranges;
                            const int       range  = edge < 0 ? log2_ranges[t] : 15;
                            const ptrdiff_t stride = row ? 1 : t & 1 ? size : 2 << (rnd() % 6);
                            const int       off    = rnd() % (COEFFS - (size - 1) * stride);

                            randomize_ints(coeffs0, COEFFS, range);
                            for (size_t i = nz; i < size; i++)
                                coeffs0[off + i * stride] = 0;
                            if (edge >= 0) {
                                const size_t pos = edge & 1 ? nz - 1 : rnd() % nz;
                                coeffs0[off + pos * stride] = word_edges[edge >> 1];
                            }
                            memcpy(coeffs1, coeffs0, COEFFS_BYTES);

                            call_ref(coeffs0 + off, stride, nz);
                            call_new(coeffs1 + off, stride, nz);
                            check_coeffs(coeffs0, coeffs1);
                        }
                    }
                    /* in place, so keep the input in range across the bench iterations */
                    memset(coeffs1, 0, COEFFS_BYTES);
                    bench_new(coeffs1, row ? 1 : size, nz_hi);
                }
            }
        }
    }
    report("itx");
}

static void check_add_residual(const VVCDSPContext *c, int bit_depth)
{
    PIXEL_RECT(dst0, MAX_TB_SIZE, MAX_TB_SIZE);
    PIXEL_RECT(dst1, MAX_TB_SIZE, MAX_TB_SIZE);
    LOCAL_ALIGNED_32(int, res, [COEFFS]);

    declare_func(void, uint8_t *dst, const int *res, int w, int h, ptrdiff_t stride);

    for (int w = 1; w <= MAX_TB_SIZE; w <<= 1) {
        for (int h = 1; h <= MAX_TB_SIZE; h <<= 1) {
            /* one pixel wide or high only comes from ISP, at 16 pixels or more */
            if ((w == 1 || h == 1) && w * h < 16)
                continue;
            if (check_func(c->itx.add_residual, "vvc_add_residual_%dx%d_%d", w, h, bit_depth)) {
                CLEAR_PIXEL_RECT(dst0);
                CLEAR_PIXEL_RECT(dst1);
                randomize_pixels(dst0, dst0_stride * h);
                memcpy(dst1, dst0, dst0_stride * h);
                /* shifted transform output can exceed 16 bits */
                randomize_ints(res, w * h, 20);

                call_ref(dst0, res, w, h, dst0_stride);
                call_new(dst1, res, w, h, dst1_stride);
                checkasm_check_pixel_padded(dst0, dst0_stride, dst1, dst1_stride, w, h, "dst");

                if (w == h)
                    bench_new(dst1, res, w, h, dst1_stride);
            }
        }
    }
    report("add_residual");
}

static void check_pred_residual_joint(const VVCDSPContext *c, int bit_depth)
{
    LOCAL_ALIGNED_32(int, dst0, [COEFFS]);
    LOCAL_ALIGNED_32(int, dst1, [COEFFS]);
    LOCAL_ALIGNED_32(int, src,  [COEFFS]);

    declare_func(void, int *dst, const int *src, int w, int h, int c_sign, int shift);

    for (int w = 2; w <= MAX_TB_SIZE; w <<= 1) {
        for (int h = 2; h <= MAX_TB_SIZE; h <<= 1) {
            if (check_func(c->itx.pred_residual_joint, "vvc_pred_residual_joint_%dx%d_%d",
                           w, h, bit_depth)) {
                for (int shift = 0; shift <= 1; shift++) {
                    for (int c_sign = -1; c_sign <= 1; c_sign += 2) {
                        randomize_ints(src, COEFFS, 20);
                        randomize_ints(dst0, COEFFS, 20);
                        memcpy(dst1, dst0, COEFFS_BYTES);

                        call_ref(dst0, src, w, h, c_sign, shift);
                        call_new(dst1, src, w, h, c_sign, shift);
                        check_coeffs(dst0, dst1);
                    }
                }
                if (w == h)
                    bench_new(dst1, src, w, h, 1, 1);
            }
        }
    }
    report("pred_residual_joint");
}

static void check_transform_bdpcm(const VVCDSPContext *c, int bit_depth)
{
    LOCAL_ALIGNED_32(int, coeffs0, [COEFFS]);
    LOCAL_ALIGNED_32(int, coeffs1, [COEFFS]);

    declare_func(void, int *coeffs, int w, int h, int vertical, int log2_transform_range);

    for (int vertical = 0; vertical <= 1; vertical++) {
        for (int w = 4; w <= MAX_TB_SIZE; w <<= 1) {
            for (int h = 4; h <= MAX_TB_SIZE; h <<= 1) {
                if (check_func(c->itx.transform_bdpcm, "vvc_transform_bdpcm_%s_%dx%d_%d",
                               vertical ? "v" : "h", w, h, bit_depth)) {
                    for (int r = 0; r < FF_ARRAY_ELEMS(log2_ranges); r++) {
                        randomize_ints(coeffs0, COEFFS, log2_ranges[r]);
                        memcpy(coeffs1, coeffs0, COEFFS_BYTES);

                        call_ref(coeffs0, w, h, vertical, log2_ranges[r]);
                        call_new(coeffs1, w, h, vertical, log2_ranges[r]);
                        check_coeffs(coeffs0, coeffs1);
                    }
                    if (w == h) {
                        /* the checks above leave values past range 15 */
                        memset(coeffs1, 0, COEFFS_BYTES);
                        bench_new(coeffs1, w, h, vertical, 15);
                    }
                }
            }
        }
    }
    report("transform_bdpcm");
}

static void check_adaptive_color_transform(const VVCDSPContext *c, int bit_depth)
{
    LOCAL_ALIGNED_32(int, buf0, [3 * COEFFS]);
    LOCAL_ALIGNED_32(int, buf1, [3 * COEFFS]);

    declare_func(void, int *y, int *u, int *v, int w, int h);

    for (int w = 4; w <= MAX_TB_SIZE; w <<= 1) {
        for (int h = 4; h <= MAX_TB_SIZE; h <<= 1) {
            if (check_func(c->itx.adaptive_color_transform, "vvc_adaptive_color_transform_%dx%d_%d",
                           w, h, bit_depth)) {
                /* the inputs are clipped to bit_depth + 1 bits inside */
                randomize_ints(buf0, 3 * COEFFS, bit_depth + 2);
                memcpy(buf1, buf0, 3 * COEFFS_BYTES);

                call_ref(buf0, buf0 + COEFFS, buf0 + 2 * COEFFS, w, h);
                call_new(buf1, buf1 + COEFFS, buf1 + 2 * COEFFS, w, h);
                for (int p = 0; p < 3; p++)
                    check_coeffs(buf0 + p * COEFFS, buf1 + p * COEFFS);

                if (w == h)
                    bench_new(buf1, buf1 + COEFFS, buf1 + 2 * COEFFS, w, h);
            }
        }
    }
    report("adaptive_color_transform");
}

void checkasm_check_vvc_itx(void)
{
    VVCDSPContext c = { 0 };

    /* the 1-D transforms do not depend on the bit depth */
    ff_vvc_dsp_init(&c, 8);
    check_itx(&c);

    for (int bit_depth = 8; bit_depth <= 12; bit_depth += 2) {
        ff_vvc_dsp_init(&c, bit_depth);
        check_add_residual(&c, bit_depth);
        check_pred_residual_joint(&c, bit_depth);
        check_transform_bdpcm(&c, bit_depth);
        check_adaptive_color_transform(&c, bit_depth);
    }
}
