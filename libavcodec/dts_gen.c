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

#include "libavutil/common.h"
#include "libavutil/log.h"
#include "libavutil/mathematics.h"

#include "codec_desc.h"
#include "dts_gen.h"

av_cold int ff_dts_gen_init(const AVCodecContext *avctx, FFDTSGen *g,
                            int delay)
{
    if (delay < FF_DTS_GEN_DELAY_SKIP || delay > FF_DTS_GEN_DELAY_MAX ||
        delay == FF_DTS_GEN_DELAY_AUTO)
        return AVERROR(EINVAL);

    /* Without reordering dts equals pts, and receive_packet encoders get no
     * generic fallback that sets it, so FF_DTS_GEN_DELAY_SKIP is not honoured.
     */
    if (!(avctx->codec_descriptor->props & AV_CODEC_PROP_REORDER))
        delay = 0;

    *g = (FFDTSGen) {
        .delay        = delay,
        .prev_dts     = AV_NOPTS_VALUE,
        .first_in_pts = AV_NOPTS_VALUE,
        .prev_in_pts  = AV_NOPTS_VALUE,
    };

    return 0;
}

void ff_dts_gen_record_pts(FFDTSGen *g, int64_t pts)
{
    if (pts == AV_NOPTS_VALUE)
        return;

    if (g->first_in_pts == AV_NOPTS_VALUE)
        g->first_in_pts = pts;

    if (!g->step && g->prev_in_pts != AV_NOPTS_VALUE && pts > g->prev_in_pts)
        g->step = av_sat_sub64(pts, g->prev_in_pts);

    g->prev_in_pts = pts;
}

static int64_t dts_gen_step(const AVCodecContext *avctx)
{
    if (avctx->framerate.num > 0 && avctx->framerate.den > 0) {
        int64_t step = av_rescale_q(1,
                                    (AVRational) { avctx->framerate.den,
                                                   avctx->framerate.num },
                                    avctx->time_base);
        if (step > 0)
            return step;
    }

    return 1;
}

void ff_dts_gen_fill_pkt(AVCodecContext *avctx, FFDTSGen *g, AVPacket *pkt)
{
    int64_t dts;

    if (g->delay == FF_DTS_GEN_DELAY_SKIP || pkt->pts == AV_NOPTS_VALUE) {
        pkt->dts = AV_NOPTS_VALUE;
        return;
    }

    if (!g->started) {
        /* A decoder needs delay frames of reordering buffer, so the first
         * delay packets decode before the first frame is presented and get
         * timestamps extrapolated from the interval between input frames.
         * The first packet need not carry the earliest pts, for instance
         * when an encoder emits a reference picture before the pictures
         * that precede it in presentation order, so the first input frame
         * anchors the extrapolation as well.
         */
        int64_t step = g->step > 0 ? g->step : dts_gen_step(avctx);
        int64_t first_pts = g->first_in_pts != AV_NOPTS_VALUE ?
                            FFMIN(g->first_in_pts, pkt->pts) : pkt->pts;

        /* Any positive step keeps these timestamps increasing, so clamping
         * an absurd interval only keeps the product in range.
         */
        step = FFMIN(step, INT64_MAX / (FF_DTS_GEN_DELAY_MAX + 1));

        for (int i = 1; i <= g->delay; i++)
            g->window[i] = av_sat_sub64(first_pts, (g->delay + 1 - i) * step);
        g->started = 1;
    }

    g->window[0] = pkt->pts;
    for (int i = 0; i < g->delay && g->window[i] > g->window[i + 1]; i++)
        FFSWAP(int64_t, g->window[i], g->window[i + 1]);

    dts = g->window[0];

    /* Reached when delay is below the real reorder depth, or when two input
     * frames share a pts, which no delay can fix.
     */
    if (g->prev_dts != AV_NOPTS_VALUE && dts <= g->prev_dts)
        av_log_once(avctx, AV_LOG_ERROR, AV_LOG_VERBOSE, &g->warned,
                    "Generated dts %"PRId64" does not increase over %"PRId64"; "
                    "raise reorder_delay, or check that the input pts values "
                    "are strictly increasing.\n", dts, g->prev_dts);

    g->prev_dts = dts;
    pkt->dts    = dts;
}

av_cold void ff_dts_gen_reset(FFDTSGen *g)
{
    g->first_in_pts = AV_NOPTS_VALUE;
    g->prev_in_pts  = AV_NOPTS_VALUE;
    g->step         = 0;
    g->prev_dts     = AV_NOPTS_VALUE;
    g->started      = 0;
    g->warned       = 0;
}
