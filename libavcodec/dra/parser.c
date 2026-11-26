/*
 * DRA audio parser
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

#include "libavutil/channel_layout.h"
#include "libavutil/fifo.h"
#include "libavutil/log.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"
#include "libavcodec/aac.h"
#include "libavcodec/dra.h"
#include "libavcodec/parser_internal.h"
#include "libavcodec/sbr.h"

/* Bound the search for the end of an application-defined auxiliary payload. */
#define DRA_SYNC_WINDOW (1 << 20)
#define DRA_MAX_CORE_SIZE (8191 * 4)

typedef struct DRATimestamp {
    int64_t begin, end;
    int64_t pts, dts, pos;
} DRATimestamp;

enum DRASyncState {
    DRA_UNSYNCED,
    DRA_SYNCED,
    DRA_SYNCED_PLUS,
};

typedef struct DRAParseContext {
    const AVClass *class;
    int log_level_offset;
    uint8_t *buffer;
    unsigned int capacity;
    int size;
    int begin;
    int target;
    enum DRASyncState sync;
    int64_t total_bytes;
    int64_t total_ticks;
    AVFifo *timestamps;
    SpectralBandReplication *sbr;
    int ps_stereo;
} DRAParseContext;

static int find_frame(const uint8_t *buf, int size, enum DRASyncState sync, int flush,
                      int *start, DRAHeader *header, DRAPlusInfo *aux, int *needed)
{
    DRAHeader next;
    int len, core_end, i;
    int truncated = 0, incomplete;

    for (i = 0; i <= size - DRA_HEADER_SIZE; i++)
        if (ff_dra_read_header(buf + i, size - i, header))
            break;
    *start = i;
    buf  += i;
    size -= i;
    *needed = FFMIN(DRA_SYNC_WINDOW, FFMAX(64, size * 2));
    if (size < DRA_HEADER_SIZE)
        return 0;

    core_end = header->core_size;
    if (*start)
        sync = DRA_UNSYNCED;
    *aux = ff_dra_read_aux(buf, size, header);
    /* A matching final block length identifies its payload even when cut. */
    if (flush && aux->needed && aux->last_block)
        return 0;
    /* At EOF a candidate may be incomplete, but a later frame can still
     * be recovered before discarding it. */
    incomplete = flush && (core_end > size ||
                           (aux->needed && sync == DRA_SYNCED_PLUS));
    if (!incomplete) {
        len = ff_dra_frame_size(buf, size, header, aux, flush);
        if (len)
            return len;
    }

    if (!flush) {
        int target = aux->needed;
        if (!target && aux->end &&
            (buf[core_end] != 255 || aux->end <= size))
            target = aux->end + DRA_HEADER_SIZE;
        if (!target)
            target = core_end + DRA_HEADER_SIZE;
        if (target > size) {
            *needed = target;
            return 0;
        }
    }

    /* The word count excludes application-defined auxiliary data, even
     * when the channel configuration flag is clear (6.3.2 and 6.3.7). */
    for (i = sync == DRA_SYNCED && core_end <= size ? core_end : 1;
         i <= size - DRA_HEADER_SIZE; i++) {
        DRAPlusInfo candidate;
        DRAHeader successor;

        if (!ff_dra_read_header(buf + i, size - i, &next))
            continue;
        if (i >= core_end) {
            if (incomplete)
                break; /* Do not search inside the truncated auxiliary payload. */
            if (next.core_size <= size - i)
                return i;
            if (!truncated)
                truncated = i;
            continue;
        }
        candidate = ff_dra_read_aux(buf + i, size - i, &next);
        len = ff_dra_frame_size(buf + i, size - i, &next, &candidate, flush);
        if (!len)
            continue;
        /* Inside a synchronized DRA+ core, require a complete block
         * chain ending at the next header or exactly at EOF. */
        if (sync == DRA_SYNCED_PLUS &&
            (!candidate.last_block ||
             (!(flush && i + len == size) &&
              !ff_dra_read_header(buf + i + len, size - i - len, &successor))))
            continue;
        *start += i;
        *header = next;
        *aux = candidate;
        return len;
    }
    if (!flush || incomplete)
        return 0;
    if (truncated)
        return truncated;
    /* Check whether the remaining bytes could begin a truncated frame.
     * Supply valid length and rate bits for the missing part of the header. */
    for (i = FFMAX(i, core_end); i + 1 < size; i++) {
        uint8_t tail[DRA_HEADER_SIZE] = { 0x7f, 0xff, 0x01, 0xe0 };
        memcpy(tail, buf + i, size - i);
        if (ff_dra_read_header(tail, sizeof(tail), &next))
            return i;
    }
    return size;
}

static int dra_read_ps(DRAParseContext *d, const DRAPlusInfo *aux, int sample_rate)
{
    GetBitContext gb;
    int type, crc, has_header, ps = 0;

    init_get_bits8(&gb, aux->sbr_data, aux->sbr_size);
    /* GD/J 058-2014, 8.1 refers to sbr_extension_data(). The radio
     * recording prefixes it with the four-bit MPEG-4 extension type. */
    type = get_bits(&gb, 4);
    crc = type == EXT_SBR_DATA_CRC;
    if ((type != EXT_SBR_DATA && !crc) || get_bits_left(&gb) < 10 * crc + 1)
        return d->ps_stereo;
    has_header = show_bits(&gb, 10 * crc + 1) & 1;
    if (!d->sbr) {
        /* Delta frames need a previous SBR header to locate the PS data. */
        if (!has_header)
            return 0;
        d->sbr = av_mallocz(sizeof(*d->sbr));
        if (!d->sbr) {
            av_log(d, AV_LOG_ERROR, "Cannot allocate DRA PS context\n");
            return 0;
        }
        ff_sbr_parse_init(d->sbr, d, TYPE_SCE);
        d->sbr->sample_rate = sample_rate;
    }
    ff_sbr_decode_extension(d->sbr, &gb, crc, aux->sbr_size, TYPE_SCE, 0, 1, &ps);
    /* A delta can confirm PS, but a missing or damaged delta cannot
     * establish a change of channel layout. */
    if (d->sbr->start) {
        if (ps && d->sbr->ps.common.start)
            d->ps_stereo = 1;
        else if (has_header && !ps) {
            d->ps_stereo = 0;
            d->sbr->ps.common.start = 0;
        }
    }
    return d->ps_stereo;
}

static int dra_set_frame_info(AVCodecParserContext *s, AVCodecContext *avctx,
                              const DRAHeader *header, const DRAPlusInfo *aux, int size)
{
    /* Default speaker sets from Table 29. */
    static const uint64_t layouts[] = {
        AV_CH_LAYOUT_MONO, AV_CH_LAYOUT_STEREO, AV_CH_LAYOUT_2_1,
        AV_CH_LAYOUT_QUAD, AV_CH_LAYOUT_5POINT0_BACK, AV_CH_LAYOUT_HEXAGONAL,
        AV_CH_LAYOUT_7POINT0, AV_CH_LAYOUT_OCTAGONAL,
    };
    DRAParseContext *d = s->priv_data;
    AVChannelLayout *layout = &avctx->ch_layout;
    int normal = header->normal_channels, lfe = header->lfe_channels;
    int rate = ff_dra_sample_rates[header->rate_index];
    int plus = aux->last_block && aux->end == size;
    /* The supported SBR grid has 16 time slots. The frequency tables
     * cover output rates up to 192 kHz. */
    int sbr = plus && aux->sbr_data && header->samples == 1024 && rate <= 96000;
    int read_ps = sbr && aux->chan_mode < 0 && normal == 1 && !lfe;
    int mode = plus ? aux->chan_mode : -1;

    if (d->sbr && (!read_ps || d->sync != DRA_SYNCED_PLUS || d->sbr->sample_rate != 2 * rate)) {
        av_freep(&d->sbr);
        d->ps_stereo = 0;
    }
    if (read_ps && dra_read_ps(d, aux, 2 * rate))
        mode = 1;
    /* GD/J 058-2014, 9.1. Mode 1 adds one normal channel. */
    if (mode >= 2) {
        normal = 5;
        lfe = 1;
    } else if (mode == 1) {
        normal++;
    }
    if (normal <= FF_ARRAY_ELEMS(layouts) && lfe <= 1 &&
        (mode >= 2 || (mode == 1 && normal == 2) ||
         (!header->extended && (!header->aux_ch_layout || plus)))) {
        av_channel_layout_uninit(layout);
        av_channel_layout_from_mask(layout, layouts[normal - 1] | (lfe ? AV_CH_LOW_FREQUENCY : 0));
    } else if (!lfe) {
        av_channel_layout_uninit(layout);
        layout->nb_channels = normal;
    } else {
        if (layout->order != AV_CHANNEL_ORDER_CUSTOM || layout->nb_channels != normal + lfe ||
            av_channel_layout_channel_from_index(layout, normal) != AV_CHAN_LOW_FREQUENCY) {
            int ret;
            av_channel_layout_uninit(layout);
            ret = av_channel_layout_custom_init(layout, normal + lfe);
            if (ret < 0)
                return ret;
        }
        if (normal == 2) {
            layout->u.map[0].id = mode == 1 ? AV_CHAN_FRONT_LEFT  : AV_CHAN_UNKNOWN;
            layout->u.map[1].id = mode == 1 ? AV_CHAN_FRONT_RIGHT : AV_CHAN_UNKNOWN;
        }
        /* Speaker positions are application-defined. Keep the LFE count. */
        layout->u.map[normal].id = AV_CHAN_LOW_FREQUENCY;
        if (lfe > 1)
            layout->u.map[normal + 1].id = AV_CHAN_LOW_FREQUENCY_2;
    }

    d->sync = plus ? DRA_SYNCED_PLUS : DRA_SYNCED;
    avctx->sample_rate = rate << sbr;
    avctx->frame_size = s->duration = header->samples << sbr;
    d->total_bytes += size;
    d->total_ticks += (DRA_TIME_BASE / rate) * header->samples;
    avctx->bit_rate = av_rescale(d->total_bytes, 8 * DRA_TIME_BASE, d->total_ticks);
    return 0;
}

/* Keep metadata for packets in which a sync word could start. A header
 * can take more input packets than the generic parser timestamp history. */
static int remember_timestamp(DRAParseContext *d, const AVCodecParserContext *s,
                              const uint8_t *buf, int size)
{
    int i = s->cur_frame_start_index;
    DRATimestamp stamp = { s->cur_frame_offset[i], s->cur_frame_end[i],
                           s->cur_frame_pts[i], s->cur_frame_dts[i], s->cur_frame_pos[i] };

    if (stamp.begin != s->cur_offset ||
        (stamp.pts == AV_NOPTS_VALUE && stamp.dts == AV_NOPTS_VALUE && stamp.pos < 0) ||
        !memchr(buf, 0x7f, size))
        return 0;
    /* Double a full queue: a single write only grows it by two entries. */
    if (!av_fifo_can_write(d->timestamps)) {
        size_t n = av_fifo_can_read(d->timestamps);
        if (n < DRA_SYNC_WINDOW) {
            int ret = av_fifo_grow2(d->timestamps, FFMIN(n, DRA_SYNC_WINDOW - n));
            if (ret < 0)
                return ret;
        }
    }
    return av_fifo_write(d->timestamps, &stamp, 1);
}

static void take_timestamp(DRAParseContext *d, AVCodecParserContext *s, int64_t offset,
                           int64_t end)
{
    DRATimestamp stamp;

    s->pts = s->dts = AV_NOPTS_VALUE;
    s->pos = -1;
    s->offset = 0;
    while (av_fifo_peek(d->timestamps, &stamp, 1, 0) >= 0 && stamp.begin <= offset) {
        av_fifo_drain2(d->timestamps, 1);
        if (offset < stamp.end) {
            s->pts = stamp.pts;
            s->dts = stamp.dts;
            s->pos = stamp.pos;
            s->offset = offset - stamp.begin;
        }
    }
    /* A packet that ends inside this frame cannot hold the next sync word. */
    while (av_fifo_peek(d->timestamps, &stamp, 1, 0) >= 0 && stamp.end <= end)
        av_fifo_drain2(d->timestamps, 1);
}

static int dra_parse(AVCodecParserContext *s, AVCodecContext *avctx,
                     const uint8_t **out, int *out_size,
                     const uint8_t *buf, int size)
{
    DRAParseContext *d = s->priv_data;
    DRAHeader h;
    DRAPlusInfo aux;
    int used = 0;
    const int flush = !size;

    *out_size = 0;
    if (s->flags & PARSER_FLAG_COMPLETE_FRAMES) {
        if (ff_dra_read_header(buf, size, &h) && h.core_size <= size) {
            aux = ff_dra_read_aux(buf, size, &h);
            if (!(aux.needed && (aux.last_block || d->sync == DRA_SYNCED_PLUS)) &&
                dra_set_frame_info(s, avctx, &h, &aux, size) >= 0) {
                *out = buf;
                *out_size = size;
                return size;
            }
        }
        d->sync = DRA_UNSYNCED;
        s->fetch_timestamp = 1;
        s->next_frame_offset = s->cur_offset + size;
        return size;
    }

    for (;;) {
        int start, len;
        uint8_t *buffer;

        if (d->size && (flush || d->size >= d->target)) {
            int64_t offset = s->cur_offset + used - d->size;
            len = find_frame(d->buffer + d->begin, d->size, d->sync, flush,
                             &start, &h, &aux, &d->target);
            if (start)
                d->sync = DRA_UNSYNCED;
            if (len && dra_set_frame_info(s, avctx, &h, &aux, len) >= 0) {
                *out = d->buffer + d->begin + start;
                *out_size = len;
                s->next_frame_offset = offset + start;
                take_timestamp(d, s, s->next_frame_offset, s->next_frame_offset + len);
                d->begin += start + len;
                d->size -= start + len;
                d->target = DRA_HEADER_SIZE;
                return used;
            }
            if (len || flush) {
                d->size = 0;
                d->sync = DRA_UNSYNCED;
                av_fifo_reset2(d->timestamps);
            } else if (start || d->size == DRA_SYNC_WINDOW) {
                DRATimestamp stamp;
                if (!start) {
                    /* Keep every core that might still lack its successor. */
                    start = d->size - (DRA_MAX_CORE_SIZE + DRA_PLUS_MAX_AUX_SIZE + DRA_HEADER_SIZE);
                    av_log(avctx, AV_LOG_WARNING, "DRA sync lost, discarding %d bytes\n", start);
                }
                d->begin += start;
                d->size -= start;
                d->sync = DRA_UNSYNCED;
                while (av_fifo_peek(d->timestamps, &stamp, 1, 0) >= 0 && stamp.end <= offset + start)
                    av_fifo_drain2(d->timestamps, 1);
            }
        }
        if (used == size) {
            if (flush)
                d->sync = DRA_UNSYNCED;
            return used;
        }
        if (!d->size) {
            d->begin = 0;
            d->target = DRA_HEADER_SIZE;
        }
        len = FFMIN(size - used, d->target - d->size);
        if (d->begin && d->begin + d->size + len + AV_INPUT_BUFFER_PADDING_SIZE > d->capacity) {
            memmove(d->buffer, d->buffer + d->begin, d->size);
            d->begin = 0;
        }
        buffer = av_fast_realloc(d->buffer, &d->capacity,
                                 d->begin + d->size + len + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!buffer)
            break;
        d->buffer = buffer;
        if (!used && remember_timestamp(d, s, buf, size) < 0)
            break;
        memcpy(buffer + d->begin + d->size, buf + used, len);
        d->size += len;
        memset(buffer + d->begin + d->size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        used += len;
    }
    av_log(avctx, AV_LOG_ERROR, "Cannot buffer DRA input\n");
    d->size = 0;
    d->sync = DRA_UNSYNCED;
    av_fifo_reset2(d->timestamps);
    return size;
}

/* Parsing optional PS metadata must not report a decode error during
 * stream copy. Keep its diagnostics available at debug log level. */
static const AVClass dra_parser_class = {
    .class_name = "DRA parser",
    .item_name  = av_default_item_name,
    .version    = LIBAVUTIL_VERSION_INT,
    .log_level_offset_offset = offsetof(DRAParseContext, log_level_offset),
};

static av_cold int dra_init(AVCodecParserContext *s)
{
    DRAParseContext *d = s->priv_data;
    d->class = &dra_parser_class;
    d->log_level_offset = AV_LOG_DEBUG - AV_LOG_ERROR;
    d->timestamps = av_fifo_alloc2(4, sizeof(DRATimestamp), AV_FIFO_FLAG_AUTO_GROW);
    if (!d->timestamps)
        return AVERROR(ENOMEM);
    av_fifo_auto_grow_limit(d->timestamps, DRA_SYNC_WINDOW);
    return 0;
}

static av_cold void dra_close(AVCodecParserContext *s)
{
    DRAParseContext *d = s->priv_data;
    av_freep(&d->sbr);
    av_fifo_freep2(&d->timestamps);
    av_freep(&d->buffer);
}

const FFCodecParser ff_dra_parser = {
    PARSER_CODEC_LIST(AV_CODEC_ID_DRA),
    .priv_data_size = sizeof(DRAParseContext),
    .init           = dra_init,
    .parse          = dra_parse,
    .close          = dra_close,
};
