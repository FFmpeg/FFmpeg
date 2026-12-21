/*
 * AV1 helper functions for muxers
 * Copyright (c) 2018 James Almer <jamrial@gmail.com>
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

#include "libavutil/avassert.h"
#include "libavutil/mem.h"
#include "libavutil/pixfmt.h"
#include "libavcodec/av1.h"
#include "libavcodec/av1_parse.h"
#include "libavcodec/defs.h"
#include "av1.h"
#include "avio.h"
#include "avio_internal.h"

static int av1_filter_obus(AVIOContext *pb, const uint8_t *buf,
                           int size, int *offset)
{
    const uint8_t *start = buf, *end = buf + size;
    int off;
    enum {
        START_NOT_FOUND,
        START_FOUND,
        END_FOUND,
        OFFSET_IMPOSSIBLE,
    } state = START_NOT_FOUND;

    off = size = 0;
    while (buf < end) {
        int64_t obu_size;
        int start_pos, type, temporal_id, spatial_id;
        int len = parse_obu_header(buf, end - buf, &obu_size, &start_pos,
                                   &type, &temporal_id, &spatial_id);
        if (len < 0)
            return len;

        switch (type) {
        case AV1_OBU_TEMPORAL_DELIMITER:
        case AV1_OBU_REDUNDANT_FRAME_HEADER:
        case AV1_OBU_TILE_LIST:
        case AV1_OBU_PADDING:
            if (state == START_FOUND)
                state = END_FOUND;
            break;
        default:
            if (state == START_NOT_FOUND) {
                off   = buf - start;
                state = START_FOUND;
            } else if (state == END_FOUND) {
                state = OFFSET_IMPOSSIBLE;
            }
            if (pb)
                avio_write(pb, buf, len);
            size += len;
            break;
        }
        buf += len;
    }

    if (offset)
        *offset = state != OFFSET_IMPOSSIBLE ? off : -1;

    return size;
}

int ff_av1_filter_obus(AVIOContext *pb, const uint8_t *buf, int size)
{
    return av1_filter_obus(pb, buf, size, NULL);
}

int ff_av1_filter_obus_buf(const uint8_t *in, uint8_t **out,
                           int *size, int *offset)
{
    FFIOContext pb;
    uint8_t *buf;
    int len, off, ret;

    len = ret = av1_filter_obus(NULL, in, *size, &off);
    if (ret < 0) {
        return ret;
    }
    if (off >= 0) {
        *out    = (uint8_t *)in;
        *size   = len;
        *offset = off;

        return 0;
    }

    buf = av_malloc(len + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!buf)
        return AVERROR(ENOMEM);

    ffio_init_write_context(&pb, buf, len);

    ret = av1_filter_obus(&pb.pub, in, *size, NULL);
    av_assert1(ret == len);

    memset(buf + len, 0, AV_INPUT_BUFFER_PADDING_SIZE);

    *out  = buf;
    *size = len;
    *offset = 0;

    return 0;
}

static int parse_sequence_header(AV1RawSequenceHeader *first, int repeated,
                                 const uint8_t *buf, int size)
{
    CodedBitstreamContext *cbc;
    CodedBitstreamFragment frag = { 0 };
    int ret;

    ret = ff_lavf_cbs_init(&cbc, AV_CODEC_ID_AV1, NULL);
    if (ret < 0)
        return ret;

    ret = ff_lavf_cbs_read(cbc, &frag, NULL, buf, size);
    if (ret >= 0) {
        AV1RawOBU *obu = frag.units[0].content;
        AV1RawSequenceHeader *seq = &obu->obu.sequence_header;

        /* Only operating_parameters_info may change between repeated headers. */
        memset(seq->decoder_buffer_delay, 0, sizeof(seq->decoder_buffer_delay));
        memset(seq->encoder_buffer_delay, 0, sizeof(seq->encoder_buffer_delay));
        memset(seq->low_delay_mode_flag,  0, sizeof(seq->low_delay_mode_flag));
        if (!repeated)
            memcpy(first, seq, sizeof(*first));
        else if (memcmp(first, seq, sizeof(*first)))
            ret = AVERROR_INVALIDDATA;
    }

    ff_lavf_cbs_fragment_free(&frag);
    ff_lavf_cbs_close(&cbc);
    return ret;
}

/* Validate all headers before writing. Keep the first and locate any metadata. */
static int find_sequence_header(AV1RawSequenceHeader *seq, const uint8_t *buf, int size,
                                const uint8_t **header, const uint8_t **metadata)
{
    int seq_size = 0;

    while (size > 0) {
        int64_t obu_size;
        int start_pos, type, temporal_id, spatial_id;
        int len = parse_obu_header(buf, size, &obu_size, &start_pos,
                                   &type, &temporal_id, &spatial_id);
        if (len < 0)
            return len;

        if (type == AV1_OBU_SEQUENCE_HEADER) {
            int ret = parse_sequence_header(seq, !!seq_size, buf, len);
            if (ret < 0)
                return ret;
            if (!seq_size) {
                *header = buf;
                seq_size = len;
            }
        } else if (type == AV1_OBU_METADATA && metadata) {
            if (!obu_size)
                return AVERROR_INVALIDDATA;
            if (!*metadata)
                *metadata = buf;
        }
        size -= len;
        buf  += len;
    }

    return seq_size;
}

int ff_av1_parse_seq_header(AV1RawSequenceHeader *seq, const uint8_t *buf, int size)
{
    const uint8_t *header;
    int offset, ret;

    if (size <= 0)
        return AVERROR_INVALIDDATA;

    offset = buf[0] & 0x80 ? 4 : 0;
    if (offset && (buf[0] != 0x81 || size < 4))
        return AVERROR_INVALIDDATA;

    ret = find_sequence_header(seq, buf + offset, size - offset, &header, NULL);
    if (ret)
        return FFMIN(ret, 1);
    if (!offset)
        return AVERROR_INVALIDDATA;

    *seq = (AV1RawSequenceHeader) {
        .seq_profile      = buf[1] >> 5,
        .seq_level_idx[0] = buf[1] & 31,
        .seq_tier[0]      = buf[2] >> 7,
        .color_config = {
            .high_bitdepth            = (buf[2] >> 6) & 1,
            .twelve_bit               = (buf[2] >> 5) & 1,
            .mono_chrome              = (buf[2] >> 4) & 1,
            .subsampling_x            = (buf[2] >> 3) & 1,
            .subsampling_y            = (buf[2] >> 2) & 1,
            .chroma_sample_position   = buf[2] & 3,
            .color_primaries          = AVCOL_PRI_UNSPECIFIED,
            .transfer_characteristics = AVCOL_TRC_UNSPECIFIED,
            .matrix_coefficients      = AVCOL_SPC_UNSPECIFIED,
        },
    };
    return 0;
}

int ff_isom_write_av1c(AVIOContext *pb, const uint8_t *buf, int size,
                       int write_seq_header)
{
    AV1RawSequenceHeader seq;
    const AV1RawColorConfig *color = &seq.color_config;
    const uint8_t *header, *meta = NULL;
    int seq_size;

    if (size <= 0)
        return AVERROR_INVALIDDATA;

    if (buf[0] & 0x80) {
        // first bit is nonzero, the passed data does not consist purely of
        // OBUs. Expect that the data is already in AV1CodecConfigurationRecord
        // format.
        int config_record_version = buf[0] & 0x7f;
        if (config_record_version != 1 || size < 4) {
            return AVERROR_INVALIDDATA;
        }

        avio_write(pb, buf, size);

        return 0;
    }

    seq_size = find_sequence_header(&seq, buf, size, &header, &meta);
    if (seq_size <= 0)
        return seq_size ? seq_size : AVERROR_INVALIDDATA;

    avio_w8(pb, 0x81); // marker and version
    avio_w8(pb, seq.seq_profile << 5 | seq.seq_level_idx[0]);
    avio_w8(pb, seq.seq_tier[0] << 7 | color->high_bitdepth << 6 | color->twelve_bit << 5 |
                color->mono_chrome << 4 | color->subsampling_x << 3 | color->subsampling_y << 2 |
                color->chroma_sample_position);
    avio_w8(pb, 0);
    if (write_seq_header)
        avio_write(pb, header, seq_size);

    /* Only HDR metadata applies to all samples. Copy it after the Sequence Header. */
    while (meta && meta < buf + size) {
        int64_t obu_size;
        int start_pos, type, temporal_id, spatial_id;
        int len = parse_obu_header(meta, buf + size - meta, &obu_size, &start_pos,
                                   &type, &temporal_id, &spatial_id);
        if (len < 0)
            return len;
        if (type == AV1_OBU_METADATA) {
            GetBitContext gb;
            int64_t metadata_type;

            init_get_bits8(&gb, meta + start_pos, FFMIN(obu_size, 8));
            metadata_type = get_leb128(&gb);
            if (get_bits_left(&gb) >= 0 &&
                !(meta[start_pos + get_bits_count(&gb) / 8 - 1] & 0x80) &&
                (metadata_type == AV1_METADATA_TYPE_HDR_CLL ||
                 metadata_type == AV1_METADATA_TYPE_HDR_MDCV))
                avio_write(pb, meta, len);
        }
        meta += len;
    }
    return 0;
}
