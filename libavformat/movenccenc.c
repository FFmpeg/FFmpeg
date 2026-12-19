/*
 * MOV CENC (Common Encryption) writer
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
#include "movenccenc.h"
#include "libavcodec/av1_parse.h"
#include "libavcodec/bytestream.h"
#include "libavcodec/golomb.h"
#include "libavutil/attributes.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/random_seed.h"
#include "avio_internal.h"
#include "movenc.h"
#include "avc.h"
#include "nal.h"

#define AUXILIARY_INFO_ALLOC_SIZE(size, info, info_size, alloc_size) do { \
    size_t new_alloc_size; \
    void *new_info; \
    if ((info_size) + (size) > (alloc_size)) { \
        new_alloc_size = FFMAX((info_size) + (size), (alloc_size) * 2); \
        new_info = av_realloc((info), new_alloc_size); \
        if (!new_info) { \
            return AVERROR(ENOMEM); \
        } \
        (info) = new_info; \
        (alloc_size) = new_alloc_size; \
    } \
} while (0)

static int auxiliary_info_write(MOVMuxCencContext* ctx,
                                         const uint8_t *buf_in, int size)
{
    AUXILIARY_INFO_ALLOC_SIZE(size, ctx->auxiliary_info, ctx->auxiliary_info_size, ctx->auxiliary_info_alloc_size);

    if (ctx->total_info_needed) {
        AUXILIARY_INFO_ALLOC_SIZE(size, ctx->total_auxiliary_info, ctx->total_auxiliary_info_size, ctx->total_auxiliary_info_alloc_size);
    }

    memcpy(ctx->auxiliary_info + ctx->auxiliary_info_size, buf_in, size);
    ctx->auxiliary_info_size += size;

    if (ctx->total_info_needed) {
        memcpy(ctx->total_auxiliary_info + ctx->total_auxiliary_info_size, buf_in, size);
        ctx->total_auxiliary_info_size += size;
    }

    return 0;
}

#define AUXILIARY_INFO_WS(info, info_size, clear_bytes, encrypted_bytes, alloc_size) do { \
    AUXILIARY_INFO_ALLOC_SIZE(6, (info), (info_size), (alloc_size)); \
    p = (info) + (info_size); \
    AV_WB16(p, (clear_bytes)); \
    p += sizeof(uint16_t); \
    AV_WB32(p, (encrypted_bytes)); \
    (info_size) += 6; \
} while (0)

static void auxiliary_info_reset(MOVMuxCencContext* ctx)
{
    ctx->total_auxiliary_info_size = ctx->total_auxiliary_info_subsample_start;
    ctx->auxiliary_info_size = ctx->auxiliary_info_subsample_start;
    ctx->write_info_size = 0;
}

static int auxiliary_info_write_subsample(MOVMuxCencContext* ctx,
    uint16_t clear_bytes, uint32_t encrypted_bytes)
{
    uint8_t* p;

    if (!ctx->use_subsamples) {
        return 0;
    }

    if (ctx->subsample_count == UINT16_MAX) {
        av_log(ctx->log_ctx, AV_LOG_ERROR, "Too many encryption subsamples in a single sample.\n");
        return AVERROR_INVALIDDATA;
    }

    if (!ctx->use_saiz_versions && ctx->auxiliary_info_size - ctx->auxiliary_info_subsample_start + 6 > 255) {
        av_log(ctx->log_ctx, AV_LOG_ERROR, "A version 0 saiz entry can't exceed 255. Ensure the encoder is configured accordingly or use allow_saiz_version option.\n");
        return AVERROR_INVALIDDATA;
    }

    AUXILIARY_INFO_WS(ctx->auxiliary_info, ctx->auxiliary_info_size, clear_bytes, encrypted_bytes, ctx->auxiliary_info_alloc_size);

    if (ctx->total_info_needed)
        AUXILIARY_INFO_WS(ctx->total_auxiliary_info, ctx->total_auxiliary_info_size, clear_bytes, encrypted_bytes, ctx->total_auxiliary_info_alloc_size);

    ctx->subsample_count++;

    return 0;
}

/**
* Adds a new subsample
* Will divide into multiple subsamples if clear_bytes > 65535
* to honor https://aomediacodec.github.io/av1-isobmff/#subsample-encryption
*/
static int auxiliary_info_add_subsample(MOVMuxCencContext* ctx,
    uint32_t clear_bytes, uint32_t encrypted_bytes)
{
    int ret = 0;

    if (clear_bytes <= UINT16_MAX) {
        return auxiliary_info_write_subsample(ctx, clear_bytes, encrypted_bytes);
    }

    while (clear_bytes > UINT16_MAX) {
        ret = auxiliary_info_write_subsample(ctx, UINT16_MAX, 0);
        if (ret) {
            return ret;
        }
        clear_bytes -= UINT16_MAX;
    }

    if (clear_bytes > 0) {
        ret = auxiliary_info_write_subsample(ctx, clear_bytes, encrypted_bytes);
    }

    return ret;
}

/**
 * Encrypt the input buffer and write using avio_write
 */
static void mov_cenc_write_encrypted(MOVMuxCencContext* ctx, AVIOContext *pb,
                                     const uint8_t *buf_in, int size)
{
    uint8_t chunk[4096];
    const uint8_t* cur_pos = buf_in;
    int size_left = size;
    int cur_size;

    while (size_left > 0) {
        cur_size = FFMIN(size_left, sizeof(chunk));
        av_aes_ctr_crypt(ctx->aes_ctr, chunk, cur_pos, cur_size);
        avio_write(pb, chunk, cur_size);
        cur_pos += cur_size;
        size_left -= cur_size;
    }
}

/**
 * Encrypt the input buffer and write using avio_write with subsample pattern
 */
static void mov_cbcs_write_encrypted(MOVMuxCencContext* ctx, AVIOContext *pb,
                                     const uint8_t *buf_in, int size)
{
    int encrypted_bytes = ctx->codec_type == AVMEDIA_TYPE_VIDEO ? CBCS_VIDEO_ENCRYPTED : CBCS_AUDIO_ENCRYPTED;
    int clear_bytes = ctx->codec_type == AVMEDIA_TYPE_VIDEO ? CBCS_VIDEO_SKIP : CBCS_AUDIO_SKIP;
    const uint8_t* cur_pos = buf_in;
    uint8_t iv[16];
    uint8_t chunk[16];
    int size_left = size;

    memcpy(iv, ctx->iv, 16);

    while (size_left > 0) {
        if (size_left < encrypted_bytes) {
            avio_write(pb, cur_pos, size_left);
            break;
        }
        av_aes_crypt(ctx->aes_cbc, chunk, cur_pos, 1, iv, 0);
        avio_write(pb, chunk, encrypted_bytes);
        cur_pos += encrypted_bytes;
        size_left -= encrypted_bytes;
        if (clear_bytes > 0) {
            avio_write(pb, cur_pos, FFMIN(clear_bytes, size_left));
            cur_pos += FFMIN(clear_bytes, size_left);
            size_left -= FFMIN(clear_bytes, size_left);
        }
    }
}

/**
 * Start writing a packet
 */
static int mov_cenc_start_packet(MOVMuxCencContext* ctx)
{
    int ret;

    ctx->auxiliary_info_subsample_start = ctx->auxiliary_info_size;
    ctx->total_auxiliary_info_subsample_start = ctx->total_auxiliary_info_size;

    /* write the iv */
    if (!ctx->constant_iv){
        ret = auxiliary_info_write(ctx, ctx->iv, ctx->iv_size);
        if (ret) {
            return ret;
        }
    }

    if (!ctx->use_subsamples) {
        return 0;
    }

    /* write a zero subsample count */
    ctx->subsample_count = 0;
    ret = auxiliary_info_write(ctx, (uint8_t*)&ctx->subsample_count, sizeof(ctx->subsample_count));
    if (ret) {
        return ret;
    }

    size_t size = ctx->use_saiz_versions ? sizeof(uint32_t) : sizeof(uint8_t);

    /* add the auxiliary info entry size*/
    AUXILIARY_INFO_ALLOC_SIZE(size, ctx->auxiliary_info_sizes,
        size * ctx->auxiliary_info_entries, ctx->auxiliary_info_sizes_alloc_size);

    if (ctx->total_info_needed) {
        AUXILIARY_INFO_ALLOC_SIZE(size, ctx->total_auxiliary_info_sizes,
            size * ctx->total_auxiliary_info_entries, ctx->total_auxiliary_info_sizes_alloc_size);
    }

    return 0;
}

/**
 * Finalize a packet
 */
static void mov_cenc_end_packet(MOVMuxCencContext* ctx)
{

    if (ctx->aes_ctr) {
        av_aes_ctr_increment_iv(ctx->aes_ctr);
        ctx->iv = av_aes_ctr_get_iv(ctx->aes_ctr);
    }

    if (!ctx->use_subsamples) {
        ctx->auxiliary_info_entries++;
        ctx->total_auxiliary_info_entries++;
        return;
    }

    if (ctx->use_saiz_versions) {
        uint32_t *auxiliary_info_sizes = ctx->auxiliary_info_sizes;
        auxiliary_info_sizes[ctx->auxiliary_info_entries] =
        ctx->auxiliary_info_size - ctx->auxiliary_info_subsample_start;
    } else {
        uint8_t *auxiliary_info_sizes = ctx->auxiliary_info_sizes;
        auxiliary_info_sizes[ctx->auxiliary_info_entries] =
        ctx->auxiliary_info_size - ctx->auxiliary_info_subsample_start;
    }
    ctx->auxiliary_info_entries++;

    /* update the subsample count*/
    AV_WB16(ctx->auxiliary_info + ctx->auxiliary_info_subsample_start + (ctx->constant_iv ? 0 : ctx->iv_size), ctx->subsample_count);

    if (ctx->total_info_needed) {
        if (ctx->use_saiz_versions) {
            uint32_t *auxiliary_info_sizes = ctx->total_auxiliary_info_sizes;
            auxiliary_info_sizes[ctx->total_auxiliary_info_entries] =
            ctx->total_auxiliary_info_size - ctx->total_auxiliary_info_subsample_start;
        } else {
            uint8_t *auxiliary_info_sizes = ctx->total_auxiliary_info_sizes;
            auxiliary_info_sizes[ctx->total_auxiliary_info_entries] =
            ctx->total_auxiliary_info_size - ctx->total_auxiliary_info_subsample_start;
        }
        ctx->total_auxiliary_info_entries++;

        /* update the subsample count*/
        AV_WB16(ctx->total_auxiliary_info + ctx->total_auxiliary_info_subsample_start + (ctx->constant_iv ? 0 : ctx->iv_size), ctx->subsample_count);
    }

}

int ff_mov_cenc_write_packet(MOVMuxCencContext* ctx, AVIOContext *pb,
                          const uint8_t *buf_in, int size)
{
    int ret;

    ret = mov_cenc_start_packet(ctx);
    if (ret) {
        goto fail;
    }

    ret = auxiliary_info_add_subsample(ctx, 0, size);
    if (ret) {
        goto fail;
    }

    if (ctx->aes_ctr) {
        mov_cenc_write_encrypted(ctx, pb, buf_in, size);
    } else if (ctx->aes_cbc) {
        mov_cbcs_write_encrypted(ctx, pb, buf_in, size);
    }

    mov_cenc_end_packet(ctx);

fail:
    if (ret) {
        auxiliary_info_reset(ctx);
        return ret;
    }

    return 0;
}

int ff_mov_cenc_set_extradata(MOVMuxCencContext* ctx, enum AVMediaType codec_type,  const AVCodecParameters* par)
{
    int ret = 0;
    ctx->codec_type = codec_type;
    ctx->codec_id = par->codec_id;
    if (codec_type == AVMEDIA_TYPE_VIDEO) {
        switch (ctx->codec_id) {
            case AV_CODEC_ID_H264: {
                CodedBitstreamH264Context* priv_h264 = ctx->cbc->priv_data;
                ctx->h2645_context = &priv_h264->common;
                ret = ff_lavf_cbs_read_extradata(ctx->cbc, &ctx->temporal_unit, par);
                break;
            }
            case AV_CODEC_ID_HEVC: {
                CodedBitstreamH265Context* priv_h265 = ctx->cbc->priv_data;
                ctx->h2645_context = &priv_h265->common;
                ret = ff_lavf_cbs_read_extradata(ctx->cbc, &ctx->temporal_unit, par);
                break;
            }
            case AV_CODEC_ID_AV1:
                ret = ff_lavf_cbs_read_extradata(ctx->cbc, &ctx->temporal_unit, par);
                break;
            case AV_CODEC_ID_VP9:
                break;
            default:
                av_log(ctx->log_ctx, AV_LOG_ERROR, "CBCS encryption is unsupported for %s tracks\n",
                       avcodec_get_name(ctx->codec_id));
                return AVERROR(EINVAL);
        }
    }
    return ret;
}

static int get_tiles_info(MOVMuxCencContext *ctx, const AV1RawTileGroup *tile_group)
{
    GetByteContext gb;
    uint16_t tile_num;
    uint32_t tile_size = 0, tile_offset = 0, size = 0, size_bytes = 0;
    int cur_tile_num = ctx->tile_cols * ctx->tile_rows;

    if (ctx->tile_num < cur_tile_num) {
        int ret = av_reallocp_array(&ctx->tile_group_info, cur_tile_num,
                            sizeof(*ctx->tile_group_info));
        if (ret < 0) {
            ctx->tile_num = 0;
            return ret;
        }
    }

    ctx->tile_num = cur_tile_num;

    bytestream2_init(&gb, tile_group->tile_data.data,
                     tile_group->tile_data.data_size);

    if (tile_group->tg_end >= ctx->tile_cols * ctx->tile_rows)
        return AVERROR_INVALIDDATA;

    ctx->tg_start = tile_group->tg_start;
    ctx->tg_end = tile_group->tg_end;

    for (tile_num = tile_group->tg_start; tile_num <= tile_group->tg_end; tile_num++) {

        if (tile_num == tile_group->tg_end) {
            tile_size = bytestream2_get_bytes_left(&gb);
            tile_offset = bytestream2_tell(&gb);

            ctx->tile_group_info[tile_num].encrypted_bytes = ctx->aes_ctr ? tile_size & ~0xFU : tile_size;
            ctx->tile_group_info[tile_num].clear_bytes = ctx->aes_ctr ? tile_size & 0xFU : 0;
            ctx->tile_group_info[tile_num].data = tile_group->tile_data.data + tile_offset;

            return 0;
        }
        size_bytes = ctx->tile_size_bytes_minus1 + 1;
        if (bytestream2_get_bytes_left(&gb) < size_bytes)
            return AVERROR_INVALIDDATA;
        size = 0;
        for (int i = 0; i < size_bytes; i++)
            size |= bytestream2_get_byteu(&gb) << 8 * i;
        if (bytestream2_get_bytes_left(&gb) <= size)
            return AVERROR_INVALIDDATA;
        size++;

        tile_size = size;
        tile_offset = bytestream2_tell(&gb);

        ctx->tile_group_info[tile_num].encrypted_bytes = ctx->aes_ctr ? tile_size & ~0xFU : tile_size;
        ctx->tile_group_info[tile_num].clear_bytes = ctx->aes_ctr ? (tile_size & 0xFU) + size_bytes : size_bytes;
        ctx->tile_group_info[tile_num].data = tile_group->tile_data.data + tile_offset - size_bytes;

        bytestream2_skipu(&gb, size);
    }

    return 0;

}

static int defer_wb32(MOVMuxCencContext* ctx, AVIOContext *pb, unsigned int val) {

    if (ctx->write_info_size + 1 > ctx->write_info_alloc_size) {
        int ret = av_reallocp_array(&ctx->write_info, ctx->write_info_alloc_size * 2 + 1,
                            sizeof(*ctx->write_info));
        if (ret < 0) {
            ctx->write_info_alloc_size = 0;
            return ret;
        }

        ctx->write_info_alloc_size = ctx->write_info_alloc_size * 2 + 1;
    }
    ctx->write_info[ctx->write_info_size].type = 0;
    ctx->write_info[ctx->write_info_size].val = val;
    ctx->write_info_size++;

    return 0;
}

static int defer_write(MOVMuxCencContext* ctx, AVIOContext *pb, const uint8_t *data, size_t size, int type) {

    if (size == 0) {
        return 0;
    }

    if (ctx->write_info_size + 1 > ctx->write_info_alloc_size) {
        int ret = av_reallocp_array(&ctx->write_info, ctx->write_info_alloc_size * 2 + 1,
                            sizeof(*ctx->write_info));
        if (ret < 0) {
            ctx->write_info_alloc_size = 0;
            return ret;
        }

        ctx->write_info_alloc_size = ctx->write_info_alloc_size * 2 + 1;
    }

    ctx->write_info[ctx->write_info_size].type = type;
    ctx->write_info[ctx->write_info_size].write_info.data = data;
    ctx->write_info[ctx->write_info_size].write_info.size = size;
    ctx->write_info_size++;

    return 0;
}

static void write_pending(MOVMuxCencContext *ctx, AVIOContext *pb) {

    for (int k = 0; k < ctx->write_info_size; k++) {
        if (ctx->write_info[k].type == 0) {
            avio_wb32(pb, ctx->write_info[k].val);
        } else if (ctx->write_info[k].type == 1) {
            avio_write(pb, ctx->write_info[k].write_info.data, ctx->write_info[k].write_info.size);
        } else if (ctx->write_info[k].type == 2) {
            mov_cenc_write_encrypted(ctx, pb, ctx->write_info[k].write_info.data, ctx->write_info[k].write_info.size);
        } else if (ctx->write_info[k].type == 3) {
            mov_cbcs_write_encrypted(ctx, pb, ctx->write_info[k].write_info.data, ctx->write_info[k].write_info.size);
        }
    }
    ctx->write_info_size = 0;

}

static int mov_cenc_write_units(MOVMuxCencContext* ctx, AVIOContext *pb,
                                      AVPacket *avpkt)
{
    int ret = 0;
    const uint8_t* cur_pos = avpkt->data;
    int initial_header_size = 0;
    int slice_header_size;
    int unit_size;
    int offset = 0;
    int is_vcl = 1;
    int written = 0;
    int remaining_clear_bytes = 0;
    int needs_tail_handling = 0;

    CodedBitstreamFragment *td = &ctx->temporal_unit;
    if (av_packet_get_side_data(avpkt, AV_PKT_DATA_NEW_EXTRADATA, NULL)) {
        if (ctx->codec_id == AV_CODEC_ID_H264 || ctx->codec_id == AV_CODEC_ID_HEVC) {
            ctx->h2645_context->mp4 = 0;
            ctx->h2645_context->nal_length_size = 0;
        }
        ff_lavf_cbs_fragment_reset(td);
        ret = ff_lavf_cbs_read_packet_side_data(ctx->cbc, td, avpkt);
        if (ret) {
            return ret;
        }
    }
    ff_lavf_cbs_fragment_reset(td);
    ret = ff_lavf_cbs_read_packet(ctx->cbc, td, avpkt);
    if (ret) {
        return ret;
    }

    if (!td->nb_units) {
        av_log(ctx->log_ctx, AV_LOG_ERROR, "No bitstream unit detected in this packet\n");
        return AVERROR(EINVAL);
    }

    if (ctx->codec_id == AV_CODEC_ID_H264) {
        ctx->dp_attached_to = -1;
        initial_header_size = 1;
    } else if (ctx->codec_id == AV_CODEC_ID_HEVC){
        initial_header_size = 2;
    }

    if (ctx->h2645_context && td->nb_units != ctx->h2645_context->read_packet.nb_nals) {
        av_log(ctx->log_ctx, AV_LOG_ERROR, "Number of units must match the number of NALU in the packet. "
                "Please check the input is not layered HEVC which is not supported.\n");
        return AVERROR(EINVAL);
    }

    for (int i = 0; i < td->nb_units; i++) {
        CodedBitstreamUnit *unit = &td->units[i];
        unit_size = unit->data_size;
        if (ctx->codec_id == AV_CODEC_ID_AV1 || ctx->codec_id == AV_CODEC_ID_VP9) {
            cur_pos = unit->data;
        } else {
            if (ctx->filter_ps && ctx->codec_id == AV_CODEC_ID_HEVC) {
                switch (unit->type) {
                    case HEVC_NAL_PPS:
                    case HEVC_NAL_SPS:
                    case HEVC_NAL_VPS:
                        if (ctx->filter_ps) {
                            cur_pos += unit_size;
                            continue;
                        }
                        break;
                }
            }
            int nal_length_size = ctx->h2645_context->nal_length_size;
            H2645NAL nal = ctx->h2645_context->read_packet.nals[i];
            unit_size = nal.raw_size;
            cur_pos = nal.raw_data - nal_length_size;

            if (nal_length_size == 0) {
                while (unit_size > 0 && cur_pos[unit_size - 1] == 0) {
                    --unit_size;
                }
                ret = defer_wb32(ctx, pb, unit_size);
                if (ret)
                    return ret;
                ret = defer_write(ctx, pb, cur_pos, initial_header_size, 1);
                if (ret)
                    return ret;
                offset = 4 + initial_header_size;
                cur_pos += initial_header_size;
                written += offset;
            } else {
                needs_tail_handling = 1;
                ret = defer_write(ctx, pb, cur_pos, nal_length_size + initial_header_size, 1);
                if (ret)
                    return ret;
                offset = nal_length_size + initial_header_size;
                cur_pos += offset;
                written += offset;
            }
        }

        if (ctx->codec_id == AV_CODEC_ID_HEVC) {
            switch (unit->type) {
                case HEVC_NAL_TRAIL_N:
                case HEVC_NAL_TRAIL_R:
                case HEVC_NAL_TSA_N:
                case HEVC_NAL_TSA_R:
                case HEVC_NAL_STSA_N:
                case HEVC_NAL_STSA_R:
                case HEVC_NAL_RADL_N:
                case HEVC_NAL_RADL_R:
                case HEVC_NAL_RASL_N:
                case HEVC_NAL_RASL_R:
                case HEVC_NAL_BLA_W_LP:
                case HEVC_NAL_BLA_W_RADL:
                case HEVC_NAL_BLA_N_LP:
                case HEVC_NAL_IDR_W_RADL:
                case HEVC_NAL_IDR_N_LP:
                case HEVC_NAL_CRA_NUT: {
                    const H265RawSlice *slice = unit->content;
                    slice_header_size = unit->data_size - slice->data_size - initial_header_size + ((slice->data_bit_start + 7) >> 3);
                    is_vcl = 1;
                    break;
                }
                default:
                    is_vcl = 0;
                    break;
            }
        } else if (ctx->codec_id == AV_CODEC_ID_H264) {
            CodedBitstreamH264Context* h264 = ctx->cbc->priv_data;
            H2645Packet h2645_packet = ctx->h2645_context->read_packet;
            slice_header_size = 0;
            switch (unit->type) {
                case H264_NAL_DPA: {
                    GetBitContext gbc;
                    const H264RawSlice *slice = unit->content;
                    ret = init_get_bits(&gbc, slice->data, 8 * slice->data_size);
                    if (ret < 0)
                        return ret;
                    skip_bits(&gbc, slice->data_bit_start);
                    ctx->slice_id = get_ue_golomb_long(&gbc);
                    ctx->redundant_pic_cnt_present_flag = h264->pps[slice->header.pic_parameter_set_id]->redundant_pic_cnt_present_flag;
                    ctx->separate_colour_plane_flag =  h264->sps[h264->pps[slice->header.pic_parameter_set_id]->seq_parameter_set_id]->separate_colour_plane_flag;
                    slice_header_size = unit->data_size - slice->data_size - initial_header_size + ((get_bits_count(&gbc) + 7) >> 3);
                    ctx->dp_attached_to = i;
                    while (ctx->dp_attached_to + 1 < td->nb_units) {
                        const H2645NAL *nal = &h2645_packet.nals[ctx->dp_attached_to + 1];
                        if (nal->type != H264_NAL_DPB && nal->type != H264_NAL_DPC)
                            break;
                        ctx->dp_attached_to++;
                    }
                    is_vcl = 1;
                    break;
                }
                case H264_NAL_AUXILIARY_SLICE:
                case H264_NAL_IDR_SLICE:
                case H264_NAL_SLICE: {
                    const H264RawSlice *slice = unit->content;
                    slice_header_size = unit->data_size - slice->data_size - initial_header_size + ((slice->data_bit_start + 7) >> 3);
                    is_vcl = 1;
                    break;
                }
                case H264_NAL_DPB:
                case H264_NAL_DPC:{
                    if (i > ctx->dp_attached_to) {
                        av_log(ctx->log_ctx, AV_LOG_ERROR, "B/C partition does not match A partition\n");
                        return AVERROR_INVALIDDATA;
                    }
                    H2645NAL nal = h2645_packet.nals[i];
                    GetBitContext *gb = &nal.gb;
                    if (ctx->slice_id != get_ue_golomb_long(gb)) {
                        av_log(ctx->log_ctx, AV_LOG_ERROR, "B/C partition does not match A partition\n");
                        return AVERROR_INVALIDDATA;
                    }
                    if (ctx->separate_colour_plane_flag)
                        skip_bits(gb, 2);                  // colour_plane_id
                    if (ctx->redundant_pic_cnt_present_flag)
                        if (get_ue_golomb(gb) < 0) { //redundant_pic_cnt
                            return AVERROR_INVALIDDATA;
                        }
                    if (get_bits_left(gb) < 0) {
                        av_log(ctx->log_ctx, AV_LOG_ERROR, "Truncated slice data partition\n");
                        return AVERROR_INVALIDDATA;
                    }
                    slice_header_size = ((get_bits_count(gb) + 7) >> 3) - initial_header_size;
                    is_vcl = 1;
                    break;
                }
                default:
                    is_vcl = 0;
                    break;
            }
        } else if (ctx->codec_id == AV_CODEC_ID_AV1) {
            AV1RawOBU *obu = unit->content;
            AV1RawTileGroup *raw_tile_group;
            switch (unit->type) {
                case AV1_OBU_TILE_GROUP:
                case AV1_OBU_FRAME:
                    if (unit->type == AV1_OBU_FRAME) {
                        raw_tile_group = &obu->obu.frame.tile_group;
                        ctx->tile_cols = obu->obu.frame.header.tile_cols;
                        ctx->tile_rows = obu->obu.frame.header.tile_rows;
                        ctx->tile_size_bytes_minus1 = obu->obu.frame.header.tile_size_bytes_minus1;
                    } else {
                        raw_tile_group = &obu->obu.tile_group;
                    }
                    ret = get_tiles_info(ctx, raw_tile_group);
                    if (ret) {
                        return ret;
                    }
                    slice_header_size = unit->data_size - raw_tile_group->tile_data.data_size;
                    is_vcl = 1;
                    break;
                case AV1_OBU_FRAME_HEADER:
                    ctx->tile_cols = obu->obu.frame_header.tile_cols;
                    ctx->tile_rows = obu->obu.frame_header.tile_rows;
                    ctx->tile_size_bytes_minus1 = obu->obu.frame_header.tile_size_bytes_minus1;
                    av_fallthrough;
                case AV1_OBU_SEQUENCE_HEADER:
                case AV1_OBU_METADATA:
                    is_vcl = 0;
                    break;
                default:
                    cur_pos += unit_size;
                    continue;
            }
        } else if (ctx->codec_id == AV_CODEC_ID_VP9) {
            needs_tail_handling = 1;
            VP9RawFrame* vp9_frame = unit->content;
            slice_header_size = unit->data_size - vp9_frame->data_size + (vp9_frame->data_size & 0xFU);
            is_vcl = 1;
        }

        if (is_vcl) {
            switch (ctx->codec_id) {
                case AV_CODEC_ID_H264:
                case AV_CODEC_ID_HEVC: {
                    H2645NAL *nal = &ctx->h2645_context->read_packet.nals[i];
                    int rbsp_header_size = initial_header_size + slice_header_size;
                    /* Each position is the RBSP byte immediately before the escape. */
                    for (int j = 0; j < nal->skipped_bytes &&
                        nal->skipped_bytes_pos[j] < rbsp_header_size; j++)
                            slice_header_size++;
                    av_fallthrough;
                }
                case AV_CODEC_ID_VP9:
                    ret = defer_write(ctx, pb, cur_pos, slice_header_size, 1);
                    if (ret)
                        return ret;
                    cur_pos += slice_header_size;
                    written += slice_header_size;
                    ret = auxiliary_info_add_subsample(ctx, slice_header_size + offset + remaining_clear_bytes, unit_size - slice_header_size - initial_header_size);
                    if (ret)
                        return ret;
                    if (ctx->aes_ctr) {
                        ret = defer_write(ctx, pb, cur_pos, unit_size - slice_header_size - initial_header_size, 2);
                    } else {
                        ret = defer_write(ctx, pb, cur_pos, unit_size - slice_header_size - initial_header_size, 3);
                    }
                    if (ret)
                        return ret;
                    remaining_clear_bytes = 0;
                    cur_pos += unit_size - slice_header_size - initial_header_size;
                    written += unit_size - slice_header_size - initial_header_size;
                    break;
                case AV_CODEC_ID_AV1:
                    ret = defer_write(ctx, pb, cur_pos, slice_header_size, 1);
                    if (ret)
                        return ret;
                    written += slice_header_size;
                    remaining_clear_bytes += slice_header_size;
                    for (int j = ctx->tg_start; j <= ctx->tg_end; j++) {
                        int encrypted = ctx->tile_group_info[j].encrypted_bytes;
                        int clear_bytes = ctx->tile_group_info[j].clear_bytes;
                        cur_pos = ctx->tile_group_info[j].data;
                        ret = defer_write(ctx, pb, cur_pos, clear_bytes, 1);
                        if (ret)
                            return ret;
                        remaining_clear_bytes += clear_bytes;
                        cur_pos += clear_bytes;
                        written += clear_bytes;
                        if (encrypted) {
                            ret = auxiliary_info_add_subsample(ctx, remaining_clear_bytes, encrypted);
                            if (ret)
                                return ret;
                            if (ctx->aes_ctr) {
                                ret = defer_write(ctx, pb, cur_pos, encrypted, 2);
                            } else {
                                ret = defer_write(ctx, pb, cur_pos, encrypted, 3);
                            }
                            if (ret)
                                return ret;
                            written += encrypted;
                            remaining_clear_bytes = 0;
                        }
                    }
                    break;
            }

        } else {
            ret = defer_write(ctx, pb, cur_pos, unit_size - initial_header_size, 1);
            if (ret)
                return ret;
            cur_pos += unit_size - initial_header_size;
            remaining_clear_bytes += unit_size - initial_header_size + offset;
            written += unit_size - initial_header_size;
        }
    }

    if (needs_tail_handling && (td->data_size - (cur_pos - td->data) > 0)) {

        if (ctx->h2645_context) {
            int i = 0;
            int nal_size = get_nalsize(ctx->h2645_context->nal_length_size, cur_pos,
                              td->data_size - (cur_pos - td->data), &i, ctx->log_ctx);
            if (nal_size < 0) {
                return nal_size;
            }
            if (nal_size < initial_header_size || nal_size != (td->data_size - (cur_pos - td->data)) - i) {
                return AVERROR_INVALIDDATA;
            }
        }

        ret = auxiliary_info_add_subsample(ctx, remaining_clear_bytes + td->data_size - (cur_pos - td->data), 0);
        if (ret) {
            return ret;
        }
        ret = defer_write(ctx, pb, cur_pos, td->data_size - (cur_pos - td->data), 1);
        if (ret) {
            return ret;
        }
        written += td->data_size - (cur_pos - td->data);
        remaining_clear_bytes = 0;
    }

    if (remaining_clear_bytes) {
        ret = auxiliary_info_add_subsample(ctx, remaining_clear_bytes, 0);
        if (ret)
            return ret;
        remaining_clear_bytes = 0;
    }

    return written;
}

int ff_mov_cenc_avc_parse_nal_units(MOVMuxCencContext* ctx, AVIOContext *pb,
                                 AVPacket *avpkt, int filter_ps)
{
    const uint8_t *p = avpkt->data;
    int size = avpkt->size;
    const uint8_t *end = p + size;
    const uint8_t *nal_start, *nal_end;
    int ret;

    ret = mov_cenc_start_packet(ctx);
    if (ret) {
        goto fail;
    }

    ctx->filter_ps = filter_ps;
    if (ctx->spec_version >= MOV_ENC_CENC_VERSION_3) {
        size = mov_cenc_write_units(ctx, pb, avpkt);
        if (size < 0) {
            auxiliary_info_reset(ctx);
            return size;
        }
    } else {
        size = 0;
        nal_start = ff_nal_find_startcode(p, end);
        for (;;) {
            while (nal_start < end && !*(nal_start++));
            if (nal_start == end)
                break;

            nal_end = ff_nal_find_startcode(nal_start, end);

            ret = defer_wb32(ctx, pb, nal_end - nal_start);
            if (ret)
                goto fail;
            ret = defer_write(ctx, pb, nal_start, 1, 1);
            if (ret)
                goto fail;
            if (ctx->aes_ctr) {
                ret = defer_write(ctx, pb, nal_start + 1, nal_end - nal_start - 1, 2);
                if (ret)
                    goto fail;
                ret = auxiliary_info_add_subsample(ctx, 5, nal_end - nal_start - 1);
                if (ret)
                    goto fail;
            }

            size += 4 + nal_end - nal_start;
            nal_start = nal_end;
        }
    }

    write_pending(ctx, pb);
    mov_cenc_end_packet(ctx);

fail:
    if (ret) {
        auxiliary_info_reset(ctx);
        return ret;
    }

    return size;
}

int ff_mov_cenc_write_units(MOVMuxCencContext* ctx,
    int nal_length_size, AVIOContext *pb, AVPacket *avpkt)
{
    int nalsize;
    int ret;
    int j;
    const uint8_t *buf_in = avpkt->data;
    int size = avpkt->size;

    ret = mov_cenc_start_packet(ctx);
    if (ret) {
        goto fail;
    }

    ctx->filter_ps = 0;
    if (ctx->spec_version >= MOV_ENC_CENC_VERSION_3) {
        size = mov_cenc_write_units(ctx, pb, avpkt);
        if (size <= 0) {
            auxiliary_info_reset(ctx);
            return size;
        }
    } else {
        while (size > 0) {
            /* parse the nal size */
            if (size < nal_length_size + 1) {
                av_log(ctx->log_ctx, AV_LOG_ERROR, "CENC-AVC: remaining size %d smaller than nal length+type %d\n",
                    size, nal_length_size + 1);
                ret = AVERROR_INVALIDDATA;
                goto fail;
            }

            ret = defer_write(ctx, pb, buf_in, nal_length_size + 1, 1);
            if (ret)
                goto fail;

            nalsize = 0;
            for (j = 0; j < nal_length_size; j++) {
                nalsize = (nalsize << 8) | *buf_in++;
            }
            size -= nal_length_size;

            /* encrypt the nal body */
            if (nalsize <= 0 || nalsize > size) {
                av_log(ctx->log_ctx, AV_LOG_ERROR, "CENC-AVC: nal size %d remaining %d\n", nalsize, size);
                ret = AVERROR_INVALIDDATA;
                goto fail;
            }

            if (ctx->aes_ctr) {
                ret = defer_write(ctx, pb, buf_in + 1, nalsize - 1, 2);
                if (ret)
                    goto fail;
                ret = auxiliary_info_add_subsample(ctx, nal_length_size + 1, nalsize - 1);
                if (ret)
                    goto fail;
            }
            buf_in += nalsize;
            size -= nalsize;
        }
    }

    write_pending(ctx, pb);
    mov_cenc_end_packet(ctx);

fail:
    if (ret) {
        auxiliary_info_reset(ctx);
        return ret;
    }

    return size;
}

/* TODO: reuse this function from movenc.c */
static int64_t update_size(AVIOContext *pb, int64_t pos)
{
    int64_t curpos = avio_tell(pb);
    avio_seek(pb, pos, SEEK_SET);
    avio_wb32(pb, curpos - pos); /* rewrite size */
    avio_seek(pb, curpos, SEEK_SET);

    return curpos - pos;
}

static int mov_cenc_write_senc_tag(MOVMuxCencContext* ctx, AVIOContext *pb,
                                   int64_t* auxiliary_info_offset, int use_total_info)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "senc");
    avio_wb32(pb, ctx->use_subsamples ? 0x02 : 0); /* version & flags */
    avio_wb32(pb, use_total_info ? ctx->total_auxiliary_info_entries : ctx->auxiliary_info_entries); /* entry count */
    *auxiliary_info_offset = avio_tell(pb);
    if (use_total_info) {
        avio_write(pb, ctx->total_auxiliary_info, ctx->total_auxiliary_info_size);
    } else {
        avio_write(pb, ctx->auxiliary_info, ctx->auxiliary_info_size);
    }
    return update_size(pb, pos);
}

static int mov_cenc_write_saio_tag(AVIOContext *pb, int64_t auxiliary_info_offset)
{
    int64_t pos = avio_tell(pb);
    uint8_t version;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "saio");
    version = auxiliary_info_offset > 0xffffffff ? 1 : 0;
    avio_w8(pb, version);
    avio_wb24(pb, 0); /* flags */
    avio_wb32(pb, 1); /* entry count */
    if (version) {
        avio_wb64(pb, auxiliary_info_offset);
    } else {
        avio_wb32(pb, auxiliary_info_offset);
    }
    return update_size(pb, pos);
}

static void mov_write_uint(AVIOContext *pb, uint32_t value, int width)
{
    uint8_t buf[4];
    AV_WB32(buf, value);
    avio_write(pb, buf + sizeof(buf) - width, width);
}

static int mov_cenc_write_saiz_tag(MOVMuxCencContext* ctx, AVIOContext *pb, int use_total_info)
{
    int64_t pos = avio_tell(pb);
    uint32_t count = use_total_info ? ctx->total_auxiliary_info_entries : ctx->auxiliary_info_entries;
    int version = 0;
    if (ctx->use_saiz_versions) {
        uint32_t *sizes = use_total_info ? ctx->total_auxiliary_info_sizes : ctx->auxiliary_info_sizes;
        uint32_t max_size = 0;
        for (uint32_t i = 0; ctx->use_subsamples && i < count; i++)
            max_size = FFMAX(max_size, sizes[i]);
        /* Versions 1 and 2 (ISO/IEC 14496-12:2026) store larger sizes. */
        version = max_size > UINT16_MAX ? 2 : max_size > UINT8_MAX;
    }
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "saiz");
    avio_w8(pb, version); /* version */
    avio_wb24(pb, 0);/* flags */
    mov_write_uint(pb, ctx->use_subsamples ? 0 : ctx->iv_size, 1 << version);    /* default size*/
    avio_wb32(pb, count); /* entry count */
    if (ctx->use_subsamples) {
        if (!ctx->use_saiz_versions) {
            const uint8_t *sizes = use_total_info ? ctx->total_auxiliary_info_sizes : ctx->auxiliary_info_sizes;
            avio_write(pb, sizes, count);
        } else {
            const uint32_t *sizes = use_total_info ? ctx->total_auxiliary_info_sizes : ctx->auxiliary_info_sizes;
            for (uint32_t i = 0; ctx->use_subsamples && i < count; i++)
                mov_write_uint(pb, sizes[i], 1 << version);
        }
    }
    return update_size(pb, pos);
}

void ff_mov_cenc_write_stbl_atoms(MOVMuxCencContext* ctx, AVIOContext *pb,
                                  int64_t offset_adjustment, int use_total_info)
{
    int64_t auxiliary_info_offset;

    mov_cenc_write_senc_tag(ctx, pb, &auxiliary_info_offset, use_total_info);
    mov_cenc_write_saio_tag(pb, auxiliary_info_offset + offset_adjustment);
    mov_cenc_write_saiz_tag(ctx, pb, use_total_info);
}

static int mov_cenc_write_schi_tag(MOVTrack* track, AVIOContext *pb, uint8_t* kid, char iv_size)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0);     /* size */
    ffio_wfourcc(pb, "schi");

    if (track->cenc.constant_iv) {
        avio_wb32(pb, 49);    /* size */
    } else {
        avio_wb32(pb, 32);    /* size */
    }
    ffio_wfourcc(pb, "tenc");
    if (track->cenc.aes_ctr) {
        avio_wb32(pb, 0);     /* version & flags */
        avio_wb24(pb, 1);     /* is encrypted */
        avio_w8(pb, AES_CTR_IV_SIZE); /* iv size */
    } else if (track->cenc.aes_cbc) {
        avio_wl32(pb, 1);     /* version & flags */
        if (track->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            avio_wb24(pb, 0x001901);     /* 1:9 crypt/clear pattern & is encrypted */
        } else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO) {
            avio_wb24(pb, 0x001001);     /* 1:0 crypt/clear pattern & is encrypted */
        }
        if (track->cenc.constant_iv) {
            avio_w8(pb, 0);
        } else {
            avio_w8(pb, CBCS_IV_SIZE); /* iv size */
        }

    }
    avio_write(pb, kid, CENC_KID_SIZE);

    if (track->cenc.constant_iv) {
        avio_w8(pb, CBCS_IV_SIZE); /* constant iv size */
        avio_write(pb, track->cenc.iv, CBCS_IV_SIZE);
    }

    return update_size(pb, pos);
}

int ff_mov_cenc_write_sinf_tag(MOVTrack* track, AVIOContext *pb, uint8_t* kid)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "sinf");

    /* frma */
    avio_wb32(pb, 12);    /* size */
    ffio_wfourcc(pb, "frma");
    avio_wl32(pb, track->tag);

    /* schm */
    avio_wb32(pb, 20);    /* size */
    ffio_wfourcc(pb, "schm");
    avio_wb32(pb, 0); /* version & flags */
    if (track->cenc.aes_ctr) {
        ffio_wfourcc(pb, "cenc");    /* scheme type*/
        avio_wb32(pb, 0x10000); /* scheme version */
        /* schi */
        mov_cenc_write_schi_tag(track, pb, kid, AES_CTR_IV_SIZE);
    } else if (track->cenc.aes_cbc) {
        ffio_wfourcc(pb, "cbcs");    /* scheme type*/
        avio_wb32(pb, 0x10000); /* scheme version */
        /* schi */
        mov_cenc_write_schi_tag(track, pb, kid, CBCS_IV_SIZE);
    }

    return update_size(pb, pos);
}

static const CodedBitstreamUnitType hevc_decompose_unit_types[] = {
    HEVC_NAL_PPS,
    HEVC_NAL_VPS,
    HEVC_NAL_SPS,
    HEVC_NAL_TRAIL_N,
    HEVC_NAL_TRAIL_R,
    HEVC_NAL_TSA_N,
    HEVC_NAL_TSA_R,
    HEVC_NAL_STSA_N,
    HEVC_NAL_STSA_R,
    HEVC_NAL_RADL_N,
    HEVC_NAL_RADL_R,
    HEVC_NAL_RASL_N,
    HEVC_NAL_RASL_R,
    HEVC_NAL_BLA_W_LP,
    HEVC_NAL_BLA_W_RADL,
    HEVC_NAL_BLA_N_LP,
    HEVC_NAL_IDR_W_RADL,
    HEVC_NAL_IDR_N_LP,
    HEVC_NAL_CRA_NUT,
};

static const CodedBitstreamUnitType av1_decompose_unit_types[] = {
    AV1_OBU_TEMPORAL_DELIMITER,
    AV1_OBU_SEQUENCE_HEADER,
    AV1_OBU_METADATA,
    AV1_OBU_FRAME_HEADER,
    AV1_OBU_TILE_GROUP,
    AV1_OBU_FRAME,
};

int ff_mov_cenc_init(MOVMuxCencContext* ctx, char* encryption_scheme,
                     uint8_t* encryption_key, uint8_t* encryption_iv, int use_subsamples,
                     enum AVCodecID codec_id, int bitexact, int total_info_needed, void *log_ctx)
{
    int ret;
    ctx->log_ctx = log_ctx;

    if (strcmp(encryption_scheme, "cenc-aes-ctr") == 0) {
        ctx->aes_ctr = av_aes_ctr_alloc();
        if (!ctx->aes_ctr) {
            return AVERROR(ENOMEM);
        }

        ret = av_aes_ctr_init(ctx->aes_ctr, encryption_key);
        if (ret != 0) {
            return ret;
        }

        if (!bitexact) {
            av_aes_ctr_set_random_iv(ctx->aes_ctr);
        }
        ctx->iv = av_aes_ctr_get_iv(ctx->aes_ctr);
        ctx->iv_size = AES_CTR_IV_SIZE;
        ctx->use_subsamples = use_subsamples;

    } else if (strcmp(encryption_scheme, "cenc-aes-cbc") == 0) {

        ctx->aes_cbc = av_aes_alloc();
        if (!ctx->aes_cbc) {
            return AVERROR(ENOMEM);
        }

        ret = av_aes_init(ctx->aes_cbc, encryption_key, 128, 0);
        if (ret != 0) {
            return ret;
        }

        ctx->iv_size = CBCS_IV_SIZE;
        ctx->use_subsamples = 1;
        ctx->constant_iv = 1;

        if (encryption_iv) {
            memcpy(ctx->iv_cbc, encryption_iv, ctx->iv_size);
            ctx->iv = ctx->iv_cbc;
        } else if (!bitexact) {
            ret = av_random_bytes(ctx->iv_cbc, ctx->iv_size);
            ctx->iv = ctx->iv_cbc;
            if (ret) {
                av_log(log_ctx, AV_LOG_ERROR, "Unable to generate strong random IV\n");
                return ret;
            }
        } else {
            memset(ctx->iv_cbc, 0, ctx->iv_size);
            ctx->iv = ctx->iv_cbc;
        }
    }

    ctx->total_info_needed = total_info_needed;
    ctx->codec_id = codec_id;
    if (ctx->spec_version >= MOV_ENC_CENC_VERSION_3 && (codec_id == AV_CODEC_ID_H264 || codec_id == AV_CODEC_ID_HEVC || codec_id == AV_CODEC_ID_AV1 || codec_id == AV_CODEC_ID_VP9)) {
        ret = ff_lavf_cbs_init(&ctx->cbc, codec_id, log_ctx);
        if (ret < 0)
            return ret;
        if (codec_id == AV_CODEC_ID_AV1) {
            ctx->cbc->decompose_unit_types    = av1_decompose_unit_types;
            ctx->cbc->nb_decompose_unit_types = FF_ARRAY_ELEMS(av1_decompose_unit_types);
        }else if (codec_id == AV_CODEC_ID_HEVC) {
            ctx->cbc->decompose_unit_types    = hevc_decompose_unit_types;
            ctx->cbc->nb_decompose_unit_types = FF_ARRAY_ELEMS(hevc_decompose_unit_types);
        }
    }

    return 0;
}

void ff_mov_cenc_flush(MOVMuxCencContext* ctx)
{
    ctx->auxiliary_info_entries = 0;
    ctx->auxiliary_info_size    = 0;
}

void ff_mov_cenc_free(MOVMuxCencContext* ctx)
{
    if (ctx->aes_ctr) {
        av_aes_ctr_free(ctx->aes_ctr);
    }
    av_freep(&ctx->auxiliary_info);
    av_freep(&ctx->auxiliary_info_sizes);
    av_freep(&ctx->total_auxiliary_info);
    av_freep(&ctx->total_auxiliary_info_sizes);
    av_freep(&ctx->write_info);
    av_freep(&ctx->tile_group_info);
    ff_lavf_cbs_fragment_free(&ctx->temporal_unit);
    ff_lavf_cbs_close(&ctx->cbc);
    if (ctx->aes_cbc) {
        av_freep(&ctx->aes_cbc);
    }
}
