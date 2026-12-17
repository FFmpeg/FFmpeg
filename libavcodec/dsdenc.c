/*
 * Direct Stream Digital (DSD) encoder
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

/**
 * @file
 * DSD (Direct Stream Digital) "encoder": AV_SAMPLE_FMT_DSD is already
 * the bitstream, so packets are the samples, bit-reversed or split
 * into per-channel planes as the codec id requires.
 */

#include <string.h>

#include "libavutil/reverse.h"
#include "avcodec.h"
#include "codec_internal.h"
#include "encode.h"

/** Samples per channel in a planar packet, the DSF block size. */
#define DSD_PLANAR_FRAME_SIZE 4096

static av_cold int dsd_encode_init(AVCodecContext *avctx)
{
    const int channels = avctx->ch_layout.nb_channels;

    avctx->bits_per_coded_sample = 8;
    avctx->block_align           = channels;
    if (avctx->codec_id != AV_CODEC_ID_DSD_MSBF) {
        avctx->frame_size   = DSD_PLANAR_FRAME_SIZE;
        avctx->block_align *= DSD_PLANAR_FRAME_SIZE;
    }
    avctx->bit_rate = 8LL * channels * avctx->sample_rate;
    return 0;
}

static void pack(AVCodecContext *avctx, uint8_t *dst, const uint8_t *src,
                 int nb_samples)
{
    const int channels = avctx->ch_layout.nb_channels;
    const int reverse  = avctx->codec_id == AV_CODEC_ID_DSD_LSBF_PLANAR;

    if (avctx->codec_id == AV_CODEC_ID_DSD_MSBF) {
        memcpy(dst, src, nb_samples * channels);
        return;
    }

    for (int ch = 0; ch < channels; ch++) {
        uint8_t *plane = dst + ch * nb_samples;
        for (int i = 0; i < nb_samples; i++) {
            const uint8_t byte = src[i * channels + ch];
            plane[i] = reverse ? ff_reverse[byte] : byte;
        }
    }
}

static int dsd_encode_frame(AVCodecContext *avctx, AVPacket *avpkt,
                            const AVFrame *frame, int *got_packet_ptr)
{
    int64_t size = frame->nb_samples * (int64_t)avctx->ch_layout.nb_channels;
    int ret;

    if ((ret = ff_get_encode_buffer(avctx, avpkt, size, 0)) < 0)
        return ret;

    pack(avctx, avpkt->data, frame->data[0], frame->nb_samples);

    *got_packet_ptr = 1;
    return 0;
}

#define DSD_ENCODER(id_, name_, long_name_, capabilities_) \
const FFCodec ff_ ## name_ ## _encoder = { \
    .p.name         = #name_, \
    CODEC_LONG_NAME(long_name_), \
    .p.type         = AVMEDIA_TYPE_AUDIO, \
    .p.id           = AV_CODEC_ID_ ## id_, \
    .p.capabilities = capabilities_, \
    CODEC_SAMPLEFMTS(AV_SAMPLE_FMT_DSD), \
    .init           = dsd_encode_init, \
    FF_CODEC_ENCODE_CB(dsd_encode_frame), \
};

DSD_ENCODER(DSD_MSBF, dsd_msbf,
            "DSD (Direct Stream Digital), most significant bit first",
            AV_CODEC_CAP_VARIABLE_FRAME_SIZE)
DSD_ENCODER(DSD_MSBF_PLANAR, dsd_msbf_planar,
            "DSD (Direct Stream Digital), most significant bit first, planar",
            AV_CODEC_CAP_SMALL_LAST_FRAME)
DSD_ENCODER(DSD_LSBF_PLANAR, dsd_lsbf_planar,
            "DSD (Direct Stream Digital), least significant bit first, planar",
            AV_CODEC_CAP_SMALL_LAST_FRAME)
