/*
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

#include "checkasm.h"
#include "libavfilter/vf_pullup.h"
#include "libavutil/mem_internal.h"

#define STRIDE (2 * 13)
#define OFFSET 3
#define ROWS   6
#define SIZE   (STRIDE * ROWS)

static void fill(uint8_t *buf, int mode, int hi)
{
    for (int i = 0; i < SIZE; i++) {
        switch (mode) {
        case 0: buf[i] = rnd();                          break;
        case 1: buf[i] = (rnd() & 1) * 255;              break;
        case 2: buf[i] = hi * 255;                       break;
        case 3: buf[i] = ((i / STRIDE + hi) & 1) * 255;  break;
        }
    }
}

static void check_metric(int (*func)(const uint8_t *, const uint8_t *, ptrdiff_t),
                         const char *name)
{
    LOCAL_ALIGNED_16(uint8_t, buf0, [SIZE]);
    LOCAL_ALIGNED_16(uint8_t, buf1, [SIZE]);
    /* comb reads one row above b */
    const uint8_t *a = buf0 + STRIDE + OFFSET;
    const uint8_t *b = buf1 + STRIDE + OFFSET;

    declare_func(int, const uint8_t *a, const uint8_t *b, ptrdiff_t s);

    if (!check_func(func, "pullup_%s", name))
        return;

    for (int mode = 0; mode < 4; mode++) {
        for (int n = 0; n < 4; n++) {
            int res_ref, res_new;

            fill(buf0, mode, n & 1);
            fill(buf1, mode, n >> 1);
            res_ref = call_ref(a, b, STRIDE);
            res_new = call_new(a, b, STRIDE);
            if (res_ref != res_new) {
                fprintf(stderr, "pullup_%s: %d != %d\n", name, res_ref, res_new);
                fail();
            }
        }
    }
    bench_new(a, b, STRIDE);
}

void checkasm_check_vf_pullup(void)
{
    PullupContext s;

    ff_pullup_init_dsp(&s);

    check_metric(s.diff, "diff");
    report("diff");
    check_metric(s.comb, "comb");
    report("comb");
    check_metric(s.var, "var");
    report("var");
}
