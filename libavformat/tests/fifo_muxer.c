/*
 * FIFO pseudo-muxer
 * Copyright (c) 2016 Jan Sebechlebsky
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public License
 * as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with FFmpeg; if not, write to the Free Software * Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <stdlib.h>
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/time.h"
#include "libavformat/avformat.h"
#include "libavformat/mux.h"
#include "libavformat/network.h"
#include "libavformat/url.h"

/*
 * Include fifo.c directly to override libavformat/fifo.c and
 * thereby prevent libavformat/fifo.o from being pulled in when linking.
 * This relies on libavformat always being linked statically to its
 * test tools (like this one).
 * Due to FIFO_TEST, our fifo muxer will include special handling
 * for tests, i.e. it allows to select the fifo_test muxer below
 * even though it is not accessible via the API.
 */
#define FIFO_TEST
/* Sleeps in fifo.c, the consumer polls the timeshift delay with them */
static atomic_int nb_sleeps;
#define av_usleep(usec) (atomic_fetch_add(&nb_sleeps, 1), av_usleep(usec))
#include "libavformat/fifo.c"
#undef av_usleep

#define MAX_TST_PACKETS 128
#define SLEEPTIME_50_MS 50000
#define SLEEPTIME_10_MS 10000

/* This is structure of data sent in packets to
 * failing muxer */
typedef struct FailingMuxerPacketData {
    int ret;             /* return value of write_packet call*/
    int recover_after;   /* set ret to zero after this number of recovery attempts */
    unsigned sleep_time; /* sleep for this long in write_packet to simulate long I/O operation */
} FailingMuxerPacketData;

/* Shared by a test and the muxer through AVFormatContext.opaque */
typedef struct FifoTestState {
    atomic_int header_failures; /* number of write_header calls that fail */
    atomic_int sent;            /* packets given to the fifo muxer */
    atomic_int sent_at_first;   /* the same when the first packet was written */
} FifoTestState;

/* Packet buffers that have not been freed */
static atomic_int nb_buffers;

typedef struct FifoTestMuxerContext {
    AVClass *class;
    int write_header_ret;
    int write_trailer_ret;
    /* If non-zero, summary of processed packets will be printed in deinit */
    int print_deinit_summary;

    int flush_count;
    int pts_written[MAX_TST_PACKETS];
    int pts_written_nr;
} FifoTestMuxerContext;

static int fifo_test_header(AVFormatContext *avf)
{
    FifoTestMuxerContext *ctx = avf->priv_data;
    FifoTestState *state = avf->opaque;

    if (state && atomic_fetch_sub(&state->header_failures, 1) > 0)
        return AVERROR(ETIMEDOUT);
    return ctx->write_header_ret;
}

static int fifo_test_packet(AVFormatContext *avf, AVPacket *pkt)
{
    FifoTestMuxerContext *ctx = avf->priv_data;
    int ret = 0;
    if (!pkt) {
        ctx->flush_count++;
    } else {
        FailingMuxerPacketData *data = (FailingMuxerPacketData*) pkt->data;

        if (!data->recover_after) {
            data->ret = 0;
        } else {
            data->recover_after--;
        }

        ret = data->ret;

        if (data->sleep_time) {
            int64_t slept = 0;
            while (slept < data->sleep_time) {
                if (ff_check_interrupt(&avf->interrupt_callback))
                    return AVERROR_EXIT;
                av_usleep(SLEEPTIME_10_MS);
                slept += SLEEPTIME_10_MS;
            }
        }

        if (!ret) {
            FifoTestState *state = avf->opaque;
            if (state && !ctx->pts_written_nr)
                atomic_store(&state->sent_at_first, atomic_load(&state->sent));
            ctx->pts_written[ctx->pts_written_nr++] = pkt->pts;
            av_packet_unref(pkt);
        }
    }
    return ret;
}

static int fifo_test_trailer(AVFormatContext *avf)
{
    FifoTestMuxerContext *ctx = avf->priv_data;
    return ctx->write_trailer_ret;
}

static void failing_deinit(AVFormatContext *avf)
{
    int i;
    FifoTestMuxerContext *ctx = avf->priv_data;

    if (!ctx->print_deinit_summary)
        return;

    printf("flush count: %d\n", ctx->flush_count);
    printf("pts seen nr: %d\n", ctx->pts_written_nr);
    printf("pts seen: ");
    for (i = 0; i < ctx->pts_written_nr; ++i ) {
        printf(i ? ",%d" : "%d", ctx->pts_written[i]);
    }
    printf("\n");
}

#define OFF(x) offsetof(FifoTestMuxerContext, x)
static const AVOption fifo_test_options[] = {
        {"write_header_ret", "write_header() return value", OFF(write_header_ret),
         AV_OPT_TYPE_INT, {.i64 = 0}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
        {"write_trailer_ret", "write_trailer() return value", OFF(write_trailer_ret),
         AV_OPT_TYPE_INT, {.i64 = 0}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
        {"print_deinit_summary", "print summary when deinitializing muxer", OFF(print_deinit_summary),
         AV_OPT_TYPE_BOOL, {.i64 = 1}, 0, 1, AV_OPT_FLAG_ENCODING_PARAM},
        {NULL}
    };

static const AVClass failing_muxer_class = {
    .class_name = "Fifo test muxer",
    .item_name  = av_default_item_name,
    .option     = fifo_test_options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFOutputFormat ff_fifo_test_muxer = {
    .p.name         = "fifo_test",
    .p.long_name    = NULL_IF_CONFIG_SMALL("Fifo test muxer"),
    .priv_data_size = sizeof(FifoTestMuxerContext),
    .write_header   = fifo_test_header,
    .write_packet   = fifo_test_packet,
    .write_trailer  = fifo_test_trailer,
    .deinit         = failing_deinit,
    .p.priv_class   = &failing_muxer_class,
    .p.flags        = AVFMT_NOFILE | AVFMT_TS_NEGATIVE,
    .flags_internal = FF_OFMT_FLAG_ALLOW_FLUSH,
};


static void free_buffer(void *opaque, uint8_t *data)
{
    atomic_fetch_sub(&nb_buffers, 1);
    av_free(data);
}

static int prepare_packet(AVPacket *pkt, const FailingMuxerPacketData *pkt_data, int64_t pts)
{
    size_t size = sizeof(*pkt_data) + AV_INPUT_BUFFER_PADDING_SIZE;
    uint8_t *data = av_mallocz(size);
    if (!data)
        return AVERROR(ENOMEM);
    pkt->buf = av_buffer_create(data, size, free_buffer, NULL, 0);
    if (!pkt->buf) {
        av_free(data);
        return AVERROR(ENOMEM);
    }
    atomic_fetch_add(&nb_buffers, 1);
    pkt->data = data;
    pkt->size = sizeof(*pkt_data);
    memcpy(pkt->data, pkt_data, sizeof(*pkt_data));

    pkt->pts = pkt->dts = pts;
    pkt->duration = 1;

    return 0;
}

static int initialize_fifo_tst_muxer_chain(AVFormatContext **oc, AVPacket **pkt)
{
    int ret = 0;
    AVStream *s;

    ret = avformat_alloc_output_context2(oc, NULL, "fifo", "-");
    if (ret) {
        fprintf(stderr, "Failed to create format context: %s\n",
                av_err2str(ret));
        return EXIT_FAILURE;
    }

    s = avformat_new_stream(*oc, NULL);
    if (!s) {
        fprintf(stderr, "Failed to create stream: %s\n",
                av_err2str(ret));
        return AVERROR(ENOMEM);
    }

    *pkt = av_packet_alloc();
    if (!*pkt)
        return AVERROR(ENOMEM);

    return 0;
}

static int fifo_basic_test(AVFormatContext *oc, AVDictionary **opts,
                           AVPacket *pkt, const FailingMuxerPacketData *pkt_data)
{
    int ret = 0, i;

    ret = avformat_write_header(oc, opts);
    if (ret) {
        fprintf(stderr, "Unexpected write_header failure: %s\n",
                av_err2str(ret));
        goto fail;
    }

    for (i = 0; i < 15; i++ ) {
        ret = prepare_packet(pkt, pkt_data, i);
        if (ret < 0) {
            fprintf(stderr, "Failed to prepare test packet: %s\n",
                    av_err2str(ret));
            goto write_trailer_and_fail;
        }
        ret = av_write_frame(oc, pkt);
        av_packet_unref(pkt);
        if (ret < 0) {
            fprintf(stderr, "Unexpected write_frame error: %s\n",
                    av_err2str(ret));
            goto write_trailer_and_fail;
        }
    }

    ret = av_write_frame(oc, NULL);
    if (ret < 0) {
        fprintf(stderr, "Unexpected write_frame error during flushing: %s\n",
                av_err2str(ret));
        goto write_trailer_and_fail;
    }

    ret = av_write_trailer(oc);
    if (ret < 0) {
        fprintf(stderr, "Unexpected write_trailer error during flushing: %s\n",
                av_err2str(ret));
        goto fail;
    }

    return ret;
write_trailer_and_fail:
    av_write_trailer(oc);
fail:
    return ret;
}

static int fifo_overflow_drop_test(AVFormatContext *oc, AVDictionary **opts,
                                   AVPacket *pkt, const FailingMuxerPacketData *data)
{
    int ret = 0, i;
    int64_t write_pkt_start, write_pkt_end, duration;

    ret = avformat_write_header(oc, opts);
    if (ret) {
        fprintf(stderr, "Unexpected write_header failure: %s\n",
                av_err2str(ret));
        return ret;
    }

    write_pkt_start = av_gettime_relative();
    for (i = 0; i < MAX_TST_PACKETS; i++ ) {
        ret = prepare_packet(pkt, data, i);
        if (ret < 0) {
            fprintf(stderr, "Failed to prepare test packet: %s\n",
                    av_err2str(ret));
            goto fail;
        }
        ret = av_write_frame(oc, pkt);
        av_packet_unref(pkt);
        if (ret < 0) {
            break;
        }
    }

    write_pkt_end = av_gettime_relative();
    duration = write_pkt_end - write_pkt_start;
    if (duration > (SLEEPTIME_50_MS*MAX_TST_PACKETS)/2) {
        fprintf(stderr, "Writing packets to fifo muxer took too much time while testing"
                        "buffer overflow with drop_pkts_on_overflow was on.\n");
        ret = AVERROR_BUG;
        goto fail;
    }

    if (ret) {
        fprintf(stderr, "Unexpected write_packet error: %s\n", av_err2str(ret));
        goto fail;
    }

    ret = av_write_trailer(oc);
    if (ret < 0)
        fprintf(stderr, "Unexpected write_trailer error: %s\n", av_err2str(ret));

    return ret;
fail:
    av_write_trailer(oc);
    return ret;
}

/* Write 15 packets of one second from start on. Packets first to last get data, a
 * flush follows the packet after them, and video_delay swaps the pts of pairs.
 * Returns the first error of a packet or flush. */
static int write_packets(AVFormatContext *oc, AVDictionary **opts, AVPacket *pkt,
                         const FailingMuxerPacketData *data, int first, int last, int start)
{
    static const FailingMuxerPacketData good;
    int ret, ret_trailer;

    for (unsigned i = 0; i < oc->nb_streams; i++)
        oc->streams[i]->time_base = (AVRational){ 1, i ? 1000 : 1 };

    ret = avformat_write_header(oc, opts);
    if (ret < 0)
        return ret;

    for (int i = 0; i < 15 && ret >= 0; i++) {
        int stream_index = i % oc->nb_streams;
        ret = prepare_packet(pkt, i >= first && i <= last ? data : &good,
                             (start + i) * oc->streams[stream_index]->time_base.den);
        if (ret < 0)
            break;
        if (oc->streams[0]->codecpar->video_delay) {
            pkt->pts = i ^ 1;
            pkt->dts = i - 1;
        }
        pkt->stream_index = stream_index;
        /* keyframes are packets 0, 6 and 12 of the first stream, and all of others */
        if (stream_index || !(i % 6))
            pkt->flags |= AV_PKT_FLAG_KEY;
        ret = av_write_frame(oc, pkt);
        av_packet_unref(pkt);
        if (ret >= 0 && i == last + 1)
            ret = av_write_frame(oc, NULL);
    }

    ret_trailer = av_write_trailer(oc);
    if (ret_trailer < 0) {
        fprintf(stderr, "Unexpected write_trailer error: %s\n", av_err2str(ret_trailer));
        return AVERROR_BUG;
    }
    return ret;
}

/* The output is down for packets 4 and 5. */
static int fifo_streamtime_test(AVFormatContext *oc, AVDictionary **opts,
                                AVPacket *pkt, const FailingMuxerPacketData *data)
{
    return write_packets(oc, opts, pkt, data, 4, 5, 0);
}

/* The same with every other packet in a stream with another time base */
static int fifo_two_streams_streamtime_test(AVFormatContext *oc, AVDictionary **opts,
                                            AVPacket *pkt, const FailingMuxerPacketData *data)
{
    if (!avformat_new_stream(oc, NULL))
        return AVERROR(ENOMEM);

    return write_packets(oc, opts, pkt, data, 4, 5, 0);
}

/* The same from -10 seconds on */
static int fifo_negative_streamtime_test(AVFormatContext *oc, AVDictionary **opts,
                                         AVPacket *pkt, const FailingMuxerPacketData *data)
{
    return write_packets(oc, opts, pkt, data, 4, 5, -10);
}

/* Packet 4 fails and the next one has an earlier pts. */
static int fifo_reordered_streamtime_test(AVFormatContext *oc, AVDictionary **opts,
                                          AVPacket *pkt, const FailingMuxerPacketData *data)
{
    oc->streams[0]->codecpar->video_delay = 1;

    return write_packets(oc, opts, pkt, data, 4, 4, 0);
}

/* The header fails twice, before any packet. */
static int fifo_header_streamtime_test(AVFormatContext *oc, AVDictionary **opts,
                                       AVPacket *pkt, const FailingMuxerPacketData *data)
{
    static FifoTestState state = { 2 };
    oc->opaque = &state;

    return write_packets(oc, opts, pkt, data, 0, 0, 0);
}

/* An audio packet between two video keyframes fails. */
static int fifo_keyframe_test(AVFormatContext *oc, AVDictionary **opts,
                              AVPacket *pkt, const FailingMuxerPacketData *data)
{
    AVStream *st = avformat_new_stream(oc, NULL);
    if (!st)
        return AVERROR(ENOMEM);

    oc->streams[0]->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    oc->streams[0]->codecpar->width      = 16;
    oc->streams[0]->codecpar->height     = 16;
    st->codecpar->codec_type             = AVMEDIA_TYPE_AUDIO;
    st->codecpar->sample_rate            = 8000;

    return write_packets(oc, opts, pkt, data, 3, 3, 0);
}

static int fifo_one_packet_test(AVFormatContext *oc, AVDictionary **opts,
                                AVPacket *pkt, const FailingMuxerPacketData *data)
{
    return write_packets(oc, opts, pkt, data, 7, 7, 0);
}

static int expect_error(int ret, int expected)
{
    if (ret == expected)
        return 0;
    fprintf(stderr, "Got '%s' instead of '%s'\n", av_err2str(ret), av_err2str(expected));
    return AVERROR_BUG;
}

/* With a queue of one packet, one of the later packets returns the error. */
static int fifo_error_test(AVFormatContext *oc, AVDictionary **opts,
                           AVPacket *pkt, const FailingMuxerPacketData *data)
{
    return expect_error(write_packets(oc, opts, pkt, data, 7, 7, 0), data->ret);
}

static int fifo_options_test(AVFormatContext *oc, AVDictionary **opts,
                             AVPacket *pkt, const FailingMuxerPacketData *data)
{
    return expect_error(avformat_write_header(oc, opts), AVERROR(EINVAL));
}

/* Wait until the consumer holds packets back. Only the second sleep is sure to
 * follow a check that saw all packets sent so far. */
static int wait_for_delay(void)
{
    int first = atomic_load(&nb_sleeps);

    for (int i = 0; i < 1000; i++) {
        if (atomic_load(&nb_sleeps) - first >= 2)
            return 0;
        av_usleep(SLEEPTIME_10_MS);
    }
    fprintf(stderr, "Packets were not held back\n");
    return AVERROR_BUG;
}

/* Packets of 10 ms. The first one is written when the queue has six, which are
 * 50 ms apart, and before the trailer. */
static int fifo_timeshift_test(AVFormatContext *oc, AVDictionary **opts,
                               AVPacket *pkt, const FailingMuxerPacketData *data)
{
    static FifoTestState state;
    int ret, ret_trailer, sent_at_first;

    oc->opaque = &state;
    oc->streams[0]->time_base = (AVRational){ 1, 100 };

    ret = avformat_write_header(oc, opts);
    if (ret < 0)
        return ret;

    for (int i = 0; i < 12 && ret >= 0; i++) {
        ret = prepare_packet(pkt, data, i);
        if (ret < 0)
            break;
        atomic_fetch_add(&state.sent, 1);
        ret = av_write_frame(oc, pkt);
        av_packet_unref(pkt);
        if (ret >= 0 && i == 4)
            ret = wait_for_delay();
    }

    for (int i = 0; i < 1000 && !atomic_load(&state.sent_at_first); i++)
        av_usleep(SLEEPTIME_10_MS);
    sent_at_first = atomic_load(&state.sent_at_first);

    ret_trailer = av_write_trailer(oc);
    if (sent_at_first < 6) {
        fprintf(stderr, "First packet written after %d packets\n", sent_at_first);
        return AVERROR_BUG;
    }
    return ret < 0 ? ret : ret_trailer;
}

/* Packets of 10 ms. The output is down for packets 4 and 5, which must not count
 * as buffered once they are dropped, so 6 and 7 stay queued. */
static int fifo_timeshift_recovery_test(AVFormatContext *oc, AVDictionary **opts,
                                        AVPacket *pkt, const FailingMuxerPacketData *data)
{
    static const FailingMuxerPacketData good;
    FifoContext *fifo = oc->priv_data;
    int ret, ret_trailer;

    oc->streams[0]->time_base = (AVRational){ 1, 100 };

    ret = avformat_write_header(oc, opts);
    if (ret < 0)
        return ret;

    for (int i = 0; i < 12 && ret >= 0; i++) {
        ret = prepare_packet(pkt, i == 4 || i == 5 ? data : &good, i);
        if (ret < 0)
            break;
        ret = av_write_frame(oc, pkt);
        av_packet_unref(pkt);
        if (ret >= 0 && i == 7) {
            ret = wait_for_delay();
            if (ret >= 0 && av_thread_message_queue_nb_elems(fifo->queue) != 2) {
                fprintf(stderr, "%d packets held back\n",
                        av_thread_message_queue_nb_elems(fifo->queue));
                ret = AVERROR_BUG;
            }
        }
    }

    ret_trailer = av_write_trailer(oc);
    return ret < 0 ? ret : ret_trailer;
}

/* run_test() frees the initialized context after this returns. */
static int fifo_no_trailer_test(AVFormatContext *oc, AVDictionary **opts,
                                AVPacket *pkt, const FailingMuxerPacketData *data)
{
    return avformat_write_header(oc, opts);
}

typedef struct TestCase {
    int (*test_func)(AVFormatContext *, AVDictionary **,
                     AVPacket *, const FailingMuxerPacketData *pkt_data);
    const char *test_name;
    const char *options;

    uint8_t print_summary_on_deinit;
    int write_header_ret;
    int write_trailer_ret;

    FailingMuxerPacketData pkt_data;
} TestCase;


#define BUFFER_SIZE 128

static int run_test(const TestCase *test)
{
    AVDictionary *opts = NULL;
    AVFormatContext *oc = NULL;
    AVPacket *pkt = NULL;
    char buffer[BUFFER_SIZE];
    int ret, ret1;

    ret = initialize_fifo_tst_muxer_chain(&oc, &pkt);
    if (ret < 0) {
        fprintf(stderr, "Muxer initialization failed: %s\n", av_err2str(ret));
        goto end;
    }

    if (test->options) {
        ret = av_dict_parse_string(&opts, test->options, "=", ":", 0);
        if (ret < 0) {
            fprintf(stderr, "Failed to parse options: %s\n", av_err2str(ret));
            goto end;
        }
    }

    snprintf(buffer, BUFFER_SIZE,
             "print_deinit_summary=%d:write_header_ret=%d:write_trailer_ret=%d",
             (int)test->print_summary_on_deinit, test->write_header_ret,
             test->write_trailer_ret);
    ret = av_dict_set(&opts, "format_opts", buffer, 0);
    ret1 = av_dict_set(&opts, "fifo_format", "fifo_test", 0);
    if (ret < 0 || ret1 < 0) {
        fprintf(stderr, "Failed to set options for test muxer: %s\n",
                av_err2str(ret));
        goto end;
    }

    ret = test->test_func(oc, &opts, pkt, &test->pkt_data);

end:
    avformat_free_context(oc);
    av_packet_free(&pkt);
    av_dict_free(&opts);
    ret1 = atomic_exchange(&nb_buffers, 0);
    if (ret1) {
        fprintf(stderr, "%d packets not freed\n", ret1);
        ret = AVERROR_BUG;
    }
    printf("%s: %s\n", test->test_name, ret < 0 ? "fail" : "ok");
    return ret;
}


const TestCase tests[] = {
        /* Simple test in packet-non-dropping mode, we expect to get on the output
         * exactly what was on input */
        {fifo_basic_test, "nonfail test", NULL,1, 0, 0, {0, 0, 0}},

        /* Each write_packet will fail 3 times before operation is successful. If recovery
         * Since recovery is on, fifo muxer should not return any errors. */
        {fifo_basic_test, "recovery test", "attempt_recovery=1:recovery_wait_time=0",
         0, 0, 0, {AVERROR(ETIMEDOUT), 3, 0}},

        /* By setting low queue_size and sending packets with longer processing time,
         * this test will cause queue to overflow, since drop_pkts_on_overflow is off
         * by default, all packets should be processed and fifo should block on full
         * queue. */
        {fifo_basic_test, "overflow without packet dropping","queue_size=3",
         1, 0, 0, {0, 0, SLEEPTIME_10_MS}},

        /* The test as the upper one, except that drop_on_overflow is turned on. In this case
         * fifo should not block when the queue is full and slow down producer, so the test
         * measures time producer spends on write_packet calls which should be significantly
         * less than number_of_pkts * 50 MS.
         */
        {fifo_overflow_drop_test, "overflow with packet dropping", "queue_size=3:drop_pkts_on_overflow=1",
         0, 0, 0, {0, 0, SLEEPTIME_50_MS}},

        {fifo_no_trailer_test, "free without trailer with timeshift", "timeshift=1"},
        {fifo_no_trailer_test, "free without trailer with failing output",
         "attempt_recovery=1", 0, AVERROR(ETIMEDOUT)},

        /* The attempt after the one of packet 4 is 3 seconds of stream time later,
         * at packet 7, although the output works again from packet 6 on. */
        {fifo_streamtime_test, "recovery after stream time",
         "attempt_recovery=1:drop_pkts_on_overflow=1:recovery_wait_streamtime=1:recovery_wait_time=3",
         1, 0, 0, {AVERROR(ETIMEDOUT), INT_MAX, 0}},
        {fifo_two_streams_streamtime_test, "recovery after stream time of two streams",
         "attempt_recovery=1:drop_pkts_on_overflow=1:recovery_wait_streamtime=1:recovery_wait_time=3",
         1, 0, 0, {AVERROR(ETIMEDOUT), INT_MAX, 0}},
        /* The attempts are at -6 and -2 seconds, with a flush between them. */
        {fifo_negative_streamtime_test, "recovery after negative stream time",
         "attempt_recovery=1:drop_pkts_on_overflow=1:recovery_wait_streamtime=1:recovery_wait_time=4",
         1, 0, 0, {AVERROR(ETIMEDOUT), INT_MAX, 0}},
        /* Without a wait only the failed packet is lost. */
        {fifo_reordered_streamtime_test, "recovery with reordered stream time",
         "attempt_recovery=1:drop_pkts_on_overflow=1:recovery_wait_streamtime=1:recovery_wait_time=0",
         1, 0, 0, {AVERROR(ETIMEDOUT), INT_MAX, 0}},
        /* A header has no stream time, so the first packet makes the next attempt. */
        {fifo_header_streamtime_test, "stream time after failed header",
         "attempt_recovery=1:drop_pkts_on_overflow=1:recovery_wait_streamtime=1:recovery_wait_time=3", 1},
        {fifo_options_test, "stream time without packet dropping", "recovery_wait_streamtime=1"},

        /* Nothing is written between the failure and the next video keyframe, packet 6. */
        {fifo_keyframe_test, "recovery with keyframe",
         "attempt_recovery=1:drop_pkts_on_overflow=1:restart_with_keyframe=1:recovery_wait_time=0",
         1, 0, 0, {AVERROR(ETIMEDOUT), 1, 0}},

        /* A packet that needs 3 attempts, and one that needs 4 */
        {fifo_one_packet_test, "enough recovery attempts",
         "attempt_recovery=1:max_recovery_attempts=3:recovery_wait_time=0",
         1, 0, 0, {AVERROR(ETIMEDOUT), 3, 0}},
        {fifo_error_test, "too few recovery attempts",
         "attempt_recovery=1:max_recovery_attempts=3:recovery_wait_time=0:queue_size=1",
         1, 0, 0, {AVERROR(ETIMEDOUT), 4, 0}},

        {fifo_error_test, "error without recovery", "queue_size=1",
         1, 0, 0, {AVERROR(ETIMEDOUT), 1, 0}},
        {fifo_error_test, "permanent error", "attempt_recovery=1:recovery_wait_time=0:queue_size=1",
         1, 0, 0, {AVERROR(EINVAL), 1, 0}},
        {fifo_one_packet_test, "recovery from any error",
         "attempt_recovery=1:recover_any_error=1:recovery_wait_time=0",
         1, 0, 0, {AVERROR(EINVAL), 1, 0}},

        {fifo_timeshift_test, "timeshift", "timeshift=0.05", 1},
        {fifo_timeshift_recovery_test, "timeshift with recovery after stream time",
         "timeshift=0.03:attempt_recovery=1:drop_pkts_on_overflow=1:recovery_wait_streamtime=1:recovery_wait_time=0.03",
         1, 0, 0, {AVERROR(ETIMEDOUT), INT_MAX, 0}},

        {NULL}
};

int main(int argc, char *argv[])
{
    int i, ret, ret_all = 0;

    for (i = 0; tests[i].test_func; i++) {
        ret = run_test(&tests[i]);
        if (!ret_all && ret < 0)
            ret_all = ret;
    }

    return ret_all;
}
