/*
 * common code shared by all WMA variants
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

#include "libavutil/attributes.h"
#include "libavutil/common.h"
#include "libavutil/frame.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mathematics.h"
#include "avcodec.h"
#include "internal.h"
#include "put_bits.h"

#include "wma_common.h"

/**
 *@brief Get the samples per frame for this stream.
 *@param sample_rate output sample_rate
 *@param version wma version
 *@param decode_flags codec compression features
 *@return log2 of the number of output samples per frame
 */
av_cold int ff_wma_get_frame_len_bits(int sample_rate, int version,
                                      unsigned int decode_flags)
{
    int frame_len_bits;

    if (sample_rate <= 16000)
        frame_len_bits = 9;
    else if (sample_rate <= 22050 || (sample_rate <= 32000 && version == 1))
        frame_len_bits = 10;
    else if (sample_rate <= 48000 || version < 3)
        frame_len_bits = 11;
    else if (sample_rate <= 96000)
        frame_len_bits = 12;
    else
        frame_len_bits = 13;

    if (version == 3) {
        int tmp = decode_flags & 0x6;
        if (tmp == 0x2)
            ++frame_len_bits;
        else if (tmp == 0x4)
            --frame_len_bits;
        else if (tmp == 0x6)
            frame_len_bits -= 2;
    }

    return frame_len_bits;
}

void ff_wma_copy_bits(PutBitContext *pb, GetBitContext *gb, int len, int append)
{
    int offset = get_bits_count(gb) & 7;
    PutBitContext tmp;

    /* A new frame keeps the leading bits of its first byte. For a
     * continuation, consume the unaligned prefix before copying bytes. */
    if (append && offset) {
        int prefix = FFMIN(8 - offset, len);
        put_bits(pb, prefix, get_bits(gb, prefix));
        len -= prefix;
    }
    ff_copy_bits(pb, gb->buffer + (get_bits_count(gb) >> 3), len + (append ? 0 : offset));
    skip_bits_long(gb, len);

    /* Make the fragment readable without padding the writer's next append. */
    tmp = *pb;
    flush_put_bits(&tmp);
}

int64_t ff_wma_packet_pts(const AVCodecContext *avctx, const AVPacket *pkt,
                          enum AVRounding rounding)
{
    const int64_t pts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;

    if (pts == AV_NOPTS_VALUE || avctx->pkt_timebase.num <= 0 || avctx->pkt_timebase.den <= 0)
        return AV_NOPTS_VALUE;
    return av_rescale_q_rnd(pts, avctx->pkt_timebase, (AVRational){ 1, avctx->sample_rate }, rounding);
}

/* The generic decoder clears the leading skip in last_pkt_props after
 * delivering the first output of a partially consumed packet. */
uint8_t *ff_wma_packet_padding(const AVCodecContext *avctx)
{
    size_t size;
    uint8_t *data = av_packet_get_side_data(avctx->internal->last_pkt_props,
                                            AV_PKT_DATA_SKIP_SAMPLES, &size);
    return size >= 10 ? data : NULL;
}

void ff_wma_set_frame_pts(const AVCodecContext *avctx, AVFrame *frame,
                          int64_t *clock, enum AVRounding rounding)
{
    const AVRational tb = { 1, avctx->sample_rate };
    int64_t next_pts;

    if (avctx->pkt_timebase.num <= 0 || avctx->pkt_timebase.den <= 0)
        return;
    if (*clock == AV_NOPTS_VALUE) {
        /* A carry without a clock cannot borrow the next packet's DTS. */
        frame->pts = frame->pkt_dts = AV_NOPTS_VALUE;
        frame->duration = av_rescale_q(frame->nb_samples, tb, avctx->pkt_timebase);
        return;
    }
    frame->pts      = av_rescale_q_rnd(*clock, tb, avctx->pkt_timebase, rounding);
    *clock          = av_sat_add64(*clock, frame->nb_samples);
    next_pts        = av_rescale_q_rnd(*clock, tb, avctx->pkt_timebase, rounding);
    frame->duration = frame->pts == AV_NOPTS_VALUE || next_pts == AV_NOPTS_VALUE ?
                      0 : av_sat_sub64(next_pts, frame->pts);
}

/* Keep the skip if this packet produces no frame. Once a frame takes
 * the skip, the generic decoder clears it from last_pkt_props. */
void ff_wma_save_leading_skip(AVCodecContext *avctx, uint8_t *reason, const AVPacket *pkt)
{
    size_t size;
    const uint8_t *padding = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &size);

    if (size >= 10 && AV_RL32(padding)) {
        avctx->internal->skip_samples = FFMIN(AV_RL32(padding), INT_MAX);
        *reason = padding[8];
    }
}

int ff_wma_restore_skip_reason(AVCodecContext *avctx, uint8_t reason, AVFrame *frame)
{
    /* A skip deferred from a packet without output keeps its own reason.
     * Reserve side data before consuming the buffered frame. */
    if ((avctx->flags2 & AV_CODEC_FLAG2_SKIP_MANUAL) && avctx->internal->skip_samples) {
        uint8_t *data = ff_wma_get_padding(frame);
        if (!data)
            return AVERROR(ENOMEM);
        if (!AV_RL32(data))
            data[8] = reason;
    }
    return 0;
}

void ff_wma_save_end_padding(WMAEndPadding *padding, const AVPacket *pkt)
{
    size_t size;
    const uint8_t *sd = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &size);

    if (size >= 10) {
        padding->samples = AV_RL32(sd + 4);
        padding->reason = sd[9];
    } else if (pkt->size) {
        *padding = (WMAEndPadding){ 0 };
    }
}

uint8_t *ff_wma_get_padding(AVFrame *frame)
{
    AVFrameSideData *sd = av_frame_get_side_data(frame, AV_FRAME_DATA_SKIP_SAMPLES);

    if (!sd || sd->size < 10) {
        sd = av_frame_side_data_new(&frame->side_data, &frame->nb_side_data,
                                    AV_FRAME_DATA_SKIP_SAMPLES, 10,
                                    AV_FRAME_SIDE_DATA_FLAG_REPLACE);
        if (!sd)
            return NULL;
        memset(sd->data, 0, 10);
    }
    return sd->data;
}

int ff_wma_restore_end_padding(const WMAEndPadding *padding, AVFrame *frame)
{
    uint8_t *data;

    if (!padding->samples) {
        av_frame_remove_side_data(frame, AV_FRAME_DATA_SKIP_SAMPLES);
        return 0;
    }
    if (!(data = ff_wma_get_padding(frame)))
        return AVERROR(ENOMEM);
    memset(data, 0, 10);
    AV_WL32(data + 4, padding->samples);
    data[9] = padding->reason;
    return 0;
}

void ff_wma_frame_padding(AVFrame *frame, int tail)
{
    AVFrameSideData *sd = av_frame_get_side_data(frame, AV_FRAME_DATA_SKIP_SAMPLES);

    if (!sd || sd->size < 10)
        return;
    if (tail) {
        AV_WL32(sd->data, 0);
        AV_WL32(sd->data + 4, FFMIN(AV_RL32(sd->data + 4), frame->nb_samples));
    } else
        AV_WL32(sd->data + 4, 0);
}
