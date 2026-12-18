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
 * Like Microsoft's decoders, decoders set the clock, the timestamp of the
 * next output sample in 1/sample_rate or AV_NOPTS_VALUE, from each packet
 * timestamp and count the samples output since.
 */
void ff_wma_set_frame_pts(const struct AVCodecContext *avctx, struct AVFrame *frame,
                          int64_t *clock, enum AVRounding rounding);

uint8_t *ff_wma_packet_padding(const struct AVCodecContext *avctx);

typedef struct WMAEndPadding {
    uint32_t samples;
    uint8_t reason;
} WMAEndPadding;

/* Save a leading skip for the next output, including its manual trim reason. */
void ff_wma_save_leading_skip(struct AVCodecContext *avctx, uint8_t *reason,
                              const struct AVPacket *pkt);
int ff_wma_restore_skip_reason(struct AVCodecContext *avctx, uint8_t reason,
                               struct AVFrame *frame);

/* Only coded packets and explicit trim updates change the end padding. */
void ff_wma_save_end_padding(WMAEndPadding *padding, const struct AVPacket *pkt);

/* Reserve writable skip side data before consuming input. */
uint8_t *ff_wma_get_padding(struct AVFrame *frame);

/* Restore end padding before decoding the drain frame. */
int ff_wma_restore_end_padding(const WMAEndPadding *padding, struct AVFrame *frame);

/* Leading skip belongs to packet output, end padding to the drained tail. */
void ff_wma_frame_padding(struct AVFrame *frame, int tail);

#endif /* AVCODEC_WMA_COMMON_H */
