/*
 * Copyright (C) 2022 Loongson Technology Corporation Limited
 * Contributed by Hao Chen(chenhao@loongson.cn)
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

#ifndef SWSCALE_LOONGARCH_SWSCALE_LOONGARCH_H
#define SWSCALE_LOONGARCH_SWSCALE_LOONGARCH_H

#include "libswscale/swscale.h"
#include "libswscale/swscale_internal.h"
#include "config.h"

static av_always_inline void ff_yuv2rgb_clip_table_indices_loongarch(int *y1, int *y2,
                                                                      int *u, int *v)
{
    /* U and V already include YUVRGB_TABLE_HEADROOM. */
    *y1 = av_clip(*y1, -YUVRGB_TABLE_LUMA_HEADROOM,
                 255 + YUVRGB_TABLE_LUMA_HEADROOM);
    *y2 = av_clip(*y2, -YUVRGB_TABLE_LUMA_HEADROOM,
                 255 + YUVRGB_TABLE_LUMA_HEADROOM);
    *u  = av_clip(*u, 0, 255 + 2 * YUVRGB_TABLE_HEADROOM);
    *v  = av_clip(*v, 0, 255 + 2 * YUVRGB_TABLE_HEADROOM);
}

/* Copy from libswscale/output.c */
static av_always_inline void
ff_yuv2rgb_write_loongarch(SwsInternal *c, uint8_t *_dest, int i, int Y1, int Y2,
                           const void *_r, const void *_g, const void *_b,
                           int y, enum AVPixelFormat target)
{
    if (target == AV_PIX_FMT_ARGB || target == AV_PIX_FMT_RGBA ||
        target == AV_PIX_FMT_ABGR || target == AV_PIX_FMT_BGRA) {
        uint32_t *dest = (uint32_t *) _dest;
        const uint32_t *r = (const uint32_t *) _r;
        const uint32_t *g = (const uint32_t *) _g;
        const uint32_t *b = (const uint32_t *) _b;
        uint32_t rgb1, rgb2;

        if (c->yuv2rgb_all_safe || ff_yuv2rgb_luma_safe(c, Y1, Y2)) {
            rgb1 = r[Y1] + g[Y1] + b[Y1];
            rgb2 = r[Y2] + g[Y2] + b[Y2];
        } else {
            rgb1 = ff_yuv2rgb32_pixel(c, r, g, b, Y1);
            rgb2 = ff_yuv2rgb32_pixel(c, r, g, b, Y2);
        }

#if !CONFIG_SMALL && defined(ASSERT_LEVEL) && ASSERT_LEVEL > 1
        {
            int sh = (target == AV_PIX_FMT_RGB32_1 ||
                      target == AV_PIX_FMT_BGR32_1) ? 0 : 24;
            av_assert2(((rgb1 >> sh) & 0xFF) == 0xFF);
        }
#endif
        dest[i * 2 + 0] = rgb1;
        dest[i * 2 + 1] = rgb2;
    } else if (target == AV_PIX_FMT_RGB24 || target == AV_PIX_FMT_BGR24) {
        uint8_t *dest = (uint8_t *) _dest;
        const uint8_t *r = (const uint8_t *) _r;
        const uint8_t *g = (const uint8_t *) _g;
        const uint8_t *b = (const uint8_t *) _b;

#define r_b ((target == AV_PIX_FMT_RGB24) ? r : b)
#define b_r ((target == AV_PIX_FMT_RGB24) ? b : r)

        if (c->yuv2rgb_all_safe || ff_yuv2rgb_luma_safe(c, Y1, Y2)) {
            dest[i * 6 + 0] = r_b[Y1];
            dest[i * 6 + 1] =   g[Y1];
            dest[i * 6 + 2] = b_r[Y1];
            dest[i * 6 + 3] = r_b[Y2];
            dest[i * 6 + 4] =   g[Y2];
            dest[i * 6 + 5] = b_r[Y2];
        } else {
            dest[i * 6 + 0] = ff_yuv2rgb8_lookup(c, r_b, 0, Y1);
            dest[i * 6 + 1] = ff_yuv2rgb8_lookup(c,   g, 0, Y1);
            dest[i * 6 + 2] = ff_yuv2rgb8_lookup(c, b_r, 0, Y1);
            dest[i * 6 + 3] = ff_yuv2rgb8_lookup(c, r_b, 0, Y2);
            dest[i * 6 + 4] = ff_yuv2rgb8_lookup(c,   g, 0, Y2);
            dest[i * 6 + 5] = ff_yuv2rgb8_lookup(c, b_r, 0, Y2);
        }
#undef r_b
#undef b_r
    } else if (target == AV_PIX_FMT_RGB565 || target == AV_PIX_FMT_BGR565 ||
               target == AV_PIX_FMT_RGB555 || target == AV_PIX_FMT_BGR555 ||
               target == AV_PIX_FMT_RGB444 || target == AV_PIX_FMT_BGR444) {
        uint16_t *dest = (uint16_t *) _dest;
        const uint16_t *r = (const uint16_t *) _r;
        const uint16_t *g = (const uint16_t *) _g;
        const uint16_t *b = (const uint16_t *) _b;
        int dr1, dg1, db1, dr2, dg2, db2;

        if (target == AV_PIX_FMT_RGB565 || target == AV_PIX_FMT_BGR565) {
            dr1 = ff_dither_2x2_8[ y & 1     ][0];
            dg1 = ff_dither_2x2_4[ y & 1     ][0];
            db1 = ff_dither_2x2_8[(y & 1) ^ 1][0];
            dr2 = ff_dither_2x2_8[ y & 1     ][1];
            dg2 = ff_dither_2x2_4[ y & 1     ][1];
            db2 = ff_dither_2x2_8[(y & 1) ^ 1][1];
        } else if (target == AV_PIX_FMT_RGB555 || target == AV_PIX_FMT_BGR555) {
            dr1 = ff_dither_2x2_8[ y & 1     ][0];
            dg1 = ff_dither_2x2_8[ y & 1     ][1];
            db1 = ff_dither_2x2_8[(y & 1) ^ 1][0];
            dr2 = ff_dither_2x2_8[ y & 1     ][1];
            dg2 = ff_dither_2x2_8[ y & 1     ][0];
            db2 = ff_dither_2x2_8[(y & 1) ^ 1][1];
        } else {
            dr1 = ff_dither_4x4_16[ y & 3     ][0];
            dg1 = ff_dither_4x4_16[ y & 3     ][1];
            db1 = ff_dither_4x4_16[(y & 3) ^ 3][0];
            dr2 = ff_dither_4x4_16[ y & 3     ][1];
            dg2 = ff_dither_4x4_16[ y & 3     ][0];
            db2 = ff_dither_4x4_16[(y & 3) ^ 3][1];
        }

        if (c->yuv2rgb_all_safe || ff_yuv2rgb_luma_safe(c, Y1, Y2)) {
            dest[i * 2 + 0] = r[Y1 + dr1] + g[Y1 + dg1] + b[Y1 + db1];
            dest[i * 2 + 1] = r[Y2 + dr2] + g[Y2 + dg2] + b[Y2 + db2];
        } else {
            dest[i * 2 + 0] = ff_yuv2rgb16_pixel(c, r, g, b, Y1, dr1, dg1, db1);
            dest[i * 2 + 1] = ff_yuv2rgb16_pixel(c, r, g, b, Y2, dr2, dg2, db2);
        }
    } else /* 8/4 bits */ {
        uint8_t *dest = (uint8_t *) _dest;
        const uint8_t *r = (const uint8_t *) _r;
        const uint8_t *g = (const uint8_t *) _g;
        const uint8_t *b = (const uint8_t *) _b;
        int dr1, dg1, db1, dr2, dg2, db2;

        if (target == AV_PIX_FMT_RGB8 || target == AV_PIX_FMT_BGR8) {
            const uint8_t * const d64 = ff_dither_8x8_73[y & 7];
            const uint8_t * const d32 = ff_dither_8x8_32[y & 7];
            dr1 = dg1 = d32[(i * 2 + 0) & 7];
            db1 =       d64[(i * 2 + 0) & 7];
            dr2 = dg2 = d32[(i * 2 + 1) & 7];
            db2 =       d64[(i * 2 + 1) & 7];
        } else {
            const uint8_t * const d64  = ff_dither_8x8_73 [y & 7];
            const uint8_t * const d128 = ff_dither_8x8_220[y & 7];
            dr1 = db1 = d128[(i * 2 + 0) & 7];
            dg1 =        d64[(i * 2 + 0) & 7];
            dr2 = db2 = d128[(i * 2 + 1) & 7];
            dg2 =        d64[(i * 2 + 1) & 7];
        }

        if (target == AV_PIX_FMT_RGB4 || target == AV_PIX_FMT_BGR4) {
            if (c->yuv2rgb_all_safe || ff_yuv2rgb_luma_safe(c, Y1, Y2)) {
                dest[i] = r[Y1 + dr1] + g[Y1 + dg1] + b[Y1 + db1] +
                          ((r[Y2 + dr2] + g[Y2 + dg2] + b[Y2 + db2]) << 4);
            } else {
                dest[i] = ff_yuv2rgb8_pixel(c, r, g, b, Y1, dr1, dg1, db1) +
                         (ff_yuv2rgb8_pixel(c, r, g, b, Y2, dr2, dg2, db2) << 4);
            }
        } else if (c->yuv2rgb_all_safe || ff_yuv2rgb_luma_safe(c, Y1, Y2)) {
            dest[i * 2 + 0] = r[Y1 + dr1] + g[Y1 + dg1] + b[Y1 + db1];
            dest[i * 2 + 1] = r[Y2 + dr2] + g[Y2 + dg2] + b[Y2 + db2];
        } else {
            dest[i * 2 + 0] = ff_yuv2rgb8_pixel(c, r, g, b, Y1, dr1, dg1, db1);
            dest[i * 2 + 1] = ff_yuv2rgb8_pixel(c, r, g, b, Y2, dr2, dg2, db2);
        }
    }
}

void ff_hscale_8_to_15_lsx(enum AVPixelFormat src_format, int16_t *dst, int dstW,
                           const uint8_t *src, const int16_t *filter,
                           const int32_t *filterPos, int filterSize);

void ff_hscale_8_to_19_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                           const uint8_t *src, const int16_t *filter,
                           const int32_t *filterPos, int filterSize);

void ff_hscale_16_to_15_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                            const uint8_t *_src, const int16_t *filter,
                            const int32_t *filterPos, int filterSize);

void ff_hscale_16_to_15_sub_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                                const uint8_t *_src, const int16_t *filter,
                                const int32_t *filterPos, int filterSize, int sh);

void ff_hscale_16_to_19_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                            const uint8_t *_src, const int16_t *filter,
                            const int32_t *filterPos, int filterSize);

void ff_hscale_16_to_19_sub_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                                const uint8_t *_src, const int16_t *filter,
                                const int32_t *filterPos, int filterSize, int sh);

void ff_hyscale_fast_lsx(SwsInternal *c, int16_t *dst, int dstWidth,
                         const uint8_t *src, int srcW, int xInc);

void ff_hcscale_fast_lsx(SwsInternal *c, int16_t *dst1, int16_t *dst2,
                         int dstWidth, const uint8_t *src1,
                         const uint8_t *src2, int srcW, int xInc);

void lumRangeFromJpeg_lsx(int16_t *dst, int width, uint32_t coeff, int64_t offset);
void chrRangeFromJpeg_lsx(int16_t *dstU, int16_t *dstV, int width, uint32_t coeff, int64_t offset);
void lumRangeToJpeg_lsx(int16_t *dst, int width, uint32_t coeff, int64_t offset);
void chrRangeToJpeg_lsx(int16_t *dstU, int16_t *dstV, int width, uint32_t coeff, int64_t offset);

void planar_rgb_to_uv_lsx(uint8_t *_dstU, uint8_t *_dstV, const uint8_t *src[4],
                          int width, int32_t *rgb2yuv, void *opq);

void planar_rgb_to_y_lsx(uint8_t *_dst, const uint8_t *src[4], int width,
                         int32_t *rgb2yuv, void *opq);

void yuv2planeX_8_lsx(const int16_t *filter, int filterSize,
                         const int16_t **src, uint8_t *dest, int dstW,
                         const uint8_t *dither, int offset);

void yuv2plane1_8_lsx(const int16_t *src, uint8_t *dest, int dstW,
                      const uint8_t *dither, int offset);

void yuy2ToUV_lsx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                  const uint8_t *src2, int width, uint32_t *unused, void *opq);

void yvy2ToUV_lsx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                  const uint8_t *src2, int width, uint32_t *unused, void *opq);

void uyvyToUV_lsx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                  const uint8_t *src2, int width, uint32_t *unused, void *opq);

void nv12ToUV_lsx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                  const uint8_t *src2, int width, uint32_t *unused, void *opq);

void nv21ToUV_lsx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                  const uint8_t *src2, int width, uint32_t *unused, void *opq);

void abgrToA_lsx(uint8_t *_dst, const uint8_t *src, const uint8_t *unused1,
                 const uint8_t *unused2, int width, uint32_t *unused, void *opq);

void rgbaToA_lsx(uint8_t *_dst, const uint8_t *src, const uint8_t *unused1,
                 const uint8_t *unused2, int width, uint32_t *unused, void *opq);

av_cold void ff_sws_init_input_lsx(SwsInternal *c);

av_cold void ff_sws_init_output_lsx(SwsInternal *c,
                                    yuv2planar1_fn *yuv2plane1,
                                    yuv2planarX_fn *yuv2planeX,
                                    yuv2interleavedX_fn *yuv2nv12cX,
                                    yuv2packed1_fn *yuv2packed1,
                                    yuv2packed2_fn *yuv2packed2,
                                    yuv2packedX_fn *yuv2packedX,
                                    yuv2anyX_fn *yuv2anyX);

int yuv420_rgb24_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                     int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_bgr24_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                     int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_rgba32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                      int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_bgra32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                      int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_argb32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                      int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_abgr32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                      int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

#if HAVE_LASX
void ff_hscale_8_to_15_lasx(enum AVPixelFormat src_format, int16_t *dst, int dstW,
                            const uint8_t *src, const int16_t *filter,
                            const int32_t *filterPos, int filterSize);

void ff_hscale_8_to_19_lasx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                            const uint8_t *src, const int16_t *filter,
                            const int32_t *filterPos, int filterSize);

void ff_hscale_16_to_19_lasx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                             const uint8_t *_src, const int16_t *filter,
                             const int32_t *filterPos, int filterSize);

void ff_hscale_16_to_15_lasx(enum AVPixelFormat src_format, int16_t *dst, int dstW,
                             const uint8_t *_src, const int16_t *filter,
                             const int32_t *filterPos, int filterSize);

void lumRangeFromJpeg_lasx(int16_t *dst, int width, uint32_t coeff, int64_t offset);
void chrRangeFromJpeg_lasx(int16_t *dstU, int16_t *dstV, int width, uint32_t coeff, int64_t offset);
void lumRangeToJpeg_lasx(int16_t *dst, int width, uint32_t coeff, int64_t offset);
void chrRangeToJpeg_lasx(int16_t *dstU, int16_t *dstV, int width, uint32_t coeff, int64_t offset);

void planar_rgb_to_uv_lasx(uint8_t *_dstU, uint8_t *_dstV, const uint8_t *src[4],
                           int width, int32_t *rgb2yuv, void *opq);

void planar_rgb_to_y_lasx(uint8_t *_dst, const uint8_t *src[4], int width,
                          int32_t *rgb2yuv, void *opq);

int yuv420_rgb24_lasx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                      int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_bgr24_lasx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                      int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_rgba32_lasx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                       int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_bgra32_lasx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                       int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_argb32_lasx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                       int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int yuv420_abgr32_lasx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                       int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

void ff_interleave_bytes_lasx(const uint8_t *src1, const uint8_t *src2,
                              uint8_t *dest, int width, int height,
                              int src1Stride, int src2Stride, int dstStride);

void yuv2planeX_8_lasx(const int16_t *filter, int filterSize,
                          const int16_t **src, uint8_t *dest, int dstW,
                          const uint8_t *dither, int offset);

void yuv2plane1_8_lasx(const int16_t *src, uint8_t *dest, int dstW,
                      const uint8_t *dither, int offset);

void yuy2ToUV_lasx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                   const uint8_t *src2, int width, uint32_t *unused, void *opq);

void yvy2ToUV_lasx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                   const uint8_t *src2, int width, uint32_t *unused, void *opq);

void uyvyToUV_lasx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                   const uint8_t *src2, int width, uint32_t *unused, void *opq);

void nv12ToUV_lasx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                   const uint8_t *src2, int width, uint32_t *unused, void *opq);

void nv21ToUV_lasx(uint8_t *dstU, uint8_t *dstV, const uint8_t *unused0, const uint8_t *src1,
                   const uint8_t *src2, int width, uint32_t *unused, void *opq);

void abgrToA_lasx(uint8_t *_dst, const uint8_t *src, const uint8_t *unused1,
                  const uint8_t *unused2, int width, uint32_t *unused, void *opq);

void rgbaToA_lasx(uint8_t *_dst, const uint8_t *src, const uint8_t *unused1,
                  const uint8_t *unused2, int width, uint32_t *unused, void *opq);

av_cold void ff_sws_init_input_lasx(SwsInternal *c);

av_cold void ff_sws_init_output_lasx(SwsInternal *c,
                                     yuv2planar1_fn *yuv2plane1,
                                     yuv2planarX_fn *yuv2planeX,
                                     yuv2interleavedX_fn *yuv2nv12cX,
                                     yuv2packed1_fn *yuv2packed1,
                                     yuv2packed2_fn *yuv2packed2,
                                     yuv2packedX_fn *yuv2packedX,
                                     yuv2anyX_fn *yuv2anyX);
#endif // #if HAVE_LASX

int yuv420_nv12_bgra32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv21_bgra32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv12_rgba32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv21_rgba32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv12_argb32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv21_argb32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv12_abgr32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int yuv420_nv21_abgr32_lsx(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                           int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

int ff_nv12ToRgb32_c(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                     int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);
int ff_nv21ToRgb32_c(SwsInternal *c, const uint8_t *const src[], const int srcStride[],
                     int srcSliceY, int srcSliceH, uint8_t *const dst[], const int dstStride[]);

#endif /* SWSCALE_LOONGARCH_SWSCALE_LOONGARCH_H */
