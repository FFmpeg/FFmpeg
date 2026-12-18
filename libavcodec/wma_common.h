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

#ifndef AVCODEC_WMA_COMMON_H
#define AVCODEC_WMA_COMMON_H

#include <stdint.h>

#include "libavutil/mathematics.h"

#include "get_bits.h"

struct PutBitContext;
struct AVCodecContext;
struct AVFrame;
struct AVPacket;

/** Copy a frame fragment into the reservoir, keeping the initial byte offset on a fresh frame. */
void ff_wma_copy_bits(struct PutBitContext *pb, GetBitContext *gb, int len, int append);

/** Packet timestamp in samples, falling back to DTS when PTS is missing. */
int64_t ff_wma_packet_pts(const struct AVCodecContext *avctx, const struct AVPacket *pkt,
                          enum AVRounding rounding);

int ff_wma_get_frame_len_bits(int sample_rate, int version,
                              unsigned int decode_flags);

/**
 * Set the timestamp and duration of an output frame and advance the clock.
 * The clock is the position of the next sample in 1/sample_rate units,
 * or AV_NOPTS_VALUE until a packet supplies a timestamp.
 */
void ff_wma_set_frame_pts(const struct AVCodecContext *avctx, struct AVFrame *frame,
                          int64_t *clock, enum AVRounding rounding);

typedef struct WMAEndPadding {
    uint32_t samples;
    uint8_t reason;
} WMAEndPadding;

uint8_t *ff_wma_packet_padding(const struct AVCodecContext *avctx);

/* A metadata-only packet without trim leaves pending padding unchanged. */
void ff_wma_save_padding(struct AVCodecContext *avctx, const struct AVPacket *pkt,
                         WMAEndPadding *end, uint8_t *skip_reason);

/* Reserve output and any deferred trim. Pass end_padding only on drain. */
int ff_wma_get_buffer(struct AVCodecContext *avctx, struct AVFrame *frame, int samples,
                      uint8_t skip_reason, const WMAEndPadding *end_padding);

/* Reserve writable skip side data before consuming input. */
uint8_t *ff_wma_get_padding(struct AVFrame *frame);

/* Restore end padding before decoding the drain frame. */
int ff_wma_restore_end_padding(const WMAEndPadding *padding, struct AVFrame *frame);

/* Keep packet skip on the first output and end padding on the tail. */
void ff_wma_frame_padding(struct AVFrame *frame, int tail);

#endif /* AVCODEC_WMA_COMMON_H */
