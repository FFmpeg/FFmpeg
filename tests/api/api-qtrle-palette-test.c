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

#include <stdio.h>
#include <string.h>

#include "libavcodec/avcodec.h"
#include "libavutil/intreadwrite.h"

static int decode(AVCodecContext *ctx, const AVPacket *packet, AVFrame *frame)
{
    int ret = avcodec_send_packet(ctx, packet);

    return ret < 0 ? ret : avcodec_receive_frame(ctx, frame);
}

int main(void)
{
    /* One literal run of four palette indices. */
    static const uint8_t coded[] = { 0, 0, 0, 13, 0, 0, 1, 1, 1, 2, 3, 4, 255 };
    static const uint8_t no_change[] = { 0, 0, 0, 7, 0, 0, 0 };
    static const uint8_t pixels[] = { 1, 2, 3, 4 };
    AVCodecContext *ctx = avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_QTRLE));
    AVPacket *packet = av_packet_alloc();
    AVFrame *held = av_frame_alloc();
    AVFrame *duplicate = av_frame_alloc();
    uint8_t *palette;
    int ret = 1;

    if (!ctx || !packet || !held || !duplicate)
        goto end;
    ctx->width = 4;
    ctx->height = 1;
    ctx->bits_per_coded_sample = 8;
    if (avcodec_open2(ctx, NULL, NULL) < 0 ||
        av_new_packet(packet, sizeof(coded)) < 0)
        goto end;
    memcpy(packet->data, coded, sizeof(coded));
    palette = av_packet_new_side_data(packet, AV_PKT_DATA_PALETTE, AVPALETTE_SIZE);
    if (!palette)
        goto end;
    AV_WN32(palette + 4, 0xff123456);
    if (decode(ctx, packet, held) < 0)
        goto end;

    /* A "no change" packet with a new palette recolors the picture
     * without touching the frame returned before. */
    av_shrink_packet(packet, sizeof(no_change));
    memcpy(packet->data, no_change, sizeof(no_change));
    AV_WN32(palette + 4, 0xff654321);
    if (decode(ctx, packet, duplicate) < 0 ||
        memcmp(duplicate->data[0], pixels, sizeof(pixels)) ||
        AV_RN32(duplicate->data[1] + 4) != 0xff654321 ||
        AV_RN32(held->data[1] + 4) != 0xff123456)
        goto end;
    ret = 0;

end:
    if (ret)
        fprintf(stderr, "QTRLE duplicate palette test failed\n");
    av_frame_free(&duplicate);
    av_frame_free(&held);
    av_packet_free(&packet);
    avcodec_free_context(&ctx);
    return ret;
}
