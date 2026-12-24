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
 * @file
 * Merge E-AC-3 frames into packets of six audio blocks.
 */

#include <string.h>

#include "libavutil/intreadwrite.h"
#include "libavutil/mathematics.h"
#include "libavcodec/bsf.h"
#include "libavcodec/bsf_internal.h"
#include "libavcodec/ac3_parser_internal.h"

typedef struct EAC3MergeContext {
    AVPacket partial;
    AVPacket rest;        ///< end of a packet that holds several samples
    int64_t rest_samples; ///< samples already taken from that packet
    int num_blocks;
    int sample_rate;
    int started;          ///< a sample was output
} EAC3MergeContext;

/* Count the blocks of a packet, up to the wanted number, and set split to the
 * offset of the frame after them. Dependent frames describe the same blocks
 * as their independent frame. Data after the valid frames stays with them. */
static int count_blocks(const AVPacket *pkt, int wanted, int *split, int *sample_rate)
{
    AC3HeaderInfo header, *hdr = &header;
    int blocks = 0;

    for (int offset = 0; offset < pkt->size; offset += hdr->frame_size) {
        if (avpriv_ac3_parse_header(&hdr, pkt->data + offset, pkt->size - offset) < 0 ||
            hdr->frame_size > pkt->size - offset)
            break;
        if (hdr->frame_type == EAC3_FRAME_TYPE_DEPENDENT) {
            if (!blocks)
                return AVERROR_INVALIDDATA;
            continue;
        }
        if (blocks == wanted) {
            *split = offset;
            break;
        }
        blocks += hdr->num_blocks;
        *sample_rate = hdr->sample_rate;
    }
    return blocks ? blocks : AVERROR_INVALIDDATA;
}

static uint8_t *skip_samples(const AVPacket *pkt)
{
    size_t size;
    uint8_t *data = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &size);
    return size >= 10 ? data : NULL;
}

static void drop_partial(EAC3MergeContext *s)
{
    av_packet_unref(&s->partial);
    av_packet_unref(&s->rest);
    s->rest_samples = 0;
    s->num_blocks   = 0;
}

static int64_t samples_to_ts(AVBSFContext *ctx, int64_t samples)
{
    EAC3MergeContext *s = ctx->priv_data;
    return av_rescale_q(samples, (AVRational){ 1, s->sample_rate }, ctx->time_base_in);
}

/* A block is 256 samples, whatever the durations of the frames were. */
static int output_sample(AVBSFContext *ctx, AVPacket *pkt)
{
    EAC3MergeContext *s = ctx->priv_data;

    av_packet_move_ref(pkt, &s->partial);
    pkt->duration = samples_to_ts(ctx, s->num_blocks * 256);
    s->num_blocks = 0;
    s->started    = 1;
    return 0;
}

static int eac3_frame_merge_filter(AVBSFContext *ctx, AVPacket *pkt)
{
    EAC3MergeContext *s = ctx->priv_data;
    AVPacket *out = &s->partial;
    int from_rest = s->rest.size, split = 0, blocks, ret;
    uint8_t *skip, *trim;
    int64_t shift;

    if (from_rest) {
        av_packet_move_ref(pkt, &s->rest);
    } else {
        ret = ff_bsf_get_packet_ref(ctx, pkt);
        /* Only the last sample may be short. */
        if (ret == AVERROR_EOF && s->num_blocks)
            return output_sample(ctx, pkt);
        if (ret < 0 || !pkt->size && !s->num_blocks)
            return ret;
        /* Side data alone would overtake the unfinished sample. */
        if (!pkt->size) {
            av_packet_unref(pkt);
            return AVERROR(EAGAIN);
        }
    }

    blocks = count_blocks(pkt, 6 - s->num_blocks, &split, &s->sample_rate);
    if (blocks < 0 && !s->started) {
        av_log(ctx, AV_LOG_WARNING, "Dropping invalid packet from start of the stream\n");
        av_packet_unref(pkt);
        return AVERROR(EAGAIN);
    }
    if (blocks < 0 || blocks > 6 - s->num_blocks) {
        av_log(ctx, AV_LOG_ERROR, "Invalid E-AC-3 packet, or sample of more than six blocks\n");
        ret = AVERROR_INVALIDDATA;
        goto fail;
    }

    if (split) {
        ret = av_packet_ref(&s->rest, pkt);
        if (ret < 0)
            goto fail;
        s->rest.data += split;
        s->rest.size -= split;
        pkt->size     = split;
        /* The start skip belongs to the first sample, the end trim to the last. */
        if ((skip = skip_samples(pkt)))
            AV_WL32(skip + 4, 0);
        if ((skip = skip_samples(&s->rest)))
            AV_WL32(skip, 0);
    } else if (!from_rest && !s->num_blocks && blocks == 6) {
        s->started = 1;
        return 0;
    }

    /* The rest keeps the timestamps of its packet, so that rounding errors do not add up. */
    shift = samples_to_ts(ctx, s->rest_samples);
    if (pkt->pts != AV_NOPTS_VALUE)
        pkt->pts = av_sat_add64(pkt->pts, shift);
    if (pkt->dts != AV_NOPTS_VALUE)
        pkt->dts = av_sat_add64(pkt->dts, shift);
    s->rest_samples = split ? s->rest_samples + blocks * 256 : 0;

    if (!s->num_blocks) {
        av_packet_move_ref(out, pkt);
        /* The next frame must not follow the data in place of the padding. */
        if (split && (ret = av_packet_make_writable(out)) < 0)
            goto fail;
    } else {
        trim = skip_samples(pkt);
        skip = skip_samples(out);
        if (trim && skip) {
            /* Keep the opening skip. */
            memcpy(skip + 4, trim + 4, 4);
            skip[9] = trim[9];
        } else if (trim) {
            skip = av_packet_new_side_data(out, AV_PKT_DATA_SKIP_SAMPLES, 10);
            if (!skip) {
                ret = AVERROR(ENOMEM);
                goto fail;
            }
            memcpy(skip, trim, 10);
        }
        ret = av_grow_packet(out, pkt->size);
        if (ret < 0)
            goto fail;
        memcpy(out->data + out->size - pkt->size, pkt->data, pkt->size);
        av_packet_unref(pkt);
    }
    s->num_blocks += blocks;
    if (s->num_blocks < 6)
        return AVERROR(EAGAIN);
    return output_sample(ctx, pkt);

fail:
    /* A caller may continue after an error. Do not merge across it. */
    av_packet_unref(pkt);
    drop_partial(s);
    return ret;
}

static av_cold void eac3_frame_merge_flush(AVBSFContext *ctx)
{
    EAC3MergeContext *s = ctx->priv_data;

    drop_partial(s);
    s->started = 0;
}

static const enum AVCodecID codec_ids[] = {
    AV_CODEC_ID_EAC3, AV_CODEC_ID_NONE,
};

const FFBitStreamFilter ff_eac3_frame_merge_bsf = {
    .p.name         = "eac3_frame_merge",
    .p.codec_ids    = codec_ids,
    .priv_data_size = sizeof(EAC3MergeContext),
    .flush          = eac3_frame_merge_flush,
    .close          = eac3_frame_merge_flush,
    .filter         = eac3_frame_merge_filter,
};
