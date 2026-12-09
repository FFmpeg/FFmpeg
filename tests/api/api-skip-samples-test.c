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

static uint32_t frame_checksum(uint32_t sum, const AVFrame *frame)
{
    const int channels = frame->ch_layout.nb_channels;
    const int planar = av_sample_fmt_is_planar(frame->format);

    for (int j = 0; j < frame->nb_samples; j++)
        for (int ch = 0; ch < channels; ch++) {
            const int16_t *samples = (const int16_t *)frame->extended_data[planar ? ch : 0];
            uint8_t sample[2];
            AV_WL16(sample, samples[planar ? j : j * channels + ch]);
            sum = av_adler32_update(sum, sample, sizeof(sample));
        }
    return sum;
}

static int make_trimmed_packet(AVPacket *pkt, int size, uint32_t skip, uint32_t discard)
{
    uint8_t *side;
    int ret = av_new_packet(pkt, size);
    if (ret < 0)
        return ret;
    memset(pkt->data, 0, size);
    side = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);
    if (!side)
        return AVERROR(ENOMEM);
    AV_WL32(side, skip);
    AV_WL32(side + 4, discard);
    return 0;
}

static int decoded_samples(const AVCodec *codec, int size, uint32_t skip, uint32_t discard,
                           int drain)
{
    int ilbc = codec && codec->id == AV_CODEC_ID_ILBC;
    AVCodecContext *ctx = NULL;
    AVPacket *pkt = NULL;
    AVFrame *frame = NULL;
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

    ret = make_trimmed_packet(pkt, size, skip, discard);
    if (ret < 0)
        goto end;
    if (ilbc) {
        for (int i = 0; i < size / 38; i++) {
            pkt->data[38 * i + 2] = 0x07; /* start index 1, scalar state first */
            pkt->data[38 * i + 3] = (i + 1) << 5;
        }
    }
    pkt->pts = ilbc ? 1000 : 0;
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
        if (ilbc)
            sum = frame_checksum(sum, frame);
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

static int test_blocks(const char *name)
{
    static const struct {
        enum AVCodecID id;
        int block_align, channels, bits, size, skip, discard, short_block;
    } configs[] = {
        { AV_CODEC_ID_GSM_MS,        65, 1, 0, 130, 40,  80 },
        /* Five 10-byte blocks despite the declared 8-byte alignment. */
        { AV_CODEC_ID_G729,           8, 1, 0,  50,  0,  20 },
        /* Two full blocks and a half block, trimmed in the half block. */
        { AV_CODEC_ID_ADPCM_MS,      64, 2, 4, 160,  0,  16, 1 },
        { AV_CODEC_ID_ADPCM_IMA_WAV, 64, 1, 4, 160,  0,  40, 1 },
        { AV_CODEC_ID_ADPCM_IMA_QT,  68, 2, 4, 136, 40,  16 },
    };
    const AVCodec *codec = avcodec_find_decoder_by_name(name);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    unsigned i = 0;
    int ret = AVERROR(ENOMEM);

    while (codec && i < FF_ARRAY_ELEMS(configs) && configs[i].id != codec->id)
        i++;
    if (!codec || i == FF_ARRAY_ELEMS(configs) || !ctx || !pkt || !frame)
        goto end;
    ctx->sample_rate  = 8000;
    ctx->pkt_timebase = (AVRational){ 1, ctx->sample_rate };
    ctx->block_align  = configs[i].block_align;
    ctx->bits_per_coded_sample = configs[i].bits;
    av_channel_layout_default(&ctx->ch_layout, configs[i].channels);
    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
        goto end;

    if (codec->id == AV_CODEC_ID_GSM_MS) {
        AVCodecParameters par = { .codec_id = AV_CODEC_ID_GSM, .sample_rate = 8000 };
        printf("GSM without alignment, estimated samples: %d\n", av_get_audio_frame_duration2(&par, 66));
    }
    /* Decode one packet of several coded blocks and print each output frame. */
    ret = make_trimmed_packet(pkt, configs[i].size, configs[i].skip, configs[i].discard);
    if (ret < 0)
        goto end;
    if (codec->id == AV_CODEC_ID_G729)
        for (int j = 0; j < pkt->size; j++)
            pkt->data[j] = j + 1;
    if (codec->id == AV_CODEC_ID_ADPCM_IMA_QT)
        for (int j = 34; j < pkt->size; j += 68)
            AV_WB16(pkt->data + j, 256); /* Nonzero right-channel predictor. */
    pkt->pts = pkt->dts = 1000;
    pkt->duration = av_get_audio_frame_duration(ctx, pkt->size);
    if (configs[i].short_block)
        printf("short final block, discard %d, estimated samples: %"PRId64"\n",
               configs[i].discard, pkt->duration);
    else
        printf("grouped %s, estimated samples: %"PRId64"\n", codec->name, pkt->duration);

    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
        printf("%d samples, pts=%"PRId64", %08"PRIx32", duration=%"PRId64"\n",
               frame->nb_samples, frame->pts, frame_checksum(1, frame), frame->duration);
        av_frame_unref(frame);
    }
    if (ret == AVERROR(EAGAIN))
        ret = 0;

end:
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    if (ret < 0)
        fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
    return ret < 0;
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
    if (argc > 1)
        return test_blocks(argv[1]);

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
