/*
 * Copyright (c) 2016 Alexandra Hájková
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with FFmpeg; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#include <string.h>

#include "libavutil/common.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem_internal.h"

#include "libavcodec/hevc/dsp.h"

#include "checkasm.h"

#define randomize_buffers(buf, size)            \
    do {                                        \
        int j;                                  \
        for (j = 0; j < size; j++) {            \
            int16_t r = rnd();                  \
            AV_WN16A(buf + j, r);               \
        }                                       \
    } while (0)

/* Fill groups and coefficients in up-right diagonal order up to scan position
 * last, like the decoder. Returns col_limit as hevc/cabac.c derives it. */
static int fill_sparse(int16_t *coeffs, int log2_size, int last)
{
    int size = 1 << log2_size, ncg = size >> 2;
    int n = 0, last_x = 0, last_y = 0, max_xy, col_limit;

    memset(coeffs, 0, sizeof(*coeffs) * size * size);
    for (int d = 0; d < 2 * ncg - 1; d++) {
        for (int x_cg = FFMAX(0, d - ncg + 1); x_cg <= FFMIN(d, ncg - 1); x_cg++) {
            for (int e = 0; e < 7; e++) {
                for (int x_c = FFMAX(0, e - 3); x_c <= FFMIN(e, 3); x_c++) {
                    int x = 4 * x_cg + x_c;
                    int y = 4 * (d - x_cg) + e - x_c;

                    if (n > last)
                        goto done;
                    coeffs[y * size + x] = n == last ? (rnd() | 1) :
                                           rnd() & 1 ? rnd() : 0;
                    last_x = x;
                    last_y = y;
                    n++;
                }
            }
        }
    }
done:
    max_xy    = FFMAX(last_x, last_y);
    col_limit = last_x + last_y + 4;
    if (max_xy < 4)
        col_limit = FFMIN(4, col_limit);
    else if (max_xy < 8)
        col_limit = FFMIN(8, col_limit);
    else if (max_xy < 12)
        col_limit = FFMIN(24, col_limit);
    return col_limit;
}

static void check_idct(HEVCDSPContext *h, int bit_depth)
{
    int i;
    LOCAL_ALIGNED(32, int16_t, coeffs0, [32 * 32]);
    LOCAL_ALIGNED(32, int16_t, coeffs1, [32 * 32]);
    LOCAL_ALIGNED(32, int16_t, coeffs2, [32 * 32]);

    for (i = 2; i <= 5; i++) {
        int block_size = 1 << i;
        int size = block_size * block_size;
        int col_limit = block_size;
        declare_func(void, int16_t *coeffs, int col_limit);

        randomize_buffers(coeffs0, size);
        memcpy(coeffs1, coeffs0, sizeof(*coeffs0) * size);
        if (check_func(h->idct[i - 2], "hevc_idct_%dx%d_%d", block_size, block_size, bit_depth)) {
            call_ref(coeffs0, col_limit);
            call_new(coeffs1, col_limit);
            if (memcmp(coeffs0, coeffs1, sizeof(*coeffs0) * size))
                fail();
            bench_new(coeffs1, col_limit);
        }

        if (check_func(h->idct[i - 2], "hevc_idct_%dx%d_%d_sparse", block_size, block_size, bit_depth)) {
            int last, limit;

            for (last = 0; last < size; last++) {
                limit = fill_sparse(coeffs0, i, last);
                memcpy(coeffs1, coeffs0, sizeof(*coeffs0) * size);
                memcpy(coeffs2, coeffs0, sizeof(*coeffs0) * size);
                call_ref(coeffs0, limit);
                call_new(coeffs1, limit);
                /* limit must not change the C result */
                call_ref(coeffs2, block_size);
                if (memcmp(coeffs0, coeffs1, sizeof(*coeffs0) * size) ||
                    memcmp(coeffs0, coeffs2, sizeof(*coeffs0) * size)) {
                    fail();
                    break;
                }
            }
            /* bench col_limit 8 */
            for (last = 0; last < size; last++)
                if ((limit = fill_sparse(coeffs1, i, last)) >= FFMIN(8, block_size))
                    break;
            bench_new(coeffs1, limit);
        }
    }
}

static void check_idct_dc(HEVCDSPContext *h, int bit_depth)
{
    int i;
    LOCAL_ALIGNED(32, int16_t, coeffs0, [32 * 32]);
    LOCAL_ALIGNED(32, int16_t, coeffs1, [32 * 32]);

    for (i = 2; i <= 5; i++) {
        int block_size = 1 << i;
        int size = block_size * block_size;
        declare_func(void, int16_t *coeffs);

        randomize_buffers(coeffs0, size);
        memcpy(coeffs1, coeffs0, sizeof(*coeffs0) * size);

        if (check_func(h->idct_dc[i - 2], "hevc_idct_%dx%d_dc_%d", block_size, block_size, bit_depth)) {
            call_ref(coeffs0);
            call_new(coeffs1);
            if (memcmp(coeffs0, coeffs1, sizeof(*coeffs0) * size))
                fail();
            bench_new(coeffs1);
        }
    }
}

static void check_transform_luma(HEVCDSPContext *h, int bit_depth)
{
    LOCAL_ALIGNED(32, int16_t, coeffs0, [32 * 32]);
    LOCAL_ALIGNED(32, int16_t, coeffs1, [32 * 32]);

    int block_size = 4;
    int size = block_size * block_size;
    declare_func(void, int16_t *coeffs);

    randomize_buffers(coeffs0, size);
    memcpy(coeffs1, coeffs0, sizeof(*coeffs0) * size);

    if (check_func(h->transform_4x4_luma, "hevc_transform_luma_4x4_%d", bit_depth)) {
        call_ref(coeffs0);
        call_new(coeffs1);
        if (memcmp(coeffs0, coeffs1, sizeof(*coeffs0) * size))
            fail();
        bench_new(coeffs1);
    }
}

void checkasm_check_hevc_idct(void)
{
    int bit_depth;

    for (bit_depth = 8; bit_depth <= 12; bit_depth += 2) {
        HEVCDSPContext h;

        ff_hevc_dsp_init(&h, bit_depth);
        check_idct_dc(&h, bit_depth);
    }
    report("idct_dc");

    for (bit_depth = 8; bit_depth <= 12; bit_depth += 2) {
        HEVCDSPContext h;

        ff_hevc_dsp_init(&h, bit_depth);
        check_idct(&h, bit_depth);
    }
    report("idct");

    for (bit_depth = 8; bit_depth <= 12; bit_depth += 2) {
        HEVCDSPContext h;

        ff_hevc_dsp_init(&h, bit_depth);
        check_transform_luma(&h, bit_depth);
    }
    report("transform_luma");
}
