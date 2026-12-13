/*
 * AC-4 sync frame parser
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

#include <string.h>

#include "libavutil/crc.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/log.h"
#include "libavutil/mem.h"

#include "get_bits.h"
#include "parser.h"
#include "parser_internal.h"

/* frame duration in units of 1/5 sample, indexed by frame_rate_index */
static const uint16_t frame_duration_x5[14] = {
    10010, 10000, 9600, 8008, 8000, 5005, 5000,
     4800,  4004, 4000, 2400, 2002, 2000, 10240,
};

/* distance in the stream between the stored prefix CRCs */
#define CRC_STEP 256
/* a sync frame is at most 7 + 0xffffff + 2 bytes */
#define CRC_ZERO_POWERS 25

typedef struct AC4Packet {
    int64_t offset, end;
    int64_t pts, dts, pos;
} AC4Packet;

typedef struct AC4ParseContext {
    uint8_t *buf;
    unsigned int buf_alloc_size;
    int buf_len;
    int buf_pos;
    int buf_out;
    int next_phase;
    int version_offset;
    int version_done;

    /* the packet containing the current candidate, the framework only keeps
     * the last AV_PARSER_PTS_NB packets */
    AC4Packet pkt;

    /* crc_steps[i] is the CRC of the stream up to crc_origin + i * CRC_STEP,
     * so that overlapping candidates do not compute the CRC of the same bytes
     * repeatedly, stream offsets do not change between calls or when the
     * buffered bytes move */
    uint16_t *crc_steps;
    unsigned int crc_steps_size;
    int crc_nb_steps;
    int64_t crc_origin;
    /* the linear map appending 2^k zero bytes to a CRC, column by column */
    uint16_t crc_zeros[CRC_ZERO_POWERS][16];
} AC4ParseContext;

typedef struct AC4TOC {
    int sample_rate;
    int frame_rate_index;
    int iframe;
    int sequence_counter;
} AC4TOC;

/**
 * Parse ac4_toc() up to b_iframe_global, ETSI TS 103 190-1 clause 4.2.3.1.
 *
 * @return 1 on success, 0 if the TOC is truncated, -1 for reserved values
 */
static int parse_toc(AC4ParseContext *pc, AC4TOC *toc, const uint8_t *buf, int size)
{
    GetBitContext gb;
    int fs_index;

    if (size <= 0 || init_get_bits8(&gb, buf, size) < 0)
        return 0;

    if (pc->version_done) {
        skip_bits_long(&gb, pc->version_offset);
    } else {
        if (get_bits(&gb, 2) == 3) { /* bitstream_version */
            if (pc->version_offset)
                skip_bits_long(&gb, pc->version_offset - 2);
            do {
                if (get_bits_left(&gb) < 3) {
                    pc->version_offset = get_bits_count(&gb);
                    return 0;
                }
                skip_bits(&gb, 2);
            } while (get_bits1(&gb));
        }
        pc->version_offset = get_bits_count(&gb);
        pc->version_done = 1;
    }

    toc->sequence_counter = get_bits(&gb, 10);
    if (get_bits1(&gb)) { /* b_wait_frames */
        if (get_bits(&gb, 3)) /* wait_frames */
            skip_bits(&gb, 2);
    }

    fs_index              = get_bits1(&gb);
    toc->frame_rate_index = get_bits(&gb, 4);
    toc->iframe           = get_bits1(&gb); /* b_iframe_global */

    if (get_bits_left(&gb) < 0)
        return 0;
    if (toc->frame_rate_index >= FF_ARRAY_ELEMS(frame_duration_x5) ||
        (!fs_index && toc->frame_rate_index != 13))
        return -1;

    toc->sample_rate = fs_index ? 48000 : 44100;
    return 1;
}

static unsigned crc_apply(const uint16_t *map, unsigned crc)
{
    unsigned ret = 0;

    for (int i = 0; crc; i++, crc >>= 1)
        if (crc & 1)
            ret ^= map[i];
    return ret;
}

/* the CRC after appending len zero bytes, as in zlib crc32_combine() */
static unsigned crc_append_zeros(AC4ParseContext *pc, const AVCRC *table,
                                 unsigned crc, int len)
{
    if (!pc->crc_zeros[0][0]) {
        static const uint8_t zero;

        for (int i = 0; i < 16; i++)
            pc->crc_zeros[0][i] = av_crc(table, 1 << i, &zero, 1);
        for (int k = 1; k < CRC_ZERO_POWERS; k++)
            for (int i = 0; i < 16; i++)
                pc->crc_zeros[k][i] = crc_apply(pc->crc_zeros[k - 1],
                                                pc->crc_zeros[k - 1][i]);
    }
    for (int k = 0; len; k++, len >>= 1)
        if (len & 1)
            crc = crc_apply(pc->crc_zeros[k], crc);
    return crc;
}

/**
 * CRC of size bytes at stream offset start, data points to the byte at stream
 * offset data_pos and must remain readable up to start + size. The CRC is
 * linear, so the bytes between two stored prefixes contribute the difference
 * of their CRCs.
 */
static unsigned crc_range(AC4ParseContext *pc, const uint8_t *data,
                          int64_t data_pos, int64_t start, int size)
{
    const AVCRC *table = av_crc_get_table(AV_CRC_16_ANSI);
    int64_t end = start + size, mid_start, mid_end;
    int first, last;
    unsigned crc;

    /* the stored prefixes must not start after start, and their last one must
     * be readable to extend them */
    if (!pc->crc_nb_steps || start < pc->crc_origin ||
        pc->crc_origin + (int64_t)(pc->crc_nb_steps - 1) * CRC_STEP < data_pos) {
        uint16_t *tmp = av_fast_realloc(pc->crc_steps, &pc->crc_steps_size,
                                        sizeof(*tmp));
        if (!tmp)
            return av_crc(table, 0, data + (start - data_pos), size);
        pc->crc_steps    = tmp;
        pc->crc_steps[0] = 0;
        pc->crc_nb_steps = 1;
        pc->crc_origin   = start;
    }
    /* drop the prefixes before start, at most as many as are kept */
    first = FFMIN((start - pc->crc_origin) / CRC_STEP, pc->crc_nb_steps - 1);
    if (first && first >= pc->crc_nb_steps - first) {
        pc->crc_nb_steps -= first;
        memmove(pc->crc_steps, pc->crc_steps + first,
                pc->crc_nb_steps * sizeof(*pc->crc_steps));
        pc->crc_origin   += (int64_t)first * CRC_STEP;
    }

    first = (start - pc->crc_origin + CRC_STEP - 1) / CRC_STEP;
    last  = (end - pc->crc_origin) / CRC_STEP;
    if (first >= last)
        return av_crc(table, 0, data + (start - data_pos), size);
    if (last >= pc->crc_nb_steps) {
        uint16_t *tmp = av_fast_realloc(pc->crc_steps, &pc->crc_steps_size,
                                        (last + 1) * sizeof(*tmp));
        if (!tmp)
            return av_crc(table, 0, data + (start - data_pos), size);
        pc->crc_steps = tmp;
        for (int i = pc->crc_nb_steps; i <= last; i++)
            tmp[i] = av_crc(table, tmp[i - 1],
                            data + (pc->crc_origin + (int64_t)(i - 1) * CRC_STEP - data_pos),
                            CRC_STEP);
        pc->crc_nb_steps = last + 1;
    }

    mid_start = pc->crc_origin + (int64_t)first * CRC_STEP;
    mid_end   = pc->crc_origin + (int64_t)last  * CRC_STEP;
    crc = av_crc(table, 0, data + (start - data_pos), mid_start - start);
    crc = crc_append_zeros(pc, table, crc ^ pc->crc_steps[first],
                           mid_end - mid_start) ^ pc->crc_steps[last];
    return av_crc(table, crc, data + (mid_end - data_pos), end - mid_end);
}

/**
 * Check whether buf starts with a valid sync frame, ETSI TS 103 190-1 annex G.
 *
 * @param pos the stream offset of buf, for the stored prefix CRCs
 * @return the sync frame size, 0 if more data is needed, -1 if buf does not
 *         start with a valid sync frame
 */
static int check_frame(AC4ParseContext *pc, const uint8_t *buf, int64_t pos,
                       int size, int *header_size, int *payload_size,
                       AC4TOC *toc)
{
    int frame_size, ret;

    if (size < 2)
        return 0;
    if (buf[0] != 0xac || (buf[1] != 0x40 && buf[1] != 0x41))
        return -1;
    if (size < 4)
        return 0;

    *header_size  = 4;
    *payload_size = AV_RB16(buf + 2);
    if (*payload_size == 0xffff) {
        *header_size = 7;
        if (size < 7)
            return 0;
        *payload_size = AV_RB24(buf + 4);
    }
    if (!*payload_size)
        return -1;

    frame_size = *header_size + *payload_size + (buf[1] == 0x41 ? 2 : 0);
    ret = parse_toc(pc, toc, buf + *header_size,
                    FFMIN(size, *header_size + *payload_size) - *header_size);
    if (ret < 0)
        return -1;
    if (size < frame_size)
        return 0;
    /* a complete raw frame always contains a complete TOC */
    if (!ret)
        return -1;
    /* the CRC covers frame_size() and raw_ac4_frame() */
    if (buf[1] == 0x41 && crc_range(pc, buf, pos, pos + 2, frame_size - 2))
        return -1;

    return frame_size;
}

/* number of bytes needed before check_frame() can decide */
static int frame_bytes_needed(const uint8_t *buf, int size)
{
    int crc_size;

    if (size < 4)
        return 4;
    crc_size = buf[1] == 0x41 ? 2 : 0;
    if (AV_RB16(buf + 2) != 0xffff)
        return 4 + AV_RB16(buf + 2) + crc_size;
    if (size < 7)
        return 7;
    return 7 + AV_RB24(buf + 4) + crc_size;
}

static void set_frame_info(AVCodecParserContext *s, AVCodecContext *avctx,
                           const AC4TOC *toc)
{
    AC4ParseContext *pc = s->priv_data;
    /* ETSI TS 103 190-2 clause 5.11, a nonzero sequence_counter selects the
     * length of frames with a fractional number of samples */
    int phase = toc->sequence_counter ? toc->sequence_counter % 5 : pc->next_phase;
    int duration = frame_duration_x5[toc->frame_rate_index];

    s->key_frame       = toc->iframe;
    s->duration        = (phase + 1) * duration / 5 - phase * duration / 5;
    pc->next_phase     = (phase + 1) % 5;
    avctx->sample_rate = toc->sample_rate;
}

/* the sync frame starting at offset off of the current input is the next one
 * that may be returned, off is negative for bytes buffered by earlier calls.
 * next_frame_offset is only set once the frame is returned, so that a rejected
 * candidate does not hide the timestamp of the first packet. */
static void set_frame_start(AVCodecParserContext *s, int off)
{
    AC4ParseContext *pc = s->priv_data;
    int64_t start = s->cur_offset + off;
    int first = !s->frame_offset && !s->next_frame_offset, found = 0;

    /* the packets ff_fetch_timestamp() selects from, keep the one containing
     * the candidate since a later candidate in it may be found after the
     * framework dropped it */
    for (int i = 0; i < AV_PARSER_PTS_NB; i++) {
        if (start >= s->cur_frame_offset[i] && s->cur_frame_end[i] &&
            (s->frame_offset < s->cur_frame_offset[i] || first)) {
            found = 1;
            if (start < s->cur_frame_end[i])
                pc->pkt = (AC4Packet){ s->cur_frame_offset[i], s->cur_frame_end[i],
                                       s->cur_frame_pts[i], s->cur_frame_dts[i],
                                       s->cur_frame_pos[i] };
        }
    }

    ff_fetch_timestamp(s, off, 0, 0);
    if (found) {
        /* ff_fetch_timestamp() measured the offset from next_frame_offset. */
        s->offset += start - s->next_frame_offset;
    } else if (start >= pc->pkt.offset && start < pc->pkt.end &&
               (s->frame_offset < pc->pkt.offset || first)) {
        s->pts    = pc->pkt.pts;
        s->dts    = pc->pkt.dts;
        s->pos    = pc->pkt.pos;
        s->offset = start - pc->pkt.offset;
    }
}

/* the buffered sync frame candidate changes, restart its TOC parsing */
static void skip_buffered(AC4ParseContext *pc, int size)
{
    pc->buf_pos += size;
    if (pc->buf_pos == pc->buf_len)
        pc->buf_pos = pc->buf_len = 0;
    pc->version_offset = pc->version_done = 0;
}

static int ac4_parse(AVCodecParserContext *s, AVCodecContext *avctx,
                     const uint8_t **poutbuf, int *poutbuf_size,
                     const uint8_t *buf, int buf_size)
{
    AC4ParseContext *pc = s->priv_data;
    int header_size, payload_size, ret;
    AC4TOC toc;
    int i = 0;

    *poutbuf      = NULL;
    *poutbuf_size = 0;
    s->key_frame  = -1;
    s->pict_type  = AV_PICTURE_TYPE_NONE;
    s->duration   = 0;

    /* container packets may contain raw AC-4 frames without a sync header */
    if (s->flags & PARSER_FLAG_COMPLETE_FRAMES) {
        pc->version_offset = pc->version_done = 0;
        if (parse_toc(pc, &toc, buf, buf_size) > 0)
            set_frame_info(s, avctx, &toc);
        *poutbuf      = buf;
        *poutbuf_size = buf_size;
        return buf_size;
    }

    /* drop the frame returned by the previous call, keep the bytes after it */
    if (pc->buf_out) {
        skip_buffered(pc, pc->buf_out);
        pc->buf_out = 0;
        if (pc->buf_len)
            set_frame_start(s, pc->buf_pos - pc->buf_len);
    }

    for (;;) {
        if (!pc->buf_len) {
            if (!buf_size) {
                av_freep(&pc->buf);
                pc->buf_alloc_size = 0;
                av_freep(&pc->crc_steps);
                pc->crc_steps_size = 0;
                pc->crc_nb_steps   = 0;
                pc->next_phase     = 0;
                return 0;
            }
            for (; i < buf_size - 1; i++) {
                if (buf[i] == 0xac && (buf[i + 1] == 0x40 || buf[i + 1] == 0x41))
                    break;
            }
            if (i == buf_size - 1 && buf[i] != 0xac)
                i++;
            if (i == buf_size)
                return i;

            pc->version_offset = pc->version_done = 0;
            ret = check_frame(pc, buf + i, s->cur_offset + i, buf_size - i,
                              &header_size, &payload_size, &toc);
            if (ret >= 0)
                set_frame_start(s, i);
            if (ret > 0) {
                *poutbuf      = buf + i + header_size;
                *poutbuf_size = payload_size;
                set_frame_info(s, avctx, &toc);
                s->next_frame_offset = s->cur_offset + i;
                return i + ret;
            }
            if (ret < 0) {
                i++;
                continue;
            }
        } else {
            int size = pc->buf_len - pc->buf_pos;

            /* do not parse the TOC of an incomplete frame at the end of the input */
            if (!buf_size && frame_bytes_needed(pc->buf + pc->buf_pos, size) > size)
                ret = -1;
            else
                ret = check_frame(pc, pc->buf + pc->buf_pos,
                                  s->cur_offset + i - size, size,
                                  &header_size, &payload_size, &toc);
            if (ret > 0) {
                *poutbuf      = pc->buf + pc->buf_pos + header_size;
                *poutbuf_size = payload_size;
                set_frame_info(s, avctx, &toc);
                s->next_frame_offset = s->cur_offset + i - size;
                pc->buf_out = ret;
                return i;
            }
            /* at the end of the input, an incomplete frame is treated as
             * invalid so that the frames buffered after it are not lost */
            if (ret < 0 || !buf_size) {
                /* false sync word, resume the search in the buffered bytes */
                int skip = pc->buf_pos + 1;

                while (skip < pc->buf_len &&
                       !(pc->buf[skip] == 0xac &&
                         (skip == pc->buf_len - 1 || pc->buf[skip + 1] == 0x40 ||
                          pc->buf[skip + 1] == 0x41)))
                    skip++;
                skip_buffered(pc, skip - pc->buf_pos);
                if (pc->buf_len)
                    set_frame_start(s, i - (pc->buf_len - pc->buf_pos));
                continue;
            }
            if (i == buf_size)
                return i;
        }

        /* the sync frame is incomplete, buffer at most up to its end */
        {
            int size  = pc->buf_len - pc->buf_pos;
            int need  = size ? frame_bytes_needed(pc->buf + pc->buf_pos, size) :
                               frame_bytes_needed(buf + i, buf_size - i);
            int count = FFMIN(need - size, buf_size - i);
            uint8_t *tmp;

            /* move the candidate to the start of the buffer once the bytes
             * before it are at least as large, so that the total copy stays
             * linear in the input size and the buffer within twice the
             * largest sync frame */
            if (pc->buf_pos && pc->buf_pos >= size) {
                memmove(pc->buf, pc->buf + pc->buf_pos, size);
                pc->buf_len = size;
                pc->buf_pos = 0;
            }
            tmp = av_fast_realloc(pc->buf, &pc->buf_alloc_size,
                                  pc->buf_len + count +
                                  AV_INPUT_BUFFER_PADDING_SIZE);
            if (!tmp) {
                av_log(avctx, AV_LOG_ERROR,
                       "Cannot allocate %d bytes for an AC-4 frame\n", need);
                /* the current frame is lost, a later one may still fit */
                if (size)
                    skip_buffered(pc, size);
                else
                    i++;
                continue;
            }
            pc->buf = tmp;
            memcpy(pc->buf + pc->buf_len, buf + i, count);
            pc->buf_len += count;
            memset(pc->buf + pc->buf_len, 0, AV_INPUT_BUFFER_PADDING_SIZE);
            i += count;
        }
    }
}

static void ac4_parse_close(AVCodecParserContext *s)
{
    AC4ParseContext *pc = s->priv_data;
    av_freep(&pc->buf);
    av_freep(&pc->crc_steps);
}

const FFCodecParser ff_ac4_parser = {
    PARSER_CODEC_LIST(AV_CODEC_ID_AC4),
    .priv_data_size = sizeof(AC4ParseContext),
    .parse          = ac4_parse,
    .close          = ac4_parse_close,
};
