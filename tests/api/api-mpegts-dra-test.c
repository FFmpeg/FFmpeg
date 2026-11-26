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
#include <string.h>

#include "libavformat/avformat.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"

/* Show each PMT section (without the CRC) and audio PES header in wire order.
 * Both streams fit in one PMT packet. */
static int show_tables(const uint8_t *buf, int size)
{
    for (int i = 0; i < size; i += 188) {
        const uint8_t *ts = buf + i;
        int pid, offset, len;

        if (size - i < 188 || ts[0] != 0x47)
            return AVERROR_INVALIDDATA;
        if (!(ts[1] & 0x40) || !(ts[3] & 0x10))
            continue;
        pid = AV_RB16(ts + 1) & 0x1fff;
        offset = 4 + ((ts[3] & 0x20) ? 1 + ts[4] : 0);
        if (pid == 0x101) {
            if (offset + 9 > 188 || AV_RB32(ts + offset) != 0x000001bd)
                return AVERROR_INVALIDDATA;
            printf("audio PES length=%d pts=%d\n", AV_RB16(ts + offset + 4),
                   !!(ts[offset + 7] & 0x80));
            continue;
        }
        if (pid != 0x1000)
            continue;
        if (offset >= 188)
            return AVERROR_INVALIDDATA;
        offset += 1 + ts[offset];
        if (offset + 3 > 188 || ts[offset] != 2)
            return AVERROR_INVALIDDATA;
        len = 3 + (AV_RB16(ts + offset + 1) & 0xfff);
        if (len < 16 || len > 188 - offset)
            return AVERROR_INVALIDDATA;
        printf("PMT");
        for (int j = 0; j < len - 4; j++)
            printf(" %02x", ts[offset + j]);
        putchar('\n');
    }
    return 0;
}

static int write_packet(AVFormatContext *s, int stream, int pts,
                        uint8_t *data, int size)
{
    AVPacket pkt = { .data = data, .size = size, .stream_index = stream,
                     .pts = pts, .dts = pts };
    return av_write_frame(s, &pkt);
}

static int test_pmt(int strict)
{
    enum { LARGE_FRAME_SIZE = 8 + 65536 };
    static const int channels[] = { 1, 2, 63, 64 };
    uint8_t video[8 + AV_INPUT_BUFFER_PADDING_SIZE] = { 0, 0, 1, 0xb3 };
    static uint8_t audio[LARGE_FRAME_SIZE + AV_INPUT_BUFFER_PADDING_SIZE] = { 0x7f, 0xff };
    AVFormatContext *s = NULL;
    AVDictionary *opts = NULL;
    AVStream *st;
    uint8_t *buf = NULL;
    int ret, size, pts = 0;

    ret = avformat_alloc_output_context2(&s, NULL, "mpegts", NULL);
    if (ret < 0)
        return ret;
    s->strict_std_compliance = strict;
    s->max_delay = AV_TIME_BASE;
    s->flags |= AVFMT_FLAG_BITEXACT;
    ret = AVERROR(ENOMEM);
    if (!(st = avformat_new_stream(s, NULL)))
        goto end;
    st->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    st->codecpar->codec_id = AV_CODEC_ID_MPEG2VIDEO;
    st->codecpar->width = st->codecpar->height = 32;
    if (!(st = avformat_new_stream(s, NULL)))
        goto end;
    st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    st->codecpar->codec_id = AV_CODEC_ID_DRA;
    st->codecpar->sample_rate = 48000;
    st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;

    if ((ret = avio_open_dyn_buf(&s->pb)) < 0 ||
        (ret = av_dict_set(&opts, "pat_period", "60", 0)) < 0 ||
        (ret = av_dict_set(&opts, "tables_version", "31", 0)) < 0 ||
        (ret = avformat_write_header(s, &opts)) < 0 ||
        (ret = write_packet(s, 0, pts++, video, 8)) < 0)
        goto end;

    for (int i = 0; i < FF_ARRAY_ELEMS(channels); i++) {
        /* Add 64 KiB of auxiliary data to one core to force a PES split. */
        int size = channels[i] == 63 ? LARGE_FRAME_SIZE : 8;

        /* Extended 8-byte core, 1024 samples at 48 kHz. */
        AV_WB32(audio + 2, 0x800b8000U | (channels[i] - 1) << 6);
        ret = write_packet(s, 1, pts++, audio, size);
        if (channels[i] == 64 && strict == FF_COMPLIANCE_NORMAL) {
            if (ret == AVERROR(EINVAL))
                break;
            ret = AVERROR_INVALIDDATA;
            goto end;
        }
        if (ret < 0 ||
            (ret = write_packet(s, 0, pts++, video, 0)) < 0 ||
            (ret = av_write_frame(s, NULL)) < 0)
            goto end;
    }
    ret = av_write_trailer(s);
end:
    if (s->pb) {
        size = avio_close_dyn_buf(s->pb, &buf);
        if (ret >= 0)
            ret = size < 0 ? size : show_tables(buf, size);
        av_free(buf);
    }
    av_dict_free(&opts);
    avformat_free_context(s);
    return ret;
}

int main(void)
{
    puts("broadcast");
    if (test_pmt(FF_COMPLIANCE_NORMAL) < 0)
        return 1;
    puts("strict");
    return test_pmt(FF_COMPLIANCE_STRICT) < 0;
}
