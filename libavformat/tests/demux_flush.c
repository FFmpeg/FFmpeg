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

/*
 * Reads a file, then reads it again calling avformat_flush() after a few
 * packets, with or without moving s->pb first. The packets read after the
 * flush must be packets of the file from the position of s->pb on, in file
 * order, and all of them where none may be lost.
 */

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libavutil/crc.h"
#include "libavutil/dict.h"
#include "libavutil/error.h"
#include "libavutil/file.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/log.h"
#include "libavutil/mem.h"
#include "libavformat/avformat.h"
#include "libavformat/demux.h"
#include "libavformat/nut.h"

typedef struct PacketInfo {
    int64_t  pos;
    int64_t  pts, dts, duration;
    int      stream_index;
    int      size;
    int      key;
    uint32_t crc;
} PacketInfo;

typedef struct Input {
    uint8_t *data;
    int64_t  size;
    int64_t  pos;
    int      seekable;
    int64_t  pause_pos;     // position where reading fails with EAGAIN
    int      pause_count;   // number of reads that fail there
} Input;

#define AUDIO_SEEK -4       // leave s->pb at the audio seek destination
#define SAVED  -3           // timestamp-seek first, then return to the previous byte position
#define STAY   -1           // leave s->pb alone
#define MIDDLE -2           // move s->pb to the packet in the middle of the file

typedef struct FlushTest {
    int     packets;        // number of packets to read before the flush
    int64_t offset;         // where to move s->pb for the flush
    int64_t pause_pos;      // if not 0, where reading stops once after the flush
    int     all;            // no packet may be lost
    int     rewind_first;   // seek to byte zero and flush before the main seek
} FlushTest;

static int input_read(void *opaque, uint8_t *buf, int size)
{
    Input *in = opaque;

    if (in->pause_count && in->pos <= in->pause_pos) {
        size = FFMIN(size, in->pause_pos - in->pos);
        if (!size) {
            in->pause_count--;
            return AVERROR(EAGAIN);
        }
    }
    size = FFMIN(size, in->size - in->pos);
    if (!size)
        return AVERROR_EOF;
    memcpy(buf, in->data + in->pos, size);
    in->pos += size;
    return size;
}

static int64_t input_seek(void *opaque, int64_t offset, int whence)
{
    Input *in = opaque;

    if (whence == AVSEEK_SIZE)
        return in->size;
    if (whence != SEEK_SET || offset < 0 || offset > in->size)
        return AVERROR(EINVAL);
    return in->pos = offset;
}

static void close_input(AVFormatContext **s, AVIOContext **pb)
{
    avformat_close_input(s);
    if (*pb)
        av_freep(&(*pb)->buffer);
    avio_context_free(pb);
}

static int open_input(AVFormatContext **s, AVIOContext **pb, Input *in)
{
    uint8_t *buffer = av_malloc(4096);

    in->pos         = 0;
    in->pause_count = 0;
    *pb = buffer ? avio_alloc_context(buffer, 4096, 0, in, input_read, NULL,
                                      in->seekable ? input_seek : NULL) : NULL;
    if (!*pb) {
        av_free(buffer);
        return AVERROR(ENOMEM);
    }
    *s = avformat_alloc_context();
    if (!*s)
        return AVERROR(ENOMEM);
    (*s)->pb = *pb;
    return avformat_open_input(s, NULL, NULL, NULL);
}

/* Append a copy of in, muxed with the given options, to out. */
static int remux_filtered(Input *in, const char *format, const char *options,
                          int skip_first_key, Input *out)
{
    AVFormatContext *s = NULL, *os = NULL;
    AVIOContext *pb = NULL;
    AVDictionary *opts = NULL;
    AVPacket *pkt = av_packet_alloc();
    uint8_t *buf = NULL, *tmp;
    int ret, size;

    if (!pkt)
        return AVERROR(ENOMEM);
    if ((ret = open_input(&s, &pb, in)) < 0 ||
        (ret = avformat_find_stream_info(s, NULL)) < 0 ||
        (ret = av_dict_parse_string(&opts, options, "=", ",", 0)) < 0 ||
        (ret = avformat_alloc_output_context2(&os, NULL, format, NULL)) < 0)
        goto end;
    os->flags |= AVFMT_FLAG_BITEXACT;
    for (int i = 0; i < s->nb_streams; i++) {
        AVStream *st = avformat_new_stream(os, NULL);
        if (!st) {
            ret = AVERROR(ENOMEM);
            goto end;
        }
        ret = avcodec_parameters_copy(st->codecpar, s->streams[i]->codecpar);
        if (ret < 0)
            goto end;
        st->codecpar->codec_tag = 0;
        st->time_base = s->streams[i]->time_base;
    }
    if ((ret = avio_open_dyn_buf(&os->pb)) < 0 ||
        (ret = avformat_write_header(os, &opts)) < 0)
        goto end;
    while ((ret = av_read_frame(s, pkt)) >= 0) {
        if (skip_first_key && pkt->stream_index == 0 &&
            (pkt->flags & AV_PKT_FLAG_KEY)) {
            skip_first_key = 0;
            av_packet_unref(pkt);
            continue;
        }
        av_packet_rescale_ts(pkt, s->streams[pkt->stream_index]->time_base,
                             os->streams[pkt->stream_index]->time_base);
        if ((ret = av_write_frame(os, pkt)) < 0)
            goto end;
        av_packet_unref(pkt);
    }
    if (ret != AVERROR_EOF || (ret = av_write_trailer(os)) < 0)
        goto end;
    size = avio_close_dyn_buf(os->pb, &buf);
    os->pb = NULL;
    if (size < 0) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    tmp = av_realloc(out->data, out->size + size);
    if (!tmp) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    memcpy(tmp + out->size, buf, size);
    out->data  = tmp;
    out->size += size;
end:
    if (os && os->pb) {
        avio_close_dyn_buf(os->pb, &buf);
        os->pb = NULL;
    }
    av_free(buf);
    avformat_free_context(os);
    av_dict_free(&opts);
    av_packet_free(&pkt);
    close_input(&s, &pb);
    return ret;
}

static int remux(Input *in, const char *format, const char *options, Input *out)
{
    return remux_filtered(in, format, options, 0, out);
}

static void packet_info(PacketInfo *info, const AVPacket *pkt)
{
    info->pos          = pkt->pos;
    info->pts          = pkt->pts;
    info->dts          = pkt->dts;
    info->duration     = pkt->duration;
    info->stream_index = pkt->stream_index;
    info->size         = pkt->size;
    info->key          = !!(pkt->flags & AV_PKT_FLAG_KEY);
    info->crc          = av_crc(av_crc_get_table(AV_CRC_32_IEEE), 0,
                                pkt->data, pkt->size);
}

static int same_ts(int64_t ref, int64_t ts, int allow_unknown)
{
    return ts == ref || (allow_unknown && ts == AV_NOPTS_VALUE);
}

static int same_packet(const PacketInfo *ref, const PacketInfo *info,
                       int allow_unknown_ts)
{
    return ref->pos == info->pos && ref->stream_index == info->stream_index &&
           ref->size == info->size && ref->key == info->key &&
           ref->crc == info->crc && ref->duration == info->duration &&
           same_ts(ref->pts, info->pts, allow_unknown_ts) &&
           same_ts(ref->dts, info->dts, allow_unknown_ts);
}

static int read_all(Input *in, PacketInfo **ref, int *nb_ref)
{
    AVFormatContext *s = NULL;
    AVIOContext *pb = NULL;
    AVPacket *pkt = av_packet_alloc();
    int ret;

    *nb_ref = 0;
    if (!pkt)
        return AVERROR(ENOMEM);
    if ((ret = open_input(&s, &pb, in)) < 0)
        goto end;
    while ((ret = av_read_frame(s, pkt)) >= 0) {
        PacketInfo *tmp = av_realloc_array(*ref, *nb_ref + 1, sizeof(**ref));
        if (!tmp) {
            ret = AVERROR(ENOMEM);
            goto end;
        }
        *ref = tmp;
        packet_info(&(*ref)[(*nb_ref)++], pkt);
        av_packet_unref(pkt);
    }
    if (ret == AVERROR_EOF)
        ret = 0;
end:
    av_packet_free(&pkt);
    close_input(&s, &pb);
    return ret;
}

/* Returns 0 if the packets read after the flush are as expected. */
static int read_with_flush(Input *in, const PacketInfo *ref, int nb_ref,
                           const FlushTest *t)
{
    AVFormatContext *s = NULL;
    AVIOContext *pb = NULL;
    AVPacket *pkt = av_packet_alloc();
    PacketInfo info;
    int64_t offset = t->offset;
    int allow_unknown_ts, first_video_key = -1;
    int ret, nb_streams, read = 0, next = 0, first = -1, first_again = -1, ok = 1;

    if (!pkt)
        return AVERROR(ENOMEM);
    if ((ret = open_input(&s, &pb, in)) < 0)
        goto end;
    for (int i = 0; i < t->packets; i++) {
        if ((ret = av_read_frame(s, pkt)) < 0)
            goto end;
        av_packet_unref(pkt);
    }

    if (t->rewind_first) {
        int64_t pos = avio_seek(s->pb, 0, SEEK_SET);
        if (pos < 0) {
            ret = pos;
            goto end;
        }
        if ((ret = avformat_flush(s)) < 0)
            goto end;
    }
    if (offset == SAVED || offset == AUDIO_SEEK) {
        int stream_index = offset == AUDIO_SEEK ? 1 : 0;

        if (offset == SAVED)
            offset = avio_tell(s->pb);
        if ((ret = av_seek_frame(s, stream_index, 0, AVSEEK_FLAG_BACKWARD)) < 0)
            goto end;
    }
    if (offset >= 0) {
        int64_t pos = avio_seek(s->pb, offset, SEEK_SET);
        if (pos < 0) {
            ret = pos;
            goto end;
        }
    }
    nb_streams = s->nb_streams;
    /* Ogg can need another page before it can establish timestamps. */
    allow_unknown_ts = !strcmp(s->iformat->name, "ogg");
    if (t->pause_pos) {
        in->pause_pos   = t->pause_pos;
        in->pause_count = 1;
    }
    if ((ret = avformat_flush(s)) < 0)
        goto end;

    while ((ret = av_read_frame(s, pkt)) >= 0 || ret == AVERROR(EAGAIN)) {
        if (ret == AVERROR(EAGAIN)) {
            if (!t->pause_pos || first_again >= 0)
                goto end;
            first_again = read;
            continue;
        }
        packet_info(&info, pkt);
        if (t->offset == AUDIO_SEEK && info.stream_index == 0 && first_video_key < 0)
            first_video_key = info.key;
        av_packet_unref(pkt);
        read++;
        while (next < nb_ref && !same_packet(&ref[next], &info, allow_unknown_ts))
            next++;
        if (next == nb_ref) {
            printf("  packet %d after the flush is not the next packet of the file "
                   "(stream %d, pos %"PRId64", size %d)\n",
                   read - 1, info.stream_index, info.pos, info.size);
            ok = 0;
            break;
        }
        if (first < 0)
            first = next;
        next++;
    }
    if (ret == AVERROR_EOF)
        ret = 0;
    if (ret < 0)
        goto end;

    if (ok && t->all) {
        int left = t->offset == STAY ? nb_ref - t->packets : nb_ref;
        if (read != left) {
            printf("  %d packets after the flush, %d left in the file\n", read, left);
            ok = 0;
        }
    }
    if (ok && offset > 0 && (first < 0 || ref[first].pos < offset)) {
        printf("  no packet from offset %"PRId64" on\n", offset);
        ok = 0;
    }
    if (s->nb_streams != nb_streams) {
        printf("  %d streams before the flush, %d after\n", nb_streams, s->nb_streams);
        ok = 0;
    }
    if (t->offset == AUDIO_SEEK)
        printf("audio seek to 0 after %d packets, flush (first video key: %d): ",
               t->packets, first_video_key);
    else if (offset >= 0)
        printf("seek to %"PRId64" after %d packets, flush: ", offset, t->packets);
    else
        printf("flush after %d packets: ", t->packets);
    if (t->pause_pos)
        printf("pause at %"PRId64", packets before first EAGAIN: %d, ", t->pause_pos, first_again);
    printf("%d packets from packet %d of the file, %s\n", read, first, ok ? "ok" : "failed");
    ret = !ok;
end:
    av_packet_free(&pkt);
    close_input(&s, &pb);
    return ret;
}

#define PACKETS_BEFORE_FLUSH 5
#define HALF_OF_THEM        -1

static const FlushTest discontinuity[] = {
    { PACKETS_BEFORE_FLUSH, 0, 0, 1 },
    { PACKETS_BEFORE_FLUSH, MIDDLE },
};
static const FlushTest in_place[] = {
    { 0,                    STAY, 0, 1 },
    { PACKETS_BEFORE_FLUSH, STAY, 0, 1 },
};
/* with two links of the same length, this is the end of the first one */
static const FlushTest end_of_link[] = {
    { HALF_OF_THEM,         STAY, 0, 1 },
};

/* Returns the number of failed tests or an error code. */
static int run_tests(const char *name, Input *in, const FlushTest *tests, int nb_tests)
{
    PacketInfo *ref = NULL;
    int nb_ref, ret, failed = 0;

    if ((ret = read_all(in, &ref, &nb_ref)) < 0)
        goto end;
    printf("%s: %d packets\n", name, nb_ref);
    if (nb_ref <= PACKETS_BEFORE_FLUSH) {
        ret = AVERROR_INVALIDDATA;
        goto end;
    }

    for (int i = 0; i < nb_tests; i++) {
        FlushTest t = tests[i];
        if (t.packets == HALF_OF_THEM)
            t.packets = nb_ref / 2;
        if (t.offset == MIDDLE)
            t.offset = ref[nb_ref / 2].pos;
        if ((ret = read_with_flush(in, ref, nb_ref, &t)) < 0)
            goto end;
        failed += ret;
    }
    ret = failed;
end:
    av_free(ref);
    return ret;
}

#define RUN_TESTS(name, in, tests)                                      \
    do {                                                                \
        ret = run_tests(name, in, tests, FF_ARRAY_ELEMS(tests));        \
        if (ret < 0)                                                    \
            goto end;                                                   \
        failed += ret;                                                  \
    } while (0)

static int test_ogg(Input *in)
{
    /* the offset is set to the start of the second link */
    FlushTest second_link[] = { { PACKETS_BEFORE_FLUSH, 0 } };
    static const FlushTest twice[] = {
        { PACKETS_BEFORE_FLUSH, MIDDLE, .rewind_first = 1 },
    };
    Input pages = { .seekable = 1 }, pairs = { .seekable = 1 }, links = { 0 };
    Input paged_links = { .seekable = 1 };
    int ret, failed = 0;

    RUN_TESTS("all packets in one page", in, discontinuity);
    RUN_TESTS("all packets in one page", in, in_place);

    if ((ret = remux(in, "ogg", "page_duration=100000", &pages)) < 0)
        goto end;
    RUN_TESTS("one packet per page", &pages, discontinuity);
    RUN_TESTS("one packet per page", &pages, in_place);
    RUN_TESTS("one packet per page, rewind and flush first", &pages, twice);

    if ((ret = remux(in, "ogg", "page_duration=200000", &pairs)) < 0)
        goto end;
    RUN_TESTS("two packets per page", &pairs, in_place);

    if ((ret = remux(in, "ogg", "serial_offset=0", &links)) < 0 ||
        (ret = remux(in, "ogg", "serial_offset=1", &links)) < 0)
        goto end;
    RUN_TESTS("two links, not seekable", &links, end_of_link);

    if ((ret = remux(&pages, "ogg", "page_duration=100000,serial_offset=0", &paged_links)) < 0)
        goto end;
    second_link[0].offset = paged_links.size;
    if ((ret = remux(&pages, "ogg", "page_duration=100000,serial_offset=1", &paged_links)) < 0)
        goto end;
    RUN_TESTS("two links of one packet per page", &paged_links, second_link);
    ret = failed;
end:
    av_free(pages.data);
    av_free(pairs.data);
    av_free(links.data);
    av_free(paged_links.data);
    return ret;
}

static int64_t find_syncpoint(const Input *in, int64_t pos)
{
    for (; pos + 8 <= in->size; pos++)
        if (AV_RB64(in->data + pos) == SYNCPOINT_STARTCODE)
            return pos;
    return -1;
}

static int test_nut(Input *in)
{
    FlushTest paused[] = { { PACKETS_BEFORE_FLUSH, 0, 0, 1 } };
    FlushTest aligned[] = { { PACKETS_BEFORE_FLUSH, 0 } };
    static const FlushTest native_seek[] = { { 30, SAVED } };
    Input pipe = { 0 }, nonkey = { .seekable = 1 };
    int64_t sp;
    int ret, failed = 0;

    RUN_TESTS("seekable", in, discontinuity);
    RUN_TESTS("seekable", in, in_place);

    /* A direct seek to a later syncpoint also preserves non-key packets. */
    sp = find_syncpoint(in, in->size / 2);
    if (sp < 0) {
        ret = AVERROR_INVALIDDATA;
        goto end;
    }
    aligned[0].offset = sp;
    RUN_TESTS("seek directly to a later syncpoint", in, aligned);

    /* move to the first syncpoint and pause in the middle of its startcode */
    sp = find_syncpoint(in, 0);
    if (sp < 0) {
        ret = AVERROR_INVALIDDATA;
        goto end;
    }
    paused[0].offset    = sp;
    paused[0].pause_pos = sp + 4;
    RUN_TESTS("seekable", in, paused);
    paused[0].offset = 0;
    RUN_TESTS("rewind before pause", in, paused);
    RUN_TESTS("timestamp seek before byte seek", in, native_seek);

    if ((ret = remux_filtered(in, "nut", "", 1, &nonkey)) < 0)
        goto end;
    sp = find_syncpoint(&nonkey, 0);
    if (sp < 0) {
        ret = AVERROR_INVALIDDATA;
        goto end;
    }
    {
        FlushTest restart_first[] = {
            { PACKETS_BEFORE_FLUSH, sp, 0, 1 },
            { PACKETS_BEFORE_FLUSH, 0,  0, 1 },
            /* The audio seek lands before the first video keyframe. */
            { PACKETS_BEFORE_FLUSH, AUDIO_SEEK },
        };
        RUN_TESTS("leading non-key packets", &nonkey, restart_first);
    }

    if ((ret = remux(in, "nut", "syncpoints=none,strict=experimental", &pipe)) < 0)
        goto end;
    RUN_TESTS("no syncpoints, not seekable", &pipe, in_place);
    ret = failed;
end:
    av_free(nonkey.data);
    av_free(pipe.data);
    return ret;
}

static int unexpected_flush(AVFormatContext *s)
{
    return AVERROR_BUG;
}

/* An FFInputFormat from an older libavdevice ends before read_flush: what
 * follows it must not be used if the flag is not set. */
static int test_no_read_flush(void)
{
    static const FFInputFormat fmt = { .read_flush = unexpected_flush };
    AVFormatContext *s = avformat_alloc_context();
    int ret;

    if (!s)
        return AVERROR(ENOMEM);
    s->iformat = &fmt.p;
    ret = avformat_flush(s);
    s->iformat = NULL;
    avformat_free_context(s);
    printf("flush without FF_INFMT_FLAG_READ_FLUSH: %d\n", ret);
    return 0;
}

int main(int argc, char **argv)
{
    Input in = { .seekable = 1 };
    size_t size;
    int ret;

    if (argc < 3 || strcmp(argv[2], "ogg") && strcmp(argv[2], "nut")) {
        fprintf(stderr, "usage: %s <file> <ogg|nut>\n", argv[0]);
        return 2;
    }
    av_log_set_level(AV_LOG_ERROR);

    if ((ret = test_no_read_flush()) < 0)
        goto end;
    if ((ret = av_file_map(argv[1], &in.data, &size, 0, NULL)) < 0)
        goto end;
    in.size = size;
    ret = strcmp(argv[2], "ogg") ? test_nut(&in) : test_ogg(&in);
    av_file_unmap(in.data, size);
end:
    if (ret < 0) {
        fprintf(stderr, "%s: %s\n", argv[1], av_err2str(ret));
        return 1;
    }
    return !!ret;
}
