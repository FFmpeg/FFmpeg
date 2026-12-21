/*
 * Copyright (c) 2013 Paul B Mahol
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

#include "libavutil/common.h"
#include "libavutil/intfloat.h"
#include "avfilter.h"
#include "video.h"
#include "blend.h"

#undef PIXEL
#undef MAX
#undef HALF
#undef CLIP

#if DEPTH == 8
#define PIXEL uint8_t
#define MAX 255
#define HALF 128
#define CLIP(x) (av_clip_uint8(x))
#define BUILD_TYPE_SPECIFIC_FUNCS
#elif DEPTH == 32
#define PIXEL float
#define MAX 1.f
#define HALF 0.5f
#define CLIP(x) (x)
#define BUILD_TYPE_SPECIFIC_FUNCS
#else
#define PIXEL uint16_t
#define MAX ((1 << DEPTH) - 1)
#define HALF (1 << (DEPTH - 1))
#define CLIP(x) ((int)av_clip_uintp2(x, DEPTH))
#if DEPTH == 16
#define BUILD_TYPE_SPECIFIC_FUNCS
#endif
#endif

#undef MULDIV
#undef MULTIPLY
#undef SCREEN
#undef BURN
#undef DODGE
#undef GEOMETRIC
#undef INT2FLOAT
#undef FLOAT2INT
#undef MDIV
#undef LRINTF

#if DEPTH < 32
// a * b / c limited to MAX, unsigned since 16-bit products overflow int
#define MULDIV(a, b, c)   ((int)FFMIN((unsigned)(a) * (b) / (c), MAX))
#define MULTIPLY(x, a, b) ((x) * MULDIV(a, b, MAX))
#define SCREEN(x, a, b)   (MAX - (x) * MULDIV(MAX - (a), MAX - (b), MAX))
#define BURN(a, b)        (((a) == 0) ? (a) : MAX - MULDIV(MAX - (b), 1 << DEPTH, a))
#define DODGE(a, b)       (((a) == MAX) ? (a) : MULDIV(b, 1 << DEPTH, MAX - (a)))
#define GEOMETRIC(a, b)   (lrintf(sqrtf((unsigned)A * B)))
#define INT2FLOAT(x)  (x)
#define FLOAT2INT(x)  (x)
#define MDIV (0.125f * (1 << DEPTH))
#define LRINTF(x) lrintf(x)
#else
#define MULDIV(a, b, c)   ((a) * (b) / (c))
#define MULTIPLY(x, a, b) ((x) * (((a) * (b)) / 1.0))
#define SCREEN(x, a, b)   (1.0 - (x) * ((1.0 - (a)) * (1.0 - (b)) / 1.0))
#define BURN(a, b)        (((a) <= 0.0) ? (a) : FFMAX(0.0, 1.0 - (1.0 - (b)) / (a)))
#define DODGE(a, b)       (((a) >= 1.0) ? (a) : FFMIN(1.0, ((b) / (1.0 - (a)))))
#define GEOMETRIC(a, b)   (sqrtf(fmaxf(A, 0) * fmaxf(B, 0)))
#define INT2FLOAT(x) av_int2float(x)
#define FLOAT2INT(x) av_float2int(x)
#define MDIV 0.125f
#define LRINTF(x) (x)
#endif

#define A top[j]
#define B bottom[j]

#define fn2(a, b)          blend_##a##_##b##bit
#define fn1(name, depth)   fn2(name, depth)
#define fn0(name)          fn1(name, DEPTH)

#define fn(NAME, EXPR)                                       \
static void fn0(NAME)(const uint8_t *_top, ptrdiff_t top_linesize, \
     const uint8_t *_bottom, ptrdiff_t bottom_linesize,       \
     uint8_t *_dst, ptrdiff_t dst_linesize,                   \
     ptrdiff_t width, ptrdiff_t height,                       \
     FilterParams *param, SliceParams *sliceparam)            \
{                                                                                   \
    const float opacity = param->opacity;                                           \
                                                                                    \
    for (int i = 0; i < height; i++) {                                              \
        const PIXEL *top = (const PIXEL *)_top;                                     \
        const PIXEL *bottom = (const PIXEL *)_bottom;                               \
        PIXEL *dst = (PIXEL *)_dst;                                                 \
        for (int j = 0; j < width; j++) {                                           \
            dst[j] = top[j] + ((EXPR)-top[j]) * opacity;                            \
        }                                                                           \
        _dst    += dst_linesize;                                                    \
        _top    += top_linesize;                                                    \
        _bottom += bottom_linesize;                                                 \
    }                                                                               \
}

fn(addition,   FFMIN(MAX, A + B))
fn(grainmerge, CLIP(A + B - HALF))
fn(multiply,   MULTIPLY(1, A, B))
fn(multiply128,CLIP((A - HALF) * B / MDIV + HALF))
fn(negation,   MAX - FFABS(MAX - A - B))
fn(extremity,  FFABS(MAX - A - B))
fn(grainextract, CLIP(HALF + A - B))
fn(screen,     SCREEN(1, A, B))
fn(overlay,    (A < HALF) ? MULTIPLY(2, A, B) : SCREEN(2, A, B))
fn(hardlight,  (B < HALF) ? MULTIPLY(2, B, A) : SCREEN(2, B, A))
fn(hardmix,    (A < (MAX - B)) ? 0: MAX)
fn(heat,       (A == 0) ? 0 : MAX - FFMIN(MULDIV(MAX - B, MAX - B, A), MAX))
fn(freeze,     (B == 0) ? 0 : MAX - FFMIN(MULDIV(MAX - A, MAX - A, B), MAX))
fn(divide,     CLIP(B == 0 ? MAX : MULDIV(MAX, A, B)))
fn(dodge,      DODGE(A, B))
fn(burn,       BURN(A, B))
fn(softlight,  CLIP(MULDIV(A, A, MAX) + (2 * (B * ((A * (MAX - A)) / MAX) / MAX))))
#if DEPTH == 16
// same result as below, the unsigned wraparound cancels out
fn(exclusion,  (int)(((unsigned)(A + B) * MAX - 2U * A * B + MAX - 1) / MAX))
#else
fn(exclusion,  A + B - 2 * A * B / MAX)
#endif
fn(pinlight,   (B < HALF) ? FFMIN(A, 2 * B) : FFMAX(A, 2 * (B - HALF)))
fn(phoenix,    FFMIN(A, B) - FFMAX(A, B) + MAX)
fn(reflect,    (B == MAX) ? B : FFMIN(MAX, MULDIV(A, A, MAX - B)))
fn(glow,       (A == MAX) ? A : FFMIN(MAX, MULDIV(B, B, MAX - A)))
fn(vividlight, (A < HALF) ? BURN(2 * A, B) : DODGE(2 * (A - HALF), B))
fn(linearlight,CLIP((B < HALF) ? B + 2 * A - MAX : B + 2 * (A - HALF)))
fn(softdifference,CLIP((A > B) ? (B == MAX) ? 0 : MULDIV(A - B, MAX, MAX - B) : (B == 0) ? 0 : MULDIV(B - A, MAX, B)))
fn(bleach,     CLIP((MAX - B) + (MAX - A) - MAX))
fn(stain,      CLIP(2 * MAX - A - B))
fn(interpolate,LRINTF(MAX * (2 - cosf(A * M_PI / MAX) - cosf(B * M_PI / MAX)) * 0.25f))
#if DEPTH == 32
fn(hardoverlay,A == MAX ? MAX : FFMIN(MAX, MULDIV(MAX, B, 2 * MAX - 2 * A) * (A > HALF) + MULDIV(2 * A, B, MAX) * (A <= HALF)))
#else
fn(hardoverlay,A == MAX ? MAX : MULDIV(FFMIN(2 * A, MAX), B, A > HALF ? 2 * (MAX - A) : MAX))
#endif

#ifdef BUILD_TYPE_SPECIFIC_FUNCS
fn(average,    (A + B) / 2)
fn(subtract,   FFMAX(0, A - B))
fn(difference, FFABS(A - B))
fn(darken,     FFMIN(A, B))
fn(lighten,    FFMAX(A, B))
fn(and,        INT2FLOAT(FLOAT2INT(A) & FLOAT2INT(B)))
fn(or,         INT2FLOAT(FLOAT2INT(A) | FLOAT2INT(B)))
fn(xor,        INT2FLOAT(FLOAT2INT(A) ^ FLOAT2INT(B)))
fn(geometric,  GEOMETRIC(A, B))
fn(harmonic,   A == 0 && B == 0 ? 0 : 2LL * A * B / (A + B))
#undef BUILD_TYPE_SPECIFIC_FUNCS
#endif
