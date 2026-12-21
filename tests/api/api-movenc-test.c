/*
 * Copyright (c) 2015 Martin Storsjo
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

#include "config.h"

#include "libavutil/adler32.h"
#include "libavutil/channel_layout.h"
#include "libavutil/file.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mathematics.h"
#include "libavutil/md5.h"
#include "libavutil/mem.h"

#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"

#include <stdio.h>

#if HAVE_UNISTD_H
#include <unistd.h>
#endif

#if !HAVE_GETOPT
#include "compat/getopt.c"
#endif

#define HASH_SIZE 16

static const uint8_t h264_extradata[] = {
    0x01, 0x4d, 0x40, 0x1e, 0xff, 0xe1, 0x00, 0x02, 0x67, 0x4d, 0x01, 0x00, 0x02, 0x68, 0xef
};
static const uint8_t aac_extradata[] = {
    0x12, 0x10
};


static const char *format = "mp4";
static AVFormatContext *ctx;
static uint8_t iobuf[32768];
static AVDictionary *opts;

static int write_file;
static const char *out_path;
static const char *cur_name;
static FILE* out;
static int out_size;
static struct AVMD5* md5;
static uint8_t hash[HASH_SIZE];

static AVPacket *pkt;
static AVStream *video_st, *audio_st, *id3_st;
static int64_t audio_dts, video_dts;

static int bframes;
static int64_t duration;
static int64_t audio_duration;
static int frames;
static int gop_size;
static int64_t next_p_pts;
static enum AVPictureType last_picture;
static int skip_write;
static int skip_write_audio;
static int clear_duration;
static int force_iobuf_size;
static int do_interleave;
static int fake_pkt_duration;

static int num_warnings;

static int check_faults;


static void count_warnings(void *avcl, int level, const char *fmt, va_list vl)
{
    if (level == AV_LOG_WARNING)
        num_warnings++;
}

static void init_count_warnings(void)
{
    av_log_set_callback(count_warnings);
    num_warnings = 0;
}

static void reset_count_warnings(void)
{
    av_log_set_callback(av_log_default_callback);
    printf("%s warnings: %d\n", cur_name, num_warnings);
}

static int io_write(void *opaque, const uint8_t *buf, int size)
{
    out_size += size;
    av_md5_update(md5, buf, size);
    if (out)
        fwrite(buf, 1, size, out);
    return size;
}

static int io_write_data_type(void *opaque, const uint8_t *buf, int size,
                              enum AVIODataMarkerType type, int64_t time)
{
    char timebuf[30], content[5] = { 0 };
    const char *str;
    switch (type) {
    case AVIO_DATA_MARKER_HEADER:         str = "header";   break;
    case AVIO_DATA_MARKER_SYNC_POINT:     str = "sync";     break;
    case AVIO_DATA_MARKER_BOUNDARY_POINT: str = "boundary"; break;
    case AVIO_DATA_MARKER_UNKNOWN:        str = "unknown";  break;
    case AVIO_DATA_MARKER_TRAILER:        str = "trailer";  break;
    default:                              str = "unknown";  break;
    }
    if (time == AV_NOPTS_VALUE)
        snprintf(timebuf, sizeof(timebuf), "nopts");
    else
        snprintf(timebuf, sizeof(timebuf), "%"PRId64, time);
    // There can be multiple header/trailer callbacks, only log the box type
    // for header at out_size == 0
    if (type != AVIO_DATA_MARKER_UNKNOWN &&
        type != AVIO_DATA_MARKER_TRAILER &&
        (type != AVIO_DATA_MARKER_HEADER || out_size == 0) &&
        size >= 8)
        memcpy(content, &buf[4], 4);
    else
        snprintf(content, sizeof(content), "-");
    printf("write_data len %d, time %s, type %s atom %s\n", size, timebuf, str, content);
    return io_write(opaque, buf, size);
}

static void check_func(int value, int line, const char *msg, ...);
#define check(value, ...) check_func(value, __LINE__, __VA_ARGS__)

static int write_subtitle_fragment_packet(AVFormatContext *s, int stream_index,
                                          int64_t pts, int duration)
{
    AVPacket *packet = av_packet_alloc();
    int ret;

    if (!packet)
        return AVERROR(ENOMEM);
    ret = av_new_packet(packet, stream_index ? 9600 : 3);
    if (ret >= 0) {
        memset(packet->data, 0, packet->size);
        if (!stream_index) {
            packet->data[1] = 1;
            packet->data[2] = pts ? 'B' : 'A';
        }
        packet->stream_index = stream_index;
        packet->pts = packet->dts = pts;
        packet->duration = duration;
        packet->flags = AV_PKT_FLAG_KEY;
        ret = av_write_frame(s, packet);
    }
    av_packet_free(&packet);
    return ret;
}

static void test_subtitle_fragment(const char *path, int explicit_flush)
{
    static const uint8_t tx3g[] = {
        0x00, 0x00, 0x00, 0x00, 0x01, 0xff, 0x00, 0x00,
        0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x10, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00,
        0x00, 0x12, 0x66, 0x74, 0x61, 0x62, 0x00, 0x01,
        0x00, 0x01, 0x05, 0x41, 0x72, 0x69, 0x61, 0x6c,
    };
    AVFormatContext *output = NULL, *input = NULL;
    AVStream *subtitle, *audio;
    AVDictionary *options = NULL;
    AVPacket *packet = NULL;
    int ret, subtitle_index, found_b = 0;

    ret = avformat_alloc_output_context2(&output, NULL, "mp4", path);
    if (ret < 0 || !output)
        goto fail;
    subtitle = avformat_new_stream(output, NULL);
    audio = avformat_new_stream(output, NULL);
    if (!subtitle || !audio)
        goto fail;
    subtitle_index = subtitle->index;

    subtitle->codecpar->codec_type = AVMEDIA_TYPE_SUBTITLE;
    subtitle->codecpar->codec_id = AV_CODEC_ID_MOV_TEXT;
    subtitle->time_base = (AVRational){ 1, 1000000 };
    subtitle->codecpar->extradata = av_mallocz(sizeof(tx3g) + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!subtitle->codecpar->extradata)
        goto fail;
    memcpy(subtitle->codecpar->extradata, tx3g, sizeof(tx3g));
    subtitle->codecpar->extradata_size = sizeof(tx3g);

    audio->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    audio->codecpar->codec_id = AV_CODEC_ID_PCM_S16LE;
    audio->codecpar->sample_rate = 48000;
    audio->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;
    audio->time_base = (AVRational){ 1, 48000 };

    if (av_dict_set(&options, "movflags", "empty_moov+default_base_moof", 0) < 0 ||
        av_dict_set(&options, "frag_duration", "5000000", 0) < 0 ||
        avio_open(&output->pb, path, AVIO_FLAG_WRITE) < 0 ||
        avformat_write_header(output, &options) < 0)
        goto fail;
    av_dict_free(&options);

    ret = write_subtitle_fragment_packet(output, subtitle_index, 0, 4000000);
    if (ret < 0)
        goto fail;
    for (int i = 0; i < 90; i++) {
        if (explicit_flush && i == 50 && av_write_frame(output, NULL) < 0)
            goto fail;
        if (i == 60 &&
            (ret = write_subtitle_fragment_packet(output, subtitle_index,
                                                  6000000, 1000000)) < 0)
            goto fail;
        if ((ret = write_subtitle_fragment_packet(output, audio->index,
                                                  i * 4800, 4800)) < 0)
            goto fail;
    }
    if (av_write_trailer(output) < 0)
        goto fail;
    if (avio_closep(&output->pb) < 0)
        goto fail;
    avformat_free_context(output);
    output = NULL;

    if (avformat_open_input(&input, path, NULL, NULL) < 0)
        goto fail;
    packet = av_packet_alloc();
    if (!packet)
        goto fail;
    while ((ret = av_read_frame(input, packet)) >= 0) {
        if (packet->stream_index == subtitle_index &&
            packet->size >= 3 && packet->data[2] == 'B') {
            check(packet->pts == 6000000 && packet->dts == 6000000 &&
                  packet->duration == 1000000,
                  "Fragmented subtitle B has unexpected timestamps: "
                  "pts=%"PRId64" dts=%"PRId64" duration=%"PRId64,
                  packet->pts, packet->dts, packet->duration);
            found_b++;
        }
        av_packet_unref(packet);
    }
    check(ret == AVERROR_EOF, "Failed to read fragmented subtitle file");
    check(found_b == 1, "Expected one subtitle B packet, found %d", found_b);

end:
    av_packet_free(&packet);
    avformat_close_input(&input);
    if (output) {
        avio_closep(&output->pb);
        avformat_free_context(output);
    }
    av_dict_free(&options);
    remove(path);
    return;

fail:
    check(0, "Failed to create or read fragmented subtitle test file");
    goto end;
}

static void init_out(const char *name)
{
    char buf[100];
    cur_name = name;
    snprintf(buf, sizeof(buf), "%s.%s", cur_name, format);

    av_md5_init(md5);
    if (write_file) {
        out = fopen(buf, "wb");
        if (!out)
            perror(buf);
    }
    out_size = 0;
}

static void close_out(void)
{
    int i;
    av_md5_final(md5, hash);
    for (i = 0; i < HASH_SIZE; i++)
        printf("%02x", hash[i]);
    printf(" %d %s\n", out_size, cur_name);
    if (out)
        fclose(out);
    out = NULL;
}

static void check_func(int value, int line, const char *msg, ...)
{
    if (!value) {
        va_list ap;
        va_start(ap, msg);
        printf("%d: ", line);
        vprintf(msg, ap);
        printf("\n");
        check_faults++;
        va_end(ap);
    }
}

static void test_mp4_only_tags(const char *muxer)
{
    const AVOutputFormat *fmt = av_guess_format(muxer, NULL, NULL);

    if (!fmt)
        return;
    check(!avformat_query_codec(fmt, AV_CODEC_ID_FLAC, FF_COMPLIANCE_NORMAL),
          "%s should not advertise FLAC", muxer);
    check(!avformat_query_codec(fmt, AV_CODEC_ID_OPUS, FF_COMPLIANCE_NORMAL),
          "%s should not advertise Opus", muxer);
}

static void test_audio_tag(const char *muxer, enum AVCodecID id, int compliance,
                           const char *input, const char *expected)
{
    AVFormatContext *s;
    AVStream *st;
    uint8_t *buf;

    if (avformat_alloc_output_context2(&s, NULL, muxer, NULL) < 0 ||
        avio_open_dyn_buf(&s->pb) < 0 || !(st = avformat_new_stream(s, NULL)))
        exit(1);

    s->strict_std_compliance = compliance;
    st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    st->codecpar->codec_id = id;
    st->codecpar->sample_rate = 48000;
    st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO;
    st->codecpar->frame_size = 960;
    st->codecpar->codec_tag = AV_RL32(input);
    check(avformat_init_output(s, NULL) >= 0, "%s: failed to initialize %s", muxer, input);
    check(st->codecpar->codec_tag == AV_RL32(expected),
          "%s: expected %s for %s, got %s", muxer, expected, input,
          av_fourcc2str(st->codecpar->codec_tag));

    avio_close_dyn_buf(s->pb, &buf);
    av_free(buf);
    avformat_free_context(s);
}

static void init_fps(int bf, int audio_preroll, int fps, int id3)
{
    AVStream *st;
    int iobuf_size = force_iobuf_size ? force_iobuf_size : sizeof(iobuf);
    if (avformat_alloc_output_context2(&ctx, NULL, format, out_path) < 0)
        exit(1);
    if (out_path) {
        // A real file, as global_sidx seeks and reopens the output
        if (avio_open(&ctx->pb, out_path, AVIO_FLAG_WRITE) < 0)
            exit(1);
    } else {
        ctx->pb = avio_alloc_context(iobuf, iobuf_size, 1, NULL, NULL, io_write, NULL);
        if (!ctx->pb)
            exit(1);
        ctx->pb->write_data_type = io_write_data_type;
    }
    ctx->flags |= AVFMT_FLAG_BITEXACT;

    st = avformat_new_stream(ctx, NULL);
    if (!st)
        exit(1);
    st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    st->codecpar->codec_id = AV_CODEC_ID_H264;
    st->codecpar->width = 640;
    st->codecpar->height = 480;
    st->time_base.num = 1;
    st->time_base.den = 30;
    st->codecpar->extradata_size = sizeof(h264_extradata);
    st->codecpar->extradata = av_mallocz(st->codecpar->extradata_size + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!st->codecpar->extradata)
        exit(1);
    memcpy(st->codecpar->extradata, h264_extradata, sizeof(h264_extradata));
    video_st = st;

    st = avformat_new_stream(ctx, NULL);
    if (!st)
        exit(1);
    st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    st->codecpar->codec_id = AV_CODEC_ID_AAC;
    st->codecpar->sample_rate = 44100;
    st->codecpar->frame_size = 1024;
    st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO;
    st->time_base.num = 1;
    st->time_base.den = 44100;
    st->codecpar->extradata_size = sizeof(aac_extradata);
    st->codecpar->extradata = av_mallocz(st->codecpar->extradata_size + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!st->codecpar->extradata)
        exit(1);
    memcpy(st->codecpar->extradata, aac_extradata, sizeof(aac_extradata));
    audio_st = st;

    if (id3) {
        st = avformat_new_stream(ctx, NULL);
        if (!st)
            exit(1);
        st->codecpar->codec_type = AVMEDIA_TYPE_DATA;
        st->codecpar->codec_id = AV_CODEC_ID_TIMED_ID3;
        st->time_base.num = 1;
        st->time_base.den = 1000;
        id3_st = st;
    }

    if (avformat_write_header(ctx, &opts) < 0)
        exit(1);
    av_dict_free(&opts);

    frames = 0;
    gop_size = 30;
    duration = video_st->time_base.den / fps;
    audio_duration = (long long)audio_st->codecpar->frame_size *
                     audio_st->time_base.den / audio_st->codecpar->sample_rate;
    if (audio_preroll)
        audio_preroll = 2 * audio_duration;

    bframes = bf;
    video_dts = bframes ? -duration : 0;
    audio_dts = -audio_preroll;
}

static void init(int bf, int audio_preroll)
{
    init_fps(bf, audio_preroll, 30, 0);
}

static void mux_frames(int n, int c)
{
    int end_frames = frames + n;
    while (1) {
        uint8_t pktdata[8] = { 0 };
        av_packet_unref(pkt);

        if (av_compare_ts(audio_dts, audio_st->time_base, video_dts, video_st->time_base) < 0) {
            pkt->dts = pkt->pts = audio_dts;
            pkt->stream_index = 1;
            pkt->duration = audio_duration;
            pkt->flags |= AV_PKT_FLAG_KEY;
            audio_dts += audio_duration;
        } else {
            if (frames == end_frames)
                break;
            pkt->dts = video_dts;
            pkt->stream_index = 0;
            pkt->duration = duration;
            if ((frames % gop_size) == 0) {
                pkt->flags |= AV_PKT_FLAG_KEY;
                last_picture = AV_PICTURE_TYPE_I;
                pkt->pts = pkt->dts + duration;
                video_dts = pkt->pts;
            } else {
                if (last_picture == AV_PICTURE_TYPE_P) {
                    last_picture = AV_PICTURE_TYPE_B;
                    pkt->pts = pkt->dts;
                    video_dts = next_p_pts;
                } else {
                    last_picture = AV_PICTURE_TYPE_P;
                    if (((frames + 1) % gop_size) == 0) {
                        pkt->pts = pkt->dts + duration;
                        video_dts = pkt->pts;
                    } else {
                        next_p_pts = pkt->pts = pkt->dts + 2 * duration;
                        video_dts += duration;
                    }
                }
            }
            if (!bframes)
                pkt->pts = pkt->dts;
            if (fake_pkt_duration)
                pkt->duration = fake_pkt_duration;
            frames++;
        }

        if (clear_duration)
            pkt->duration = 0;
        AV_WB32(pktdata + 4, pkt->pts);
        pkt->data = pktdata;
        pkt->size = 8;
        if (skip_write)
            continue;
        if (skip_write_audio && pkt->stream_index == 1)
            continue;

        if (c) {
            pkt->pts += (1LL<<32);
            pkt->dts += (1LL<<32);
        }

        if (do_interleave)
            av_interleaved_write_frame(ctx, pkt);
        else
            av_write_frame(ctx, pkt);
    }
}

static void mux_id3(void)
{
    uint8_t pktdata[8] = { 0 };
    av_packet_unref(pkt);

    pkt->dts = pkt->pts = av_rescale_q(video_dts + (bframes ? duration : 0),
                                       video_st->time_base, id3_st->time_base);
    pkt->stream_index = id3_st->index;
    pkt->duration = 0;

    AV_WB32(pktdata + 4, pkt->pts);
    pkt->data = pktdata;
    pkt->size = 8;

    av_write_frame(ctx, pkt);
}

static void mux_raw(int stream_index, int64_t dts, int64_t pkt_duration)
{
    uint8_t pktdata[8] = { 0 };
    av_packet_unref(pkt);

    pkt->dts = pkt->pts = dts;
    pkt->stream_index = stream_index;
    pkt->duration = pkt_duration;
    pkt->flags |= AV_PKT_FLAG_KEY;

    AV_WB32(pktdata + 4, pkt->pts);
    pkt->data = pktdata;
    pkt->size = 8;

    av_interleaved_write_frame(ctx, pkt);
}

static void mux_gops(int n)
{
    mux_frames(gop_size * n, 0);
}

static void skip_gops(int n)
{
    skip_write = 1;
    mux_gops(n);
    skip_write = 0;
}

static void signal_init_ts(void)
{
    av_packet_unref(pkt);

    pkt->stream_index = 0;
    pkt->dts = video_dts;
    pkt->pts = 0;
    av_write_frame(ctx, pkt);

    pkt->stream_index = 1;
    pkt->dts = pkt->pts = audio_dts;
    av_write_frame(ctx, pkt);
}

static void finish(void)
{
    check(av_write_trailer(ctx) >= 0, "Failed to write trailer");
    if (out_path)
        avio_closep(&ctx->pb);
    else
        avio_context_free(&ctx->pb);
    avformat_free_context(ctx);
    ctx = NULL;
}

// Inserting a global sidx shifts all fragments; check that every packet
// still reads back the payload mux_frames() wrote, its pts.
static void test_global_sidx(const char *movflags)
{
    AVFormatContext *ic = NULL;
    int ret, count = 0, wrong = 0;

    av_dict_set(&opts, "movflags", movflags, 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    mux_gops(2);
    finish();

    ret = avformat_open_input(&ic, out_path, NULL, NULL);
    while (ret >= 0 && (ret = av_read_frame(ic, pkt)) >= 0) {
        wrong += pkt->size != 8 || AV_RB32(pkt->data + 4) != pkt->pts;
        count++;
        av_packet_unref(pkt);
    }
    printf("%s: %d packets, %d wrong, eof=%d\n",
           movflags, count, wrong, ret == AVERROR_EOF);
    avformat_close_input(&ic);
}

/* Trim a packet under a second AAC description, with and without a switch. */
static void test_aac_stsd(int change)
{
    AVFormatContext *ic = NULL;
    uint8_t *config;
    const uint8_t *trim;

    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    if (av_new_packet(pkt, 6) < 0)
        exit(1);
    memcpy(pkt->data, "\x21\x10\x04\x60\x8c\x1c", 6);
    pkt->stream_index = audio_st->index;
    pkt->pts = pkt->dts = 0;
    if (change) {
        uint8_t *sd;

        pkt->duration = 1024;
        check(av_write_frame(ctx, pkt) >= 0, "Failed to write initial AAC packet");
        pkt->pts = pkt->dts = 1024;
        sd = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);
        if (!sd)
            exit(1);
        AV_WL32(sd + 4, 524);
    }
    config = av_packet_new_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA, 2);
    if (!config)
        exit(1);
    AV_WB16(config, change ? 0x1390 : 0x1190); // 22050 or 48000 Hz
    pkt->duration = change ? 2048 : 441;
    check(av_write_frame(ctx, pkt) >= 0, "Failed to write AAC packet");
    av_packet_unref(pkt);
    finish();

    if (avformat_open_input(&ic, out_path, NULL, NULL) < 0 || av_read_frame(ic, pkt) < 0)
        exit(1);
    if (change) {
        av_packet_unref(pkt);
        if (av_read_frame(ic, pkt) < 0)
            exit(1);
    }
    trim = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, NULL);
    printf("rate=%d duration=%"PRId64" discard=%u\n",
           ic->streams[pkt->stream_index]->codecpar->sample_rate, pkt->duration,
           trim ? AV_RL32(trim + 4) : 0);
    av_packet_unref(pkt);
    avformat_close_input(&ic);
}

typedef struct DirectInput {
    const uint8_t *data;
    size_t size, pos, split;
} DirectInput;

static int read_direct(void *opaque, uint8_t *buf, int size)
{
    DirectInput *input = opaque;
    size_t end = input->pos < input->split ? input->split : input->size;

    if (input->pos == end)
        return AVERROR_EOF;
    size = FFMIN(size, end - input->pos);
    memcpy(buf, input->data + input->pos, size);
    input->pos += size;
    return size;
}

static int test_direct_mov(const char *path)
{
    DirectInput input = { 0 };
    AVFormatContext *demuxer = NULL;
    const AVCodecParameters *par;
    AVCodecContext *decoder = NULL;
    AVIOContext *io = NULL;
    AVFrame *frame = NULL;
    AVPacket *packet = NULL;
    uint8_t *data = NULL, *buffer = NULL;
    AVAdler luma = 0;
    int ret = 1;

    if (av_file_map(path, &data, &input.size, 0, NULL) < 0)
        goto done;
    input.data = data;
    for (size_t i = 0; i + 94 <= input.size; i++) {
        if (AV_RB32(data + i) == MKBETAG('s', 't', 's', 'd') &&
            AV_RB32(data + i + 16) == MKBETAG('m', 'p', '4', 'v')) {
            /* First entry starts at i + 12, and its compressor name at +50. */
            input.split = i + 12 + 50 + 16;
            break;
        }
    }
    buffer = av_malloc(32768);
    if (!input.split || !buffer)
        goto done;
    io = avio_alloc_context(buffer, 32768, 0, &input, read_direct, NULL, NULL);
    if (!io)
        goto done;
    buffer = NULL;
    io->direct = 1;
    demuxer = avformat_alloc_context();
    decoder = avcodec_alloc_context3(NULL);
    frame = av_frame_alloc();
    packet = av_packet_alloc();
    if (!demuxer || !decoder || !frame || !packet)
        goto done;
    demuxer->pb = io;
    if (avformat_open_input(&demuxer, NULL, av_find_input_format("mov"), NULL) < 0 ||
        demuxer->nb_streams != 1)
        goto done;
    par = demuxer->streams[0]->codecpar;
    /* Bitexact encoding omits the encoder version string from the config. */
    if (par->extradata_size != 30 ||
        av_adler32_update(0, par->extradata, par->extradata_size) != 0x42cd048e ||
        avcodec_parameters_to_context(decoder, par) < 0 ||
        avcodec_open2(decoder, avcodec_find_decoder(AV_CODEC_ID_MPEG4), NULL) < 0 ||
        av_read_frame(demuxer, packet) < 0 || avcodec_send_packet(decoder, packet) < 0 ||
        avcodec_receive_frame(decoder, frame) < 0)
        goto done;
    if (frame->width != 32 || frame->height != 32 ||
        frame->format != AV_PIX_FMT_YUV420P)
        goto done;
    for (int y = 0; y < frame->height; y++)
        luma = av_adler32_update(luma, frame->data[0] + y * frame->linesize[0],
                                 frame->width);
    ret = luma != 0x27804000;

done:
    av_packet_free(&packet);
    av_frame_free(&frame);
    avcodec_free_context(&decoder);
    avformat_close_input(&demuxer);
    if (io)
        av_freep(&io->buffer);
    avio_context_free(&io);
    av_free(buffer);
    av_file_unmap(data, input.size);
    if (ret)
        fprintf(stderr, "direct MOV read did not preserve MPEG-4 configuration and pixels\n");
    return ret;
}

static void test_failed_staged_moof(void)
{
    uint8_t data[8 + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };
    int ret, failed_size;

    init_out("failed-staged-moof");
    av_dict_set(&opts, "movflags", "+empty_moov+dash+frag_custom", 0);
    av_dict_set(&opts, "encryption_scheme", "cenc-aes-ctr", 0);
    av_dict_set(&opts, "encryption_key", "00112233445566778899aabbccddeeff", 0);
    av_dict_set(&opts, "encryption_kid", "00112233445566778899aabbccddeeff", 0);
    init(0, 0);
    for (int i = 0; i < 5000; i++) {
        av_packet_unref(pkt);
        pkt->data = data;
        pkt->size = 8;
        pkt->flags = AV_PKT_FLAG_KEY;
        pkt->stream_index = audio_st->index;
        pkt->duration = audio_duration;
        pkt->pts = pkt->dts = i * audio_duration;
        check(av_write_frame(ctx, pkt) >= 0, "Failed to buffer an audio packet");
    }
    av_packet_unref(pkt);

    // Limit growth of the staged moof (40,000 bytes of IVs alone).
    av_max_alloc(16000);
    ret = av_write_frame(ctx, NULL);
    av_max_alloc(INT_MAX);
    check(ret == AVERROR(ENOMEM), "Expected ENOMEM from the staged moof, got %d", ret);
    failed_size = out_size;
    ret = av_write_trailer(ctx);
    check(ret == AVERROR(ENOMEM), "Expected the trailer to retain ENOMEM, got %d", ret);
    check(out_size == failed_size, "Trailer wrote data after the failed flush");
    avio_context_free(&ctx->pb);
    avformat_free_context(ctx);
    ctx = NULL;
    close_out();
}

// A CTR sample with 40 NAL units has a 250-byte auxiliary record.
// The next sample needs 256 bytes. Reject it without committing its data.
static void test_saiz_limit(void)
{
    static const char key[] = "00112233445566778899aabbccddeeff";
    static const uint8_t filler[] = { 0, 0, 0, 2, 0x0c, 0x80 };
    uint8_t data[41 * sizeof(filler) + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };
    const int accepted_size = 40 * sizeof(filler);
    AVFormatContext *ic = NULL;
    int ret;

    for (int i = 0; i < 41; i++)
        memcpy(data + i * sizeof(filler), filler, sizeof(filler));
    av_dict_set(&opts, "encryption_scheme", "cenc-aes-ctr", 0);
    av_dict_set(&opts, "encryption_key", key, 0);
    av_dict_set(&opts, "encryption_kid", key, 0);
    init(0, 0);
    pkt->data = data;
    pkt->size = accepted_size;
    pkt->flags = AV_PKT_FLAG_KEY;
    pkt->duration = duration;
    pkt->pts = pkt->dts = 0;
    check(av_write_frame(ctx, pkt) >= 0, "Failed to write the 40-NAL sample");
    pkt->pts = pkt->dts = duration;
    pkt->size += sizeof(filler);
    check(av_write_frame(ctx, pkt) == AVERROR_INVALIDDATA, "Expected the 41-NAL sample to be rejected");
    av_packet_unref(pkt);
    finish();

    av_dict_set(&opts, "decryption_key", key, 0);
    ret = avformat_open_input(&ic, out_path, NULL, &opts);
    av_dict_free(&opts);
    check(ret >= 0, "Could not reopen the finalized MP4");
    if (ret >= 0) {
        ret = av_read_frame(ic, pkt);
        check(ret >= 0 && pkt->size == accepted_size && !memcmp(pkt->data, data, accepted_size),
              "The previously accepted sample did not decrypt correctly");
        av_packet_unref(pkt);
        check(av_read_frame(ic, pkt) == AVERROR_EOF, "Unexpected packet after the accepted sample");
        avformat_close_input(&ic);
    }
}

// A CTR sample with 40 NAL units has a 250-byte auxiliary record.
// The next sample needs 256 bytes. Accept if use_saiz_versions is set.
static void test_use_saiz_versions(void)
{
    static const char key[] = "00112233445566778899aabbccddeeff";
    static const uint8_t filler[] = { 0, 0, 0, 2, 0x0c, 0x80 };
    uint8_t data[41 * sizeof(filler) + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };
    const int accepted_size = 40 * sizeof(filler);
    AVFormatContext *ic = NULL;
    int ret;

    for (int i = 0; i < 41; i++)
        memcpy(data + i * sizeof(filler), filler, sizeof(filler));
    av_dict_set(&opts, "allow_saiz_version", "1", 0);
    av_dict_set(&opts, "encryption_scheme", "cenc-aes-ctr", 0);
    av_dict_set(&opts, "encryption_key", key, 0);
    av_dict_set(&opts, "encryption_kid", key, 0);
    init(0, 0);
    pkt->data = data;
    pkt->size = accepted_size;
    pkt->flags = AV_PKT_FLAG_KEY;
    pkt->duration = duration;
    pkt->pts = pkt->dts = 0;
    check(av_write_frame(ctx, pkt) >= 0, "Failed to write the 40-NAL sample");
    pkt->pts = pkt->dts = duration;
    pkt->size += sizeof(filler);
    check(av_write_frame(ctx, pkt) >= 0, "Expected the 41-NAL sample to be written correctly");
    av_packet_unref(pkt);
    finish();

    av_dict_set(&opts, "decryption_key", key, 0);
    ret = avformat_open_input(&ic, out_path, NULL, &opts);
    av_dict_free(&opts);
    check(ret >= 0, "Could not reopen the finalized MP4");
    if (ret >= 0) {
        ret = av_read_frame(ic, pkt);
        check(ret >= 0 && pkt->size == accepted_size && !memcmp(pkt->data, data, accepted_size),
              "The previously accepted sample did not decrypt correctly");
        av_packet_unref(pkt);
        ret = av_read_frame(ic, pkt);
        av_log(NULL, AV_LOG_ERROR, "%d\n", pkt->size);
        check(ret >= 0 && pkt->size == (accepted_size + sizeof(filler)) && !memcmp(pkt->data, data, accepted_size + sizeof(filler)),
              "The previously accepted sample did not decrypt correctly %d %d", pkt->size, accepted_size);
        avformat_close_input(&ic);
    }
}

// A black 16x16 IDR picture followed by a one-byte EOS or EOSTREAM NAL.
// With two-byte lengths the splitter stops before this three-byte unit.
static void test_h264_tail(const char *scheme, const char *cenc_version)
{
    static const char key[] = "00112233445566778899aabbccddeeff";
    static const uint8_t avcc[] = {
        1, 0x42, 0xc0, 0x0a, 0xfd, 0xe1, 0, 19,
        0x67, 0x42, 0xc0, 0x0a, 0xdd, 0xe8, 0x40, 0, 0, 3,
        0, 0x40, 0, 0, 0x0c, 0xa3, 0xc4, 0x89, 0xe0,
        1, 0, 4, 0x68, 0xce, 0x0f, 0xc8,
    };
    uint8_t data[15 + AV_INPUT_BUFFER_PADDING_SIZE] = {
        0, 10, 0x65, 0x88, 0x84, 0x3a, 0x26, 0x28, 0, 9, 2, 0xe0, 0, 1, 10
    };
    AVFormatContext *ic = NULL;
    AVStream *st;

    if (avformat_alloc_output_context2(&ctx, NULL, "mp4", out_path) < 0 ||
        avio_open(&ctx->pb, out_path, AVIO_FLAG_WRITE) < 0)
        exit(1);
    ctx->flags |= AVFMT_FLAG_BITEXACT;
    st = avformat_new_stream(ctx, NULL);
    if (!st)
        exit(1);
    st->time_base = (AVRational){ 1, 25 };
    st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    st->codecpar->codec_id = AV_CODEC_ID_H264;
    st->codecpar->width = st->codecpar->height = 16;
    st->codecpar->extradata = av_mallocz(sizeof(avcc) + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!st->codecpar->extradata)
        exit(1);
    memcpy(st->codecpar->extradata, avcc, sizeof(avcc));
    st->codecpar->extradata_size = sizeof(avcc);
    av_dict_set(&opts, "encryption_scheme", scheme, 0);
    av_dict_set(&opts, "encryption_version", cenc_version, 0);
    av_dict_set(&opts, "encryption_key", key, 0);
    av_dict_set(&opts, "encryption_kid", key, 0);
    if (avformat_write_header(ctx, &opts) < 0)
        exit(1);
    av_dict_free(&opts);
    pkt->data = data;
    pkt->size = 15;
    pkt->flags = AV_PKT_FLAG_KEY;
    pkt->duration = st->time_base.den / 25;
    for (int i = 0; i < 2; i++) {
        data[14] = 10 + i;
        pkt->pts = pkt->dts = i * pkt->duration;
        check(av_write_frame(ctx, pkt) >= 0, "Failed to write terminal NAL");
    }
    // A truncated length field, a zero length and a truncated payload.
    for (int i = 0; i < 3; i++) {
        pkt->size = i ? 15 : 13;
        data[13] = i == 2 ? 2 : 0;
        data[14] = i ? 10 : 0;
        pkt->pts = pkt->dts = (2 + i) * pkt->duration;
        check(av_write_frame(ctx, pkt) == AVERROR_INVALIDDATA,
              "Accepted incomplete terminal NAL %d", i);
    }
    data[13] = 1;
    av_packet_unref(pkt);
    finish();

    av_dict_set(&opts, "decryption_key", key, 0);
    if (avformat_open_input(&ic, out_path, NULL, &opts) < 0)
        exit(1);
    av_dict_free(&opts);
    for (int i = 0; i < 2; i++) {
        data[14] = 10 + i;
        check(av_read_frame(ic, pkt) >= 0 && pkt->size == 15 &&
              !memcmp(pkt->data, data, 15), "Wrong packet with terminal NAL %d", 10 + i);
        av_packet_unref(pkt);
    }
    check(av_read_frame(ic, pkt) == AVERROR_EOF, "Unexpected packet after terminal NALs");
    avformat_close_input(&ic);
}

static void help(void)
{
    printf("movenc-test [-w] [-s file] [-r file] [-a file] [-e file] [-v file] [-t file] [-n file]\n"
           "-n file     check encrypted H.264 short terminal NALs\n"
           "-e file     check encrypted output after an oversized saiz entry\n"
           "-v file     check encrypted output after an saiz entry greater than 255 with use_saiz_versions\n"
           "-w          write output into files\n"
           "-a file     check audio trim across sample descriptions\n"
           "-s file     check global_sidx output written to file\n"
           "-t file     check fragmented subtitle timestamps\n"
           "-r file     decode a MOV through direct nonseekable I/O\n");
}

int main(int argc, char **argv)
{
    int c;
    uint8_t header[HASH_SIZE];
    uint8_t content[HASH_SIZE];
    int aac_stsd = 0;
    int subtitle_fragment = 0;
    int h264_tail = 0;
    int saiz_limit = 0;
    int use_saiz_versions = 0;
    int empty_moov_pos;
    int prev_pos;

    for (;;) {
        c = getopt(argc, argv, "ws:r:a:e:v:t:n:h");
        if (c == -1)
            break;
        switch (c) {
        case 'a':
            aac_stsd = 1;
            out_path = optarg;
            break;
        case 'n':
            h264_tail = 1;
            out_path = optarg;
            break;
        case 'e':
            saiz_limit = 1;
            av_fallthrough;
        case 'v':
            use_saiz_versions = 1;
            av_fallthrough;
        case 's':
            out_path = optarg;
            break;
        case 't':
            subtitle_fragment = 1;
            out_path = optarg;
            break;
        case 'r':
            return test_direct_mov(optarg);
        case 'w':
            write_file = 1;
            break;
        default:
        case 'h':
            help();
            return 0;
        }
    }

    md5 = av_md5_alloc();
    if (!md5)
        return 1;
    pkt = av_packet_alloc();
    if (!pkt) {
        av_free(md5);
        return 1;
    }

    if (aac_stsd) {
        test_aac_stsd(0);
        test_aac_stsd(1);
        goto end;
    }
    if (subtitle_fragment) {
        test_subtitle_fragment(out_path, 0);
        test_subtitle_fragment(out_path, 1);
        goto end;
    }

    if (h264_tail) {
        test_h264_tail("cenc-aes-ctr", "cenc-v1");
        test_h264_tail("cenc-aes-cbc", "cenc-v1");
        test_h264_tail("cenc-aes-ctr", "cenc-v3");
        test_h264_tail("cenc-aes-cbc", "cenc-v3");
        goto end;
    }

    if (saiz_limit) {
        test_saiz_limit();
        goto end;
    }

    if (use_saiz_versions) {
        test_use_saiz_versions();
        goto end;
    }

    if (out_path) {
        test_global_sidx("frag_keyframe+empty_moov+global_sidx");
        test_global_sidx("frag_keyframe+delay_moov+global_sidx");
        goto end;
    }

    test_mp4_only_tags("psp");
    test_mp4_only_tags("ismv");
    test_audio_tag("mp4", AV_CODEC_ID_FLAC, FF_COMPLIANCE_NORMAL, "flac", "fLaC");
    test_audio_tag("mp4", AV_CODEC_ID_OPUS, FF_COMPLIANCE_NORMAL, "opus", "Opus");
    test_audio_tag("mp4", AV_CODEC_ID_ALAC, FF_COMPLIANCE_NORMAL, "ALAC", "alac");
    if (av_guess_format("mov", NULL, NULL)) {
        test_audio_tag("mov", AV_CODEC_ID_FLAC, FF_COMPLIANCE_NORMAL, "fLaC", "flac");
        test_audio_tag("mov", AV_CODEC_ID_OPUS, FF_COMPLIANCE_NORMAL, "Opus", "opus");
        test_audio_tag("mov", AV_CODEC_ID_FLAC, FF_COMPLIANCE_UNOFFICIAL, "fLaC", "fLaC");
        test_audio_tag("mov", AV_CODEC_ID_OPUS, FF_COMPLIANCE_UNOFFICIAL, "Opus", "Opus");
    }

    // Write a fragmented file with an initial moov and no samples.
    init_out("non-empty-moov-no-mdat");
    av_dict_set(&opts, "movflags", "+frag_keyframe", 0);
    init(0, 0);
    finish();
    close_out();

    // Write a fragmented file with an initial moov that actually contains some
    // samples. One moov+mdat with 1 second of data and one moof+mdat with 1
    // second of data.
    init_out("non-empty-moov");
    av_dict_set(&opts, "movflags", "+frag_keyframe", 0);
    init(0, 0);
    mux_gops(2);
    finish();
    close_out();

    // Write a similar file, but with B-frames and audio preroll, handled
    // via an edit list.
    init_out("non-empty-moov-elst");
    av_dict_set(&opts, "movflags", "+frag_keyframe", 0);
    av_dict_set(&opts, "use_editlist", "1", 0);
    init(1, 1);
    mux_gops(2);
    finish();
    close_out();

    // Use B-frames but no audio-preroll, but without an edit list.
    // Due to avoid_negative_ts == AVFMT_AVOID_NEG_TS_MAKE_ZERO, the dts
    // of the first audio packet is > 0, but it is set to zero since edit
    // lists aren't used, increasing the duration of the first packet instead.
    init_out("non-empty-moov-no-elst");
    av_dict_set(&opts, "movflags", "+frag_keyframe", 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(1, 0);
    mux_gops(2);
    finish();
    close_out();

    format = "ismv";
    // Write an ISMV, with B-frames and audio preroll.
    init_out("ismv");
    av_dict_set(&opts, "movflags", "+frag_keyframe", 0);
    init(1, 1);
    mux_gops(2);
    finish();
    close_out();
    format = "mp4";

    // An initial moov that doesn't contain any samples, followed by two
    // moof+mdat pairs.
    init_out("empty-moov");
    av_dict_set(&opts, "movflags", "+frag_keyframe+empty_moov", 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    mux_gops(2);
    finish();
    close_out();
    memcpy(content, hash, HASH_SIZE);

    // Similar to the previous one, but with input that doesn't start at
    // pts/dts 0. avoid_negative_ts behaves in the same way as
    // in non-empty-moov-no-elst above.
    init_count_warnings();
    init_out("empty-moov-no-elst");
    av_dict_set(&opts, "movflags", "+frag_keyframe+empty_moov", 0);
    init(1, 0);
    mux_gops(2);
    finish();
    close_out();

    reset_count_warnings();

    // Same as the previous one, but disable avoid_negative_ts (which
    // would require using an edit list, but with empty_moov, one can't
    // write a sensible edit list, when the start timestamps aren't known).
    // This should trigger a warning, which the reference output records.
    init_count_warnings();
    init_out("empty-moov-no-elst-no-adjust");
    av_dict_set(&opts, "movflags", "+frag_keyframe+empty_moov", 0);
    av_dict_set(&opts, "avoid_negative_ts", "disabled", 0);
    init(1, 0);
    mux_gops(2);
    finish();
    close_out();

    reset_count_warnings();

    // Verify that delay_moov produces the same as empty_moov for
    // simple input
    init_out("delay-moov");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov", 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    mux_gops(2);
    finish();
    close_out();
    check(!memcmp(hash, content, HASH_SIZE), "delay_moov differs from empty_moov");

    // Test writing content that requires an edit list using delay_moov
    init_out("delay-moov-elst");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov", 0);
    init(1, 1);
    mux_gops(2);
    finish();
    close_out();

    // Test writing a file with one track lacking packets, with delay_moov.
    skip_write_audio = 1;
    init_out("delay-moov-empty-track");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov", 0);
    init(0, 0);
    mux_gops(2);
    // The automatic flushing shouldn't output anything, since we're still
    // waiting for data for some tracks
    check(out_size == 0, "delay_moov flushed prematurely");
    // When closed (or manually flushed), all the written data should still
    // be output.
    finish();
    close_out();
    check(out_size > 0, "delay_moov didn't output anything");

    // Check that manually flushing still outputs things as expected. This
    // produces two fragments, while the one above produces only one.
    init_out("delay-moov-empty-track-flush");
    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov", 0);
    init(0, 0);
    mux_gops(1);
    check(av_write_frame(ctx, NULL) == 0, "Header flush must leave media pending");
    check(out_size > 0, "No moov written");
    check(av_write_frame(ctx, NULL) == 1, "Media flush must complete");
    mux_gops(1);
    av_write_frame(ctx, NULL);
    finish();
    close_out();

    skip_write_audio = 0;



    // Verify that the header written by delay_moov when manually flushed
    // is identical to the one by empty_moov.
    init_out("empty-moov-header");
    av_dict_set(&opts, "movflags", "+frag_keyframe+empty_moov", 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    close_out();
    memcpy(header, hash, HASH_SIZE);
    init_out("empty-moov-content");
    mux_gops(2);
    // Written 2 seconds of content, with an automatic flush after 1 second.
    check(out_size > 0, "No automatic flush?");
    empty_moov_pos = prev_pos = out_size;
    // Manually flush the second fragment
    av_write_frame(ctx, NULL);
    check(out_size > prev_pos, "No second fragment flushed?");
    prev_pos = out_size;
    // Check that an extra flush doesn't output any more data
    av_write_frame(ctx, NULL);
    check(out_size == prev_pos, "More data written?");
    close_out();
    memcpy(content, hash, HASH_SIZE);
    // Ignore the trailer written here
    finish();

    init_out("delay-moov-header");
    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov", 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    check(out_size == 0, "Output written during init with delay_moov");
    mux_gops(1); // Write 1 second of content
    av_write_frame(ctx, NULL); // Force writing the moov
    close_out();
    check(!memcmp(hash, header, HASH_SIZE), "delay_moov header differs from empty_moov");
    init_out("delay-moov-content");
    av_write_frame(ctx, NULL); // Flush the first fragment
    check(out_size == empty_moov_pos, "Manually flushed content differs from automatically flushed, %d vs %d", out_size, empty_moov_pos);
    mux_gops(1); // Write the rest of the content
    av_write_frame(ctx, NULL); // Flush the second fragment
    close_out();
    check(!memcmp(hash, content, HASH_SIZE), "delay_moov content differs from empty_moov");
    finish();


    // Verify that we can produce an identical second fragment without
    // writing the first one. First write the reference fragments that
    // we want to reproduce.
    av_dict_set(&opts, "movflags", "+frag_custom+empty_moov+dash", 0);
    init(0, 0);
    mux_gops(1);
    av_write_frame(ctx, NULL); // Output the first fragment
    init_out("empty-moov-second-frag");
    mux_gops(1);
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    memcpy(content, hash, HASH_SIZE);
    finish();

    // Produce the same second fragment without actually writing the first
    // one before.
    av_dict_set(&opts, "movflags", "+frag_custom+empty_moov+dash+frag_discont", 0);
    av_dict_set(&opts, "fragment_index", "2", 0);
    av_dict_set(&opts, "avoid_negative_ts", "disabled", 0);
    av_dict_set(&opts, "use_editlist", "0", 0);
    init(0, 0);
    skip_gops(1);
    init_out("empty-moov-second-frag-discont");
    mux_gops(1);
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    check(!memcmp(hash, content, HASH_SIZE), "discontinuously written fragment differs");
    finish();

    // Produce the same thing by using delay_moov, which requires a slightly
    // different call sequence.
    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov+dash+frag_discont", 0);
    av_dict_set(&opts, "fragment_index", "2", 0);
    init(0, 0);
    skip_gops(1);
    mux_gops(1);
    av_write_frame(ctx, NULL); // Output the moov
    init_out("delay-moov-second-frag-discont");
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    check(!memcmp(hash, content, HASH_SIZE), "discontinuously written fragment differs");
    finish();


    // Test discontinuously written fragments with B-frames (where the
    // assumption of starting at pts=0 works) but not with audio preroll
    // (which can't be guessed).
    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov+dash", 0);
    init(1, 0);
    mux_gops(1);
    init_out("delay-moov-elst-init");
    av_write_frame(ctx, NULL); // Output the moov
    close_out();
    memcpy(header, hash, HASH_SIZE);
    av_write_frame(ctx, NULL); // Output the first fragment
    init_out("delay-moov-elst-second-frag");
    mux_gops(1);
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    memcpy(content, hash, HASH_SIZE);
    finish();

    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov+dash+frag_discont", 0);
    av_dict_set(&opts, "fragment_index", "2", 0);
    init(1, 0);
    skip_gops(1);
    mux_gops(1); // Write the second fragment
    init_out("delay-moov-elst-init-discont");
    av_write_frame(ctx, NULL); // Output the moov
    close_out();
    check(!memcmp(hash, header, HASH_SIZE), "discontinuously written header differs");
    init_out("delay-moov-elst-second-frag-discont");
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    check(!memcmp(hash, content, HASH_SIZE), "discontinuously written fragment differs");
    finish();


    // Test discontinuously written fragments with B-frames and audio preroll,
    // properly signaled.
    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov+dash", 0);
    init(1, 1);
    mux_gops(1);
    init_out("delay-moov-elst-signal-init");
    av_write_frame(ctx, NULL); // Output the moov
    close_out();
    memcpy(header, hash, HASH_SIZE);
    av_write_frame(ctx, NULL); // Output the first fragment
    init_out("delay-moov-elst-signal-second-frag");
    mux_gops(1);
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    memcpy(content, hash, HASH_SIZE);
    finish();

    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov+dash+frag_discont", 0);
    av_dict_set(&opts, "fragment_index", "2", 0);
    init(1, 1);
    signal_init_ts();
    skip_gops(1);
    mux_gops(1); // Write the second fragment
    init_out("delay-moov-elst-signal-init-discont");
    av_write_frame(ctx, NULL); // Output the moov
    close_out();
    check(!memcmp(hash, header, HASH_SIZE), "discontinuously written header differs");
    init_out("delay-moov-elst-signal-second-frag-discont");
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    check(!memcmp(hash, content, HASH_SIZE), "discontinuously written fragment differs");
    finish();


    // Test muxing discontinuous fragments with very large (> (1<<31)) timestamps.
    av_dict_set(&opts, "movflags", "+frag_custom+delay_moov+dash+frag_discont", 0);
    av_dict_set(&opts, "fragment_index", "2", 0);
    init(1, 1);
    signal_init_ts();
    skip_gops(1);
    mux_frames(gop_size, 1); // Write the second fragment
    init_out("delay-moov-elst-signal-init-discont-largets");
    av_write_frame(ctx, NULL); // Output the moov
    close_out();
    init_out("delay-moov-elst-signal-second-frag-discont-largets");
    av_write_frame(ctx, NULL); // Output the second fragment
    close_out();
    finish();

    // Test VFR content, with sidx atoms (which declare the pts duration
    // of a fragment, forcing overriding the start pts of the next one).
    // Here, the fragment duration in pts is significantly different from
    // the duration in dts. The video stream starts at dts=-10,pts=0, and
    // the second fragment starts at dts=155,pts=156. The trun duration sum
    // of the first fragment is 165, which also is written as
    // baseMediaDecodeTime in the tfdt in the second fragment. The sidx for
    // the first fragment says earliest_presentation_time = 0 and
    // subsegment_duration = 156, which also matches the sidx in the second
    // fragment. For the audio stream, the pts and dts durations also don't
    // match - the input stream starts at pts=-2048, but that part is excluded
    // by the edit list.
    init_out("vfr");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov+dash", 0);
    init_fps(1, 1, 3, 0);
    mux_frames(gop_size/2, 0);
    duration /= 10;
    mux_frames(gop_size/2, 0);
    mux_gops(1);
    finish();
    close_out();

    // Test VFR content, with cleared duration fields. In these cases,
    // the muxer must guess the duration of the last packet of each
    // fragment. As long as the framerate doesn't vary (too much) at the
    // fragment edge, it works just fine. Additionally, when automatically
    // cutting fragments, the muxer already know the timestamps of the next
    // packet for one stream (in most cases the video stream), avoiding
    // having to use guesses for that one.
    init_count_warnings();
    clear_duration = 1;
    init_out("vfr-noduration");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov+dash", 0);
    init_fps(1, 1, 3, 0);
    mux_frames(gop_size/2, 0);
    duration /= 10;
    mux_frames(gop_size/2, 0);
    mux_gops(1);
    finish();
    close_out();
    clear_duration = 0;
    reset_count_warnings();

    // Test with an IO buffer size that is too small to hold a full fragment;
    // this will cause write_data_type to be called with the type unknown.
    force_iobuf_size = 1500;
    init_out("large_frag");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov", 0);
    init_fps(1, 1, 3, 0);
    mux_gops(2);
    finish();
    close_out();
    force_iobuf_size = 0;

    // Test VFR content with bframes with interleaving.
    // Here, using av_interleaved_write_frame allows the muxer to get the
    // fragment end durations right. We always set the packet duration to
    // the expected, but we simulate dropped frames at one point.
    do_interleave = 1;
    init_out("vfr-noduration-interleave");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov", 0);
    av_dict_set(&opts, "frag_duration", "650000", 0);
    init_fps(1, 1, 30, 0);
    mux_frames(gop_size/2, 0);
    // Pretend that the packet duration is the normal, even if
    // we actually skip a bunch of frames. (I.e., simulate that
    // we don't know of the framedrop in advance.)
    fake_pkt_duration = duration;
    duration *= 10;
    mux_frames(1, 0);
    fake_pkt_duration = 0;
    duration /= 10;
    mux_frames(gop_size/2 - 1, 0);
    mux_gops(1);
    finish();
    close_out();
    clear_duration = 0;
    do_interleave = 0;

    // Write a fragmented file with b-frames and audio preroll,
    // with negative cts values, removing the edit list for the
    // video track.
    init_out("delay-moov-elst-neg-cts");
    av_dict_set(&opts, "movflags", "+frag_keyframe+delay_moov+negative_cts_offsets", 0);
    init(1, 1);
    mux_gops(2);
    finish();
    close_out();

    // Write a fragmented file with b-frames without audio preroll,
    // with negative cts values, avoiding any edit lists, allowing
    // to use empty_moov instead of delay_moov.
    init_out("empty-moov-neg-cts");
    av_dict_set(&opts, "movflags", "+frag_keyframe+empty_moov+negative_cts_offsets", 0);
    init(1, 0);
    mux_gops(2);
    finish();
    close_out();

    // Write a manually fragmented file, with timed ID3 packets at the head
    // of each fragment.
    init_out("emsg");
    av_dict_set(&opts, "movflags", "+frag_custom+cmaf", 0);
    init_fps(1, 0, 30, 1);
    mux_id3();
    mux_gops(2);
    av_write_frame(ctx, NULL); // Flush fragment.
    mux_id3();
    mux_gops(2);
    finish();
    close_out();

    // The first GOP had an earliest PTS of 60 ms and a first DTS of zero.
    // In the resumed GOP, deriving the shift again would move tfdt from 80
    // to 60 ms, even though the two samples' composition times would agree.
    for (int delayed = 0; delayed <= 1; delayed++) {
        uint8_t data[8] = { 0 };

        init_out(delayed ? "delay-moov-open-gop-restart" : "empty-moov-open-gop-restart");
        av_dict_set(&opts, "movflags", delayed ? "+delay_moov" : "+empty_moov", 0);
        av_dict_set(&opts, "movflags", "+negative_cts_offsets+frag_keyframe+frag_discont",
                    AV_DICT_APPEND);
        av_dict_set(&opts, "video_track_timescale", "1000", 0);
        av_dict_set(&opts, "avoid_negative_ts", "disabled", 0);
        av_dict_set(&opts, "use_editlist", "1", 0);
        init(1, 0);
        av_packet_unref(pkt);
        pkt->dts = 0;
        pkt->pts = 60;
        check(av_write_frame(ctx, pkt) >= 0, "Failed to signal restart timestamps");
        for (int i = 0; i < 2; i++) {
            pkt->data = data;
            pkt->size = sizeof(data);
            pkt->dts = 80 + 40 * i;
            pkt->pts = 160 - 40 * i;
            pkt->duration = 40;
            pkt->flags = i ? 0 : AV_PKT_FLAG_KEY;
            check(av_write_frame(ctx, pkt) >= 0, "Failed to write open GOP packet");
        }
        finish();
        close_out();
    }

    // Flush a fragment while a packet is still queued in the interleaver
    // behind the samples already written for its track. The first fragment
    // ends on a video sample claiming a duration of ten frames, so the next
    // fragment's samples are moved past their real dts when written. The
    // queued video packet must not end the track before them.
    init_out("frag-end-behind-queued");
    av_dict_set(&opts, "movflags", "+frag_custom+empty_moov+default_base_moof", 0);
    init(0, 0);
    mux_raw(1, 0, audio_duration);
    mux_raw(0, 0, duration);
    mux_raw(0, duration, duration);
    mux_raw(0, 2 * duration, 10 * duration);
    mux_raw(1, 3675, audio_duration);
    av_interleaved_write_frame(ctx, NULL);
    av_write_frame(ctx, NULL);
    for (int i = 3; i < 7; i++)
        mux_raw(0, i * duration, duration);
    mux_raw(1, 9555, audio_duration);
    mux_raw(0, 7 * duration, duration);
    av_write_frame(ctx, NULL);
    finish();
    close_out();

    test_failed_staged_moof();

end:
    av_free(md5);
    av_packet_free(&pkt);

    return check_faults > 0 ? 1 : 0;
}
