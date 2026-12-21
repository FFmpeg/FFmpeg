/*
 * Copyright (c) 2014 Martin Storsjo
 * Copyright (c) 2018 Akamai Technologies, Inc.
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

#include "libavutil/avstring.h"
#include "libavutil/bprint.h"
#include "libavutil/dovi_meta.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/rational.h"

#include "libavcodec/internal.h"

#include "av1.h"
#include "avc.h"
#include "avformat.h"
#include "hevc.h"
#include "internal.h"
#include "isom.h"
#include "lcevc.h"
#include "nal.h"
#include "vpcc.h"

static const struct codec_string {
    enum AVCodecID id;
    char str[8];
} codecs[] = {
    { AV_CODEC_ID_VP8, "vp8" },
    { AV_CODEC_ID_VP9, "vp9" },
    { AV_CODEC_ID_VORBIS, "vorbis" },
    { AV_CODEC_ID_OPUS, "opus" },
    { AV_CODEC_ID_FLAC, "flac" },
    { AV_CODEC_ID_ALAC, "alac" },
    { AV_CODEC_ID_NONE }
};

static void set_vp9_codec_str(void *logctx, const AVCodecParameters *par,
                              const AVRational *frame_rate, AVBPrint *out)
{
    VPCC vpcc;
    int ret = ff_isom_get_vpcc_features(logctx, par, NULL, 0, frame_rate, &vpcc);
    if (ret == 0) {
        av_bprintf(out, "vp09.%02d.%02d.%02d",
                   vpcc.profile, vpcc.level, vpcc.bitdepth);
    } else {
        // Default to just vp9 in case of error while finding out profile or level
        if (logctx)
            av_log(logctx, AV_LOG_WARNING, "Could not find VP9 profile and/or level\n");
        av_bprintf(out, "vp9");
    }
}

/** Byte i of the 48-bit general_constraint_indicator_flags, 0 first. */
static unsigned hevc_constraint_byte(const HVCCProfileTierLevel *ptl, int i)
{
    return (ptl->constraint_indicator_flags >> (40 - 8 * i)) & 0xff;
}

/* 3GPP TS 26.244 and ISO/IEC 14496-15 */
static int set_hevc_codec_str(const AVCodecParameters *par, AVBPrint *out)
{
    HVCCProfileTierLevel ptl;
    uint32_t compatibility;
    int constraint_bytes = 6;
    int ret;

    if (par->codec_tag == MKTAG('d','v','h','1') ||
        par->codec_tag == MKTAG('d','v','h','e')) {
        const AVPacketSideData *sd =
            av_packet_side_data_get(par->coded_side_data, par->nb_coded_side_data,
                                    AV_PKT_DATA_DOVI_CONF);
        const AVDOVIDecoderConfigurationRecord *dovi;

        if (!sd)
            return AVERROR_INVALIDDATA;
        dovi = (const AVDOVIDecoderConfigurationRecord *)sd->data;
        av_bprintf(out, "%s.%02d.%02d", av_fourcc2str(par->codec_tag),
                   dovi->dv_profile, dovi->dv_level);
        return 0;
    }
    if (!par->extradata_size)
        return AVERROR(EINVAL);

    ret = ff_hevc_get_profile_tier_level(&ptl, par->extradata,
                                         par->extradata_size);
    if (ret < 0)
        return ret;
    /* No parameter set, or a zeroed hvcC record as some muxers write */
    if (!ptl.profile_idc || !ptl.level_idc)
        return AVERROR(EINVAL);

    /* general_profile_compatibility_flags in reverse bit order */
    compatibility = ptl.profile_compatibility_flags;
    compatibility = ((compatibility & 0x55555555U) << 1) | ((compatibility >> 1) & 0x55555555U);
    compatibility = ((compatibility & 0x33333333U) << 2) | ((compatibility >> 2) & 0x33333333U);
    compatibility = ((compatibility & 0x0F0F0F0FU) << 4) | ((compatibility >> 4) & 0x0F0F0F0FU);
    compatibility = ((compatibility & 0x00FF00FFU) << 8) | ((compatibility >> 8) & 0x00FF00FFU);
    compatibility = (compatibility << 16) | (compatibility >> 16);

    av_bprintf(out, "%s.", par->codec_tag == MKTAG('h','e','v','1') ? "hev1" : "hvc1");
    /* general_profile_space 1 to 3 is a letter A to C before the profile */
    if (ptl.profile_space)
        av_bprint_chars(out, 'A' + ptl.profile_space - 1, 1);
    av_bprintf(out, "%d.%"PRIx32".%c%d", ptl.profile_idc, compatibility,
               ptl.tier_flag ? 'H' : 'L', ptl.level_idc);

    /* The six constraint bytes, trailing zero bytes omitted */
    while (constraint_bytes > 1 &&
           !hevc_constraint_byte(&ptl, constraint_bytes - 1))
        constraint_bytes--;
    for (int i = 0; i < constraint_bytes; i++)
        av_bprintf(out, ".%02x", hevc_constraint_byte(&ptl, i));

    return 0;
}

/** Find the profile and level bytes in avcC or in the SPS of Annex B data. */
static const uint8_t *h264_profile_level(const uint8_t *p, int size)
{
    const uint8_t *end;

    if (size < 4)
        return NULL;
    if (p[0] == 0x01)
        return p + 1;
    end = p + size;
    for (p = ff_nal_find_startcode(p, end); p < end; p = ff_nal_find_startcode(p, end)) {
        while (p < end && !*p++);
        if (end - p >= 4 && (*p & 0x1F) == 7)
            return p + 1;
    }
    return NULL;
}

int ff_make_codec_str(AVFormatContext *s, const AVCodecParameters *par,
                      const AVRational *frame_rate, struct AVBPrint *out)
{
    void *logctx = s;
    int is_isobmff = s && s->oformat &&
                    av_match_name(s->oformat->name, "mov,mp4,ismv,ipod,3gp,3g2,psp");
    int i;

    // common Webm codecs are not part of RFC 6381
    // The mp4a sample entry requires additional object-type signaling.
    for (i = 0; codecs[i].id != AV_CODEC_ID_NONE; i++)
        if (codecs[i].id == par->codec_id) {
            if (codecs[i].id == AV_CODEC_ID_VP9) {
                set_vp9_codec_str(logctx, par, frame_rate, out);
            } else if (is_isobmff && par->codec_tag &&
                       par->codec_tag != MKTAG('m', 'p', '4', 'a')) {
                av_bprintf(out, "%s", av_fourcc2str(par->codec_tag));
            } else {
                av_bprintf(out, "%s", codecs[i].str);
            }
            return 0;
        }

    if (par->codec_id == AV_CODEC_ID_H264) {
        // RFC 6381
        const uint8_t *p = h264_profile_level(par->extradata, par->extradata_size);
        if (!p)
            return AVERROR(EINVAL);
        /* avc3 differs from avc1 by where the parameter sets are
         * stored; the profile and level part is the same
         * (ISO/IEC 14496-15) */
        av_bprintf(out, "%s.%02x%02x%02x",
                   par->codec_tag == MKTAG('a','v','c','3') ? "avc3" : "avc1",
                   p[0], p[1], p[2]);
    } else if (par->codec_id == AV_CODEC_ID_HEVC) {
        return set_hevc_codec_str(par, out);
    } else if (par->codec_id == AV_CODEC_ID_LCEVC) {
        LCEVCDecoderConfigurationRecord lvcc;
        int err;
        if (!par->extradata_size)
            return AVERROR(EINVAL);
        if ((err = ff_lcvec_parse_config_record(&lvcc, par->extradata, par->extradata_size, logctx)) < 0)
            return err;
        av_bprintf(out, "lvc1.vprf%u.vlev%u", lvcc.profile_idc, lvcc.level_idc);
    } else if (par->codec_id == AV_CODEC_ID_AV1) {
        // https://aomediacodec.github.io/av1-isobmff/#codecsparam
        AV1RawSequenceHeader seq;
        const AV1RawColorConfig *color = &seq.color_config;
        int err;
        if (!par->extradata_size)
            return AVERROR(EINVAL);
        if ((err = ff_av1_parse_seq_header(&seq, par->extradata, par->extradata_size)) < 0)
            return err;

        av_bprintf(out, "av01.%01u.%02u%s.%02u",
                    seq.seq_profile, seq.seq_level_idx[0], seq.seq_tier[0] ? "H" : "M",
                    ff_av1_bit_depth(color));
        if (color->color_description_present_flag)
            av_bprintf(out, ".%01u.%01u%01u%01u.%02u.%02u.%02u.%01u",
                       color->mono_chrome, color->subsampling_x, color->subsampling_y,
                       color->chroma_sample_position, color->color_primaries,
                       color->transfer_characteristics, color->matrix_coefficients, color->color_range);
    } else if (par->codec_id == AV_CODEC_ID_MPEG2VIDEO) {
        // RFC 6381
        av_bprintf(out, "mp4v.%02x", ff_mp4_mpeg2_object_type(par->profile));
    } else if (par->codec_id == AV_CODEC_ID_MPEG4) {
        // RFC 6381
        av_bprintf(out, "mp4v.20");
        // Unimplemented, should output ProfileLevelIndication as a decimal number
        if (logctx)
            av_log(logctx, AV_LOG_WARNING, "Incomplete RFC 6381 codec string for mp4v\n");
    } else if (par->codec_id == AV_CODEC_ID_MP2) {
        av_bprintf(out, "mp4a.40.33");
    } else if (par->codec_id == AV_CODEC_ID_MP3) {
        av_bprintf(out, "mp4a.40.34");
    } else if (par->codec_id == AV_CODEC_ID_AAC) {
        // RFC 6381
        int aot = 2;
        if (par->extradata_size >= 2) {
            aot = par->extradata[0] >> 3;
            if (aot == 31)
                aot = ((AV_RB16(par->extradata) >> 5) & 0x3f) + 32;
            // The decoded profile can reveal implicit SBR or PS.
            if ((aot == 2 || aot == 5) &&
                (par->profile == AV_PROFILE_AAC_HE ||
                 par->profile == AV_PROFILE_AAC_HE_V2))
                aot = par->profile + 1;
        } else if (par->profile != AV_PROFILE_UNKNOWN)
            aot = par->profile + 1;
        av_bprintf(out, "mp4a.40.%d", aot);
    } else if (par->codec_id == AV_CODEC_ID_AC3) {
        av_bprintf(out, "ac-3");
    } else if (par->codec_id == AV_CODEC_ID_EAC3) {
        av_bprintf(out, "ec-3");
    } else {
        return AVERROR_PATCHWELCOME;
    }
    return 0;
}

/* The MP4 muxer matches the tag without case and writes its own spelling. */
static AVCodecParameters segment_codecpar(const AVFormatContext *child, const AVStream *st)
{
    const AVCodecTag *const *tags = child->oformat->codec_tag;
    AVCodecParameters par = *st->codecpar;

    for (int i = 0; tags && tags[i]; i++)
        for (const AVCodecTag *t = tags[i]; t->id != AV_CODEC_ID_NONE; t++)
            if (t->id == par.codec_id && ff_toupper4(t->tag) == ff_toupper4(par.codec_tag))
                par.codec_tag = t->tag;
    /* MPEG-TS has no tags, so DVH1 is dvh1 there too. */
    if (!tags)
        par.codec_tag |= 0x20202020;
    return par;
}

int ff_check_segment_codec(AVFormatContext *child, const AVStream *st)
{
    const AVCodecParameters par = segment_codecpar(child, st);
    AVBPrint buf;
    int ret;

    av_bprint_init(&buf, 0, AV_BPRINT_SIZE_COUNT_ONLY);
    ret = ff_make_codec_str(NULL, &par, NULL, &buf);
    /* The first packet can bring missing extradata. */
    if (ret >= 0 || !par.extradata_size && ret == AVERROR(EINVAL))
        return 0;
    av_log(child, AV_LOG_ERROR, "No codec string for %s\n", avcodec_get_name(par.codec_id));
    return ret;
}

int ff_make_segment_codec_str(AVFormatContext *child, const AVStream *st,
                              const AVPacket *pkt, const AVRational *frame_rate,
                              char *str, int size)
{
    AVCodecParameters par = segment_codecpar(child, st);
    AVBPrint buf;
    int ret;

    /* As in the MP4 muxer, an empty packet can replace the configuration. */
    if (pkt && (!par.extradata_size || !pkt->size)) {
        size_t len;
        uint8_t *side = av_packet_get_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA, &len);
        if (side) {
            par.extradata      = side;
            par.extradata_size = len;
        /* Some encoders only write the parameter sets in-band. */
        } else if (!par.extradata_size && par.codec_type == AVMEDIA_TYPE_VIDEO) {
            par.extradata      = pkt->data;
            par.extradata_size = pkt->size;
        }
        if (!pkt->size && !par.extradata_size)
            return 0;
    }

    av_bprint_init_for_buffer(&buf, str, size);
    ret = ff_make_codec_str(child, &par, frame_rate, &buf);
    if (ret >= 0 && !av_bprint_is_complete(&buf))
        ret = AVERROR(ENOSPC);
    if (ret >= 0)
        return 0;

    str[0] = '\0';
    av_log(child, AV_LOG_ERROR, "No codec string for %s\n", avcodec_get_name(par.codec_id));
    return ret;
}

int av_mime_codec_str(const AVCodecParameters *par,
                      AVRational frame_rate, struct AVBPrint *out)
{
    return ff_make_codec_str(NULL, par, &frame_rate, out);
}
