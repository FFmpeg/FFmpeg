/*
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
#include "libavutil/pixdesc.h"

#include "libswscale/rgb2rgb.h"
#include "libswscale/swscale.h"
#include "libswscale/swscale_internal.h"

#include "checkasm.h"

#define randomize_buffers(buf, size)      \
    do {                                  \
        int j;                            \
        for (j = 0; j < size; j+=4)       \
            AV_WN32(buf + j, rnd());      \
    } while (0)

static const uint8_t width[] = {12, 16, 20, 32, 36, 128};
static const struct {uint8_t w, h;} planes[] = {
    {12,16}, {16,16}, {20,23}, {32,18}, {8,128}, {128,128},
    {1,1}, {1,4}, {3,8}, {13,16}, {21,9}, {63,7}, {127,5},
    {13,1}, {32,1}, {66,1}
};

#define MAX_STRIDE 128
#define MAX_HEIGHT 128

static void check_shuffle_bytes(void * func, const char * report)
{
    int i;
    LOCAL_ALIGNED_32(uint8_t, src0, [MAX_STRIDE]);
    LOCAL_ALIGNED_32(uint8_t, src1, [MAX_STRIDE]);
    LOCAL_ALIGNED_32(uint8_t, dst0, [MAX_STRIDE]);
    LOCAL_ALIGNED_32(uint8_t, dst1, [MAX_STRIDE]);

    declare_func(void, const uint8_t *src, uint8_t *dst, int src_size);

    memset(dst0, 0, MAX_STRIDE);
    memset(dst1, 0, MAX_STRIDE);
    randomize_buffers(src0, MAX_STRIDE);
    memcpy(src1, src0, MAX_STRIDE);

    if (check_func(func, "%s", report)) {
        for (i = 0; i < 6; i ++) {
            call_ref(src0, dst0, width[i]);
            call_new(src1, dst1, width[i]);
            if (memcmp(dst0, dst1, MAX_STRIDE))
                fail();
        }
        bench_new(src0, dst0, width[5]);
    }
}

static void check_interleaved_to_planar(void *func, const char *report, int odd_tail)
{
    int i;

    LOCAL_ALIGNED_32(uint8_t, src0, [MAX_STRIDE * MAX_HEIGHT * 2]);
    LOCAL_ALIGNED_32(uint8_t, src1, [MAX_STRIDE * MAX_HEIGHT * 2]);
    LOCAL_ALIGNED_32(uint8_t, dst_y_0, [MAX_STRIDE * MAX_HEIGHT]);
    LOCAL_ALIGNED_32(uint8_t, dst_y_1, [MAX_STRIDE * MAX_HEIGHT]);
    LOCAL_ALIGNED_32(uint8_t, dst_u_0, [(MAX_STRIDE/2) * MAX_HEIGHT]);
    LOCAL_ALIGNED_32(uint8_t, dst_u_1, [(MAX_STRIDE/2) * MAX_HEIGHT]);
    LOCAL_ALIGNED_32(uint8_t, dst_v_0, [(MAX_STRIDE/2) * MAX_HEIGHT]);
    LOCAL_ALIGNED_32(uint8_t, dst_v_1, [(MAX_STRIDE/2) * MAX_HEIGHT]);

    declare_func(void, uint8_t *ydst, uint8_t *udst, uint8_t *vdst,
                 const uint8_t *src, int width, int height,
                 int lumStride, int chromStride, int srcStride);

    randomize_buffers(src0, MAX_STRIDE * MAX_HEIGHT * 2);
    memcpy(src1, src0, MAX_STRIDE * MAX_HEIGHT * 2);

    if (check_func(func, "%s", report)) {
        for (i = 0; i < FF_ARRAY_ELEMS(planes); i ++) {
            int w = planes[i].w, h = planes[i].h;
            int srcStride = 2 * w + (w & 1 ? odd_tail : 0);

            memset(dst_y_0, 0, MAX_STRIDE * MAX_HEIGHT);
            memset(dst_y_1, 0, MAX_STRIDE * MAX_HEIGHT);
            memset(dst_u_0, 0, (MAX_STRIDE/2) * MAX_HEIGHT);
            memset(dst_u_1, 0, (MAX_STRIDE/2) * MAX_HEIGHT);
            memset(dst_v_0, 0, (MAX_STRIDE/2) * MAX_HEIGHT);
            memset(dst_v_1, 0, (MAX_STRIDE/2) * MAX_HEIGHT);

            call_ref(dst_y_0, dst_u_0, dst_v_0, src0, w, h,
                     MAX_STRIDE, MAX_STRIDE / 2, srcStride);
            call_new(dst_y_1, dst_u_1, dst_v_1, src1, w, h,
                     MAX_STRIDE, MAX_STRIDE / 2, srcStride);
            if (memcmp(dst_y_0, dst_y_1, MAX_STRIDE * MAX_HEIGHT) ||
                memcmp(dst_u_0, dst_u_1, (MAX_STRIDE/2) * MAX_HEIGHT) ||
                memcmp(dst_v_0, dst_v_1, (MAX_STRIDE/2) * MAX_HEIGHT))
                fail();
        }
        bench_new(dst_y_1, dst_u_1, dst_v_1, src1, planes[5].w, planes[5].h,
                  MAX_STRIDE, MAX_STRIDE / 2, 2 * planes[5].w);
    }
}

static int packed_padding_changed(const uint8_t *buf, int size, int offset,
                                  int row_size, int height, int stride)
{
    int start = 0;

    /* Visit the gaps between rows and the guards at each end. */
    for (int row = 0; row <= height; row++) {
        int end = row < height ? offset + row * stride : size;

        for (int i = start; i < end; i++)
            if (buf[i] != 0xAA)
                return 1;
        start = end + row_size;
    }
    return 0;
}

static void check_planar_to_packed(void *func, const char *report)
{
    /* The C reference stores words to dst, while src is byte-addressed. */
    static const struct { int y, u, v; } src_offs[] = {
        { 0, 0, 0 }, { 1, 1, 1 }, { 0, 0, 1 }, { 0, 1, 0 },
    };
    static const int dst_offs[] = { 0, 8 };
    static const struct { int y, uv, dst; } strides[] = {
        { MAX_STRIDE,     MAX_STRIDE / 2,     2 * MAX_STRIDE     },
        { MAX_STRIDE,     MAX_STRIDE / 2 + 8, 2 * MAX_STRIDE     },
        { MAX_STRIDE,     MAX_STRIDE / 2,     2 * MAX_STRIDE + 8 },
        { MAX_STRIDE,     MAX_STRIDE / 2 + 8, 2 * MAX_STRIDE + 8 },
        { MAX_STRIDE + 1, MAX_STRIDE / 2,     2 * MAX_STRIDE     },
        { MAX_STRIDE + 1, MAX_STRIDE / 2 + 8, 2 * MAX_STRIDE     },
        {-MAX_STRIDE,     MAX_STRIDE / 2,     2 * MAX_STRIDE     },
        { MAX_STRIDE,    -MAX_STRIDE / 2,     2 * MAX_STRIDE     },
        { MAX_STRIDE,     MAX_STRIDE / 2,    -2 * MAX_STRIDE     },
    };

    /* The packers advance the pointers even after processing the last row. */
    enum {
        PACKED_Y_SIZE   = (MAX_STRIDE + 1) * (MAX_HEIGHT + 4),
        PACKED_UV_SIZE  = (MAX_STRIDE / 2 + 8) * (MAX_HEIGHT + 1) + 8,
        PACKED_DST_SIZE = (2 * MAX_STRIDE + 8) * (MAX_HEIGHT + 1) + 8,
    };
    DECLARE_ALIGNED_32(uint8_t, src_y0)[PACKED_Y_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src_y1)[PACKED_Y_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src_u0)[PACKED_UV_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src_u1)[PACKED_UV_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src_v0)[PACKED_UV_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src_v1)[PACKED_UV_SIZE];
    static DECLARE_ALIGNED(32, uint8_t, dst0)[PACKED_DST_SIZE];
    static DECLARE_ALIGNED(32, uint8_t, dst1)[PACKED_DST_SIZE];

    declare_func(void, const uint8_t *ysrc, const uint8_t *usrc,
                 const uint8_t *vsrc, uint8_t *dst, int width, int height,
                 int lumStride, int chromStride, int dstStride);

    randomize_buffers(src_y0, PACKED_Y_SIZE);
    memcpy(src_y1, src_y0, PACKED_Y_SIZE);
    randomize_buffers(src_u0, PACKED_UV_SIZE);
    memcpy(src_u1, src_u0, PACKED_UV_SIZE);
    randomize_buffers(src_v0, PACKED_UV_SIZE);
    memcpy(src_v1, src_v0, PACKED_UV_SIZE);

    if (check_func(func, "%s", report)) {
        for (int i = 0; i < FF_ARRAY_ELEMS(planes); i++) {
            int w = planes[i].w, h = planes[i].h;
            int row_size = 4 * AV_CEIL_RSHIFT(w, 1);

            for (int j = 0; j < FF_ARRAY_ELEMS(strides); j++) {
                int lum_stride = strides[j].y;
                int chrom_stride = strides[j].uv;
                int dst_stride = strides[j].dst;
                int y_base = lum_stride < 0 ? -h * lum_stride : 0;
                int uv_base = chrom_stride < 0 ? -h * chrom_stride : 0;
                int dst_base = dst_stride < 0 ? -h * dst_stride : 0;

                for (int k = 0; k < FF_ARRAY_ELEMS(src_offs); k++) {
                    for (int l = 0; l < FF_ARRAY_ELEMS(dst_offs); l++) {
                        int y = y_base + src_offs[k].y;
                        int u = uv_base + src_offs[k].u;
                        int v = uv_base + src_offs[k].v;
                        int dst = dst_base + dst_offs[l];
                        int first = dst_stride < 0 ? dst + (h - 1) * dst_stride : dst;

                        memset(dst0, 0xAA, PACKED_DST_SIZE);
                        memset(dst1, 0xAA, PACKED_DST_SIZE);
                        /* Detect bytes left unwritten by the shared scalar tail. */
                        for (int row = 0; row < h; row++)
                            memset(dst1 + first + row * FFABS(dst_stride), 0x55, row_size);

                        call_ref(src_y0 + y, src_u0 + u, src_v0 + v, dst0 + dst,
                                 w, h, lum_stride, chrom_stride, dst_stride);
                        call_new(src_y1 + y, src_u1 + u, src_v1 + v, dst1 + dst,
                                 w, h, lum_stride, chrom_stride, dst_stride);
                        if (memcmp(dst0, dst1, PACKED_DST_SIZE) ||
                            packed_padding_changed(dst0, PACKED_DST_SIZE, first, row_size, h,
                                                   FFABS(dst_stride)))
                            fail();
                    }
                }
            }
        }
        bench_new(src_y1, src_u1, src_v1, dst1, planes[5].w, planes[5].h,
                  MAX_STRIDE, MAX_STRIDE / 2, 2 * MAX_STRIDE);
    }
}

#define NUM_LINES 5
#define MAX_LINE_SIZE 1920
#define BUFSIZE (NUM_LINES * MAX_LINE_SIZE)

static int check_rgb24toyv12_plane(const uint8_t *ref, const uint8_t *test,
                                   int size, int stride, int width, int height,
                                   int guard_rows, int odd_height)
{
    /* The scalar last row must match exactly, including with negative strides. */
    int exact_row = odd_height ? guard_rows + (stride > 0 ? height - 1 : 0) : -1;

    stride = FFABS(stride);
    for (int i = 0; i < size; i++) {
        if (i < guard_rows * stride || i >= (height + guard_rows) * stride ||
            i % stride >= width) {
            if (ref[i] != 0xFF || test[i] != 0xFF)
                return 1;
        } else if (abs(ref[i] - test[i]) > (i / stride != exact_row)) {
            return 1;
        }
    }
    return 0;
}

static int cmp_planar2x(const uint8_t *ref, const uint8_t *test, int size,
                        int offset, int width, int height, int stride)
{
    /* MMXEXT rounds only the vector prefix of the intermediate rows.
     * The scalar tail overwrites the last byte of that prefix. */
    int rounded = FFMAX(2 * (width & ~15) - 1, 0);

    if (memcmp(ref, test, offset))
        return 1;

    ref  += offset;
    test += offset;
    for (int y = 0; y < 2 * height; y++) {
        int n = y && y < 2 * height - 1 ? rounded : 0;

        for (int x = 0; x < n; x++)
            if (abs(ref[x] - test[x]) > 1)
                return 1;
        if (memcmp(ref + n, test + n, stride - n))
            return 1;

        ref  += stride;
        test += stride;
    }
    return memcmp(ref, test, size - offset - 2 * height * stride);
}

static void check_planar2x(void)
{
    enum {
        PLANAR2X_SRC_SIZE = (MAX_HEIGHT + 4) * (MAX_STRIDE + 1),
        PLANAR2X_DST_SIZE = (2 * MAX_HEIGHT + 4) * (2 * MAX_STRIDE + 8),
    };
    static const int widths[] = {1, 2, 3, 7, 8, 15, 16, 17, 24, 32, 64, 128};
    static const int heights[] = {1, 2, 3, 8, 16, 128};
    /* Both the reference and the optimized implementation work on bytes. */
    static const int offs[] = { 0, 1 };
    static const struct { int src, dst; } strides[] = {
        { MAX_STRIDE,     2 * MAX_STRIDE     },
        { MAX_STRIDE,     2 * MAX_STRIDE + 8 },
        { MAX_STRIDE + 1, 2 * MAX_STRIDE     },
        {-MAX_STRIDE,     2 * MAX_STRIDE     },
        { MAX_STRIDE,    -2 * MAX_STRIDE     },
    };

    DECLARE_ALIGNED_32(uint8_t, src0)[PLANAR2X_SRC_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src1)[PLANAR2X_SRC_SIZE];
    static DECLARE_ALIGNED(32, uint8_t, dst0)[PLANAR2X_DST_SIZE];
    static DECLARE_ALIGNED(32, uint8_t, dst1)[PLANAR2X_DST_SIZE];

    declare_func(void, const uint8_t *src, uint8_t *dst, int width,
                 int height, int srcStride, int dstStride);

    randomize_buffers(src0, PLANAR2X_SRC_SIZE);
    memcpy(src1, src0, PLANAR2X_SRC_SIZE);

    if (check_func(planar2x, "planar2x")) {
        for (int i = 0; i < FF_ARRAY_ELEMS(widths); i++) {
            int w = widths[i];
            for (int j = 0; j < FF_ARRAY_ELEMS(heights); j++) {
                int h = heights[j];
                for (int k = 0; k < FF_ARRAY_ELEMS(strides); k++) {
                    int src_stride = strides[k].src;
                    int dst_stride = strides[k].dst;
                    int src_base = src_stride < 0 ? -(h - 1) * src_stride : 0;
                    int dst_base = dst_stride < 0 ? -(2 * h - 1) * dst_stride : 0;

                    for (int l = 0; l < FF_ARRAY_ELEMS(offs); l++) {
                        for (int m = 0; m < FF_ARRAY_ELEMS(offs); m++) {
                            int src = src_base + offs[l];
                            int dst = dst_base + offs[m];

                            memset(dst0, 0xAA, PLANAR2X_DST_SIZE);
                            memset(dst1, 0xAA, PLANAR2X_DST_SIZE);
                            call_ref(src0 + src, dst0 + dst, w, h, src_stride, dst_stride);
                            call_new(src1 + src, dst1 + dst, w, h, src_stride, dst_stride);
                            /* The first and last rows are exact in either order. */
                            if (cmp_planar2x(dst0, dst1, PLANAR2X_DST_SIZE, offs[m],
                                             w, h, FFABS(dst_stride)))
                                fail();
                        }
                    }
                }
            }
        }
        bench_new(src1, dst1, 128, 128, MAX_STRIDE, 2 * MAX_STRIDE);
    }
}

static void check_rgb24toyv12(SwsContext *sws)
{
    static const struct { int width, height; } sizes[] = {
        { 16, 0 }, { 128, 0 }, { 512, 0 }, { MAX_LINE_SIZE, 0 }, { -MAX_LINE_SIZE, 0 },
#if ARCH_AARCH64
        { 16, 1 }, { 22, 1 }, { 14, 17 }, { 32, 17 }, { 38, 17 }, { -38, 17 }, { 38, 16 },
#endif
    };
    SwsInternal *ctx = sws_internal(sws);

    LOCAL_ALIGNED_32(uint8_t, src, [BUFSIZE * 3]);
    LOCAL_ALIGNED_32(uint8_t, buf_y_0, [BUFSIZE]);
    LOCAL_ALIGNED_32(uint8_t, buf_y_1, [BUFSIZE]);
    LOCAL_ALIGNED_32(uint8_t, buf_u_0, [BUFSIZE / 4]);
    LOCAL_ALIGNED_32(uint8_t, buf_u_1, [BUFSIZE / 4]);
    LOCAL_ALIGNED_32(uint8_t, buf_v_0, [BUFSIZE / 4]);
    LOCAL_ALIGNED_32(uint8_t, buf_v_1, [BUFSIZE / 4]);

    declare_func(void, const uint8_t *src, uint8_t *ydst, uint8_t *udst,
                       uint8_t *vdst, int width, int height, int lumStride,
                       int chromStride, int srcStride, const int32_t *rgb2yuv);

    randomize_buffers(src, BUFSIZE * 3);

    for (int i = 0; i < FF_ARRAY_ELEMS(sizes); i++) {
        int negstride = sizes[i].width < 0;
        const char *negstride_str = negstride ? "_negstride" : "";
        int width = FFABS(sizes[i].width);
        int linesize = width + 32;
        int height = sizes[i].height ? sizes[i].height : (BUFSIZE / linesize) & ~1;
        int chrom_height = (height + 1) / 2;
        /* The small boundary cases have room for guard rows at both ends. */
        int guard_rows = !!sizes[i].height;
        int guard = guard_rows * linesize;
        uint8_t *src0 = src;
        uint8_t *src1 = src;
        uint8_t *dst_y_0 = buf_y_0 + guard;
        uint8_t *dst_y_1 = buf_y_1 + guard;
        uint8_t *dst_u_0 = buf_u_0 + guard / 2;
        uint8_t *dst_u_1 = buf_u_1 + guard / 2;
        uint8_t *dst_v_0 = buf_v_0 + guard / 2;
        uint8_t *dst_v_1 = buf_v_1 + guard / 2;

        if (negstride) {
            src0    += (height - 1) * (linesize * 3);
            src1    += (height - 1) * (linesize * 3);
            dst_y_0 += (height - 1) * linesize;
            dst_y_1 += (height - 1) * linesize;
            dst_u_0 += (chrom_height - 1) * (linesize / 2);
            dst_u_1 += (chrom_height - 1) * (linesize / 2);
            dst_v_0 += (chrom_height - 1) * (linesize / 2);
            dst_v_1 += (chrom_height - 1) * (linesize / 2);
            linesize *= -1;
        }

        if (check_func(ff_rgb24toyv12, "rgb24toyv12_%d_%d%s", width, height, negstride_str)) {
            memset(buf_y_0, 0xFF, BUFSIZE);
            memset(buf_y_1, 0xFF, BUFSIZE);
            memset(buf_u_0, 0xFF, BUFSIZE / 4);
            memset(buf_u_1, 0xFF, BUFSIZE / 4);
            memset(buf_v_0, 0xFF, BUFSIZE / 4);
            memset(buf_v_1, 0xFF, BUFSIZE / 4);

            call_ref(src0, dst_y_0, dst_u_0, dst_v_0, width, height,
                     linesize, linesize / 2, linesize * 3, ctx->input_rgb2yuv_table);
            call_new(src1, dst_y_1, dst_u_1, dst_v_1, width, height,
                     linesize, linesize / 2, linesize * 3, ctx->input_rgb2yuv_table);
            if (check_rgb24toyv12_plane(buf_y_0, buf_y_1, BUFSIZE, linesize,
                                       width, height, guard_rows, height & 1) ||
                check_rgb24toyv12_plane(buf_u_0, buf_u_1, BUFSIZE / 4, linesize / 2,
                                       width / 2, chrom_height, guard_rows, height & 1) ||
                check_rgb24toyv12_plane(buf_v_0, buf_v_1, BUFSIZE / 4, linesize / 2,
                                       width / 2, chrom_height, guard_rows, height & 1))
                fail();
            bench_new(src1, dst_y_1, dst_u_1, dst_v_1, width, height,
                      linesize, linesize / 2, linesize * 3, ctx->input_rgb2yuv_table);
        }
    }
}

#undef NUM_LINES
#undef MAX_LINE_SIZE
#undef BUFSIZE

static void check_interleave_bytes(void)
{
    LOCAL_ALIGNED_16(uint8_t, src0_buf, [MAX_STRIDE*MAX_HEIGHT+1]);
    LOCAL_ALIGNED_16(uint8_t, src1_buf, [MAX_STRIDE*MAX_HEIGHT+1]);
    LOCAL_ALIGNED_16(uint8_t, dst0_buf, [2*MAX_STRIDE*MAX_HEIGHT+2]);
    LOCAL_ALIGNED_16(uint8_t, dst1_buf, [2*MAX_STRIDE*MAX_HEIGHT+2]);
    // Intentionally using unaligned buffers, as this function doesn't have
    // any alignment requirements.
    uint8_t *src0 = src0_buf + 1;
    uint8_t *src1 = src1_buf + 1;
    uint8_t *dst0 = dst0_buf + 2;
    uint8_t *dst1 = dst1_buf + 2;

    declare_func(void, const uint8_t *, const uint8_t *,
                 uint8_t *, int, int, int, int, int);

    randomize_buffers(src0, MAX_STRIDE * MAX_HEIGHT);
    randomize_buffers(src1, MAX_STRIDE * MAX_HEIGHT);

    if (check_func(interleaveBytes, "interleave_bytes")) {
        for (int i = 0; i <= 16; i++) {
            // Try all widths [1,16], and try one random width.

            int w = i > 0 ? i : (1 + (rnd() % (MAX_STRIDE-2)));
            int h = 1 + (rnd() % (MAX_HEIGHT-2));

            int src0_offset = 0, src0_stride = MAX_STRIDE;
            int src1_offset = 0, src1_stride = MAX_STRIDE;
            int dst_offset  = 0, dst_stride  = 2 * MAX_STRIDE;

            memset(dst0, 0, 2 * MAX_STRIDE * MAX_HEIGHT);
            memset(dst1, 0, 2 * MAX_STRIDE * MAX_HEIGHT);

            // Try different combinations of negative strides
            if (i & 1) {
                src0_offset = (h-1)*src0_stride;
                src0_stride = -src0_stride;
            }
            if (i & 2) {
                src1_offset = (h-1)*src1_stride;
                src1_stride = -src1_stride;
            }
            if (i & 4) {
                dst_offset = (h-1)*dst_stride;
                dst_stride = -dst_stride;
            }

            call_ref(src0 + src0_offset, src1 + src1_offset, dst0 + dst_offset,
                     w, h, src0_stride, src1_stride, dst_stride);
            call_new(src0 + src0_offset, src1 + src1_offset, dst1 + dst_offset,
                     w, h, src0_stride, src1_stride, dst_stride);
            // Check a one pixel-pair edge around the destination area,
            // to catch overwrites past the end.
            checkasm_check(uint8_t, dst0, 2*MAX_STRIDE, dst1, 2*MAX_STRIDE,
                           2 * w + 2, h + 1, "dst");
        }

        bench_new(src0, src1, dst1, 127, MAX_HEIGHT,
                  MAX_STRIDE, MAX_STRIDE, 2*MAX_STRIDE);
    }
    if (check_func(interleaveBytes, "interleave_bytes_aligned")) {
        // Bench the function in a more typical case, with aligned
        // buffers and widths.
        bench_new(src0_buf, src1_buf, dst1_buf, 128, MAX_HEIGHT,
                  MAX_STRIDE, MAX_STRIDE, 2*MAX_STRIDE);
    }
}

static void check_deinterleave_bytes(void)
{
    LOCAL_ALIGNED_16(uint8_t, src_buf,  [2*MAX_STRIDE*MAX_HEIGHT+2]);
    LOCAL_ALIGNED_16(uint8_t, dst0_u_buf, [MAX_STRIDE*MAX_HEIGHT+1]);
    LOCAL_ALIGNED_16(uint8_t, dst0_v_buf, [MAX_STRIDE*MAX_HEIGHT+1]);
    LOCAL_ALIGNED_16(uint8_t, dst1_u_buf, [MAX_STRIDE*MAX_HEIGHT+1]);
    LOCAL_ALIGNED_16(uint8_t, dst1_v_buf, [MAX_STRIDE*MAX_HEIGHT+1]);
    // Intentionally using unaligned buffers, as this function doesn't have
    // any alignment requirements.
    uint8_t *src = src_buf + 2;
    uint8_t *dst0_u = dst0_u_buf + 1;
    uint8_t *dst0_v = dst0_v_buf + 1;
    uint8_t *dst1_u = dst1_u_buf + 1;
    uint8_t *dst1_v = dst1_v_buf + 1;

    declare_func(void, const uint8_t *src, uint8_t *dst1, uint8_t *dst2,
                       int width, int height, int srcStride,
                       int dst1Stride, int dst2Stride);

    randomize_buffers(src, 2*MAX_STRIDE*MAX_HEIGHT);

    if (check_func(deinterleaveBytes, "deinterleave_bytes")) {
        for (int i = 0; i <= 16; i++) {
            // Try all widths [1,16], and try one random width.

            int w = i > 0 ? i : (1 + (rnd() % (MAX_STRIDE-2)));
            int h = 1 + (rnd() % (MAX_HEIGHT-2));

            int src_offset   = 0, src_stride    = 2 * MAX_STRIDE;
            int dst_u_offset = 0, dst_u_stride  = MAX_STRIDE;
            int dst_v_offset = 0, dst_v_stride  = MAX_STRIDE;

            memset(dst0_u, 0, MAX_STRIDE * MAX_HEIGHT);
            memset(dst0_v, 0, MAX_STRIDE * MAX_HEIGHT);
            memset(dst1_u, 0, MAX_STRIDE * MAX_HEIGHT);
            memset(dst1_v, 0, MAX_STRIDE * MAX_HEIGHT);

            // Try different combinations of negative strides
            if (i & 1) {
                src_offset = (h-1)*src_stride;
                src_stride = -src_stride;
            }
            if (i & 2) {
                dst_u_offset = (h-1)*dst_u_stride;
                dst_u_stride = -dst_u_stride;
            }
            if (i & 4) {
                dst_v_offset = (h-1)*dst_v_stride;
                dst_v_stride = -dst_v_stride;
            }

            call_ref(src + src_offset, dst0_u + dst_u_offset, dst0_v + dst_v_offset,
                     w, h, src_stride, dst_u_stride, dst_v_stride);
            call_new(src + src_offset, dst1_u + dst_u_offset, dst1_v + dst_v_offset,
                     w, h, src_stride, dst_u_stride, dst_v_stride);
            // Check a one pixel-pair edge around the destination area,
            // to catch overwrites past the end.
            checkasm_check(uint8_t, dst0_u, MAX_STRIDE, dst1_u, MAX_STRIDE,
                           w + 1, h + 1, "dst_u");
            checkasm_check(uint8_t, dst0_v, MAX_STRIDE, dst1_v, MAX_STRIDE,
                           w + 1, h + 1, "dst_v");
        }

        bench_new(src, dst1_u, dst1_v, 127, MAX_HEIGHT,
                  2*MAX_STRIDE, MAX_STRIDE, MAX_STRIDE);
    }
    if (check_func(deinterleaveBytes, "deinterleave_bytes_aligned")) {
        // Bench the function in a more typical case, with aligned
        // buffers and widths.
        bench_new(src_buf, dst1_u_buf, dst1_v_buf, 128, MAX_HEIGHT,
                  2*MAX_STRIDE, MAX_STRIDE, MAX_STRIDE);
    }
}

#define MAX_LINE_SIZE 1920
static const int input_sizes[] = {8, 128, 1080, MAX_LINE_SIZE};
static const enum AVPixelFormat rgb_formats[] = {
        AV_PIX_FMT_RGB24,
        AV_PIX_FMT_BGR24,
        AV_PIX_FMT_RGBA,
        AV_PIX_FMT_BGRA,
        AV_PIX_FMT_ABGR,
        AV_PIX_FMT_ARGB,
};

static void check_rgb_to_y(SwsContext *sws)
{
    SwsInternal *ctx = sws_internal(sws);

    LOCAL_ALIGNED_16(uint8_t, src24,  [MAX_LINE_SIZE * 3]);
    LOCAL_ALIGNED_16(uint8_t, src32,  [MAX_LINE_SIZE * 4]);
    LOCAL_ALIGNED_32(uint8_t, dst0_y, [MAX_LINE_SIZE * 2]);
    LOCAL_ALIGNED_32(uint8_t, dst1_y, [MAX_LINE_SIZE * 2]);

    declare_func(void, uint8_t *dst, const uint8_t *src,
                 const uint8_t *unused1, const uint8_t *unused2, int width,
                 uint32_t *rgb2yuv, void *opq);

    randomize_buffers(src24, MAX_LINE_SIZE * 3);
    randomize_buffers(src32, MAX_LINE_SIZE * 4);

    for (int i = 0; i < FF_ARRAY_ELEMS(rgb_formats); i++) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(rgb_formats[i]);

        sws->src_format = rgb_formats[i];
        ff_sws_init_scale(ctx);

        for (int j = 0; j < FF_ARRAY_ELEMS(input_sizes); j++) {
            int w = input_sizes[j];

            if (check_func(ctx->lumToYV12, "%s_to_y_%d", desc->name, w)) {
                const uint8_t *src = desc->nb_components == 3 ? src24 : src32;
                memset(dst0_y, 0xFA, MAX_LINE_SIZE * 2);
                memset(dst1_y, 0xFA, MAX_LINE_SIZE * 2);

                call_ref(dst0_y, src, NULL, NULL, w, ctx->input_rgb2yuv_table, NULL);
                call_new(dst1_y, src, NULL, NULL, w, ctx->input_rgb2yuv_table, NULL);

                if (memcmp(dst0_y, dst1_y, w * 2))
                    fail();

                if (desc->nb_components == 3 ||
                    // only bench native endian formats
                    (sws->src_format == AV_PIX_FMT_RGB32 || sws->src_format == AV_PIX_FMT_RGB32_1))
                    bench_new(dst1_y, src, NULL, NULL, w, ctx->input_rgb2yuv_table, NULL);
            }
        }
    }
}

static void check_rgb_to_uv(SwsContext *sws)
{
    SwsInternal *ctx = sws_internal(sws);

    LOCAL_ALIGNED_16(uint8_t, src24,  [MAX_LINE_SIZE * 3]);
    LOCAL_ALIGNED_16(uint8_t, src32,  [MAX_LINE_SIZE * 4]);
    LOCAL_ALIGNED_16(uint8_t, dst0_u, [MAX_LINE_SIZE * 2]);
    LOCAL_ALIGNED_16(uint8_t, dst0_v, [MAX_LINE_SIZE * 2]);
    LOCAL_ALIGNED_16(uint8_t, dst1_u, [MAX_LINE_SIZE * 2]);
    LOCAL_ALIGNED_16(uint8_t, dst1_v, [MAX_LINE_SIZE * 2]);

    declare_func(void, uint8_t *dstU, uint8_t *dstV,
                 const uint8_t *src1, const uint8_t *src2, const uint8_t *src3,
                 int width, uint32_t *pal, void *opq);

    randomize_buffers(src24, MAX_LINE_SIZE * 3);
    randomize_buffers(src32, MAX_LINE_SIZE * 4);

    for (int i = 0; i < 2 * FF_ARRAY_ELEMS(rgb_formats); i++) {
        enum AVPixelFormat src_fmt = rgb_formats[i / 2];
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(src_fmt);

        ctx->chrSrcHSubSample = (i % 2) ? 0 : 1;
        sws->src_format = src_fmt;
        sws->dst_format = ctx->chrSrcHSubSample ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_YUV444P;
        ff_sws_init_scale(ctx);

        for (int j = 0; j < FF_ARRAY_ELEMS(input_sizes); j++) {
            int w = input_sizes[j] >> ctx->chrSrcHSubSample;

            if (check_func(ctx->chrToYV12, "%s_to_uv%s_%d", desc->name,
                           ctx->chrSrcHSubSample ? "_half" : "",
                           input_sizes[j])) {
                const uint8_t *src = desc->nb_components == 3 ? src24 : src32;
                memset(dst0_u, 0xFF, MAX_LINE_SIZE * 2);
                memset(dst0_v, 0xFF, MAX_LINE_SIZE * 2);
                memset(dst1_u, 0xFF, MAX_LINE_SIZE * 2);
                memset(dst1_v, 0xFF, MAX_LINE_SIZE * 2);

                call_ref(dst0_u, dst0_v, NULL, src, src, w, ctx->input_rgb2yuv_table, NULL);
                call_new(dst1_u, dst1_v, NULL, src, src, w, ctx->input_rgb2yuv_table, NULL);

                if (memcmp(dst0_u, dst1_u, w * 2) || memcmp(dst0_v, dst1_v, w * 2))
                    fail();

                if (desc->nb_components == 3 ||
                    // only bench native endian formats
                    (sws->src_format == AV_PIX_FMT_RGB32 || sws->src_format == AV_PIX_FMT_RGB32_1))
                    bench_new(dst1_u, dst1_v, NULL, src, src, w, ctx->input_rgb2yuv_table, NULL);
            }
        }
    }
}

static void check_rgba_to_a(SwsContext *sws)
{
    SwsInternal *ctx = sws_internal(sws);

    LOCAL_ALIGNED_16(uint8_t, src,  [MAX_LINE_SIZE * 4]);
    LOCAL_ALIGNED_32(uint8_t, dst0_y, [MAX_LINE_SIZE * 2]);
    LOCAL_ALIGNED_32(uint8_t, dst1_y, [MAX_LINE_SIZE * 2]);

    declare_func(void, uint8_t *dst, const uint8_t *src1,
                 const uint8_t *src2, const uint8_t *src3, int width,
                 uint32_t *rgb2yuv, void *opq);

    randomize_buffers(src, MAX_LINE_SIZE * 4);

    for (int i = 0; i < FF_ARRAY_ELEMS(rgb_formats); i++) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(rgb_formats[i]);
        if (desc->nb_components < 4)
            continue;

        sws->src_format = rgb_formats[i];
        ff_sws_init_scale(ctx);

        for (int j = 0; j < FF_ARRAY_ELEMS(input_sizes); j++) {
            int w = input_sizes[j];

            if (check_func(ctx->alpToYV12, "%s_to_y_%d", desc->name, w)) {
                memset(dst0_y, 0xFA, MAX_LINE_SIZE * 2);
                memset(dst1_y, 0xFA, MAX_LINE_SIZE * 2);

                call_ref(dst0_y, NULL, NULL, src, w, ctx->input_rgb2yuv_table, NULL);
                call_new(dst1_y, NULL, NULL, src, w, ctx->input_rgb2yuv_table, NULL);

                if (memcmp(dst0_y, dst1_y, w * 2))
                    fail();

                // only bench native endian formats
                if (sws->src_format == AV_PIX_FMT_RGB32 || sws->src_format == AV_PIX_FMT_RGB32_1)
                    bench_new(dst1_y, NULL, NULL, src, w, ctx->input_rgb2yuv_table, NULL);
            }
        }
    }
}


static const int packed_rgb_fmts[] = {
    AV_PIX_FMT_RGB24,
    AV_PIX_FMT_BGR24,
    AV_PIX_FMT_ARGB,
    AV_PIX_FMT_RGBA,
    AV_PIX_FMT_ABGR,
    AV_PIX_FMT_BGRA,
    AV_PIX_FMT_RGB48BE,
    AV_PIX_FMT_RGB48LE,
    AV_PIX_FMT_RGB565BE,
    AV_PIX_FMT_RGB565LE,
    AV_PIX_FMT_RGB555BE,
    AV_PIX_FMT_RGB555LE,
    AV_PIX_FMT_BGR565BE,
    AV_PIX_FMT_BGR565LE,
    AV_PIX_FMT_BGR555BE,
    AV_PIX_FMT_BGR555LE,
    AV_PIX_FMT_RGB444LE,
    AV_PIX_FMT_RGB444BE,
    AV_PIX_FMT_BGR444LE,
    AV_PIX_FMT_BGR444BE,
    AV_PIX_FMT_BGR48BE,
    AV_PIX_FMT_BGR48LE,
    AV_PIX_FMT_RGBA64BE,
    AV_PIX_FMT_RGBA64LE,
    AV_PIX_FMT_BGRA64BE,
    AV_PIX_FMT_BGRA64LE,
    AV_PIX_FMT_RGB8,
    AV_PIX_FMT_BGR8,
    AV_PIX_FMT_RGB4,
    AV_PIX_FMT_BGR4,
    AV_PIX_FMT_RGB4_BYTE,
    AV_PIX_FMT_BGR4_BYTE,
};

#define INPUT_SIZE 512

static void check_yuv2packed1(void)
{
    static const int alpha_values[] = {0, 2048, 4096};

    declare_func_emms(AV_CPU_FLAG_MMX | AV_CPU_FLAG_MMXEXT,
                      void, SwsInternal *c, const int16_t *lumSrc,
                      const int16_t *chrUSrc[2], const int16_t *chrVSrc[2],
                      const int16_t *alpSrc, uint8_t *dest,
                      int dstW, int uvalpha, int y);

    const int16_t *luma;
    const int16_t *chru[2];
    const int16_t *chrv[2];
    const int16_t *alpha;

    LOCAL_ALIGNED_8(int32_t, src_y, [2 * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_u, [2 * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_v, [2 * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_a, [2 * INPUT_SIZE]);

    LOCAL_ALIGNED_8(uint8_t, dst0, [INPUT_SIZE * sizeof(int32_t[4])]);
    LOCAL_ALIGNED_8(uint8_t, dst1, [INPUT_SIZE * sizeof(int32_t[4])]);

    randomize_buffers((uint8_t*)src_y, 2 * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_u, 2 * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_v, 2 * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_a, 2 * INPUT_SIZE * sizeof(int32_t));

    /* Limit to 14 bit input range */
    for (int i = 0; i < 2 * INPUT_SIZE; i++) {
        src_y[i] &= 0x3FFF3FFF;
        src_a[i] &= 0x3FFF3FFF;
        src_u[i] &= 0x3FFF3FFF;
        src_v[i] &= 0x3FFF3FFF;
    }

    luma  = (int16_t *)src_y;
    alpha = (int16_t *)src_a;
    for (int i = 0; i < 2; i++) {
        chru[i] =  (int16_t *)(src_u + i*INPUT_SIZE);
        chrv[i] =  (int16_t *)(src_v + i*INPUT_SIZE);
    }

    for (int fmi = 0; fmi < FF_ARRAY_ELEMS(packed_rgb_fmts); fmi++) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(packed_rgb_fmts[fmi]);
        int line_size = INPUT_SIZE * desc->comp[0].step;
        SwsContext *sws;
        SwsInternal *c;

        if (desc->flags & AV_PIX_FMT_FLAG_BITSTREAM)
            line_size = AV_CEIL_RSHIFT(line_size, 3);

        sws = sws_getContext(MAX_LINE_SIZE, MAX_LINE_SIZE, AV_PIX_FMT_YUV420P,
                             MAX_LINE_SIZE, MAX_LINE_SIZE, packed_rgb_fmts[fmi],
                             SWS_ACCURATE_RND | SWS_BITEXACT, NULL, NULL, NULL);
        if (!sws)
            fail();

        c = sws_internal(sws);

        for (int ai = 0; ai < FF_ARRAY_ELEMS(alpha_values); ai++) {
            const int chr_alpha = alpha_values[ai];
            if (check_func(c->yuv2packed1, "yuv2%s_1_%d_%d", desc->name, chr_alpha, INPUT_SIZE)) {
                memset(dst0, 0xFF, INPUT_SIZE * sizeof(int32_t[4]));
                memset(dst1, 0xFF, INPUT_SIZE * sizeof(int32_t[4]));

                call_ref(c, luma, chru, chrv, alpha, dst0, INPUT_SIZE, chr_alpha, 0);
                call_new(c, luma, chru, chrv, alpha, dst1, INPUT_SIZE, chr_alpha, 0);

                if (memcmp(dst0, dst1, line_size))
                    fail();

                bench_new(c, luma, chru, chrv, alpha, dst1, INPUT_SIZE, chr_alpha, 0);
            }
        }

        sws_freeContext(sws);
    }
}

static void check_yuv2packed2(void)
{
    static const int alpha_values[] = {0, 2048, 4096};

    declare_func_emms(AV_CPU_FLAG_MMX | AV_CPU_FLAG_MMXEXT,
                      void, SwsInternal *c, const int16_t *lumSrc[2],
                      const int16_t *chrUSrc[2], const int16_t *chrVSrc[2],
                      const int16_t *alpSrc[2], uint8_t *dest,
                      int dstW, int yalpha, int uvalpha, int y);

    const int16_t *luma[2];
    const int16_t *chru[2];
    const int16_t *chrv[2];
    const int16_t *alpha[2];

    LOCAL_ALIGNED_8(int32_t, src_y, [2 * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_u, [2 * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_v, [2 * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_a, [2 * INPUT_SIZE]);

    LOCAL_ALIGNED_8(uint8_t, dst0, [INPUT_SIZE * sizeof(int32_t[4])]);
    LOCAL_ALIGNED_8(uint8_t, dst1, [INPUT_SIZE * sizeof(int32_t[4])]);

    randomize_buffers((uint8_t*)src_y, 2 * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_u, 2 * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_v, 2 * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_a, 2 * INPUT_SIZE * sizeof(int32_t));

    /* Limit to 14 bit input range */
    for (int i = 0; i < 2 * INPUT_SIZE; i++) {
        src_y[i] &= 0x3FFF3FFF;
        src_u[i] &= 0x3FFF3FFF;
        src_v[i] &= 0x3FFF3FFF;
        src_a[i] &= 0x3FFF3FFF;
    }

    for (int i = 0; i < 2; i++) {
        luma[i] =  (int16_t *)(src_y + i*INPUT_SIZE);
        chru[i] =  (int16_t *)(src_u + i*INPUT_SIZE);
        chrv[i] =  (int16_t *)(src_v + i*INPUT_SIZE);
        alpha[i] = (int16_t *)(src_a + i*INPUT_SIZE);
    }

    for (int fmi = 0; fmi < FF_ARRAY_ELEMS(packed_rgb_fmts); fmi++) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(packed_rgb_fmts[fmi]);
        int line_size = INPUT_SIZE * desc->comp[0].step;
        SwsContext *sws;
        SwsInternal *c;

        if (desc->flags & AV_PIX_FMT_FLAG_BITSTREAM)
            line_size = AV_CEIL_RSHIFT(line_size, 3);

        sws = sws_getContext(MAX_LINE_SIZE, MAX_LINE_SIZE, AV_PIX_FMT_YUV420P,
                             MAX_LINE_SIZE, MAX_LINE_SIZE, packed_rgb_fmts[fmi],
                             SWS_ACCURATE_RND | SWS_BITEXACT, NULL, NULL, NULL);
        if (!sws)
            fail();

        c = sws_internal(sws);

        for (int ai = 0; ai < FF_ARRAY_ELEMS(alpha_values); ai++) {
            const int lum_alpha = alpha_values[ai];
            const int chr_alpha  = alpha_values[ai];
            if (check_func(c->yuv2packed2, "yuv2%s_2_%d_%d", desc->name, lum_alpha, INPUT_SIZE)) {
                memset(dst0, 0xFF, INPUT_SIZE * sizeof(int32_t[4]));
                memset(dst1, 0xFF, INPUT_SIZE * sizeof(int32_t[4]));

                call_ref(c, luma, chru, chrv, alpha, dst0, INPUT_SIZE, lum_alpha, chr_alpha, 0);
                call_new(c, luma, chru, chrv, alpha, dst1, INPUT_SIZE, lum_alpha, chr_alpha, 0);

                if (memcmp(dst0, dst1, line_size))
                    fail();

                bench_new(c, luma, chru, chrv, alpha, dst1, INPUT_SIZE, lum_alpha, chr_alpha, 0);
            }
        }

        sws_freeContext(sws);
    }
}

static void check_yuv2packedX(void)
{
#define LARGEST_FILTER 16
    static const int filter_sizes[] = {2, 16};

    declare_func_emms(AV_CPU_FLAG_MMX | AV_CPU_FLAG_MMXEXT,
                      void, SwsInternal *c, const int16_t *lumFilter,
                      const int16_t **lumSrcx, int lumFilterSize,
                      const int16_t *chrFilter, const int16_t **chrUSrcx,
                      const int16_t **chrVSrcx, int chrFilterSize,
                      const int16_t **alpSrcx, uint8_t *dest,
                      int dstW, int y);

    const int16_t *luma[LARGEST_FILTER];
    const int16_t *chru[LARGEST_FILTER];
    const int16_t *chrv[LARGEST_FILTER];
    const int16_t *alpha[LARGEST_FILTER];

    LOCAL_ALIGNED_8(int16_t, luma_filter, [LARGEST_FILTER]);
    LOCAL_ALIGNED_8(int16_t, chr_filter, [LARGEST_FILTER]);

    LOCAL_ALIGNED_8(int32_t, src_y, [LARGEST_FILTER * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_u, [LARGEST_FILTER * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_v, [LARGEST_FILTER * INPUT_SIZE]);
    LOCAL_ALIGNED_8(int32_t, src_a, [LARGEST_FILTER * INPUT_SIZE]);

    LOCAL_ALIGNED_8(uint8_t, dst0, [INPUT_SIZE * sizeof(int32_t[4])]);
    LOCAL_ALIGNED_8(uint8_t, dst1, [INPUT_SIZE * sizeof(int32_t[4])]);

    randomize_buffers((uint8_t*)src_y, LARGEST_FILTER * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_u, LARGEST_FILTER * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_v, LARGEST_FILTER * INPUT_SIZE * sizeof(int32_t));
    randomize_buffers((uint8_t*)src_a, LARGEST_FILTER * INPUT_SIZE * sizeof(int32_t));

    /* Limit to 14 bit input range */
    for (int i = 0; i < LARGEST_FILTER * INPUT_SIZE; i++) {
        src_y[i] &= 0x3FFF3FFF;
        src_u[i] &= 0x3FFF3FFF;
        src_v[i] &= 0x3FFF3FFF;
        src_a[i] &= 0x3FFF3FFF;
    }

    for (int i = 0; i < LARGEST_FILTER; i++) {
        luma[i] =  (int16_t *)(src_y + i*INPUT_SIZE);
        chru[i] =  (int16_t *)(src_u + i*INPUT_SIZE);
        chrv[i] =  (int16_t *)(src_v + i*INPUT_SIZE);
        alpha[i] = (int16_t *)(src_a + i*INPUT_SIZE);
    }

    for (int fmi = 0; fmi < FF_ARRAY_ELEMS(packed_rgb_fmts); fmi++) {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(packed_rgb_fmts[fmi]);
        int line_size = INPUT_SIZE * desc->comp[0].step;
        SwsContext *sws;
        SwsInternal *c;

        if (desc->flags & AV_PIX_FMT_FLAG_BITSTREAM)
            line_size = AV_CEIL_RSHIFT(line_size, 3);

        sws = sws_getContext(MAX_LINE_SIZE, MAX_LINE_SIZE, AV_PIX_FMT_YUV420P,
                                MAX_LINE_SIZE, MAX_LINE_SIZE, packed_rgb_fmts[fmi],
                                SWS_ACCURATE_RND | SWS_BITEXACT, NULL, NULL, NULL);
        if (!sws)
            fail();

        c = sws_internal(sws);

        for (int fsi = 0; fsi < FF_ARRAY_ELEMS(filter_sizes); fsi++) {
            const int luma_filter_size = filter_sizes[fsi];
            const int chr_filter_size = filter_sizes[fsi];

            for (int i = 0; i < luma_filter_size; i++)
                luma_filter[i] = -((1 << 12) / (luma_filter_size - 1));
            luma_filter[rnd() % luma_filter_size] = (1 << 13) - 1;

            for (int i = 0; i < chr_filter_size; i++)
                chr_filter[i] = -((1 << 12) / (chr_filter_size - 1));
            chr_filter[rnd() % chr_filter_size] = (1 << 13) - 1;

            if (check_func(c->yuv2packedX, "yuv2%s_X_%d_%d", desc->name, luma_filter_size, INPUT_SIZE)) {
                memset(dst0, 0xFF, INPUT_SIZE * sizeof(int32_t[4]));
                memset(dst1, 0xFF, INPUT_SIZE * sizeof(int32_t[4]));

                call_ref(c, luma_filter, luma, luma_filter_size,
                            chr_filter, chru, chrv, chr_filter_size,
                            alpha, dst0, INPUT_SIZE, 0);

                call_new(c, luma_filter, luma, luma_filter_size,
                            chr_filter, chru, chrv, chr_filter_size,
                            alpha, dst1, INPUT_SIZE, 0);

                if (memcmp(dst0, dst1, line_size))
                    fail();

                bench_new(c, luma_filter, luma, luma_filter_size,
                            chr_filter, chru, chrv, chr_filter_size,
                            alpha, dst1, INPUT_SIZE, 0);
            }
        }

        sws_freeContext(sws);
    }
}

#undef INPUT_SIZE
#undef LARGEST_FILTER

/* Remaining (src, dst, src_size) converters: compare the dispatched
 * implementation against the C reference over sizes straddling each
 * vector-loop threshold, plus a guard region past the output. */
static void check_rgb_convert(void (*func)(const uint8_t *, uint8_t *, int),
                              const char *name, int src_step, int dst_step)
{
    enum {
        RGB_CONVERT_BENCH_PIXELS = 1920,
        /* Some small-width loop limits are formed by subtracting from src_end. */
        RGB_CONVERT_SRC_PAD  = 32,
        RGB_CONVERT_SRC_SIZE = RGB_CONVERT_SRC_PAD + RGB_CONVERT_BENCH_PIXELS * 4 + 8,
        RGB_CONVERT_DST_SIZE = RGB_CONVERT_BENCH_PIXELS * 4 + 32,
    };
    static const int pixels[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 16,
                                  24, 32, 48, 64, 128, 256, RGB_CONVERT_BENCH_PIXELS };
    /* Exercise SIMD misalignment while respecting the C word accesses.
     * Byte-only inputs and outputs can still use a one-byte offset. */
    const int src_offs[] = { 0, src_step == 3 ? 1 : 4 };
    const int dst_offs[] = { 0, dst_step == 2 ? 4 : 1 };
    DECLARE_ALIGNED_32(uint8_t, src0)[RGB_CONVERT_SRC_SIZE];
    DECLARE_ALIGNED_32(uint8_t, src1)[RGB_CONVERT_SRC_SIZE];
    DECLARE_ALIGNED_32(uint8_t, dst0)[RGB_CONVERT_DST_SIZE];
    DECLARE_ALIGNED_32(uint8_t, dst1)[RGB_CONVERT_DST_SIZE];

    declare_func(void, const uint8_t *src, uint8_t *dst, int src_size);

    randomize_buffers(src0, RGB_CONVERT_SRC_SIZE);
    memcpy(src1, src0, RGB_CONVERT_SRC_SIZE);

    if (check_func(func, "%s", name)) {
        for (int i = 0; i < FF_ARRAY_ELEMS(pixels); i++) {
            int src_size = pixels[i] * src_step;
            for (int j = 0; j < FF_ARRAY_ELEMS(src_offs); j++) {
                for (int k = 0; k < FF_ARRAY_ELEMS(dst_offs); k++) {
                    memset(dst0, 0xAA, RGB_CONVERT_DST_SIZE);
                    memset(dst1, 0xAA, RGB_CONVERT_DST_SIZE);
                    call_ref(src0 + RGB_CONVERT_SRC_PAD + src_offs[j], dst0 + dst_offs[k], src_size);
                    call_new(src1 + RGB_CONVERT_SRC_PAD + src_offs[j], dst1 + dst_offs[k], src_size);
                    /* Include the destination guard bytes in the comparison. */
                    if (memcmp(dst0, dst1, RGB_CONVERT_DST_SIZE))
                        fail();
                }
            }
        }
        bench_new(src0 + RGB_CONVERT_SRC_PAD, dst0, RGB_CONVERT_BENCH_PIXELS * src_step);
    }
    report("%s", name);
}

void checkasm_check_sw_rgb(void)
{
    SwsContext *sws;

    ff_sws_rgb2rgb_init();

    check_shuffle_bytes(shuffle_bytes_2103, "shuffle_bytes_2103");
    report("shuffle_bytes_2103");

    check_shuffle_bytes(shuffle_bytes_0321, "shuffle_bytes_0321");
    report("shuffle_bytes_0321");

    check_shuffle_bytes(shuffle_bytes_1230, "shuffle_bytes_1230");
    report("shuffle_bytes_1230");

    check_shuffle_bytes(shuffle_bytes_3012, "shuffle_bytes_3012");
    report("shuffle_bytes_3012");

    check_shuffle_bytes(shuffle_bytes_3210, "shuffle_bytes_3210");
    report("shuffle_bytes_3210");

    check_shuffle_bytes(shuffle_bytes_3102, "shuffle_bytes_3102");
    report("shuffle_bytes_3102");

    check_shuffle_bytes(shuffle_bytes_2013, "shuffle_bytes_2013");
    report("shuffle_bytes_2013");

    check_shuffle_bytes(shuffle_bytes_1203, "shuffle_bytes_1203");
    report("shuffle_bytes_1203");

    check_shuffle_bytes(shuffle_bytes_2130, "shuffle_bytes_2130");
    report("shuffle_bytes_2130");

    {
        /* rgb24tobgr24 operates on 3-byte pixels, so test widths must be
         * multiples of 3 to avoid reading past the source buffer. */
        static const int rgb24_width[] = {3, 12, 24, 36, 48, 126, 1920 * 3};
        int i;
#define RGB24_BENCH_WIDTH (1920 * 3)
        LOCAL_ALIGNED_32(uint8_t, src0, [RGB24_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, src1, [RGB24_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, dst0, [RGB24_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, dst1, [RGB24_BENCH_WIDTH]);

        declare_func(void, const uint8_t *src, uint8_t *dst, int src_size);

        memset(dst0, 0, RGB24_BENCH_WIDTH);
        memset(dst1, 0, RGB24_BENCH_WIDTH);
        randomize_buffers(src0, RGB24_BENCH_WIDTH);
        memcpy(src1, src0, RGB24_BENCH_WIDTH);

        if (check_func(rgb24tobgr24, "rgb24tobgr24")) {
            for (i = 0; i < FF_ARRAY_ELEMS(rgb24_width); i++) {
                call_ref(src0, dst0, rgb24_width[i]);
                call_new(src1, dst1, rgb24_width[i]);
                if (memcmp(dst0, dst1, rgb24_width[i]))
                    fail();
            }
            bench_new(src0, dst0, RGB24_BENCH_WIDTH);
        }
#undef RGB24_BENCH_WIDTH
    }
    report("rgb24tobgr24");

    {
        /* rgb32tobgr24: 4-byte pixels → 3-byte pixels.
         * Test widths must be multiples of 4 (one pixel).
         * Sizes chosen to exercise each codepath tier:
         *   4       = scalar only (1 pixel)
         *   16      = scalar only (4 pixels, loop iteration)
         *   32      = medium only
         *   48      = medium + scalar
         *   64      = fast only (exact)
         *   68      = fast + scalar (skip medium)
         *   100     = fast + medium + scalar (all tiers)
         *   128     = fast only (multi-iteration)
         *   1920*4  = fast only (benchmark width)
         */
        static const int rgb32_widths[] = {4, 16, 32, 48, 64, 68, 100, 128, 1920 * 4};
#define RGB32_BENCH_WIDTH (1920 * 4)
#define RGB32_DST_SIZE (RGB32_BENCH_WIDTH * 3 / 4 + 8)
        LOCAL_ALIGNED_32(uint8_t, src0, [RGB32_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, src1, [RGB32_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, dst0, [RGB32_DST_SIZE]);
        LOCAL_ALIGNED_32(uint8_t, dst1, [RGB32_DST_SIZE]);

        declare_func(void, const uint8_t *src, uint8_t *dst, int src_size);

        randomize_buffers(src0, RGB32_BENCH_WIDTH);
        memcpy(src1, src0, RGB32_BENCH_WIDTH);

        if (check_func(rgb32tobgr24, "rgb32tobgr24")) {
            for (int i = 0; i < FF_ARRAY_ELEMS(rgb32_widths); i++) {
                int out_size = rgb32_widths[i] * 3 / 4;
                memset(dst0, 0xAA, RGB32_DST_SIZE);
                memset(dst1, 0xAA, RGB32_DST_SIZE);
                call_ref(src0, dst0, rgb32_widths[i]);
                call_new(src1, dst1, rgb32_widths[i]);
                if (memcmp(dst0, dst1, out_size) ||
                    dst0[out_size] != 0xAA ||
                    dst1[out_size] != 0xAA)
                    fail();
            }
            bench_new(src0, dst0, RGB32_BENCH_WIDTH);
        }
#undef RGB32_DST_SIZE
#undef RGB32_BENCH_WIDTH
    }
    report("rgb32tobgr24");

    {
        /* rgb24tobgr32: 3-byte pixels → 4-byte pixels.
         * Test widths must be multiples of 3 (one pixel).
         * Sizes chosen to exercise each codepath tier:
         *   3       = scalar only (1 pixel)
         *   12      = scalar only (4 pixels, loop iteration)
         *   24      = medium only
         *   36      = medium + scalar
         *   48      = fast only (exact)
         *   51      = fast + scalar (skip medium)
         *   126     = fast + medium + scalar (all tiers)
         *   1920*3  = fast only (benchmark width)
         */
        static const int rgb24to32_widths[] = {3, 12, 24, 36, 48, 51, 126, 1920 * 3};
#define RGB24TO32_BENCH_WIDTH (1920 * 3)
#define RGB24TO32_DST_SIZE (RGB24TO32_BENCH_WIDTH * 4 / 3 + 8)
        LOCAL_ALIGNED_32(uint8_t, src0, [RGB24TO32_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, src1, [RGB24TO32_BENCH_WIDTH]);
        LOCAL_ALIGNED_32(uint8_t, dst0, [RGB24TO32_DST_SIZE]);
        LOCAL_ALIGNED_32(uint8_t, dst1, [RGB24TO32_DST_SIZE]);

        declare_func(void, const uint8_t *src, uint8_t *dst, int src_size);

        randomize_buffers(src0, RGB24TO32_BENCH_WIDTH);
        memcpy(src1, src0, RGB24TO32_BENCH_WIDTH);

        if (check_func(rgb24tobgr32, "rgb24tobgr32")) {
            for (int i = 0; i < FF_ARRAY_ELEMS(rgb24to32_widths); i++) {
                int out_size = rgb24to32_widths[i] * 4 / 3;
                memset(dst0, 0xAA, RGB24TO32_DST_SIZE);
                memset(dst1, 0xAA, RGB24TO32_DST_SIZE);
                call_ref(src0, dst0, rgb24to32_widths[i]);
                call_new(src1, dst1, rgb24to32_widths[i]);
                if (memcmp(dst0, dst1, out_size) ||
                    dst0[out_size] != 0xAA ||
                    dst1[out_size] != 0xAA)
                    fail();
            }
            bench_new(src0, dst0, RGB24TO32_BENCH_WIDTH);
        }
#undef RGB24TO32_DST_SIZE
#undef RGB24TO32_BENCH_WIDTH
    }
    report("rgb24tobgr32");

    check_rgb_convert(rgb15to16,    "rgb15to16",    2, 2);
    check_rgb_convert(rgb16to15,    "rgb16to15",    2, 2);
    check_rgb_convert(rgb32to16,    "rgb32to16",    4, 2);
    check_rgb_convert(rgb32tobgr16, "rgb32tobgr16", 4, 2);
    check_rgb_convert(rgb32to15,    "rgb32to15",    4, 2);
    check_rgb_convert(rgb32tobgr15, "rgb32tobgr15", 4, 2);
    check_rgb_convert(rgb24tobgr16, "rgb24tobgr16", 3, 2);
    check_rgb_convert(rgb24to16,    "rgb24to16",    3, 2);
    check_rgb_convert(rgb24tobgr15, "rgb24tobgr15", 3, 2);
    check_rgb_convert(rgb24to15,    "rgb24to15",    3, 2);
    check_rgb_convert(rgb15tobgr24, "rgb15tobgr24", 2, 3);
    check_rgb_convert(rgb16tobgr24, "rgb16tobgr24", 2, 3);
    check_rgb_convert(rgb15to32,    "rgb15to32",    2, 4);
    check_rgb_convert(rgb16to32,    "rgb16to32",    2, 4);

    check_interleaved_to_planar(uyvytoyuv422, "uyvytoyuv422", 1);
    report("uyvytoyuv422");
    check_interleaved_to_planar(yuyvtoyuv422, "yuyvtoyuv422", 2);
    report("yuyvtoyuv422");
    check_interleaved_to_planar(uyvytoyuv420, "uyvytoyuv420", 1);
    report("uyvytoyuv420");
    check_interleaved_to_planar(yuyvtoyuv420, "yuyvtoyuv420", 2);
    report("yuyvtoyuv420");

    check_planar_to_packed(yv12toyuy2, "yv12toyuy2");
    report("yv12toyuy2");
    check_planar_to_packed(yv12touyvy, "yv12touyvy");
    report("yv12touyvy");
    check_planar_to_packed(yuv422ptoyuy2, "yuv422ptoyuy2");
    report("yuv422ptoyuy2");
    check_planar_to_packed(yuv422ptouyvy, "yuv422ptouyvy");
    report("yuv422ptouyvy");

    check_planar2x();
    report("planar2x");

    check_interleave_bytes();
    report("interleave_bytes");

    check_deinterleave_bytes();
    report("deinterleave_bytes");

    sws = sws_getContext(MAX_LINE_SIZE, MAX_LINE_SIZE, AV_PIX_FMT_RGB24,
                         MAX_LINE_SIZE, MAX_LINE_SIZE, AV_PIX_FMT_YUV420P,
                         SWS_ACCURATE_RND | SWS_BITEXACT, NULL, NULL, NULL);
    if (!sws)
        fail();

    check_rgb_to_y(sws);
    report("rgb_to_y");

    check_rgb_to_uv(sws);
    report("rgb_to_uv");

    check_rgba_to_a(sws);
    report("rgba_to_a");

    check_rgb24toyv12(sws);
    report("rgb24toyv12");

    sws_freeContext(sws);

    check_yuv2packed1();
    report("yuv2packed1");

    check_yuv2packed2();
    report("yuv2packed2");

    check_yuv2packedX();
    report("yuv2packedX");
}
