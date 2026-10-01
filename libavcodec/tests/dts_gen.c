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

#include "libavutil/macros.h"

#include "libavcodec/avcodec.h"
#include "libavcodec/codec_desc.h"
#include "libavcodec/dts_gen.h"

#define NP AV_NOPTS_VALUE

/* Pts of the input frames, in display order. */
static const int64_t cfr[] = { 0, 10, 20, 30, 40, 50, 60, 70, 80 };
static const int64_t vfr[] = { 0, 5, 25, 45, 65, 85, 105, 125, 145 };

/* Pts of the output packets, in decode order. */
static const int64_t cfr_out[] = { 0, 40, 20, 10, 30, 80, 60, 50, 70 };
static const int64_t vfr_out[] = { 0, 65, 25, 5, 45, 145, 105, 85, 125 };

typedef struct Case {
    const char *name;
    enum AVCodecID id;
    int delay;
    AVRational framerate;
    const int64_t *input;   /* passed to ff_dts_gen_record_pts() */
    int nb_input;
    const int64_t *pts;     /* pts of the output packets */
    int nb;
    const int64_t *dts;     /* expected dts of each output packet */
    int warned;             /* whether a dts that does not increase is reported */
} Case;

#define ARRAY(a)  a, FF_ARRAY_ELEMS(a)
#define SEQ(...)  (const int64_t[]) { __VA_ARGS__ }, \
                  FF_ARRAY_ELEMS(((const int64_t[]) { __VA_ARGS__ }))
#define DTS(...)  (const int64_t[]) { __VA_ARGS__ }

static const Case cases[] = {
    { "no reordering", AV_CODEC_ID_H264, 0, { 0, 0 },
      ARRAY(cfr), ARRAY(cfr), DTS(0, 10, 20, 30, 40, 50, 60, 70, 80) },
    { "reordering", AV_CODEC_ID_H264, 2, { 0, 0 },
      ARRAY(cfr), ARRAY(cfr_out), DTS(-20, -10, 0, 10, 20, 30, 40, 50, 60) },
    { "variable frame rate", AV_CODEC_ID_H264, 2, { 0, 0 },
      ARRAY(vfr), ARRAY(vfr_out), DTS(-10, -5, 0, 5, 25, 45, 65, 85, 105) },
    { "delay above depth", AV_CODEC_ID_H264, 4, { 0, 0 },
      ARRAY(cfr), ARRAY(cfr_out), DTS(-40, -30, -20, -10, 0, 10, 20, 30, 40) },
    { "skip", AV_CODEC_ID_H264, FF_DTS_GEN_DELAY_SKIP, { 0, 0 },
      ARRAY(cfr), ARRAY(cfr_out), DTS(NP, NP, NP, NP, NP, NP, NP, NP, NP) },
    /* The window reproduces the repeated pts, so dts stalls. */
    { "repeated pts", AV_CODEC_ID_H264, 1, { 0, 0 },
      SEQ(0, 1, 1, 2), SEQ(0, 1, 1, 2), DTS(-1, 0, 1, 1), 1 },
    /* The first dts values step by the recorded interval, else by the
     * frame rate, else by one tick.
     */
    { "recorded interval", AV_CODEC_ID_H264, 2, { 50, 1 },
      ARRAY(cfr), ARRAY(cfr_out), DTS(-20, -10, 0, 10, 20, 30, 40, 50, 60) },
    { "frame rate", AV_CODEC_ID_H264, 2, { 50, 1 },
      NULL, 0, ARRAY(cfr_out), DTS(-40, -20, 0, 10, 20, 30, 40, 50, 60) },
    { "one tick", AV_CODEC_ID_H264, 2, { 0, 0 },
      NULL, 0, ARRAY(cfr_out), DTS(-2, -1, 0, 10, 20, 30, 40, 50, 60) },
    /* The first packet follows frames that precede it in presentation
     * order, so the first input pts anchors the first dts values.
     */
    { "first packet not earliest", AV_CODEC_ID_H264, 2, { 0, 0 },
      SEQ(0, 10, 20, 30, 40, 50), SEQ(20, 0, 10, 50, 30, 40),
      DTS(-20, -10, 0, 10, 20, 30) },
    /* AV1 does not reorder, so dts equals pts whatever the delay. */
    { "codec without reordering", AV_CODEC_ID_AV1, FF_DTS_GEN_DELAY_SKIP,
      { 0, 0 }, ARRAY(cfr), ARRAY(cfr), DTS(0, 10, 20, 30, 40, 50, 60, 70, 80) },
};

static AVCodecContext *alloc_context(enum AVCodecID id, AVRational framerate)
{
    AVCodecContext *avctx = avcodec_alloc_context3(NULL);

    if (avctx) {
        avctx->codec_id         = id;
        avctx->codec_descriptor = avcodec_descriptor_get(id);
        avctx->time_base        = (AVRational) { 1, 1000 };
        avctx->framerate        = framerate;
    }
    return avctx;
}

static int run_case(const Case *c)
{
    AVCodecContext *avctx = alloc_context(c->id, c->framerate);
    FFDTSGen g;
    int err = 0;

    if (!avctx || ff_dts_gen_init(avctx, &g, c->delay) < 0) {
        avcodec_free_context(&avctx);
        return 1;
    }

    for (int i = 0; i < c->nb_input; i++)
        ff_dts_gen_record_pts(&g, c->input[i]);

    for (int i = 0; i < c->nb; i++) {
        AVPacket pkt = { .pts = c->pts[i] };

        ff_dts_gen_fill_pkt(avctx, &g, &pkt);
        if (pkt.dts != c->dts[i]) {
            fprintf(stderr, "%s: packet %d: dts %"PRId64", expected %"PRId64"\n",
                    c->name, i, pkt.dts, c->dts[i]);
            err = 1;
        }
    }
    if (g.warned != c->warned) {
        fprintf(stderr, "%s: warned %d, expected %d\n",
                c->name, g.warned, c->warned);
        err = 1;
    }

    avcodec_free_context(&avctx);
    return err;
}

/* ff_dts_gen_reset() must drop the recorded interval and the window. */
static int run_reset(void)
{
    AVCodecContext *avctx = alloc_context(AV_CODEC_ID_H264, (AVRational) { 50, 1 });
    AVPacket pkt = { .pts = 0 };
    FFDTSGen g;
    int err = 0;

    if (!avctx || ff_dts_gen_init(avctx, &g, 1) < 0) {
        avcodec_free_context(&avctx);
        return 1;
    }

    ff_dts_gen_record_pts(&g, 0);
    ff_dts_gen_record_pts(&g, 40);
    ff_dts_gen_fill_pkt(avctx, &g, &pkt);

    ff_dts_gen_reset(&g);
    pkt.pts = 100;
    ff_dts_gen_fill_pkt(avctx, &g, &pkt);
    if (pkt.dts != 80) {
        fprintf(stderr, "reset: dts %"PRId64", expected 80\n", pkt.dts);
        err = 1;
    }

    avcodec_free_context(&avctx);
    return err;
}

static int run_invalid_delays(void)
{
    static const int delays[] = { FF_DTS_GEN_DELAY_AUTO,
                                  FF_DTS_GEN_DELAY_SKIP - 1,
                                  FF_DTS_GEN_DELAY_MAX + 1 };
    AVCodecContext *avctx = alloc_context(AV_CODEC_ID_H264, (AVRational) { 0, 0 });
    FFDTSGen g;
    int err = 0;

    if (!avctx)
        return 1;

    for (int i = 0; i < FF_ARRAY_ELEMS(delays); i++) {
        if (ff_dts_gen_init(avctx, &g, delays[i]) != AVERROR(EINVAL)) {
            fprintf(stderr, "init accepted delay %d\n", delays[i]);
            err = 1;
        }
    }

    avcodec_free_context(&avctx);
    return err;
}

int main(void)
{
    int err = 0;

    for (int i = 0; i < FF_ARRAY_ELEMS(cases); i++)
        err |= run_case(&cases[i]);
    err |= run_reset();
    err |= run_invalid_delays();

    return err;
}
