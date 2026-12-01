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

#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libavutil/adler32.h"
#include "libavutil/avassert.h"
#include "libavutil/channel_layout.h"
#include "libavutil/error.h"
#include "libavutil/frame.h"
#include "libavutil/macros.h"
#include "libavutil/pixdesc.h"
#include "libavutil/samplefmt.h"

/* strerror() text differs between C libraries */
static const char *err(int ret)
{
    return ret >= 0                ? "0"      :
           ret == AVERROR(EINVAL)  ? "EINVAL" :
           ret == AVERROR(ERANGE)  ? "ERANGE" :
           ret == AVERROR(ENOMEM)  ? "ENOMEM" : "unexpected error";
}

static AVFrame *video(enum AVPixelFormat fmt, int w, int h)
{
    AVFrame *f = av_frame_alloc();
    av_assert0(f);
    f->format = fmt;
    f->width  = w;
    f->height = h;
    av_assert0(av_frame_get_buffer(f, 0) >= 0);
    return f;
}

static AVFrame *audio(enum AVSampleFormat fmt, int channels, int nb_samples)
{
    AVFrame *f = av_frame_alloc();
    int planes = av_sample_fmt_is_planar(fmt) ? channels : 1;
    int size   = nb_samples * av_get_bytes_per_sample(fmt) * (channels / planes);

    av_assert0(f);
    f->format     = fmt;
    f->nb_samples = nb_samples;
    av_channel_layout_default(&f->ch_layout, channels);
    av_assert0(av_frame_get_buffer(f, 0) >= 0);
    for (int p = 0; p < planes; p++)
        for (int i = 0; i < size; i++)
            f->extended_data[p][i] = i * 5 + p * 13;
    return f;
}

static uint32_t audio_sum(const AVFrame *f)
{
    int planar = av_sample_fmt_is_planar(f->format);
    int planes = planar ? f->ch_layout.nb_channels : 1;
    int size   = f->nb_samples * av_get_bytes_per_sample(f->format) *
                 (planar ? 1 : f->ch_layout.nb_channels);
    uint32_t sum = 1;

    for (int p = 0; p < planes; p++)
        sum = av_adler32_update(sum, f->extended_data[p], size);
    return sum;
}

static void print_audio(const char *name, const AVFrame *f)
{
    printf("%s: %d ch, %d samples, nb_extended_buf %d, extended_data %s, sum %08"PRIx32"\n",
           name, f->ch_layout.nb_channels, f->nb_samples, f->nb_extended_buf,
           f->extended_data == f->data ? "data" : "own", audio_sum(f));
}

static void test_replace(void)
{
    AVFrame *stereo = audio(AV_SAMPLE_FMT_FLTP, 2, 64);
    AVFrame *ten    = audio(AV_SAMPLE_FMT_FLTP, 10, 64);
    AVFrame *twelve = audio(AV_SAMPLE_FMT_S16P, 12, 32);
    AVFrame *packed = audio(AV_SAMPLE_FMT_S16, 10, 64);
    AVFrame *dst    = av_frame_alloc();

    av_assert0(dst);
    print_audio("stereo", stereo);
    print_audio("ten", ten);
    print_audio("twelve", twelve);
    print_audio("packed", packed);

    /* grow and shrink extended_buf on one destination */
    printf("replace twelve: %s\n", err(av_frame_replace(dst, twelve)));
    print_audio("dst", dst);
    printf("replace ten: %s\n", err(av_frame_replace(dst, ten)));
    print_audio("dst", dst);
    printf("replace stereo: %s\n", err(av_frame_replace(dst, stereo)));
    print_audio("dst", dst);
    printf("replace twelve: %s\n", err(av_frame_replace(dst, twelve)));
    print_audio("dst", dst);
    printf("replace packed: %s\n", err(av_frame_replace(dst, packed)));
    print_audio("dst", dst);
    av_frame_unref(dst);
    printf("replace ten: %s\n", err(av_frame_replace(dst, ten)));
    print_audio("dst", dst);

    av_frame_free(&dst);
    av_frame_free(&packed);
    av_frame_free(&twelve);
    av_frame_free(&ten);
    av_frame_free(&stereo);
}

static void test_cropping(void)
{
    static const struct {
        const char *name;
        enum AVPixelFormat fmt;
        size_t left, right, top, bottom;
        int flags;
    } tests[] = {
        { "2/4/2/6",       AV_PIX_FMT_YUV420P,   2, 4, 2, 6, 0 },
        { "2/4/2/6",       AV_PIX_FMT_YUV420P,   2, 4, 2, 6, AV_FRAME_CROP_UNALIGNED },
        { "40/0/0/0",      AV_PIX_FMT_YUV420P,  40, 0, 0, 0, 0 },
        { "3/1/1/1",       AV_PIX_FMT_RGB24,     3, 1, 1, 1, AV_FRAME_CROP_UNALIGNED },
        { "5/0/3/0",       AV_PIX_FMT_PAL8,      5, 0, 3, 0, AV_FRAME_CROP_UNALIGNED },
        { "0/8/0/4",       AV_PIX_FMT_MONOWHITE, 0, 8, 0, 4, 0 },
        { "32/32/0/0",     AV_PIX_FMT_YUV420P,  32, 32, 0, 0, 0 },
        { "0/0/24/24",     AV_PIX_FMT_YUV420P,   0, 0, 24, 24, 0 },
        { "INT_MAX/1/0/0", AV_PIX_FMT_YUV420P, INT_MAX, 1, 0, 0, 0 },
        { "1/SIZE_MAX/0/0", AV_PIX_FMT_YUV420P,  1, SIZE_MAX, 0, 0, AV_FRAME_CROP_UNALIGNED },
        { "0/0/1/SIZE_MAX", AV_PIX_FMT_YUV420P,  0, 0, 1, SIZE_MAX, AV_FRAME_CROP_UNALIGNED },
    };

    for (int i = 0; i < FF_ARRAY_ELEMS(tests); i++) {
        AVFrame *f = video(tests[i].fmt, 64, 48);
        uint8_t *data[4];
        int ret;

        memcpy(data, f->data, sizeof(data));
        f->crop_left   = tests[i].left;
        f->crop_right  = tests[i].right;
        f->crop_top    = tests[i].top;
        f->crop_bottom = tests[i].bottom;
        ret = av_frame_apply_cropping(f, tests[i].flags);
        printf("crop %s %s%s: %s, %dx%d, crop fields %s, offsets",
               av_get_pix_fmt_name(tests[i].fmt), tests[i].name,
               tests[i].flags ? " unaligned" : "", err(ret), f->width, f->height,
               !(f->crop_left | f->crop_right | f->crop_top | f->crop_bottom) ? "cleared" :
               f->crop_left == tests[i].left && f->crop_right  == tests[i].right &&
               f->crop_top  == tests[i].top  && f->crop_bottom == tests[i].bottom ? "kept" : "changed");
        for (int p = 0; p < 4 && data[p]; p++) {
            ptrdiff_t off = f->data[p] - data[p];
            /* linesize depends on the build, so print rows and bytes */
            if (f->linesize[p])
                printf(" %td+%td", off / f->linesize[p], off % f->linesize[p]);
            else
                printf(" %td", off);
        }
        printf("\n");
        av_frame_free(&f);
    }

    {
        AVFrame *f = av_frame_alloc();
        av_assert0(f);
        printf("crop empty frame: %s\n", err(av_frame_apply_cropping(f, 0)));
        av_frame_free(&f);
    }
}

int main(void)
{
    test_replace();
    test_cropping();
    return 0;
}
