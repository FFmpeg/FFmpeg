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
 * Print each get_format() call and each change of the output frame size.
 */

#include <stdio.h>
#include <stdlib.h>

#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/pixdesc.h"

static enum AVPixelFormat get_format(AVCodecContext *ctx,
                                     const enum AVPixelFormat *fmt)
{
    enum AVPixelFormat ret = avcodec_default_get_format(ctx, fmt);

    printf("get_format %dx%d %s\n", ctx->width, ctx->height,
           av_get_pix_fmt_name(ret));
    return ret;
}

static int decode(const char *filename, int max_frames)
{
    AVFormatContext *fmt_ctx = NULL;
    AVCodecContext *ctx = NULL;
    const AVCodec *codec;
    AVPacket *pkt = NULL;
    AVFrame *fr = NULL;
    int stream, ret, eof = 0, n = 0, w = 0, h = 0;

    ret = avformat_open_input(&fmt_ctx, filename, NULL, NULL);
    if (ret < 0)
        goto end;
    ret = avformat_find_stream_info(fmt_ctx, NULL);
    if (ret < 0)
        goto end;
    ret = stream = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1,
                                       &codec, 0);
    if (ret < 0)
        goto end;

    ctx = avcodec_alloc_context3(codec);
    pkt = av_packet_alloc();
    fr  = av_frame_alloc();
    if (!ctx || !pkt || !fr) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    ret = avcodec_parameters_to_context(ctx, fmt_ctx->streams[stream]->codecpar);
    if (ret < 0)
        goto end;
    ctx->get_format   = get_format;
    ctx->thread_count = 1;
    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
        goto end;

    while (!eof && n < max_frames) {
        ret = av_read_frame(fmt_ctx, pkt);
        if (ret >= 0 && pkt->stream_index != stream) {
            av_packet_unref(pkt);
            continue;
        }
        if (ret < 0 && ret != AVERROR_EOF)
            goto end;
        eof = ret < 0;
        ret = avcodec_send_packet(ctx, eof ? NULL : pkt);
        av_packet_unref(pkt);
        if (ret < 0)
            goto end;

        while (n < max_frames && (ret = avcodec_receive_frame(ctx, fr)) >= 0) {
            if (fr->width != w || fr->height != h) {
                w = fr->width;
                h = fr->height;
                printf("frame %d %dx%d\n", n, w, h);
            }
            n++;
            av_frame_unref(fr);
        }
        if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_EOF)
            goto end;
    }
    printf("%d frames\n", n);
    ret = 0;

end:
    av_frame_free(&fr);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt_ctx);
    if (ret < 0)
        av_log(NULL, AV_LOG_ERROR, "%s\n", av_err2str(ret));
    return ret;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        av_log(NULL, AV_LOG_ERROR, "Usage: %s <file> <max frames>\n", argv[0]);
        return 1;
    }
    return decode(argv[1], atoi(argv[2])) < 0;
}
