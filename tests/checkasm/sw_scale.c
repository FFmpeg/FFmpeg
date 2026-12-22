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
#include "libavutil/mem.h"
#include "libavutil/mem_internal.h"

#include "libswscale/swscale.h"
#include "libswscale/swscale_internal.h"

#include "checkasm.h"

static void yuv2planeX_8_ref(const int16_t *filter, int filterSize,
                             const int16_t **src, uint8_t *dest, int dstW,
                             const uint8_t *dither, int offset)
{
    // This corresponds to the yuv2planeX_8_c function
    int i;
    for (i = 0; i < dstW; i++) {
        int val = dither[(i + offset) & 7] << 12;
        int j;
        for (j = 0; j < filterSize; j++)
            val += src[j][i] * filter[j];

        dest[i]= av_clip_uint8(val >> 19);
    }
}

#define CMP_FUNC(bits)                                                                      \
static int cmp_off_by_n_##bits(const uint##bits##_t *ref, const uint##bits##_t *test,       \
                               size_t n, int accuracy)                                      \
{                                                                                           \
    for (size_t i = 0; i < n; i++) {                                                        \
        if (abs((int)ref[i] - (int)test[i]) > accuracy)                                     \
            return 1;                                                                       \
    }                                                                                       \
    return 0;                                                                               \
}

CMP_FUNC(8)
CMP_FUNC(16)

#define SHOW_DIFF_FUNC(bits)                                                                \
static void print_data_##bits(const uint##bits##_t *p, size_t len, size_t offset)           \
{                                                                                           \
    size_t i = 0;                                                                           \
    for (; i < len; i++) {                                                                  \
        if (i % 8 == 0) {                                                                   \
            printf("0x%04zx: ", i+offset);                                                  \
        }                                                                                   \
        printf("0x%02x ", (uint32_t) p[i]);                                                 \
        if (i % 8 == 7) {                                                                   \
            printf("\n");                                                                   \
        }                                                                                   \
    }                                                                                       \
    if (i % 8 != 0) {                                                                       \
        printf("\n");                                                                       \
    }                                                                                       \
}                                                                                           \
static size_t show_differences_##bits(const uint##bits##_t *a, const uint##bits##_t *b,     \
                                      size_t len)                                           \
{                                                                                           \
    for (size_t i = 0; i < len; i++) {                                                      \
        if (a[i] != b[i]) {                                                                 \
            size_t offset_of_mismatch = i;                                                  \
            size_t offset;                                                                  \
            if (i >= 8) i-=8;                                                               \
            offset = i & (~7);                                                              \
            printf("test a:\n");                                                            \
            print_data_##bits(&a[offset], 32, offset);                                      \
            printf("\ntest b:\n");                                                          \
            print_data_##bits(&b[offset], 32, offset);                                      \
            printf("\n");                                                                   \
            return offset_of_mismatch;                                                      \
        }                                                                                   \
    }                                                                                       \
    return len;                                                                             \
}

SHOW_DIFF_FUNC(8)
SHOW_DIFF_FUNC(16)

static void check_yuv2yuv1(int accurate)
{
    SwsContext *sws;
    SwsInternal *c;
    int osi, isi;
    int dstW, offset;
    size_t fail_offset;
    /* Add short widths that split across the SIMD vector tail paths, so that
     * a single residual vector iteration is exercised on every platform;
     * such residuals can underflow/overflow the destination buffer. */
    enum {
        LARGEST_INPUT_SIZE = 512,
        /* Leading guard before dst: wide enough to catch a whole-vector
         * underflow, i.e. the widest single write a current yuv2plane1 may
         * make while tail-looping. That is the LoongArch LASX 256-bit (32B)
         * store; LSX, NEON and x86 sse2/avx all write 16B or less. */
        DEST_GUARD         = 32,
        DEST_SIZE          = LARGEST_INPUT_SIZE + 2 * DEST_GUARD,
    };
    const int input_sizes[] = {5, 8, 9, 15, 17, 24, 128, 144, 256, 512};

    const int offsets[] = {0, 3, 8, 11, 16, 19};
    const int OFFSET_SIZES = sizeof(offsets)/sizeof(offsets[0]);
    const char *accurate_str = (accurate) ? "accurate" : "approximate";
    uint8_t *dst_ref, *dst_new;

    declare_func(void,
                 const int16_t *src, uint8_t *dest,
                 int dstW, const uint8_t *dither, int offset);

    LOCAL_ALIGNED_16(int16_t, src_pixels, [LARGEST_INPUT_SIZE]);
    LOCAL_ALIGNED_16(uint8_t, dst0, [DEST_SIZE]);
    LOCAL_ALIGNED_16(uint8_t, dst1, [DEST_SIZE]);
    LOCAL_ALIGNED_8(uint8_t, dither, [8]);

    checkasm_randomize(dither, 8);
    checkasm_randomize(src_pixels, LARGEST_INPUT_SIZE * sizeof(int16_t));
    sws = sws_alloc_context();
    if (accurate)
        sws->flags |= SWS_ACCURATE_RND;
    if (sws_init_context(sws, NULL, NULL) < 0)
        fail();

    c = sws_internal(sws);
    ff_sws_init_scale(c);
    for (isi = 0; isi < FF_ARRAY_ELEMS(input_sizes); ++isi) {
        dstW = input_sizes[isi];
        for (osi = 0; osi < OFFSET_SIZES; osi++) {
            offset = offsets[osi];
            if (check_func(c->yuv2plane1, "yuv2yuv1_%d_%d_%s", offset, dstW, accurate_str)){
                /* dst0 and dst1 start bit-identical so that any write outside
                 * of the dstW output window shows up as a guard mismatch. */
                checkasm_randomize(dst0, DEST_SIZE);
                memcpy(dst1, dst0, DEST_SIZE);
                dst_ref = dst0 + DEST_GUARD;
                dst_new = dst1 + DEST_GUARD;

                call_ref(src_pixels, dst_ref, dstW, dither, offset);
                call_new(src_pixels, dst_new, dstW, dither, offset);

                if (cmp_off_by_n_8(dst_ref, dst_new, dstW, accurate ? 0 : 2)) {
                    fail();
                    printf("failed: yuv2yuv1_%d_%di_%s\n", offset, dstW, accurate_str);
                    fail_offset = show_differences_8(dst_ref, dst_new, dstW);
                    printf("failing values: src: 0x%04x dither: 0x%02x dst-c: %02x dst-asm: %02x\n",
                            (int) src_pixels[fail_offset],
                            (int) dither[(fail_offset + offset) & 7],
                            (int) dst_ref[fail_offset],
                            (int) dst_new[fail_offset]);
                }

                /* The guard regions on either side of the output window must
                 * remain identical between the reference and the tested
                 * implementation from the project-wide 16-byte alignment above
                 * dstW, the longest whole-vector write any current yuv2plane1
                 * may make: x86 sse2/avx store a 16-byte XMM per iteration
                 * and do not round down the tail, so the legal output window
                 * is dstW rounded up to 16, while LoongArch lsx/lasx write
                 * exactly dstW bytes. */
                const int guard_off = (dstW + 15) & ~15;
                if (memcmp(dst0, dst1, DEST_GUARD) ||
                    memcmp(dst_ref + guard_off, dst_new + guard_off,
                           DEST_SIZE - DEST_GUARD - guard_off)) {
                    fail();
                    printf("failed: yuv2yuv1_%d_%d_%s wrote outside destination\n",
                           offset, dstW, accurate_str);
                }

                if (dstW == LARGEST_INPUT_SIZE)
                    bench_new(src_pixels, dst_new, dstW, dither, offset);
            }
        }
    }
    sws_freeContext(sws);
}

static void check_yuv2yuvX(int accurate, int bit_depth, int dst_pix_format)
{
    SwsContext *sws;
    SwsInternal *c;
    int fsi, osi, isi, i, j;
    int dstW;
#define LARGEST_FILTER 16
    // ff_yuv2planeX_8_sse2 can't handle odd filter sizes
    const int filter_sizes[] = {2, 4, 8, 16};
    const int FILTER_SIZES = sizeof(filter_sizes)/sizeof(filter_sizes[0]);
#define LARGEST_INPUT_SIZE 512
    static const int input_sizes[] = {8, 24, 128, 144, 256, 512};
    const char *accurate_str = (accurate) ? "accurate" : "approximate";

    declare_func(void, const int16_t *filter,
                       int filterSize, const int16_t **src, uint8_t *dest,
                       int dstW, const uint8_t *dither, int offset);

    const int16_t **src;
    LOCAL_ALIGNED_64(int16_t, src_pixels, [LARGEST_FILTER * LARGEST_INPUT_SIZE]);
    LOCAL_ALIGNED_64(int16_t, filter_coeff, [LARGEST_FILTER]);
    LOCAL_ALIGNED_64(uint16_t, dst0, [LARGEST_INPUT_SIZE]);
    LOCAL_ALIGNED_64(uint16_t, dst1, [LARGEST_INPUT_SIZE]);
    LOCAL_ALIGNED_64(uint8_t, dither, [LARGEST_INPUT_SIZE]);
    union VFilterData{
        const int16_t *src;
        uint16_t coeff[8];
    } *vFilterData;
    uint8_t d_val = rnd();
    memset(dither, d_val, LARGEST_INPUT_SIZE);
    checkasm_randomize(src_pixels, LARGEST_FILTER * LARGEST_INPUT_SIZE * sizeof(int16_t));
    sws = sws_alloc_context();
    sws->dst_format = dst_pix_format;
    if (accurate)
        sws->flags |= SWS_ACCURATE_RND;
    if (sws_init_context(sws, NULL, NULL) < 0)
        fail();

    c = sws_internal(sws);
    c->dstBpc = bit_depth;
    ff_sws_init_scale(c);
    for(isi = 0; isi < FF_ARRAY_ELEMS(input_sizes); ++isi){
        dstW = input_sizes[isi];
        for(osi = 0; osi < 64; osi += 16){
            if (dstW <= osi)
                continue;
            for (fsi = 0; fsi < FILTER_SIZES; ++fsi) {
                // Generate filter coefficients for the given filter size,
                // with some properties:
                // - The coefficients add up to the intended sum (4096, 1<<12)
                // - The coefficients contain negative values
                // - The filter intermediates don't overflow for worst case
                //   inputs (all positive coefficients are coupled with
                //   input_max and all negative coefficients with input_min,
                //   or vice versa).
                // Produce a filter with all coefficients set to
                // -((1<<12)/(filter_size-1)) except for one (randomly chosen)
                // which is set to ((1<<13)-1).
                for (i = 0; i < filter_sizes[fsi]; ++i)
                    filter_coeff[i] = -((1 << 12) / (filter_sizes[fsi] - 1));
                filter_coeff[rnd() % filter_sizes[fsi]] = (1 << 13) - 1;

                src = av_malloc(sizeof(int16_t*) * filter_sizes[fsi]);
                vFilterData = av_malloc((filter_sizes[fsi] + 2) * sizeof(union VFilterData));
                memset(vFilterData, 0, (filter_sizes[fsi] + 2) * sizeof(union VFilterData));
                for (i = 0; i < filter_sizes[fsi]; ++i) {
                    src[i] = &src_pixels[i * LARGEST_INPUT_SIZE];
                    vFilterData[i].src = src[i] - osi;
                    for(j = 0; j < 4; ++j)
                        vFilterData[i].coeff[j + 4] = filter_coeff[i];
                }
                if (check_func(c->yuv2planeX, "yuv2yuvX_%d%s_%d_%d_%d_%s", bit_depth, (bit_depth == 8) ? "" : (isBE(dst_pix_format) ? "BE" : "LE"), filter_sizes[fsi], osi, dstW, accurate_str)) {
                    // use vFilterData for the mmx function
                    const int16_t *filter = c->use_mmx_vfilter ? (const int16_t*)vFilterData : &filter_coeff[0];
                    memset(dst0, 0, LARGEST_INPUT_SIZE * sizeof(dst0[0]));
                    memset(dst1, 0, LARGEST_INPUT_SIZE * sizeof(dst1[0]));

                    if (c->dstBpc == 8) {
                        // We can't use call_ref here, because we don't know if use_mmx_vfilter was set for that
                        // function or not, so we can't pass it the parameters correctly.

                        yuv2planeX_8_ref(&filter_coeff[0], filter_sizes[fsi], src, (uint8_t*)dst0, dstW - osi, dither, osi);
                        call_new(filter, filter_sizes[fsi], src, (uint8_t*)dst1, dstW - osi, dither, osi);

                        if (cmp_off_by_n_8((uint8_t*)dst0, (uint8_t*)dst1, LARGEST_INPUT_SIZE, accurate ? 0 : 2)) {
                            fail();
                            printf("failed: yuv2yuvX_%d_%d_%d_%d_%s\n", bit_depth, filter_sizes[fsi], osi, dstW, accurate_str);
                            show_differences_8((uint8_t*)dst0, (uint8_t*)dst1, LARGEST_INPUT_SIZE);
                        }
                    } else {
                        call_ref(&filter_coeff[0], filter_sizes[fsi], src, (uint8_t*)dst0, dstW - osi, dither, osi);
                        call_new(&filter_coeff[0], filter_sizes[fsi], src, (uint8_t*)dst1, dstW - osi, dither, osi);

                        if (cmp_off_by_n_16(dst0, dst1, LARGEST_INPUT_SIZE, accurate ? 0 : 2)) {
                            fail();
                            printf("failed: yuv2yuvX_%d%s_%d_%d_%d_%s\n", bit_depth, isBE(dst_pix_format) ? "BE" : "LE", filter_sizes[fsi], osi, dstW, accurate_str);
                            show_differences_16(dst0, dst1, LARGEST_INPUT_SIZE);
                        }
                    }
                    if (dstW == LARGEST_INPUT_SIZE)
                        bench_new(filter, filter_sizes[fsi], src, (uint8_t*)dst1, dstW - osi, dither, osi);

                }
                av_freep(&src);
                av_freep(&vFilterData);
            }
        }
    }
    sws_freeContext(sws);
#undef FILTER_SIZES
}

static void check_yuv2nv12cX(int accurate)
{
    SwsContext *sws;
    SwsInternal *c;
#define LARGEST_FILTER 16
    const int filter_sizes[] = {2, 4, 8, 16};
#define LARGEST_INPUT_SIZE 512
    static const int input_sizes[] = {8, 24, 128, 144, 256, 512};
    const char *accurate_str = (accurate) ? "accurate" : "approximate";

    declare_func(void, enum AVPixelFormat dstFormat,
                       const uint8_t *chrDither, const int16_t *chrFilter,
                       int chrFilterSize, const int16_t **chrUSrc,
                       const int16_t **chrVSrc, uint8_t *dest, int dstW);

    const int16_t *srcU[LARGEST_FILTER], *srcV[LARGEST_FILTER];
    LOCAL_ALIGNED_16(int16_t, srcU_pixels, [LARGEST_FILTER * LARGEST_INPUT_SIZE]);
    LOCAL_ALIGNED_16(int16_t, srcV_pixels, [LARGEST_FILTER * LARGEST_INPUT_SIZE]);
    LOCAL_ALIGNED_16(int16_t, filter_coeff, [LARGEST_FILTER]);
    LOCAL_ALIGNED_16(uint8_t, dst0, [LARGEST_INPUT_SIZE * 2]);
    LOCAL_ALIGNED_16(uint8_t, dst1, [LARGEST_INPUT_SIZE * 2]);
    LOCAL_ALIGNED_16(uint8_t, dither, [LARGEST_INPUT_SIZE]);
    uint8_t d_val = rnd();
    memset(dither, d_val, LARGEST_INPUT_SIZE);
    checkasm_randomize(srcU_pixels, LARGEST_FILTER * LARGEST_INPUT_SIZE * sizeof(int16_t));
    checkasm_randomize(srcV_pixels, LARGEST_FILTER * LARGEST_INPUT_SIZE * sizeof(int16_t));
    for (int i = 0; i < LARGEST_FILTER; i++) {
        srcU[i] = &srcU_pixels[i * LARGEST_INPUT_SIZE];
        srcV[i] = &srcV_pixels[i * LARGEST_INPUT_SIZE];
    }

    sws = sws_alloc_context();
    sws->dst_format = AV_PIX_FMT_NV12;
    if (accurate)
        sws->flags |= SWS_ACCURATE_RND;
    if (sws_init_context(sws, NULL, NULL) < 0)
        fail();

    c = sws_internal(sws);
    ff_sws_init_scale(c);
    for (int isi = 0; isi < FF_ARRAY_ELEMS(input_sizes); isi++){
        const int dstW = input_sizes[isi];
        for (int fsi = 0; fsi < FF_ARRAY_ELEMS(filter_sizes); fsi++) {
            const int filter_size = filter_sizes[fsi];
            for (int i = 0; i < filter_size; i++)
                filter_coeff[i] = -((1 << 12) / (filter_size - 1));
            filter_coeff[rnd() % filter_size] = (1 << 13) - 1;

            if (check_func(c->yuv2nv12cX, "yuv2nv12cX_%d_%d_%s", filter_size, dstW, accurate_str)){
                memset(dst0, 0, LARGEST_INPUT_SIZE * sizeof(dst0[0]));
                memset(dst1, 0, LARGEST_INPUT_SIZE * sizeof(dst1[0]));

                call_ref(sws->dst_format, dither, &filter_coeff[0], filter_size, srcU, srcV, dst0, dstW);
                call_new(sws->dst_format, dither, &filter_coeff[0], filter_size, srcU, srcV, dst1, dstW);

                if (cmp_off_by_n_8(dst0, dst1, dstW * 2 * sizeof(dst0[0]), accurate ? 0 : 2)) {
                    fail();
                    printf("failed: yuv2nv12wX_%d_%d_%s\n", filter_size, dstW, accurate_str);
                    show_differences_8(dst0, dst1, dstW * 2 * sizeof(dst0[0]));
                }
                if (dstW == LARGEST_INPUT_SIZE)
                    bench_new(sws->dst_format, dither, &filter_coeff[0], filter_size, srcU, srcV, dst1, dstW);

            }
        }
    }
    sws_freeContext(sws);
}
#undef LARGEST_FILTER
#undef LARGEST_INPUT_SIZE

#undef SRC_PIXELS
#define SRC_PIXELS 512

static void check_hscale(void)
{
#define MAX_FILTER_WIDTH 40
#define FILTER_SIZES 6
    static const int filter_sizes[FILTER_SIZES] = { 4, 8, 12, 16, 32, 40 };

    static const struct {
        int src_bits, dst_bits;
        enum AVPixelFormat src_format;
    } hscale_pairs[] = {
        {  8, 15, AV_PIX_FMT_YUV420P   },
        {  8, 19, AV_PIX_FMT_YUV420P   },
        {  9, 15, AV_PIX_FMT_YUV420P9  },
        {  9, 19, AV_PIX_FMT_YUV420P9  },
        { 10, 15, AV_PIX_FMT_YUV420P10 },
        { 10, 19, AV_PIX_FMT_YUV420P10 },
        { 12, 15, AV_PIX_FMT_YUV420P12 },
        { 12, 19, AV_PIX_FMT_YUV420P12 },
        { 14, 15, AV_PIX_FMT_YUV420P14 },
        { 14, 19, AV_PIX_FMT_YUV420P14 },
        { 16, 15, AV_PIX_FMT_YUV420P16 },
        { 16, 19, AV_PIX_FMT_YUV420P16 },
    };

#define LARGEST_INPUT_SIZE 512
    static const int input_sizes[] = {8, 24, 128, 144, 256, 512};

    int i, j, fsi, hpi, width, dstWi;

    // padded
    LOCAL_ALIGNED_64(uint16_t, src_buf, [FFALIGN(SRC_PIXELS + MAX_FILTER_WIDTH - 1, 4)]);
    const uint8_t *src = (const uint8_t *) src_buf;
    LOCAL_ALIGNED_64(uint32_t, dst0, [SRC_PIXELS]);
    LOCAL_ALIGNED_64(uint32_t, dst1, [SRC_PIXELS]);

    // padded
    LOCAL_ALIGNED_64(int16_t, filter, [SRC_PIXELS * MAX_FILTER_WIDTH + MAX_FILTER_WIDTH]);
    LOCAL_ALIGNED_64(int32_t, filterPos, [SRC_PIXELS]);
    LOCAL_ALIGNED_64(int16_t, filterAvx2, [SRC_PIXELS * MAX_FILTER_WIDTH + MAX_FILTER_WIDTH]);
    LOCAL_ALIGNED_64(int32_t, filterPosAvx, [SRC_PIXELS]);

    // The dst parameter here is either int16_t or int32_t but we use void* to
    // just cover both cases.
    declare_func(void, enum AVPixelFormat src_format, int16_t *dst, int dstW,
                 const uint8_t *src, const int16_t *filter,
                 const int32_t *filterPos, int filterSize);

    for (hpi = 0; hpi < FF_ARRAY_ELEMS(hscale_pairs); hpi++) {
        const int src_bits = hscale_pairs[hpi].src_bits;
        const int dst_bits = hscale_pairs[hpi].dst_bits;
        const enum AVPixelFormat src_format = hscale_pairs[hpi].src_format;

        if (src_bits > 8) {
            checkasm_randomize_mask16(src_buf, SRC_PIXELS + MAX_FILTER_WIDTH - 1,
                                      (1 << src_bits) - 1);
        } else {
            checkasm_randomize(src_buf, SRC_PIXELS + MAX_FILTER_WIDTH - 1);
        }

        for (fsi = 0; fsi < FILTER_SIZES; fsi++) {
            for (dstWi = 0; dstWi < FF_ARRAY_ELEMS(input_sizes); dstWi++) {
                const int cpu_flags = av_get_cpu_flags();
                const int dstW = input_sizes[dstWi];
                SwsHScaleDSP dsp_c, dsp_a;
                width = filter_sizes[fsi];

                for (i = 0; i < SRC_PIXELS; i++) {
                    filterPos[i] = i;
                    filterPosAvx[i] = i;

                    // These filter coefficients are chosen to try break two corner
                    // cases, namely:
                    //
                    // - Negative filter coefficients. The filters output signed
                    //   values, and it should be possible to end up with negative
                    //   output values.
                    //
                    // - Positive clipping. The hscale filter function has clipping
                    //   at (1<<15) - 1
                    //
                    // The coefficients sum to the 1.0 point for the hscale
                    // functions (1 << 14).

                    const int coeff = (1 << 14) / (width - 1);
                    for (j = 0; j < width; j++) {
                        filter[i * width + j] = -coeff;
                    }
                    filter[i * width + (rnd() % width)] = (1 << 14) + (width - 1) * coeff;
                }

                for (i = 0; i < MAX_FILTER_WIDTH; i++) {
                    // These values should be unused in SIMD implementations but
                    // may still be read, random coefficients here should help show
                    // issues where they are used in error.

                    filter[SRC_PIXELS * width + i] = rnd();
                }
                memcpy(filterAvx2, filter, sizeof(uint16_t) * (SRC_PIXELS * MAX_FILTER_WIDTH + MAX_FILTER_WIDTH));

                ff_sws_hscale_dsp_init(&dsp_c, src_bits, dst_bits, filterPos, width, dstW, 0);
                ff_sws_hscale_dsp_init(&dsp_a, src_bits, dst_bits, filterPos, width, dstW, cpu_flags);
                assert(!dsp_c.shuffle);
                if (dsp_a.shuffle)
                    dsp_a.shuffle(filterPosAvx, width, filterAvx2, dstW);
                if (check_func(dsp_a.fn, "hscale_%d_to_%d__fs_%d_dstW_%d", src_bits, dst_bits, width, dstW)) {
                    memset(dst0, 0, SRC_PIXELS * sizeof(dst0[0]));
                    memset(dst1, 0, SRC_PIXELS * sizeof(dst1[0]));

                    checkasm_call(dsp_c.fn, src_format, (int16_t *)dst0, dstW, src, filter, filterPos, width);
                    call_new(src_format, (int16_t *)dst1, dstW, src, filterAvx2, filterPosAvx, width);
                    if (memcmp(dst0, dst1, dstW * sizeof(dst0[0])))
                        fail();
                    bench_new(src_format, (int16_t *)dst0, dstW, src, filter, filterPosAvx, width);
                }
            }
        }
    }
}

/* Fast-bilinear horizontal scaling (SWS_FAST_BILINEAR, c->hyscale_fast /
 * c->hcscale_fast): the optimized implementation must be bit-exact with
 * the C reference. Catches e.g. swapped gather-position/weight tables in
 * the LoongArch LSX implementation, which no FATE frame test covers.
 *
 * Only enabled on LoongArch: other archs' fast-bilinear implementations
 * are not guaranteed bit-exact with the C reference (e.g. x86 MMXEXT uses
 * complementary weights), so a cross-arch comparison would fail there. */
#if ARCH_LOONGARCH64
static void check_hyscale_fast(void)
{
#define HSCALE_FAST_SRC_SIZE 4096
    static const int dstW_list[] = { 8, 16, 63, 100, 255, 256, 300, 511, 512, 1024 };
    static const int xInc_list[] = { 32768, 65536, 83886, 98304, 131072, 200000, 262143, 262144 };
    LOCAL_ALIGNED_32(uint8_t, src, [HSCALE_FAST_SRC_SIZE + 32]);
    LOCAL_ALIGNED_32(int16_t, dst0, [2048]);
    LOCAL_ALIGNED_32(int16_t, dst1, [2048]);
    SwsContext *sws;
    SwsInternal *c;
    int i, j;

    declare_func(void, SwsInternal *c, int16_t *dst, int dstWidth,
                 const uint8_t *src, int srcW, int xInc);

    sws = sws_alloc_context();
    if (!sws || sws_init_context(sws, NULL, NULL) < 0)
        fail();

    c = sws_internal(sws);
    c->srcBpc = 8;
    c->dstBpc = 8;
    c->opts.flags  = SWS_FAST_BILINEAR;
    c->lumXInc = c->chrXInc = 83886;
    ff_sws_init_scale(c);

    if (check_func(c->hyscale_fast, "hyscale_fast")) {
        for (i = 0; i < FF_ARRAY_ELEMS(dstW_list); i++) {
            for (j = 0; j < FF_ARRAY_ELEMS(xInc_list); j++) {
                int dstW = dstW_list[i];
                int xInc = xInc_list[j];
                int srcW = FFMIN(HSCALE_FAST_SRC_SIZE,
                                 (dstW * xInc) >> 16);

                checkasm_randomize(src, srcW + 16);
                memset(dst0, 0, dstW * sizeof(dst0[0]));
                memset(dst1, 0, dstW * sizeof(dst1[0]));

                call_ref(NULL, dst0, dstW, src, srcW, xInc);
                call_new(NULL, dst1, dstW, src, srcW, xInc);
                if (memcmp(dst0, dst1, dstW * sizeof(dst0[0])))
                    fail();
            }
        }
        bench_new(NULL, dst1, 300, src, 512, 83886);
    }
    sws_freeContext(sws);
}

static void check_hcscale_fast(void)
{
#define HCSCALE_FAST_SRC_SIZE 4096
    static const int dstW_list[] = { 8, 16, 63, 100, 255, 256, 300, 511, 512, 1024 };
    static const int xInc_list[] = { 32768, 65536, 83886, 98304, 131072, 200000, 262143, 262144 };
    LOCAL_ALIGNED_32(uint8_t, src1, [HCSCALE_FAST_SRC_SIZE + 32]);
    LOCAL_ALIGNED_32(uint8_t, src2, [HCSCALE_FAST_SRC_SIZE + 32]);
    LOCAL_ALIGNED_32(int16_t, dst0, [2048]);
    LOCAL_ALIGNED_32(int16_t, dst1, [2048]);
    LOCAL_ALIGNED_32(int16_t, dst2, [2048]);
    LOCAL_ALIGNED_32(int16_t, dst3, [2048]);
    SwsContext *sws;
    SwsInternal *c;
    int i, j;

    declare_func(void, SwsInternal *c, int16_t *dst1, int16_t *dst2, int dstWidth,
                 const uint8_t *src1, const uint8_t *src2, int srcW, int xInc);

    sws = sws_alloc_context();
    if (!sws || sws_init_context(sws, NULL, NULL) < 0)
        fail();

    c = sws_internal(sws);
    c->srcBpc = 8;
    c->dstBpc = 8;
    c->opts.flags  = SWS_FAST_BILINEAR;
    c->lumXInc = c->chrXInc = 83886;
    ff_sws_init_scale(c);

    if (check_func(c->hcscale_fast, "hcscale_fast")) {
        for (i = 0; i < FF_ARRAY_ELEMS(dstW_list); i++) {
            for (j = 0; j < FF_ARRAY_ELEMS(xInc_list); j++) {
                int dstW = dstW_list[i];
                int xInc = xInc_list[j];
                int srcW = FFMIN(HCSCALE_FAST_SRC_SIZE,
                                 (dstW * xInc) >> 16);

                checkasm_randomize(src1, srcW + 16);
                checkasm_randomize(src2, srcW + 16);
                memset(dst0, 0, dstW * sizeof(dst0[0]));
                memset(dst1, 0, dstW * sizeof(dst1[0]));
                memset(dst2, 0, dstW * sizeof(dst2[0]));
                memset(dst3, 0, dstW * sizeof(dst3[0]));

                call_ref(NULL, dst0, dst2, dstW, src1, src2, srcW, xInc);
                call_new(NULL, dst1, dst3, dstW, src1, src2, srcW, xInc);
                if (memcmp(dst0, dst1, dstW * sizeof(dst0[0])) ||
                    memcmp(dst2, dst3, dstW * sizeof(dst2[0])))
                    fail();
            }
        }
        bench_new(NULL, dst1, dst2, 300, src1, src2, 512, 83886);
    }
    sws_freeContext(sws);
}
#endif /* ARCH_LOONGARCH64 */

void checkasm_check_sw_scale(void)
{
    check_hscale();
    report("hscale");
#if ARCH_LOONGARCH64
    check_hyscale_fast();
    check_hcscale_fast();
    report("hscale_fast");
#endif
    check_yuv2yuv1(0);
    check_yuv2yuv1(1);
    report("yuv2yuv1");
    check_yuv2yuvX(0, 8, AV_PIX_FMT_YUV420P);
    check_yuv2yuvX(1, 8, AV_PIX_FMT_YUV420P);
    report("yuv2yuvX_8");
    check_yuv2yuvX(0, 9, AV_PIX_FMT_YUV420P9LE);
    check_yuv2yuvX(1, 9, AV_PIX_FMT_YUV420P9LE);
    report("yuv2yuvX_9LE");
    check_yuv2yuvX(0, 9, AV_PIX_FMT_YUV420P9BE);
    check_yuv2yuvX(1, 9, AV_PIX_FMT_YUV420P9BE);
    report("yuv2yuvX_9BE");
    check_yuv2yuvX(0, 10, AV_PIX_FMT_YUV420P10LE);
    check_yuv2yuvX(1, 10, AV_PIX_FMT_YUV420P10LE);
    report("yuv2yuvX_10LE");
    check_yuv2yuvX(0, 10, AV_PIX_FMT_YUV420P10BE);
    check_yuv2yuvX(1, 10, AV_PIX_FMT_YUV420P10BE);
    report("yuv2yuvX_10BE");
    check_yuv2yuvX(0, 12, AV_PIX_FMT_YUV420P12LE);
    check_yuv2yuvX(1, 12, AV_PIX_FMT_YUV420P12LE);
    report("yuv2yuvX_12LE");
    check_yuv2yuvX(0, 12, AV_PIX_FMT_YUV420P12BE);
    check_yuv2yuvX(1, 12, AV_PIX_FMT_YUV420P12BE);
    report("yuv2yuvX_12BE");
    check_yuv2yuvX(0, 14, AV_PIX_FMT_YUV420P14LE);
    check_yuv2yuvX(1, 14, AV_PIX_FMT_YUV420P14LE);
    report("yuv2yuvX_14LE");
    check_yuv2yuvX(0, 14, AV_PIX_FMT_YUV420P14BE);
    check_yuv2yuvX(1, 14, AV_PIX_FMT_YUV420P14BE);
    report("yuv2yuvX_14BE");
    check_yuv2nv12cX(0);
    check_yuv2nv12cX(1);
    report("yuv2nv12cX");
}
