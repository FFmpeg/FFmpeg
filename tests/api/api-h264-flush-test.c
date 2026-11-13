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
#include <stdio.h>
#include <stdlib.h>

#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/adler32.h"
#include "libavutil/imgutils.h"
#include "libavutil/mem.h"

static void check(int ret)
{
    if (ret < 0) {
        fprintf(stderr, "%s\n", av_err2str(ret));
        exit(1);
    }
}

enum DecodeReport {
    REPORT_FRAMES = 1,
    REPORT_TIMING = 2,
};

/* A limit ends the first input after that many packets. If there is a
 * second input, continue with it without draining; otherwise stop. */
static void decode(AVCodecContext *ctx, const char *path,
                   const char *next_path, int limit, int report)
{
    AVFormatContext *fmt = NULL;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    AVAdler checksum = 1;
    int packets = 0, frames = 0, first_packet = 0, eof = 0, ret;

    if (!pkt || !frame)
        exit(1);
    check(avformat_open_input(&fmt, path, av_find_input_format("h264"), NULL));
    while (!eof) {
        const int at_limit = limit && packets == limit;

        if (at_limit && !next_path)
            break;
        ret = at_limit ? AVERROR_EOF : av_read_frame(fmt, pkt);
        if (ret == AVERROR_EOF) {
            if (limit && !at_limit)
                check(ret);
            if (next_path) {
                avformat_close_input(&fmt);
                check(avformat_open_input(&fmt, next_path, av_find_input_format("h264"), NULL));
                next_path = NULL;
                limit = 0;
                continue;
            }
            eof = 1;
            check(avcodec_send_packet(ctx, NULL));
        } else {
            check(ret);
            check(avcodec_send_packet(ctx, pkt));
            av_packet_unref(pkt);
            packets++;
        }
        while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
            int size;
            uint8_t *data;

            if (!report)
                continue;
            if (!frames++)
                first_packet = packets + eof;
            if (!(report & REPORT_FRAMES))
                continue;
            size = av_image_get_buffer_size(frame->format, frame->width,
                                           frame->height, 1);
            check(size);
            data = av_malloc(size);
            if (!data)
                exit(1);
            check(av_image_copy_to_buffer(data, size,
                                         (const uint8_t *const *)frame->data,
                                         frame->linesize, frame->format,
                                         frame->width, frame->height, 1));
            checksum = av_adler32_update(checksum, data, size);
            av_free(data);
        }
        if (ret != AVERROR(EAGAIN) && ret != AVERROR_EOF)
            check(ret);
    }
    if (report & REPORT_TIMING)
        printf("first output after %d packet(s) plus thread delay\n",
               first_packet - ctx->delay);
    if (report & REPORT_FRAMES)
        printf("%d frames, checksum %08" PRIx32 "\n", frames, checksum);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avformat_close_input(&fmt);
}

static AVCodecContext *open_decoder(int threads)
{
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);

    if (!ctx)
        exit(1);
    ctx->thread_count = threads;
    ctx->thread_type  = FF_THREAD_FRAME;
    check(avcodec_open2(ctx, codec, NULL));
    if (threads > 1 && !(ctx->active_thread_type & FF_THREAD_FRAME)) {
        fprintf(stderr, "Could not activate frame threading\n");
        exit(1);
    }
    return ctx;
}

int main(int argc, char **argv)
{
    AVCodecContext *ctx;
    int threads;

    if (argc != 5)
        return 1;
    av_log_set_level(AV_LOG_ERROR);

    threads = atoi(argv[1]);
    ctx = open_decoder(threads);

    /* BA1 should output immediately after the flush. The following SPS
     * needs the learned reorder depth to output every picture. */
    decode(ctx, argv[2], NULL, 0, 0);
    avcodec_flush_buffers(ctx);
    decode(ctx, argv[3], argv[4], 0, REPORT_TIMING | REPORT_FRAMES);
    avcodec_free_context(&ctx);

    /* A one-packet BA1 prefix switches back to CAMACI3 on the next worker.
     * Count both inputs because the prefix picture may still be queued. */
    ctx = open_decoder(threads);
    decode(ctx, argv[2], NULL, 0, 0);
    avcodec_flush_buffers(ctx);
    decode(ctx, argv[3], argv[2], 1, REPORT_FRAMES);
    avcodec_free_context(&ctx);

    /* Seek back to the active SPS before the prefix learns its depth. */
    ctx = open_decoder(threads);
    decode(ctx, argv[2], NULL, 0, 0);
    avcodec_flush_buffers(ctx);
    decode(ctx, argv[4], NULL, 8, 0);
    avcodec_flush_buffers(ctx);
    decode(ctx, argv[4], NULL, 0, REPORT_FRAMES);
    avcodec_free_context(&ctx);
    return 0;
}
