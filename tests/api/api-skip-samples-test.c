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
 * Decode one packet carrying AV_PKT_DATA_SKIP_SAMPLES and print how many
 * samples are output, for skips at the start and padding at the end of the
 * frame, alone, together and overlapping.
 */

#include <stdio.h>
#include <string.h>

#include "libavcodec/avcodec.h"
#include "libavutil/adler32.h"
#include "libavutil/channel_layout.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/macros.h"

#define FRAME_SAMPLES 1000

static int decoded_samples(const AVCodec *codec, int size, uint32_t skip, uint32_t discard,
                           int drain)
{
    int ilbc = codec && codec->id == AV_CODEC_ID_ILBC;
    AVCodecContext *ctx = NULL;
    AVPacket *pkt = NULL;
    AVFrame *frame = NULL;
    uint8_t *side;
    uint32_t sum = 0;
    int nb_samples = 0;
    int ret;

    ctx   = avcodec_alloc_context3(codec);
    pkt   = av_packet_alloc();
    frame = av_frame_alloc();
    if (!codec || !ctx || !pkt || !frame) {
        ret = AVERROR(ENOMEM);
        goto end;
    }

    ctx->sample_rate  = ilbc ? 8000 : 48000;
    ctx->pkt_timebase = (AVRational){ 1, ctx->sample_rate };
    ctx->block_align  = ilbc ? 38 : 0;
    if (ilbc)
        ctx->max_samples = 160;
    av_channel_layout_default(&ctx->ch_layout, 1);
    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
        goto end;

    ret = av_new_packet(pkt, size);
    if (ret < 0)
        goto end;
    memset(pkt->data, 0, pkt->size);
    if (ilbc) {
        for (int i = 0; i < size / 38; i++) {
            pkt->data[38 * i + 2] = 0x07; /* start index 1, scalar state first */
            pkt->data[38 * i + 3] = (i + 1) << 5;
        }
    }
    pkt->pts = ilbc ? 1000 : 0;
    side = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);
    if (!side) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    AV_WL32(side, skip);
    AV_WL32(side + 4, discard);

    if (ilbc && !drain) {
        /* Replay the packet after flushing a decoder with predictor history. */
        ret = avcodec_send_packet(ctx, pkt);
        if (ret < 0)
            goto end;
        while ((ret = avcodec_receive_frame(ctx, frame)) >= 0)
            av_frame_unref(frame);
        if (ret != AVERROR(EAGAIN))
            goto end;
        avcodec_flush_buffers(ctx);
    }

    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    if (drain) {
        ret = avcodec_send_packet(ctx, NULL);
        if (ret < 0)
            goto end;
    }
    while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
        for (int i = 0; ilbc && i < frame->nb_samples; i++) {
            uint8_t le[2];
            AV_WL16(le, ((const int16_t *)frame->data[0])[i]);
            sum = av_adler32_update(sum, le, sizeof(le));
        }
        nb_samples += frame->nb_samples;
        av_frame_unref(frame);
    }
    ret = ret == (drain ? AVERROR_EOF : AVERROR(EAGAIN)) ? nb_samples : ret;
    if (ilbc && ret >= 0)
        printf("adler %08"PRIx32"\n", sum);

end:
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    return ret;
}

int main(int argc, char **argv)
{
    static const uint32_t cases[][2] = {
        {   0,    0 },
        { 300,    0 },
        {   0,  400 },
        { 300,  400 },
        { 300,  700 },
        { 300,  800 },
        { 300, 1100 },
    };

    if (argc > 1 && (!strcmp(argv[1], "ilbc") || !strcmp(argv[1], "libilbc"))) {
        const AVCodec *codec = avcodec_find_decoder_by_name(argv[1]);
        static const int blocks[][4] = {
            { 3,  10,  20, 1 },
            { 7, 960,   0, 1 }, /* Six skipped blocks, then a retained frame and EOF. */
            { 7, 960,   0, 0 }, /* Same prefix, but without draining or queuing input. */
        };
        for (int i = 0; i < FF_ARRAY_ELEMS(blocks); i++) {
            int ret = decoded_samples(codec, 38 * blocks[i][0], blocks[i][1], blocks[i][2],
                                      blocks[i][3]);
            if (ret < 0) {
                fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
                return 1;
            }
            printf("ilbc %d blocks skip %d discard %d%s: %d samples\n",
                   blocks[i][0], blocks[i][1], blocks[i][2],
                   blocks[i][3] ? "" : " (live after flush)", ret);
        }
        return 0;
    }

    for (int i = 0; i < FF_ARRAY_ELEMS(cases); i++) {
        int ret = decoded_samples(avcodec_find_decoder(AV_CODEC_ID_PCM_S16LE), FRAME_SAMPLES * 2,
                                  cases[i][0], cases[i][1], 1);
        if (ret < 0) {
            fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
            return 1;
        }
        printf("frame %d skip %4"PRIu32" discard %4"PRIu32": %d samples\n",
               FRAME_SAMPLES, cases[i][0], cases[i][1], ret);
    }
    return 0;
}
