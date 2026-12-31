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

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "libavcodec/avcodec.h"
#include "libavutil/common.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"

#include "api-parser.h"

/* Regular headers for 32-byte cores with 1024 samples. */
static const uint8_t mono[]   = { 0x7f, 0xff, 0x01, 0x1a, 0x84, 0 };
static const uint8_t stereo[] = { 0x7f, 0xff, 0x01, 0x1c, 0x10, 0 };

typedef struct Frame {
    int offset, size, rate, samples;
    AVChannelLayout layout;
} Frame;

/* Feed one byte at a time, or whole packets of packet_size bytes. */
static int check_frames(const uint8_t *input, int size, int packet_size,
                        const Frame *frames, int count)
{
    AVCodecParserContext *parser = av_parser_init(AV_CODEC_ID_DRA);
    AVCodecContext *ctx = NULL;
    const int clock_rate = 28224000;
    int64_t bytes = 0, ticks = 0;
    int pos = 0, n = 0, ret = 1;

    if (!parser)
        return 1;
    if (packet_size)
        parser->flags |= PARSER_FLAG_COMPLETE_FRAMES;
    for (;;) {
        const Frame *f;
        uint8_t *out;
        int out_size, used, len = FFMIN(size - pos, packet_size ? packet_size : 1);

        if (!ctx) {
            ctx = avcodec_alloc_context3(NULL);
            if (!ctx)
                goto end;
            ctx->codec_type = AVMEDIA_TYPE_AUDIO;
            ctx->codec_id   = AV_CODEC_ID_DRA;
        }
        /* The timestamp belongs to the packet containing the first sync byte. */
        used = av_parser_parse2(parser, ctx, &out, &out_size, input + pos, len,
                                pos + 1000, pos + 900, pos);
        if (used < 0 || used > len)
            goto end;
        pos += used;
        if (!out_size) {
            if (!used)
                break;
            continue;
        }
        if (n == count)
            goto end;
        f = &frames[n];
        bytes += f->size;
        ticks += (clock_rate / f->rate) * f->samples;
        if (out_size != f->size || memcmp(out, input + f->offset, out_size) ||
            parser->frame_offset != f->offset || parser->pts != f->offset + 1000 ||
            parser->dts != f->offset + 900 || parser->duration != f->samples ||
            ctx->sample_rate != f->rate || ctx->frame_size != f->samples ||
            av_channel_layout_compare(&ctx->ch_layout, &f->layout) ||
            ctx->bit_rate != av_rescale(bytes, 8 * clock_rate, ticks))
            goto end;
        n++;
        /* The parser can outlive the caller's codec context. */
        if (packet_size)
            avcodec_free_context(&ctx);
    }
    ret = pos != size || n != count;
end:
    if (ret)
        fprintf(stderr, "DRA frame %d failed at byte %d of %d\n", n, pos, size);
    av_parser_close(parser);
    avcodec_free_context(&ctx);
    return ret;
}

static int test_framing(void)
{
    static const Frame frames[] = {
        {  0, 40, 24000, 1024, AV_CHANNEL_LAYOUT_MONO },
        { 46, 40, 24000, 1024, AV_CHANNEL_LAYOUT_MONO },
    };
    uint8_t input[115 + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };

    memcpy(input, mono, sizeof(mono));
    memcpy(input + 32, "\x07\x00\x7f" "abcde", 8);
    /* The false 44-byte core fits, but the inner block chain ends at EOF. */
    memcpy(input + 40, "\x7f\xff\x01\x7c\x10\x00", 6);
    memcpy(input + 46, input, 40);
    if (check_frames(input, 86, 0, frames, 2))
        return 1;

    /* Ignore the same pattern inside a truncated fill block. */
    memcpy(input + 40, input, 32);
    memcpy(input + 72, "\x40\x04\x0f", 3);
    memcpy(input + 75, input, 40);
    return check_frames(input, 115, 0, frames, 1);
}

static int test_extended_length(void)
{
    enum { SIZE = 32 + 256 + 65535 };
    static uint8_t input[SIZE + AV_INPUT_BUFFER_PADDING_SIZE];
    static const Frame frame = { 0, SIZE, 24000, 1024, AV_CHANNEL_LAYOUT_MONO };

    memcpy(input, mono, sizeof(mono));
    memset(input + 32, 0xff, 3);
    for (int pos = 35; pos < SIZE; ) {
        int len = FFMIN(4095, SIZE - pos);
        AV_WB16(input + pos, len << 4 | 15);
        memcpy(input + pos + 2, stereo, sizeof(stereo));
        pos += len;
    }
    return check_frames(input, SIZE, 0, &frame, 1);
}

static int test_layouts(void)
{
    static AVChannelCustom map[] = {
        { AV_CHAN_UNKNOWN }, { AV_CHAN_LOW_FREQUENCY },
        { AV_CHAN_LOW_FREQUENCY_2 }, { AV_CHAN_UNKNOWN },
    };
    static const Frame frames[] = {
        {   0, 36, 24000, 1024, AV_CHANNEL_LAYOUT_MONO },
        {  36, 36, 24000, 1024, AV_CHANNEL_LAYOUT_2POINT1 },
        {  72, 36, 48000, 1024, AV_CHANNEL_LAYOUT_5POINT1_BACK },
        { 108, 36, 24000, 1024, AV_CHANNEL_LAYOUT_5POINT1_BACK },
        { 144, 32, 48000, 1024, { AV_CHANNEL_ORDER_CUSTOM, 4, { .map = map } } },
    };
    uint8_t input[176 + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };

    for (int mode = 0; mode < 4; mode++) {
        uint8_t *p = input + frames[mode].offset;
        memcpy(p, mode == 2 ? stereo : mono, sizeof(mono));
        p[4] |= 4; /* bAuxData */
        if (mode == 1)
            p[4] |= 8; /* Keep the core LFE when adding a normal channel. */
        memcpy(p + 32, "\x03\x00\x32", 3);
        p[35] = mode << 6;
    }
    /* An extended core can signal a third LFE without a dedicated channel ID. */
    memcpy(input + 144, "\x7f\xff\x80\x23\x80\x30", 6);
    return check_frames(input, 176, 0, frames, FF_ARRAY_ELEMS(frames));
}

static int test_sbr_ps(void)
{
    /* SBR configuration and dependent update from service 02BF. */
    static const uint8_t config[] = {
        0xde, 0x20, 0x00, 0x22, 0xc6, 0x9c, 0x36, 0xd2, 0xa7, 0xc3, 0xa6, 0xae, 0x48,
        0xba, 0x3f, 0xff, 0x88, 0xad, 0x03, 0x08, 0xb8, 0x00, 0x00, 0x00, 0x00,
    };
    /* The same header with bs_extended_data cleared. */
    static const uint8_t no_ps[] = {
        0xde, 0x20, 0x00, 0x22, 0xc6, 0x9c, 0x36, 0xd2, 0xa7, 0xc3, 0xa0,
    };
    static const uint8_t delta[] = {
        0xd0, 0x3a, 0xcd, 0xb5, 0x6a, 0xa4, 0x0c, 0xc3, 0xfa,
        0xa7, 0xed, 0xf4, 0x64, 0x37, 0x02, 0x10, 0x00,
    };
    static const struct {
        const uint8_t *data;
        int size;
        AVChannelLayout layout;
    } cases[] = {
        { delta,  sizeof(delta),  AV_CHANNEL_LAYOUT_MONO   },
        { config, sizeof(config), AV_CHANNEL_LAYOUT_STEREO },
        { delta,  sizeof(delta),  AV_CHANNEL_LAYOUT_STEREO },
        { delta,  1,              AV_CHANNEL_LAYOUT_STEREO }, /* Damaged update. */
        { no_ps,  sizeof(no_ps),  AV_CHANNEL_LAYOUT_MONO   },
    };
    static const Frame fallback = { 0, 64, 48000, 2048, AV_CHANNEL_LAYOUT_MONO };
    Frame frames[FF_ARRAY_ELEMS(cases)];
    uint8_t input[64 * FF_ARRAY_ELEMS(cases) + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };
    int ret;

    for (int i = 0; i < FF_ARRAY_ELEMS(cases); i++) {
        uint8_t *p = input + 64 * i;
        int len = cases[i].size + 2;

        memcpy(p, mono, sizeof(mono));
        p[32] = 31;
        AV_WB16(p + 33, len << 4 | 1); /* ID_SBR */
        memcpy(p + 35, cases[i].data, cases[i].size);
        AV_WB16(p + 33 + len, (31 - len) << 4 | 15); /* ID_FILL */
        frames[i] = (Frame){ 64 * i, 64, 48000, 2048, cases[i].layout };
    }
    if (check_frames(input, 64 * FF_ARRAY_ELEMS(cases), 64, frames, FF_ARRAY_ELEMS(frames)))
        return 1;

    /* A failed PS allocation must preserve the packet and SBR rate. */
    av_max_alloc(16384);
    ret = check_frames(input + 64, 64, 0, &fallback, 1);
    av_max_alloc(INT_MAX);
    return ret;
}

int test_dra_parser(void)
{
    static const Frame opaque = { 0, 40, 48000, 1024, AV_CHANNEL_LAYOUT_STEREO };
    uint8_t input[40 + AV_INPUT_BUFFER_PADDING_SIZE] = { 0 };

    memcpy(input, stereo, sizeof(stereo));
    memcpy(input + 32, "TIMECOD\x7f", 8);
    return check_frames(input, 40, 0, &opaque, 1) || test_framing() ||
           test_extended_length() || test_layouts() || test_sbr_ps();
}
