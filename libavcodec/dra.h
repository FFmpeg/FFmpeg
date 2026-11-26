/*
 * DRA audio parameters (GB/T 22726-2008)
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

#ifndef AVCODEC_DRA_H
#define AVCODEC_DRA_H

#include <stdint.h>

#include "libavutil/intreadwrite.h"

/* GB/T 22726-2008, Table 10. The last three indices are reserved. */
static const int ff_dra_sample_rates[16] = {
     8000,  11025,  12000,  16000,  22050, 24000, 32000, 44100,
    48000,  88200,  96000, 176400, 192000,
};

/* All core sample rates divide this clock rate. */
#define DRA_TIME_BASE 28224000
#define DRA_HEADER_SIZE 6

typedef struct DRAHeader {
    int core_size;
    int samples;
    int rate_index;
    int normal_channels;
    int lfe_channels;
    int extended;
    int aux_ch_layout;
} DRAHeader;

/* GB/T 22726-2008, 5.4. Read exactly six bytes, including the sync word. */
static inline int ff_dra_read_header(const uint8_t *buf, int size, DRAHeader *h)
{
    uint32_t bits;

    if (size < DRA_HEADER_SIZE || AV_RB16(buf) != 0x7fff)
        return 0;
    bits = AV_RB32(buf + 2);
    h->extended = bits >> 31;
    bits <<= 1;
    if (h->extended) {
        h->core_size = (bits >> 19) * 4;
        bits <<= 13;
    } else {
        h->core_size = (bits >> 22) * 4;
        bits <<= 10;
    }
    h->samples = 128 << (bits >> 30);
    h->rate_index = (bits >> 26) & 15;
    bits <<= 6;
    if (h->extended) {
        h->normal_channels = 1 + (bits >> 26);
        h->lfe_channels = (bits >> 24) & 3;
        bits <<= 8;
    } else {
        h->normal_channels = 1 + (bits >> 29);
        h->lfe_channels = (bits >> 28) & 1;
        bits <<= 4;
    }
    /* This flag signals speaker configuration data in the auxiliary payload. */
    h->aux_ch_layout = bits >> 31;
    return h->core_size >= DRA_HEADER_SIZE && ff_dra_sample_rates[h->rate_index];
}

/* GD/J 058-2014, 6.3. The short outer length excludes its length byte.
 * Each block length includes its two-byte header. */
#define DRA_PLUS_MAX_AUX_SIZE (256 + 65535)

typedef struct DRAPlusInfo {
    int end;         /* Frame size from the outer length, if available. */
    int needed;      /* Bytes needed to continue reading the block chain. */
    int last_block;  /* The last block header accounts for the outer length. */
    const uint8_t *sbr_data;
    int sbr_size;
    int chan_mode;   /* GD/J 058-2014, Table 2, or -1 if absent. */
} DRAPlusInfo;

static inline DRAPlusInfo ff_dra_read_aux(const uint8_t *buf, int size, const DRAHeader *h)
{
    DRAPlusInfo aux = { .chan_mode = -1 };
    int first, pos = h->core_size;

    if (!h->aux_ch_layout)
        return aux;
    if (pos >= size) {
        aux.needed = pos + 1;
        return aux;
    }

    aux.end = pos + 1 + buf[pos];
    if (buf[pos++] == 255) {
        if (size - pos < 2) {
            aux.end = 0;
            aux.needed = pos + 2;
            return aux;
        }
        /* GD/J 058-2014, 6.3 sets AuxDataLenTotal to 256 + EscAuxDataLen
         * and adds both extension bytes to count before the first block. */
        aux.end += AV_RB16(buf + pos);
        pos += 2;
    }

    first = pos;
    while (aux.end - pos >= 2) {
        int block, len;

        if (size - pos < 2) {
            aux.needed = pos == first ? pos + 2 : aux.end;
            break;
        }
        block = AV_RB16(buf + pos);
        len = block >> 4;
        if (len < 2 || len > aux.end - pos)
            break;
        aux.last_block = len == aux.end - pos;
        if (len > size - pos) {
            aux.needed = aux.end;
            break;
        }
        if (len > 2) {
            switch (block & 15) {
            case 1: /* ID_SBR */
                aux.sbr_data = buf + pos + 2;
                aux.sbr_size = len - 2;
                break;
            case 2: /* ID_LAYERED */
                aux.chan_mode = buf[pos + 2] >> 6;
                break;
            /* CRC, fill and reserved payloads have no framing parameters. */
            }
        }
        pos += len;
    }
    return aux;
}

/* Plain DRA can carry application-defined auxiliary data (GB/T 22726-2008,
 * 6.11). A matching next header also confirms a boundary in that case. */
static inline int ff_dra_frame_size(const uint8_t *buf, int size, const DRAHeader *h,
                                    const DRAPlusInfo *aux, int eof)
{
    DRAHeader next;

    if (aux->last_block)
        return size >= aux->end ? aux->end : 0;
    if (aux->end && ((eof && size == aux->end) ||
                     (size > aux->end && ff_dra_read_header(buf + aux->end, size - aux->end, &next))))
        return aux->end;
    if (eof && size == h->core_size)
        return size;
    /* A short auxiliary length can also start a sync word. */
    if (!eof && aux->end && size < aux->end + DRA_HEADER_SIZE)
        return 0;
    return size > h->core_size && ff_dra_read_header(buf + h->core_size, size - h->core_size, &next)
           ? h->core_size : 0;
}

#endif /* AVCODEC_DRA_H */
