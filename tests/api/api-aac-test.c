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

typedef struct Unit {
    const uint8_t *data;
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
};

static int run_test(const AVCodec *codec, const Test *t)
{
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    int pos = 0, checked = 0, err, ret = 1;

    if (!ctx || !pkt || !frame || avcodec_open2(ctx, codec, NULL) < 0)
        goto end;
    for (int n = 0; n <= t->nb_units; n++) {
        const Unit *u = n < t->nb_units ? &t->units[n] : NULL;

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
    ret = checked != t->nb_samples || pos != t->length;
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
        if (run_test(codec, &tests[i])) {
            fprintf(stderr, "%s: failed\n", tests[i].name);
            ret = 1;
        }
    return ret;
}
