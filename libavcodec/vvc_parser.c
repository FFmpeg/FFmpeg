/*
 * H.266 / VVC parser
 *
 * Copyright (C) 2021 Nuo Mi <nuomi2021@gmail.com>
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

#include "libavutil/mem.h"
#include "cbs.h"
#include "cbs_h266.h"
#include "parser.h"
#include "parser_internal.h"

#define START_CODE 0x000001 ///< start_code_prefix_one_3bytes
#define IS_IDR(nut)   (nut == VVC_IDR_W_RADL || nut == VVC_IDR_N_LP)
#define IS_H266_SLICE(nut) (nut <= VVC_RASL_NUT || (nut >= VVC_IDR_W_RADL && nut <= VVC_GDR_NUT))

typedef struct PuInfo {
    const H266RawAUD *aud;
    const H266RawPPS *pps;
    const H266RawSPS *sps;
    const H266RawPictureHeader *ph;
    const H266RawSlice *slice;
    int pic_type;
} PuInfo;

typedef struct PuTiming {
    int64_t pts, dts, pos, offset;
} PuTiming;

typedef struct VVCParserContext {
    ParseContext pc;
    CodedBitstreamContext *cbc;

    CodedBitstreamFragment picture_unit;
    PuInfo pending;         ///< first PU of the next AU, backed by picture_unit
    int pending_nut;
    PuTiming pu_timing, next_timing;

    AVPacket au;
    AVPacket last_au;

    H266AUContext au_detector;

    int prefix_start;       ///< candidate PU boundary in the combine buffer
    int pu_vcl_found;
    int parsed_extradata;

    int recovered, picture_recovered;
    /* Whether the parser started at a CRA picture, whose RASL pictures a
     * decoder does not output. */
    int skip_rasl;
    int recovery_poc;
} VVCParserContext;

static const enum AVPixelFormat pix_fmts_8bit[] = {
    AV_PIX_FMT_GRAY8, AV_PIX_FMT_YUV420P,
    AV_PIX_FMT_YUV422P, AV_PIX_FMT_YUV444P
};

static const enum AVPixelFormat pix_fmts_10bit[] = {
    AV_PIX_FMT_GRAY10, AV_PIX_FMT_YUV420P10,
    AV_PIX_FMT_YUV422P10, AV_PIX_FMT_YUV444P10
};

static const enum AVPixelFormat pix_fmts_12bit[] = {
    AV_PIX_FMT_GRAY12, AV_PIX_FMT_YUV420P12,
    AV_PIX_FMT_YUV422P12, AV_PIX_FMT_YUV444P12
};

static const enum AVPixelFormat pix_fmts_14bit[] = {
    AV_PIX_FMT_GRAY14, AV_PIX_FMT_YUV420P14,
    AV_PIX_FMT_YUV422P14, AV_PIX_FMT_YUV444P14
};

static const enum AVPixelFormat pix_fmts_16bit[] = {
    AV_PIX_FMT_GRAY16, AV_PIX_FMT_YUV420P16,
    AV_PIX_FMT_YUV422P16, AV_PIX_FMT_YUV444P16
};

static int get_format(const H266RawSPS *sps)
{
    switch (sps->sps_bitdepth_minus8) {
    case 0:
        return pix_fmts_8bit[sps->sps_chroma_format_idc];
    case 2:
        return pix_fmts_10bit[sps->sps_chroma_format_idc];
    case 4:
        return pix_fmts_12bit[sps->sps_chroma_format_idc];
    case 6:
        return pix_fmts_14bit[sps->sps_chroma_format_idc];
    case 8:
        return pix_fmts_16bit[sps->sps_chroma_format_idc];
    }
    return AV_PIX_FMT_NONE;
}

// A lookahead PU can outlive its entry in the parser timestamp ring.
static void save_pu_timing(AVCodecParserContext *s, int offset)
{
    VVCParserContext *ctx    = s->priv_data;
    AVCodecParserContext tmp = *s;

    tmp.frame_offset      = s->next_frame_offset;
    tmp.next_frame_offset = s->cur_offset + offset;
    ff_fetch_timestamp(&tmp, offset, 0, 0);
    ctx->next_timing = (PuTiming) { tmp.pts, tmp.dts, tmp.pos, tmp.offset };
}

/**
 * Find the end of the current frame in the bitstream.
 * @return the position of the first byte of the next frame, or END_NOT_FOUND
 */
static int find_frame_end(AVCodecParserContext *s, const uint8_t *buf,
                          int buf_size)
{
    VVCParserContext *ctx = s->priv_data;
    ParseContext *pc = &ctx->pc;
    const int buffered = pc->index + pc->overread;

    for (int i = 0; i < buf_size; i++) {
        int nut, code_len, start;
        int next_pu = 0;

        pc->state64 = (pc->state64 << 8) | buf[i];

        if (((pc->state64 >> 3 * 8) & 0xFFFFFF) != START_CODE)
            continue;

        code_len = ((pc->state64 >> 3 * 8) & 0xFFFFFFFF) == 0x01 ? 4 : 3;
        start    = i - (code_len + 2);
        nut      = (pc->state64 >> (8 + 3)) & 0x1F;

        // 7.4.2.4.4: keep an ambiguous prefix NAL until the next VCL or PH.
        if (nut == VVC_PREFIX_SEI_NUT || nut == VVC_RSV_NVCL_26 ||
            nut == VVC_UNSPEC_28 || nut == VVC_UNSPEC_29) {
            if (ctx->pu_vcl_found && ctx->prefix_start < 0) {
                ctx->prefix_start = buffered + start;
                if (i >= 3)
                    save_pu_timing(s, start);
            }
        } else if ((nut >= VVC_OPI_NUT && nut <= VVC_PREFIX_APS_NUT) ||
                   nut == VVC_AUD_NUT) {
            next_pu = nut == VVC_PREFIX_APS_NUT ? ctx->pu_vcl_found : pc->frame_start_found;
        } else if (nut == VVC_PH_NUT || IS_H266_SLICE(nut)) {
            const int first = nut == VVC_PH_NUT || (buf[i] >> 7);

            if (first && pc->frame_start_found) {
                next_pu = 1;
            } else {
                pc->frame_start_found |= first;
                if (IS_H266_SLICE(nut)) {
                    ctx->pu_vcl_found = 1;
                    ctx->prefix_start = -1;
                }
            }
        }

        if (next_pu) {
            const int next = ctx->prefix_start >= 0 ? ctx->prefix_start - buffered : start;

            if (ctx->prefix_start < 0 && start < 0 && i >= 3)
                save_pu_timing(s, start);

            pc->frame_start_found = 0;
            ctx->pu_vcl_found     = 0;
            ctx->prefix_start     = -1;

            return next;
        }
    }

    // For a split NAL header, save the timing as soon as the start code
    // is complete. Even its four bytes may come from separate packets.
    if (ctx->pu_vcl_found && ctx->prefix_start < 0) {
        for (int i = 0; i < FFMIN(buf_size, 3); i++) {
            const uint32_t state = pc->state64 >> (8 * i);
            if ((state & 0xFFFFFF) == START_CODE)
                save_pu_timing(s, buf_size - i - (state == START_CODE ? 4 : 3));
        }
    }

    return END_NOT_FOUND;
}

static int get_pict_type(const CodedBitstreamFragment *pu, int layer_id)
{
    int has_p = 0;
    for (int i = 0; i < pu->nb_units; i++) {
        CodedBitstreamUnit *unit = &pu->units[i];
        if (IS_H266_SLICE(unit->type)) {
            const H266RawSlice *slice = unit->content;
            uint8_t type = slice->header.sh_slice_type;
            if (slice->header.nal_unit_header.nuh_layer_id != layer_id)
                break;
            if (type == VVC_SLICE_TYPE_B) {
                return AV_PICTURE_TYPE_B;
            }
            if (type == VVC_SLICE_TYPE_P) {
                has_p = 1;
            }
        }
    }
    return has_p ? AV_PICTURE_TYPE_P : AV_PICTURE_TYPE_I;
}

static void set_parser_ctx(AVCodecParserContext *s, AVCodecContext *avctx,
                           const PuInfo *pu, int nut)
{
    static const uint8_t h266_sub_width_c[] = {
        1, 2, 2, 1
    };
    static const uint8_t h266_sub_height_c[] = {
        1, 2, 1, 1
    };
    const H266RawSPS *sps = pu->sps;
    const H266RawPPS *pps = pu->pps;

    s->pict_type = pu->pic_type;
    s->format = get_format(sps);
    s->picture_structure = AV_PICTURE_STRUCTURE_FRAME;

    s->key_frame = nut == VVC_IDR_W_RADL ||
                   nut == VVC_IDR_N_LP ||
                   nut == VVC_CRA_NUT ||
                   nut == VVC_GDR_NUT;
    if (s->key_frame && pu->slice->vps && pu->slice->vps->vps_max_layers_minus1)
        s->key_frame = pu->aud && pu->aud->aud_irap_or_gdr_flag;

    s->coded_width  = pps->pps_pic_width_in_luma_samples;
    s->coded_height = pps->pps_pic_height_in_luma_samples;
    s->width = pps->pps_pic_width_in_luma_samples -
        (pps->pps_conf_win_left_offset + pps->pps_conf_win_right_offset) *
        h266_sub_width_c[sps->sps_chroma_format_idc];
    s->height = pps->pps_pic_height_in_luma_samples -
        (pps->pps_conf_win_top_offset + pps->pps_conf_win_bottom_offset) *
        h266_sub_height_c[sps->sps_chroma_format_idc];

    avctx->profile = sps->profile_tier_level.general_profile_idc;
    avctx->level = sps->profile_tier_level.general_level_idc;

    avctx->colorspace = (enum AVColorSpace) sps->vui.vui_matrix_coeffs;
    avctx->color_primaries = (enum AVColorPrimaries) sps->vui.vui_colour_primaries;
    avctx->color_trc = (enum AVColorTransferCharacteristic) sps->vui.vui_transfer_characteristics;
    avctx->color_range =
        sps->vui.vui_full_range_flag ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;

    if (sps->sps_ptl_dpb_hrd_params_present_flag &&
        sps->sps_timing_hrd_params_present_flag) {
        uint32_t num = sps->sps_general_timing_hrd_parameters.num_units_in_tick;
        uint32_t den = sps->sps_general_timing_hrd_parameters.time_scale;

        if (num != 0 && den != 0)
            av_reduce(&avctx->framerate.den, &avctx->framerate.num,
                      num, den, 1 << 30);
    }
}

static void handle_eos(H266AUContext *au, const H2645Packet *pkt)
{
    for (int i = pkt->nb_nals - 1; i >= 0; i--) {
        const H2645NAL *n = &pkt->nals[i];
        if (n->type == VVC_EOB_NUT) {
            au->poc_tid0_valid = 0;
            break;
        }
        if (n->type != VVC_EOS_NUT)
            break;
        au->poc_tid0_valid &= ~(UINT64_C(1) << n->nuh_layer_id);
    }
}

static int get_pu_info(PuInfo *info, const CodedBitstreamFragment *pu, void *logctx)
{
    const H266RawNALUnitHeader *nal;
    int ret;

    memset(info, 0, sizeof(*info));
    for (int i = 0; i < pu->nb_units; i++) {
        nal = pu->units[i].content;
        if (!nal)
            continue;
        if ( nal->nal_unit_type == VVC_PH_NUT ) {
            const H266RawPH *ph = pu->units[i].content;
            info->ph = &ph->ph_picture_header;
        } else if (IS_H266_SLICE(nal->nal_unit_type)) {
            info->slice = pu->units[i].content;
            if (info->slice->header.sh_picture_header_in_slice_header_flag)
                info->ph = &info->slice->header.sh_picture_header;
            if (!info->ph) {
                av_log(logctx, AV_LOG_ERROR,
                       "can't find picture header in picture unit.\n");
                ret = AVERROR_INVALIDDATA;
                goto error;
            }
            break;
        }
    }
    if (!info->slice) {
        av_log(logctx, AV_LOG_ERROR, "can't find slice in picture unit.\n");
        ret = AVERROR_INVALIDDATA;
        goto error;
    }
    info->aud      = pu->units[0].type == VVC_AUD_NUT ? pu->units[0].content : NULL;
    info->pps      = info->slice->pps;
    info->sps      = info->slice->sps;
    info->pic_type = get_pict_type(pu, info->slice->header.nal_unit_header.nuh_layer_id);

    return 0;
error:
    memset(info, 0, sizeof(*info));
    return ret;
}

/**
 * Track recovery as the decoder does: from the first picture on when it is
 * an IDR or CRA picture, or from the first picture whose POC reaches the
 * recovery point when it is a GDR picture.
 */
static void update_recovery(VVCParserContext *ctx, const PuInfo *info, int nut, int poc)
{
    if (IS_IDR(nut) || nut == VVC_CRA_NUT) {
        ctx->skip_rasl = nut == VVC_CRA_NUT && ctx->recovered < 0;
        ctx->recovered = 1;
    } else if (nut == VVC_GDR_NUT && ctx->recovered < 0) {
        uint32_t cnt = info->ph->ph_recovery_poc_cnt;

        ctx->recovery_poc = av_sat_add32(poc, FFMIN(cnt, INT_MAX));
        ctx->recovered    = 0;
    }
    if (!ctx->recovered && poc >= ctx->recovery_poc)
        ctx->recovered = 1;
    ctx->picture_recovered = ctx->skip_rasl && nut == VVC_RASL_NUT ?
                             0 : ctx->recovered;
}

static int append_au(AVPacket *pkt, const uint8_t *buf, int buf_size)
{
    int offset = pkt->size;
    int ret;
    if ((ret = av_grow_packet(pkt, buf_size)) < 0)
        goto end;
    memcpy(pkt->data + offset, buf, buf_size);
end:
    return ret;
}

/**
 * Parse NAL units of found picture and decode some basic information.
 *
 * @param s parser context.
 * @param avctx codec context.
 * @param buf buffer with field/frame data.
 * @param buf_size size of the buffer.
 * @return < 0 for error, == 0 for a complete au, > 0 is not a completed au.
 */
static int parse_nal_units(AVCodecParserContext *s, const uint8_t *buf,
                           int buf_size, AVCodecContext *avctx)
{
    VVCParserContext *ctx = s->priv_data;
    const CodedBitstreamH266Context *h266 = ctx->cbc->priv_data;

    CodedBitstreamFragment *pu = &ctx->picture_unit;
    const H266RawVPS *vps;
    int nut, start, ret;
    PuInfo info;

    if (!buf_size) {
        if (ctx->au.size) {
            av_packet_move_ref(&ctx->last_au, &ctx->au);
            return 0;
        }
        return 1;
    }

    if ((ret = ff_cbs_read(ctx->cbc, pu, NULL, buf, buf_size)) < 0) {
        av_log(avctx, AV_LOG_ERROR, "Failed to parse picture unit.\n");
        goto end;
    }
    if ((ret = get_pu_info(&info, pu, avctx)) < 0)
        goto end;

    vps   = info.slice->vps;
    nut   = ff_vvc_get_picture_nal_unit_type(ctx->cbc, info.slice, 0, h266->common.read_packet.nb_nals);
    start = ff_vvc_is_au_start(&ctx->au_detector, info.slice, nut,
                                !!info.aud, IS_IDR(nut));
    handle_eos(&ctx->au_detector, &h266->common.read_packet);

    if (start && ctx->au.size)
        av_packet_move_ref(&ctx->last_au, &ctx->au);

    ret = append_au(&ctx->au, buf, buf_size);
    if (ret < 0)
        goto end;

    if (ctx->last_au.size) {
        // Keep the parser metadata of the AU being returned.
        ctx->pending     = info;
        ctx->pending_nut = nut;
        return 0;
    }

    if (start || (s->flags & PARSER_FLAG_COMPLETE_FRAMES)) {
        update_recovery(ctx, &info, nut, ctx->au_detector.poc);
        set_parser_ctx(s, avctx, &info, nut);
    }

    if ((s->flags & PARSER_FLAG_COMPLETE_FRAMES) || !vps ||
        ctx->au_detector.last_layer == vps->vps_layer_id[vps->vps_max_layers_minus1])
        av_packet_move_ref(&ctx->last_au, &ctx->au);
    else
        ret = 1;
end:
    ff_cbs_fragment_reset(pu);
    return ret;
}

/**
 * Combine PU to AU
 *
 * @param s parser context.
 * @param avctx codec context.
 * @param buf buffer to a PU.
 * @param buf_size size of the buffer.
 * @return < 0 for error, == 0 a complete au, > 0 not a completed au.
 */
static int combine_au(AVCodecParserContext *s, AVCodecContext *avctx,
                      const uint8_t **buf, int *buf_size)
{
    VVCParserContext *ctx = s->priv_data;
    int ret;

    ctx->cbc->log_ctx = avctx;

    av_packet_unref(&ctx->last_au);
    ret = parse_nal_units(s, *buf, *buf_size, avctx);
    if (ret == 0) {
        if (ctx->last_au.size) {
            *buf = ctx->last_au.data;
            *buf_size = ctx->last_au.size;
        } else {
            ret = 1; //no output
        }
    }
    ctx->cbc->log_ctx = NULL;
    return ret;
}

static int vvc_parser_parse(AVCodecParserContext *s, AVCodecContext *avctx,
                            const uint8_t **poutbuf, int *poutbuf_size,
                            const uint8_t *buf, int buf_size)
{
    int next, ret;
    VVCParserContext *ctx = s->priv_data;
    ParseContext *pc = &ctx->pc;
    CodedBitstreamFragment *pu = &ctx->picture_unit;
    const int flush            = !buf_size;

    *poutbuf = NULL;
    *poutbuf_size = 0;

    if (ctx->pending.slice || (!ctx->au.size && pc->overread)) {
        const PuTiming *ts = ctx->pending.slice ? &ctx->pu_timing : &ctx->next_timing;
        s->pts    = ts->pts;
        s->dts    = ts->dts;
        s->pos    = ts->pos;
        s->offset = ts->offset;
    }

    if (ctx->pending.slice) {
        // The previous call consumed the first PU of this AU.
        s->next_frame_offset -= ctx->au.size;
        update_recovery(ctx, &ctx->pending, ctx->pending_nut, ctx->au_detector.poc);
        set_parser_ctx(s, avctx, &ctx->pending, ctx->pending_nut);
        ctx->pending.slice = NULL;
        ff_cbs_fragment_reset(pu);
    }

    if (avctx->extradata_size && !ctx->parsed_extradata) {
        ctx->parsed_extradata = 1;

        ret = ff_cbs_read_extradata_from_codec(ctx->cbc, pu, avctx);
        if (ret < 0)
            av_log(avctx, AV_LOG_WARNING, "Failed to parse extradata.\n");

        ff_cbs_fragment_reset(pu);
    }

    if (s->flags & PARSER_FLAG_COMPLETE_FRAMES) {
        next = buf_size;
    } else {
        if (ctx->au.size && !pc->index) {
            if (!pc->overread)
                save_pu_timing(s, 0);
            ctx->pu_timing = ctx->next_timing;
        }

        next = flush ? 0 : find_frame_end(s, buf, buf_size);
        if (ff_combine_frame(pc, next, &buf, &buf_size) < 0)
            return buf_size;
    }

    ret = combine_au(s, avctx, &buf, &buf_size);
    if (ret > 0 && flush && buf_size) {
        buf_size = 0;
        ret = combine_au(s, avctx, &buf, &buf_size);
    }
    if (ret != 0)
        return next;

    *poutbuf = buf;
    *poutbuf_size = buf_size;

    return next;
}

static const CodedBitstreamUnitType decompose_unit_types[] = {
    VVC_TRAIL_NUT,
    VVC_STSA_NUT,
    VVC_RADL_NUT,
    VVC_RASL_NUT,
    VVC_IDR_W_RADL,
    VVC_IDR_N_LP,
    VVC_CRA_NUT,
    VVC_GDR_NUT,
    VVC_VPS_NUT,
    VVC_SPS_NUT,
    VVC_PPS_NUT,
    VVC_PH_NUT,
    VVC_AUD_NUT,
};

static int vvc_parser_full_picture(const AVCodecParserContext *s)
{
    const VVCParserContext *ctx = s->priv_data;

    return ctx->picture_recovered;
}

static av_cold int vvc_parser_init(AVCodecParserContext *s)
{
    VVCParserContext *ctx = s->priv_data;
    int ret;

    ret = ff_cbs_init(&ctx->cbc, AV_CODEC_ID_VVC, NULL);
    if (ret < 0)
        return ret;
    ctx->prefix_start = -1;
    ctx->recovered = ctx->picture_recovered = -1;

    ctx->cbc->decompose_unit_types    = decompose_unit_types;
    ctx->cbc->nb_decompose_unit_types = FF_ARRAY_ELEMS(decompose_unit_types);

    return ret;
}

static av_cold void vvc_parser_close(AVCodecParserContext *s)
{
    VVCParserContext *ctx = s->priv_data;

    av_packet_unref(&ctx->au);
    av_packet_unref(&ctx->last_au);
    ff_cbs_fragment_free(&ctx->picture_unit);

    ff_cbs_close(&ctx->cbc);
    av_freep(&ctx->pc.buffer);
}

const FFCodecParser ff_vvc_parser = {
    PARSER_CODEC_LIST(AV_CODEC_ID_VVC),
    .priv_data_size = sizeof(VVCParserContext),
    .init           = vvc_parser_init,
    .close          = vvc_parser_close,
    .parse          = vvc_parser_parse,
    .full_picture   = vvc_parser_full_picture,
};
