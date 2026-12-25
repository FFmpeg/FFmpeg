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

/**
 * @file
 * Test the documented behaviour of the buffer source and sink API.
 */

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libavfilter/avfilter.h"
#include "libavfilter/buffersink.h"
#include "libavfilter/buffersrc.h"
#include "libavutil/avassert.h"
#include "libavutil/buffer.h"
#include "libavutil/channel_layout.h"
#include "libavutil/error.h"
#include "libavutil/frame.h"
#include "libavutil/macros.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/pixdesc.h"
#include "libavutil/samplefmt.h"
#include "libavutil/timestamp.h"

#define S16   "sample_fmt=s16:sample_rate=8000:channel_layout=mono"
#define YUV   "video_size=16x16:pix_fmt=yuv420p:time_base=1/25:" \
              "colorspace=bt709:range=tv:chroma_location=left"
#define VIDEO "buffer@in=video_size=16x16:pix_fmt=gray:time_base=1/25"

static AVFilterGraph   *graph;
static AVFilterContext *src, *sink;
static AVFrame         *in, *out;
static int              next_sample;

static void check(int ret)
{
    if (ret < 0) {
        fprintf(stderr, "%s\n", av_err2str(ret));
        exit(1);
    }
}

static const char *result(int ret)
{
    return ret >= 0               ? "ok"     :
           ret == AVERROR_EOF     ? "EOF"    :
           ret == AVERROR(EAGAIN) ? "EAGAIN" :
           ret == AVERROR(EINVAL) ? "EINVAL" :
           ret == AVERROR(ENOMEM) ? "ENOMEM" :
           ret == AVERROR_PATCHWELCOME ? "PATCHWELCOME" : "error";
}

static void alloc_graph(void)
{
    avfilter_graph_free(&graph);
    src = sink = NULL;
    graph = avfilter_graph_alloc();
    av_assert0(graph);
    graph->nb_threads = 1;
}

static void open_graph(const char *desc)
{
    alloc_graph();
    check(avfilter_graph_parse_ptr(graph, desc, NULL, NULL, NULL));
    for (int i = 0; i < graph->nb_filters; i++) {
        const char *name = strchr(graph->filters[i]->name, '@');

        if (name && !strcmp(name, "@in"))
            src  = graph->filters[i];
        if (name && !strcmp(name, "@out"))
            sink = graph->filters[i];
    }
    av_assert0(src && sink);
    check(avfilter_graph_config(graph, NULL));
}

static void create_filters(const char *src_name, const char *src_args,
                           const char *sink_name, const char *sink_args)
{
    alloc_graph();
    check(avfilter_graph_create_filter(&src, avfilter_get_by_name(src_name),
                                       "in", src_args, NULL, graph));
    check(avfilter_graph_create_filter(&sink, avfilter_get_by_name(sink_name),
                                       "out", sink_args, NULL, graph));
}

static void connect_filters(void)
{
    check(avfilter_link(src, 0, sink, 0));
    check(avfilter_graph_config(graph, NULL));
}

/* every byte holds the timestamp */
static void video_frame(enum AVPixelFormat format, int w, int h, int64_t pts)
{
    av_frame_unref(in);
    in->format   = format;
    in->width    = w;
    in->height   = h;
    in->pts      = pts;
    in->duration = 1;
    check(av_frame_get_buffer(in, 0));
    memset(in->buf[0]->data, pts, in->buf[0]->size);
}

static void gray_frame(int64_t pts)
{
    video_frame(AV_PIX_FMT_GRAY8, 16, 16, pts);
}

/* every sample holds its position in the stream */
static void audio_frame(int nb_samples)
{
    av_frame_unref(in);
    in->format      = AV_SAMPLE_FMT_S16;
    in->sample_rate = 8000;
    in->ch_layout   = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;
    in->nb_samples  = nb_samples;
    in->pts         = next_sample;
    check(av_frame_get_buffer(in, 0));
    for (int i = 0; i < nb_samples; i++)
        ((int16_t *)in->data[0])[i] = next_sample++;
}

static int print_out(int ret)
{
    if (ret < 0) {
        printf("get: %s\n", result(ret));
        return ret;
    }
    printf("get: pts %s", av_ts2str(out->pts));
    if (out->nb_samples) {
        const int16_t *s = (const int16_t *)out->data[0];
        int i = 1;

        while (i < out->nb_samples && s[i] == s[0] + i)
            i++;
        printf(" duration %"PRId64" samples %d from %d%s\n", out->duration,
               out->nb_samples, s[0], i < out->nb_samples ? " broken" : "");
    } else {
        printf(" %dx%d value %d\n", out->width, out->height, out->data[0][0]);
    }
    av_frame_unref(out);
    return ret;
}

static void add_frame(int flags)
{
    check(av_buffersrc_add_frame_flags(src, in, flags));
}

static int get_frame(int flags)
{
    return print_out(av_buffersink_get_frame_flags(sink, out, flags));
}

static void test_status(void)
{
    open_graph(VIDEO ",trim=end_frame=1,buffersink@out");
    printf("status: %d\n", av_buffersrc_get_status(src));
    for (int i = 0; i < 2; i++) {
        gray_frame(i);
        add_frame(0);
        get_frame(0);
    }
    printf("closed by trim: %d\n", av_buffersrc_get_status(src) == AVERROR(EOF));

    open_graph(VIDEO ",buffersink@out");
    check(av_buffersrc_add_frame(src, NULL));
    printf("closed by the caller: %d\n", av_buffersrc_get_status(src) == AVERROR(EOF));
    gray_frame(0);
    printf("add: %s\n", result(av_buffersrc_add_frame(src, in)));
    get_frame(0);
}

static void test_rejected(void)
{
    int ret;

    open_graph(VIDEO ",vflip,fps=25,buffersink@out");
    video_frame(AV_PIX_FMT_GRAY8, 32, 16, 1);
    ret = av_buffersrc_add_frame(src, in);
    printf("add 32x16: %s, frame %s\n", result(ret), in->buf[0] ? "kept" : "lost");
    gray_frame(2);
    add_frame(0);
    get_frame(0);

    /* a rejected frame does not reset the count */
    video_frame(AV_PIX_FMT_GRAY8, 32, 16, 3);
    ret = av_buffersrc_add_frame(src, in);
    printf("add 32x16: %s, %u failed requests\n", result(ret),
           av_buffersrc_get_nb_failed_requests(src));

    /* closes at the end of the last accepted frame */
    video_frame(AV_PIX_FMT_GRAY8, 32, 16, 100);
    ret = av_buffersrc_add_frame(src, in);
    printf("add 32x16: %s\n", result(ret));
    check(av_buffersrc_add_frame(src, NULL));
    while (get_frame(0) >= 0);

    open_graph("abuffer@in=" S16 ",abuffersink@out");
    audio_frame(64);
    in->sample_rate = 48000;
    ret = av_buffersrc_add_frame_flags(src, in, AV_BUFFERSRC_FLAG_NO_CHECK_FORMAT);
    printf("add 48000 Hz: %s, frame %s\n", result(ret), in->buf[0] ? "kept" : "lost");
}

static void test_full_queue(void)
{
    int ret;

    open_graph("buffer@in=" YUV ",buffersink@out");
    check(avfilter_graph_set_max_buffered_frames(graph, AVMEDIA_TYPE_VIDEO, 1));
    video_frame(AV_PIX_FMT_YUV420P, 16, 16, 0);
    add_frame(0);
    video_frame(AV_PIX_FMT_YUV420P, 16, 16, 1);
    ret = av_buffersrc_add_frame_flags(src, in, AV_BUFFERSRC_FLAG_NO_CHECK_FORMAT);
    printf("add: %s, frame %s, colorspace %s\n", result(ret), in->buf[0] ? "kept" : "lost",
           av_color_space_name(in->colorspace));
    get_frame(0);
    add_frame(AV_BUFFERSRC_FLAG_NO_CHECK_FORMAT);
    get_frame(0);
}

/* drawbox writes to its input, so it copies frames that are still referenced */
static void test_writable(void)
{
    static const int flags[] = { 0, AV_BUFFERSRC_FLAG_PUSH, AV_BUFFERSRC_FLAG_KEEP_REF };

    open_graph("buffer@in=video_size=16x16:pix_fmt=yuv420p:time_base=1/25,"
               "drawbox=w=2:h=2,buffersink@out");
    for (int i = 0; i < FF_ARRAY_ELEMS(flags); i++) {
        const uint8_t *data;

        video_frame(AV_PIX_FMT_YUV420P, 16, 16, i);
        data = in->data[0];
        add_frame(flags[i]);
        check(av_buffersink_get_frame(sink, out));
        printf("flags %d: %s\n", flags[i], out->data[0] == data ? "same buffer" : "copied");
        av_frame_unref(out);
    }
}

static void test_refs(void)
{
    uint8_t pixels[16 * 16];

    open_graph(VIDEO ",buffersink@out");
    gray_frame(1);
    check(av_buffersrc_write_frame(src, in));
    printf("write: %d references\n", av_buffer_get_ref_count(in->buf[0]));
    get_frame(0);

    gray_frame(2);
    add_frame(AV_BUFFERSRC_FLAG_KEEP_REF);
    printf("add, keep: %d references\n", av_buffer_get_ref_count(in->buf[0]));
    get_frame(0);

    gray_frame(3);
    add_frame(0);
    printf("add: frame %s\n", in->buf[0] ? "kept" : "taken");
    get_frame(0);

    in->format      = AV_PIX_FMT_GRAY8;
    in->width       = 16;
    in->height      = 16;
    in->pts         = 4;
    in->data[0]     = pixels;
    in->linesize[0] = 16;
    memset(pixels, 4, sizeof(pixels));
    add_frame(0);
    memset(pixels, 5, sizeof(pixels));
    printf("add, not refcounted: frame %s\n", in->data[0] == pixels ? "kept" : "taken");
    get_frame(0);
}

static void test_eof_pts(void)
{
    for (int i = 0; i < 2; i++) {
        open_graph(VIDEO ",fps=50,buffersink@out");
        gray_frame(0);
        add_frame(0);
        printf("%s\n", i ? "close at 3" : "NULL frame");
        check(i ? av_buffersrc_close(src, 3, 0) : av_buffersrc_add_frame(src, NULL));
        while (get_frame(0) >= 0);
    }
}

static void print_video_sink(void)
{
    AVRational sar = av_buffersink_get_sample_aspect_ratio(sink);
    AVRational tb  = av_buffersink_get_time_base(sink);
    AVRational fr  = av_buffersink_get_frame_rate(sink);

    printf("%dx%d %s sar %d/%d tb %d/%d fps %d/%d %s %s %s\n",
           av_buffersink_get_w(sink), av_buffersink_get_h(sink),
           av_get_pix_fmt_name(av_buffersink_get_format(sink)),
           sar.num, sar.den, tb.num, tb.den, fr.num, fr.den,
           av_color_space_name(av_buffersink_get_colorspace(sink)),
           av_color_range_name(av_buffersink_get_color_range(sink)),
           av_chroma_location_name(av_buffersink_get_chroma_location(sink)));
}

static void print_audio_sink(void)
{
    AVChannelLayout layout = { 0 };
    char buf[64];

    check(av_buffersink_get_ch_layout(sink, &layout));
    av_channel_layout_describe(&layout, buf, sizeof(buf));
    av_channel_layout_uninit(&layout);
    printf("%s %d Hz %s\n", av_get_sample_fmt_name(av_buffersink_get_format(sink)),
           av_buffersink_get_sample_rate(sink), buf);
}

static void test_params_video(void)
{
    static const char args[] = YUV ":sar=4/3:frame_rate=25";
    AVBufferSrcParameters *par = av_buffersrc_parameters_alloc();

    av_assert0(par);
    create_filters("buffer", args, "buffersink", NULL);
    check(av_buffersrc_parameters_set(src, par));
    connect_filters();
    print_video_sink();

    par->format              = AV_PIX_FMT_YUV422P;
    par->width               = 32;
    par->height              = 24;
    par->time_base           = (AVRational){ 1, 50 };
    par->sample_aspect_ratio = (AVRational){ 2, 1 };
    par->frame_rate          = (AVRational){ 50, 1 };
    par->color_space         = AVCOL_SPC_SMPTE170M;
    par->color_range         = AVCOL_RANGE_JPEG;
    par->chroma_location     = AVCHROMA_LOC_TOPLEFT;
    create_filters("buffer", args, "buffersink", NULL);
    check(av_buffersrc_parameters_set(src, par));
    connect_filters();
    print_video_sink();
    av_free(par);
}

static void test_params_audio(void)
{
    AVBufferSrcParameters *par = av_buffersrc_parameters_alloc();
    int64_t channels;
    int ret;

    av_assert0(par);
    create_filters("abuffer", S16, "abuffersink", NULL);
    check(av_buffersrc_parameters_set(src, par));
    connect_filters();
    print_audio_sink();

    par->format      = AV_SAMPLE_FMT_FLT;
    par->sample_rate = 48000;
    par->ch_layout   = (AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO;
    create_filters("abuffer", S16, "abuffersink", NULL);
    check(av_buffersrc_parameters_set(src, par));
    connect_filters();
    print_audio_sink();

    check(av_opt_get_int(src, "channels", AV_OPT_SEARCH_CHILDREN, &channels));
    printf("channels option: %"PRId64"\n", channels);

    in->format      = par->format;
    in->sample_rate = par->sample_rate;
    in->nb_samples  = 16;
    check(av_channel_layout_copy(&in->ch_layout, &par->ch_layout));
    check(av_frame_get_buffer(in, 0));
    printf("add: %s\n", result(av_buffersrc_add_frame(src, in)));

    /* too late, the graph is configured for mono */
    open_graph("abuffer@in=sample_fmt=flt:sample_rate=48000:channel_layout=mono,abuffersink@out");
    check(av_buffersrc_parameters_set(src, par));
    av_frame_unref(in);
    in->format      = par->format;
    in->sample_rate = par->sample_rate;
    in->nb_samples  = 16;
    check(av_channel_layout_copy(&in->ch_layout, &par->ch_layout));
    check(av_frame_get_buffer(in, 0));
    ret = av_buffersrc_add_frame(src, in);
    printf("add after config: %s, frame %s\n", result(ret), in->buf[0] ? "kept" : "lost");

    alloc_graph();
    src = avfilter_graph_alloc_filter(graph, avfilter_get_by_name("abuffer"), "in");
    av_assert0(src);
    check(av_opt_set(src, "channels", "1", AV_OPT_SEARCH_CHILDREN));
    check(av_buffersrc_parameters_set(src, par));
    check(avfilter_init_str(src, NULL));
    check(av_opt_get_int(src, "channels", AV_OPT_SEARCH_CHILDREN, &channels));
    printf("init, parameters last: %"PRId64" channels\n", channels);

    alloc_graph();
    src = avfilter_graph_alloc_filter(graph, avfilter_get_by_name("abuffer"), "in");
    av_assert0(src);
    check(av_buffersrc_parameters_set(src, par));
    check(avfilter_init_str(src, "channel_layout=mono"));
    check(avfilter_graph_create_filter(&sink, avfilter_get_by_name("abuffersink"),
                                       "out", NULL, NULL, graph));
    connect_filters();
    printf("init, options last: ");
    print_audio_sink();
    av_free(par);
}

static void test_params_invalid(void)
{
    static const char *const args[][2] = {
        { "buffer",  "video_size=16x16:time_base=1/25"                        },
        { "buffer",  "width=16:pix_fmt=gray:time_base=1/25"                   },
        { "buffer",  "video_size=16x16:pix_fmt=gray"                          },
        { "abuffer", "sample_rate=8000:channel_layout=mono"                   },
        { "abuffer", "sample_fmt=s16:channel_layout=mono"                     },
        { "abuffer", "sample_fmt=s16:sample_rate=8000"                        },
        { "abuffer", "sample_fmt=s16:sample_rate=8000:channel_layout=mono:channels=2" },
    };

    alloc_graph();
    for (int i = 0; i < FF_ARRAY_ELEMS(args); i++) {
        int ret = avfilter_graph_create_filter(&src, avfilter_get_by_name(args[i][0]),
                                               "in", args[i][1], NULL, graph);
        printf("%s=%s: %s\n", args[i][0], args[i][1], result(ret));
    }
}

static void send_layout(AVChannelLayout layout)
{
    char before[64], after[64];
    int ret;

    av_frame_unref(in);
    in->format      = AV_SAMPLE_FMT_S16;
    in->sample_rate = 8000;
    in->ch_layout   = layout;
    in->nb_samples  = 16;
    check(av_frame_get_buffer(in, 0));
    av_channel_layout_describe(&in->ch_layout, before, sizeof(before));
    ret = av_buffersrc_write_frame(src, in);
    av_channel_layout_describe(&in->ch_layout, after, sizeof(after));
    printf("%s: %s%s", before, result(ret), strcmp(before, after) ? ", modified" : "");
    if (ret >= 0 && (ret = av_buffersink_get_frame(sink, out)) >= 0) {
        av_channel_layout_describe(&out->ch_layout, after, sizeof(after));
        printf(", out %s", after);
        av_frame_unref(out);
    }
    printf("\n");
}

static void test_unknown_layout(void)
{
    static const char *const layouts[] = { "channel_layout=stereo", "channels=2" };

    for (int i = 0; i < FF_ARRAY_ELEMS(layouts); i++) {
        char desc[256];

        snprintf(desc, sizeof(desc), "abuffer@in=sample_fmt=s16:sample_rate=8000:%s,"
                 "abuffersink@out=channel_layouts=stereo", layouts[i]);
        printf("%s\n", layouts[i]);
        open_graph(desc);
        send_layout((AVChannelLayout){ .order = AV_CHANNEL_ORDER_UNSPEC, .nb_channels = 2 });
        send_layout((AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO);
        send_layout((AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO_DOWNMIX);
        send_layout((AVChannelLayout){ .order = AV_CHANNEL_ORDER_UNSPEC, .nb_channels = 3 });
    }

    check(avfilter_graph_set_max_buffered_frames(graph, AVMEDIA_TYPE_AUDIO, 1));
    for (int i = 0; i < 2; i++) {
        int ret;

        audio_frame(16);
        in->ch_layout = (AVChannelLayout){ .order = AV_CHANNEL_ORDER_UNSPEC, .nb_channels = 2 };
        in->nb_samples = 8;
        ret = av_buffersrc_add_frame(src, in);
        printf("full queue: %s, %s\n", result(ret),
               !in->buf[0] ? "frame taken" :
               in->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC ? "layout kept" : "layout changed");
    }
}

static void print_props(void)
{
    check(av_buffersink_get_frame(sink, out));
    printf("%s %s %s %s\n", av_color_space_name(out->colorspace),
           av_color_range_name(out->color_range), av_alpha_mode_name(out->alpha_mode),
           av_chroma_location_name(out->chroma_location));
    av_frame_unref(out);
}

static void test_frame_props(void)
{
    open_graph("buffer@in=video_size=16x16:pix_fmt=yuva420p:time_base=1/25:colorspace=bt709:"
               "range=tv:alpha_mode=premultiplied:chroma_location=left,buffersink@out");
    video_frame(AV_PIX_FMT_YUVA420P, 16, 16, 0);
    add_frame(0);
    print_props();

    video_frame(AV_PIX_FMT_YUVA420P, 16, 16, 1);
    in->colorspace      = AVCOL_SPC_SMPTE170M;
    in->color_range     = AVCOL_RANGE_JPEG;
    in->alpha_mode      = AVALPHA_MODE_STRAIGHT;
    in->chroma_location = AVCHROMA_LOC_TOPLEFT;
    add_frame(0);
    print_props();
}

static void test_samples(void)
{
    open_graph("abuffer@in=" S16 ",abuffersink@out");
    for (int i = 0; i < 5; i++) {
        audio_frame(64);
        add_frame(0);
        print_out(av_buffersink_get_samples(sink, out, 100));
    }
    check(av_buffersrc_add_frame(src, NULL));
    while (print_out(av_buffersink_get_samples(sink, out, 100)) >= 0);
}

static void test_frame_size(void)
{
    create_filters("abuffer", S16 ":time_base=1/16000", "abuffersink", NULL);
    av_buffersink_set_frame_size(sink, 100);
    connect_filters();
    audio_frame(250);
    in->duration = 500;
    add_frame(0);
    while (get_frame(0) >= 0);
    av_buffersink_set_frame_size(sink, 20);
    while (get_frame(0) >= 0);
    check(av_buffersrc_add_frame(src, NULL));
    while (get_frame(0) >= 0);
}

static void test_push(void)
{
    open_graph(VIDEO ",null,buffersink@out");
    gray_frame(0);
    add_frame(0);
    get_frame(AV_BUFFERSINK_FLAG_NO_REQUEST);
    get_frame(0);
    gray_frame(1);
    add_frame(AV_BUFFERSRC_FLAG_PUSH);
    get_frame(AV_BUFFERSINK_FLAG_NO_REQUEST);
}

static void test_ebur128_push_eof(void)
{
    int ret;

    open_graph("abuffer@in=sample_fmt=dbl:sample_rate=8000:channel_layout=mono,"
               "ebur128=metadata=1,abuffersink@out");
    in->format      = AV_SAMPLE_FMT_DBL;
    in->sample_rate = 8000;
    in->ch_layout   = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;
    in->nb_samples  = 800;
    in->pts         = 0;
    check(av_frame_get_buffer(in, 0));
    memset(in->data[0], 0, in->nb_samples * sizeof(double));
    add_frame(0);
    check(av_buffersrc_close(src, 800, AV_BUFFERSRC_FLAG_PUSH));

    check(av_buffersink_get_frame_flags(sink, out, AV_BUFFERSINK_FLAG_NO_REQUEST));
    printf("get: pts %s samples %d\n", av_ts2str(out->pts), out->nb_samples);
    av_frame_unref(out);
    ret = av_buffersink_get_frame_flags(sink, out, AV_BUFFERSINK_FLAG_NO_REQUEST);
    printf("get: %s\n", result(ret));
}

static void test_requests(void)
{
    open_graph(VIDEO ",buffersink@out");
    for (int i = 0; i < 2; i++) {
        get_frame(0);
        printf("failed requests: %u\n", av_buffersrc_get_nb_failed_requests(src));
    }
    gray_frame(0);
    add_frame(0);
    printf("after a frame: %u\n", av_buffersrc_get_nb_failed_requests(src));
}

static void test_sink_video(void)
{
    static const char *const opts[] = {
        "pixel_formats=gray,yuv420p",
        "pixel_formats=yuv444p,yuv422p",
        "colorspaces=9,5",   // bt2020nc, bt470bg
        "colorranges=2",     // pc
        "chromalocations=3", // topleft
    };

    for (int i = 0; i < FF_ARRAY_ELEMS(opts); i++) {
        printf("%s: ", opts[i]);
        create_filters("buffer", YUV, "buffersink", opts[i]);
        connect_filters();
        print_video_sink();
    }
}

static void test_sink_audio(void)
{
    static const char *const opts[] = {
        "sample_formats=flt,s16",
        "sample_formats=u8,s32",
        "samplerates=44100,8000",
        "samplerates=48000",
        "channel_layouts=stereo,mono",
        "channel_layouts=5.1,stereo",
    };

    for (int i = 0; i < FF_ARRAY_ELEMS(opts); i++) {
        printf("%s: ", opts[i]);
        create_filters("abuffer", S16, "abuffersink", opts[i]);
        connect_filters();
        print_audio_sink();
    }
}

static const struct {
    const char *name;
    void (*run)(void);
} tests[] = {
    { "status",         test_status         },
    { "rejected",       test_rejected       },
    { "full-queue",     test_full_queue     },
    { "writable",       test_writable       },
    { "refs",           test_refs           },
    { "eof-pts",        test_eof_pts        },
    { "params-video",   test_params_video   },
    { "params-audio",   test_params_audio   },
    { "params-invalid", test_params_invalid },
    { "unknown-layout", test_unknown_layout },
    { "frame-props",    test_frame_props    },
    { "samples",        test_samples        },
    { "frame-size",     test_frame_size     },
    { "push",           test_push           },
    { "ebur128-push-eof", test_ebur128_push_eof },
    { "requests",       test_requests       },
    { "sink-video",     test_sink_video     },
    { "sink-audio",     test_sink_audio     },
};

int main(int argc, char **argv)
{
    int i;

    for (i = 0; i < FF_ARRAY_ELEMS(tests); i++)
        if (argc == 2 && !strcmp(argv[1], tests[i].name))
            break;
    if (i == FF_ARRAY_ELEMS(tests)) {
        fprintf(stderr, "usage: %s <test>\n", argv[0]);
        return 1;
    }

    in  = av_frame_alloc();
    out = av_frame_alloc();
    av_assert0(in && out);
    tests[i].run();
    av_frame_free(&in);
    av_frame_free(&out);
    avfilter_graph_free(&graph);
    return 0;
}
