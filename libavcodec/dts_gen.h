/*
 * Copyright (c) 2026 Zhao Zhili <quinkblack@foxmail.com>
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

#ifndef AVCODEC_DTS_GEN_H
#define AVCODEC_DTS_GEN_H

#include <stdint.h>

#include "libavutil/opt.h"

#include "avcodec.h"

// Special value for reorder delay.
// Asks the encoder to pick a value itself.
#define FF_DTS_GEN_DELAY_AUTO -1
// Leaves pkt->dts unset.
#define FF_DTS_GEN_DELAY_SKIP -2
#define FF_DTS_GEN_DELAY_MAX   16

/* AVOption entries for the reorder_delay option. The encoder resolves
 * FF_DTS_GEN_DELAY_AUTO before passing the value to ff_dts_gen_init().
 */
#define FF_DTS_GEN_REORDER_DELAY_OPTION(offset, flags)                                                                                          \
    { "reorder_delay", "Reorder delay in frames used to generate dts; a value below the real reorder depth makes dts non-monotonic",            \
      offset, AV_OPT_TYPE_INT, { .i64 = FF_DTS_GEN_DELAY_AUTO }, FF_DTS_GEN_DELAY_SKIP, FF_DTS_GEN_DELAY_MAX, flags, .unit = "reorder_delay" }, \
    { "auto", "Derive the delay from the encoder configuration",                                                                                \
        0, AV_OPT_TYPE_CONST, { .i64 = FF_DTS_GEN_DELAY_AUTO }, 0, 0, flags, .unit = "reorder_delay" },                                         \
    { "skip", "Leave dts unset for codecs that support reordering",                                                                             \
        0, AV_OPT_TYPE_CONST, { .i64 = FF_DTS_GEN_DELAY_SKIP }, 0, 0, flags, .unit = "reorder_delay" }

/* Derives pkt->dts for packets emitted in decode order from their pts and
 * the reorder delay. Packets are not reordered.
 */
typedef struct FFDTSGen {
    /* Configuration, fixed by ff_dts_gen_init(). */
    int     delay;

    /* Input side: the pts of input frames. */
    int64_t first_in_pts;
    int64_t prev_in_pts;
    /* First increasing interval between two input pts. */
    int64_t step;

    /* Output side: the dts of output packets. */
    /* pts values kept in ascending order; window[0] is the next dts. */
    int64_t window[FF_DTS_GEN_DELAY_MAX + 1];
    int64_t prev_dts;
    int     started;
    int     warned;
} FFDTSGen;

/* Prepares g for packets emitted in decode order. delay is the reorder
 * depth: the largest number of frames that precede a frame in decode
 * order but follow it in display order. It is FF_DTS_GEN_DELAY_SKIP or a
 * count in [0, FF_DTS_GEN_DELAY_MAX]; the caller resolves
 * FF_DTS_GEN_DELAY_AUTO.
 *
 * Codecs without AV_CODEC_PROP_REORDER get dts == pts whatever delay is.
 * g->delay holds the effective value, which a caller can publish as
 * avctx->has_b_frames. A count above the real depth lowers every dts by
 * the excess frames; a count below it produces dts values that do not
 * increase, which is logged.
 *
 * Returns 0 on success or AVERROR(EINVAL) for any other delay.
 */
av_cold int ff_dts_gen_init(const AVCodecContext *avctx, FFDTSGen *g,
                            int delay);

/* Records the pts of an input frame, in display order. The first
 * increasing interval spaces the dts values of the first packets, so it is
 * latched. AV_NOPTS_VALUE is ignored.
 */
void ff_dts_gen_record_pts(FFDTSGen *g, int64_t pts);

/* Sets pkt->dts. Call once per output packet, in output order, after
 * setting pkt->pts. pkt->dts becomes AV_NOPTS_VALUE when g uses
 * FF_DTS_GEN_DELAY_SKIP or pkt->pts is AV_NOPTS_VALUE.
 *
 * The first delay packets get dts values below the first input pts, or
 * below the pts of the first packet when that is earlier, spaced by the
 * interval recorded by ff_dts_gen_record_pts(), or by avctx->framerate, or
 * by one tick when neither is known.
 */
void ff_dts_gen_fill_pkt(AVCodecContext *avctx, FFDTSGen *g, AVPacket *pkt);

/* Drops the buffered timestamps and the recorded input pts and interval,
 * keeping the configured delay.
 */
av_cold void ff_dts_gen_reset(FFDTSGen *g);

#endif /* AVCODEC_DTS_GEN_H */
