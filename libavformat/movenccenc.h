/*
 * MOV CENC/CBCS (Common Encryption) writer
 * Copyright (c) 2015 Eran Kornblau <erankor at gmail dot com>
 * Copyright (c) 2026 Olivier Ayache <olivier dot ayache at gmail dot com>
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

#ifndef AVFORMAT_MOVENCCENC_H
#define AVFORMAT_MOVENCCENC_H

#include "libavformat/cbs_av1.h"
#include "libavformat/cbs_h264.h"
#include "libavformat/cbs_h265.h"
#include "libavformat/cbs_vp9.h"
#include "libavcodec/h264_ps.h"
#include "libavcodec/hevc/ps.h"
#include "libavcodec/hevc/sei.h"
#include "libavutil/aes.h"
#include "libavutil/aes_ctr.h"
#include "avformat.h"
#include "avio.h"
#include "cbs.h"

#define CENC_KID_SIZE (16)

#define CBCS_IV_SIZE (16)
#define CBCS_AUDIO_SKIP (0)
#define CBCS_AUDIO_ENCRYPTED (16)
#define CBCS_VIDEO_SKIP (144)
#define CBCS_VIDEO_ENCRYPTED (16)

struct MOVTrack;

typedef enum {
    MOV_ENC_CENC_VERSION_1 = 1,
    MOV_ENC_CENC_VERSION_3 = 3,
} MOVEncryptionVersion;

typedef struct TileGroupInfo {
    uint32_t encrypted_bytes;
    uint32_t clear_bytes;
    uint8_t *data;
} TileGroupInfo;

typedef struct DeferedWriteInfo {
    size_t size;
    const uint8_t *data;
} DeferedWriteInfo;

typedef struct WriteInfo {
    int type;
    union {
        unsigned int val;
        DeferedWriteInfo write_info;
    };
} WriteInfo;

typedef struct {
    void *log_ctx;

    MOVEncryptionVersion spec_version;
    int use_saiz_versions;
    struct AVAESCTR* aes_ctr;
    struct AVAES* aes_cbc;
    uint8_t iv_cbc[CBCS_IV_SIZE];
    const uint8_t* iv;
    int iv_size;
    int constant_iv;

    uint8_t* auxiliary_info;
    uint8_t* total_auxiliary_info;
    size_t auxiliary_info_size;
    size_t total_auxiliary_info_size;
    size_t auxiliary_info_alloc_size;
    size_t total_auxiliary_info_alloc_size;
    uint32_t auxiliary_info_entries;
    uint32_t total_auxiliary_info_entries;

    /* subsample support */
    int use_subsamples;
    uint16_t subsample_count;
    size_t auxiliary_info_subsample_start;
    size_t total_auxiliary_info_subsample_start;
    void* auxiliary_info_sizes;
    void* total_auxiliary_info_sizes;
    size_t  auxiliary_info_sizes_alloc_size;
    size_t  total_auxiliary_info_sizes_alloc_size;

    int total_info_needed;

    WriteInfo *write_info;
    size_t write_info_size;
    size_t write_info_alloc_size;

    /* H264/HEVC specific */
    CodedBitstreamH2645Context* h2645_context;
    int dp_attached_to; ///< index of the last partition B/C claimed
    unsigned slice_id;
    uint8_t separate_colour_plane_flag;
    uint8_t redundant_pic_cnt_present_flag;
    int filter_ps;

    /* AV1 specific */
    TileGroupInfo *tile_group_info;
    uint16_t tile_cols;
    uint16_t tile_rows;
    uint8_t tile_size_bytes_minus1;
    int tg_start;
    int tg_end;
    int tile_num;

    /* CBS */
    CodedBitstreamContext *cbc;
    CodedBitstreamFragment temporal_unit;

    enum AVMediaType codec_type;
    enum AVCodecID codec_id;

} MOVMuxCencContext;

/**
 * Initialize a CENC context
 * @param encryption_scheme encryption scheme (can be cenc-aes-ctr or cenc-aes-cbc)
 * @param key encryption key, must have a length of AES_CTR_KEY_SIZE
 * @param use_subsamples when enabled parts of a packet can be encrypted, otherwise the whole packet is encrypted
 */
int ff_mov_cenc_init(MOVMuxCencContext* ctx, char* encryption_scheme, uint8_t* encryption_key, uint8_t* encryption_iv, int use_subsamples,
                     enum AVCodecID codec_id, int bitexact,  int total_info_needed, void *log_ctx);

int ff_mov_cenc_set_extradata(MOVMuxCencContext* ctx, enum AVMediaType codec_type, const AVCodecParameters* par);

/**
 * Free a CENC context
 */
void ff_mov_cenc_free(MOVMuxCencContext* ctx);

/**
 * Write a fully encrypted packet
 */
int ff_mov_cenc_write_packet(MOVMuxCencContext* ctx, AVIOContext *pb, const uint8_t *buf_in, int size);

/**
 * Parse AVC/HEVC NAL units from annex B format.
 * For H.264 and HEVC and cenc-v1 as encryption_version, the length prefix and type are written in the clear while the body is encrypted.
 * For H.264 and HEVC and cenc-v3 as encryption_version, the length prefix, the NAL headers, the non VCL units, and the slice headers are written in the clear while the rest of the slices are encrypted.
 * @return A negative AVERROR on failure, or the
 *         number of bytes written on success.
 */
int ff_mov_cenc_parse_nal_units(MOVMuxCencContext* ctx, AVIOContext *pb, AVPacket *avpkt, int filter_ps);

/**
 * Write units that are in MP4 format.
 * For H.264 and HEVC and cenc-v1 as encryption_version, the nal size and type are written in the clear while the body is encrypted.
 * For H.264 and HEVC and cenc-v3 as encryption_version, the nal size, the NAL headers, the non VCL units and the slice headers are written in the clear too while the rest of the slices are encrypted.
 * For AV1, only the decode_tile should be encrypted while everything else is in the clear.
 * For VP9, the uncompressed header are written in the clear in addition to necessary frame data to ensure block alignment while the remaining data is encrypted.
 * @return A negative AVERROR on failure. On success, the cenc-v1 version returns
 *         zero after writing the entire packet. The cenc-v3 version returns the
 *         number of bytes written, or zero if no sample was emitted.
 */
int ff_mov_cenc_write_units(MOVMuxCencContext* ctx, int nal_length_size,
    AVIOContext *pb, AVPacket *avpkt);

/**
 * Clear subsample data. To be called for fragmented output.
 */
void ff_mov_cenc_flush(MOVMuxCencContext* ctx);

/**
 * Write the cenc atoms that should reside inside stbl
 */
void ff_mov_cenc_write_stbl_atoms(MOVMuxCencContext* ctx, AVIOContext *pb, int64_t offset_adjustment, int use_total);

/**
 * Write the sinf atom, contained inside stsd
 */
int ff_mov_cenc_write_sinf_tag(struct MOVTrack* track, AVIOContext *pb, uint8_t* kid);

#endif /* AVFORMAT_MOVENCCENC_H */
