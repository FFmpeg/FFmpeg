/*
 * Copyright (C) 2002 Michael Niedermayer <michaelni@gmx.at>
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

#include <stdio.h>
#include <string.h>              /* for memset() */
#include <stdlib.h>
#include <inttypes.h>

#include "libavutil/common.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"

#include "libswscale/swscale.h"
#include "libswscale/rgb2rgb.h"

#define SIZE    1000
#define srcByte 0x55
#define dstByte 0xBB

#define FUNC(s, d, sa, da, n) { s, d, sa, da, #n, n }

static int run_alt32_case(SwsContext *ctx,
                          enum AVPixelFormat src_fmt, enum AVPixelFormat dst_fmt,
                          int w, int h, int sh, int src_flip, int dst_flip,
                          int bottom_up, const uint8_t *full_src,
                          const uint8_t *ref_dst)
{
    const int src_bpp  = av_pix_fmt_desc_get(src_fmt)->comp[0].step;
    const int dst_bpp  = av_pix_fmt_desc_get(dst_fmt)->comp[0].step;
    const int src_line = w * src_bpp;
    const int dst_line = w * dst_bpp;
    const int dst_str  = dst_flip ? -dst_line : dst_line;
    uint8_t *dst_buf   = av_malloc(h * dst_line);
    uint8_t *dst[4]    = { NULL };
    int dst_strides[4] = { dst_str, 0, 0, 0 };
    int ret            = 1;

    if (!dst_buf)
        return 1;

    memset(dst_buf, dstByte, h * dst_line);
    dst[0] = dst_flip ? dst_buf + (h - 1) * dst_line : dst_buf;

    if (sws_scale(ctx, (const uint8_t *const[]){ full_src, NULL, NULL, NULL },
                  (const int[]){ src_line, 0, 0, 0 },
                  bottom_up ? h : 0, 0, dst, dst_strides) != 0)
        goto end;

    for (int step = 0; step < h; step += sh) {
        const int cur_h       = FFMIN(sh, h - step);
        const int y           = bottom_up ? h - step - cur_h : step;
        const int src_str     = src_flip ? -src_line : src_line;
        uint8_t *slice_buf    = av_malloc(cur_h * src_line);
        const uint8_t *src[4] = { NULL };
        int src_strides[4]    = { src_str, 0, 0, 0 };
        int scaled;

        if (!slice_buf)
            goto end;

        for (int r = 0; r < cur_h; r++) {
            uint8_t *dst_row = src_flip ? slice_buf + (cur_h - 1 - r) * src_line
                                        : slice_buf + r * src_line;
            memcpy(dst_row, full_src + (y + r) * src_line, src_line);
        }
        src[0] = src_flip ? slice_buf + (cur_h - 1) * src_line : slice_buf;
        scaled = sws_scale(ctx, src, src_strides, y, cur_h, dst, dst_strides);
        av_free(slice_buf);
        if (scaled != cur_h)
            goto end;
    }

    for (int r = 0; r < h; r++) {
        const uint8_t *got = dst_flip ? dst_buf + (h - 1 - r) * dst_line
                                      : dst_buf + r * dst_line;
        if (memcmp(got, ref_dst + r * dst_line, dst_line)) {
            av_log(NULL, AV_LOG_ERROR,
                   "alt32 slice mismatch %s->%s w:%d sh:%d sf:%d df:%d bu:%d row:%d\n",
                   av_get_pix_fmt_name(src_fmt), av_get_pix_fmt_name(dst_fmt),
                   w, sh, src_flip, dst_flip, bottom_up, r);
            goto end;
        }
    }
    ret = 0;

end:
    av_free(dst_buf);
    return ret;
}

static int test_alt32_pair(enum AVPixelFormat src_fmt, enum AVPixelFormat dst_fmt)
{
    static const int widths[]   = { 1, 2, 7, 16, 19 };
    static const int slice_hs[] = { 1, 2, 4 };
    const int h                 = 4;
    const int src_bpp           = av_pix_fmt_desc_get(src_fmt)->comp[0].step;
    const int dst_bpp           = av_pix_fmt_desc_get(dst_fmt)->comp[0].step;

    for (size_t wi = 0; wi < FF_ARRAY_ELEMS(widths); wi++) {
        const int w             = widths[wi];
        const int src_line      = w * src_bpp;
        const int dst_line      = w * dst_bpp;
        uint8_t *full_src       = av_malloc(h * src_line);
        uint8_t *ref_dst        = av_malloc(h * dst_line);
        SwsContext *ctx         = sws_getContext(w, h, src_fmt, w, h, dst_fmt,
                                                 SWS_POINT, NULL, NULL, NULL);
        const uint8_t *src_p[4] = { full_src, NULL, NULL, NULL };
        uint8_t *ref_p[4]       = { ref_dst,  NULL, NULL, NULL };
        int src_s[4]            = { src_line, 0, 0, 0 };
        int dst_s[4]            = { dst_line, 0, 0, 0 };
        int failed              = 1;

        if (!full_src || !ref_dst || !ctx)
            goto next;

        for (int i = 0; i < h * src_line; i++)
            full_src[i] = (i * 37 + 13) & 0xFF;
        memset(ref_dst, dstByte, h * dst_line);

        if (sws_scale(ctx, src_p, src_s, 0, h, ref_p, dst_s) != h)
            goto next;

        failed = 0;
        for (size_t si = 0; si < FF_ARRAY_ELEMS(slice_hs) && !failed; si++)
            for (int sf = 0; sf < 2 && !failed; sf++)
                for (int df = 0; df < 2 && !failed; df++)
                    for (int bu = 0; bu < 2 && !failed; bu++)
                        failed |= run_alt32_case(ctx, src_fmt, dst_fmt, w, h,
                                                 slice_hs[si], sf, df, bu,
                                                 full_src, ref_dst);

next:
        sws_freeContext(ctx);
        av_free(ref_dst);
        av_free(full_src);
        if (failed)
            return 1;
    }
    return 0;
}

static int test_alt32_slices(void)
{
    static const enum AVPixelFormat alt32_fmts[] = {
        AV_PIX_FMT_RGB32_1, AV_PIX_FMT_BGR32_1,
    };
    static const enum AVPixelFormat rgb_fmts[] = {
        AV_PIX_FMT_RGB24,    AV_PIX_FMT_BGR24,
        AV_PIX_FMT_RGB565LE, AV_PIX_FMT_BGR565LE,
        AV_PIX_FMT_RGB555LE, AV_PIX_FMT_BGR555LE,
        AV_PIX_FMT_RGB565BE, AV_PIX_FMT_BGR565BE,
        AV_PIX_FMT_RGB555BE, AV_PIX_FMT_BGR555BE,
    };

    const int orig_log_level = av_log_get_level();
    int failed = 0;

    av_log_set_level(AV_LOG_ERROR);
    for (size_t a = 0; a < FF_ARRAY_ELEMS(alt32_fmts) && !failed; a++) {
        for (size_t r = 0; r < FF_ARRAY_ELEMS(rgb_fmts) && !failed; r++) {
            failed |= test_alt32_pair(alt32_fmts[a], rgb_fmts[r]);
#if !AV_HAVE_BIGENDIAN
            failed |= test_alt32_pair(rgb_fmts[r], alt32_fmts[a]);
#endif
        }
    }
    av_log_set_level(orig_log_level);
    return failed;
}

int main(int argc, char **argv)
{
    int i, funcNum;
    uint8_t *srcBuffer = av_malloc(SIZE);
    uint8_t *dstBuffer = av_malloc(SIZE);
    int failedNum      = 0;
    int passedNum      = 0;

    if (!srcBuffer || !dstBuffer) {
        av_free(srcBuffer);
        av_free(dstBuffer);
        return -1;
    }

    av_log(NULL, AV_LOG_INFO, "memory corruption test ...\n");
    ff_sws_rgb2rgb_init();

    for (funcNum = 0; ; funcNum++) {
        struct func_info_s {
            int src_bpp;
            int dst_bpp;
            int src_step;
            int dst_step;
            const char *name;
            void (*func)(const uint8_t *src, uint8_t *dst, int src_size);
        } func_info[] = {
            FUNC(2, 2, 4, 4, rgb12to15),
            FUNC(2, 2, 2, 2, rgb15to16),
            FUNC(2, 3, 4, 4, rgb15to24),
            FUNC(2, 4, 4, 1, rgb15to32),
            FUNC(2, 3, 4, 4, rgb16to24),
            FUNC(2, 4, 4, 1, rgb16to32),
            FUNC(3, 2, 4, 4, rgb24to15),
            FUNC(3, 2, 4, 4, rgb24to16),
            FUNC(3, 4, 4, 1, rgb24to32),
            FUNC(4, 2, 1, 4, rgb32to15),
            FUNC(4, 2, 1, 4, rgb32to16),
            FUNC(4, 3, 1, 4, rgb32to24),
            FUNC(2, 2, 2, 2, rgb16to15),
            FUNC(2, 2, 4, 4, rgb12tobgr12),
            FUNC(2, 2, 4, 4, rgb15tobgr15),
            FUNC(2, 2, 4, 4, rgb15tobgr16),
            FUNC(2, 3, 4, 4, rgb15tobgr24),
            FUNC(2, 4, 4, 1, rgb15tobgr32),
            FUNC(2, 2, 4, 4, rgb16tobgr15),
            FUNC(2, 2, 4, 4, rgb16tobgr16),
            FUNC(2, 3, 4, 4, rgb16tobgr24),
            FUNC(2, 4, 4, 1, rgb16tobgr32),
            FUNC(3, 2, 4, 4, rgb24tobgr15),
            FUNC(3, 2, 4, 4, rgb24tobgr16),
            FUNC(3, 3, 4, 4, rgb24tobgr24),
            FUNC(3, 4, 4, 1, rgb24tobgr32),
            FUNC(4, 2, 1, 4, rgb32tobgr15),
            FUNC(4, 2, 1, 4, rgb32tobgr16),
            FUNC(4, 3, 1, 4, rgb32tobgr24),
            FUNC(4, 4, 4, 4, shuffle_bytes_2103), /* rgb32tobgr32 */
            FUNC(6, 6, 4, 4, rgb48tobgr48_nobswap),
            FUNC(6, 6, 4, 4, rgb48tobgr48_bswap),
            FUNC(8, 6, 4, 4, rgb64to48_nobswap),
            FUNC(8, 6, 4, 4, rgb64to48_bswap),
            FUNC(8, 6, 4, 4, rgb64tobgr48_nobswap),
            FUNC(8, 6, 4, 4, rgb64tobgr48_bswap),
            FUNC(0, 0, 0, 0, NULL)
        };
        int width;
        int failed = 0;
        int srcBpp = 0;
        int dstBpp = 0;

        if (!func_info[funcNum].func)
            break;

        av_log(NULL, AV_LOG_INFO, ".");
        memset(srcBuffer, srcByte, SIZE);

        for (width = 63; width > 0; width--) {
            int dstOffset;
            for (dstOffset = 128; dstOffset < 196; dstOffset += func_info[funcNum].dst_step) {
                int srcOffset;
                memset(dstBuffer, dstByte, SIZE);

                for (srcOffset = 128; srcOffset < 196; srcOffset += func_info[funcNum].src_step) {
                    uint8_t *src     = srcBuffer + srcOffset;
                    uint8_t *dst     = dstBuffer + dstOffset;
                    const char *name = NULL;

                    // don't fill the screen with shit ...
                    if (failed)
                        break;

                    srcBpp = func_info[funcNum].src_bpp;
                    dstBpp = func_info[funcNum].dst_bpp;
                    name   = func_info[funcNum].name;

                    func_info[funcNum].func(src, dst, width * srcBpp);

                    if (!srcBpp)
                        break;

                    for (i = 0; i < SIZE; i++) {
                        if (srcBuffer[i] != srcByte) {
                            av_log(NULL, AV_LOG_INFO,
                                   "src damaged at %d w:%d src:%d dst:%d %s\n",
                                   i, width, srcOffset, dstOffset, name);
                            failed = 1;
                            break;
                        }
                    }
                    for (i = 0; i < dstOffset; i++) {
                        if (dstBuffer[i] != dstByte) {
                            av_log(NULL, AV_LOG_INFO,
                                   "dst damaged at %d w:%d src:%d dst:%d %s\n",
                                   i, width, srcOffset, dstOffset, name);
                            failed = 1;
                            break;
                        }
                    }
                    for (i = dstOffset + width * dstBpp; i < SIZE; i++) {
                        if (dstBuffer[i] != dstByte) {
                            av_log(NULL, AV_LOG_INFO,
                                   "dst damaged at %d w:%d src:%d dst:%d %s\n",
                                   i, width, srcOffset, dstOffset, name);
                            failed = 1;
                            break;
                        }
                    }
                }
            }
        }
        if (failed)
            failedNum++;
        else if (srcBpp)
            passedNum++;
    }

    av_log(NULL, AV_LOG_INFO,
           "\n%d converters passed, %d converters randomly overwrote memory\n",
           passedNum, failedNum);
    av_free(srcBuffer);
    av_free(dstBuffer);
    if (failedNum)
        return failedNum;
    return test_alt32_slices();
}
