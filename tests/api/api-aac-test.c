/*
 * AAC decoder API tests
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

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libavcodec/avcodec.h"
#include "libavutil/opt.h"

typedef struct Unit {
    const uint8_t *data; ///< NULL to flush the decoder
    int size;
    const uint8_t *asc; ///< New configuration, or NULL
    int asc_size;
} Unit;

typedef struct Test {
    const char *name;
    int length; ///< Total number of samples
    const Unit *units;
    int nb_units;
    const int (*samples)[3]; ///< Position, 16-bit value and channel
    int nb_samples;
    const char *opts;
    int latm;
    int rate; ///< Final sample rate, or 0
} Test;

#define ELEMS(type, ...) (const type[]){ __VA_ARGS__ }, FF_ARRAY_ELEMS(((const type[]){ __VA_ARGS__ }))
#define BYTES(...)   ELEMS(uint8_t, __VA_ARGS__)
#define UNITS(...)   ELEMS(Unit, __VA_ARGS__)
#define SAMPLES(...) (const int[][3]){ __VA_ARGS__ }, FF_ARRAY_ELEMS(((const int[][3]){ __VA_ARGS__ }))

#define LD480   BYTES(0xb9, 0x8c, 0x00)
#define LD512   BYTES(0xb9, 0x88, 0x00)
#define LD_SINE BYTES(0x0a, 0xa0, 0x04, 0x21, 0x0f, 0xe8)
#define LD_LOW  BYTES(0x0a, 0xa1, 0x04, 0x21, 0x0f, 0xe8)

#define LC      BYTES(0x11, 0x88)
#define COUPLED BYTES(0x01, 0x4c, 0x00, 0x84, 0x21, 0xfd, 0x00, 0x80, 0x00, 0x00, \
                      0x82, 0x42, 0x0b, 0xaa, 0x00, 0x42, 0x10, 0xfe, 0x9f, 0xca, \
                      0x19, 0x08, 0x2e, 0xa8, 0x01, 0x08, 0x43, 0xfc, 0x7f, 0x3c)

/* One line, alone, with a DRC gain of 1/2, and with this gain excluding
 * the channel but a program reference level that needs a gain of 1/2. */
#define PLAIN    BYTES(0x01, 0x54, 0x00, 0x84, 0x21, 0xfd, 0x38)
#define CUT      BYTES(0x01, 0x54, 0x00, 0x84, 0x21, 0xfd, 0x31, 0x58, 0x4c, 0x70)
#define EXCLUDED BYTES(0x01, 0x54, 0x00, 0x84, 0x21, 0xfd, 0x32, 0x5b, 0x00, 0xc8, 0x4c, 0x70)
#define HE(...)  BYTES(0x01, 0x54, 0x04, 0x84, 0x20, 0x71, 0x08, 0x3f, 0xa7, 0xf4, 0xd7, \
                       0xbe, 0xd8, 0x27, 0x82, 0, 0, 0, 0, 0, 0x68, 0x01, __VA_ARGS__)
#define LATM_DUAL BYTES(0x56, 0xe0, 0x1e, 0x40, 0x04, 0x00, 0x02, 0x40, 0x8c, 0x00, 0x26, \
                        0x40, 0x00, 0x00, 0x00, 0x80, 0x00, 0xff, 0x03, 0x40, 0x53, 0x00, \
                        0x21, 0x08, 0x7f, 0x40, 0x35, 0x80, 0x08, 0x42, 0x1f, 0xd3, 0x80)
#define LATM_PCE(size, tag, elem, ...) BYTES(0x56, 0xe0, size, 0x20, 0x00, 0x11, 0x80, tag, 0xc4, \
                                             0x00, 0x00, elem, 0x00, 0x1f, 0xe0, __VA_ARGS__)
#define DUAL(rate) BYTES(0xff, 0xf9, rate, 0x00, 0x02, 0x9f, 0xfc, 0x01, 0x4c, 0x00, \
                         0x84, 0x21, 0xfd, 0x00, 0xd6, 0x00, 0x21, 0x08, 0x7f, 0x4e)

#define HARMONIC(kx, ...) BYTES(0x00, 0x00, 0x00, 0x06, 0x8d, 0xe4, kx, 0x00, 0x86, \
                                0x0b, __VA_ARGS__, 0x0e)

#define MAIN       BYTES(0x09, 0x88)
#define LINE(gain) BYTES((gain) >> 7, ((gain) & 127) << 1, 0x00, 0xd1, 0x08, 0x43, 0x80)
#define LOUD       BYTES(0x01, 0xa0, 0x00, 0x84, 0x21, 0xfd, 0x31, 0x58, 0x70, 0x70)
#define LOUD_SHORT BYTES(0x01, 0xa0, 0x83, 0xfc, 0x48, 0x7f, 0x40, 0x3f, 0xa6, 0x3b, 0x13, 0x0e, 0x0e)
#define TNS_BOOST  BYTES(0x00, 0xb8, 0x04, 0x04, 0x20, 0x72, 0xf1, 0x48, 0xaa, 0xaa, \
                         0xaa, 0xaa, 0xaf, 0xe9, 0x8e, 0xc7, 0xc1, 0xe3, 0x80)

#define HE960 BYTES(0x13, 0x0c, 0x56, 0xe5, 0x98)
#define PS960 BYTES(0x01, 0x48, 0x09, 0x06, 0x40, 0x00, 0x00, 0x41, 0x08, 0x00, 0x00, 0x06, 0xcd, \
                    0xd0, 0x01, 0x00, 0x03, 0x28, 0x06, 0x14, 0xa8, 0x17, 0xc0, 0x00, 0x0e)

#define LATM_DSE BYTES(0x56, 0xe0, 0x11, 0x20, 0x00, 0x11, 0x88, 0x1f, 0xe0, 0x54, \
                       0x08, 0x08, 0x00, 0x0a, 0xa0, 0x04, 0x21, 0x0f, 0xe9, 0xc0)

static const Test tests[] = {
    { "LD 480 windows", 1920,
      UNITS({ LD_SINE, LD480 }, { LD_LOW }, { LD_SINE }, { LD_LOW }),
      SAMPLES({ 200, -102 }, { 520, 303 }, { 680, -1122 }, { 850, -9 }, { 1160, -1286 }, { 1320, -3 }) },
    { "LD frame length change", 1504,
      UNITS({ LD_SINE, LD512 }, { BYTES(0, 1, 0, 0), LD480 }, { LD_SINE, LD512 }),
      SAMPLES({ 512 + 191, 0 }, { 512 + 480 + 200, -104 }) },
    { "opposite independent coupling with a gain of 2^14", 3072,
      UNITS({ COUPLED, BYTES(0x09, 0x80, 0x00, 0xc8, 0x00, 0x04, 0x00, 0x18, 0x44, 0x00) },
            { COUPLED }, { COUPLED }),
      SAMPLES({ 501, -4 }, { 1466, -271 }, { 2212, 90 }) },
    { "TNS LPC coefficient above 32", 1024,
      UNITS({ BYTES(0x01, 0x1e, 0x04, 0x04, 0x20, 0x72, 0xf1, 0x50,
                    0x88, 0x88, 0x88, 0x88, 0x88, 0xfe, 0x9c), LC }),
      SAMPLES({ 256, 33 }, { 820, 96 }) },
    { "DRC persistence and flush", 6144,
      UNITS({ PLAIN, LC }, { CUT }, { PLAIN }, { NULL }, { EXCLUDED }, { PLAIN }, { NULL }, { PLAIN }),
      SAMPLES({ 2 * 1024 + 508, -258 }, { 4 * 1024 + 508, -258 }, { 5 * 1024 + 900, -107 }),
      "drc_scale=1:target_level=-24" },
    { "DRC bands in the QMF domain", 11202,
      UNITS({ HE(0xc0), BYTES(0x13, 0x88, 0x56, 0xe5, 0xa0) }, { HE(0xc0) },
            { HE(0x9a, 0xc8, 0x88, 0x3f, 0xfa, 0x60, 0x63, 0x80) }, { HE(0xc0) }, { HE(0xc0) }),
      SAMPLES({ 4780, -37 }, { 5400, 323 }, { 5750, -164 }, { 6000, 151 }, { 6800, 110 }, { 7300, -180 }),
      "drc_scale=1:target_level=-24" },
    { "LATM dual mono", 2048, UNITS({ LATM_DUAL }, { LATM_DUAL }), SAMPLES({ 1524, -747 }),
      "dual_mono_mode=sub:channel_order=coded", .latm = 1 },
    { "LATM program and element tag changes", 3072,
      UNITS({ LATM_PCE(0x14, 0x14, 0, 0x38, 0x0a, 0xa0, 0x04, 0x21, 0x0f, 0xe9, 0xc0) },
            { LATM_PCE(0x14, 0x14, 2, 0x38, 0x1a, 0xa0, 0x04, 0x21, 0x0f, 0xe9, 0xc0) },
            { LATM_PCE(0x18, 0x24, 2, 0x58, 0x1a, 0xa0, 0x04, 0x21, 0x0f, 0xe9, 0x8e, 0xe4, 0x02, 0x63, 0x80) }),
      SAMPLES({ 1488, -551 }, { 2952, -25 }), "drc_scale=1", .latm = 1 },
    { "ADTS dual mono rate change", 2048, UNITS({ DUAL(0x4c) }, { DUAL(0x54) }),
      SAMPLES({ 1524, -264 }, { 1524, -747, 1 }), "dual_mono_mode=both", .rate = 32000 },
    { "unequal window slopes", 2880,
      UNITS({ PLAIN, BYTES(0x11, 0x8c) },
            { BYTES(0x01, 0x54, 0x83, 0xfc, 0x48, 0x7f, 0x40, 0x3f, 0xa7) }, { PLAIN }),
      SAMPLES({ 960 + 476, -736 }, { 960 + 596, -4750 }, { 1920 + 476, -4468 }, { 1920 + 510, 67 }) },
    { "SBR harmonic across a crossover change", 5058,
      UNITS({ HARMONIC(0x01, 0x0a, 0x50), BYTES(0x13, 0x08) }, { HARMONIC(0x09, 0x14, 0xc0) }),
      SAMPLES({ 3260, -21 }) },
    { "prediction rounding", 11264,
      UNITS({ LINE(100), MAIN }, { LINE(105) }, { LINE(191) }, { LINE(191) }, { LINE(187) }, { LINE(164) },
            { LINE(184) }, { LINE(176) }, { LINE(194) }, { LINE(169) }, { LINE(164) }),
      SAMPLES({ 5056, -3761 }, { 11200, -4074 }) },
    { "DRC cut of clipping lines", 4096,
      UNITS({ LOUD, MAIN }, { LOUD }, { LOUD_SHORT }, { LOUD_SHORT }),
      SAMPLES({ 1488, -24914 }, { 3578, -24905 }), "drc_scale=1:target_level=-24" },
    { "TNS with a DRC gain of 512", 2048, UNITS({ TNS_BOOST, MAIN }, { NULL }, { TNS_BOOST, LC }),
      SAMPLES({ 613, -48 }, { 617, -56 }, { 1024 + 613, -48 }, { 1024 + 617, -56 }),
      "drc_scale=1:target_level=-6" },
    { "TNS above the range of the extra bits", 1024,
      UNITS({ BYTES(0x01, 0x8c, 0x04, 0x04, 0x20, 0x72, 0xf1, 0x09, 0x2f, 0xe9, 0xc0), LC }),
      SAMPLES({ 521, 8808 }) },
    { "intensity stereo gain of 4", 1024,
      UNITS({ BYTES(0x21, 0x00, 0x46, 0x28, 0x84, 0x3f, 0xa3, 0x27, 0x87, 0xe0, 0x70), BYTES(0x09, 0x90) }),
      SAMPLES({ 128, 9174, 1 }, { 384, -22095, 1 }) },
    { "dependent coupling gain of 8", 1024,
      UNITS({ BYTES(0x01, 0x68, 0x00, 0x84, 0x21, 0xfd, 0x10, 0x08, 0x00, 0x18, 0x00, 0x08, 0x42, 0x1f,
                    0xd3, 0xff, 0xb7), BYTES(0x09, 0x80, 0x00, 0xc4, 0x00, 0x02, 0x00, 0x00, 0x00) }),
      SAMPLES({ 128, 8799 }, { 384, -21192 }) },
    { "SBR 960 inverse filtering", 2882,
      UNITS({ BYTES(0x01, 0x6c, 0x09, 0x06, 0x40, 0x00, 0x00, 0x80, 0x08, 0x00, 0x80,
                    0x08, 0x67, 0xdd, 0x00, 0x10, 0x00, 0x33, 0x40, 0x60, 0xe0), HE960 }),
      SAMPLES({ 1152, 211 }, { 1511, 530 }, { 1869, 645 }) },
    { "PS 960 decorrelation", 6722, UNITS({ PS960, HE960 }, { PS960 }, { PS960 }),
      SAMPLES({ 3001, -18 }, { 5019, 62 }) },
    { "LATM data stream alignment", 2048, UNITS({ LATM_DSE }, { LATM_DSE }),
      SAMPLES({ 508, -3 }, { 1532, -517 }), .latm = 1 },
};

static int run_test(const AVCodec *codec, const Test *t)
{
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    int pos = 0, checked = 0, err, ret = 1;

    if (!ctx || !pkt || !frame || av_set_options_string(ctx->priv_data, t->opts, "=", ":") < 0 ||
        avcodec_open2(ctx, codec, NULL) < 0)
        goto end;
    for (int n = 0; n <= t->nb_units; n++) {
        const Unit *u = n < t->nb_units ? &t->units[n] : NULL;

        if (u && !u->data) {
            avcodec_flush_buffers(ctx);
            continue;
        }
        if (u) {
            if (av_new_packet(pkt, u->size) < 0)
                goto end;
            memcpy(pkt->data, u->data, u->size);
            if (u->asc) {
                uint8_t *asc = av_packet_new_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA, u->asc_size);
                if (!asc)
                    goto end;
                memcpy(asc, u->asc, u->asc_size);
            }
        }
        if (avcodec_send_packet(ctx, u ? pkt : NULL) < 0)
            goto end;
        av_packet_unref(pkt);
        while ((err = avcodec_receive_frame(ctx, frame)) >= 0) {
            /* A writable stereo frame must allow independent in-place edits. */
            if (frame->ch_layout.nb_channels == 2 &&
                (av_frame_make_writable(frame) < 0 ||
                 frame->extended_data[0] == frame->extended_data[1]))
                goto end;
            for (; checked < t->nb_samples && t->samples[checked][0] < pos + frame->nb_samples; checked++) {
                int i = t->samples[checked][0] - pos;
                const uint8_t *data = frame->extended_data[t->samples[checked][2]];
                double value = frame->format == AV_SAMPLE_FMT_S32P ? ((const int32_t *)data)[i] / 65536.0
                                                                   : ((const float *)data)[i] * 32768.0;
                /* Silence must be exact. */
                if (!(fabs(value - t->samples[checked][1]) <= (t->samples[checked][1] ? 2 : 0)))
                    goto end;
            }
            pos += frame->nb_samples;
        }
        if (err != (u ? AVERROR(EAGAIN) : AVERROR_EOF))
            goto end;
    }
    ret = checked != t->nb_samples || pos != t->length || (t->rate && ctx->sample_rate != t->rate);
end:
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    return ret;
}

int main(int argc, char **argv)
{
    const AVCodec *codec = argc == 2 ? avcodec_find_decoder_by_name(argv[1]) : NULL;
    int ret = !codec;

    for (int i = 0; codec && i < FF_ARRAY_ELEMS(tests); i++)
        if (tests[i].latm == (codec->id == AV_CODEC_ID_AAC_LATM) && run_test(codec, &tests[i])) {
            fprintf(stderr, "%s: failed\n", tests[i].name);
            ret = 1;
        }
    return ret;
}
