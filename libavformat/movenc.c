/*
 * MOV, 3GP, MP4 muxer
 * Copyright (c) 2003 Thomas Raivio
 * Copyright (c) 2004 Gildas Bazin <gbazin at videolan dot org>
 * Copyright (c) 2009 Baptiste Coudurier <baptiste dot coudurier at gmail dot com>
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

#include "config_components.h"

#include <math.h>
#include <stdint.h>
#include <inttypes.h>

#include "movenc.h"
#include "avformat.h"
#include "avio_internal.h"
#include "dovi_isom.h"
#include "riff.h"
#include "avio.h"
#include "iamf_writer.h"
#include "isom.h"
#include "av1.h"
#include "avc.h"
#include "evc.h"
#include "apv.h"
#include "lcevc.h"
#include "libavcodec/ac3_parser_internal.h"
#include "libavcodec/dnxhddata.h"
#include "libavcodec/dv_profile.h"
#include "libavcodec/mpeg4audio.h"
#include "libavcodec/mpegaudiodata.h"
#include "libavcodec/get_bits.h"

#include "libavcodec/internal.h"
#include "libavcodec/opus/tab.h"
#include "libavcodec/proresdata.h"
#include "libavcodec/put_bits.h"
#include "libavcodec/qdesign.h"
#include "libavcodec/vc1_common.h"
#include "libavcodec/raw.h"
#include "libavcodec/vorbis_parser.h"
#include "internal.h"
#include "libavutil/avstring.h"
#include "libavutil/channel_layout.h"
#include "libavutil/csp.h"
#include "libavutil/intfloat.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/dict.h"
#include "libavutil/pixdesc.h"
#include "libavutil/stereo3d.h"
#include "libavutil/timecode.h"
#include "libavutil/dovi_meta.h"
#include "libavutil/uuid.h"
#include "hevc.h"
#include "rtpenc.h"
#include "nal.h"
#include "mov_chan.h"
#include "movenc_ttml.h"
#include "mux.h"
#include "rawutils.h"
#include "ttmlenc.h"
#include "version.h"
#include "vpcc.h"
#include "vvc.h"

static const AVOption options[] = {
    { "brand",    "Override major brand", offsetof(MOVMuxContext, major_brand),   AV_OPT_TYPE_STRING, {.str = NULL}, .flags = AV_OPT_FLAG_ENCODING_PARAM },
    { "empty_hdlr_name", "write zero-length name string in hdlr atoms within mdia and minf atoms", offsetof(MOVMuxContext, empty_hdlr_name), AV_OPT_TYPE_BOOL, {.i64 = 0}, 0, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { "encryption_scheme",    "Configures the encryption scheme, allowed values are none, cenc-aes-ctr or cenc-aes-cbc", offsetof(MOVMuxContext, encryption_scheme_str),   AV_OPT_TYPE_STRING, {.str = "none"}, .flags = AV_OPT_FLAG_ENCODING_PARAM },
    { "encryption_version", "Set the version of ISO/IEC 23001-7 to use.", offsetof(MOVMuxContext, cenc_version), AV_OPT_TYPE_INT, {.i64 = MOV_ENC_CENC_VERSION_1}, MOV_ENC_CENC_VERSION_1, MOV_ENC_CENC_VERSION_3, AV_OPT_FLAG_ENCODING_PARAM, .unit = "encryption_version" },
      { "cenc-v1", NULL, 0, AV_OPT_TYPE_CONST, {.i64 = MOV_ENC_CENC_VERSION_1}, 0, 0, AV_OPT_FLAG_ENCODING_PARAM, .unit = "encryption_version" },
      { "cenc-v3", NULL, 0, AV_OPT_TYPE_CONST, {.i64 = MOV_ENC_CENC_VERSION_3}, 0, 0, AV_OPT_FLAG_ENCODING_PARAM, .unit = "encryption_version" },
    { "allow_saiz_version", "Allow version 1 or 2 for saiz as defined in ISO/IEC 14496-12:2026.", offsetof(MOVMuxContext, use_saiz_versions), AV_OPT_TYPE_BOOL, {.i64 = 0}, 0, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { "encryption_key", "The media encryption key (hex)", offsetof(MOVMuxContext, encryption_key), AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_ENCODING_PARAM },
    { "encryption_kid", "The media encryption key identifier (hex)", offsetof(MOVMuxContext, encryption_kid), AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_ENCODING_PARAM },
    { "encryption_iv", "The media encryption iv (hex)", offsetof(MOVMuxContext, encryption_iv), AV_OPT_TYPE_BINARY, .flags = AV_OPT_FLAG_ENCODING_PARAM },
    { "frag_duration", "Maximum fragment duration", offsetof(MOVMuxContext, max_fragment_duration), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    { "frag_interleave", "Interleave packets within fragments (max number of consecutive packets per track, lower is tighter interleaving, but with more overhead)", offsetof(MOVMuxContext, frag_interleave), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM },
    { "frag_size", "Maximum fragment size", offsetof(MOVMuxContext, max_fragment_size), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    { "fragment_index", "Fragment number of the next fragment", offsetof(MOVMuxContext, fragments), AV_OPT_TYPE_INT, {.i64 = 1}, 1, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    { "iods_audio_profile", "iods audio profile atom.", offsetof(MOVMuxContext, iods_audio_profile), AV_OPT_TYPE_INT, {.i64 = -1}, -1, 255, AV_OPT_FLAG_ENCODING_PARAM},
    { "iods_video_profile", "iods video profile atom.", offsetof(MOVMuxContext, iods_video_profile), AV_OPT_TYPE_INT, {.i64 = -1}, -1, 255, AV_OPT_FLAG_ENCODING_PARAM},
    { "ism_lookahead", "Number of lookahead entries for ISM files", offsetof(MOVMuxContext, ism_lookahead), AV_OPT_TYPE_INT, {.i64 = 0}, 0, 255, AV_OPT_FLAG_ENCODING_PARAM},
    { "movflags", "MOV muxer flags", offsetof(MOVMuxContext, flags), AV_OPT_TYPE_FLAGS, {.i64 = 0}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "cmaf", "Write CMAF compatible fragmented MP4", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_CMAF}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "dash", "Write DASH compatible fragmented MP4", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_DASH}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "default_base_moof", "Set the default-base-is-moof flag in tfhd atoms", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_DEFAULT_BASE_MOOF}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "delay_moov", "Delay writing the initial moov until the first fragment is cut, or until the first fragment flush", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_DELAY_MOOV}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "disable_chpl", "Disable Nero chapter atom", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_DISABLE_CHPL}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "empty_moov", "Make the initial moov atom empty", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_EMPTY_MOOV}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "faststart", "Run a second pass to put the index (moov atom) at the beginning of the file", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_FASTSTART}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "frag_custom", "Flush fragments on caller requests", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_FRAG_CUSTOM}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "frag_discont", "Signal that the next fragment is discontinuous from earlier ones", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_FRAG_DISCONT}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "frag_every_frame", "Fragment at every frame", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_FRAG_EVERY_FRAME}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "frag_keyframe", "Fragment at video keyframes", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_FRAG_KEYFRAME}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "global_sidx", "Write a global sidx index at the start of the file", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_GLOBAL_SIDX}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "isml", "Create a live smooth streaming feed (for pushing to a publishing point)", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_ISML}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "moov_size", "maximum moov size so it can be placed at the begin", offsetof(MOVMuxContext, reserved_moov_size), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = 0 },
      { "negative_cts_offsets", "Use negative CTS offsets (reducing the need for edit lists)", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "omit_tfhd_offset", "Omit the base data offset in tfhd atoms", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_OMIT_TFHD_OFFSET}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "prefer_icc", "If writing colr atom prioritise usage of ICC profile if it exists in stream packet side data", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_PREFER_ICC}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "rtphint", "Add RTP hint tracks", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_RTP_HINT}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "separate_moof", "Write separate moof/mdat atoms for each track", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_SEPARATE_MOOF}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "skip_sidx", "Skip writing of sidx atom", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_SKIP_SIDX}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "skip_trailer", "Skip writing the mfra/tfra/mfro trailer for fragmented files", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_SKIP_TRAILER}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "use_metadata_tags", "Use mdta atom for metadata.", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_USE_MDTA}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "write_colr", "Write colr atom even if the color info is unspecified (Experimental, may be renamed or changed, do not use from scripts)", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_WRITE_COLR}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "write_gama", "Write deprecated gama atom", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_WRITE_GAMA}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
      { "hybrid_fragmented", "For recoverability, write a fragmented file that is converted to non-fragmented at the end.", 0, AV_OPT_TYPE_CONST, {.i64 = FF_MOV_FLAG_HYBRID_FRAGMENTED}, INT_MIN, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = "movflags" },
    { "min_frag_duration", "Minimum fragment duration", offsetof(MOVMuxContext, min_fragment_duration), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    { "mov_gamma", "gamma value for gama atom", offsetof(MOVMuxContext, gamma), AV_OPT_TYPE_FLOAT, {.dbl = 0.0 }, 0.0, 10, AV_OPT_FLAG_ENCODING_PARAM},
    { "movie_timescale", "set movie timescale", offsetof(MOVMuxContext, movie_timescale), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    FF_RTP_FLAG_OPTS(MOVMuxContext, rtp_flags),
    { "skip_iods", "Skip writing iods atom.", offsetof(MOVMuxContext, iods_skip), AV_OPT_TYPE_BOOL, {.i64 = 1}, 0, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { "use_editlist", "use edit list", offsetof(MOVMuxContext, use_editlist), AV_OPT_TYPE_BOOL, {.i64 = -1}, -1, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { "use_stream_ids_as_track_ids", "use stream ids as track ids", offsetof(MOVMuxContext, use_stream_ids_as_track_ids), AV_OPT_TYPE_BOOL, {.i64 = 0}, 0, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { "video_track_timescale", "set timescale of all video tracks", offsetof(MOVMuxContext, video_track_timescale), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    { "write_btrt", "force or disable writing btrt", offsetof(MOVMuxContext, write_btrt), AV_OPT_TYPE_BOOL, {.i64 = -1}, -1, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { "write_prft", "Write producer reference time box with specified time source", offsetof(MOVMuxContext, write_prft), AV_OPT_TYPE_INT, {.i64 = MOV_PRFT_NONE}, 0, MOV_PRFT_NB-1, AV_OPT_FLAG_ENCODING_PARAM, .unit = "prft"},
      { "pts", NULL, 0, AV_OPT_TYPE_CONST, {.i64 = MOV_PRFT_SRC_PTS}, 0, 0, AV_OPT_FLAG_ENCODING_PARAM, .unit = "prft"},
      { "wallclock", NULL, 0, AV_OPT_TYPE_CONST, {.i64 = MOV_PRFT_SRC_WALLCLOCK}, 0, 0, AV_OPT_FLAG_ENCODING_PARAM, .unit = "prft"},
    { "write_tmcd", "force or disable writing tmcd", offsetof(MOVMuxContext, write_tmcd), AV_OPT_TYPE_BOOL, {.i64 = -1}, -1, 1, AV_OPT_FLAG_ENCODING_PARAM},
    { NULL },
};

static const AVClass mov_isobmff_muxer_class = {
    .class_name = "mov/mp4/tgp/psp/tg2/ipod/ismv/f4v muxer",
    .item_name  = av_default_item_name,
    .option     = options,
    .version    = LIBAVUTIL_VERSION_INT,
};

static int get_moov_size(AVFormatContext *s);
static int mov_write_audio_config(AVFormatContext *s, AVIOContext *pb, MOVTrack *track);
static int mov_write_single_packet(AVFormatContext *s, AVPacket *pkt);

static int utf8len(const uint8_t *b)
{
    int len = 0;
    int val;
    while (*b) {
        GET_UTF8(val, *b++, return -1;)
        len++;
    }
    return len;
}

static int mov_valid_utf8(const char *str)
{
    const uint8_t *p = (const uint8_t *)str;
    const uint8_t *end = p + strlen(str);
    int32_t cp;

    while (p < end)
        if (av_utf8_decode(&cp, &p, end, AV_UTF8_FLAG_ACCEPT_NON_CHARACTERS) < 0)
            return 0;
    return 1;
}

/* length of the longest prefix of str, at most max bytes, that does not
 * split a UTF-8 sequence */
static int utf8_prefix_len(const char *str, int max)
{
    int len = av_strnlen(str, max);
    while (len > 0 && (str[len] & 0xC0) == 0x80)
        len--;
    return len;
}

//FIXME support 64 bit variant with wide placeholders
static int64_t update_size(AVIOContext *pb, int64_t pos)
{
    int64_t curpos = avio_tell(pb);
    avio_seek(pb, pos, SEEK_SET);
    avio_wb32(pb, curpos - pos); /* rewrite size */
    avio_seek(pb, curpos, SEEK_SET);

    return curpos - pos;
}

static int64_t update_size_and_version(AVIOContext *pb, int64_t pos, int version)
{
    int64_t curpos = avio_tell(pb);
    avio_seek(pb, pos, SEEK_SET);
    avio_wb32(pb, curpos - pos); /* rewrite size */
    avio_skip(pb, 4);
    avio_w8(pb, version); /* rewrite version */
    avio_seek(pb, curpos, SEEK_SET);

    return curpos - pos;
}

static int co64_required(const MOVTrack *track)
{
    if (track->entry > 0 && track->cluster[track->entry - 1].pos + track->data_offset > UINT32_MAX)
        return 1;
    return 0;
}

static int is_cover_image(const AVStream *st)
{
    /* Eg. AV_DISPOSITION_ATTACHED_PIC | AV_DISPOSITION_TIMED_THUMBNAILS
     * is encoded as sparse video track */
    return st && st->disposition == AV_DISPOSITION_ATTACHED_PIC;
}

static int rtp_hinting_needed(const AVStream *st)
{
    /* Add hint tracks for each real audio and video stream */
    if (is_cover_image(st))
        return 0;
    return st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO ||
           st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
}

/* Chunk offset atom */
static int mov_write_stco_tag(AVIOContext *pb, MOVTrack *track)
{
    int i;
    int mode64 = co64_required(track); // use 32 bit size variant if possible
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    if (mode64)
        ffio_wfourcc(pb, "co64");
    else
        ffio_wfourcc(pb, "stco");
    avio_wb32(pb, 0); /* version & flags */
    avio_wb32(pb, track->chunkCount); /* entry count */
    for (i = 0; i < track->entry; i++) {
        if (!track->cluster[i].chunkNum)
            continue;
        if (mode64 == 1)
            avio_wb64(pb, track->cluster[i].pos + track->data_offset);
        else
            avio_wb32(pb, track->cluster[i].pos + track->data_offset);
    }
    return update_size(pb, pos);
}

static int mov_has_audio_blocks(const MOVTrack *track)
{
    return track->par->codec_type == AVMEDIA_TYPE_AUDIO &&
           track->sample_size > 0 && track->par->frame_size > 1;
}

/* Whether each block is a sample, instead of each PCM sample it holds */
static int mov_indexes_audio_blocks(const MOVTrack *track)
{
    return track->sample_size && track->audio_vbr;
}

/* Sample size atom */
static int mov_write_stsz_tag(AVIOContext *pb, MOVTrack *track)
{
    int equalChunks = 1;
    int i, j, tst = -1, oldtst = -1;
    unsigned entries = 0;

    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "stsz");
    avio_wb32(pb, 0); /* version & flags */

    for (i = 0; i < track->entry; i++) {
        tst = track->cluster[i].size / track->cluster[i].entries;
        if (oldtst != -1 && tst != oldtst)
            equalChunks = 0;
        oldtst = tst;
        entries += track->cluster[i].entries;
    }
    if (equalChunks && track->entry) {
        int sSize = track->entry ? track->cluster[0].size / track->cluster[0].entries : 0;
        sSize = FFMAX(1, sSize); // adpcm mono case could make sSize == 0
        avio_wb32(pb, sSize); // sample size
        avio_wb32(pb, entries); // sample count
    } else {
        avio_wb32(pb, 0); // sample size
        avio_wb32(pb, entries); // sample count
        for (i = 0; i < track->entry; i++) {
            for (j = 0; j < track->cluster[i].entries; j++) {
                avio_wb32(pb, track->cluster[i].size /
                          track->cluster[i].entries);
            }
        }
    }
    return update_size(pb, pos);
}

/* Sample to chunk atom */
static int mov_write_stsc_tag(AVIOContext *pb, MOVTrack *track)
{
    int index = 0, oldidx = -1, oldval = -1, i;
    int64_t entryPos, curpos;

    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "stsc");
    avio_wb32(pb, 0); // version & flags
    entryPos = avio_tell(pb);
    avio_wb32(pb, track->chunkCount); // entry count
    for (i = 0; i < track->entry; i++) {
        if ((oldval != track->cluster[i].samples_in_chunk ||
             oldidx != track->cluster[i].stsd_index) && track->cluster[i].chunkNum) {
            avio_wb32(pb, track->cluster[i].chunkNum); // first chunk
            avio_wb32(pb, track->cluster[i].samples_in_chunk); // samples per chunk
            avio_wb32(pb, track->cluster[i].stsd_index + 1); // sample description index
            oldval = track->cluster[i].samples_in_chunk;
            oldidx = track->cluster[i].stsd_index;
            index++;
        }
    }
    curpos = avio_tell(pb);
    avio_seek(pb, entryPos, SEEK_SET);
    avio_wb32(pb, index); // rewrite size
    avio_seek(pb, curpos, SEEK_SET);

    return update_size(pb, pos);
}

/* Sync sample atom */
static int mov_write_stss_tag(AVIOContext *pb, MOVTrack *track, uint32_t flag)
{
    int64_t curpos, entryPos;
    int i, index = 0;
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); // size
    ffio_wfourcc(pb, flag == MOV_SYNC_SAMPLE ? "stss" : "stps");
    avio_wb32(pb, 0); // version & flags
    entryPos = avio_tell(pb);
    avio_wb32(pb, track->entry); // entry count
    for (i = 0; i < track->entry; i++) {
        if (track->cluster[i].flags & flag) {
            avio_wb32(pb, i + 1);
            index++;
        }
    }
    curpos = avio_tell(pb);
    avio_seek(pb, entryPos, SEEK_SET);
    avio_wb32(pb, index); // rewrite size
    avio_seek(pb, curpos, SEEK_SET);
    return update_size(pb, pos);
}

/* Sample dependency atom */
static int mov_write_sdtp_tag(AVIOContext *pb, MOVTrack *track)
{
    int i;
    uint8_t leading, dependent, reference, redundancy;
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); // size
    ffio_wfourcc(pb, "sdtp");
    avio_wb32(pb, 0); // version & flags
    for (i = 0; i < track->entry; i++) {
        dependent = MOV_SAMPLE_DEPENDENCY_YES;
        leading = reference = redundancy = MOV_SAMPLE_DEPENDENCY_UNKNOWN;
        if (track->cluster[i].flags & MOV_DISPOSABLE_SAMPLE) {
            reference = MOV_SAMPLE_DEPENDENCY_NO;
        }
        if (track->cluster[i].flags & MOV_SYNC_SAMPLE) {
            dependent = MOV_SAMPLE_DEPENDENCY_NO;
        }
        avio_w8(pb, (leading << 6)   | (dependent << 4) |
                    (reference << 2) | redundancy);
    }
    return update_size(pb, pos);
}

#if CONFIG_IAMFENC
static int mov_write_iacb_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    AVIOContext *dyn_bc;
    int64_t pos = avio_tell(pb);
    uint8_t *dyn_buf = NULL;
    int dyn_size;
    int ret = avio_open_dyn_buf(&dyn_bc);
    if (ret < 0)
        return ret;

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "iacb");
    avio_w8(pb, 1); // configurationVersion

    ret = ff_iamf_write_descriptors(track->iamf, dyn_bc, s);
    if (ret < 0) {
        ffio_free_dyn_buf(&dyn_bc);
        return ret;
    }

    dyn_size = avio_close_dyn_buf(dyn_bc, &dyn_buf);
    ffio_write_leb(pb, dyn_size);
    avio_write(pb, dyn_buf, dyn_size);
    av_free(dyn_buf);

    return update_size(pb, pos);
}
#endif

struct eac3_info {
    /* Layout of the EC3SpecificBox */
    /* maximum bitrate, 13 bits */
    uint16_t data_rate;
    int8_t   ac3_bit_rate_code;
    /* number of independent substreams */
    uint8_t  num_ind_sub;
    struct {
        /* sample rate code (see ff_ac3_sample_rate_tab) 2 bits */
        uint8_t fscod;
        /* bit stream identification 5 bits */
        uint8_t bsid;
        /* one bit reserved */
        /* audio service mixing (not supported yet) 1 bit */
        /* bit stream mode 3 bits */
        uint8_t bsmod;
        /* audio coding mode 3 bits */
        uint8_t acmod;
        /* sub woofer on 1 bit */
        uint8_t lfeon;
        /* 3 bits reserved */
        /* number of dependent substreams associated with this substream 4 bits */
        uint8_t num_dep_sub;
        /* channel locations of the dependent substream(s), if any, 9 bits */
        uint16_t chan_loc;
        /* if there is no dependent substream, then one bit reserved instead */
    } substream[1]; /* TODO: support 8 independent substreams */
    /* indicates the decoding complexity, 8 bits */
    uint8_t complexity_index_type_a;
};

/* Read the layout and the rates from the first packet, kept as extradata. */
static int mov_parse_eac3_info(MOVTrack *track, struct eac3_info *info)
{
    const uint8_t *data = track->extradata[0];
    int size = track->extradata_size[0];
    AC3HeaderInfo header, *hdr = &header;
    int64_t bit_rate = 0;
    int first = 1;

    memset(info, 0, sizeof(*info));
    info->ac3_bit_rate_code = -1;

    /* Packed samples may contain several independent frames. */
    for (int offset = 0; offset < size; offset += hdr->frame_size) {
        if (avpriv_ac3_parse_header(&hdr, data + offset, size - offset) < 0) {
            /* The filter keeps data that follows the frames of a packet. */
            if (offset)
                break;
            return AVERROR_INVALIDDATA;
        }

        if (hdr->frame_type != EAC3_FRAME_TYPE_DEPENDENT) {
            bit_rate = 0;
            info->ac3_bit_rate_code = FFMAX(info->ac3_bit_rate_code,
                                            hdr->ac3_bit_rate_code);

            first = !offset;
            if (first) {
                info->substream[0].fscod = hdr->sr_code;
                info->substream[0].bsid  = hdr->bitstream_id;
                info->substream[0].bsmod = hdr->bitstream_mode;
                info->substream[0].acmod = hdr->channel_mode;
                info->substream[0].lfeon = hdr->lfe_on;
            }
        } else if (first) {
            info->substream[0].num_dep_sub++;
            if (hdr->channel_map_present) {
                /* chanmap is a 16-bit field read MSB-first, so flag index
                 * i sits at bit (15 - i), matching the indexing of
                 * ff_eac3_custom_channel_map_locations. chan_loc bits 0-7
                 * carry flag indices 5-12, i.e. chanmap bit (10 - j).
                 * The mapping is not contiguous at the top: index 13
                 * (Lts/Rts) has no chan_loc bit and is skipped, and
                 * chan_loc bit 8 carries LFE2, which is index 14 and so
                 * chanmap bit 1. */
                for (int j = 0; j < 8; j++)
                    info->substream[0].chan_loc |= ((hdr->channel_map >> (10 - j)) & 1) << j;
                info->substream[0].chan_loc |= (hdr->channel_map & 2) << 7;
            } else {
                info->substream[0].chan_loc |= hdr->channel_mode;
            }
        }
        /* The JOC extension may be carried by a dependent substream only,
         * e.g. an AC-3 core with the objects in an E-AC-3 dependent frame
         * (ETSI TS 103 420). */
        info->complexity_index_type_a = FFMAX(info->complexity_index_type_a,
                                              hdr->complexity_index_type_a);
        /* Dependent substreams add to the rate of their independent one. */
        bit_rate += hdr->bit_rate;
        info->data_rate = FFMAX(info->data_rate, FFMIN(bit_rate / 1000, 0x1FFF));

        if (track->par->codec_id == AV_CODEC_ID_AC3)
            break;
    }
    return size ? 0 : AVERROR_INVALIDDATA;
}

static int mov_write_ac3_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    struct eac3_info ec3, *info = &ec3;
    PutBitContext pbc;
    uint8_t buf[3];

    if (mov_parse_eac3_info(track, info) < 0) {
        av_log(s, AV_LOG_ERROR,
               "Cannot write moov atom before AC3 packets."
               " Set the delay_moov flag to fix this.\n");
        return AVERROR(EINVAL);
    }

    if (info->substream[0].bsid > 8) {
        av_log(s, AV_LOG_ERROR,
               "RealAudio AC-3/DolbyNet with bsid %d is not defined by the "
               "ISOBMFF specification in ETSI TS 102 366!\n",
               info->substream[0].bsid);
        return AVERROR(EINVAL);
    }

    if (info->ac3_bit_rate_code < 0) {
        av_log(s, AV_LOG_ERROR,
               "No valid AC3 bit rate code for data rate of %d!\n",
               info->data_rate);
        return AVERROR(EINVAL);
    }

    avio_wb32(pb, 11);
    ffio_wfourcc(pb, "dac3");

    init_put_bits(&pbc, buf, sizeof(buf));
    put_bits(&pbc, 2, info->substream[0].fscod);
    put_bits(&pbc, 5, info->substream[0].bsid);
    put_bits(&pbc, 3, info->substream[0].bsmod);
    put_bits(&pbc, 3, info->substream[0].acmod);
    put_bits(&pbc, 1, info->substream[0].lfeon);
    put_bits(&pbc, 5, info->ac3_bit_rate_code); // bit_rate_code
    put_bits(&pbc, 5, 0); // reserved

    flush_put_bits(&pbc);
    avio_write(pb, buf, sizeof(buf));

    return 11;
}

static const AVPacketSideData *mov_skip_samples(const AVPacket *pkt)
{
    const AVPacketSideData *sd = av_packet_side_data_get(pkt->side_data, pkt->side_data_elems,
                                                        AV_PKT_DATA_SKIP_SAMPLES);
    return sd && sd->size >= 10 ? sd : NULL;
}

/* The samples that an audio packet skips at its start and trims at its end. */
static const uint8_t *mov_audio_skip(const MOVTrack *trk, const AVPacket *pkt)
{
    const AVCodecParameters *par = trk->par;
    const AVPacketSideData *sd = NULL;

    if (pkt->size && par->codec_type == AVMEDIA_TYPE_AUDIO && par->sample_rate > 0 &&
        (!trk->iamf || par->frame_size))
        sd = mov_skip_samples(pkt);
    return sd ? sd->data : NULL;
}

static int mov_write_eac3_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    PutBitContext pbc;
    uint8_t *buf;
    struct eac3_info ec3, *info = &ec3;
    int size, i;

    if (mov_parse_eac3_info(track, info) < 0) {
        av_log(s, AV_LOG_ERROR,
               "Cannot write moov atom before EAC3 packets."
               " Set the delay_moov flag to fix this.\n");
        return AVERROR(EINVAL);
    }

    size = 2 + (4 * (info->num_ind_sub + 1)) + (2 * !!info->complexity_index_type_a);
    buf = av_malloc(size);
    if (!buf) {
        return AVERROR(ENOMEM);
    }

    init_put_bits(&pbc, buf, size);
    put_bits(&pbc, 13, info->data_rate);
    put_bits(&pbc,  3, info->num_ind_sub);
    for (i = 0; i <= info->num_ind_sub; i++) {
        put_bits(&pbc, 2, info->substream[i].fscod);
        put_bits(&pbc, 5, info->substream[i].bsid);
        put_bits(&pbc, 1, 0); /* reserved */
        put_bits(&pbc, 1, 0); /* asvc */
        put_bits(&pbc, 3, info->substream[i].bsmod);
        put_bits(&pbc, 3, info->substream[i].acmod);
        put_bits(&pbc, 1, info->substream[i].lfeon);
        put_bits(&pbc, 3, 0); /* reserved */
        put_bits(&pbc, 4, info->substream[i].num_dep_sub);
        if (!info->substream[i].num_dep_sub) {
            put_bits(&pbc, 1, 0); /* reserved */
        } else {
            put_bits(&pbc, 9, info->substream[i].chan_loc);
        }
    }
    if (info->complexity_index_type_a) {
        put_bits(&pbc, 7, 0); /* reserved */
        put_bits(&pbc, 1, 1); // flag_eac3_extension_type_a
        put_bits(&pbc, 8, info->complexity_index_type_a);
    }
    flush_put_bits(&pbc);
    size = put_bytes_output(&pbc);

    avio_wb32(pb, size + 8);
    ffio_wfourcc(pb, "dec3");
    avio_write(pb, buf, size);

    av_free(buf);

    return size;
}

/**
 * This function writes extradata "as is".
 * Extradata must be formatted like a valid atom (with size and tag).
 */
static int mov_write_extradata_tag(AVIOContext *pb, MOVTrack *track)
{
    avio_write(pb, track->extradata[track->last_stsd_index], track->extradata_size[track->last_stsd_index]);
    return track->extradata_size[track->last_stsd_index];
}

static void put_descr(AVIOContext *pb, int tag, unsigned int size)
{
    int i = 3;
    avio_w8(pb, tag);
    for (; i > 0; i--)
        avio_w8(pb, (size >> (7 * i)) | 0x80);
    avio_w8(pb, size & 0x7F);
}

static unsigned compute_avg_bitrate(MOVTrack *track)
{
    uint64_t size = 0;
    int i;
    if (!track->track_duration)
        return 0;
    for (i = 0; i < track->entry; i++)
        size += track->cluster[i].size;
    return size * 8 * track->timescale / track->track_duration;
}

struct mpeg4_bit_rate_values {
    uint32_t buffer_size;  ///< Size of the decoding buffer for the elementary stream in bytes.
    uint32_t max_bit_rate; ///< Maximum rate in bits/second over any window of one second.
    uint32_t avg_bit_rate; ///< Average rate in bits/second over the entire presentation.
};

static struct mpeg4_bit_rate_values calculate_mpeg4_bit_rates(MOVTrack *track)
{
    const AVPacketSideData *sd = track->st ?
        av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                track->st->codecpar->nb_coded_side_data,
                                AV_PKT_DATA_CPB_PROPERTIES) : NULL;
    AVCPBProperties *props = sd ? (AVCPBProperties *)sd->data : NULL;
    struct mpeg4_bit_rate_values bit_rates = { 0 };

    bit_rates.avg_bit_rate = compute_avg_bitrate(track);
    if (!bit_rates.avg_bit_rate) {
        // if the average bit rate cannot be calculated at this point, such as
        // in the case of fragmented MP4, utilize the following values as
        // fall-back in priority order:
        //
        // 1. average bit rate property
        // 2. bit rate (usually average over the whole clip)
        // 3. maximum bit rate property

        if (props && props->avg_bitrate) {
            bit_rates.avg_bit_rate = props->avg_bitrate;
        } else if (track->par->bit_rate) {
            bit_rates.avg_bit_rate = track->par->bit_rate;
        } else if (props && props->max_bitrate) {
            bit_rates.avg_bit_rate = props->max_bitrate;
        }
    }

    // (FIXME should be max rate in any 1 sec window)
    bit_rates.max_bit_rate = FFMAX(track->par->bit_rate,
                                   bit_rates.avg_bit_rate);

    // utilize values from properties if we have them available
    if (props) {
        // no avg_bitrate signals that the track is VBR
        if (!props->avg_bitrate)
            bit_rates.avg_bit_rate = props->avg_bitrate;
        bit_rates.max_bit_rate = FFMAX(bit_rates.max_bit_rate,
                                       props->max_bitrate);
        bit_rates.buffer_size = props->buffer_size / 8;
    }

    return bit_rates;
}

static int esds_has_decoder_specific_info(enum AVCodecID codec_id)
{
    switch (codec_id) {
    case AV_CODEC_ID_AAC:
    case AV_CODEC_ID_MP4ALS:
    case AV_CODEC_ID_MPEG4:
    case AV_CODEC_ID_VORBIS:
    case AV_CODEC_ID_DVD_SUBTITLE:
        return 1;
    default:
        return 0;
    }
}

/* AudioSpecificConfig for Layer-2, ISO/IEC 14496-3 subpart 9 */
static int mp2_audio_specific_config(uint8_t *buf, int size, MOVTrack *track)
{
    const AVCodecParameters *par = track->par;
    int channels = par->ch_layout.nb_channels;
    PutBitContext pbc;
    int sfi;

    for (sfi = 0; sfi < 13; sfi++)
        if (ff_mpeg4audio_sample_rates[sfi] == par->sample_rate)
            break;

    init_put_bits(&pbc, buf, size);
    put_bits(&pbc, 5, AOT_ESCAPE);
    put_bits(&pbc, 6, AOT_L2 - 32);
    put_bits(&pbc, 4, sfi < 13 ? sfi : 15);
    if (sfi == 13)
        put_bits(&pbc, 24, par->sample_rate);
    put_bits(&pbc, 4, channels <= 2 ? channels : 0);
    put_bits(&pbc, 1, 0); // MPEG_1_2_SpecificConfig.extension
    flush_put_bits(&pbc);
    return put_bytes_output(&pbc);
}

static int mov_write_esds_tag(AVIOContext *pb, MOVTrack *track) // Basic
{
    struct mpeg4_bit_rate_values bit_rates = calculate_mpeg4_bit_rates(track);
    int64_t pos = avio_tell(pb);
    const uint8_t *dsi = track->extradata[track->last_stsd_index];
    int dsi_size = track->extradata_size[track->last_stsd_index];
    uint8_t asc[6];
    int decoder_specific_info_len;
    int mp2_asc = track->mode == MODE_MP4 && track->par->codec_id == AV_CODEC_ID_MP2;

    if (mp2_asc) {
        dsi      = asc;
        dsi_size = mp2_audio_specific_config(asc, sizeof(asc), track);
    } else if (!esds_has_decoder_specific_info(track->par->codec_id)) {
        dsi_size = 0;
    }
    decoder_specific_info_len = dsi_size ? 5 + dsi_size : 0;

    avio_wb32(pb, 0); // size
    ffio_wfourcc(pb, "esds");
    avio_wb32(pb, 0); // Version

    // ES descriptor
    put_descr(pb, 0x03, 3 + 5+13 + decoder_specific_info_len + 5+1);
    avio_wb16(pb, 0); // ES_ID as stored in the file
    avio_w8(pb, 0x00); // flags (= no flags)

    // DecoderConfig descriptor
    put_descr(pb, 0x04, 13 + decoder_specific_info_len);

    // Object type indication
    if (mp2_asc)
        avio_w8(pb, 0x40); // 14496-3, Layer-2 is signalled in the DSI
    else if ((track->par->codec_id == AV_CODEC_ID_MP2 ||
              track->par->codec_id == AV_CODEC_ID_MP3) &&
             track->par->sample_rate > 24000)
        avio_w8(pb, 0x6B); // 11172-3
    else if (track->par->codec_id == AV_CODEC_ID_MPEG2VIDEO)
        avio_w8(pb, ff_mp4_mpeg2_object_type(track->par->profile));
    else
        avio_w8(pb, ff_codec_get_tag(ff_mp4_obj_type, track->par->codec_id));

    // the following fields is made of 6 bits to identify the streamtype (4 for video, 5 for audio)
    // plus 1 bit to indicate upstream and 1 bit set to 1 (reserved)
    if (track->par->codec_id == AV_CODEC_ID_DVD_SUBTITLE)
        avio_w8(pb, (0x38 << 2) | 1); // flags (= NeroSubpicStream)
    else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO)
        avio_w8(pb, 0x15); // flags (= Audiostream)
    else
        avio_w8(pb, 0x11); // flags (= Visualstream)

    avio_wb24(pb, bit_rates.buffer_size); // Buffersize DB
    avio_wb32(pb, bit_rates.max_bit_rate); // maxbitrate
    avio_wb32(pb, bit_rates.avg_bit_rate);

    if (dsi_size) {
        // DecoderSpecific info descriptor
        put_descr(pb, 0x05, dsi_size);
        avio_write(pb, dsi, dsi_size);
    }

    // SL descriptor
    put_descr(pb, 0x06, 1);
    avio_w8(pb, 0x02);
    return update_size(pb, pos);
}

static int mov_write_wfex_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track,
                              uint32_t atom)
{
    AVCodecParameters *par = track->par;
    uint8_t *extradata = par->extradata;
    int ret, extradata_size = par->extradata_size;
    int64_t pos = avio_tell(pb);

    par->codec_tag = atom == MKTAG('w','f','e','x') ?
                     ff_codec_get_tag(ff_codec_wav_tags, par->codec_id) :
                     av_bswap32(atom) & 0xFFFF;
    par->extradata      = track->extradata[track->last_stsd_index];
    par->extradata_size = track->extradata_size[track->last_stsd_index];
    avio_wb32(pb, 0);
    avio_wl32(pb, atom);
    /* Apple rejects the extensible form. */
    ret = ff_put_wav_header(s, pb, par, FF_PUT_WAV_HEADER_SKIP_EXTENSIBLE);
    par->extradata      = extradata;
    par->extradata_size = extradata_size;
    return ret < 0 ? ret : update_size(pb, pos);
}

static int mov_write_dfla_tag(AVIOContext *pb, MOVTrack *track)
{
    int i = track->last_stsd_index;
    const uint8_t *info = ff_isom_flac_streaminfo(track->extradata[i], track->extradata_size[i]);

    return info ? ff_isom_write_dfla(pb, info) : AVERROR_INVALIDDATA;
}

static int mov_write_dops_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int channels, channel_map;
    if (track->extradata_size[track->last_stsd_index] < 19) {
        av_log(s, AV_LOG_ERROR, "invalid extradata size\n");
        return AVERROR_INVALIDDATA;
    }
    avio_wb32(pb, 0);
    if (track->mode == MODE_MOV) {
        ffio_wfourcc(pb, "wave");
        avio_write(pb, track->extradata[track->last_stsd_index],
                   track->extradata_size[track->last_stsd_index]);
        return update_size(pb, pos);
    }
    ffio_wfourcc(pb, "dOps");
    avio_w8(pb, 0); /* Version */
    /* extradata contains an Ogg OpusHead, other than byte-ordering and
       OpusHead's preceding magic/version, OpusSpecificBox is currently
       identical. */
    channels = AV_RB8(track->extradata[track->last_stsd_index] + 9);
    channel_map = AV_RB8(track->extradata[track->last_stsd_index] + 18);

    avio_w8(pb, channels); /* OuputChannelCount */
    avio_wb16(pb, AV_RL16(track->extradata[track->last_stsd_index] + 10)); /* PreSkip */
    avio_wb32(pb, AV_RL32(track->extradata[track->last_stsd_index] + 12)); /* InputSampleRate */
    avio_wb16(pb, AV_RL16(track->extradata[track->last_stsd_index] + 16)); /* OutputGain */
    avio_w8(pb, channel_map); /* ChannelMappingFamily */
    /* Write the rest of the header out without byte-swapping. */
    if (channel_map) {
        if (track->extradata_size[track->last_stsd_index] < 21 + channels) {
            av_log(s, AV_LOG_ERROR, "invalid extradata size\n");
            return AVERROR_INVALIDDATA;
        }
        avio_write(pb, track->extradata[track->last_stsd_index] + 19, 2 + channels); /* ChannelMappingTable */
    }

    return update_size(pb, pos);
}

static int mov_write_dmlp_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int length;
    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "dmlp");

    if (track->extradata_size[track->last_stsd_index] < 20) {
        av_log(s, AV_LOG_ERROR,
               "Cannot write moov atom before TrueHD packets."
               " Set the delay_moov flag to fix this.\n");
        return AVERROR(EINVAL);
    }

    length = (AV_RB16(track->extradata[track->last_stsd_index]) & 0xFFF) * 2;
    if (length < 20 || length > track->extradata_size[track->last_stsd_index])
        return AVERROR_INVALIDDATA;

    // Only TrueHD is supported
    if (AV_RB32(track->extradata[track->last_stsd_index] + 4) != 0xF8726FBA)
        return AVERROR_INVALIDDATA;

    avio_wb32(pb, AV_RB32(track->extradata[track->last_stsd_index] + 8)); /* format_info */
    avio_wb16(pb, AV_RB16(track->extradata[track->last_stsd_index] + 18) << 1); /* peak_data_rate */
    avio_wb32(pb, 0); /* reserved */

    return update_size(pb, pos);
}

static int mov_write_mhac_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int layout = 0;

    if (!track->extradata_size[track->last_stsd_index] ||
         track->extradata_size[track->last_stsd_index] > UINT16_MAX) {
        av_log(s, AV_LOG_ERROR,
               "Invalid extradata size %d for MPEGH-H stream.\n",
               track->extradata_size[track->last_stsd_index]);
        return AVERROR(EINVAL);
    }

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "mhaC");

    avio_w8(pb, 1); // ConfigurationVersion
    avio_w8(pb, track->par->profile * 5 + track->par->level);

    for (size_t i = 0; i < FF_ARRAY_ELEMS(ff_mpa_cicp_channel_layout_masks); i++) {
        if (ff_mpa_cicp_channel_layout_masks[i]) {
            AVChannelLayout ch_layout;
            av_channel_layout_from_mask(&ch_layout, ff_mpa_cicp_channel_layout_masks[i]);
            if (!av_channel_layout_compare(&track->par->ch_layout, &ch_layout)) {
                layout = i;
                break;
            }
        }
    }

    avio_w8(pb, layout);
    avio_wb16(pb, track->extradata_size[track->last_stsd_index]);
    avio_write(pb, track->extradata[track->last_stsd_index],
                   track->extradata_size[track->last_stsd_index]);

    return update_size(pb, pos);
}

static int mov_write_SA3D_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    const AVDictionaryEntry *str = av_dict_get(track->st->metadata, "SA3D", NULL, 0);
    AVChannelLayout ch_layout = { 0 };
    int64_t pos;
    int ambisonic_order, ambi_channels, non_diegetic_channels;
    int i, ret;

    if (!str)
        return 0;

    ret = av_channel_layout_from_string(&ch_layout, str->value);
    if (ret < 0) {
        if (ret == AVERROR(EINVAL)) {
invalid:
            av_log(s, AV_LOG_ERROR, "Invalid SA3D layout: \"%s\"\n", str->value);
            ret = 0;
        }
        av_channel_layout_uninit(&ch_layout);
        return ret;
    }

    if (track->st->codecpar->ch_layout.nb_channels != ch_layout.nb_channels)
        goto invalid;

    ambisonic_order = av_channel_layout_ambisonic_order(&ch_layout);
    if (ambisonic_order < 0)
        goto invalid;

    ambi_channels = (ambisonic_order + 1LL) * (ambisonic_order + 1LL);
    non_diegetic_channels = ch_layout.nb_channels - ambi_channels;
    if (non_diegetic_channels &&
        (non_diegetic_channels != 2 ||
         av_channel_layout_subset(&ch_layout, AV_CH_LAYOUT_STEREO) != AV_CH_LAYOUT_STEREO))
        goto invalid;

    av_log(s, AV_LOG_VERBOSE, "Inserting SA3D box with layout: \"%s\"\n", str->value);

    pos = avio_tell(pb);

    avio_wb32(pb, 0); // Size
    ffio_wfourcc(pb, "SA3D");
    avio_w8(pb, 0); // version
    avio_w8(pb, (!!non_diegetic_channels) << 7); // head_locked_stereo and ambisonic_type
    avio_wb32(pb, ambisonic_order); // ambisonic_order
    avio_w8(pb, 0); // ambisonic_channel_ordering
    avio_w8(pb, 0); // ambisonic_normalization
    avio_wb32(pb, ch_layout.nb_channels); // num_channels
    for (i = 0; i < ambi_channels; i++)
        avio_wb32(pb, av_channel_layout_channel_from_index(&ch_layout, i) - AV_CHAN_AMBISONIC_BASE);
    for (; i < ch_layout.nb_channels; i++)
        avio_wb32(pb, av_channel_layout_channel_from_index(&ch_layout, i) + ambi_channels);

    av_channel_layout_uninit(&ch_layout);

    return update_size(pb, pos);
}

static int mov_write_chan_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    uint32_t layout_tag, bitmap, *channel_desc;
    int64_t pos = avio_tell(pb);
    int num_desc, ret;

    if (track->multichannel_as_mono)
        return 0;

    ret = ff_mov_get_channel_layout_tag(track->par, &layout_tag,
                                        &bitmap, &channel_desc);

    if (ret < 0) {
        if (ret == AVERROR(ENOSYS)) {
            av_log(s, AV_LOG_WARNING, "not writing 'chan' tag due to "
                                      "lack of channel information\n");
            ret = 0;
        }

        return ret;
    }

    /* no predefined tag found + ch_layout in AV_CHANNEL_ORDER_NATIVE
     * but bitstream channels not actually in native order */
    if (layout_tag == MOV_CH_LAYOUT_UNKNOWN)
        return 0;

    if (layout_tag == MOV_CH_LAYOUT_MONO && track->mono_as_fc > 0) {
        av_assert0(!channel_desc);
        channel_desc = av_malloc(sizeof(*channel_desc));
        if (!channel_desc)
            return AVERROR(ENOMEM);

        layout_tag = 0;
        bitmap = 0;
        *channel_desc = 3; // channel label "Center"
    }

    num_desc = layout_tag ? 0 : track->par->ch_layout.nb_channels;

    avio_wb32(pb, 0);           // Size
    ffio_wfourcc(pb, "chan");   // Type
    avio_w8(pb, 0);             // Version
    avio_wb24(pb, 0);           // Flags
    avio_wb32(pb, layout_tag);  // mChannelLayoutTag
    avio_wb32(pb, bitmap);      // mChannelBitmap
    avio_wb32(pb, num_desc);    // mNumberChannelDescriptions

    for (int i = 0; i < num_desc; i++) {
        avio_wb32(pb, channel_desc[i]); // mChannelLabel
        avio_wb32(pb, 0);               // mChannelFlags
        avio_wl32(pb, 0);               // mCoordinates[0]
        avio_wl32(pb, 0);               // mCoordinates[1]
        avio_wl32(pb, 0);               // mCoordinates[2]
    }

    av_free(channel_desc);

    return update_size(pb, pos);
}

static int mov_write_wave_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track, int lpcm_flags)
{
    int64_t pos = avio_tell(pb);
    int ret = 0;

    avio_wb32(pb, 0);     /* size */
    ffio_wfourcc(pb, "wave");

    if (track->par->codec_id == AV_CODEC_ID_FLAC) {
        int ret = mov_write_dfla_tag(pb, track);
        return ret < 0 ? ret : update_size(pb, pos);
    }

    if (track->par->codec_id == AV_CODEC_ID_QDMC ||
        track->par->codec_id == AV_CODEC_ID_QDM2 ||
        track->par->codec_id == AV_CODEC_ID_VORBIS) {
        /* Extradata already contains the complete wave atom payload. */
        mov_write_extradata_tag(pb, track);
        return update_size(pb, pos);
    }

    avio_wb32(pb, 12);    /* size */
    ffio_wfourcc(pb, "frma");
    avio_wl32(pb, track->tag);

    if (track->par->codec_id == AV_CODEC_ID_AAC) {
        avio_wb32(pb, 12); /* size */
        ffio_wfourcc(pb, "mp4a");
        avio_wb32(pb, 0);
    }
    if (lpcm_flags) {
        avio_wb32(pb, 10);
        ffio_wfourcc(pb, "enda");
        avio_wb16(pb, !(lpcm_flags & 2)); /* little endian */
    } else
        ret = mov_write_audio_config(s, pb, track);
    if (ret < 0)
        return ret;

    avio_wb32(pb, 8);     /* size */
    avio_wb32(pb, 0);     /* null tag */

    return update_size(pb, pos);
}

static int mov_write_dvc1_structs(MOVTrack *track, uint8_t *buf)
{
    uint8_t *unescaped;
    const uint8_t *start, *next, *end = track->extradata[track->last_stsd_index] +
                                        track->extradata_size[track->last_stsd_index];
    int unescaped_size, seq_found = 0;
    int level = 0, interlace = 0;
    int packet_seq   = track->vc1_info.packet_seq;
    int packet_entry = track->vc1_info.packet_entry;
    int slices       = track->vc1_info.slices;
    PutBitContext pbc;

    if (track->start_dts == AV_NOPTS_VALUE) {
        /* No packets written yet, vc1_info isn't authoritative yet. */
        /* Assume inline sequence and entry headers. */
        packet_seq = packet_entry = 1;
        av_log(NULL, AV_LOG_WARNING,
               "moov atom written before any packets, unable to write correct "
               "dvc1 atom. Set the delay_moov flag to fix this.\n");
    }

    unescaped = av_mallocz(track->extradata_size[track->last_stsd_index] + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!unescaped)
        return AVERROR(ENOMEM);
    start = find_next_marker(track->extradata[track->last_stsd_index], end);
    for (next = start; next < end; start = next) {
        GetBitContext gb;
        int size;
        next = find_next_marker(start + 4, end);
        size = next - start - 4;
        if (size <= 0)
            continue;
        unescaped_size = vc1_unescape_buffer(start + 4, size, unescaped);
        init_get_bits(&gb, unescaped, 8 * unescaped_size);
        if (AV_RB32(start) == VC1_CODE_SEQHDR) {
            int profile = get_bits(&gb, 2);
            if (profile != PROFILE_ADVANCED) {
                av_free(unescaped);
                return AVERROR(ENOSYS);
            }
            seq_found = 1;
            level = get_bits(&gb, 3);
            /* chromaformat, frmrtq_postproc, bitrtq_postproc, postprocflag,
             * width, height */
            skip_bits_long(&gb, 2 + 3 + 5 + 1 + 2*12);
            skip_bits(&gb, 1); /* broadcast */
            interlace = get_bits1(&gb);
            skip_bits(&gb, 4); /* tfcntrflag, finterpflag, reserved, psf */
        }
    }
    if (!seq_found) {
        av_free(unescaped);
        return AVERROR(ENOSYS);
    }

    init_put_bits(&pbc, buf, 7);
    /* VC1DecSpecStruc */
    put_bits(&pbc, 4, 12); /* profile - advanced */
    put_bits(&pbc, 3, level);
    put_bits(&pbc, 1, 0); /* reserved */
    /* VC1AdvDecSpecStruc */
    put_bits(&pbc, 3, level);
    put_bits(&pbc, 1, 0); /* cbr */
    put_bits(&pbc, 6, 0); /* reserved */
    put_bits(&pbc, 1, !interlace); /* no interlace */
    put_bits(&pbc, 1, !packet_seq); /* no multiple seq */
    put_bits(&pbc, 1, !packet_entry); /* no multiple entry */
    put_bits(&pbc, 1, !slices); /* no slice code */
    put_bits(&pbc, 1, 0); /* no bframe */
    put_bits(&pbc, 1, 0); /* reserved */

    /* framerate */
    if (track->st->avg_frame_rate.num > 0 && track->st->avg_frame_rate.den > 0)
        put_bits32(&pbc, track->st->avg_frame_rate.num / track->st->avg_frame_rate.den);
    else
        put_bits32(&pbc, 0xffffffff);

    flush_put_bits(&pbc);

    av_free(unescaped);

    return 0;
}

static int mov_write_dvc1_tag(AVIOContext *pb, MOVTrack *track)
{
    uint8_t buf[7] = { 0 };
    int ret;

    if ((ret = mov_write_dvc1_structs(track, buf)) < 0)
        return ret;

    avio_wb32(pb, track->extradata_size[track->last_stsd_index] + 8 + sizeof(buf));
    ffio_wfourcc(pb, "dvc1");
    avio_write(pb, buf, sizeof(buf));
    avio_write(pb, track->extradata[track->last_stsd_index],
               track->extradata_size[track->last_stsd_index]);

    return 0;
}

static int mov_write_glbl_tag(AVIOContext *pb, MOVTrack *track)
{
    avio_wb32(pb, track->extradata_size[track->last_stsd_index] + 8);
    ffio_wfourcc(pb, "glbl");
    avio_write(pb, track->extradata[track->last_stsd_index],
               track->extradata_size[track->last_stsd_index]);
    return 8 + track->extradata_size[track->last_stsd_index];
}

/**
 * Compute flags for 'lpcm' tag.
 * See CoreAudioTypes and AudioStreamBasicDescription at Apple.
 */
static int mov_get_lpcm_flags(enum AVCodecID codec_id)
{
    switch (codec_id) {
    case AV_CODEC_ID_PCM_F32BE:
    case AV_CODEC_ID_PCM_F64BE:
        return 11;
    case AV_CODEC_ID_PCM_F32LE:
    case AV_CODEC_ID_PCM_F64LE:
        return 9;
    case AV_CODEC_ID_PCM_U8:
        return 10;
    case AV_CODEC_ID_PCM_S16BE:
    case AV_CODEC_ID_PCM_S24BE:
    case AV_CODEC_ID_PCM_S32BE:
        return 14;
    case AV_CODEC_ID_PCM_S8:
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S24LE:
    case AV_CODEC_ID_PCM_S32LE:
        return 12;
    default:
        return 0;
    }
}

static int64_t mov_sample_cts(const MOVMuxContext *mov, const MOVIentry *sample)
{
    /* Version 0 of ctts and trun stores composition offsets as unsigned. */
    if (mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
        return sample->cts;
    return (uint32_t)sample->cts;
}

/* DTS at which the next sample of the track starts. */
static int64_t mov_track_end_dts(const MOVTrack *track)
{
    return av_sat_add64(track->start_dts, track->track_duration);
}

/* Presentation time at which the fragment being written starts in an index:
 * an edit list cuts what is before zero. */
static int64_t mov_fragment_start(const MOVTrack *track)
{
    return FFMAX(av_sat_add64(track->cluster[0].dts, track->cluster[0].cts), 0);
}

/**
 * Presentation time of the fragment's first sample, as tfdt, trun and the
 * edit list give it. ISMV times are absolute.
 */
static int64_t mov_fragment_time(const MOVMuxContext *mov, const MOVTrack *track)
{
    if (mov->mode == MODE_ISM || track->has_editlist)
        return FFMAX(mov_fragment_start(track) - track->movie_origin, 0);
    return FFMAX(track->cluster[0].dts - track->start_dts + track->cluster[0].cts, 0);
}

static int get_cluster_duration(MOVTrack *track, int cluster_idx)
{
    int64_t next_dts;

    if (cluster_idx >= track->entry)
        return 0;

    if (cluster_idx + 1 == track->entry)
        next_dts = mov_track_end_dts(track);
    else
        next_dts = track->cluster[cluster_idx + 1].dts;

    next_dts -= track->cluster[cluster_idx].dts;

    av_assert0(next_dts >= 0);
    av_assert0(next_dts <= INT_MAX);

    return next_dts;
}

static int mov_uses_sound_description_v2(const MOVTrack *track)
{
    return mov_indexes_audio_blocks(track) ||
           track->par->sample_rate > UINT16_MAX ||
           track->par->ch_layout.nb_channels > 2;
}

static int mov_write_btrt_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    struct mpeg4_bit_rate_values bit_rates = calculate_mpeg4_bit_rates(track);
    if (!bit_rates.max_bit_rate && !bit_rates.avg_bit_rate &&
        !bit_rates.buffer_size)
        // no useful data to be written, skip
        return 0;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "btrt");

    avio_wb32(pb, bit_rates.buffer_size);
    avio_wb32(pb, bit_rates.max_bit_rate);
    avio_wb32(pb, bit_rates.avg_bit_rate);

    return update_size(pb, pos);
}

static int mov_write_chnl_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int config = 0;
    int ret;
    uint8_t *speaker_pos = NULL;
    const AVChannelLayout *layout = &track->par->ch_layout;

    ret = ff_mov_get_channel_config_from_layout(layout, &config);
    if (ret || !config) {
        config = 0;
        speaker_pos = av_malloc(layout->nb_channels);
        if (!speaker_pos)
            return AVERROR(ENOMEM);
        ret = ff_mov_get_channel_positions_from_layout(layout,
                speaker_pos, layout->nb_channels);
        if (ret) {
            char buf[128] = {0};

            av_freep(&speaker_pos);
            av_channel_layout_describe(layout, buf, sizeof(buf));
            av_log(s, AV_LOG_ERROR, "unsupported channel layout %s\n", buf);
            return ret;
        }
    }

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "chnl");
    avio_wb32(pb, 0); /* version & flags */

    avio_w8(pb, 1); /* stream_structure */
    avio_w8(pb, config);
    if (config) {
        avio_wb64(pb, 0);
    } else {
        avio_write(pb, speaker_pos, layout->nb_channels);
        av_freep(&speaker_pos);
    }

    return update_size(pb, pos);
}

static int mov_write_pcmc_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int format_flags;
    int sample_size;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "pcmC");
    avio_wb32(pb, 0); /* version & flags */

    /* 0x01: indicates little-endian format */
    format_flags = (track->par->codec_id == AV_CODEC_ID_PCM_F32LE ||
                    track->par->codec_id == AV_CODEC_ID_PCM_F64LE ||
                    track->par->codec_id == AV_CODEC_ID_PCM_S16LE ||
                    track->par->codec_id == AV_CODEC_ID_PCM_S24LE ||
                    track->par->codec_id == AV_CODEC_ID_PCM_S32LE);
    avio_w8(pb, format_flags);
    sample_size = track->par->bits_per_raw_sample;
    if (!sample_size)
        sample_size = av_get_exact_bits_per_sample(track->par->codec_id);
    av_assert0(sample_size);
    avio_w8(pb, sample_size);

    return update_size(pb, pos);
}

static int mov_write_srat_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "srat");
    avio_wb32(pb, 0); /* version & flags */

    avio_wb32(pb, track->par->sample_rate);

    return update_size(pb, pos);
}

static int mov_has_ms_audio_tag(const MOVTrack *track)
{
    return (track->tag & 0xFFFF) == MKTAG('m','s',0,0);
}

static int mov_write_audio_config(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
#if CONFIG_IAMFENC
    if (track->tag == MKTAG('i','a','m','f'))
        return mov_write_iacb_tag(s, pb, track);
#endif
    if (track->tag == MKTAG('m','p','4','a') ||
        (track->mode == MODE_MOV && track->par->codec_id == AV_CODEC_ID_AAC))
        return mov_write_esds_tag(pb, track);
    if (mov_has_ms_audio_tag(track))
        return mov_write_wfex_tag(s, pb, track, track->tag);
    switch (track->par->codec_id) {
    case AV_CODEC_ID_AMR_NB:
    case AV_CODEC_ID_AMR_WB:
        return ff_amr_write_config_atom(pb, track->par->codec_id, track->mode == MODE_MOV);
    case AV_CODEC_ID_AC3:            return mov_write_ac3_tag(s, pb, track);
    case AV_CODEC_ID_EAC3:           return mov_write_eac3_tag(s, pb, track);
    case AV_CODEC_ID_ALAC:           return mov_write_extradata_tag(pb, track);
    case AV_CODEC_ID_WMAV2:
    case AV_CODEC_ID_WMAPRO:
        return mov_write_wfex_tag(s, pb, track, MKTAG('w','f','e','x'));
    case AV_CODEC_ID_FLAC:           return mov_write_dfla_tag(pb, track);
    case AV_CODEC_ID_OPUS:           return mov_write_dops_tag(s, pb, track);
    case AV_CODEC_ID_TRUEHD:         return mov_write_dmlp_tag(s, pb, track);
    case AV_CODEC_ID_MPEGH_3D_AUDIO: return mov_write_mhac_tag(s, pb, track);
    }
    if (track->tag == MOV_MP4_IPCM_TAG || track->tag == MOV_MP4_FPCM_TAG) {
        int ret;
        if (track->par->sample_rate > UINT16_MAX)
            mov_write_srat_tag(pb, track);
        if (track->par->ch_layout.nb_channels > 1 && (ret = mov_write_chnl_tag(s, pb, track)) < 0)
            return ret;
        return mov_write_pcmc_tag(s, pb, track);
    }
    if (track->extradata_size[track->last_stsd_index] &&
        (track->mode != MODE_MP4 || track->par->codec_id != AV_CODEC_ID_MP3))
        return mov_write_glbl_tag(pb, track);
    return 0;
}

static int mov_write_audio_tag(AVFormatContext *s, AVIOContext *pb, MOVMuxContext *mov, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int version = 0;
    uint32_t tag = track->tag;
    int channels = track->par->ch_layout.nb_channels;
    int frame_size = track->par->frame_size;
    int lpcm_flags = mov_get_lpcm_flags(track->par->codec_id);
    int wide_pcm = lpcm_flags && av_get_bits_per_sample(track->par->codec_id) > 16;
    int blocks = mov_has_audio_blocks(track);
    int depth = 16;
    int ret = 0;

    if (track->mode == MODE_MOV) {
        if (mov_uses_sound_description_v2(track)) {
            if (lpcm_flags)
                tag = AV_RL32("lpcm");
            version = 2;
        } else if (!track->sample_size || blocks || wide_pcm) {
            version = 1;
        }

        if (!track->sample_size) {
            AVCodecParameters desc = *track->par;
            desc.extradata      = track->extradata[track->last_stsd_index];
            desc.extradata_size = track->extradata_size[track->last_stsd_index];
            frame_size = ff_mov_packet_samples(&desc, NULL, NULL);
            /* Version 2 only describes a constant duration. */
            for (int i = 0; version == 2 && i < FFMAX(track->entry, 1); i++)
                if (get_cluster_duration(track, i) != frame_size)
                    frame_size = 0;
        }
    } else if (track->mode == MODE_MP4) {
        if (track->par->sample_rate > UINT16_MAX &&
            (tag == MOV_MP4_IPCM_TAG || tag == MOV_MP4_FPCM_TAG))
            version = 1;
    }

    avio_wb32(pb, 0); /* size */
    if (mov->encryption_scheme != MOV_ENC_NONE) {
        ffio_wfourcc(pb, "enca");
    } else {
        avio_wl32(pb, tag); // store it byteswapped
    }
    avio_wb32(pb, 0); /* Reserved */
    avio_wb16(pb, 0); /* Reserved */
    avio_wb16(pb, 1); /* Data-reference index, XXX  == 1 */

    /* SoundDescription */
    avio_wb16(pb, version); /* Version */
    avio_wb16(pb, 0); /* Revision level */
    avio_wb32(pb, 0); /* Reserved */

    if (version == 2) {
        avio_wb16(pb, 3);
        avio_wb16(pb, 16);
        avio_wb16(pb, 0xfffe);
        avio_wb16(pb, 0);
        avio_wb32(pb, 0x00010000);
        avio_wb32(pb, 72);
        avio_wb64(pb, av_double2int(track->par->sample_rate));
        avio_wb32(pb, track->par->ch_layout.nb_channels);
        avio_wb32(pb, 0x7F000000);
        /* constBitsPerChannel: keep the PCM depth, including 8 for A-law and mu-law */
        if (track->par->codec_id >= AV_CODEC_ID_PCM_S16LE &&
            track->par->codec_id <  AV_CODEC_ID_ADPCM_IMA_QT)
            avio_wb32(pb, av_get_bits_per_sample(track->par->codec_id));
        else
            avio_wb32(pb, 0);
        avio_wb32(pb, lpcm_flags);
        avio_wb32(pb, track->sample_size);
        avio_wb32(pb, frame_size);
    } else {
        unsigned sample_rate = track->par->sample_rate;

        if (track->mode == MODE_MOV) {
            avio_wb16(pb, track->par->ch_layout.nb_channels);
            if (track->par->codec_id == AV_CODEC_ID_PCM_U8 ||
                track->par->codec_id == AV_CODEC_ID_PCM_S8 ||
                (blocks && track->par->bits_per_coded_sample == 8))
                depth = 8;
            avio_wb16(pb, depth);
            avio_wb16(pb, !track->sample_size ? -2 : blocks ? -1 : 0); /* compression ID */
        } else { /* reserved for mp4/3gp */
            if (track->tag == MKTAG('i', 'a', 'm', 'f'))
                avio_wb16(pb, 0);
            else if (track->par->codec_id == AV_CODEC_ID_AMR_NB ||
                     track->par->codec_id == AV_CODEC_ID_AMR_WB)
                avio_wb16(pb, 2); /* reserved, 3GPP TS 26.244, 6.5 */
            else
                avio_wb16(pb, track->par->ch_layout.nb_channels);
            if (track->par->codec_id == AV_CODEC_ID_FLAC ||
                track->par->codec_id == AV_CODEC_ID_ALAC) {
                avio_wb16(pb, track->par->bits_per_raw_sample);
            } else {
                avio_wb16(pb, 16);
            }
            avio_wb16(pb, 0);

            while (sample_rate > UINT16_MAX)
                sample_rate >>= 1;
        }

        avio_wb16(pb, 0); /* packet size (= 0) */
        if (track->tag == MKTAG('i','a','m','f'))
            avio_wb16(pb, 0); /* samplerate must be 0 for IAMF */
        else if (track->par->codec_id == AV_CODEC_ID_OPUS)
            avio_wb16(pb, OPUS_TIMESTAMP_RATE);
        else if (track->par->codec_id == AV_CODEC_ID_TRUEHD)
            avio_wb32(pb, track->par->sample_rate);
        else
            avio_wb16(pb, sample_rate);

        if (track->par->codec_id != AV_CODEC_ID_TRUEHD)
            avio_wb16(pb, 0); /* Reserved */
    }

    if (track->mode == MODE_MOV && version == 1) { /* SoundDescription V1 extended info */
        avio_wb32(pb, frame_size); /* Samples per packet */
        avio_wb32(pb, channels ? track->sample_size / channels : 0); /* Bytes per packet */
        avio_wb32(pb, track->sample_size); /* Bytes per frame */
        avio_wb32(pb, depth / 8); /* Bytes per sample */
    }

    if (track->mode == MODE_MOV &&
        (track->par->codec_id == AV_CODEC_ID_AAC           ||
         track->par->codec_id == AV_CODEC_ID_AC3           ||
         track->par->codec_id == AV_CODEC_ID_EAC3          ||
         track->par->codec_id == AV_CODEC_ID_AMR_NB        ||
         track->par->codec_id == AV_CODEC_ID_AMR_WB        ||
         track->par->codec_id == AV_CODEC_ID_ALAC          ||
         mov_has_ms_audio_tag(track)                       ||
         track->par->codec_id == AV_CODEC_ID_FLAC          ||
         track->par->codec_id == AV_CODEC_ID_QDM2          ||
         track->par->codec_id == AV_CODEC_ID_QDMC          ||
         track->par->codec_id == AV_CODEC_ID_VORBIS        ||
         (wide_pcm && version == 1)))
        ret = mov_write_wave_tag(s, pb, track, lpcm_flags);
    else
        ret = mov_write_audio_config(s, pb, track);

    if (ret < 0)
        return ret;

    if (track->mode == MODE_MP4 && track->par->codec_type == AVMEDIA_TYPE_AUDIO
            && ((ret = mov_write_SA3D_tag(s, pb, track)) < 0)) {
        return ret;
    }

    if (track->mode == MODE_MOV && track->par->codec_type == AVMEDIA_TYPE_AUDIO
            && ((ret = mov_write_chan_tag(s, pb, track)) < 0)) {
        return ret;
    }

    if (mov->encryption_scheme != MOV_ENC_NONE
            && ((ret = ff_mov_cenc_write_sinf_tag(track, pb, mov->encryption_kid)) < 0)) {
        return ret;
    }

    if (mov->write_btrt &&
            ((ret = mov_write_btrt_tag(pb, track)) < 0))
        return ret;

    if (track->mode == MODE_MP4)
        track->entry_version = version;

    ret = update_size(pb, pos);
    return ret;
}

static int mov_write_d263_tag(AVIOContext *pb)
{
    avio_wb32(pb, 0xf); /* size */
    ffio_wfourcc(pb, "d263");
    ffio_wfourcc(pb, "FFMP");
    avio_w8(pb, 0); /* decoder version */
    /* FIXME use AVCodecContext level/profile, when encoder will set values */
    avio_w8(pb, 0xa); /* level */
    avio_w8(pb, 0); /* profile */
    return 0xf;
}

static int mov_write_av1c_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "av1C");
    ff_isom_write_av1c(pb, track->extradata[track->last_stsd_index],
                       track->extradata_size[track->last_stsd_index], track->mode != MODE_AVIF);
    return update_size(pb, pos);
}

static int mov_write_avcc_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "avcC");
    ff_isom_write_avcc(pb, track->extradata[track->last_stsd_index],
                       track->extradata_size[track->last_stsd_index]);
    return update_size(pb, pos);
}

/* AVS3 Intelligent Media Coding
 * Information Technology - Intelligent Media Coding
 * Part 6: Intelligent Media Format
 */
static int mov_write_av3c(AVIOContext *pb, const uint8_t *data, int len)
{
    if (len < 4)
        return AVERROR_INVALIDDATA;

    if (data[0] == 1) {
        // In Avs3DecoderConfigurationRecord format
        avio_write(pb, data, len);
        return 0;
    }

    avio_w8(pb, 1);             // version
    avio_wb16(pb, len);         // sequence_header_length
    avio_write(pb, data, len);  // sequence_header
    avio_w8(pb, 0xFC);          // Only support library_dependency_idc = 0

    return 0;
}

static int mov_write_av3c_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "av3c");
    mov_write_av3c(pb, track->extradata[track->last_stsd_index],
                   track->extradata_size[track->last_stsd_index]);
    return update_size(pb, pos);
}

static int mov_write_vpcc_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "vpcC");
    ff_isom_write_vpcc(s, pb, track->extradata[track->last_stsd_index],
                       track->extradata_size[track->last_stsd_index], track->par);
    return update_size(pb, pos);
}

static int mov_write_hvcc_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "hvcC");
    if (track->tag == MKTAG('h','v','c','1'))
        ff_isom_write_hvcc(pb, track->extradata[track->last_stsd_index],
                           track->extradata_size[track->last_stsd_index], 1, s);
    else
        ff_isom_write_hvcc(pb, track->extradata[track->last_stsd_index],
                           track->extradata_size[track->last_stsd_index], 0, s);
    return update_size(pb, pos);
}

static int mov_write_lhvc_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int ret;

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "lhvC");
    if (track->tag == MKTAG('h','v','c','1'))
        ret = ff_isom_write_lhvc(pb, track->extradata[track->last_stsd_index],
                                 track->extradata_size[track->last_stsd_index], 1, s);
    else
        ret = ff_isom_write_lhvc(pb, track->extradata[track->last_stsd_index],
                                 track->extradata_size[track->last_stsd_index], 0, s);

    if (ret < 0) {
        avio_seek(pb, pos, SEEK_SET);
        return ret;
    }

    return update_size(pb, pos);
}

static int mov_write_evcc_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "evcC");

    if (track->tag == MKTAG('e','v','c','1'))
        ff_isom_write_evcc(pb, track->extradata[track->last_stsd_index],
                           track->extradata_size[track->last_stsd_index], 1);
    else
        ff_isom_write_evcc(pb, track->extradata[track->last_stsd_index],
                           track->extradata_size[track->last_stsd_index], 0);

    return update_size(pb, pos);
}

static int mov_write_lvcc_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "lvcC");

    ff_isom_write_lvcc(pb, track->extradata[track->last_stsd_index],
                       track->extradata_size[track->last_stsd_index], s);

    return update_size(pb, pos);
}

static int mov_write_vvcc_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "vvcC");

    avio_w8  (pb, 0); /* version */
    avio_wb24(pb, 0); /* flags */

    if (track->tag == MKTAG('v','v','c','1'))
        ff_isom_write_vvcc(pb, track->extradata[track->last_stsd_index],
                           track->extradata_size[track->last_stsd_index], 1);
    else
        ff_isom_write_vvcc(pb, track->extradata[track->last_stsd_index],
                           track->extradata_size[track->last_stsd_index], 0);
    return update_size(pb, pos);
}

static int mov_write_apvc_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "apvC");

    avio_w8  (pb, 0); /* version */
    avio_wb24(pb, 0); /* flags */

    ff_isom_write_apvc(pb, track->apv, s);

    return update_size(pb, pos);
}

/* also used by all avid codecs (dv, imx, meridien) and their variants */
/* https://community.avid.com/forums/t/136517.aspx */
static int mov_write_avid_tag(AVIOContext *pb, MOVTrack *track)
{
    int interlaced;
    int cid;
    int display_width = track->par->width;
    const uint8_t *extradata;

    /* the header fields read below go up to offset 0x2C */
    if (track->extradata[track->last_stsd_index] && track->extradata_size[track->last_stsd_index] > 0x2C) {
        if (ff_dnxhd_parse_header_prefix(track->extradata[track->last_stsd_index]) != 0) {
            /* looks like a DNxHD bit stream */
            extradata = track->extradata[track->last_stsd_index];
        } else {
            av_log(NULL, AV_LOG_WARNING, "Could not locate DNxHD bit stream in vos_data\n");
            return 0;
        }
    } else {
        av_log(NULL, AV_LOG_WARNING, "Could not locate DNxHD bit stream, vos_data too small\n");
        return 0;
    }

    cid = AV_RB32(extradata + 0x28);

    avio_wb32(pb, 24); /* size */
    ffio_wfourcc(pb, "ACLR");
    ffio_wfourcc(pb, "ACLR");
    ffio_wfourcc(pb, "0001");
    // 1: CCIR (supercolors will be dropped, 16 will be displayed as black)
    // 2: FullRange (0 will be displayed as black, 16 will be displayed as dark grey)
    if (track->par->color_range == AVCOL_RANGE_MPEG || /* Legal range (16-235) */
        track->par->color_range == AVCOL_RANGE_UNSPECIFIED) {
        avio_wb32(pb, 1);
    } else {
        avio_wb32(pb, 2);
    }
    avio_wb32(pb, 0); /* reserved */

    if (track->tag == MKTAG('A','V','d','h')) {
        int alp = extradata[0x07] & 1;
        int pma = (extradata[0x07] >> 2) & 1;
        int sbd = (extradata[0x21] >> 5) & 3;
        int ssc = (extradata[0x2C] >> 5) & 3;
        int clv = (extradata[0x2C] >> 1) & 3;
        int clf = extradata[0x2C] & 1;

        avio_wb32(pb, 32);
        ffio_wfourcc(pb, "ADHR");
        ffio_wfourcc(pb, "0001");
        avio_wb32(pb, cid); // Compression ID
        // 0: 4:2:2 Sub Sampling
        // 1: 4:2:0 Sub Sampling
        // 2: 4:4:4 Sub Sampling
        avio_wb32(pb, ssc); // Sub Sampling Control
        // 1:  8-bits per sample
        // 2: 10-bits per sample
        // 3: 12-bits per sample
        avio_wb32(pb, sbd); // Sample Bit Depth
        // 0:  Bitstream is encoded using the YCBCR format rules and tables
        // 1:  Bitstream is encoded using the RGB format rules and tables – only Compression IDs 1256, 1270
        avio_wb16(pb, clf); // Color Format
        // 0: ITU-R BT.709
        // 1: ITU-R BT.2020
        // 2: ITU-R BT.2020 C
        // 3: Out-of-band
        avio_wb16(pb, clv); // Color Volume
        // 0: Alpha channel not present
        // 1: Alpha channel present
        avio_wb16(pb, alp); // Alpha Present
        // 0: Alpha has not been applied to video channels
        // 1: Alpha has been applied to the video channels prior to encoding
        avio_wb16(pb, pma); // Pre-Multiplied Alpha
        return 0;
    }

    interlaced = extradata[5] & 2;

    avio_wb32(pb, 24); /* size */
    ffio_wfourcc(pb, "APRG");
    ffio_wfourcc(pb, "APRG");
    ffio_wfourcc(pb, "0001");
    // 1 for progressive or 2 for interlaced
    if (interlaced)
        avio_wb32(pb, 2);
    else
        avio_wb32(pb, 1);
    avio_wb32(pb, 0); /* reserved */

    avio_wb32(pb, 120); /* size */
    ffio_wfourcc(pb, "ARES");
    ffio_wfourcc(pb, "ARES");
    ffio_wfourcc(pb, "0001");
    avio_wb32(pb, cid); /* cid */
    if (   track->par->sample_aspect_ratio.num > 0
        && track->par->sample_aspect_ratio.den > 0)
        display_width = display_width * track->par->sample_aspect_ratio.num / track->par->sample_aspect_ratio.den;
    avio_wb32(pb, display_width); // field width
    if (interlaced) {
        avio_wb32(pb, track->par->height / 2); // field height
        avio_wb32(pb, 2); // num fields
        avio_wb32(pb, 0); // num black lines (must be 0)
        // 4: HD1080i
        // 5: HD1080P
        // 6: HD720P
        avio_wb32(pb, 4); // video format
    } else {
        avio_wb32(pb, track->par->height);
        avio_wb32(pb, 1); // num fields
        avio_wb32(pb, 0);
        if (track->par->height == 1080)
            avio_wb32(pb, 5);
        else
            avio_wb32(pb, 6);
    }
    /* padding */
    ffio_fill(pb, 0, 10 * 8);

    return 0;
}

static int mov_write_dpxe_tag(AVIOContext *pb, MOVTrack *track)
{
    avio_wb32(pb, 12);
    ffio_wfourcc(pb, "DpxE");
    if (track->extradata_size[track->last_stsd_index] >= 12 &&
        !memcmp(&track->extradata[track->last_stsd_index][4], "DpxE", 4)) {
        avio_wb32(pb, track->extradata[track->last_stsd_index][11]);
    } else {
        avio_wb32(pb, 1);
    }
    return 0;
}

static int mov_is_dv_720_tag(unsigned tag)
{
    return tag == MKTAG('d','v','h','q') ||
           tag == MKTAG('d','v','h','p') ||
           tag == MKTAG('d','v','h','4');
}

static int mov_get_dv_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag, rate_50hz;
    /* The coded DV system can differ from the presentation frame rate. */
    AVRational rate = track->par->framerate;
    int coded_rate = rate.num && rate.den;
    int64_t fps;
    int progressive = track->par->field_order == AV_FIELD_PROGRESSIVE;

    if (!coded_rate)
        rate = track->st->avg_frame_rate;
    if (!rate.num || !rate.den)
        rate = av_inv_q(track->st->time_base);
    /* average frame rates may be slightly off */
    fps = rate.den > 0 ? av_rescale(rate.num, 1, rate.den) : 0;
    rate_50hz = fps == 25 || fps == 50;

    /* the 1080-line bitstream does not signal progressive frames */
    if (track->par->field_order == AV_FIELD_UNKNOWN)
        progressive = track->par->codec_tag == MKTAG('d','v','h','2') ||
                      track->par->codec_tag == MKTAG('d','v','h','3');

    if (track->par->width == 720) { /* SD */
        if (track->par->height == 480) { /* NTSC */
            if  (track->par->format == AV_PIX_FMT_YUV422P) tag = MKTAG('d','v','5','n');
            else                                            tag = MKTAG('d','v','c',' ');
       }else if (track->par->format == AV_PIX_FMT_YUV422P) tag = MKTAG('d','v','5','p');
        else if (track->par->format == AV_PIX_FMT_YUV420P) tag = MKTAG('d','v','c','p');
        else                                                tag = MKTAG('d','v','p','p');
    } else if (track->par->height == 720) { /* HD 720 line */
        if (!coded_rate && mov_is_dv_720_tag(track->par->codec_tag))
            tag = track->par->codec_tag;
        else if (rate_50hz)                                 tag = MKTAG('d','v','h','q');
        else                                                tag = MKTAG('d','v','h','p');
    } else if (track->par->height == 1080) { /* HD 1080 line */
        if  (track->par->width == 1440 ||
             (track->par->width != 1280 && rate_50hz))
            tag = progressive ? MKTAG('d','v','h','2') : MKTAG('d','v','h','5');
        else
            tag = progressive ? MKTAG('d','v','h','3') : MKTAG('d','v','h','6');
    } else {
        av_log(s, AV_LOG_ERROR, "unsupported height for dv codec\n");
        return 0;
    }

    return tag;
}

static int defined_frame_rate(AVFormatContext *s, AVStream *st)
{
    AVRational rational_framerate = st->avg_frame_rate;
    int rate = 0;
    if (rational_framerate.den != 0)
        rate = av_q2d(rational_framerate);
    return rate;
}

static int mov_get_mpeg2_xdcam_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag = track->par->codec_tag;
    int interlaced = track->par->field_order > AV_FIELD_PROGRESSIVE;
    AVStream *st = track->st;
    int rate = defined_frame_rate(s, st);

    if (!tag)
        tag = ff_codec_get_tag(ff_codec_movvideo_tags, AV_CODEC_ID_MPEG2VIDEO); //fallback tag

    if (track->par->format == AV_PIX_FMT_YUV420P) {
        if (track->par->width == 1280 && track->par->height == 720) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('x','d','v','4');
                else if (rate == 25) tag = MKTAG('x','d','v','5');
                else if (rate == 30) tag = MKTAG('x','d','v','1');
                else if (rate == 50) tag = MKTAG('x','d','v','a');
                else if (rate == 60) tag = MKTAG('x','d','v','9');
            }
        } else if (track->par->width == 1440 && track->par->height == 1080) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('x','d','v','6');
                else if (rate == 25) tag = MKTAG('x','d','v','7');
                else if (rate == 30) tag = MKTAG('x','d','v','8');
            } else {
                if      (rate == 25) tag = MKTAG('x','d','v','3');
                else if (rate == 30) tag = MKTAG('x','d','v','2');
            }
        } else if (track->par->width == 1920 && track->par->height == 1080) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('x','d','v','d');
                else if (rate == 25) tag = MKTAG('x','d','v','e');
                else if (rate == 30) tag = MKTAG('x','d','v','f');
            } else {
                if      (rate == 25) tag = MKTAG('x','d','v','c');
                else if (rate == 30) tag = MKTAG('x','d','v','b');
            }
        }
    } else if (track->par->format == AV_PIX_FMT_YUV422P) {
        if (track->par->width == 1280 && track->par->height == 720) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('x','d','5','4');
                else if (rate == 25) tag = MKTAG('x','d','5','5');
                else if (rate == 30) tag = MKTAG('x','d','5','1');
                else if (rate == 50) tag = MKTAG('x','d','5','a');
                else if (rate == 60) tag = MKTAG('x','d','5','9');
            }
        } else if (track->par->width == 1920 && track->par->height == 1080) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('x','d','5','d');
                else if (rate == 25) tag = MKTAG('x','d','5','e');
                else if (rate == 30) tag = MKTAG('x','d','5','f');
            } else {
                if      (rate == 25) tag = MKTAG('x','d','5','c');
                else if (rate == 30) tag = MKTAG('x','d','5','b');
            }
        }
    }

    return tag;
}

static int mov_get_h264_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag = track->par->codec_tag;
    int interlaced = track->par->field_order > AV_FIELD_PROGRESSIVE;
    AVStream *st = track->st;
    int rate = defined_frame_rate(s, st);

    if (!tag)
        tag = MKTAG('a', 'v', 'c', 'i'); //fallback tag

    if (track->par->profile == AV_PROFILE_UNKNOWN ||
        !(track->par->profile & AV_PROFILE_H264_INTRA))
        return tag;

    if (track->par->format == AV_PIX_FMT_YUV420P10) {
        if (track->par->width == 960 && track->par->height == 720) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('a','i','5','p');
                else if (rate == 25) tag = MKTAG('a','i','5','q');
                else if (rate == 30) tag = MKTAG('a','i','5','p');
                else if (rate == 50) tag = MKTAG('a','i','5','q');
                else if (rate == 60) tag = MKTAG('a','i','5','p');
            }
        } else if (track->par->width == 1440 && track->par->height == 1080) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('a','i','5','3');
                else if (rate == 25) tag = MKTAG('a','i','5','2');
                else if (rate == 30) tag = MKTAG('a','i','5','3');
            } else {
                if      (rate == 50) tag = MKTAG('a','i','5','5');
                else if (rate == 60) tag = MKTAG('a','i','5','6');
            }
        }
    } else if (track->par->format == AV_PIX_FMT_YUV422P10) {
        if (track->par->width == 1280 && track->par->height == 720) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('a','i','1','p');
                else if (rate == 25) tag = MKTAG('a','i','1','q');
                else if (rate == 30) tag = MKTAG('a','i','1','p');
                else if (rate == 50) tag = MKTAG('a','i','1','q');
                else if (rate == 60) tag = MKTAG('a','i','1','p');
            }
        } else if (track->par->width == 1920 && track->par->height == 1080) {
            if (!interlaced) {
                if      (rate == 24) tag = MKTAG('a','i','1','3');
                else if (rate == 25) tag = MKTAG('a','i','1','2');
                else if (rate == 30) tag = MKTAG('a','i','1','3');
            } else {
                if      (rate == 25) tag = MKTAG('a','i','1','5');
                else if (rate == 50) tag = MKTAG('a','i','1','5');
                else if (rate == 60) tag = MKTAG('a','i','1','6');
            }
        } else if (   track->par->width == 4096 && track->par->height == 2160
                   || track->par->width == 3840 && track->par->height == 2160
                   || track->par->width == 2048 && track->par->height == 1080) {
            tag = MKTAG('a','i','v','x');
        }
    }

    return tag;
}

static int mov_get_evc_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag = track->par->codec_tag;

    if (!tag)
        tag = MKTAG('e', 'v', 'c', '1');

    return tag;
}

static int mov_get_apv_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag = track->par->codec_tag;

    if (!tag)
        tag = MKTAG('a', 'p', 'v', '1');

    return tag;
}


static const struct {
    enum AVPixelFormat pix_fmt;
    uint32_t tag;
    unsigned bps;
} mov_pix_fmt_tags[] = {
    { AV_PIX_FMT_YUYV422, MKTAG('y','u','v','2'),  0 },
    { AV_PIX_FMT_YUYV422, MKTAG('y','u','v','s'),  0 },
    { AV_PIX_FMT_UYVY422, MKTAG('2','v','u','y'),  0 },
    { AV_PIX_FMT_VYU444,  MKTAG('v','3','0','8'),  0 },
    { AV_PIX_FMT_UYVA,    MKTAG('v','4','0','8'),  0 },
    { AV_PIX_FMT_V30XLE,  MKTAG('v','4','1','0'),  0 },
    { AV_PIX_FMT_RGB555BE,MKTAG('r','a','w',' '), 16 },
    { AV_PIX_FMT_RGB555LE,MKTAG('L','5','5','5'), 16 },
    { AV_PIX_FMT_RGB565LE,MKTAG('L','5','6','5'), 16 },
    { AV_PIX_FMT_RGB565BE,MKTAG('B','5','6','5'), 16 },
    { AV_PIX_FMT_GRAY16BE,MKTAG('b','1','6','g'), 16 },
    { AV_PIX_FMT_RGB24,   MKTAG('r','a','w',' '), 24 },
    { AV_PIX_FMT_BGR24,   MKTAG('2','4','B','G'), 24 },
    { AV_PIX_FMT_ARGB,    MKTAG('r','a','w',' '), 32 },
    { AV_PIX_FMT_BGRA,    MKTAG('B','G','R','A'), 32 },
    { AV_PIX_FMT_RGBA,    MKTAG('R','G','B','A'), 32 },
    { AV_PIX_FMT_ABGR,    MKTAG('A','B','G','R'), 32 },
    { AV_PIX_FMT_RGB48BE, MKTAG('b','4','8','r'), 48 },
};

static int mov_get_dnxhd_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag = MKTAG('A','V','d','n');
    if (track->par->profile != AV_PROFILE_UNKNOWN &&
        track->par->profile != AV_PROFILE_DNXHD)
        tag = MKTAG('A','V','d','h');
    return tag;
}

static int mov_get_rawvideo_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    int tag = track->par->codec_tag;
    int i;
    enum AVPixelFormat pix_fmt;

    for (i = 0; i < FF_ARRAY_ELEMS(mov_pix_fmt_tags); i++) {
        if (track->par->format == mov_pix_fmt_tags[i].pix_fmt) {
            tag = mov_pix_fmt_tags[i].tag;
            track->par->bits_per_coded_sample = mov_pix_fmt_tags[i].bps;
            if (track->par->codec_tag == mov_pix_fmt_tags[i].tag)
                break;
        }
    }

    pix_fmt = avpriv_pix_fmt_find(PIX_FMT_LIST_MOV,
                                  track->par->bits_per_coded_sample);
    if (tag == MKTAG('r','a','w',' ') &&
        track->par->format != pix_fmt &&
        track->par->format != AV_PIX_FMT_GRAY8 &&
        track->par->format != AV_PIX_FMT_NONE)
        av_log(s, AV_LOG_ERROR, "%s rawvideo cannot be written to mov, output file will be unreadable\n",
               av_get_pix_fmt_name(track->par->format));
    return tag;
}

static unsigned int mov_get_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    unsigned int tag = track->par->codec_tag;

    // "rtp " is used to distinguish internally created RTP-hint tracks
    // (with rtp_ctx) from other tracks.
    if (tag == MKTAG('r','t','p',' '))
        tag = 0;
    if (tag <= UINT16_MAX && track->par->codec_type == AVMEDIA_TYPE_AUDIO &&
        ff_codec_get_id(ff_codec_wav_tags, tag) == track->par->codec_id)
        tag = 0;
    if (!tag || (s->strict_std_compliance >= FF_COMPLIANCE_NORMAL &&
                 (track->par->codec_id == AV_CODEC_ID_DVVIDEO ||
                  track->par->codec_id == AV_CODEC_ID_RAWVIDEO ||
                  track->par->codec_id == AV_CODEC_ID_H263 ||
                  track->par->codec_id == AV_CODEC_ID_H264 ||
                  track->par->codec_id == AV_CODEC_ID_DNXHD ||
                  track->par->codec_id == AV_CODEC_ID_MPEG2VIDEO ||
                  track->par->codec_id == AV_CODEC_ID_FLAC ||
                  track->par->codec_id == AV_CODEC_ID_OPUS ||
                  av_get_bits_per_sample(track->par->codec_id)))) { // pcm audio
        if (track->par->codec_id == AV_CODEC_ID_DVVIDEO)
            tag = mov_get_dv_codec_tag(s, track);
        else if (track->par->codec_id == AV_CODEC_ID_RAWVIDEO)
            tag = mov_get_rawvideo_codec_tag(s, track);
        else if (track->par->codec_id == AV_CODEC_ID_MPEG2VIDEO)
            tag = mov_get_mpeg2_xdcam_codec_tag(s, track);
        else if (track->par->codec_id == AV_CODEC_ID_H264)
            tag = mov_get_h264_codec_tag(s, track);
        else if (track->par->codec_id == AV_CODEC_ID_EVC)
            tag = mov_get_evc_codec_tag(s, track);
        else if (track->par->codec_id == AV_CODEC_ID_APV)
            tag = mov_get_apv_codec_tag(s, track);
        else if (track->par->codec_id == AV_CODEC_ID_DNXHD)
            tag = mov_get_dnxhd_codec_tag(s, track);
        else if (track->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            tag = ff_codec_get_tag(ff_codec_movvideo_tags, track->par->codec_id);
            if (!tag) { // if no mac fcc found, try with Microsoft tags
                tag = ff_codec_get_tag(ff_codec_bmp_tags, track->par->codec_id);
                if (tag)
                    av_log(s, AV_LOG_WARNING, "Using MS style video codec tag, "
                           "the file may be unplayable!\n");
            }
        } else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO) {
            tag = ff_codec_get_tag(ff_codec_movaudio_tags, track->par->codec_id);
            if (!tag) { // if no mac fcc found, try with Microsoft tags
                int ms_tag = ff_codec_get_tag(ff_codec_wav_tags, track->par->codec_id);
                if (ms_tag) {
                    tag = MKTAG('m', 's', ((ms_tag >> 8) & 0xff), (ms_tag & 0xff));
                    av_log(s, AV_LOG_WARNING, "Using MS style audio codec tag, "
                           "the file may be unplayable!\n");
                }
            }
        } else if (track->par->codec_type == AVMEDIA_TYPE_SUBTITLE)
            tag = ff_codec_get_tag(ff_codec_movsubtitle_tags, track->par->codec_id);
    }

    return tag;
}

static const AVCodecTag codec_cover_image_tags[] = {
    { AV_CODEC_ID_MJPEG,  0xD },
    { AV_CODEC_ID_PNG,    0xE },
    { AV_CODEC_ID_BMP,    0x1B },
    { AV_CODEC_ID_NONE, 0 },
};

static unsigned int validate_codec_tag(const AVCodecTag *const *tags,
                                       unsigned int tag, int codec_id)
{
    int i;

    /**
     * Check that tag + id is in the table
     */
    for (i = 0; tags && tags[i]; i++) {
        const AVCodecTag *codec_tags = tags[i];
        while (codec_tags->id != AV_CODEC_ID_NONE) {
            if (ff_toupper4(codec_tags->tag) == ff_toupper4(tag) &&
                codec_tags->id == codec_id)
                return codec_tags->tag;
            codec_tags++;
        }
    }
    return 0;
}

static unsigned int mov_find_codec_tag(AVFormatContext *s, MOVTrack *track)
{
    if (track->mode == MODE_IPOD)
        if (!av_match_ext(s->url, "m4a") &&
            !av_match_ext(s->url, "m4v") &&
            !av_match_ext(s->url, "m4b"))
            av_log(s, AV_LOG_WARNING, "Warning, extension is not .m4a nor .m4v "
                   "Quicktime/Ipod might not play the file\n");

    if (track->mode == MODE_MOV) {
        return mov_get_codec_tag(s, track);
    } else
        return validate_codec_tag(s->oformat->codec_tag, track->par->codec_tag,
                                  track->par->codec_id);
}

/** Write uuid atom.
 * Needed to make file play in iPods running newest firmware
 * goes after avcC atom in moov.trak.mdia.minf.stbl.stsd.avc1
 */
static int mov_write_uuid_tag_ipod(AVIOContext *pb)
{
    avio_wb32(pb, 28);
    ffio_wfourcc(pb, "uuid");
    avio_wb32(pb, 0x6b6840f2);
    avio_wb32(pb, 0x5f244fc5);
    avio_wb32(pb, 0xba39a51b);
    avio_wb32(pb, 0xcf0323f3);
    avio_wb32(pb, 0x0);
    return 28;
}

static const uint16_t fiel_data[] = {
    0x0000, 0x0100, 0x0201, 0x0206, 0x0209, 0x020e
};

static int mov_write_fiel_tag(AVIOContext *pb, MOVTrack *track, int field_order)
{
    unsigned mov_field_order = 0;
    if (field_order < FF_ARRAY_ELEMS(fiel_data))
        mov_field_order = fiel_data[field_order];
    else
        return 0;
    avio_wb32(pb, 10);
    ffio_wfourcc(pb, "fiel");
    avio_wb16(pb, mov_field_order);
    return 10;
}

static int mov_write_subtitle_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    MOVMuxContext *mov = s->priv_data;
    int ret = AVERROR_BUG;
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0);    /* size */
    avio_wl32(pb, track->tag); // store it byteswapped
    avio_wb32(pb, 0);    /* Reserved */
    avio_wb16(pb, 0);    /* Reserved */
    avio_wb16(pb, 1);    /* Data-reference index */

    if (track->par->codec_id == AV_CODEC_ID_DVD_SUBTITLE)
        mov_write_esds_tag(pb, track);
    else if (track->par->codec_id == AV_CODEC_ID_TTML) {
        switch (track->par->codec_tag) {
        case MOV_ISMV_TTML_TAG:
            // ISMV dfxp requires no extradata.
            break;
        case MOV_MP4_TTML_TAG:
            // As specified in 14496-30, XMLSubtitleSampleEntry
            // Namespace
            avio_put_str(pb, "http://www.w3.org/ns/ttml");
            // Empty schema_location
            avio_w8(pb, 0);
            // Empty auxiliary_mime_types
            avio_w8(pb, 0);
            break;
        default:
            av_log(NULL, AV_LOG_ERROR,
                   "Unknown codec tag '%s' utilized for TTML stream with "
                   "index %d (track id %d)!\n",
                   av_fourcc2str(track->par->codec_tag), track->st->index,
                   track->track_id);
            return AVERROR(EINVAL);
        }
    } else if (track->extradata_size[track->last_stsd_index])
        avio_write(pb, track->extradata[track->last_stsd_index], track->extradata_size[track->last_stsd_index]);

    if (mov->write_btrt &&
            ((ret = mov_write_btrt_tag(pb, track)) < 0))
        return ret;

    return update_size(pb, pos);
}

static int mov_write_st3d_tag(AVFormatContext *s, AVIOContext *pb, AVStereo3D *stereo_3d)
{
    int8_t stereo_mode;

    if (stereo_3d->flags != 0) {
        av_log(s, AV_LOG_WARNING, "Unsupported stereo_3d flags %x. st3d not written.\n", stereo_3d->flags);
        return 0;
    }

    switch (stereo_3d->type) {
    case AV_STEREO3D_2D:
        stereo_mode = 0;
        break;
    case AV_STEREO3D_TOPBOTTOM:
        stereo_mode = 1;
        break;
    case AV_STEREO3D_SIDEBYSIDE:
        stereo_mode = 2;
        break;
    default:
        av_log(s, AV_LOG_WARNING, "Unsupported stereo_3d type %s. st3d not written.\n", av_stereo3d_type_name(stereo_3d->type));
        return 0;
    }
    avio_wb32(pb, 13); /* size */
    ffio_wfourcc(pb, "st3d");
    avio_wb32(pb, 0); /* version = 0 & flags = 0 */
    avio_w8(pb, stereo_mode);
    return 13;
}

static int mov_write_sv3d_tag(AVFormatContext *s, AVIOContext *pb, AVSphericalMapping *spherical_mapping)
{
    int64_t sv3d_pos, svhd_pos, proj_pos;
    const char* metadata_source = s->flags & AVFMT_FLAG_BITEXACT ? "Lavf" : LIBAVFORMAT_IDENT;

    if (spherical_mapping->projection != AV_SPHERICAL_EQUIRECTANGULAR &&
        spherical_mapping->projection != AV_SPHERICAL_EQUIRECTANGULAR_TILE &&
        spherical_mapping->projection != AV_SPHERICAL_CUBEMAP) {
        av_log(s, AV_LOG_WARNING, "Unsupported projection %d. sv3d not written.\n", spherical_mapping->projection);
        return 0;
    }

    sv3d_pos = avio_tell(pb);
    avio_wb32(pb, 0);  /* size */
    ffio_wfourcc(pb, "sv3d");

    svhd_pos = avio_tell(pb);
    avio_wb32(pb, 0);  /* size */
    ffio_wfourcc(pb, "svhd");
    avio_wb32(pb, 0); /* version = 0 & flags = 0 */
    avio_put_str(pb, metadata_source);
    update_size(pb, svhd_pos);

    proj_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "proj");

    avio_wb32(pb, 24); /* size */
    ffio_wfourcc(pb, "prhd");
    avio_wb32(pb, 0); /* version = 0 & flags = 0 */
    avio_wb32(pb, spherical_mapping->yaw);
    avio_wb32(pb, spherical_mapping->pitch);
    avio_wb32(pb, spherical_mapping->roll);

    switch (spherical_mapping->projection) {
    case AV_SPHERICAL_EQUIRECTANGULAR:
    case AV_SPHERICAL_EQUIRECTANGULAR_TILE:
        avio_wb32(pb, 28);    /* size */
        ffio_wfourcc(pb, "equi");
        avio_wb32(pb, 0); /* version = 0 & flags = 0 */
        avio_wb32(pb, spherical_mapping->bound_top);
        avio_wb32(pb, spherical_mapping->bound_bottom);
        avio_wb32(pb, spherical_mapping->bound_left);
        avio_wb32(pb, spherical_mapping->bound_right);
        break;
    case AV_SPHERICAL_CUBEMAP:
        avio_wb32(pb, 20);    /* size */
        ffio_wfourcc(pb, "cbmp");
        avio_wb32(pb, 0); /* version = 0 & flags = 0 */
        avio_wb32(pb, 0); /* layout */
        avio_wb32(pb, spherical_mapping->padding); /* padding */
        break;
    }
    update_size(pb, proj_pos);

    return update_size(pb, sv3d_pos);
}

static inline int64_t rescale_rational(AVRational q, int b)
{
    return av_rescale(q.num, b, q.den);
}

static void mov_write_hfov_tag(AVFormatContext *s, AVIOContext *pb,
                              const AVStereo3D *stereo3d)
{
    if (!stereo3d->horizontal_field_of_view.num)
        return;

    avio_wb32(pb, 12); /* size */
    ffio_wfourcc(pb, "hfov");
    avio_wb32(pb, rescale_rational(stereo3d->horizontal_field_of_view, 1000));
}

static void mov_write_vexu_proj_tag(AVFormatContext *s, AVIOContext *pb,
                                    const AVSphericalMapping *spherical_mapping)
{
    avio_wb32(pb, 24); /* size */
    ffio_wfourcc(pb, "proj");
    avio_wb32(pb, 16); /* size */
    ffio_wfourcc(pb, "prji");
    avio_wb32(pb, 0); /* version + flags */

    switch (spherical_mapping->projection) {
    case AV_SPHERICAL_RECTILINEAR:
        ffio_wfourcc(pb, "rect");
        break;
    case AV_SPHERICAL_EQUIRECTANGULAR:
        ffio_wfourcc(pb, "equi");
        break;
    case AV_SPHERICAL_HALF_EQUIRECTANGULAR:
        ffio_wfourcc(pb, "hequ");
        break;
    case AV_SPHERICAL_FISHEYE:
        ffio_wfourcc(pb, "fish");
        break;
    default:
        av_assert0(0);
    }
}

static int mov_write_eyes_tag(AVFormatContext *s, AVIOContext *pb,
                               const AVStereo3D *stereo3d)
{
    int64_t pos = avio_tell(pb);
    int view = 0;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "eyes");

    // stri is mandatory
    avio_wb32(pb, 13); /* size */
    ffio_wfourcc(pb, "stri");
    avio_wb32(pb, 0); /* version + flags */
    switch (stereo3d->view) {
    case AV_STEREO3D_VIEW_LEFT:
        view |= 1 << 0;
        break;
    case AV_STEREO3D_VIEW_RIGHT:
        view |= 1 << 1;
        break;
    case AV_STEREO3D_VIEW_PACKED:
        view |= (1 << 0) | (1 << 1);
        break;
    }
    view |= !!(stereo3d->flags & AV_STEREO3D_FLAG_INVERT) << 3;
    avio_w8(pb, view);

    // hero is optional
    if (stereo3d->primary_eye != AV_PRIMARY_EYE_NONE) {
        avio_wb32(pb, 13); /* size */
        ffio_wfourcc(pb, "hero");
        avio_wb32(pb, 0); /* version + flags */
        avio_w8(pb, stereo3d->primary_eye);
    }

    // it's not clear if cams is mandatory or optional
    if (stereo3d->baseline) {
        avio_wb32(pb, 24); /* size */
        ffio_wfourcc(pb, "cams");
        avio_wb32(pb, 16); /* size */
        ffio_wfourcc(pb, "blin");
        avio_wb32(pb, 0); /* version + flags */
        avio_wb32(pb, stereo3d->baseline);
    }

    // it's not clear if cmfy is mandatory or optional
    if (stereo3d->horizontal_disparity_adjustment.num) {
        avio_wb32(pb, 24); /* size */
        ffio_wfourcc(pb, "cmfy");
        avio_wb32(pb, 16); /* size */
        ffio_wfourcc(pb, "dadj");
        avio_wb32(pb, 0); /* version + flags */
        avio_wb32(pb, rescale_rational(stereo3d->horizontal_disparity_adjustment, 10000));
    }

    return update_size(pb, pos);
}

static int mov_write_vexu_tag(AVFormatContext *s, AVIOContext *pb,
                              const AVStereo3D *stereo3d,
                              const AVSphericalMapping *spherical_mapping)
{
    int64_t pos;

    if (spherical_mapping &&
        spherical_mapping->projection != AV_SPHERICAL_RECTILINEAR &&
        spherical_mapping->projection != AV_SPHERICAL_EQUIRECTANGULAR &&
        spherical_mapping->projection != AV_SPHERICAL_HALF_EQUIRECTANGULAR &&
        spherical_mapping->projection != AV_SPHERICAL_FISHEYE) {
        av_log(s, AV_LOG_WARNING, "Unsupported projection %d. proj not written.\n",
               spherical_mapping->projection);
        spherical_mapping = NULL;
    }

    if (stereo3d && (stereo3d->type == AV_STEREO3D_2D ||
        (!(stereo3d->flags & AV_STEREO3D_FLAG_INVERT) &&
           stereo3d->view == AV_STEREO3D_VIEW_UNSPEC &&
           stereo3d->primary_eye == AV_PRIMARY_EYE_NONE &&
          !stereo3d->baseline &&
          !stereo3d->horizontal_disparity_adjustment.num))) {
        av_log(s, AV_LOG_WARNING, "Unsupported stereo 3d metadata. eyes not written.\n");
        stereo3d = NULL;
    }

    if (!spherical_mapping && !stereo3d)
        return 0;

    pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "vexu");

    if (spherical_mapping)
        mov_write_vexu_proj_tag(s, pb, spherical_mapping);

    if (stereo3d)
        mov_write_eyes_tag(s, pb, stereo3d);

    return update_size(pb, pos);
}

static int mov_write_dvcc_dvvc_tag(AVFormatContext *s, AVIOContext *pb, AVDOVIDecoderConfigurationRecord *dovi)
{
    uint8_t buf[ISOM_DVCC_DVVC_SIZE];

    avio_wb32(pb, 32); /* size = 8 + 24 */
    if (dovi->dv_profile > 10)
        ffio_wfourcc(pb, "dvwC");
    else if (dovi->dv_profile > 7)
        ffio_wfourcc(pb, "dvvC");
    else
        ffio_wfourcc(pb, "dvcC");

    ff_isom_put_dvcc_dvvc(s, buf, dovi);
    avio_write(pb, buf, sizeof(buf));

    return 32; /* 8 + 24 */
}

static int mov_write_hvce_tag(AVIOContext *pb, const AVPacketSideData *sd)
{
    avio_wb32(pb, 8 + sd->size);
    ffio_wfourcc(pb, "hvcE");
    avio_write(pb, sd->data, sd->size);
    return 8 + sd->size;
}

static int mov_write_clap_tag(AVIOContext *pb, MOVTrack *track,
                              uint32_t top, uint32_t bottom,
                              uint32_t left, uint32_t right)
{
    uint32_t cropped_width  = track->par->width - left - right;
    uint32_t cropped_height = track->height - top - bottom;
    AVRational horizOff =
        av_sub_q((AVRational) { track->par->width - cropped_width, 2 },
                 (AVRational) { left, 1 });
    AVRational vertOff =
        av_sub_q((AVRational) { track->height - cropped_height, 2 },
                 (AVRational) { top, 1 });

    avio_wb32(pb, 40);
    ffio_wfourcc(pb, "clap");
    avio_wb32(pb, cropped_width); /* apertureWidthN */
    avio_wb32(pb, 1); /* apertureWidthD */
    avio_wb32(pb, cropped_height); /* apertureHeightN */
    avio_wb32(pb, 1); /* apertureHeightD */

    avio_wb32(pb, -horizOff.num);
    avio_wb32(pb, horizOff.den);
    avio_wb32(pb, -vertOff.num);
    avio_wb32(pb, vertOff.den);

    return 40;
}

static int mov_write_pasp_tag(AVIOContext *pb, MOVTrack *track)
{
    AVRational sar;
    av_reduce(&sar.num, &sar.den, track->par->sample_aspect_ratio.num,
              track->par->sample_aspect_ratio.den, INT_MAX);

    avio_wb32(pb, 16);
    ffio_wfourcc(pb, "pasp");
    avio_wb32(pb, sar.num);
    avio_wb32(pb, sar.den);
    return 16;
}

static int mov_write_gama_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track, double gamma)
{
    uint32_t gama = 0;
    if (gamma <= 0.0)
        gamma = av_csp_approximate_eotf_gamma(track->par->color_trc);
    av_log(s, AV_LOG_DEBUG, "gamma value %g\n", gamma);

    if (gamma > 1e-6) {
        gama = (uint32_t)lrint((double)(1<<16) * gamma);
        av_log(s, AV_LOG_DEBUG, "writing gama value %"PRId32"\n", gama);

        av_assert0(track->mode == MODE_MOV);
        avio_wb32(pb, 12);
        ffio_wfourcc(pb, "gama");
        avio_wb32(pb, gama);
        return 12;
    } else {
        av_log(s, AV_LOG_WARNING, "gamma value unknown, unable to write gama atom\n");
    }
    return 0;
}

static const char *color_name(const char *name)
{
    return name ? name : "reserved";
}

static int mov_write_colr_tag(AVFormatContext *s, AVIOContext *pb,
                              MOVTrack *track, int prefer_icc)
{
    MOVMuxContext *mov = s->priv_data;
    int64_t pos = avio_tell(pb);
    int nclc = track->mode == MODE_MOV;
    int avif = track->mode == MODE_AVIF;
    const char *type = nclc ? "nclc" : "nclx";
    int gama = nclc &&
               (track->par->color_trc == AVCOL_TRC_GAMMA22 ||
                track->par->color_trc == AVCOL_TRC_GAMMA28);
    int size;
    enum AVColorPrimaries primaries = track->par->color_primaries;
    enum AVColorTransferCharacteristic trc = track->par->color_trc;
    enum AVColorSpace matrix = track->par->color_space;
    int full_range = track->par->color_range == AVCOL_RANGE_JPEG;

    // Ref (MOV): https://developer.apple.com/library/mac/technotes/tn2162/_index.html#//apple_ref/doc/uid/DTS40013070-CH1-TNTAG9
    // Ref (MP4): ISO/IEC 14496-12:2012

    if (prefer_icc) {
        const AVPacketSideData *sd = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                                             track->st->codecpar->nb_coded_side_data,
                                                             AV_PKT_DATA_ICC_PROFILE);

        if (sd) {
            avio_wb32(pb, 12 + sd->size);
            ffio_wfourcc(pb, "colr");
            ffio_wfourcc(pb, "prof");
            avio_write(pb, sd->data, sd->size);
        }
        /* AVIF also needs nclx. */
        if (!avif) {
            if (sd)
                return 12 + sd->size;
            av_log(NULL, AV_LOG_INFO, "no ICC profile found, will write nclx/nclc colour info instead\n");
        }
    }

    /* We should only ever be called for MOV, MP4 and AVIF. */
    av_assert0(nclc || track->mode == MODE_MP4 || avif);

    avio_wb32(pb, nclc ? 18 : 19);
    ffio_wfourcc(pb, "colr");
    ffio_wfourcc(pb, type);
    // Do not try to guess the color info if it is AVCOL_PRI_UNSPECIFIED.
    // e.g., Dolby Vision for Apple devices should be set to AVCOL_PRI_UNSPECIFIED. See
    // https://developer.apple.com/av-foundation/High-Dynamic-Range-Metadata-for-Apple-Devices.pdf
    if (nclc) {
        ff_mov_csp_translate(&primaries, &trc, &matrix, 0);
    } else {
        primaries = ff_csp_color_code(primaries, 0);
        trc       = ff_csp_color_code(trc, 0);
        /* Matrix 0 signals RGB in nclx; nclc reserves it. */
        matrix    = ff_csp_color_code(matrix, 1);
    }

    if (avif) {
        const AV1RawColorConfig *color = track->av1_depth ? &track->av1_color : NULL;

        // Coded values win, reserved ones included.
        if (color && color->color_primaries != AVCOL_PRI_UNSPECIFIED)
            primaries = color->color_primaries;
        else if (primaries == AVCOL_PRI_RESERVED || !av_color_primaries_name(primaries))
            primaries = AVCOL_PRI_UNSPECIFIED;
        if (color && color->transfer_characteristics != AVCOL_TRC_UNSPECIFIED)
            trc = color->transfer_characteristics;
        else if (trc == AVCOL_TRC_RESERVED || !av_color_transfer_name(trc))
            trc = AVCOL_TRC_UNSPECIFIED;
        if (color && color->matrix_coefficients != AVCOL_SPC_UNSPECIFIED)
            matrix = color->matrix_coefficients;
        else if (matrix == AVCOL_SPC_RESERVED || !av_color_space_name(matrix))
            matrix = AVCOL_SPC_UNSPECIFIED;
        if (color)
            full_range = color->color_range;
    }

    if (!track->colr_warned) {
        if (primaries == AVCOL_PRI_UNSPECIFIED &&
            track->par->color_primaries != AVCOL_PRI_UNSPECIFIED)
            av_log(s, AV_LOG_WARNING, "Color primaries %s not supported "
                   "in %s, writing unspecified\n",
                   color_name(av_color_primaries_name(track->par->color_primaries)), type);
        if (trc == AVCOL_TRC_UNSPECIFIED && !gama &&
            track->par->color_trc != AVCOL_TRC_UNSPECIFIED)
            av_log(s, AV_LOG_WARNING, "Color transfer %s not supported "
                   "in %s, writing unspecified\n",
                   color_name(av_color_transfer_name(track->par->color_trc)), type);
        if (matrix == AVCOL_SPC_UNSPECIFIED &&
            track->par->color_space != AVCOL_SPC_UNSPECIFIED)
            av_log(s, AV_LOG_WARNING, "Color matrix %s not supported "
                   "in %s, writing unspecified\n",
                   color_name(av_color_space_name(track->par->color_space)), type);
        track->colr_warned = 1;
    }
    avio_wb16(pb, primaries);
    avio_wb16(pb, trc);
    avio_wb16(pb, matrix);
    if (!nclc)
        avio_w8(pb, full_range << 7);

    size = avio_tell(pb) - pos;
    // A gama atom written for -movflags write_gama already carries it
    if (gama && !(mov->flags & FF_MOV_FLAG_WRITE_GAMA))
        size += mov_write_gama_tag(s, pb, track, 0.0);
    return size;
}

static int mov_write_clli_tag(AVIOContext *pb, MOVTrack *track)
{
    const AVPacketSideData *side_data;
    const AVContentLightMetadata *content_light_metadata;

    side_data = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                        track->st->codecpar->nb_coded_side_data,
                                        AV_PKT_DATA_CONTENT_LIGHT_LEVEL);
    if (!side_data) {
        return 0;
    }
    content_light_metadata = (const AVContentLightMetadata*)side_data->data;

    avio_wb32(pb, 12); // size
    ffio_wfourcc(pb, "clli");
    avio_wb16(pb, content_light_metadata->MaxCLL);
    avio_wb16(pb, content_light_metadata->MaxFALL);
    return 12;
}

static int mov_write_mdcv_tag(AVIOContext *pb, MOVTrack *track)
{
    const int chroma_den = 50000;
    const int luma_den = 10000;
    const AVPacketSideData *side_data;
    const AVMasteringDisplayMetadata *metadata = NULL;

    side_data = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                        track->st->codecpar->nb_coded_side_data,
                                        AV_PKT_DATA_MASTERING_DISPLAY_METADATA);
    if (side_data)
        metadata = (const AVMasteringDisplayMetadata*)side_data->data;
    if (!metadata || !metadata->has_primaries || !metadata->has_luminance) {
        return 0;
    }

    avio_wb32(pb, 32); // size
    ffio_wfourcc(pb, "mdcv");
    avio_wb16(pb, rescale_rational(metadata->display_primaries[1][0], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->display_primaries[1][1], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->display_primaries[2][0], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->display_primaries[2][1], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->display_primaries[0][0], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->display_primaries[0][1], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->white_point[0], chroma_den));
    avio_wb16(pb, rescale_rational(metadata->white_point[1], chroma_den));
    avio_wb32(pb, rescale_rational(metadata->max_luminance, luma_den));
    avio_wb32(pb, rescale_rational(metadata->min_luminance, luma_den));
    return 32;
}

static int mov_write_amve_tag(AVIOContext *pb, MOVTrack *track)
{
    const int illuminance_den = 10000;
    const int ambient_den = 50000;
    const AVPacketSideData *side_data;
    const AVAmbientViewingEnvironment *ambient;


    side_data = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                        track->st->codecpar->nb_coded_side_data,
                                        AV_PKT_DATA_AMBIENT_VIEWING_ENVIRONMENT);

    if (!side_data)
        return 0;

    ambient = (const AVAmbientViewingEnvironment*)side_data->data;
    if (!ambient || !ambient->ambient_illuminance.num)
        return 0;

    avio_wb32(pb, 16); // size
    ffio_wfourcc(pb, "amve");
    avio_wb32(pb, rescale_rational(ambient->ambient_illuminance, illuminance_den));
    avio_wb16(pb, rescale_rational(ambient->ambient_light_x, ambient_den));
    avio_wb16(pb, rescale_rational(ambient->ambient_light_y, ambient_den));
    return 16;
}

static void find_compressor(char * compressor_name, int len, MOVTrack *track)
{
    AVDictionaryEntry *encoder;
    int xdcam_res =  (track->par->width == 1280 && track->par->height == 720)
                  || (track->par->width == 1440 && track->par->height == 1080)
                  || (track->par->width == 1920 && track->par->height == 1080);

    if ((track->mode == MODE_AVIF ||
         track->mode == MODE_MOV ||
         track->mode == MODE_MP4) &&
        (encoder = av_dict_get(track->st->metadata, "encoder", NULL, 0))) {
        memcpy(compressor_name, encoder->value,
               utf8_prefix_len(encoder->value, len - 1));
    } else if (track->par->codec_id == AV_CODEC_ID_MPEG2VIDEO && xdcam_res) {
        int interlaced = track->par->field_order > AV_FIELD_PROGRESSIVE;
        AVStream *st = track->st;
        int rate = defined_frame_rate(NULL, st);
        av_strlcatf(compressor_name, len, "XDCAM");
        if (track->par->format == AV_PIX_FMT_YUV422P) {
            av_strlcatf(compressor_name, len, " HD422");
        } else if(track->par->width == 1440) {
            av_strlcatf(compressor_name, len, " HD");
        } else
            av_strlcatf(compressor_name, len, " EX");

        av_strlcatf(compressor_name, len, " %d%c", track->par->height, interlaced ? 'i' : 'p');

        av_strlcatf(compressor_name, len, "%d", rate * (interlaced + 1));
    }
}

#if CONFIG_AVIF_MUXER
static int mov_write_ccst_tag(AVIOContext *pb)
{
    int64_t pos = avio_tell(pb);
    // Write sane defaults:
    // all_ref_pics_intra = 0 : all samples can use any type of reference.
    // intra_pred_used = 1 : intra prediction may or may not be used.
    // max_ref_per_pic = 15 : reserved value to indicate that any number of
    //                        reference images can be used.
    uint8_t ccstValue = (0 << 7) |  /* all_ref_pics_intra */
                        (1 << 6) |  /* intra_pred_used */
                        (15 << 2);  /* max_ref_per_pic */
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ccst");
    avio_wb32(pb, 0); /* Version & flags */
    avio_w8(pb, ccstValue);
    avio_wb24(pb, 0);  /* reserved */
    return update_size(pb, pos);
}

static int mov_write_aux_tag(AVIOContext *pb, const char *aux_type)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, aux_type);
    avio_wb32(pb, 0); /* Version & flags */
    avio_write(pb, "urn:mpeg:mpegB:cicp:systems:auxiliary:alpha\0", 44);
    return update_size(pb, pos);
}
#endif

static int mov_write_video_tag(AVFormatContext *s, AVIOContext *pb, MOVMuxContext *mov, MOVTrack *track)
{
    int ret = AVERROR_BUG;
    int64_t pos = avio_tell(pb);
    const AVPacketSideData *sd;
    char compressor_name[32] = { 0 };
    int avid = 0;

    int uncompressed_ycbcr = ((track->par->codec_id == AV_CODEC_ID_RAWVIDEO && track->par->format == AV_PIX_FMT_UYVY422)
                           || (track->par->codec_id == AV_CODEC_ID_RAWVIDEO && track->par->format == AV_PIX_FMT_YUYV422)
                           || (track->par->codec_id == AV_CODEC_ID_RAWVIDEO && track->par->format == AV_PIX_FMT_VYU444)
                           || (track->par->codec_id == AV_CODEC_ID_RAWVIDEO && track->par->format == AV_PIX_FMT_UYVA)
                           || (track->par->codec_id == AV_CODEC_ID_RAWVIDEO && track->par->format == AV_PIX_FMT_V30XLE)
                           ||  track->par->codec_id == AV_CODEC_ID_V210);

    avio_wb32(pb, 0); /* size */
    if (mov->encryption_scheme != MOV_ENC_NONE) {
        ffio_wfourcc(pb, "encv");
    } else {
        avio_wl32(pb, track->tag); // store it byteswapped
    }
    avio_wb32(pb, 0); /* Reserved */
    avio_wb16(pb, 0); /* Reserved */
    avio_wb16(pb, 1); /* Data-reference index */

    if (uncompressed_ycbcr) {
        avio_wb16(pb, 2); /* Codec stream version */
    } else {
        avio_wb16(pb, 0); /* Codec stream version */
    }
    avio_wb16(pb, 0); /* Codec stream revision (=0) */
    if (track->mode == MODE_MOV) {
        ffio_wfourcc(pb, "FFMP"); /* Vendor */
        if (track->par->codec_id == AV_CODEC_ID_RAWVIDEO || uncompressed_ycbcr) {
            avio_wb32(pb, 0); /* Temporal Quality */
            avio_wb32(pb, 0x400); /* Spatial Quality = lossless*/
        } else {
            avio_wb32(pb, 0x200); /* Temporal Quality = normal */
            avio_wb32(pb, 0x200); /* Spatial Quality = normal */
        }
    } else {
        ffio_fill(pb, 0, 3 * 4); /* Reserved */
    }
    avio_wb16(pb, track->par->width); /* Video width */
    avio_wb16(pb, track->height); /* Video height */
    avio_wb32(pb, 0x00480000); /* Horizontal resolution 72dpi */
    avio_wb32(pb, 0x00480000); /* Vertical resolution 72dpi */
    avio_wb32(pb, 0); /* Data size (= 0) */
    avio_wb16(pb, 1); /* Frame count (= 1) */

    find_compressor(compressor_name, 32, track);
    avio_w8(pb, strlen(compressor_name));
    avio_write(pb, compressor_name, 31);

    if (track->mode == MODE_MOV && track->par->codec_id == AV_CODEC_ID_V210)
        avio_wb16(pb, 0x18);
    else if (track->mode == MODE_MOV && track->par->bits_per_coded_sample)
        avio_wb16(pb, track->par->bits_per_coded_sample |
                  (track->par->format == AV_PIX_FMT_GRAY8 ? 0x20 : 0));
    else
        avio_wb16(pb, 0x18); /* Reserved */

    if (track->mode == MODE_MOV && track->par->format == AV_PIX_FMT_PAL8) {
        int pal_size, i;
        avio_wb16(pb, 0);             /* Color table ID */
        avio_wb32(pb, 0);             /* Color table seed */
        avio_wb16(pb, 0x8000);        /* Color table flags */
        if (track->par->bits_per_coded_sample < 0 || track->par->bits_per_coded_sample > 8)
            return AVERROR(EINVAL);
        pal_size = 1 << track->par->bits_per_coded_sample;
        avio_wb16(pb, pal_size - 1);  /* Color table size (zero-relative) */
        for (i = 0; i < pal_size; i++) {
            uint32_t rgb = track->palette[i];
            uint16_t r = (rgb >> 16) & 0xff;
            uint16_t g = (rgb >> 8)  & 0xff;
            uint16_t b = rgb         & 0xff;
            avio_wb16(pb, 0);
            avio_wb16(pb, (r << 8) | r);
            avio_wb16(pb, (g << 8) | g);
            avio_wb16(pb, (b << 8) | b);
        }
    } else
        avio_wb16(pb, 0xffff); /* Reserved */

    if (track->tag == MKTAG('m','p','4','v'))
        mov_write_esds_tag(pb, track);
    else if (track->par->codec_id == AV_CODEC_ID_H263)
        mov_write_d263_tag(pb);
    else if (track->par->codec_id == AV_CODEC_ID_AVUI ||
            track->par->codec_id == AV_CODEC_ID_SVQ3) {
        mov_write_extradata_tag(pb, track);
        avio_wb32(pb, 0);
    } else if (track->par->codec_id == AV_CODEC_ID_DNXHD) {
        mov_write_avid_tag(pb, track);
        avid = 1;
    } else if (track->par->codec_id == AV_CODEC_ID_HEVC) {
        mov_write_hvcc_tag(mov->fc, pb, track);
        if (track->st->disposition & AV_DISPOSITION_MULTILAYER) {
            ret = mov_write_lhvc_tag(mov->fc, pb, track);
            if (ret < 0)
                av_log(mov->fc, AV_LOG_WARNING, "Not writing 'lhvC' atom for multilayer stream.\n");
        }
    } else if (track->par->codec_id == AV_CODEC_ID_VVC)
        mov_write_vvcc_tag(pb, track);
    else if (track->par->codec_id == AV_CODEC_ID_H264 && !TAG_IS_AVCI(track->tag)) {
        mov_write_avcc_tag(pb, track);
        if (track->mode == MODE_IPOD)
            mov_write_uuid_tag_ipod(pb);
    }
    else if (track->par->codec_id ==AV_CODEC_ID_EVC) {
        mov_write_evcc_tag(pb, track);
    } else if (track->par->codec_id == AV_CODEC_ID_LCEVC) {
        mov_write_lvcc_tag(mov->fc, pb, track);
    } else if (track->par->codec_id ==AV_CODEC_ID_APV) {
        mov_write_apvc_tag(mov->fc, pb, track);
    } else if (track->par->codec_id == AV_CODEC_ID_VP9) {
        mov_write_vpcc_tag(mov->fc, pb, track);
    } else if (track->par->codec_id == AV_CODEC_ID_AV1) {
        mov_write_av1c_tag(pb, track);
    } else if (track->par->codec_id == AV_CODEC_ID_VC1 && track->extradata_size[track->last_stsd_index] > 0)
        mov_write_dvc1_tag(pb, track);
    else if (track->par->codec_id == AV_CODEC_ID_VP6F ||
             track->par->codec_id == AV_CODEC_ID_VP6A) {
        /* Don't write any potential extradata here - the cropping
         * is signalled via the normal width/height fields. */
    } else if (track->par->codec_id == AV_CODEC_ID_R10K) {
        if (track->par->codec_tag == MKTAG('R','1','0','k'))
            mov_write_dpxe_tag(pb, track);
    } else if (track->par->codec_id == AV_CODEC_ID_AVS3) {
        mov_write_av3c_tag(pb, track);
    } else if (track->extradata_size[track->last_stsd_index] > 0)
        mov_write_glbl_tag(pb, track);

    if (track->par->codec_id != AV_CODEC_ID_H264 &&
        track->par->codec_id != AV_CODEC_ID_MPEG4 &&
        track->par->codec_id != AV_CODEC_ID_DNXHD) {
        int field_order = track->par->field_order;

        if (field_order != AV_FIELD_UNKNOWN)
            mov_write_fiel_tag(pb, track, field_order);
    }

    if (mov->flags & FF_MOV_FLAG_WRITE_GAMA) {
        if (track->mode == MODE_MOV)
            mov_write_gama_tag(s, pb, track, mov->gamma);
        else
            av_log(mov->fc, AV_LOG_WARNING, "Not writing 'gama' atom. Format is not MOV.\n");
    }
    if (track->mode == MODE_AVIF) {
        /* AVIF 4.1: colr should be omitted for alpha. */
        if (track == mov->tracks)
            mov_write_colr_tag(s, pb, track, 1);
    } else if (track->mode == MODE_MOV || track->mode == MODE_MP4) {
        int has_color_info = track->par->color_primaries != AVCOL_PRI_UNSPECIFIED &&
                             track->par->color_trc != AVCOL_TRC_UNSPECIFIED &&
                             track->par->color_space != AVCOL_SPC_UNSPECIFIED;
        if (has_color_info || mov->flags & FF_MOV_FLAG_WRITE_COLR ||
            av_packet_side_data_get(track->st->codecpar->coded_side_data,  track->st->codecpar->nb_coded_side_data,
                                    AV_PKT_DATA_ICC_PROFILE)) {
            int prefer_icc = mov->flags & FF_MOV_FLAG_PREFER_ICC || !has_color_info;
            mov_write_colr_tag(s, pb, track, prefer_icc);
        } else if (track->mode == MODE_MOV &&
                   !(mov->flags & FF_MOV_FLAG_WRITE_GAMA) &&
                   (track->par->color_trc == AVCOL_TRC_GAMMA22 ||
                    track->par->color_trc == AVCOL_TRC_GAMMA28)) {
            // Without colr, the gamma is still signaled in a gama atom
            mov_write_gama_tag(s, pb, track, 0.0);
        }
    } else if (mov->flags & FF_MOV_FLAG_WRITE_COLR) {
        av_log(mov->fc, AV_LOG_WARNING, "Not writing 'colr' atom. Format is not MOV or MP4 or AVIF.\n");
    }

    if (track->mode == MODE_MOV || track->mode == MODE_MP4) {
        mov_write_clli_tag(pb, track);
        mov_write_mdcv_tag(pb, track);
        mov_write_amve_tag(pb, track);
    }

    if (track->mode == MODE_MP4) {
        const AVPacketSideData *stereo_3d = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                                                    track->st->codecpar->nb_coded_side_data,
                                                                    AV_PKT_DATA_STEREO3D);
        const AVPacketSideData *spherical_mapping = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                                                            track->st->codecpar->nb_coded_side_data,
                                                                            AV_PKT_DATA_SPHERICAL);
        if (stereo_3d && mov->fc->strict_std_compliance <= FF_COMPLIANCE_UNOFFICIAL)
            mov_write_st3d_tag(s, pb, (AVStereo3D*)stereo_3d->data);
        else if (stereo_3d)
            av_log(s, AV_LOG_WARNING, "Writing supported 'st3d' metadata requires -strict unofficial.\n");
        if (spherical_mapping && mov->fc->strict_std_compliance <= FF_COMPLIANCE_UNOFFICIAL)
            mov_write_sv3d_tag(mov->fc, pb, (AVSphericalMapping*)spherical_mapping->data);
        else if (spherical_mapping)
            av_log(s, AV_LOG_WARNING, "Writing supported 'sv3d' metadata requires -strict unofficial.\n");
    }

    if (track->mode == MODE_MOV || (track->mode == MODE_MP4 &&
                                    mov->fc->strict_std_compliance <= FF_COMPLIANCE_UNOFFICIAL)) {
        const AVStereo3D *stereo3d = NULL;
        const AVSphericalMapping *spherical_mapping = NULL;

        sd = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                     track->st->codecpar->nb_coded_side_data,
                                     AV_PKT_DATA_STEREO3D);
        if (sd)
            stereo3d = (AVStereo3D *)sd->data;

        sd = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                     track->st->codecpar->nb_coded_side_data,
                                     AV_PKT_DATA_SPHERICAL);
        if (sd)
            spherical_mapping = (AVSphericalMapping *)sd->data;

        if (stereo3d || spherical_mapping)
            mov_write_vexu_tag(s, pb, stereo3d, spherical_mapping);
        if (stereo3d)
            mov_write_hfov_tag(s, pb, stereo3d);
    }

    if (track->mode == MODE_MP4) {
        const AVPacketSideData *dovi = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                                               track->st->codecpar->nb_coded_side_data,
                                                               AV_PKT_DATA_DOVI_CONF);
        if (dovi && mov->fc->strict_std_compliance <= FF_COMPLIANCE_UNOFFICIAL) {
            mov_write_dvcc_dvvc_tag(s, pb, (AVDOVIDecoderConfigurationRecord *)dovi->data);
        } else if (dovi) {
            av_log(mov->fc, AV_LOG_WARNING, "Not writing 'dvcC'/'dvvC' box. Requires -strict unofficial.\n");
        }

        const AVPacketSideData *hvce = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                                               track->st->codecpar->nb_coded_side_data,
                                                               AV_PKT_DATA_HEVC_CONF);
        if (hvce && mov->fc->strict_std_compliance <= FF_COMPLIANCE_UNOFFICIAL) {
            mov_write_hvce_tag(pb, hvce);
        } else if (hvce) {
            av_log(mov->fc, AV_LOG_WARNING, "Not writing 'hvcE' box. Requires -strict unofficial.\n");
        }
    }

    if (track->par->sample_aspect_ratio.den && track->par->sample_aspect_ratio.num) {
        mov_write_pasp_tag(pb, track);
    }

    sd = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                 track->st->codecpar->nb_coded_side_data,
                                 AV_PKT_DATA_FRAME_CROPPING);
    if (sd && sd->size >= sizeof(uint32_t) * 4) {
        uint64_t top    = AV_RL32(sd->data +  0);
        uint64_t bottom = AV_RL32(sd->data +  4);
        uint64_t left   = AV_RL32(sd->data +  8);
        uint64_t right  = AV_RL32(sd->data + 12);

        if ((left + right) >= track->par->width ||
            (top + bottom) >= track->height) {
            av_log(s, AV_LOG_ERROR, "Invalid cropping dimensions in stream side data\n");
            return AVERROR(EINVAL);
        }
        if (top || bottom || left || right)
            mov_write_clap_tag(pb, track, top, bottom, left, right);
    } else if (uncompressed_ycbcr)
        mov_write_clap_tag(pb, track, 0, 0, 0, 0);

    if (mov->encryption_scheme != MOV_ENC_NONE) {
        ff_mov_cenc_write_sinf_tag(track, pb, mov->encryption_kid);
    }

    if (mov->write_btrt &&
            ((ret = mov_write_btrt_tag(pb, track)) < 0))
        return ret;

    /* extra padding for avid stsd */
    /* https://developer.apple.com/library/mac/documentation/QuickTime/QTFF/QTFFChap2/qtff2.html#//apple_ref/doc/uid/TP40000939-CH204-61112 */
    if (avid)
        avio_wb32(pb, 0);

#if CONFIG_AVIF_MUXER
    if (track->mode == MODE_AVIF) {
        mov_write_ccst_tag(pb);
        if (mov->nb_streams > 0 && track == &mov->tracks[1])
            mov_write_aux_tag(pb, "auxi");
    }
#endif

    return update_size(pb, pos);
}

static int mov_write_rtp_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "rtp ");
    avio_wb32(pb, 0); /* Reserved */
    avio_wb16(pb, 0); /* Reserved */
    avio_wb16(pb, 1); /* Data-reference index */

    avio_wb16(pb, 1); /* Hint track version */
    avio_wb16(pb, 1); /* Highest compatible version */
    avio_wb32(pb, track->max_packet_size); /* Max packet size */

    avio_wb32(pb, 12); /* size */
    ffio_wfourcc(pb, "tims");
    avio_wb32(pb, track->timescale);

    return update_size(pb, pos);
}

static int mov_write_source_reference_tag(AVIOContext *pb, MOVTrack *track, const char *reel_name)
{
    uint64_t str_size =strlen(reel_name);
    int64_t pos = avio_tell(pb);

    if (str_size >= UINT16_MAX){
        av_log(NULL, AV_LOG_ERROR, "reel_name length %"PRIu64" is too large\n", str_size);
        avio_wb16(pb, 0);
        return AVERROR(EINVAL);
    }

    avio_wb32(pb, 0);                              /* size */
    ffio_wfourcc(pb, "name");                      /* Data format */
    avio_wb16(pb, str_size);                       /* string size */
    avio_wb16(pb, track->language);                /* langcode */
    avio_write(pb, reel_name, str_size);           /* reel name */
    return update_size(pb,pos);
}

static int mov_write_tmcd_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
#if 1
    int frame_duration;
    int nb_frames;
    AVDictionaryEntry *t = NULL;

    if (!track->st->avg_frame_rate.num || !track->st->avg_frame_rate.den) {
        av_log(NULL, AV_LOG_ERROR, "avg_frame_rate not set for tmcd track.\n");
        return AVERROR(EINVAL);
    } else {
        frame_duration = av_rescale(track->timescale, track->st->avg_frame_rate.den, track->st->avg_frame_rate.num);
        nb_frames      = ROUNDED_DIV(track->st->avg_frame_rate.num, track->st->avg_frame_rate.den);
    }

    if (nb_frames > 255) {
        av_log(NULL, AV_LOG_ERROR, "fps %d is too large\n", nb_frames);
        return AVERROR(EINVAL);
    }

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "tmcd");               /* Data format */
    avio_wb32(pb, 0);                       /* Reserved */
    avio_wb32(pb, 1);                       /* Data reference index */
    avio_wb32(pb, 0);                       /* Flags */
    avio_wb32(pb, track->timecode_flags);   /* Flags (timecode) */
    avio_wb32(pb, track->timescale);        /* Timescale */
    avio_wb32(pb, frame_duration);          /* Frame duration */
    avio_w8(pb, nb_frames);                 /* Number of frames */
    avio_w8(pb, 0);                         /* Reserved */

    t = av_dict_get(track->st->metadata, "reel_name", NULL, 0);
    if (t && utf8len(t->value) && track->mode != MODE_MP4)
        mov_write_source_reference_tag(pb, track, t->value);
    else
        avio_wb16(pb, 0); /* zero size */
#else

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "tmcd");               /* Data format */
    avio_wb32(pb, 0);                       /* Reserved */
    avio_wb32(pb, 1);                       /* Data reference index */
    if (track->par->extradata_size)
        avio_write(pb, track->par->extradata, track->par->extradata_size);
#endif
    return update_size(pb, pos);
}

static int mov_write_bin_data_tag(AVIOContext *pb, uint32_t tag)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    avio_wl32(pb, tag);
    avio_wb32(pb, 0); /* Reserved */
    avio_wb16(pb, 0); /* Reserved */
    avio_wb16(pb, 1); /* Data-reference index */
    avio_wb32(pb, 0); /* Reserved */
    return update_size(pb, pos);
}

static int mov_write_stsd_tag(AVFormatContext *s, AVIOContext *pb, MOVMuxContext *mov, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int ret = 0;
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "stsd");
    avio_wb32(pb, 0); /* version & flags */
    avio_wb32(pb, track->stsd_count);

    int stsd_index_back = track->last_stsd_index;
    for (track->last_stsd_index = 0;
         track->last_stsd_index < track->stsd_count;
         track->last_stsd_index++) {
    if (track->par->codec_type == AVMEDIA_TYPE_VIDEO)
        ret = mov_write_video_tag(s, pb, mov, track);
    else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO)
        ret = mov_write_audio_tag(s, pb, mov, track);
    else if (track->par->codec_type == AVMEDIA_TYPE_SUBTITLE)
        ret = mov_write_subtitle_tag(s, pb, track);
    else if (track->par->codec_tag == MKTAG('r','t','p',' '))
        ret = mov_write_rtp_tag(pb, track);
    else if (track->par->codec_tag == MKTAG('t','m','c','d'))
        ret = mov_write_tmcd_tag(pb, track);
    else if (track->par->codec_tag == MKTAG('g','p','m','d'))
        ret = mov_write_bin_data_tag(pb, track->par->codec_tag);
    else if (track->tag == MOV_MP4_DJMD_TAG ||
             track->tag == MOV_MP4_DBGI_TAG)
        ret = mov_write_bin_data_tag(pb, track->tag);

    if (ret < 0)
        break;
    }

    track->last_stsd_index = stsd_index_back;

    return ret < 0 ? ret : update_size_and_version(pb, pos, track->entry_version);
}

static int mov_write_ctts_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    MOVMuxContext *mov = s->priv_data;
    MOVCtts *ctts_entries;
    uint32_t entries = 0;
    uint32_t atom_size;
    int i;

    ctts_entries = av_malloc_array((track->entry + 1), sizeof(*ctts_entries)); /* worst case */
    if (!ctts_entries)
        return AVERROR(ENOMEM);
    ctts_entries[0].count = 1;
    ctts_entries[0].offset = track->cluster[0].cts;
    for (i = 1; i < track->entry; i++) {
        if (track->cluster[i].cts == ctts_entries[entries].offset) {
            ctts_entries[entries].count++; /* compress */
        } else {
            entries++;
            ctts_entries[entries].offset = track->cluster[i].cts;
            ctts_entries[entries].count = 1;
        }
    }
    entries++; /* last one */
    atom_size = 16 + (entries * 8);
    avio_wb32(pb, atom_size); /* size */
    ffio_wfourcc(pb, "ctts");
    if (mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
        avio_w8(pb, 1); /* version */
    else
        avio_w8(pb, 0); /* version */
    avio_wb24(pb, 0); /* flags */
    avio_wb32(pb, entries); /* entry count */
    for (i = 0; i < entries; i++) {
        avio_wb32(pb, ctts_entries[i].count);
        avio_wb32(pb, ctts_entries[i].offset);
    }
    av_free(ctts_entries);
    return atom_size;
}

static void mov_add_stts(AVIOContext *pb, MOVStts *run, unsigned count, int duration)
{
    if (run->count && (!count || run->duration != duration)) {
        avio_wb32(pb, run->count);
        avio_wb32(pb, run->duration);
        run->count = 0;
    }
    run->count   += count;
    run->duration = duration;
}

/* Number of samples a cluster is indexed as when each has its own duration */
static unsigned get_cluster_samples(const MOVTrack *track, int cluster_idx)
{
    return mov_indexes_audio_blocks(track) ? track->cluster[cluster_idx].entries : 1;
}

/* Delay of a first packet moved to DTS 0, which the first of its blocks carries */
static int get_blocks_delay(const MOVTrack *track, int cluster_idx)
{
    const MOVIentry *c = &track->cluster[cluster_idx];

    if (cluster_idx || c->dts || get_cluster_samples(track, cluster_idx) == 1)
        return 0;
    return c->pts - c->cts; /* the DTS of the packet */
}

/* Duration of the samples of a cluster, without the delay of the first one
 * and the rest that the last one takes */
static int get_sample_duration(MOVTrack *track, int cluster_idx)
{
    unsigned count = get_cluster_samples(track, cluster_idx);
    int duration = get_cluster_duration(track, cluster_idx) -
                   get_blocks_delay(track, cluster_idx);

    /* A trim or a gap only changes the last block. */
    if (count > 1 && duration > (count - 1LL) * track->par->frame_size)
        return track->par->frame_size;
    return duration / count;
}

/* Time to sample atom */
static int mov_write_stts_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb), end;
    MOVStts run = { 0 };

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "stts");
    avio_wb32(pb, 0); /* version & flags */
    avio_wb32(pb, 0); /* entry count */
    if (track->sample_size && !track->audio_vbr) {
        avio_wb32(pb, track->sample_count);
        avio_wb32(pb, 1);
    } else for (int i = 0; i < track->entry; i++) {
        int duration = get_cluster_duration(track, i);
        unsigned count = get_cluster_samples(track, i);
#if CONFIG_IAMFENC
        if (track->iamf && track->par->codec_id == AV_CODEC_ID_OPUS)
            duration = av_rescale(duration, OPUS_TIMESTAMP_RATE,
                                  track->par->sample_rate);
#endif
        if (count > 1) {
            int sample_duration = get_sample_duration(track, i);
            int delay = get_blocks_delay(track, i);
            mov_add_stts(pb, &run, 1, sample_duration + delay);
            if (count > 2)
                mov_add_stts(pb, &run, count - 2, sample_duration);
            duration -= (count - 1) * sample_duration + delay;
        }
        mov_add_stts(pb, &run, 1, duration);
    }
    mov_add_stts(pb, &run, 0, 0); /* flush the last run */
    end = avio_tell(pb);
    avio_seek(pb, pos + 12, SEEK_SET);
    avio_wb32(pb, (end - pos - 16) / 8);
    avio_seek(pb, end, SEEK_SET);
    return update_size(pb, pos);
}

static int mov_write_dref_tag(AVIOContext *pb)
{
    avio_wb32(pb, 28); /* size */
    ffio_wfourcc(pb, "dref");
    avio_wb32(pb, 0); /* version & flags */
    avio_wb32(pb, 1); /* entry count */

    avio_wb32(pb, 0xc); /* size */
    //FIXME add the alis and rsrc atom
    ffio_wfourcc(pb, "url ");
    avio_wb32(pb, 1); /* version & flags */

    return 28;
}

typedef struct MOVRollGroup {
    int count;    ///< consecutive samples in the group
    int distance; ///< samples to decode before them, or 0 without a description
} MOVRollGroup;

static void mov_write_roll_sgpd_tag(AVIOContext *pb, const MOVRollGroup *groups, int nb_groups)
{
    int nb_descriptions = 0;

    for (int i = 0; i < nb_groups; i++)
        nb_descriptions += groups[i].distance > 0;

    avio_wb32(pb, 24 + (nb_descriptions * 2)); /* size */
    ffio_wfourcc(pb, "sgpd");
    avio_wb32(pb, 1 << 24); /* fullbox */
    ffio_wfourcc(pb, "roll");
    avio_wb32(pb, 2); /* default_length */
    avio_wb32(pb, nb_descriptions); /* entry_count */
    for (int i = 0; i < nb_groups; i++)
        if (groups[i].distance)
            avio_wb16(pb, -groups[i].distance); /* roll_distance */
}

/* The descriptions follow index, 0 in the moov or 0x10000 in the fragment. */
static void mov_write_roll_sbgp_tag(AVIOContext *pb, const MOVRollGroup *groups,
                                    int nb_groups, int index)
{
    avio_wb32(pb, 20 + (nb_groups * 8)); /* size */
    ffio_wfourcc(pb, "sbgp");
    avio_wb32(pb, 0); /* fullbox */
    ffio_wfourcc(pb, "roll");
    avio_wb32(pb, nb_groups); /* entry_count */
    for (int i = 0; i < nb_groups; i++) {
        avio_wb32(pb, groups[i].count); /* sample_count */
        avio_wb32(pb, groups[i].distance ? ++index : 0); /* group_description_index */
    }
}

/* A fragment has its own descriptions: the packet duration is not known when
 * an empty moov is written. */
static int mov_write_opus_roll_groups(AVIOContext *pb, MOVTrack *track, int fragment)
{
    const int history = fragment ? FF_ARRAY_ELEMS(track->roll_history) : 0;
    MOVRollGroup *groups;
    int nb_groups = 0;

    const int OPUS_SEEK_PREROLL_MS = 80;
    int roll_samples = av_rescale_q(OPUS_SEEK_PREROLL_MS,
                                    (AVRational){1, 1000},
                                    (AVRational){1, OPUS_TIMESTAMP_RATE});

    if (!track->entry)
        return 0;

    groups = av_malloc_array(track->entry, sizeof(*groups));
    if (!groups)
        return AVERROR(ENOMEM);

    for (int i = 0; i < track->entry; i++) {
        int roll_samples_remaining = roll_samples;
        int distance = 0;
        for (int j = i - 1; j >= -history; j--) {
            int duration = j >= 0 ? get_cluster_duration(track, j) : track->roll_history[history + j];
            roll_samples_remaining -= duration;
            distance++;
            if (roll_samples_remaining <= 0)
                break;
        }
        /* We don't have enough preceding samples to compute a valid
           roll_distance here, so this sample can't be independently
           decoded. */
        if (roll_samples_remaining > 0)
            distance = 0;
        /* Verify distance is a maximum of 32 (2.5ms) packets. */
        if (distance > 32) {
            nb_groups = 0;
            break;
        }
        if (i && distance == groups[nb_groups - 1].distance)
            groups[nb_groups - 1].count++;
        else
            groups[nb_groups++] = (MOVRollGroup){ 1, distance };
    }

    if (nb_groups > 1 || (nb_groups && groups[0].distance)) {
        mov_write_roll_sgpd_tag(pb, groups, nb_groups);
        mov_write_roll_sbgp_tag(pb, groups, nb_groups, fragment ? 0x10000 : 0);
    }
    av_free(groups);
    return 0;
}

static int mov_write_stbl_tag(AVFormatContext *s, AVIOContext *pb, MOVMuxContext *mov, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int ret = 0;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "stbl");
    if ((ret = mov_write_stsd_tag(s, pb, mov, track)) < 0)
        return ret;
    mov_write_stts_tag(pb, track);
    if ((track->par->codec_type == AVMEDIA_TYPE_VIDEO ||
         track->par->codec_id == AV_CODEC_ID_TRUEHD ||
         track->par->codec_id == AV_CODEC_ID_MPEGH_3D_AUDIO ||
         (track->par->codec_id == AV_CODEC_ID_AAC && track->par->profile == AV_PROFILE_AAC_USAC) ||
         track->par->codec_tag == MKTAG('r','t','p',' ')) &&
        track->has_keyframes && track->has_keyframes < track->entry)
        mov_write_stss_tag(pb, track, MOV_SYNC_SAMPLE);
    if (track->par->codec_type == AVMEDIA_TYPE_VIDEO && track->has_disposable && track->entry)
        mov_write_sdtp_tag(pb, track);
    if (track->mode == MODE_MOV && track->flags & MOV_TRACK_STPS)
        mov_write_stss_tag(pb, track, MOV_PARTIAL_SYNC_SAMPLE);
    if (track->par->codec_type == AVMEDIA_TYPE_VIDEO &&
        track->flags & MOV_TRACK_CTTS && track->entry) {

        if ((ret = mov_write_ctts_tag(s, pb, track)) < 0)
            return ret;
    }
    mov_write_stsc_tag(pb, track);
    mov_write_stsz_tag(pb, track);
    mov_write_stco_tag(pb, track);
    if ((track->cenc.aes_ctr || track->cenc.aes_cbc) && track->entry) {
        ff_mov_cenc_write_stbl_atoms(&track->cenc, pb, mov->moov_file_offset, 1);
        if (!(mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED)){
            track->cenc.total_info_needed = 0;
        }
    }
    if (track->par->codec_id == AV_CODEC_ID_AAC) {
        /* Each frame needs the one before it. */
        MOVRollGroup group = { track->sample_count, 1 };

        /* The fragments use the same description. */
        if (track->entry || mov->flags & FF_MOV_FLAG_FRAGMENT)
            mov_write_roll_sgpd_tag(pb, &group, 1);
        if (track->entry)
            mov_write_roll_sbgp_tag(pb, &group, 1, 0);
    } else if (track->par->codec_id == AV_CODEC_ID_OPUS) {
        if ((ret = mov_write_opus_roll_groups(pb, track, 0)) < 0)
            return ret;
    }
    return update_size(pb, pos);
}

static int mov_write_dinf_tag(AVIOContext *pb)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "dinf");
    mov_write_dref_tag(pb);
    return update_size(pb, pos);
}

static int mov_write_nmhd_tag(AVIOContext *pb)
{
    avio_wb32(pb, 12);
    ffio_wfourcc(pb, "nmhd");
    avio_wb32(pb, 0);
    return 12;
}

static int mov_write_sthd_tag(AVIOContext *pb)
{
    avio_wb32(pb, 12);
    ffio_wfourcc(pb, "sthd");
    avio_wb32(pb, 0);
    return 12;
}

static int mov_write_tcmi_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    const char *font = "Lucida Grande";
    avio_wb32(pb, 0);                   /* size */
    ffio_wfourcc(pb, "tcmi");           /* timecode media information atom */
    avio_wb32(pb, 0);                   /* version & flags */
    avio_wb16(pb, 0);                   /* text font */
    avio_wb16(pb, 0);                   /* text face */
    avio_wb16(pb, 12);                  /* text size */
    avio_wb16(pb, 0);                   /* (unknown, not in the QT specs...) */
    avio_wb16(pb, 0x0000);              /* text color (red) */
    avio_wb16(pb, 0x0000);              /* text color (green) */
    avio_wb16(pb, 0x0000);              /* text color (blue) */
    avio_wb16(pb, 0xffff);              /* background color (red) */
    avio_wb16(pb, 0xffff);              /* background color (green) */
    avio_wb16(pb, 0xffff);              /* background color (blue) */
    avio_w8(pb, strlen(font));          /* font len (part of the pascal string) */
    avio_write(pb, font, strlen(font)); /* font name */
    return update_size(pb, pos);
}

static int mov_write_gmhd_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0);      /* size */
    ffio_wfourcc(pb, "gmhd");
    avio_wb32(pb, 0x18);   /* gmin size */
    ffio_wfourcc(pb, "gmin");/* generic media info */
    avio_wb32(pb, 0);      /* version & flags */
    avio_wb16(pb, 0x40);   /* graphics mode = */
    avio_wb16(pb, 0x8000); /* opColor (r?) */
    avio_wb16(pb, 0x8000); /* opColor (g?) */
    avio_wb16(pb, 0x8000); /* opColor (b?) */
    avio_wb16(pb, 0);      /* balance */
    avio_wb16(pb, 0);      /* reserved */

    /*
     * This special text atom is required for
     * Apple Quicktime chapters. The contents
     * don't appear to be documented, so the
     * bytes are copied verbatim.
     */
    if (track->tag != MKTAG('c','6','0','8')) {
        avio_wb32(pb, 0x2C);   /* size */
        ffio_wfourcc(pb, "text");
        avio_wb16(pb, 0x01);
        avio_wb32(pb, 0x00);
        avio_wb32(pb, 0x00);
        avio_wb32(pb, 0x00);
        avio_wb32(pb, 0x01);
        avio_wb32(pb, 0x00);
        avio_wb32(pb, 0x00);
        avio_wb32(pb, 0x00);
        avio_wb32(pb, 0x00004000);
        avio_wb16(pb, 0x0000);
    }

    if (track->par->codec_tag == MKTAG('t','m','c','d')) {
        int64_t tmcd_pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size */
        ffio_wfourcc(pb, "tmcd");
        mov_write_tcmi_tag(pb, track);
        update_size(pb, tmcd_pos);
    } else if (track->par->codec_tag == MKTAG('g','p','m','d')) {
        int64_t gpmd_pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size */
        ffio_wfourcc(pb, "gpmd");
        avio_wb32(pb, 0); /* version */
        update_size(pb, gpmd_pos);
    } else if (track->tag == MOV_MP4_DBGI_TAG) {
        avio_wb32(pb, 12);
        avio_wl32(pb, MOV_MP4_DBGI_TAG);
        avio_wb32(pb, 0);
    } else if (track->tag == MOV_MP4_DJMD_TAG) {
        avio_wb32(pb, 8);
        avio_wl32(pb, MOV_MP4_DJMD_TAG);
    }
    return update_size(pb, pos);
}

static int mov_write_smhd_tag(AVIOContext *pb)
{
    avio_wb32(pb, 16); /* size */
    ffio_wfourcc(pb, "smhd");
    avio_wb32(pb, 0); /* version & flags */
    avio_wb16(pb, 0); /* reserved (balance, normally = 0) */
    avio_wb16(pb, 0); /* reserved */
    return 16;
}

static uint16_t mov_graphics_mode(MOVTrack *track)
{
    if (track->mode != MODE_MOV)
        return 0; /* ISO/IEC 14496-12 doesn't define any other modes */

    switch (track->par->alpha_mode) {
    default:                         return MOV_GRAPHICS_MODE_COPY;
    case AVALPHA_MODE_STRAIGHT:      return MOV_GRAPHICS_MODE_STRAIGHT_ALPHA;
    case AVALPHA_MODE_PREMULTIPLIED: return MOV_GRAPHICS_MODE_PREMUL_BLACK_ALPHA;
    }
}

static int mov_write_vmhd_tag(AVIOContext *pb, MOVTrack *track)
{
    avio_wb32(pb, 0x14); /* size (always 0x14) */
    ffio_wfourcc(pb, "vmhd");
    avio_wb32(pb, 0x01); /* version & flags */
    avio_wb16(pb, mov_graphics_mode(track));
    for (int i = 0; i < 3; i++)
        avio_wb16(pb, 0); /* opcolor */
    return 0x14;
}

static int is_clcp_track(MOVTrack *track)
{
    return track->tag == MKTAG('c','7','0','8') ||
           track->tag == MKTAG('c','6','0','8');
}

static int mov_write_hdlr_tag(AVFormatContext *s, AVIOContext *pb, MOVTrack *track)
{
    MOVMuxContext *mov = s->priv_data;
    const char *hdlr, *descr = NULL, *hdlr_type = NULL;
    int64_t pos = avio_tell(pb);
    size_t descr_len;

    hdlr      = "dhlr";
    hdlr_type = "url ";
    descr     = "DataHandler";

    if (track) {
        hdlr = (track->mode == MODE_MOV) ? "mhlr" : "\0\0\0\0";
        if (track->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            if (track->mode == MODE_AVIF) {
                hdlr_type = (track == &mov->tracks[0]) ? "pict" : "auxv";
                descr     = "PictureHandler";
            } else {
                hdlr_type = "vide";
                descr     = "VideoHandler";
            }
        } else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO) {
            hdlr_type = "soun";
            descr     = "SoundHandler";
        } else if (track->par->codec_type == AVMEDIA_TYPE_SUBTITLE) {
            if (is_clcp_track(track)) {
                hdlr_type = "clcp";
                descr = "ClosedCaptionHandler";
            } else {
                if (track->tag == MKTAG('t','x','3','g')) {
                    hdlr_type = "sbtl";
                } else if (track->tag == MKTAG('m','p','4','s')) {
                    hdlr_type = "subp";
                } else if (track->tag == MOV_MP4_TTML_TAG) {
                    hdlr_type = "subt";
                } else {
                    hdlr_type = "text";
                }
                descr = "SubtitleHandler";
            }
        } else if (track->par->codec_tag == MKTAG('r','t','p',' ')) {
            hdlr_type = "hint";
            descr     = "HintHandler";
        } else if (track->par->codec_tag == MKTAG('t','m','c','d')) {
            hdlr_type = "tmcd";
            descr = "TimeCodeHandler";
        } else if (track->par->codec_tag == MKTAG('g','p','m','d')) {
            hdlr_type = "meta";
            descr = "GoPro MET"; // GoPro Metadata
        } else if (track->tag == MOV_MP4_DJMD_TAG) {
            hdlr_type = "meta";
            descr = "CAM meta";
        } else if (track->tag == MOV_MP4_DBGI_TAG) {
            hdlr_type = "meta";
            descr = "CAM dbgi";
        } else {
            av_log(s, AV_LOG_WARNING,
                   "Unknown hdlr_type for %s, writing dummy values\n",
                   av_fourcc2str(track->par->codec_tag));
        }
        if (track->st) {
            // hdlr.name is used by some players to identify the content title
            // of the track. So if an alternate handler description is
            // specified, use it.
            AVDictionaryEntry *t;
            t = av_dict_get(track->st->metadata, "handler_name", NULL, 0);
            if (t && utf8len(t->value))
                descr = t->value;
        }
    }

    if (mov->empty_hdlr_name) /* expressly allowed by QTFF and not prohibited in ISO 14496-12 8.4.3.3 */
        descr = "";

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "hdlr");
    avio_wb32(pb, 0); /* Version & flags */
    avio_write(pb, hdlr, 4); /* handler */
    ffio_wfourcc(pb, hdlr_type); /* handler type */
    avio_wb32(pb, 0); /* reserved */
    avio_wb32(pb, 0); /* reserved */
    avio_wb32(pb, 0); /* reserved */
    descr_len = strlen(descr);
    if (!track || track->mode == MODE_MOV)
        avio_w8(pb, descr_len); /* pascal string */
    avio_write(pb, descr, descr_len); /* handler description */
    if (track && track->mode != MODE_MOV)
        avio_w8(pb, 0); /* c string */
    return update_size(pb, pos);
}

#if CONFIG_AVIF_MUXER
static int mov_write_pitm_tag(AVIOContext *pb, int item_id)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "pitm");
    avio_wb32(pb, 0); /* Version & flags */
    avio_wb16(pb, item_id); /* item_id */
    return update_size(pb, pos);
}

static int mov_write_iloc_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "iloc");
    avio_wb32(pb, 0); /* Version & flags */
    avio_w8(pb, (4 << 4) + 4); /* offset_size(4) and length_size(4) */
    avio_w8(pb, 0); /* base_offset_size(4) and reserved(4) */
    avio_wb16(pb, mov->nb_streams); /* item_count */

    for (int i = 0; i < mov->nb_streams; i++) {
        avio_wb16(pb, i + 1); /* item_id */
        avio_wb16(pb, 0); /* data_reference_index */
        avio_wb16(pb, 1); /* extent_count */
        mov->avif_extent_pos[i] = avio_tell(pb);
        avio_wb32(pb, 0); /* extent_offset (written later) */
        // For animated AVIF, we simply write the first packet's size.
        avio_wb32(pb, mov->avif_extent_length[i]); /* extent_length */
    }

    return update_size(pb, pos);
}

static int mov_write_iinf_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t iinf_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "iinf");
    avio_wb32(pb, 0); /* Version & flags */
    avio_wb16(pb, mov->nb_streams); /* entry_count */

    av_assert2(mov->nb_streams <= 2);
    for (int i = 0; i < mov->nb_streams; i++) {
        int64_t infe_pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size */
        ffio_wfourcc(pb, "infe");
        avio_w8(pb, 0x2); /* Version */
        avio_wb24(pb, !!i); /* flags (0x1 == hidden) */
        avio_wb16(pb, i + 1); /* item_id */
        avio_wb16(pb, 0); /* item_protection_index */
        avio_write(pb, "av01", 4); /* item_type */
        avio_write(pb, !i ? "Color\0" : "Alpha\0", 6); /* item_name */
        update_size(pb, infe_pos);
    }

    return update_size(pb, iinf_pos);
}


static int mov_write_iref_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t auxl_pos;
    int64_t iref_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "iref");
    avio_wb32(pb, 0); /* Version & flags */

    auxl_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "auxl");
    avio_wb16(pb, 2); /* from_item_ID */
    avio_wb16(pb, 1); /* reference_count */
    avio_wb16(pb, 1); /* to_item_ID */
    update_size(pb, auxl_pos);

    return update_size(pb, iref_pos);
}

static int mov_write_ispe_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s,
                              int stream_index)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ispe");
    avio_wb32(pb, 0); /* Version & flags */
    avio_wb32(pb, s->streams[stream_index]->codecpar->width); /* image_width */
    avio_wb32(pb, s->streams[stream_index]->codecpar->height); /* image_height */
    return update_size(pb, pos);
}

static int mov_write_pixi_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s,
                              int stream_index)
{
    MOVTrack *trk = &mov->tracks[stream_index];
    int64_t pos = avio_tell(pb);
    const AVPixFmtDescriptor *pixdesc =
        av_pix_fmt_desc_get(s->streams[stream_index]->codecpar->format);
    int depth, nb_components;
    if (pixdesc->nb_components > 0) {
        depth = pixdesc->comp[0].depth;
        nb_components = pixdesc->nb_components;
    } else {
        depth = trk->av1_depth;
        nb_components = trk->av1_color.mono_chrome ? 1 : 3;
    }
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "pixi");
    avio_wb32(pb, 0); /* Version & flags */
    avio_w8(pb, nb_components); /* num_channels */
    for (int i = 0; i < nb_components; ++i)
        avio_w8(pb, depth); /* bits_per_channel */
    return update_size(pb, pos);
}

static int mov_write_ipco_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ipco");
    for (int i = 0; i < mov->nb_streams; i++) {
        mov_write_ispe_tag(pb, mov, s, i);
        mov_write_pixi_tag(pb, mov, s, i);
        mov_write_av1c_tag(pb, &mov->tracks[i]);
        if (!i)
            mov_write_colr_tag(s, pb, &mov->tracks[0], 0);
        else
            mov_write_aux_tag(pb, "auxC");
    }
    return update_size(pb, pos);
}

static int mov_write_ipma_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ipma");
    avio_wb32(pb, 0); /* Version & flags */
    avio_wb32(pb, mov->nb_streams); /* entry_count */

    for (int i = 0, index = 1; i < mov->nb_streams; i++) {
        avio_wb16(pb, i + 1); /* item_ID */
        avio_w8(pb, 4); /* association_count */

        // ispe association.
        avio_w8(pb, index++); /* essential and property_index */
        // pixi association.
        avio_w8(pb, index++); /* essential and property_index */
        // av1C association.
        avio_w8(pb, 0x80 | index++); /* essential and property_index */
        // colr/auxC association.
        avio_w8(pb, index++); /* essential and property_index */
    }
    return update_size(pb, pos);
}

static int mov_write_iprp_tag(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "iprp");
    mov_write_ipco_tag(pb, mov, s);
    mov_write_ipma_tag(pb, mov, s);
    return update_size(pb, pos);
}
#endif

static int mov_write_hmhd_tag(AVIOContext *pb)
{
    /* This atom must be present, but leaving the values at zero
     * seems harmless. */
    avio_wb32(pb, 28); /* size */
    ffio_wfourcc(pb, "hmhd");
    avio_wb32(pb, 0); /* version, flags */
    avio_wb16(pb, 0); /* maxPDUsize */
    avio_wb16(pb, 0); /* avgPDUsize */
    avio_wb32(pb, 0); /* maxbitrate */
    avio_wb32(pb, 0); /* avgbitrate */
    avio_wb32(pb, 0); /* reserved */
    return 28;
}

static int mov_write_minf_tag(AVFormatContext *s, AVIOContext *pb, MOVMuxContext *mov, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int ret;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "minf");
    if (track->par->codec_type == AVMEDIA_TYPE_VIDEO)
        mov_write_vmhd_tag(pb, track);
    else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO)
        mov_write_smhd_tag(pb);
    else if (track->par->codec_type == AVMEDIA_TYPE_SUBTITLE) {
        if (track->tag == MKTAG('t','e','x','t') || is_clcp_track(track)) {
            mov_write_gmhd_tag(pb, track);
        } else if (track->tag == MOV_MP4_TTML_TAG) {
            mov_write_sthd_tag(pb);
        } else {
            mov_write_nmhd_tag(pb);
        }
    } else if (track->tag == MKTAG('r','t','p',' ')) {
        mov_write_hmhd_tag(pb);
    } else if (track->tag == MKTAG('t','m','c','d')) {
        if (track->mode != MODE_MOV)
            mov_write_nmhd_tag(pb);
        else
            mov_write_gmhd_tag(pb, track);
    } else if (track->tag == MKTAG('g','p','m','d') ||
               track->tag == MOV_MP4_DJMD_TAG ||
               track->tag == MOV_MP4_DBGI_TAG) {
        mov_write_gmhd_tag(pb, track);
    }
    if (track->mode == MODE_MOV) /* ISO 14496-12 8.4.3.1 specifies hdlr only within mdia or meta boxes */
        mov_write_hdlr_tag(s, pb, NULL);
    mov_write_dinf_tag(pb);
    if ((ret = mov_write_stbl_tag(s, pb, mov, track)) < 0)
        return ret;
    return update_size(pb, pos);
}

/* No fragments follow the moov being written, so its edits are finite. */
static int mov_moov_is_final(const MOVMuxContext *mov)
{
    return !(mov->flags & FF_MOV_FLAG_FRAGMENT) ||
           (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED && mov->moov_written) ||
           (mov->writing_trailer && !mov->moov_written && mov->mdat_size &&
            !(mov->flags & FF_MOV_FLAG_EMPTY_MOOV));
}

/* The sample tables of the moov have the packets written now. */
static int mov_packet_uses_stbl(const MOVMuxContext *mov)
{
    return !(mov->flags & FF_MOV_FLAG_FRAGMENT) ||
           mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED ||
           (!mov->moov_written && !(mov->flags & FF_MOV_FLAG_EMPTY_MOOV));
}

/* Like QuickTime, round up only if the movie timescale is finer. */
static int64_t mov_to_movie_time(const MOVMuxContext *mov, const MOVTrack *track, int64_t time)
{
    return av_rescale_rnd(time, mov->movie_timescale, track->timescale,
                          mov->movie_timescale > track->timescale ? AV_ROUND_INF : AV_ROUND_ZERO);
}

/* The duration of the media timeline: the sum of the stts deltas. */
static int64_t mov_media_duration(const MOVTrack *track)
{
    if (track->par->codec_type == AVMEDIA_TYPE_AUDIO && !track->audio_vbr &&
        track->timescale == track->par->sample_rate)
        return (uint32_t)track->sample_count;
    if (!track->entry)
        return 0;
    return av_sat_sub64(mov_track_end_dts(track), track->cluster[0].dts);
}

/* Presentation time at which the edit list starts the track. */
static int64_t mov_edit_origin(const MOVTrack *track)
{
    return FFMAX(track->edit_start + track->priming, 0);
}

/* Movie time before the track starts, written as an empty edit. */
static int64_t mov_empty_edit(const MOVMuxContext *mov, const MOVTrack *track)
{
    return FFMAX(mov_to_movie_time(mov, track, mov_edit_origin(track)) - mov->movie_start, 0);
}

/* A sample table has no absolute time, so the start shared by all tracks is
 * not written. In fragments it is in tfdt. */
static void mov_set_movie_start(MOVMuxContext *mov)
{
    int64_t start = INT64_MAX;

    for (int i = 0; i < mov->nb_streams && !(mov->flags & FF_MOV_FLAG_EMPTY_MOOV); i++) {
        const MOVTrack *track = &mov->tracks[i];

        if (track->entry && !is_cover_image(track->st))
            start = FFMIN(start, mov_to_movie_time(mov, track, mov_edit_origin(track)));
    }
    mov->movie_start = mov->use_editlist && start != INT64_MAX ? start : 0;
}

/* The duration of the track after edits, with an empty edit before them. */
static int64_t mov_track_movie_duration(const MOVMuxContext *mov, const MOVTrack *track)
{
    if (!track->entry)
        return 0;
    if (mov->use_editlist)
        return mov_empty_edit(mov, track) + track->edit_duration;
    return mov_to_movie_time(mov, track, mov_media_duration(track));
}

static int mov_mdhd_mvhd_tkhd_version(MOVMuxContext *mov, MOVTrack *track, int64_t duration)
{
    if (track && track->mode == MODE_ISM)
        return 1;
    if (duration < INT32_MAX)
        return 0;
    return 1;
}

static int mov_write_mdhd_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track)
{
    int64_t duration = mov_media_duration(track);
    int version = mov_mdhd_mvhd_tkhd_version(mov, track, duration);

    (version == 1) ? avio_wb32(pb, 44) : avio_wb32(pb, 32); /* size */
    ffio_wfourcc(pb, "mdhd");
    avio_w8(pb, version);
    avio_wb24(pb, 0); /* flags */
    if (version == 1) {
        avio_wb64(pb, track->time);
        avio_wb64(pb, track->time);
    } else {
        avio_wb32(pb, track->time); /* creation time */
        avio_wb32(pb, track->time); /* modification time */
    }
    avio_wb32(pb, track->timescale); /* time scale (sample rate for audio) */
    if (!track->entry && mov->mode == MODE_ISM)
        duration = -1; /* unknown duration */
    (version == 1) ? avio_wb64(pb, duration) : avio_wb32(pb, duration); /* duration */
    avio_wb16(pb, track->language); /* language */
    avio_wb16(pb, 0); /* reserved (quality) */

    if (version != 0 && track->mode == MODE_MOV) {
        av_log(NULL, AV_LOG_ERROR,
               "FATAL error, file duration too long for timebase, this file will not be\n"
               "playable with QuickTime. Choose a different timebase with "
               "-video_track_timescale or a different container format\n");
    }

    return 32;
}

static int mov_write_mdia_tag(AVFormatContext *s, AVIOContext *pb,
                              MOVMuxContext *mov, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int ret;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "mdia");
    mov_write_mdhd_tag(pb, mov, track);
    mov_write_hdlr_tag(s, pb, track);
    if ((ret = mov_write_minf_tag(s, pb, mov, track)) < 0)
        return ret;
    return update_size(pb, pos);
}

/* transformation matrix
     |a  b  u|
     |c  d  v|
     |tx ty w| */
static void write_matrix(AVIOContext *pb, int16_t a, int16_t b, int16_t c,
                         int16_t d, int16_t tx, int16_t ty)
{
    avio_wb32(pb, a << 16);  /* 16.16 format */
    avio_wb32(pb, b << 16);  /* 16.16 format */
    avio_wb32(pb, 0);        /* u in 2.30 format */
    avio_wb32(pb, c << 16);  /* 16.16 format */
    avio_wb32(pb, d << 16);  /* 16.16 format */
    avio_wb32(pb, 0);        /* v in 2.30 format */
    avio_wb32(pb, tx << 16); /* 16.16 format */
    avio_wb32(pb, ty << 16); /* 16.16 format */
    avio_wb32(pb, 1 << 30);  /* w in 2.30 format */
}

static int mov_write_tkhd_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track, AVStream *st)
{
    int64_t duration = mov_track_movie_duration(mov, track);
    int version;
    int flags   = MOV_TKHD_FLAG_IN_MOVIE | MOV_TKHD_FLAG_IN_PREVIEW;
    int group   = 0;

    uint32_t *display_matrix = NULL;
    int       i;

#if CONFIG_AVIF_MUXER
    if (mov->mode == MODE_AVIF)
        if (!mov->avif_loop_count)
            duration = INT64_MAX;
        else
            duration *= mov->avif_loop_count;
#endif

    if (st) {
        const AVPacketSideData *sd;
        if (mov->per_stream_grouping)
            group = st->index;
        else if (mov->mode != MODE_MP4 || mov->nb_streams > 1)
            group = st->codecpar->codec_type;

        sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                     st->codecpar->nb_coded_side_data,
                                     AV_PKT_DATA_DISPLAYMATRIX);
        if (sd && sd->size == 9 * sizeof(*display_matrix))
            display_matrix = (uint32_t *)sd->data;
    }

    if (mov->mode == MODE_MOV)
        flags |= MOV_TKHD_FLAG_IN_POSTER;
    /* QuickTime hint tracks are not part of the movie, preview or poster */
    if (mov->mode == MODE_MOV && track->tag == MKTAG('r','t','p',' '))
        flags = 0;
    /* auxiliary image sequences are not displayed as such */
    if (mov->mode == MODE_AVIF && track != &mov->tracks[0])
        flags &= ~(MOV_TKHD_FLAG_IN_MOVIE | MOV_TKHD_FLAG_IN_PREVIEW);
    if (track->flags & MOV_TRACK_ENABLED)
        flags |= MOV_TKHD_FLAG_ENABLED;

    version = mov_mdhd_mvhd_tkhd_version(mov, track, duration);

    (version == 1) ? avio_wb32(pb, 104) : avio_wb32(pb, 92); /* size */
    ffio_wfourcc(pb, "tkhd");
    avio_w8(pb, version);
    avio_wb24(pb, flags);
    if (version == 1) {
        avio_wb64(pb, track->time);
        avio_wb64(pb, track->time);
    } else {
        avio_wb32(pb, track->time); /* creation time */
        avio_wb32(pb, track->time); /* modification time */
    }
    avio_wb32(pb, track->track_id); /* track-id */
    avio_wb32(pb, 0); /* reserved */
    if (!track->entry && mov->mode == MODE_ISM)
        (version == 1) ? avio_wb64(pb, UINT64_C(0xffffffffffffffff)) : avio_wb32(pb, 0xffffffff);
    else if (!track->entry)
        (version == 1) ? avio_wb64(pb, 0) : avio_wb32(pb, 0);
    else
        (version == 1) ? avio_wb64(pb, duration) : avio_wb32(pb, duration);

    avio_wb32(pb, 0); /* reserved */
    avio_wb32(pb, 0); /* reserved */
    avio_wb16(pb, 0); /* layer */
    avio_wb16(pb, group); /* alternate group) */
    /* Volume, only for audio */
    if (track->par->codec_type == AVMEDIA_TYPE_AUDIO)
        avio_wb16(pb, 0x0100);
    else
        avio_wb16(pb, 0);
    avio_wb16(pb, 0); /* reserved */

    /* Matrix structure */
    if (display_matrix) {
        for (i = 0; i < 9; i++)
            avio_wb32(pb, display_matrix[i]);
    } else {
        write_matrix(pb,  1,  0,  0,  1, 0, 0);
    }
    /* Track width and height, for visual only */
    if (st && (track->par->codec_type == AVMEDIA_TYPE_VIDEO ||
               track->par->codec_type == AVMEDIA_TYPE_SUBTITLE)) {
        int64_t track_width_1616;
        if (track->mode == MODE_MOV || track->mode == MODE_AVIF) {
            track_width_1616 = track->par->width * 0x10000ULL;
        } else {
            track_width_1616 = av_rescale(st->sample_aspect_ratio.num,
                                                  track->par->width * 0x10000LL,
                                                  st->sample_aspect_ratio.den);
            if (!track_width_1616 ||
                track->height != track->par->height ||
                track_width_1616 > UINT32_MAX)
                track_width_1616 = track->par->width * 0x10000ULL;
        }
        if (track_width_1616 > UINT32_MAX) {
            av_log(mov->fc, AV_LOG_WARNING, "track width is too large\n");
            track_width_1616 = 0;
        }
        avio_wb32(pb, track_width_1616);
        if (track->height > 0xFFFF) {
            av_log(mov->fc, AV_LOG_WARNING, "track height is too large\n");
            avio_wb32(pb, 0);
        } else
            avio_wb32(pb, track->height * 0x10000U);
    } else {
        avio_wb32(pb, 0);
        avio_wb32(pb, 0);
    }
    return 0x5c;
}

static int mov_write_tapt_tag(AVIOContext *pb, MOVTrack *track)
{
    int32_t width = av_rescale(track->par->sample_aspect_ratio.num, track->par->width,
                               track->par->sample_aspect_ratio.den);

    int64_t pos = avio_tell(pb);

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "tapt");

    avio_wb32(pb, 20);
    ffio_wfourcc(pb, "clef");
    avio_wb32(pb, 0);
    avio_wb32(pb, width << 16);
    avio_wb32(pb, track->par->height << 16);

    avio_wb32(pb, 20);
    ffio_wfourcc(pb, "prof");
    avio_wb32(pb, 0);
    avio_wb32(pb, width << 16);
    avio_wb32(pb, track->par->height << 16);

    avio_wb32(pb, 20);
    ffio_wfourcc(pb, "enof");
    avio_wb32(pb, 0);
    avio_wb32(pb, track->par->width << 16);
    avio_wb32(pb, track->par->height << 16);

    return update_size(pb, pos);
}

static int mov_write_elst_entry(AVIOContext *pb, int version,
                                int64_t duration, int64_t media_time)
{
    if (version == 1) {
        avio_wb64(pb, duration);
        avio_wb64(pb, media_time);
    } else {
        avio_wb32(pb, duration);
        avio_wb32(pb, media_time);
    }
    avio_wb32(pb, 0x00010000);
    return 1;
}

/* Make the media timeline contiguous, only an edit list has the gaps. */
static void mov_remove_gaps(MOVTrack *track)
{
    int64_t removed = 0;
    int n = 0;

    if (track->gaps_removed)
        return;
    track->gaps_removed = 1;
    for (int i = 0; i < track->entry; i++) {
        while (n < track->nb_gaps && track->cluster[i].dts > track->gaps[n].dts)
            removed += track->gaps[n++].duration;
        track->cluster[i].dts -= removed;
    }
    track->track_duration -= removed;
}

// This box is written in the following cases:
//   * Seems important for the psp playback. Without it the movie seems to hang.
//   * Used for specifying the looping behavior of animated AVIF (as specified
//   in Section 9.6 of the HEIF specification ISO/IEC 23008-12).
static int mov_write_edts_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track)
{
    /* For fragmented files, we don't know the full length yet. Setting
     * duration to 0 allows us to only specify the offset, including
     * the rest of the content (from all future fragments) without specifying
     * an explicit duration. */
    int64_t duration = mov_moov_is_final(mov) ? track->edit_duration : 0;
    int version = duration < INT32_MAX ? 0 : 1;
    int entry_count = 0;
    int64_t delay, start_ct = track->start_cts;
    int64_t start_dts = track->start_dts;
    int64_t pos = avio_tell(pb), end_pos, time = 0;
    int flags = 0;

    if (track->entry) {
        if (start_dts != track->cluster[0].dts || (start_ct != track->cluster[0].cts && track->cluster[0].dts >= 0)) {

            av_log(mov->fc, AV_LOG_DEBUG,
                   "EDTS using dts:%"PRId64" cts:%d instead of dts:%"PRId64" cts:%"PRId64" tid:%d\n",
                   track->cluster[0].dts, track->cluster[0].cts,
                   start_dts, start_ct, track->track_id);
            start_dts = track->cluster[0].dts;
            start_ct  = track->cluster[0].cts;
        }
    }

    delay = mov_to_movie_time(mov, track, start_dts + start_ct + track->priming);
    if (!mov_packet_uses_stbl(mov)) {
        /* In fragments, tfdt has a late start. */
        start_dts = FFMIN(start_dts, 0);
        delay     = 0;
    }

#if CONFIG_AVIF_MUXER
    if (mov->mode == MODE_AVIF) {
        delay = 0;
        // Section 9.6.3 of ISO/IEC 23008-12: flags specifies repetition of the
        // edit list as follows: (flags & 1) equal to 0 specifies that the edit
        // list is not repeated, while (flags & 1) equal to 1 specifies that the
        // edit list is repeated.
        flags = mov->avif_loop_count != 1;
        start_ct = 0;
    }
#endif

    version |= delay >= INT32_MAX || start_dts < -INT32_MAX ||
               (track->nb_gaps && mov_media_duration(track) >= INT32_MAX);

    /* write the atom data */
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "edts");
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "elst");
    avio_w8(pb, version);
    avio_wb24(pb, flags); /* flags */
    avio_wb32(pb, 0); /* entry count */

    if (delay > 0) { /* add an empty edit to delay presentation */
        /* In the positive delay case, the delay includes the cts
         * offset, and the second edit list entry below trims out
         * the same amount from the actual content. This makes sure
         * that the offset last sample is included in the edit
         * list duration as well. */
        int64_t empty = mov_empty_edit(mov, track);

        track->movie_origin = mov_edit_origin(track) -
                              av_rescale(empty, track->timescale, mov->movie_timescale);
        if (empty)
            entry_count += mov_write_elst_entry(pb, version, empty, -1);
        start_ct += track->priming;
    } else if (mov->mode != MODE_AVIF) {
        /* Avoid accidentally ending up with start_ct = -1 which has got a
         * special meaning. Normally start_ct should end up positive or zero
         * here, but use FFMIN in case dts is a small positive integer
         * rounded to 0 when represented in movie timescale units. */
        av_assert0(av_rescale_rnd(start_dts, mov->movie_timescale, track->timescale, AV_ROUND_DOWN) <= 0);
        start_ct  = -FFMIN(start_dts, -track->priming);

#if CONFIG_IAMFENC
        if (track->iamf && track->par->codec_id == AV_CODEC_ID_OPUS)
            start_ct = av_rescale(start_ct, OPUS_TIMESTAMP_RATE,
                                  track->par->sample_rate);
#endif
    }

    if (track->gaps_removed) {
        int64_t origin = mov_edit_origin(track), removed = 0;

        for (int i = 0; i < track->nb_gaps; i++) {
            int64_t gap_dts = track->gaps[i].dts;
            int64_t end_dts = gap_dts + track->gaps[i].duration;
            int64_t start = av_clip64(mov_to_movie_time(mov, track, gap_dts - origin), time, duration);
            int64_t end   = av_clip64(mov_to_movie_time(mov, track, end_dts - origin), start, duration);

            if (start > time)
                entry_count += mov_write_elst_entry(pb, version, start - time, start_ct);
            if (end > start)
                entry_count += mov_write_elst_entry(pb, version, end - start, -1);
            removed += track->gaps[i].duration;
            start_ct = FFMAX(end_dts, origin) - start_dts - removed;
            time     = end;
        }
    }
    if (!time || time < duration)
        entry_count += mov_write_elst_entry(pb, version, duration - time, start_ct);

    end_pos = avio_tell(pb);
    avio_seek(pb, pos + 20, SEEK_SET);
    avio_wb32(pb, entry_count);
    avio_seek(pb, end_pos, SEEK_SET);
    update_size(pb, pos + 8);
    track->has_editlist = 1;
    return update_size(pb, pos);
}

static int mov_write_tref_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0);   // size placeholder
    ffio_wfourcc(pb, "tref");

    for (int i = 0; i < track->nb_tref_tags; i++) {
        MovTag *tag = &track->tref_tags[i];
        avio_wb32(pb, 8 + tag->nb_id * sizeof(*tag->id)); // size (subatom)
        avio_wl32(pb, tag->name);
        for (int j = 0; j < tag->nb_id; j++)
            avio_wb32(pb, tag->id[j]);
    }
    return update_size(pb, pos);
}

// goes at the end of each track!  ... Critical for PSP playback ("Incompatible data" without it)
static int mov_write_uuid_tag_psp(AVIOContext *pb, MOVTrack *mov)
{
    avio_wb32(pb, 0x34); /* size ... reports as 28 in mp4box! */
    ffio_wfourcc(pb, "uuid");
    ffio_wfourcc(pb, "USMT");
    avio_wb32(pb, 0x21d24fce);
    avio_wb32(pb, 0xbb88695c);
    avio_wb32(pb, 0xfac9c740);
    avio_wb32(pb, 0x1c);     // another size here!
    ffio_wfourcc(pb, "MTDT");
    avio_wb32(pb, 0x00010012);
    avio_wb32(pb, 0x0a);
    avio_wb32(pb, 0x55c40000);
    avio_wb32(pb, 0x1);
    avio_wb32(pb, 0x0);
    return 0x34;
}

static int mov_write_udta_sdp(AVIOContext *pb, MOVTrack *track)
{
    AVFormatContext *ctx = track->rtp_ctx;
    char buf[1000] = "";
    int len;

    av_assert0(track->nb_src_track);
    ff_sdp_write_media(buf, sizeof(buf), ctx->streams[0], *track->src_track,
                       NULL, NULL, 0, 0, ctx);
    av_strlcatf(buf, sizeof(buf), "a=control:streamid=%d\r\n", track->track_id);
    len = strlen(buf);

    avio_wb32(pb, len + 24);
    ffio_wfourcc(pb, "udta");
    avio_wb32(pb, len + 16);
    ffio_wfourcc(pb, "hnti");
    avio_wb32(pb, len + 8);
    ffio_wfourcc(pb, "sdp ");
    avio_write(pb, buf, len);
    return len + 24;
}

static AVDictionaryEntry *get_metadata_lang(AVDictionary *m,
                                            const char *tag, int *lang)
{
    int l, len, len2;
    AVDictionaryEntry *t, *t2 = NULL;
    char tag2[16];

    *lang = MOV_LANG_UND;

    if (!(t = av_dict_get(m, tag, NULL, 0)))
        return NULL;

    len = strlen(t->key);
    snprintf(tag2, sizeof(tag2), "%s-", tag);
    while ((t2 = av_dict_get(m, tag2, t2, AV_DICT_IGNORE_SUFFIX))) {
        len2 = strlen(t2->key);
        if (len2 == len + 4 && !strcmp(t->value, t2->value)
            && (l = ff_mov_pack_lang(&t2->key[len2 - 3])) >= 0) {
            *lang = l;
            return t;
        }
    }
    return t;
}

static int mov_write_3gp_udta_tag(AVIOContext *pb, AVDictionary *m,
                                  const char *tag, const char *str)
{
    int64_t pos = avio_tell(pb);
    int lang;
    AVDictionaryEntry *t = get_metadata_lang(m, str, &lang);
    if (!t || !*t->value || !mov_valid_utf8(t->value))
        return 0;
    avio_wb32(pb, 0);   /* size */
    ffio_wfourcc(pb, tag); /* type */
    avio_wb32(pb, 0);   /* version + flags */
    if (!strcmp(tag, "yrrc"))
        avio_wb16(pb, atoi(t->value));
    else {
        avio_wb16(pb, lang); /* language */
        avio_write(pb, t->value, strlen(t->value) + 1); /* UTF8 string value */
        if (!strcmp(tag, "albm") &&
            (t = av_dict_get(m, "track", NULL, 0))) {
            char *end;
            long track = strtol(t->value, &end, 10);
            if (end != t->value && (!*end || *end == '/') &&
                track >= 0 && track <= UINT8_MAX)
                avio_w8(pb, track);
        }
    }
    return update_size(pb, pos);
}

static int mov_write_track_kind(AVIOContext *pb, const char *scheme_uri,
                                const char *value)
{
    int64_t pos = avio_tell(pb);

    /* Box|FullBox basics */
    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, (const unsigned char *)"kind");
    avio_w8(pb, 0);   /* version = 0 */
    avio_wb24(pb, 0); /* flags = 0 */

    /* Required null-terminated scheme URI */
    avio_write(pb, (const unsigned char *)scheme_uri,
               strlen(scheme_uri));
    avio_w8(pb, 0);

    /* Optional value string */
    if (value && value[0])
        avio_write(pb, (const unsigned char *)value,
                   strlen(value));

    avio_w8(pb, 0);

    return update_size(pb, pos);
}

static int mov_write_track_kinds(AVIOContext *pb, AVStream *st)
{
    int ret = AVERROR_BUG;

    for (int i = 0; ff_mov_track_kind_table[i].scheme_uri; i++) {
        const struct MP4TrackKindMapping map = ff_mov_track_kind_table[i];

        for (int j = 0; map.value_maps[j].disposition; j++) {
            const struct MP4TrackKindValueMapping value_map = map.value_maps[j];
            if (!(st->disposition & value_map.disposition))
                continue;

            if ((ret = mov_write_track_kind(pb, map.scheme_uri, value_map.value)) < 0)
                return ret;
        }
    }

    return 0;
}

/* Like avio_get_dyn_buf(), but return the error of a failed write. */
static int mov_get_dyn_buf(AVIOContext *pb, uint8_t **buf)
{
    int size = avio_get_dyn_buf(pb, buf);
    return pb && pb->error < 0 ? pb->error : size;
}

static int mov_write_track_udta_tag(AVIOContext *pb, MOVMuxContext *mov,
                                    AVStream *st)
{
    AVIOContext *pb_buf;
    int ret, size;
    uint8_t *buf;

    if (!st || !(mov->mode & (MODE_MP4 | MODE_MOV | MODE_3GP)))
        return 0;
    if ((mov->mode & MODE_3GP) && !av_dict_get(st->metadata, "title", NULL, 0))
        return 0;

    ret = avio_open_dyn_buf(&pb_buf);
    if (ret < 0)
        return ret;

    mov_write_3gp_udta_tag(pb_buf, st->metadata,
                          mov->mode == MODE_MOV ? "tnam" : "titl", "title");

    if (mov->mode & MODE_MP4) {
        if ((ret = mov_write_track_kinds(pb_buf, st)) < 0)
            goto end;
    }

    if ((size = mov_get_dyn_buf(pb_buf, &buf)) > 0) {
        avio_wb32(pb, size + 8);
        ffio_wfourcc(pb, "udta");
        avio_write(pb, buf, size);
    }
    ret = FFMIN(size, 0);
end:
    ffio_free_dyn_buf(&pb_buf);

    return ret;
}

static int mov_write_trak_tag(AVFormatContext *s, AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track, AVStream *st)
{
    int64_t pos = avio_tell(pb);
    int entry_backup = track->entry;
    int chunk_backup = track->chunkCount;
    int64_t sample_count_backup = track->sample_count;
    int ret;

    /* If we want to have an empty moov, but some samples already have been
     * buffered (delay_moov), pretend that no samples have been written yet. */
    if (mov->flags & FF_MOV_FLAG_EMPTY_MOOV)
        track->chunkCount = track->entry = track->sample_count = 0;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "trak");
    mov_write_tkhd_tag(pb, mov, track, st);

    av_assert2(mov->use_editlist >= 0);

    if (track->start_dts != AV_NOPTS_VALUE) {
        if (mov->use_editlist)
            mov_write_edts_tag(pb, mov, track);  // PSP Movies and several other cases require edts box
        else if ((track->entry && track->cluster[0].dts) || track->mode == MODE_PSP || is_clcp_track(track))
            av_log(mov->fc, AV_LOG_WARNING,
                   "Not writing any edit list even though one would have been required\n");
    }

    if (mov->is_animated_avif)
        mov_write_edts_tag(pb, mov, track);

    if (track->nb_tref_tags)
        mov_write_tref_tag(pb, track);

    if ((ret = mov_write_mdia_tag(s, pb, mov, track)) < 0)
        return ret;
    if (track->mode == MODE_PSP)
        mov_write_uuid_tag_psp(pb, track); // PSP Movies require this uuid box
    if (track->tag == MKTAG('r','t','p',' '))
        mov_write_udta_sdp(pb, track);
    if (track->mode == MODE_MOV) {
        if (track->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            double sample_aspect_ratio = av_q2d(st->sample_aspect_ratio);
            if (st->sample_aspect_ratio.num && 1.0 != sample_aspect_ratio) {
                mov_write_tapt_tag(pb, track);
            }
        }
        if (is_clcp_track(track) && st->sample_aspect_ratio.num) {
            mov_write_tapt_tag(pb, track);
        }
    }
    ret = mov_write_track_udta_tag(pb, mov, st);
    track->entry = entry_backup;
    track->chunkCount = chunk_backup;
    track->sample_count = sample_count_backup;
    return ret < 0 ? ret : update_size(pb, pos);
}

static int mov_write_iods_tag(AVIOContext *pb, MOVMuxContext *mov)
{
    int i, has_audio = 0, has_video = 0;
    int64_t pos = avio_tell(pb);
    int audio_profile = mov->iods_audio_profile;
    int video_profile = mov->iods_video_profile;
    for (i = 0; i < mov->nb_tracks; i++) {
        if (mov->tracks[i].entry > 0 || mov->flags & FF_MOV_FLAG_EMPTY_MOOV) {
            has_audio |= mov->tracks[i].par->codec_type == AVMEDIA_TYPE_AUDIO;
            has_video |= mov->tracks[i].par->codec_type == AVMEDIA_TYPE_VIDEO;
        }
    }
    if (audio_profile < 0)
        audio_profile = 0xFF - has_audio;
    if (video_profile < 0)
        video_profile = 0xFF - has_video;
    avio_wb32(pb, 0x0); /* size */
    ffio_wfourcc(pb, "iods");
    avio_wb32(pb, 0);    /* version & flags */
    put_descr(pb, 0x10, 7);
    avio_wb16(pb, 0x004f);
    avio_w8(pb, 0xff);
    avio_w8(pb, 0xff);
    avio_w8(pb, audio_profile);
    avio_w8(pb, video_profile);
    avio_w8(pb, 0xff);
    return update_size(pb, pos);
}

static int mov_write_trex_tag(AVIOContext *pb, MOVTrack *track)
{
    avio_wb32(pb, 0x20); /* size */
    ffio_wfourcc(pb, "trex");
    avio_wb32(pb, 0);   /* version & flags */
    avio_wb32(pb, track->track_id); /* track ID */
    avio_wb32(pb, 1);   /* default sample description index */
    avio_wb32(pb, 0);   /* default sample duration */
    avio_wb32(pb, 0);   /* default sample size */
    avio_wb32(pb, 0);   /* default sample flags */
    return 0;
}

static int mov_write_mvex_tag(AVIOContext *pb, MOVMuxContext *mov)
{
    int64_t pos = avio_tell(pb);
    int i;
    avio_wb32(pb, 0x0); /* size */
    ffio_wfourcc(pb, "mvex");
    for (i = 0; i < mov->nb_tracks; i++)
        mov_write_trex_tag(pb, &mov->tracks[i]);
    return update_size(pb, pos);
}

static int mov_write_mvhd_tag(AVIOContext *pb, MOVMuxContext *mov)
{
    int max_track_id = 1, i;
    int64_t max_track_len = 0;
    int version;
    int timescale;

    for (i = 0; i < mov->nb_tracks; i++) {
        if (mov->tracks[i].entry > 0 && mov->tracks[i].timescale) {
            int64_t max_track_len_temp = mov_track_movie_duration(mov, &mov->tracks[i]);
            if (max_track_len < max_track_len_temp)
                max_track_len = max_track_len_temp;
            if (max_track_id < mov->tracks[i].track_id)
                max_track_id = mov->tracks[i].track_id;
        }
    }
    /* If using delay_moov, make sure the output is the same as if no
     * samples had been written yet. */
    if (mov->flags & FF_MOV_FLAG_EMPTY_MOOV) {
        max_track_len = 0;
        max_track_id  = 1;
    }

    version = mov_mdhd_mvhd_tkhd_version(mov, NULL, max_track_len);
    avio_wb32(pb, version == 1 ? 120 : 108); /* size */

    ffio_wfourcc(pb, "mvhd");
    avio_w8(pb, version);
    avio_wb24(pb, 0); /* flags */
    if (version == 1) {
        avio_wb64(pb, mov->time);
        avio_wb64(pb, mov->time);
    } else {
        avio_wb32(pb, mov->time); /* creation time */
        avio_wb32(pb, mov->time); /* modification time */
    }

    timescale = mov->movie_timescale;
    if (mov->mode == MODE_AVIF && !timescale)
        timescale = mov->tracks[0].timescale;

    avio_wb32(pb, timescale);
    (version == 1) ? avio_wb64(pb, max_track_len) : avio_wb32(pb, max_track_len); /* duration of longest track */

    avio_wb32(pb, 0x00010000); /* reserved (preferred rate) 1.0 = normal */
    avio_wb16(pb, 0x0100); /* reserved (preferred volume) 1.0 = normal */
    ffio_fill(pb, 0, 2 + 2 * 4); /* reserved */

    /* Matrix structure */
    write_matrix(pb, 1, 0, 0, 1, 0, 0);

    avio_wb32(pb, 0); /* reserved (preview time) */
    avio_wb32(pb, 0); /* reserved (preview duration) */
    avio_wb32(pb, 0); /* reserved (poster time) */
    avio_wb32(pb, 0); /* reserved (selection time) */
    avio_wb32(pb, 0); /* reserved (selection duration) */
    avio_wb32(pb, 0); /* reserved (current time) */
    avio_wb32(pb, max_track_id + 1); /* Next track id */
    return 0x6c;
}

static int mov_write_itunes_hdlr_tag(AVIOContext *pb, MOVMuxContext *mov,
                                     AVFormatContext *s)
{
    avio_wb32(pb, 33); /* size */
    ffio_wfourcc(pb, "hdlr");
    avio_wb32(pb, 0);
    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "mdir");
    ffio_wfourcc(pb, "appl");
    avio_wb32(pb, 0);
    avio_wb32(pb, 0);
    avio_w8(pb, 0);
    return 33;
}

/* helper function to write a data tag with the specified string as data */
static int mov_write_string_data_tag(AVIOContext *pb, const char *data, int lang, int long_style)
{
    size_t data_len = strlen(data);
    if (long_style) {
        int size = 16 + data_len;
        avio_wb32(pb, size); /* size */
        ffio_wfourcc(pb, "data");
        avio_wb32(pb, 1);
        avio_wb32(pb, 0);
        avio_write(pb, data, data_len);
        return size;
    } else {
        avio_wb16(pb, data_len); /* string length */
        avio_wb16(pb, lang);
        avio_write(pb, data, data_len);
        return data_len + 4;
    }
}

static int mov_write_string_tag(AVIOContext *pb, const char *name,
                                const char *value, int lang, int long_style)
{
    int size = 0;
    if (value && value[0]) {
        int64_t pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size */
        ffio_wfourcc(pb, name);
        mov_write_string_data_tag(pb, value, lang, long_style);
        size = update_size(pb, pos);
    }
    return size;
}

static int mov_write_freeform_tag(AVIOContext *pb, const char *mean,
                                  const char *name, const char *data)
{
    if (!data || !data[0])
        return 0;

    static const char stub_flags[4] = {0, 0, 0, 0};

    int64_t entry_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "----"); /* freeform */

    size_t mean_len = strlen(mean);
    avio_wb32(pb, 12 + mean_len);
    ffio_wfourcc(pb, "mean");
    avio_write(pb, &stub_flags[0], sizeof(stub_flags));
    avio_write(pb, mean, mean_len);

    size_t name_len = strlen(name);
    avio_wb32(pb, 12 + name_len);
    ffio_wfourcc(pb, "name");
    avio_write(pb, &stub_flags[0], sizeof(stub_flags));
    avio_write(pb, name, name_len);

    mov_write_string_data_tag(pb, data, 0, 1);

    return update_size(pb, entry_pos);
}

static int mov_write_string_metadata(AVFormatContext *s, AVIOContext *pb,
                                     const char *name, const char *tag,
                                     int long_style)
{
    int lang;
    AVDictionaryEntry *t = get_metadata_lang(s->metadata, tag, &lang);
    if (!t)
        return 0;
    /* QuickTime-style strings store their length in 16 bits */
    if (!long_style && strlen(t->value) > UINT16_MAX) {
        av_log(s, AV_LOG_WARNING,
               "Metadata '%s' is too long for a QuickTime string, skipped\n", tag);
        return 0;
    }
    return mov_write_string_tag(pb, name, t->value, lang, long_style);
}

static int mov_write_custom_metadata(AVFormatContext *s, AVIOContext *pb,
                                     const char *mean, const char *name,
                                     const char *tag)
{
    AVDictionaryEntry *t = av_dict_get(s->metadata, tag, NULL, 0);
    if (!t)
        return 0;
    return mov_write_freeform_tag(pb, mean, name, t->value);
}

/* iTunes bpm number */
static int mov_write_tmpo_tag(AVIOContext *pb, AVFormatContext *s)
{
    AVDictionaryEntry *t = av_dict_get(s->metadata, "tmpo", NULL, 0);
    int size = 0, tmpo = t ? atoi(t->value) : 0;
    if (tmpo) {
        size = 26;
        avio_wb32(pb, size);
        ffio_wfourcc(pb, "tmpo");
        avio_wb32(pb, size-8); /* size */
        ffio_wfourcc(pb, "data");
        avio_wb32(pb, 0x15);  //type specifier
        avio_wb32(pb, 0);
        avio_wb16(pb, tmpo);        // data
    }
    return size;
}

/* 3GPP TS 26.244 */
static int mov_write_loci_tag(AVFormatContext *s, AVIOContext *pb)
{
    MOVMuxContext *mov = s->priv_data;
    int lang;
    int64_t pos = avio_tell(pb);
    double latitude, longitude, altitude = 0;
    int32_t latitude_fix, longitude_fix, altitude_fix;
    AVDictionaryEntry *t = get_metadata_lang(s->metadata, "location", &lang);
    const char *ptr, *place = "";
    int n = 0;
    static const char *astronomical_body = "earth";
    if (!t && (mov->mode & MODE_3GP || !(mov->flags & FF_MOV_FLAG_USE_MDTA)))
        t = av_dict_get(s->metadata, "com.apple.quicktime.location.ISO6709", NULL, 0);
    if (!t)
        return 0;

    ptr = t->value;
    if (av_sscanf(ptr, "%lf%lf%n", &latitude, &longitude, &n) < 2) {
        av_log(s, AV_LOG_WARNING, "malformed location metadata\n");
        return 0;
    }
    ptr += n;
    /* If no altitude was present, the default 0 should be fine */
    if (av_sscanf(ptr, "%lf%n", &altitude, &n) == 1)
        ptr += n;
    av_strstart(ptr, "CRSWGS_84", &ptr);
    if (*ptr == '/')
        place = ptr + 1;
    if (!mov_valid_utf8(place))
        place = "";

    latitude_fix  = lrint(av_clipd((1 << 16) * latitude,  INT32_MIN, INT32_MAX));
    longitude_fix = lrint(av_clipd((1 << 16) * longitude, INT32_MIN, INT32_MAX));
    altitude_fix  = lrint(av_clipd((1 << 16) * altitude,  INT32_MIN, INT32_MAX));

    avio_wb32(pb, 0);         /* size */
    ffio_wfourcc(pb, "loci"); /* type */
    avio_wb32(pb, 0);         /* version + flags */
    avio_wb16(pb, lang);
    avio_write(pb, place, strlen(place) + 1);
    avio_w8(pb, 0);           /* role of place (0 == shooting location, 1 == real location, 2 == fictional location) */
    avio_wb32(pb, longitude_fix);
    avio_wb32(pb, latitude_fix);
    avio_wb32(pb, altitude_fix);
    avio_write(pb, astronomical_body, strlen(astronomical_body) + 1);
    avio_w8(pb, 0);           /* additional notes, null terminated string */

    return update_size(pb, pos);
}

/* iTunes track or disc number */
static int mov_write_trkn_tag(AVIOContext *pb, MOVMuxContext *mov,
                              AVFormatContext *s, int disc)
{
    AVDictionaryEntry *t = av_dict_get(s->metadata,
                                       disc ? "disc" : "track",
                                       NULL, 0);
    int size = 0, track = t ? atoi(t->value) : 0;
    if (track) {
        int tracks = 0;
        char *slash = strchr(t->value, '/');
        if (slash)
            tracks = atoi(slash + 1);
        avio_wb32(pb, 32); /* size */
        ffio_wfourcc(pb, disc ? "disk" : "trkn");
        avio_wb32(pb, 24); /* size */
        ffio_wfourcc(pb, "data");
        avio_wb32(pb, 0);        // 8 bytes empty
        avio_wb32(pb, 0);
        avio_wb16(pb, 0);        // empty
        avio_wb16(pb, track);    // track / disc number
        avio_wb16(pb, tracks);   // total track / disc number
        avio_wb16(pb, 0);        // empty
        size = 32;
    }
    return size;
}

static int mov_write_int8_metadata(AVFormatContext *s, AVIOContext *pb,
                                   const char *name, const char *tag,
                                   int len)
{
    AVDictionaryEntry *t = NULL;
    uint8_t num;
    int size = 24 + len;

    if (len != 1 && len != 4)
        return -1;

    if (!(t = av_dict_get(s->metadata, tag, NULL, 0)))
        return 0;
    num = atoi(t->value);

    avio_wb32(pb, size);
    ffio_wfourcc(pb, name);
    avio_wb32(pb, size - 8);
    ffio_wfourcc(pb, "data");
    avio_wb32(pb, 0x15);
    avio_wb32(pb, 0);
    if (len==4) avio_wb32(pb, num);
    else        avio_w8 (pb, num);

    return size;
}

static int mov_write_covr(AVIOContext *pb, AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    int64_t pos = 0;

    for (int i = 0; i < mov->nb_streams; i++) {
        MOVTrack *trk = &mov->tracks[i];

        if (!is_cover_image(trk->st) || trk->cover_image->size <= 0)
            continue;

        if (!pos) {
            pos = avio_tell(pb);
            avio_wb32(pb, 0);
            ffio_wfourcc(pb, "covr");
        }
        avio_wb32(pb, 16 + trk->cover_image->size);
        ffio_wfourcc(pb, "data");
        avio_wb32(pb, trk->tag);
        avio_wb32(pb , 0);
        avio_write(pb, trk->cover_image->data, trk->cover_image->size);
    }

    return pos ? update_size(pb, pos) : 0;
}

/* iTunes meta data list */
static int mov_write_ilst_tag(AVIOContext *pb, MOVMuxContext *mov,
                              AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ilst");
    mov_write_string_metadata(s, pb, "\251nam", "title"    , 1);
    mov_write_string_metadata(s, pb, "\251ART", "artist"   , 1);
    mov_write_string_metadata(s, pb, "auth", "author", 1);
    mov_write_string_metadata(s, pb, "aART", "album_artist", 1);
    mov_write_string_metadata(s, pb, "\251wrt", "composer" , 1);
    mov_write_string_metadata(s, pb, "\251alb", "album"    , 1);
    mov_write_string_metadata(s, pb, "\251day", "date"     , 1);
    if (!mov_write_string_metadata(s, pb, "\251too", "encoding_tool", 1)) {
        if (!(s->flags & AVFMT_FLAG_BITEXACT))
            mov_write_string_tag(pb, "\251too", LIBAVFORMAT_IDENT, 0, 1);
    }
    mov_write_string_metadata(s, pb, "\251cmt", "comment"  , 1);
    mov_write_string_metadata(s, pb, "\251gen", "genre"    , 1);
    mov_write_string_metadata(s, pb, "cprt",    "copyright", 1);
    mov_write_string_metadata(s, pb, "\251grp", "grouping" , 1);
    mov_write_string_metadata(s, pb, "\251lyr", "lyrics"   , 1);
    mov_write_string_metadata(s, pb, "desc",    "description",1);
    mov_write_string_metadata(s, pb, "ldes",    "synopsis" , 1);
    mov_write_string_metadata(s, pb, "tvsh",    "show"     , 1);
    mov_write_string_metadata(s, pb, "tven",    "episode_id",1);
    mov_write_string_metadata(s, pb, "tvnn",    "network"  , 1);
    mov_write_string_metadata(s, pb, "keyw",    "keywords"  , 1);
    mov_write_string_metadata(s, pb, "sonm",    "sort_name" , 1);
    mov_write_string_metadata(s, pb, "soar",    "sort_artist", 1);
    mov_write_string_metadata(s, pb, "soaa",    "sort_album_artist", 1);
    mov_write_string_metadata(s, pb, "soal",    "sort_album", 1);
    mov_write_string_metadata(s, pb, "soco",    "sort_composer", 1);
    mov_write_string_metadata(s, pb, "sosn",    "sort_show" , 1);
    mov_write_string_metadata(s, pb, "purd",    "purchase_date", 1);
    mov_write_int8_metadata  (s, pb, "tves",    "episode_sort",4);
    mov_write_int8_metadata  (s, pb, "tvsn",    "season_number",4);
    mov_write_int8_metadata  (s, pb, "stik",    "media_type",1);
    mov_write_int8_metadata  (s, pb, "hdvd",    "hd_video",  1);
    mov_write_int8_metadata  (s, pb, "pgap",    "gapless_playback",1);
    mov_write_int8_metadata  (s, pb, "cpil",    "compilation", 1);
    mov_write_covr(pb, s);
    mov_write_trkn_tag(pb, mov, s, 0); // track number
    mov_write_trkn_tag(pb, mov, s, 1); // disc number
    mov_write_tmpo_tag(pb, s);
    mov_write_custom_metadata(s, pb, "com.apple.iTunes", "DISCSUBTITLE", "disc_subtitle");
    return update_size(pb, pos);
}

static int mov_write_mdta_hdlr_tag(AVIOContext *pb, MOVMuxContext *mov,
                                   AVFormatContext *s)
{
    avio_wb32(pb, 33); /* size */
    ffio_wfourcc(pb, "hdlr");
    avio_wb32(pb, 0);
    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "mdta");
    avio_wb32(pb, 0);
    avio_wb32(pb, 0);
    avio_wb32(pb, 0);
    avio_w8(pb, 0);
    return 33;
}

static const AVDictionaryEntry *mov_next_mdta(const MOVMuxContext *mov, const AVFormatContext *s,
                                              const AVDictionaryEntry *t)
{
    return av_dict_get(s->metadata, mov->flags & FF_MOV_FLAG_USE_MDTA ? "" : "com.apple.quicktime.",
                       t, AV_DICT_MATCH_CASE | AV_DICT_IGNORE_SUFFIX);
}

/* A generic tag takes precedence over the equivalent QuickTime key,
 * unless both are written. */
static const char *mov_mdta_value(const AVFormatContext *s, const AVDictionaryEntry *t)
{
    const MOVMuxContext *mov = s->priv_data;
    const AVDictionaryEntry *generic;
    const char *key;

    if ((mov->flags & FF_MOV_FLAG_USE_MDTA) || !av_strstart(t->key, "com.apple.quicktime.", &key))
        return t->value;
    if (!strcmp(key, "creationdate"))
        key = "date";
    else if (!strcmp(key, "location.ISO6709"))
        key = "location";
    else if (!av_match_name(key, "album,artist,author,comment,copyright,description,"
                                 "director,genre,information,keywords,make,model,"
                                 "producer,publisher,software,title,year"))
        return t->value;
    generic = av_dict_get(s->metadata, key, NULL, 0);
    return generic ? generic->value : t->value;
}

static int mov_write_mdta_keys_tag(AVIOContext *pb, MOVMuxContext *mov,
                                   AVFormatContext *s)
{
    const AVDictionaryEntry *t = NULL;
    int64_t pos = avio_tell(pb);
    int64_t curpos, entry_pos;
    int count = 0;

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "keys");
    avio_wb32(pb, 0);
    entry_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* entry count */

    while (t = mov_next_mdta(mov, s, t)) {
        size_t key_len = strlen(t->key);
        avio_wb32(pb, key_len + 8);
        ffio_wfourcc(pb, "mdta");
        avio_write(pb, t->key, key_len);
        count += 1;
    }
    curpos = avio_tell(pb);
    avio_seek(pb, entry_pos, SEEK_SET);
    avio_wb32(pb, count); // rewrite entry count
    avio_seek(pb, curpos, SEEK_SET);

    return update_size(pb, pos);
}

/* Numeric keys keep their type, even for values outside their documented range.
 * location.role and rating.user are from the QuickTime File Format, the others
 * as in Apple files, e.g. the 8-byte type 21 of iPhone Live Photos.
 * full-frame-rate-playback-intent is written as Compressor does, some iPhone
 * recordings use type 21 with 8 bytes. */
static int mov_write_mdta_data_tag(AVIOContext *pb, const char *key, const char *value)
{
    static const struct {
        const char *key;
        int type; /* 21: BE signed, 22: BE unsigned, 23: BE float32 */
        int size;
    } numeric[] = {
        { "com.apple.quicktime.full-frame-rate-playback-intent",     22, 1 },
        { "com.apple.quicktime.live-photo.auto",                     22, 1 },
        { "com.apple.quicktime.live-photo.vitality-score",           23, 4 },
        { "com.apple.quicktime.live-photo.vitality-scoring-version", 21, 8 },
        { "com.apple.quicktime.location.role",                       22, 1 },
        { "com.apple.quicktime.rating.user",                         23, 4 },
    };

    for (int i = 0; i < FF_ARRAY_ELEMS(numeric); i++) {
        int type = numeric[i].type, size = numeric[i].size;
        int64_t v;

        if (strcmp(key, numeric[i].key))
            continue;
        if (type == 23) {
            float f;
            int len = 0;
            if (av_sscanf(value, "%f%n", &f, &len) != 1 || value[len] || !isfinite(f))
                break;
            /* the sign of -0 is lost with -fno-signed-zeros */
            v = av_float2int(f) | (value[strspn(value, " \t\n\v\f\r")] == '-' ? 0x80000000 : 0);
        } else {
            int64_t max = size == 8 ? INT64_MAX :
                          (INT64_C(1) << (8 * size - (type == 21))) - 1;
            int64_t min = type == 22 ? 0 : -max - 1;
            char buf[32], *end;
            v = strtoll(value, &end, 10);
            snprintf(buf, sizeof(buf), "%"PRId64, v);
            if (strcmp(buf, value) || v < min || v > max)
                break;
        }
        avio_wb32(pb, 16 + size); /* size */
        ffio_wfourcc(pb, "data");
        avio_wb32(pb, type);
        avio_wb32(pb, 0);
        for (int b = size - 1; b >= 0; b--)
            avio_w8(pb, v >> (8 * b) & 0xff);
        return 16 + size;
    }
    return mov_write_string_data_tag(pb, value, 0, 1);
}

static int mov_write_mdta_ilst_tag(AVIOContext *pb, MOVMuxContext *mov,
                                   AVFormatContext *s)
{
    const AVDictionaryEntry *t = NULL;
    int64_t pos = avio_tell(pb);
    int count = 1; /* keys are 1-index based */

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ilst");

    while (t = mov_next_mdta(mov, s, t)) {
        int64_t entry_pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size */
        avio_wb32(pb, count); /* key */
        mov_write_mdta_data_tag(pb, t->key, mov_mdta_value(s, t));
        update_size(pb, entry_pos);
        count += 1;
    }
    return update_size(pb, pos);
}

/* meta data tags */
static int mov_write_meta_tag(AVIOContext *pb, MOVMuxContext *mov,
                              AVFormatContext *s)
{
    int size = 0;
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "meta");
    if (mov->mode != MODE_MOV) /* not a full box in QuickTime */
        avio_wb32(pb, 0);
    if (mov->mode == MODE_MOV || (mov->flags & FF_MOV_FLAG_USE_MDTA)) {
        mov_write_mdta_hdlr_tag(pb, mov, s);
        mov_write_mdta_keys_tag(pb, mov, s);
        mov_write_mdta_ilst_tag(pb, mov, s);
#if CONFIG_AVIF_MUXER
    } else if (mov->mode == MODE_AVIF) {
        mov_write_hdlr_tag(s, pb, &mov->tracks[0]);
        // We always write the primary item id as 1 since only one track is
        // supported for AVIF.
        mov_write_pitm_tag(pb, 1);
        mov_write_iloc_tag(pb, mov, s);
        mov_write_iinf_tag(pb, mov, s);
        if (mov->nb_streams > 1)
            mov_write_iref_tag(pb, mov, s);
        mov_write_iprp_tag(pb, mov, s);
#endif
    } else {
        /* iTunes metadata tag */
        mov_write_itunes_hdlr_tag(pb, mov, s);
        mov_write_ilst_tag(pb, mov, s);
    }
    size = update_size(pb, pos);
    return size;
}

static int mov_write_raw_metadata_tag(AVFormatContext *s, AVIOContext *pb,
                                      const char *name, const char *key)
{
    size_t len;
    const char *value;
    AVDictionaryEntry *t;

    if (!(t = av_dict_get(s->metadata, key, NULL, 0)))
        return 0;

    value = mov_mdta_value(s, t);
    len   = strlen(value);
    if (len > 0 && len <= INT_MAX - 8) {
        int size = len + 8;
        avio_wb32(pb, size);
        ffio_wfourcc(pb, name);
        avio_write(pb, value, len);
        return size;
    }
    return 0;
}

static int ascii_to_wc(AVIOContext *pb, const uint8_t *b)
{
    int val;
    while (*b) {
        GET_UTF8(val, *b++, return -1;)
        avio_wb16(pb, val);
    }
    avio_wb16(pb, 0x00);
    return 0;
}

static int mov_write_chpl_tag(AVIOContext *pb, AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    int i, nb_chapters = FFMIN(s->nb_chapters, 255);

    avio_wb32(pb, 0);            // size
    ffio_wfourcc(pb, "chpl");
    avio_wb32(pb, 0x01000000);   // version + flags
    avio_wb32(pb, 0);            // unknown
    avio_w8(pb, nb_chapters);

    for (i = 0; i < nb_chapters; i++) {
        AVChapter *c = s->chapters[i];
        AVDictionaryEntry *t;
        avio_wb64(pb, av_rescale_q(c->start, c->time_base, (AVRational){1,10000000}));

        if ((t = av_dict_get(c->metadata, "title", NULL, 0))) {
            int len = utf8_prefix_len(t->value, 255);
            avio_w8(pb, len);
            avio_write(pb, t->value, len);
        } else
            avio_w8(pb, 0);
    }
    return update_size(pb, pos);
}

static int mov_write_udta_tag(AVIOContext *pb, MOVMuxContext *mov,
                              AVFormatContext *s)
{
    AVIOContext *pb_buf;
    int ret, size;
    uint8_t *buf;

    ret = avio_open_dyn_buf(&pb_buf);
    if (ret < 0)
        return ret;

    if (mov->mode & MODE_3GP) {
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "perf", "artist");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "titl", "title");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "auth", "author");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "gnre", "genre");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "dscp", "comment");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "albm", "album");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "cprt", "copyright");
        mov_write_3gp_udta_tag(pb_buf, s->metadata, "yrrc", "date");
        mov_write_loci_tag(s, pb_buf);
    } else if (mov->mode == MODE_MOV && !(mov->flags & FF_MOV_FLAG_USE_MDTA)) { // the title field breaks gtkpod with mp4 and my suspicion is that stuff is not valid in mp4
        mov_write_string_metadata(s, pb_buf, "\251ART", "artist",      0);
        mov_write_string_metadata(s, pb_buf, "\251nam", "title",       0);
        mov_write_string_metadata(s, pb_buf, "\251aut", "author",      0);
        mov_write_string_metadata(s, pb_buf, "\251alb", "album",       0);
        /* mov_read_udta_string() already maps this atom back to "composer";
         * without it a mov to mov remux dropped the tag on the floor. */
        mov_write_string_metadata(s, pb_buf, "\251com", "composer",    0);
        mov_write_string_metadata(s, pb_buf, "\251day", "date",        0);
        mov_write_string_metadata(s, pb_buf, "\251swr", "encoder",     0);
        // currently ignored by mov.c
        mov_write_string_metadata(s, pb_buf, "\251des", "comment",     0);
        // add support for libquicktime, this atom is also actually read by mov.c
        mov_write_string_metadata(s, pb_buf, "\251cmt", "comment",     0);
        mov_write_string_metadata(s, pb_buf, "\251gen", "genre",       0);
        mov_write_string_metadata(s, pb_buf, "\251cpy", "copyright",   0);
        mov_write_string_metadata(s, pb_buf, "\251mak", "make",        0);
        mov_write_string_metadata(s, pb_buf, "\251mod", "model",       0);
        mov_write_string_metadata(s, pb_buf, "\251xyz", "location",    0);
        mov_write_string_metadata(s, pb_buf, "\251key", "keywords",    0);
        mov_write_raw_metadata_tag(s, pb_buf, "XMP_", "xmp");
    } else {
        /* iTunes meta data; mov writes its metadata in moov/meta */
        if (mov->mode != MODE_MOV)
            mov_write_meta_tag(pb_buf, mov, s);
        mov_write_loci_tag(s, pb_buf);
        if (mov->mode == MODE_MP4)
            mov_write_raw_metadata_tag(s, pb_buf, "date", "com.apple.quicktime.creationdate");
    }

    if (s->nb_chapters && !(mov->flags & FF_MOV_FLAG_DISABLE_CHPL))
        mov_write_chpl_tag(pb_buf, s);

    if ((size = mov_get_dyn_buf(pb_buf, &buf)) > 0) {
        avio_wb32(pb, size + 8);
        ffio_wfourcc(pb, "udta");
        avio_write(pb, buf, size);
    }
    ffio_free_dyn_buf(&pb_buf);

    return FFMIN(size, 0);
}

static void mov_write_psp_udta_tag(AVIOContext *pb,
                                   const char *str, const char *lang, int type)
{
    int len = utf8len(str) + 1;
    if (len <= 0)
        return;
    avio_wb16(pb, len * 2 + 10);        /* size */
    avio_wb32(pb, type);                /* type */
    avio_wb16(pb, ff_mov_pack_lang(lang)); /* language */
    avio_wb16(pb, 0x01);                /* ? */
    ascii_to_wc(pb, str);
}

static int mov_write_uuidusmt_tag(AVIOContext *pb, AVFormatContext *s)
{
    AVDictionaryEntry *title = av_dict_get(s->metadata, "title", NULL, 0);
    int64_t pos, pos2;

    if (title) {
        pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size placeholder*/
        ffio_wfourcc(pb, "uuid");
        ffio_wfourcc(pb, "USMT");
        avio_wb32(pb, 0x21d24fce); /* 96 bit UUID */
        avio_wb32(pb, 0xbb88695c);
        avio_wb32(pb, 0xfac9c740);

        pos2 = avio_tell(pb);
        avio_wb32(pb, 0); /* size placeholder*/
        ffio_wfourcc(pb, "MTDT");
        avio_wb16(pb, 4);

        // ?
        avio_wb16(pb, 0x0C);                 /* size */
        avio_wb32(pb, 0x0B);                 /* type */
        avio_wb16(pb, MOV_LANG_UND);         /* language */
        avio_wb16(pb, 0x0);                  /* ? */
        avio_wb16(pb, 0x021C);               /* data */

        if (!(s->flags & AVFMT_FLAG_BITEXACT))
            mov_write_psp_udta_tag(pb, LIBAVFORMAT_IDENT,      "eng", 0x04);
        mov_write_psp_udta_tag(pb, title->value,          "eng", 0x01);
        mov_write_psp_udta_tag(pb, "2006/04/01 11:11:11", "und", 0x03);

        update_size(pb, pos2);
        return update_size(pb, pos);
    }

    return 0;
}

static int mov_write_pssh_tag(AVIOContext *pb, AVStream *st)
{
    AVEncryptionInitInfo *info;
    const AVPacketSideData *sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                         st->codecpar->nb_coded_side_data,
                                                         AV_PKT_DATA_ENCRYPTION_INIT_INFO);
    if (!sd)
        return 0;

    info = av_encryption_init_info_get_side_data(sd->data, sd->size);
    for (AVEncryptionInitInfo *copy = info; copy; copy = copy->next) {
        int64_t pos;

        if (!copy->data_size && !copy->num_key_ids)
            continue;

        pos = avio_tell(pb);
        avio_wb32(pb, 0); /* size placeholder */
        ffio_wfourcc(pb, "pssh");
        avio_w8(pb, 1); /* version */
        avio_wb24(pb, 0);
        for (int i = 0; i < copy->system_id_size; i++)
            avio_w8(pb, copy->system_id[i]);
        avio_wb32(pb, copy->num_key_ids);
        for (int i = 0; i < copy->num_key_ids; i++)
            for (int j = 0; j < copy->key_id_size; j++)
                avio_w8(pb, copy->key_ids[i][j]);
        avio_wb32(pb, copy->data_size);
        avio_write(pb, copy->data, copy->data_size);
        update_size(pb, pos);
    }

    av_encryption_init_info_free(info);

    return 0;
}

static int build_chunks(MOVTrack *trk)
{
    MOVIentry *chunk = NULL;
    uint64_t chunkSize = 0;
    int scale = mov_has_audio_blocks(trk) && !trk->audio_vbr ? trk->par->frame_size : 1;

    if (trk->chunkCount)
        return 0;
    /* Version 1 counts PCM samples, version 2 counts coded blocks. */
    if (trk->sample_count > UINT32_MAX / scale)
        return AVERROR_PATCHWELCOME;
    trk->sample_count *= scale;

    for (int i = 0; i < trk->entry; i++) {
        MOVIentry *entry = &trk->cluster[i];

        entry->entries *= scale;
        entry->chunkNum = 0;
        entry->samples_in_chunk = 0;
        if (!chunk || chunk->pos + chunkSize != entry->pos ||
            chunk->stsd_index != entry->stsd_index ||
            chunkSize + entry->size >= (1 << 20)) {
            chunk = entry;
            chunk->chunkNum = ++trk->chunkCount;
            chunkSize = 0;
        }
        chunkSize += entry->size;
        chunk->samples_in_chunk += entry->entries;
    }
    return 0;
}

/**
 * Assign track ids. If option "use_stream_ids_as_track_ids" is set,
 * the stream ids are used as track ids.
 *
 * This assumes mov->tracks and s->streams are in the same order and
 * there are no gaps in either of them (so mov->tracks[n] refers to
 * s->streams[n]).
 *
 * As an exception, there can be more entries in
 * s->streams than in mov->tracks, in which case new track ids are
 * generated (starting after the largest found stream id).
 */
static int mov_setup_track_ids(MOVMuxContext *mov, AVFormatContext *s)
{
    int i;

    if (mov->track_ids_ok)
        return 0;

    if (mov->use_stream_ids_as_track_ids) {
        int next_generated_track_id = 0;
        for (i = 0; i < mov->nb_streams; i++) {
            AVStream *st = mov->tracks[i].st;
            if (st->id > next_generated_track_id)
                next_generated_track_id = st->id;
        }

        for (i = 0; i < mov->nb_tracks; i++) {
            if (mov->tracks[i].entry <= 0 && !(mov->flags & FF_MOV_FLAG_FRAGMENT))
                continue;

            mov->tracks[i].track_id = i >= mov->nb_streams ? ++next_generated_track_id : mov->tracks[i].st->id;
        }
    } else {
        int last_track_id = 0;
        for (i = 0; i < mov->nb_tracks; i++) {
            if (mov->tracks[i].entry <= 0 && !(mov->flags & FF_MOV_FLAG_FRAGMENT))
                continue;

            last_track_id =
            mov->tracks[i].track_id = (mov->tracks[i].st
                                       ? FFMAX(mov->tracks[i].st->index, last_track_id)
                                       : FFMAX(i, last_track_id)) + 1;
        }
    }

    mov->track_ids_ok = 1;

    return 0;
}

static int mov_find_tref_id(MOVMuxContext *mov, const MovTag *tag, uint32_t id)
{
    for (int i = 0; i < tag->nb_id; i++) {
        if (tag->id[i] == id)
            return 1;
    }
    return 0;
}

static int mov_add_tref_id(MOVMuxContext *mov, MovTag *tag, uint32_t id)
{
    int ret = mov_find_tref_id(mov, tag, id);

    if (!ret) {
        uint32_t *tmp = av_realloc_array(tag->id, tag->nb_id + 1, sizeof(*tag->id));
        if (!tmp)
            return AVERROR(ENOMEM);
        tag->id = tmp;
        tag->id[tag->nb_id++] = id;
    }

    return 0;
}

static MovTag *mov_find_tref_tag(MOVMuxContext *mov, const MOVTrack *trk, uint32_t name)
{
    for (int i = 0; i < trk->nb_tref_tags; i++) {
        MovTag *entry = &trk->tref_tags[i];

        if (entry->name == name)
            return entry;
    }
    return NULL;
}

static MovTag *mov_add_tref_tag(MOVMuxContext *mov, MOVTrack *trk, uint32_t name)
{
    MovTag *tag = mov_find_tref_tag(mov, trk, name);

    if (!tag) {
        MovTag *tmp = av_realloc_array(trk->tref_tags, trk->nb_tref_tags + 1,
                                       sizeof(*trk->tref_tags));
        if (!tmp)
            return NULL;
        trk->tref_tags = tmp;
        tag = &trk->tref_tags[trk->nb_tref_tags++];
        *tag = (MovTag){ .name = name };
    }

    return tag;
}

/* The edit list can hide padding only if it has an end. */
static int mov_has_finite_edit(const MOVMuxContext *mov)
{
    return mov->use_editlist && !(mov->flags & FF_MOV_FLAG_FRAGMENT);
}

/* Without a finite edit, leave out whole padding blocks. */
static void mov_drop_padding_blocks(MOVTrack *track)
{
    int last = track->entry - 1;
    int frame_size = track->par->frame_size;
    MOVIentry *tail;
    int duration;

    if (last < 0 || !mov_indexes_audio_blocks(track) || track->mode == MODE_ISM)
        return;

    tail = &track->cluster[last];
    duration = get_cluster_duration(track, last) - get_blocks_delay(track, last);
    if (duration && duration <= (tail->entries - 1LL) * frame_size) {
        unsigned count = 1 + (duration - 1) / frame_size;
        track->sample_count -= tail->entries - count;
        tail->entries = count;
        tail->size = count * track->sample_size;
    }
    /* Keep the preceding run at its default duration. */
    if (last && duration % frame_size)
        track->cluster[last - 1].flags |= MOV_END_TRUN;
}

/* Block audio has no gaps, and a rounded timestamp or duration must not
 * change the length of a block. */
static int64_t mov_audio_blocks_end(const MOVTrack *track)
{
    const MOVIentry *last;

    if (!track->entry)
        return track->start_dts + track->track_duration;
    last = &track->cluster[track->entry - 1];
    /* The DTS of a delayed first packet can be 0 instead. */
    return FFMAX(last->dts, last->pts) +
           av_rescale_q(last->entries * (int64_t)track->par->frame_size,
                        (AVRational){ 1, track->par->sample_rate }, track->st->time_base);
}

/* Check the blocks of a packet and pad the last one.
 * @return the coded samples, or 0 to drop the packet */
static int mov_prepare_audio_blocks(AVFormatContext *s, MOVTrack *trk, AVPacket *pkt)
{
    AVCodecParameters *par = trk->par;
    AVRational sample_tb = { 1, par->sample_rate };
    const AVPacketSideData *skip = mov_skip_samples(pkt);
    int size = pkt->size, tail = size % par->block_align;
    int samples = ff_mov_packet_samples(par, pkt, NULL);
    int64_t trim = skip ? AV_RL32(skip->data + 4) : 0;

    if (samples <= 0) {
        av_log(s, AV_LOG_ERROR, "Invalid packet size %d for codec block alignment %d\n",
               size, par->block_align);
        return AVERROR_INVALIDDATA;
    }
    if (!pkt->duration)
        pkt->duration = av_rescale_q(samples, sample_tb, trk->st->time_base);
    if (tail) {
        /* Readers need whole blocks, so pad the last one and trim it. */
        int coded = samples;
        int ret = av_grow_packet(pkt, par->block_align - tail);
        if (ret < 0)
            return ret;
        memset(pkt->data + size, 0, pkt->size - size);
        samples       = ff_mov_packet_samples(par, pkt, NULL);
        pkt->duration = FFMIN(pkt->duration, av_rescale_q(coded, sample_tb, trk->st->time_base));
        if (trim) {
            trim += samples - coded;
            AV_WL32(skip->data + 4, trim);
        }
    }
    /* Only a finite edit can hide a packet of padding. */
    return trim == samples && !mov_has_finite_edit(s->priv_data) ? 0 : samples;
}

static int mov_set_extradata(MOVTrack *track, int index, const uint8_t *data,
                             size_t size)
{
    uint8_t *copy;

    if (size >= INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE)
        return AVERROR(EINVAL);
    copy = av_mallocz(size + AV_INPUT_BUFFER_PADDING_SIZE);
    if (!copy)
        return AVERROR(ENOMEM);
    memcpy(copy, data, size);

    av_free(track->extradata[index]);
    track->extradata[index] = copy;
    track->extradata_size[index] = size;
    return 0;
}

static int mov_write_moov_tag(AVIOContext *pb, MOVMuxContext *mov,
                              AVFormatContext *s)
{
    int i;
    int64_t pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size placeholder*/
    ffio_wfourcc(pb, "moov");

    mov_setup_track_ids(mov, s);

    if (mov_moov_is_final(mov))
        for (i = 0; i < mov->nb_tracks; i++)
            mov_remove_gaps(&mov->tracks[i]);

    for (i = 0; i < mov->nb_tracks; i++) {
        if (mov->tracks[i].entry <= 0 && !(mov->flags & FF_MOV_FLAG_FRAGMENT))
            continue;

        mov->tracks[i].time     = mov->time;

        /* With an empty moov, the fragments drop them. */
        if (!(mov->flags & FF_MOV_FLAG_EMPTY_MOOV) && !mov_has_finite_edit(mov))
            mov_drop_padding_blocks(&mov->tracks[i]);

        if (mov->tracks[i].entry && build_chunks(&mov->tracks[i]) < 0) {
            av_log(s, AV_LOG_ERROR, "Too many samples for track %d\n", i);
            return AVERROR_PATCHWELCOME;
        }
    }

    if (mov->chapter_track)
        for (i = 0; i < mov->nb_streams; i++) {
            MovTag *tag = mov_add_tref_tag(mov, &mov->tracks[i], MKTAG('c','h','a','p'));
            if (!tag)
                return AVERROR(ENOMEM);

            int ret = mov_add_tref_id(mov, tag, mov->tracks[mov->chapter_track].track_id);
            if (ret < 0)
                return ret;
        }
    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        if (track->tag == MKTAG('r','t','p',' ')) {
            MovTag *tag = mov_add_tref_tag(mov, track, MKTAG('h','i','n','t'));
            if (!tag)
                return AVERROR(ENOMEM);

            av_assert0(track->nb_src_track);
            int ret = mov_add_tref_id(mov, tag, mov->tracks[*track->src_track].track_id);
            if (ret < 0)
                return ret;
        } else if (track->tag == MKTAG('l','v','c','1') && track->nb_src_track) {
            MovTag *tag = mov_add_tref_tag(mov, track, MKTAG('s','b','a','s'));
            if (!tag)
                return AVERROR(ENOMEM);

            int ret = mov_add_tref_id(mov, tag, mov->tracks[*track->src_track].track_id);
            if (ret < 0)
                return ret;
        } else {
            if (track->par->codec_type == AVMEDIA_TYPE_AUDIO) {
                const AVPacketSideData *sd = av_packet_side_data_get(track->st->codecpar->coded_side_data,
                                                                     track->st->codecpar->nb_coded_side_data,
                                                                     AV_PKT_DATA_FALLBACK_TRACK );
                if (sd && sd->size == sizeof(int)) {
                    int *fallback = (int *)sd->data;
                    if (*fallback >= 0 && *fallback < mov->nb_tracks) {
                        MovTag *tag = mov_add_tref_tag(mov, track, MKTAG('f','a','l','l'));
                        if (!tag)
                            return AVERROR(ENOMEM);

                        int ret = mov_add_tref_id(mov, tag, mov->tracks[*fallback].track_id);
                        if (ret < 0)
                            return ret;
                    }
                }
            }
            for (int j = 0; j < track->nb_src_track; j++) {
                int src_trk = track->src_track[j];
                MovTag *tag = mov_add_tref_tag(mov, &mov->tracks[src_trk], track->tag);
                if (!tag)
                    return AVERROR(ENOMEM);
                int ret = mov_add_tref_id(mov, tag, track->track_id);
                if (ret < 0)
                    return ret;
            }
            if (mov->nb_meta_tmcd && track->nb_src_track) {
                /* Derive the duration from the first source track, matching
                 * the convention used by get_pts_range() and the rtp/lvc1
                 * branches above. The source may use a different timescale. */
                int src_trk = track->src_track[0];
                track->track_duration = av_rescale(mov->tracks[src_trk].track_duration,
                                                   track->timescale,
                                                   mov->tracks[src_trk].timescale);
                track->edit_duration  = mov->tracks[src_trk].edit_duration;
            }
        }
    }

    mov_set_movie_start(mov);
    mov_write_mvhd_tag(pb, mov);
    if (mov->mode != MODE_MOV && mov->mode != MODE_AVIF && !mov->iods_skip)
        mov_write_iods_tag(pb, mov);
    for (i = 0; i < mov->nb_tracks; i++) {
        if (mov->tracks[i].entry > 0 || mov->flags & FF_MOV_FLAG_FRAGMENT ||
            mov->mode == MODE_AVIF) {
            int ret = mov_write_trak_tag(s, pb, mov, &(mov->tracks[i]), i < mov->nb_streams ? mov->tracks[i].st : NULL);
            if (ret < 0)
                return ret;
        }
    }
    if (!mov_moov_is_final(mov))
        mov_write_mvex_tag(pb, mov); /* QuickTime requires trak to precede this */

    if (mov->mode == MODE_MOV && mov_next_mdta(mov, s, NULL))
        mov_write_meta_tag(pb, mov, s);
    if (mov->mode == MODE_PSP)
        mov_write_uuidusmt_tag(pb, s);
    else if (mov->mode != MODE_AVIF) {
        int ret = mov_write_udta_tag(pb, mov, s);
        if (ret < 0)
            return ret;
    }
    for (i = 0; i < mov->nb_streams; i++)
        mov_write_pssh_tag(pb, mov->tracks[i].st);

    return update_size(pb, pos);
}

static int mov_write_initial_moov_tag(AVIOContext *pb, MOVMuxContext *mov,
                                      AVFormatContext *s)
{
    AVIOContext *buf;
    uint8_t *data;
    int ret, size;

    if (pb->seekable & AVIO_SEEKABLE_NORMAL)
        return mov_write_moov_tag(pb, mov, s);

    /* its sizes cannot be patched once it exceeds the output buffer */
    ret = avio_open_dyn_buf(&buf);
    if (ret < 0)
        return ret;
    mov->moov_file_offset = avio_tell(pb);
    ret = mov_write_moov_tag(buf, mov, s);
    mov->moov_file_offset = 0;
    if (ret >= 0) {
        size = mov_get_dyn_buf(buf, &data);
        if (size < 0)
            ret = size;
        else {
            avio_write(pb, data, size);
            ret = pb->error;
        }
    }
    ffio_free_dyn_buf(&buf);
    return ret;
}

static void param_write_int(AVIOContext *pb, const char *name, int value)
{
    avio_printf(pb, "<param name=\"%s\" value=\"%d\" valuetype=\"data\"/>\n", name, value);
}

static void param_write_string(AVIOContext *pb, const char *name, const char *value)
{
    avio_printf(pb, "<param name=\"%s\" value=\"%s\" valuetype=\"data\"/>\n", name, value);
}

static void param_write_hex(AVIOContext *pb, const char *name, const uint8_t *value, int len)
{
    char buf[150];
    len = FFMIN(sizeof(buf) / 2 - 1, len);
    ff_data_to_hex(buf, value, len, 0);
    avio_printf(pb, "<param name=\"%s\" value=\"%s\" valuetype=\"data\"/>\n", name, buf);
}

static int mov_write_isml_manifest(AVIOContext *pb, MOVMuxContext *mov, AVFormatContext *s)
{
    int64_t pos = avio_tell(pb);
    int i;

    static const AVUUID uuid = {
        0xa5, 0xd4, 0x0b, 0x30, 0xe8, 0x14, 0x11, 0xdd,
        0xba, 0x2f, 0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66
    };

    avio_wb32(pb, 0);
    ffio_wfourcc(pb, "uuid");
    avio_write(pb, uuid, AV_UUID_LEN);
    avio_wb32(pb, 0);

    avio_printf(pb, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n");
    avio_printf(pb, "<smil xmlns=\"http://www.w3.org/2001/SMIL20/Language\">\n");
    avio_printf(pb, "<head>\n");
    if (!(mov->fc->flags & AVFMT_FLAG_BITEXACT))
        avio_printf(pb, "<meta name=\"creator\" content=\"%s\" />\n",
                    LIBAVFORMAT_IDENT);
    avio_printf(pb, "</head>\n");
    avio_printf(pb, "<body>\n");
    avio_printf(pb, "<switch>\n");

    mov_setup_track_ids(mov, s);

    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        /* The declared bit rate, not the average of a delayed first fragment. */
        MOVTrack declared = *track;
        struct mpeg4_bit_rate_values bit_rates;
        const char *type;
        int track_id = track->track_id;
        char track_name_buf[32] = { 0 };

        AVStream *st = track->st;
        AVDictionaryEntry *lang = av_dict_get(st->metadata, "language", NULL,0);

        if (track->par->codec_type == AVMEDIA_TYPE_VIDEO && !is_cover_image(st)) {
            type = "video";
        } else if (track->par->codec_type == AVMEDIA_TYPE_AUDIO) {
            type = "audio";
        } else {
            continue;
        }

        declared.entry = 0;
        bit_rates = calculate_mpeg4_bit_rates(&declared);

        avio_printf(pb, "<%s systemBitrate=\"%"PRIu32"\">\n", type,
                    bit_rates.avg_bit_rate);
        param_write_int(pb, "systemBitrate", bit_rates.avg_bit_rate);
        param_write_int(pb, "trackID", track_id);
        param_write_string(pb, "systemLanguage", lang ? lang->value : "und");

        /* Build track name piece by piece: */
        /* 1. track type */
        av_strlcat(track_name_buf, type, sizeof(track_name_buf));
        /* 2. track language, if available */
        if (lang)
            av_strlcatf(track_name_buf, sizeof(track_name_buf),
                        "_%s", lang->value);
        /* 3. special type suffix */
        /* "_cc" = closed captions, "_ad" = audio_description */
        if (st->disposition & AV_DISPOSITION_HEARING_IMPAIRED)
            av_strlcat(track_name_buf, "_cc", sizeof(track_name_buf));
        else if (st->disposition & AV_DISPOSITION_VISUAL_IMPAIRED)
            av_strlcat(track_name_buf, "_ad", sizeof(track_name_buf));

        param_write_string(pb, "trackName", track_name_buf);

        if (track->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            if (track->par->codec_id == AV_CODEC_ID_H264) {
                uint8_t *ptr;
                int size = track->extradata_size[track->last_stsd_index];
                if (!ff_avc_write_annexb_extradata(track->extradata[track->last_stsd_index], &ptr,
                                                   &size)) {
                    param_write_hex(pb, "CodecPrivateData",
                                    ptr ? ptr : track->extradata[track->last_stsd_index],
                                    size);
                    av_free(ptr);
                }
                param_write_string(pb, "FourCC", "H264");
            } else if (track->par->codec_id == AV_CODEC_ID_VC1) {
                param_write_string(pb, "FourCC", "WVC1");
                param_write_hex(pb, "CodecPrivateData", track->extradata[track->last_stsd_index],
                                track->extradata_size[track->last_stsd_index]);
            }
            param_write_int(pb, "MaxWidth", track->par->width);
            param_write_int(pb, "MaxHeight", track->par->height);
            param_write_int(pb, "DisplayWidth", track->par->width);
            param_write_int(pb, "DisplayHeight", track->par->height);
        } else {
            if (track->par->codec_id == AV_CODEC_ID_AAC) {
                switch (track->par->profile) {
                case AV_PROFILE_AAC_HE_V2:
                    param_write_string(pb, "FourCC", "AACP");
                    break;
                case AV_PROFILE_AAC_HE:
                    param_write_string(pb, "FourCC", "AACH");
                    break;
                default:
                    param_write_string(pb, "FourCC", "AACL");
                }
            } else if (track->par->codec_id == AV_CODEC_ID_WMAV2) {
                param_write_string(pb, "FourCC", "WMA2");
            } else if (track->par->codec_id == AV_CODEC_ID_WMAPRO) {
                param_write_string(pb, "FourCC", "WMAP");
            }
            param_write_hex(pb, "CodecPrivateData", track->extradata[track->last_stsd_index],
                            track->extradata_size[track->last_stsd_index]);
            param_write_int(pb, "AudioTag", ff_codec_get_tag(ff_codec_wav_tags,
                                                             track->par->codec_id));
            param_write_int(pb, "Channels", track->par->ch_layout.nb_channels);
            param_write_int(pb, "SamplingRate", track->tag == MKTAG('i','a','m','f') ?
                                            0 : track->par->sample_rate);
            param_write_int(pb, "BitsPerSample", 16);
            param_write_int(pb, "PacketSize", track->par->block_align ?
                                              track->par->block_align : 4);
        }
        avio_printf(pb, "</%s>\n", type);
    }
    avio_printf(pb, "</switch>\n");
    avio_printf(pb, "</body>\n");
    avio_printf(pb, "</smil>\n");

    return update_size(pb, pos);
}

static int mov_write_mfhd_tag(AVIOContext *pb, MOVMuxContext *mov)
{
    avio_wb32(pb, 16);
    ffio_wfourcc(pb, "mfhd");
    avio_wb32(pb, 0);
    avio_wb32(pb, mov->fragments);
    return 0;
}

static uint32_t get_sample_flags(MOVTrack *track, MOVIentry *entry)
{
    return entry->flags & MOV_SYNC_SAMPLE ? MOV_FRAG_SAMPLE_FLAG_DEPENDS_NO :
           (MOV_FRAG_SAMPLE_FLAG_DEPENDS_YES | MOV_FRAG_SAMPLE_FLAG_IS_NON_SYNC);
}

static int mov_write_tfhd_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track, int64_t moof_offset)
{
    int64_t pos = avio_tell(pb);
    uint32_t flags = MOV_TFHD_DEFAULT_SIZE | MOV_TFHD_DEFAULT_DURATION |
                     MOV_TFHD_BASE_DATA_OFFSET;
    if (!track->entry) {
        flags |= MOV_TFHD_DURATION_IS_EMPTY;
    } else {
        flags |= MOV_TFHD_DEFAULT_FLAGS;
    }
    if (mov->flags & FF_MOV_FLAG_OMIT_TFHD_OFFSET)
        flags &= ~MOV_TFHD_BASE_DATA_OFFSET;
    if (mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF) {
        flags &= ~MOV_TFHD_BASE_DATA_OFFSET;
        flags |= MOV_TFHD_DEFAULT_BASE_IS_MOOF;
    }
    /* CMAF requires all values to be explicit in tfhd atoms */
    if (mov->flags & FF_MOV_FLAG_CMAF)
        flags |= MOV_TFHD_STSD_ID;

    /* Don't set a default sample size, the silverlight player refuses
     * to play files with that set. Don't set a default sample duration,
     * WMP freaks out if it is set. Don't set a base data offset, PIFF
     * file format says it MUST NOT be set. */
    if (track->mode == MODE_ISM)
        flags &= ~(MOV_TFHD_DEFAULT_SIZE | MOV_TFHD_DEFAULT_DURATION |
                   MOV_TFHD_BASE_DATA_OFFSET | MOV_TFHD_STSD_ID);

    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, "tfhd");
    avio_w8(pb, 0); /* version */
    avio_wb24(pb, flags);

    avio_wb32(pb, track->track_id); /* track-id */
    if (flags & MOV_TFHD_BASE_DATA_OFFSET)
        avio_wb64(pb, moof_offset);
    if (flags & MOV_TFHD_STSD_ID) {
        avio_wb32(pb, 1);
    }
    if (flags & MOV_TFHD_DEFAULT_DURATION) {
        track->default_duration = track->entry ? get_sample_duration(track, 0) : 0;
        avio_wb32(pb, track->default_duration);
    }
    if (flags & MOV_TFHD_DEFAULT_SIZE) {
        track->default_size = track->entry ? track->cluster[0].size / get_cluster_samples(track, 0) : 1;
        avio_wb32(pb, track->default_size);
    } else
        track->default_size = -1;

    if (flags & MOV_TFHD_DEFAULT_FLAGS) {
        /* Set the default flags based on the second sample, if available.
         * If the first sample is different, that can be signaled via a separate field. */
        if (track->entry > 1)
            track->default_sample_flags = get_sample_flags(track, &track->cluster[1]);
        else
            track->default_sample_flags =
                track->par->codec_type == AVMEDIA_TYPE_VIDEO ?
                (MOV_FRAG_SAMPLE_FLAG_DEPENDS_YES | MOV_FRAG_SAMPLE_FLAG_IS_NON_SYNC) :
                MOV_FRAG_SAMPLE_FLAG_DEPENDS_NO;
        avio_wb32(pb, track->default_sample_flags);
    }

    return update_size(pb, pos);
}

static int mov_write_trun_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track, int moof_size,
                              int first, int end)
{
    int64_t pos = avio_tell(pb);
    uint32_t flags = MOV_TRUN_DATA_OFFSET;
    uint32_t samples = 0;
    int i;

    for (i = first; i < end; i++) {
        unsigned count = get_cluster_samples(track, i);

        if (get_sample_duration(track, i) != track->default_duration ||
            get_cluster_duration(track, i) != (int64_t)count * track->default_duration)
            flags |= MOV_TRUN_SAMPLE_DURATION;
        if (track->cluster[i].size / count != track->default_size)
            flags |= MOV_TRUN_SAMPLE_SIZE;
        samples += count;
        if ((i > first || count > 1) &&
            get_sample_flags(track, &track->cluster[i]) != track->default_sample_flags)
            flags |= MOV_TRUN_SAMPLE_FLAGS;
    }
    if (!(flags & MOV_TRUN_SAMPLE_FLAGS) && track->entry > first &&
         get_sample_flags(track, &track->cluster[first]) != track->default_sample_flags)
        flags |= MOV_TRUN_FIRST_SAMPLE_FLAGS;
    if (track->flags & MOV_TRACK_CTTS)
        flags |= MOV_TRUN_SAMPLE_CTS;

    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, "trun");
    if (mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
        avio_w8(pb, 1); /* version */
    else
        avio_w8(pb, 0); /* version */
    avio_wb24(pb, flags);

    avio_wb32(pb, samples); /* sample count */
    if (mov->flags & FF_MOV_FLAG_OMIT_TFHD_OFFSET &&
        !(mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF) &&
        track->data_offset)
        avio_wb32(pb, track->cluster[first].pos); /* Relative to the end of the previous traf. */
    else
        avio_wb32(pb, moof_size + 8 + track->data_offset +
                      track->cluster[first].pos); /* data offset */
    if (flags & MOV_TRUN_FIRST_SAMPLE_FLAGS)
        avio_wb32(pb, get_sample_flags(track, &track->cluster[first]));

    if (flags < MOV_TRUN_SAMPLE_DURATION) /* no per-sample fields */
        return update_size(pb, pos);

    for (i = first; i < end; i++) {
        unsigned count = get_cluster_samples(track, i);
        int sample_duration = get_sample_duration(track, i);
        int delay = get_blocks_delay(track, i);
        int last_duration = get_cluster_duration(track, i) - delay - (count - 1) * sample_duration;

        for (unsigned j = 1; j <= count; j++) {
            if (flags & MOV_TRUN_SAMPLE_DURATION)
                avio_wb32(pb, j < count ? sample_duration + (j == 1) * delay : last_duration);
            if (flags & MOV_TRUN_SAMPLE_SIZE)
                avio_wb32(pb, track->cluster[i].size / count);
            if (flags & MOV_TRUN_SAMPLE_FLAGS)
                avio_wb32(pb, get_sample_flags(track, &track->cluster[i]));
            if (flags & MOV_TRUN_SAMPLE_CTS)
                avio_wb32(pb, track->cluster[i].cts);
        }
    }

    return update_size(pb, pos);
}

static int mov_write_tfxd_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    static const uint8_t uuid[] = {
        0x6d, 0x1d, 0x9b, 0x05, 0x42, 0xd5, 0x44, 0xe6,
        0x80, 0xe2, 0x14, 0x1d, 0xaf, 0xf7, 0x57, 0xb2
    };

    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, "uuid");
    avio_write(pb, uuid, AV_UUID_LEN);
    avio_w8(pb, 1);
    avio_wb24(pb, 0);
    avio_wb64(pb, track->cluster[0].dts + track->cluster[0].cts);
    avio_wb64(pb, track->end_pts -
                  (track->cluster[0].dts + track->cluster[0].cts));

    return update_size(pb, pos);
}

static int mov_write_tfrf_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track, int entry)
{
    int n = track->nb_frag_info - 1 - entry, i;
    int size = 8 + 16 + 4 + 1 + 16*n;
    static const uint8_t uuid[] = {
        0xd4, 0x80, 0x7e, 0xf2, 0xca, 0x39, 0x46, 0x95,
        0x8e, 0x54, 0x26, 0xcb, 0x9e, 0x46, 0xa7, 0x9f
    };

    if (entry < 0)
        return 0;

    avio_seek(pb, track->frag_info[entry].tfrf_offset, SEEK_SET);
    avio_wb32(pb, size);
    ffio_wfourcc(pb, "uuid");
    avio_write(pb, uuid, AV_UUID_LEN);
    avio_w8(pb, 1);
    avio_wb24(pb, 0);
    avio_w8(pb, n);
    for (i = 0; i < n; i++) {
        int index = entry + 1 + i;
        avio_wb64(pb, track->frag_info[index].time);
        avio_wb64(pb, track->frag_info[index].duration);
    }
    if (n < mov->ism_lookahead) {
        int free_size = 16 * (mov->ism_lookahead - n);
        avio_wb32(pb, free_size);
        ffio_wfourcc(pb, "free");
        ffio_fill(pb, 0, free_size - 8);
    }

    return 0;
}

static int mov_write_tfrf_tags(AVIOContext *pb, MOVMuxContext *mov,
                               MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int i;
    for (i = 0; i < mov->ism_lookahead; i++) {
        /* Update the tfrf tag for the last ism_lookahead fragments,
         * nb_frag_info - 1 is the next fragment to be written. */
        mov_write_tfrf_tag(pb, mov, track, track->nb_frag_info - 2 - i);
    }
    avio_seek(pb, pos, SEEK_SET);
    return 0;
}

static int mov_add_tfra_entries(AVIOContext *pb, MOVMuxContext *mov, int tracks,
                                int size)
{
    int i;
    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        MOVFragmentInfo *info;
        if ((tracks >= 0 && i != tracks) || !track->entry)
            continue;
        track->nb_frag_info++;
        if (track->nb_frag_info >= track->frag_info_capacity) {
            unsigned new_capacity = track->nb_frag_info + MOV_FRAG_INFO_ALLOC_INCREMENT;
            if (av_reallocp_array(&track->frag_info,
                                  new_capacity,
                                  sizeof(*track->frag_info)))
                return AVERROR(ENOMEM);
            track->frag_info_capacity = new_capacity;
        }
        info = &track->frag_info[track->nb_frag_info - 1];
        info->offset   = avio_tell(pb);
        info->size     = size;
        info->duration = track->end_pts - mov_fragment_start(track);
        info->time     = info->tfra_time = mov_fragment_time(mov, track);
        info->tfrf_offset = 0;
        mov_write_tfrf_tags(pb, mov, track);
    }
    return 0;
}

static void mov_prune_frag_info(MOVMuxContext *mov, int tracks, int max)
{
    int i;
    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        if ((tracks >= 0 && i != tracks) || !track->entry)
            continue;
        if (track->nb_frag_info > max) {
            memmove(track->frag_info, track->frag_info + (track->nb_frag_info - max), max * sizeof(*track->frag_info));
            track->nb_frag_info = max;
        }
    }
}

static int mov_write_tfdt_tag(AVIOContext *pb, MOVTrack *track, MOVMuxContext *ctx)
{
    int64_t pos = avio_tell(pb);
    /* ISMV times are absolute, or from the first sample if it is before zero. */
    int64_t time = track->cluster[0].dts -
                   (ctx->mode == MODE_ISM ? FFMIN(track->start_dts, 0) : track->start_dts);

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "tfdt");
    avio_w8(pb, 1); /* version */
    avio_wb24(pb, 0);

    avio_wb64(pb, time);
    return update_size(pb, pos);
}

static int mov_write_traf_tag(AVIOContext *pb, MOVMuxContext *mov,
                              MOVTrack *track, int64_t moof_pos,
                              int64_t moof_file_offset, int moof_size)
{
    int64_t pos = avio_tell(pb);
    int i, start = 0;
    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, "traf");

    mov_write_tfhd_tag(pb, mov, track, moof_file_offset);
    /* ISMV has the times in tfxd and tfra, but readers can miss a gap there. */
    if (mov->mode != MODE_ISM || track->frag_gap)
        mov_write_tfdt_tag(pb, track, mov);
    for (i = 1; i < track->entry; i++) {
        if (track->cluster[i - 1].flags & MOV_END_TRUN ||
            track->cluster[i].pos != track->cluster[i - 1].pos + track->cluster[i - 1].size) {
            mov_write_trun_tag(pb, mov, track, moof_size, start, i);
            start = i;
        }
    }
    mov_write_trun_tag(pb, mov, track, moof_size, start, track->entry);
    /* Without it QuickTime adds its own priming to the one in the edit list. */
    if (track->par->codec_id == AV_CODEC_ID_AAC) {
        MOVRollGroup group = { track->entry, 1 };
        mov_write_roll_sbgp_tag(pb, &group, 1, 0);
    } else if (track->par->codec_id == AV_CODEC_ID_OPUS) {
        int ret = mov_write_opus_roll_groups(pb, track, 1);
        if (ret < 0)
            return ret;
    }
    if (mov->mode == MODE_ISM) {
        mov_write_tfxd_tag(pb, track);

        if (mov->ism_lookahead) {
            int size = 16 + 4 + 1 + 16 * mov->ism_lookahead;

            if (track->nb_frag_info > 0) {
                MOVFragmentInfo *info = &track->frag_info[track->nb_frag_info - 1];
                if (!info->tfrf_offset)
                    info->tfrf_offset = avio_tell(pb);
            }
            avio_wb32(pb, 8 + size);
            ffio_wfourcc(pb, "free");
            ffio_fill(pb, 0, size);
        }
    }

    if ((track->cenc.aes_ctr || track->cenc.aes_cbc) && mov->flags & FF_MOV_FLAG_FRAGMENT) {
        ff_mov_cenc_write_stbl_atoms(&track->cenc, pb, -moof_pos, 0);
    }

    return update_size(pb, pos);
}

static int mov_write_moof_tag_internal(AVIOContext *pb, MOVMuxContext *mov,
                                       int tracks, int moof_size,
                                       int64_t file_offset)
{
    int64_t pos = avio_tell(pb);
    int i;

    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, "moof");

    mov_write_mfhd_tag(pb, mov);
    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        if (tracks >= 0 && i != tracks)
            continue;
        if (!track->entry)
            continue;
        if ((track->cenc.aes_ctr || track->cenc.aes_cbc) && (mov->flags & FF_MOV_FLAG_FRAGMENT))
            mov_write_pssh_tag(pb, track->st);
        mov_write_traf_tag(pb, mov, track, pos, file_offset + pos, moof_size);
    }

    return update_size(pb, pos);
}

static int mov_write_sidx_tag(MOVMuxContext *ctx, AVIOContext *pb,
                              MOVTrack *track, int ref_size, int total_sidx_size)
{
    int64_t pos = avio_tell(pb), offset_pos, end_pos;
    int64_t presentation_time, duration, offset;
    unsigned starts_with_SAP;
    int i, entries;

    if (track->entry) {
        entries = 1;
        duration = track->end_pts - mov_fragment_start(track);
        presentation_time = mov_fragment_time(ctx, track);
        starts_with_SAP = track->cluster[0].flags & MOV_SYNC_SAMPLE;
    } else {
        entries = track->nb_frag_info;
        if (entries <= 0)
            return 0;
        presentation_time = track->frag_info[0].time;
    }

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "sidx");
    avio_w8(pb, 1); /* version */
    avio_wb24(pb, 0);
    avio_wb32(pb, track->track_id); /* reference_ID */
    avio_wb32(pb, track->timescale); /* timescale */
    avio_wb64(pb, presentation_time); /* earliest_presentation_time */
    offset_pos = avio_tell(pb);
    avio_wb64(pb, 0); /* first_offset (offset to referenced moof) */
    avio_wb16(pb, 0); /* reserved */

    avio_wb16(pb, entries); /* reference_count */
    for (i = 0; i < entries; i++) {
        if (!track->entry) {
            if (i > 1 && track->frag_info[i].offset != track->frag_info[i - 1].offset + track->frag_info[i - 1].size) {
               av_log(NULL, AV_LOG_ERROR, "Non-consecutive fragments, writing incorrect sidx\n");
            }
            /* A gap after a cut by the caller is only known from the next fragment. */
            duration = i + 1 < entries ? track->frag_info[i + 1].time - track->frag_info[i].time
                                       : track->frag_info[i].duration;
            ref_size = track->frag_info[i].size;
            starts_with_SAP = 1;
        }
        avio_wb32(pb, (0 << 31) | (ref_size & 0x7fffffff)); /* reference_type (0 = media) | referenced_size */
        avio_wb32(pb, av_clip64(duration, 0, UINT32_MAX)); /* subsegment_duration */
        avio_wb32(pb, (starts_with_SAP << 31) | (0 << 28) | 0); /* starts_with_SAP | SAP_type | SAP_delta_time */
    }

    end_pos = avio_tell(pb);
    offset = pos + total_sidx_size - end_pos;
    avio_seek(pb, offset_pos, SEEK_SET);
    avio_wb64(pb, offset);
    avio_seek(pb, end_pos, SEEK_SET);
    return update_size(pb, pos);
}

static int mov_write_sidx_tags(AVIOContext *pb, MOVMuxContext *mov,
                               int tracks, int ref_size)
{
    int i, round, ret;
    AVIOContext *avio_buf;
    int total_size = 0;
    for (round = 0; round < 2; round++) {
        // First run one round to calculate the total size of all
        // sidx atoms.
        // This would be much simpler if we'd only write one sidx
        // atom, for the first track in the moof.
        if (round == 0) {
            if ((ret = ffio_open_null_buf(&avio_buf)) < 0)
                return ret;
        } else {
            avio_buf = pb;
        }
        for (i = 0; i < mov->nb_tracks; i++) {
            MOVTrack *track = &mov->tracks[i];
            if (tracks >= 0 && i != tracks)
                continue;
            // When writing a sidx for the full file, entry is 0, but
            // we want to include all tracks. ref_size is 0 in this case,
            // since we read it from frag_info instead.
            if (!track->entry && ref_size > 0)
                continue;
            total_size -= mov_write_sidx_tag(mov, avio_buf, track, ref_size,
                                             total_size);
        }
        if (round == 0) {
            total_size = ffio_close_null_buf(avio_buf);
            if (total_size < 0)
                return total_size;
        }
    }
    return 0;
}

static int mov_write_prft_tag(AVIOContext *pb, MOVMuxContext *mov, int tracks)
{
    int64_t pos = avio_tell(pb), pts_us, ntp_ts;
    MOVTrack *first_track;
    int flags = 24;

    /* PRFT should be associated with at most one track. So, choosing only the
     * first track. */
    if (tracks > 0)
        return 0;
    first_track = &(mov->tracks[0]);

    if (!first_track->entry) {
        av_log(mov->fc, AV_LOG_WARNING, "Unable to write PRFT, no entries in the track\n");
        return 0;
    }

    if (first_track->cluster[0].pts == AV_NOPTS_VALUE) {
        av_log(mov->fc, AV_LOG_WARNING, "Unable to write PRFT, first PTS is invalid\n");
        return 0;
    }

    if (mov->write_prft == MOV_PRFT_SRC_WALLCLOCK) {
        if (first_track->cluster[0].prft.wallclock) {
            /* Round the NTP time to whole milliseconds. */
            ntp_ts = ff_get_formatted_ntp_time((first_track->cluster[0].prft.wallclock / 1000) * 1000 +
                                               NTP_OFFSET_US);
            flags = first_track->cluster[0].prft.flags;
        } else
            ntp_ts = ff_get_formatted_ntp_time(ff_ntp_time());
    } else if (mov->write_prft == MOV_PRFT_SRC_PTS) {
        pts_us = av_rescale_q(first_track->cluster[0].pts,
                              first_track->st->time_base, AV_TIME_BASE_Q);
        ntp_ts = ff_get_formatted_ntp_time(pts_us + NTP_OFFSET_US);
    } else {
        av_log(mov->fc, AV_LOG_WARNING, "Unsupported PRFT box configuration: %d\n",
               mov->write_prft);
        return 0;
    }

    avio_wb32(pb, 0);                           // Size place holder
    ffio_wfourcc(pb, "prft");                   // Type
    avio_w8(pb, 1);                             // Version
    avio_wb24(pb, flags);                       // Flags
    avio_wb32(pb, first_track->track_id);       // reference track ID
    avio_wb64(pb, ntp_ts);                      // NTP time stamp
    avio_wb64(pb, first_track->cluster[0].pts); //media time
    return update_size(pb, pos);
}

static int mov_has_local_sidx(const MOVMuxContext *mov)
{
    return (mov->flags & FF_MOV_FLAG_DASH) &&
           !(mov->flags & (FF_MOV_FLAG_GLOBAL_SIDX | FF_MOV_FLAG_SKIP_SIDX));
}

static int mov_write_moof_tag(AVIOContext *pb, MOVMuxContext *mov, int tracks,
                              int64_t mdat_size)
{
    AVIOContext *avio_buf;
    int ret, moof_size;

    if ((ret = ffio_open_null_buf(&avio_buf)) < 0)
        return ret;
    mov_write_moof_tag_internal(avio_buf, mov, tracks, 0, 0);
    moof_size = ffio_close_null_buf(avio_buf);
    if (moof_size < 0)
        return moof_size;

    if (mov_has_local_sidx(mov) &&
        (ret = mov_write_sidx_tags(pb, mov, tracks, moof_size + 8 + mdat_size)) < 0)
        return ret;

    if (mov->write_prft > MOV_PRFT_NONE && mov->write_prft < MOV_PRFT_NB)
        mov_write_prft_tag(pb, mov, tracks);

    if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX ||
        !(mov->flags & FF_MOV_FLAG_SKIP_TRAILER) ||
        mov->ism_lookahead) {
        if ((ret = mov_add_tfra_entries(pb, mov, tracks, moof_size + 8 + mdat_size)) < 0)
            return ret;
        if (!(mov->flags & FF_MOV_FLAG_GLOBAL_SIDX) &&
            mov->flags & FF_MOV_FLAG_SKIP_TRAILER) {
            mov_prune_frag_info(mov, tracks, mov->ism_lookahead + 1);
        }
    }

    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) &&
        (pb->direct || moof_size >= pb->buf_end - pb->buf_ptr)) {
        uint8_t *data;
        int size;

        // Backpatch large fragment headers before sending them to a pipe.
        // The staged header still needs the file offset for tfhd.
        if ((ret = avio_open_dyn_buf(&avio_buf)) < 0)
            return ret;
        mov_write_moof_tag_internal(avio_buf, mov, tracks, moof_size, avio_tell(pb));
        ret = size = mov_get_dyn_buf(avio_buf, &data);
        if (ret >= 0)
            avio_write(pb, data, size);
        ffio_free_dyn_buf(&avio_buf);
        if (ret < 0)
            return ret;
    } else {
        mov_write_moof_tag_internal(pb, mov, tracks, moof_size, 0);
    }
    return pb->error;
}

static int mov_write_tfra_tag(AVIOContext *pb, MOVTrack *track)
{
    int64_t pos = avio_tell(pb);
    int i;

    avio_wb32(pb, 0); /* size placeholder */
    ffio_wfourcc(pb, "tfra");
    avio_w8(pb, 1); /* version */
    avio_wb24(pb, 0);

    avio_wb32(pb, track->track_id);
    avio_wb32(pb, 0); /* length of traf/trun/sample num */
    avio_wb32(pb, track->nb_frag_info);
    for (i = 0; i < track->nb_frag_info; i++) {
        avio_wb64(pb, track->frag_info[i].tfra_time);
        avio_wb64(pb, track->frag_info[i].offset + track->data_offset);
        avio_w8(pb, 1); /* traf number */
        avio_w8(pb, 1); /* trun number */
        avio_w8(pb, 1); /* sample number */
    }

    return update_size(pb, pos);
}

static int mov_write_mfra_tag(AVIOContext *pb, MOVMuxContext *mov)
{
    AVIOContext *mfra_pb;
    int i, ret, sz;
    uint8_t *buf;

    ret = avio_open_dyn_buf(&mfra_pb);
    if (ret < 0)
        return ret;

    avio_wb32(mfra_pb, 0); /* size placeholder */
    ffio_wfourcc(mfra_pb, "mfra");
    /* An empty mfra atom is enough to indicate to the publishing point that
     * the stream has ended. */
    if (mov->flags & FF_MOV_FLAG_ISML)
        goto done_mfra;

    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        if (track->nb_frag_info)
            mov_write_tfra_tag(mfra_pb, track);
    }

    avio_wb32(mfra_pb, 16);
    ffio_wfourcc(mfra_pb, "mfro");
    avio_wb32(mfra_pb, 0); /* version + flags */
    avio_wb32(mfra_pb, avio_tell(mfra_pb) + 4);

done_mfra:

    sz  = update_size(mfra_pb, 0);
    ret = mov_get_dyn_buf(mfra_pb, &buf);
    if (ret < 0)
        sz = ret;
    else
        avio_write(pb, buf, ret);
    ffio_free_dyn_buf(&mfra_pb);

    return sz;
}

static int mov_write_mdat_tag(AVIOContext *pb, MOVMuxContext *mov)
{
    avio_wb32(pb, 8);    // placeholder for extended size field (64 bit)
    ffio_wfourcc(pb, mov->mode == MODE_MOV ? "wide" : "free");

    mov->mdat_pos = avio_tell(pb);
    avio_wb32(pb, 0); /* size placeholder*/
    ffio_wfourcc(pb, "mdat");
    return 0;
}

static void mov_write_ftyp_tag_internal(AVIOContext *pb, AVFormatContext *s,
                                        int has_h264, int has_video, int write_minor)
{
    MOVMuxContext *mov = s->priv_data;
    int minor = 0x200;

    if (mov->major_brand && strlen(mov->major_brand) >= 4)
        ffio_wfourcc(pb, mov->major_brand);
    else if (mov->mode == MODE_3GP) {
        ffio_wfourcc(pb, has_h264 ? "3gp6"  : "3gp4");
        minor =     has_h264 ?   0x100 :   0x200;
    } else if (mov->mode == MODE_AVIF) {
        ffio_wfourcc(pb, mov->is_animated_avif ? "avis" : "avif");
        minor = 0;
    } else if (mov->mode & MODE_3G2) {
        ffio_wfourcc(pb, has_h264 ? "3g2b"  : "3g2a");
        minor =     has_h264 ? 0x20000 : 0x10000;
    } else if (mov->mode == MODE_PSP)
        ffio_wfourcc(pb, "MSNV");
    else if (mov->mode == MODE_MP4 && mov->flags & FF_MOV_FLAG_FRAGMENT &&
                                      mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
        ffio_wfourcc(pb, "iso6"); // Required when using signed CTS offsets in trun boxes
    else if (mov->mode == MODE_MP4 && mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF)
        ffio_wfourcc(pb, "iso5"); // Required when using default-base-is-moof
    else if (mov->mode == MODE_MP4 && mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
        ffio_wfourcc(pb, "iso4");
    else if (mov->mode == MODE_MP4)
        ffio_wfourcc(pb, "isom");
    else if (mov->mode == MODE_IPOD)
        ffio_wfourcc(pb, has_video ? "M4V ":"M4A ");
    else if (mov->mode == MODE_ISM)
        ffio_wfourcc(pb, "isml");
    else if (mov->mode == MODE_F4V)
        ffio_wfourcc(pb, "f4v ");
    else
        ffio_wfourcc(pb, "qt  ");

    if (write_minor)
        avio_wb32(pb, minor);
}

static int mov_write_ftyp_tag(AVIOContext *pb, AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    int64_t pos = avio_tell(pb);
    int has_h264 = 0, has_av1 = 0, has_video = 0, has_dolby = 0, has_id3 = 0;
    int has_iamf = 0;

#if CONFIG_IAMFENC
    for (int i = 0; i < s->nb_stream_groups; i++) {
        const AVStreamGroup *stg = s->stream_groups[i];

        if (stg->type == AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT ||
            stg->type == AV_STREAM_GROUP_PARAMS_IAMF_MIX_PRESENTATION) {
            has_iamf = 1;
            break;
        }
    }
#endif
    for (int i = 0; i < mov->nb_streams; i++) {
        AVStream *st = mov->tracks[i].st;
        if (is_cover_image(st))
            continue;
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
            has_video = 1;
        if (st->codecpar->codec_id == AV_CODEC_ID_H264)
            has_h264 = 1;
        if (st->codecpar->codec_id == AV_CODEC_ID_AV1)
            has_av1 = 1;
        if (st->codecpar->codec_id == AV_CODEC_ID_AC3 ||
            st->codecpar->codec_id == AV_CODEC_ID_EAC3 ||
            st->codecpar->codec_id == AV_CODEC_ID_TRUEHD ||
            av_packet_side_data_get(st->codecpar->coded_side_data,
                                    st->codecpar->nb_coded_side_data,
                                    AV_PKT_DATA_DOVI_CONF))
            has_dolby = 1;
        if (st->codecpar->codec_id == AV_CODEC_ID_TIMED_ID3)
            has_id3 = 1;
    }

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "ftyp");

    // Write major brand
    mov_write_ftyp_tag_internal(pb, s, has_h264, has_video, 1);
    // Write the major brand as the first compatible brand as well
    mov_write_ftyp_tag_internal(pb, s, has_h264, has_video, 0);

    // Write compatible brands, ensuring that we don't write the major brand as a
    // compatible brand a second time.
    if (mov->mode == MODE_ISM) {
        ffio_wfourcc(pb, "piff");
#if CONFIG_AVIF_MUXER
    } else if (mov->mode == MODE_AVIF) {
        const MOVTrack *trk = &mov->tracks[0];
        const AVPixFmtDescriptor *pix_fmt_desc =
            av_pix_fmt_desc_get(s->streams[0]->codecpar->format);
        int depth = 0, log2_chroma_w, log2_chroma_h;

        if (pix_fmt_desc->nb_components > 0) {
            depth = pix_fmt_desc->comp[0].depth;
            log2_chroma_w = pix_fmt_desc->log2_chroma_w;
            log2_chroma_h = pix_fmt_desc->log2_chroma_h;
        } else {
            depth = trk->av1_depth;
            log2_chroma_w = trk->av1_color.subsampling_x;
            log2_chroma_h = trk->av1_color.subsampling_y;
        }
        if (mov->is_animated_avif) {
            // For animated AVIF, major brand is "avis". Add "avif" as a
            // compatible brand.
            ffio_wfourcc(pb, "avif");
            ffio_wfourcc(pb, "msf1");
            ffio_wfourcc(pb, "iso8");
        }
        ffio_wfourcc(pb, "mif1");
        ffio_wfourcc(pb, "miaf");
        if (depth == 8 || depth == 10) {
            // MA1B and MA1A brands are based on AV1 profile. Short hand for
            // computing that is based on chroma subsampling type. 420 chroma
            // subsampling is MA1B.  444 chroma subsampling is MA1A.
            if (!log2_chroma_w && !log2_chroma_h) {
                // 444 chroma subsampling.
                ffio_wfourcc(pb, "MA1A");
            } else {
                // 420 chroma subsampling.
                ffio_wfourcc(pb, "MA1B");
            }
        }
#endif
    } else if (mov->mode != MODE_MOV) {
        // We add tfdt atoms when fragmenting, signal this with the iso6 compatible
        // brand, if not already the major brand. This is compatible with users that
        // don't understand tfdt.
        if (mov->mode == MODE_MP4) {
            if (mov->flags & FF_MOV_FLAG_CMAF)
                ffio_wfourcc(pb, "cmfc");
            if (mov->flags & FF_MOV_FLAG_FRAGMENT && !(mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS))
                ffio_wfourcc(pb, "iso6");
            if (has_av1)
                ffio_wfourcc(pb, "av01");
            if (has_dolby)
                ffio_wfourcc(pb, "dby1");
            if (has_iamf)
                ffio_wfourcc(pb, "iamf");
        } else {
            if (mov->flags & FF_MOV_FLAG_FRAGMENT)
                ffio_wfourcc(pb, "iso6");
            if (mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF)
                ffio_wfourcc(pb, "iso5");
            else if (mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
                ffio_wfourcc(pb, "iso4");
        }
        // Brands prior to iso5 can't be signaled when using default-base-is-moof
        if (!(mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF)) {
            // write isom for mp4 only if it it's not the major brand already.
            if (mov->mode != MODE_MP4 || mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
                ffio_wfourcc(pb, "isom");
            ffio_wfourcc(pb, "iso2");
            if (has_h264)
                ffio_wfourcc(pb, "avc1");
        }
    }

    if (mov->mode == MODE_MP4 &&
        !(mov->flags & FF_MOV_FLAG_FRAGMENT && mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF))
        ffio_wfourcc(pb, "mp41");

    if (mov->flags & FF_MOV_FLAG_DASH && mov->flags & FF_MOV_FLAG_GLOBAL_SIDX)
        ffio_wfourcc(pb, "dash");

    if (has_id3)
        ffio_wfourcc(pb, "aid3");

    if ((mov->mode == MODE_MP4 || mov->mode == MODE_ISM) &&
        mov->encryption_scheme != MOV_ENC_NONE && mov->use_saiz_versions)
        ffio_wfourcc(pb, "saie");

    return update_size(pb, pos);
}

static int mov_write_uuidprof_tag(AVIOContext *pb, AVFormatContext *s)
{
    AVStream       *video_st    = s->streams[0];
    AVCodecParameters *video_par = s->streams[0]->codecpar;
    AVCodecParameters *audio_par = s->streams[1]->codecpar;
    int audio_rate = audio_par->sample_rate;
    int64_t frame_rate = video_st->avg_frame_rate.den ?
                        (video_st->avg_frame_rate.num * 0x10000LL) / video_st->avg_frame_rate.den :
                        0;
    int audio_kbitrate = audio_par->bit_rate / 1000;
    int video_kbitrate = FFMIN(video_par->bit_rate / 1000, 800 - audio_kbitrate);

    if (frame_rate < 0 || frame_rate > INT32_MAX) {
        av_log(s, AV_LOG_ERROR, "Frame rate %f outside supported range\n", frame_rate / (double)0x10000);
        return AVERROR(EINVAL);
    }

    avio_wb32(pb, 0x94); /* size */
    ffio_wfourcc(pb, "uuid");
    ffio_wfourcc(pb, "PROF");

    avio_wb32(pb, 0x21d24fce); /* 96 bit UUID */
    avio_wb32(pb, 0xbb88695c);
    avio_wb32(pb, 0xfac9c740);

    avio_wb32(pb, 0x0);  /* ? */
    avio_wb32(pb, 0x3);  /* 3 sections ? */

    avio_wb32(pb, 0x14); /* size */
    ffio_wfourcc(pb, "FPRF");
    avio_wb32(pb, 0x0);  /* ? */
    avio_wb32(pb, 0x0);  /* ? */
    avio_wb32(pb, 0x0);  /* ? */

    avio_wb32(pb, 0x2c);  /* size */
    ffio_wfourcc(pb, "APRF"); /* audio */
    avio_wb32(pb, 0x0);
    avio_wb32(pb, 0x2);   /* TrackID */
    ffio_wfourcc(pb, "mp4a");
    avio_wb32(pb, 0x20f);
    avio_wb32(pb, 0x0);
    avio_wb32(pb, audio_kbitrate);
    avio_wb32(pb, audio_kbitrate);
    avio_wb32(pb, audio_rate);
    avio_wb32(pb, audio_par->ch_layout.nb_channels);

    avio_wb32(pb, 0x34);  /* size */
    ffio_wfourcc(pb, "VPRF");   /* video */
    avio_wb32(pb, 0x0);
    avio_wb32(pb, 0x1);    /* TrackID */
    if (video_par->codec_id == AV_CODEC_ID_H264) {
        ffio_wfourcc(pb, "avc1");
        avio_wb16(pb, 0x014D);
        avio_wb16(pb, 0x0015);
    } else {
        ffio_wfourcc(pb, "mp4v");
        avio_wb16(pb, 0x0000);
        avio_wb16(pb, 0x0103);
    }
    avio_wb32(pb, 0x0);
    avio_wb32(pb, video_kbitrate);
    avio_wb32(pb, video_kbitrate);
    avio_wb32(pb, frame_rate);
    avio_wb32(pb, frame_rate);
    avio_wb16(pb, video_par->width);
    avio_wb16(pb, video_par->height);
    avio_wb32(pb, 0x010001); /* ? */

    return 0;
}

static int mov_write_identification(AVIOContext *pb, AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    int i;

    mov_write_ftyp_tag(pb,s);
    if (mov->mode == MODE_PSP) {
        int video_streams_nb = 0, audio_streams_nb = 0, other_streams_nb = 0;
        for (i = 0; i < mov->nb_streams; i++) {
            AVStream *st = mov->tracks[i].st;
            if (is_cover_image(st))
                continue;
            if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
                video_streams_nb++;
            else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
                audio_streams_nb++;
            else
                other_streams_nb++;
            }

        if (video_streams_nb != 1 || audio_streams_nb != 1 || other_streams_nb) {
            av_log(s, AV_LOG_ERROR, "PSP mode need one video and one audio stream\n");
            return AVERROR(EINVAL);
        }
        return mov_write_uuidprof_tag(pb, s);
    }
    return 0;
}

static int mov_parse_mpeg2_frame(AVPacket *pkt, uint32_t *flags)
{
    uint32_t c = -1;
    int i, closed_gop = 0;

    for (i = 0; i < pkt->size - 4; i++) {
        c = (c << 8) + pkt->data[i];
        if (c == 0x1b8) { // gop
            closed_gop = pkt->data[i + 4] >> 6 & 0x01;
        } else if (c == 0x100) { // pic
            int temp_ref = (pkt->data[i + 1] << 2) | (pkt->data[i + 2] >> 6);
            if (!temp_ref || closed_gop) // I picture is not reordered
                *flags = MOV_SYNC_SAMPLE;
            else
                *flags = MOV_PARTIAL_SYNC_SAMPLE;
            break;
        }
    }
    return 0;
}

static void mov_parse_vc1_frame(AVPacket *pkt, MOVTrack *trk)
{
    const uint8_t *start, *next, *end = pkt->data + pkt->size;
    int seq = 0, entry = 0;
    int key = pkt->flags & AV_PKT_FLAG_KEY;
    start = find_next_marker(pkt->data, end);
    for (next = start; next < end; start = next) {
        next = find_next_marker(start + 4, end);
        switch (AV_RB32(start)) {
        case VC1_CODE_SEQHDR:
            seq = 1;
            break;
        case VC1_CODE_ENTRYPOINT:
            entry = 1;
            break;
        case VC1_CODE_SLICE:
            trk->vc1_info.slices = 1;
            break;
        }
    }
    if (!trk->entry && trk->vc1_info.first_packet_seen)
        trk->vc1_info.first_frag_written = 1;
    if (!trk->entry && !trk->vc1_info.first_frag_written) {
        /* First packet in first fragment */
        trk->vc1_info.first_packet_seq   = seq;
        trk->vc1_info.first_packet_entry = entry;
        trk->vc1_info.first_packet_seen  = 1;
    } else if ((seq && !trk->vc1_info.packet_seq) ||
               (entry && !trk->vc1_info.packet_entry)) {
        int i;
        for (i = 0; i < trk->entry; i++)
            trk->cluster[i].flags &= ~MOV_SYNC_SAMPLE;
        trk->has_keyframes = 0;
        if (seq)
            trk->vc1_info.packet_seq = 1;
        if (entry)
            trk->vc1_info.packet_entry = 1;
        if (!trk->vc1_info.first_frag_written) {
            /* First fragment */
            if ((!seq   || trk->vc1_info.first_packet_seq) &&
                (!entry || trk->vc1_info.first_packet_entry)) {
                /* First packet had the same headers as this one, readd the
                 * sync sample flag. */
                trk->cluster[0].flags |= MOV_SYNC_SAMPLE;
                trk->has_keyframes = 1;
            }
        }
    }
    if (trk->vc1_info.packet_seq && trk->vc1_info.packet_entry)
        key = seq && entry;
    else if (trk->vc1_info.packet_seq)
        key = seq;
    else if (trk->vc1_info.packet_entry)
        key = entry;
    if (key) {
        trk->cluster[trk->entry].flags |= MOV_SYNC_SAMPLE;
        trk->has_keyframes++;
    }
}

static void mov_parse_truehd_frame(AVPacket *pkt, MOVTrack *trk)
{
    int length;

    if (pkt->size < 8)
        return;

    length = (AV_RB16(pkt->data) & 0xFFF) * 2;
    if (length < 8 || length > pkt->size)
        return;

    if (AV_RB32(pkt->data + 4) == 0xF8726FBA) {
        trk->cluster[trk->entry].flags |= MOV_SYNC_SAMPLE;
        trk->has_keyframes++;
    }

    return;
}

static int mov_flush_fragment_interleaving(AVFormatContext *s, MOVTrack *track)
{
    MOVMuxContext *mov = s->priv_data;
    int ret, buf_size;
    uint8_t *buf;
    int i, offset;

    if (!track->mdat_buf)
        return 0;
    if (!mov->mdat_buf) {
        if ((ret = avio_open_dyn_buf(&mov->mdat_buf)) < 0)
            return ret;
    }
    buf_size = mov_get_dyn_buf(track->mdat_buf, &buf);
    if (buf_size < 0)
        return buf_size;

    offset = avio_tell(mov->mdat_buf);
    avio_write(mov->mdat_buf, buf, buf_size);
    ffio_reset_dyn_buf(track->mdat_buf);

    for (i = track->entries_flushed; i < track->entry; i++)
        track->cluster[i].pos += offset;
    track->entries_flushed = track->entry;
    return 0;
}

static int mov_write_squashed_packet(AVFormatContext *s, MOVTrack *track)
{
    MOVMuxContext *mov = s->priv_data;
    AVPacket *squashed_packet = mov->pkt;
    int ret = AVERROR_BUG;

    switch (track->st->codecpar->codec_id) {
    case AV_CODEC_ID_TTML: {
        int had_packets = !!track->squashed_packet_queue.head;

        if ((ret = ff_mov_generate_squashed_ttml_packet(s, track, squashed_packet)) < 0) {
            goto finish_squash;
        }

        // We have generated a padding packet (no actual input packets in
        // queue) and its duration is zero. Skipping writing it.
        if (!had_packets && squashed_packet->duration == 0) {
            goto finish_squash;
        }

        track->end_reliable = 1;
        break;
    }
    default:
        ret = AVERROR(EINVAL);
        goto finish_squash;
    }

    squashed_packet->stream_index = track->st->index;

    ret = mov_write_single_packet(s, squashed_packet);

finish_squash:
    av_packet_unref(squashed_packet);

    return ret;
}

static int mov_write_squashed_packets(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;

    for (int i = 0; i < mov->nb_streams; i++) {
        MOVTrack *track = &mov->tracks[i];
        int ret = AVERROR_BUG;

        if (track->squash_fragment_samples_to_one && !track->entry) {
            if ((ret = mov_write_squashed_packet(s, track)) < 0) {
                av_log(s, AV_LOG_ERROR,
                       "Failed to write squashed packet for %s stream with "
                       "index %d and track id %d. Error: %s\n",
                       avcodec_get_name(track->st->codecpar->codec_id),
                       track->st->index, track->track_id,
                       av_err2str(ret));
                return ret;
            }
        }
    }

    return 0;
}

static int mov_finish_fragment(MOVMuxContext *mov, MOVTrack *track,
                               int64_t ref_pos)
{
    int i;
    if (!track->entry)
        return 0;
    if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED) {
        for (i = 0; i < track->entry; i++)
            track->cluster[i].pos += ref_pos + track->data_offset;
        if (av_reallocp_array(&track->cluster_written,
                              track->entry_written + track->entry,
                              sizeof(*track->cluster)))
            return AVERROR(ENOMEM);
        memcpy(&track->cluster_written[track->entry_written],
               track->cluster, track->entry * sizeof(*track->cluster));
        track->entry_written += track->entry;
    }
    if (track->cenc.aes_ctr || track->cenc.aes_cbc)
        ff_mov_cenc_flush(&track->cenc);
    if (track->fragment_bounds) {
        int64_t start = track->cluster[0].dts;
        int64_t end   = mov_track_end_dts(track);

        if (track->flags & MOV_TRACK_CTTS) {
            start = INT64_MAX;
            end   = INT64_MIN;
            for (int i = 0; i < track->entry; i++) {
                const MOVIentry *sample = &track->cluster[i];
                int64_t pts = av_sat_add64(sample->dts, mov_sample_cts(mov, sample));

                start = FFMIN(start, pts);
                end   = FFMAX(end, av_sat_add64(pts, get_cluster_duration(track, i)));
            }
        }
        if (end > start) {
            track->fragment_bounds->start = FFMIN(track->fragment_bounds->start, start);
            track->fragment_bounds->end   = FFMAX(track->fragment_bounds->end, end);
        }
    }
    if (track->par->codec_id == AV_CODEC_ID_OPUS) {
        const int size = FF_ARRAY_ELEMS(track->roll_history);
        const int n = FFMIN(track->entry, size);

        memmove(track->roll_history, track->roll_history + n,
                (size - n) * sizeof(*track->roll_history));
        for (i = 0; i < n; i++)
            track->roll_history[size - n + i] = get_cluster_duration(track, track->entry - n + i);
    }
    track->last_duration = get_cluster_duration(track, track->entry - 1);
    track->entry = 0;
    track->entries_flushed = 0;
    track->end_reliable = 0;
    return 0;
}

/**
 * With negative CTS offsets, lower dts_shift so that the earliest presented
 * sample of the first fragment, such as a leading picture after an open GOP
 * key frame, is composed at tfdt. Packets written later keep the lowered
 * dts_shift, so their composition offsets have that much less range.
 */
static void mov_shift_leading_pictures(MOVTrack *track)
{
    int64_t shift = 0, max_cts, offset;

    /* ISMV carries the fragment timestamp in tfxd. */
    if (track->mode == MODE_ISM || track->dts_shift == AV_NOPTS_VALUE ||
        track->dts_shift_final || !track->entry)
        return;
    track->dts_shift_final = 1;

    max_cts = track->cluster[0].cts;
    for (int i = 1; i < track->entry; i++) {
        shift   = FFMIN(shift, track->cluster[i].dts + track->cluster[i].cts -
                               track->cluster[0].dts);
        max_cts = FFMAX(max_cts, track->cluster[i].cts);
    }
    /* The next sample starts at the track end and is presented at end_pts. */
    if (track->end_pts != AV_NOPTS_VALUE)
        max_cts = FFMAX(max_cts, av_sat_sub64(track->end_pts, mov_track_end_dts(track)));
    if (!shift || max_cts > INT32_MAX + shift)
        return;

    /* Keep an origin set by frag_discont if tfdt can absorb the shift. */
    offset = track->cluster[0].dts - track->start_dts;
    if (offset || track->start_dts_explicit) {
        if (offset < -shift)
            return;
        track->track_duration += shift;
    } else {
        track->start_dts += shift;
        if (track->start_cts != AV_NOPTS_VALUE)
            track->start_cts -= shift;
    }
    for (int i = 0; i < track->entry; i++) {
        track->cluster[i].dts += shift;
        track->cluster[i].cts -= shift;
    }
    track->dts_shift += shift;
    track->flags |= MOV_TRACK_CTTS;
}

/* Where the edit list starts the track and how much of it is presented. */
static void mov_update_edit(const MOVMuxContext *mov, MOVTrack *trk)
{
    int64_t duration;

    trk->edit_start = trk->start_dts + trk->start_cts;
    if (trk->start_dts_explicit) {
        const MOVIentry *first = trk->entry_written ? trk->cluster_written : trk->cluster;
        trk->edit_start = first->dts + first->cts;
    }
    /* Subtract priming before rounding. Zero would signal an open-ended edit. */
    duration = trk->elst_end_pts - mov_edit_origin(trk);
    trk->edit_duration = duration > 0 ? FFMAX(mov_to_movie_time(mov, trk, duration), 1) : 0;
}

/**
 * A video track that starts after another track gets a longer first sample
 * instead of a late start, on which readers disagree. Its first samples may
 * come after fragments of the other tracks.
 */
static void mov_align_video_start(MOVMuxContext *mov)
{
    AVRational tb = { 0, 1 };
    int64_t start = 0;

    /* Without an edit list a sample table starts at zero. */
    if (!mov->use_editlist && mov_packet_uses_stbl(mov))
        return;

    for (int i = 0; i < mov->nb_streams; i++) {
        const MOVTrack *track = &mov->tracks[i];
        AVRational q = { 1, track->timescale };

        if (track->start_pts != AV_NOPTS_VALUE &&
            (!tb.num || av_compare_ts(track->start_pts, q, start, tb) < 0)) {
            start = track->start_pts;
            tb    = q;
        }
    }
    /* An edit list cuts what is before zero. */
    if (mov->use_editlist)
        start = FFMAX(start, 0);

    for (int i = 0; i < mov->nb_streams; i++) {
        MOVTrack *track = &mov->tracks[i];
        MOVIentry *first = track->cluster;
        int64_t late;

        /* Only the first sample of the track can be lengthened. */
        if (track->par->codec_type != AVMEDIA_TYPE_VIDEO || !track->entry ||
            track->sample_count > track->entry ||
            track->start_pts < first->dts + first->cts)
            continue;
        late = first->dts + first->cts -
               av_rescale_q(start, tb, (AVRational){ 1, track->timescale });
        /* Only an edit list can cut a reorder delay moved before zero. */
        if (mov->moov_written || !mov->use_editlist)
            late = FFMIN(late, first->dts - FFMIN(track->start_dts, 0));
        if (late <= 0 || late + get_cluster_duration(track, 0) > INT_MAX)
            continue;
        first->dts -= late;
        if (first->dts < track->start_dts) {
            track->track_duration += track->start_dts - first->dts;
            track->start_dts       = first->dts;
        }
        mov_update_edit(mov, track);
    }
}

static int mov_set_initial_moov_offsets(AVFormatContext *s, int64_t pos)
{
    MOVMuxContext *mov = s->priv_data;
    int size, changed;

    // The scratch moov starts at zero, but stbl saio offsets are absolute.
    // Recount if replacing stco with co64 changes the moov size.
    do {
        mov->moov_file_offset = pos;
        size = get_moov_size(s);
        mov->moov_file_offset = 0;
        if (size < 0)
            return size;

        changed = 0;
        for (int i = 0; i < mov->nb_tracks; i++) {
            MOVTrack *track = &mov->tracks[i];
            int was_co64 = co64_required(track);
            track->data_offset = pos + size + 8;
            changed |= was_co64 != co64_required(track);
        }
    } while (changed);

    return 0;
}

/* A later dts leaves a gap if a whole sample is missing. Less is timestamp
 * rounding, unless the last sample was trimmed. Video has no gaps, a frame
 * lasts until the next one. */
static int mov_has_gap(const MOVTrack *track, int64_t dts)
{
    int64_t min = track->end_trimmed ? 1 : track->end_duration;

    if (track->par->codec_type == AVMEDIA_TYPE_VIDEO)
        return 0;
    return track->end_duration > 0 && dts - mov_track_end_dts(track) >= min;
}

/**
 * Let the last sample end at the next packet of the track. A gap before that
 * packet is left to its tfdt.
 */
static void mov_set_fragment_end(const MOVMuxContext *mov, MOVTrack *track,
                                 int64_t dts, int64_t pts)
{
    int gap = mov_has_gap(track, dts);

    if (!gap)
        track->track_duration = dts - track->start_dts;
    /* sidx durations reach the next fragment, moov and tfxd ones only have the samples. */
    if (!gap || (mov->mode != MODE_ISM && !mov_packet_uses_stbl(mov)))
        track->end_pts = pts != AV_NOPTS_VALUE ? pts : dts;
    track->end_reliable = 1;
}

static int mov_flush_fragment_internal(AVFormatContext *s, int force)
{
    MOVMuxContext *mov = s->priv_data;
    int i, first_track = -1;
    int64_t mdat_size = 0, mdat_start = 0;
    int ret;
    int has_video = 0, starts_with_key = 0, first_video_track = 1;

    if (!(mov->flags & FF_MOV_FLAG_FRAGMENT))
        return 0;

    // Check if we have any tracks that require squashing.
    // In that case, we'll have to write the packet here.
    if ((ret = mov_write_squashed_packets(s)) < 0)
        return ret;

    /* Don't write the initial moov unless all tracks have data, or with a
     * negative force at least their extradata */
    if (!mov->moov_written && force <= 0) {
        for (i = 0; i < mov->nb_tracks; i++)
            if (!mov->tracks[i].entry && !is_cover_image(mov->tracks[i].st) &&
                !(force && mov->tracks[i].extradata_size[0]))
                return 0;
    }

    // Try to fill in the duration of the last packet in each stream
    // from queued packets in the interleave queues. If the flushing
    // of fragments was triggered automatically by an AVPacket, we
    // already have reliable info for the end of that track, but other
    // tracks may need to be filled in.
    for (i = 0; i < mov->nb_streams; i++) {
        MOVTrack *track = &mov->tracks[i];

        if (track->entry && !track->end_reliable && !track->end_trimmed) {
            const AVPacket *pkt = ff_interleaved_peek(s, i);
            if (pkt) {
                int64_t offset, dts, pts;
                ff_get_muxer_ts_offset(s, i, &offset);
                pts = pkt->pts + offset;
                dts = pkt->dts + offset;
                if (track->dts_shift != AV_NOPTS_VALUE)
                    dts += track->dts_shift;
                if (mov_has_audio_blocks(track))
                    pts = dts = mov_audio_blocks_end(track);
                /* check_pkt() may have moved the written samples past this
                 * packet; it cannot end the track before them. */
                if (dts >= track->cluster[track->entry - 1].dts)
                    mov_set_fragment_end(mov, track, dts, pts);
            }
        }
    }

    mov_align_video_start(mov);

    if (!mov->moov_written) {
        int64_t pos = avio_tell(s->pb);
        uint8_t *buf;
        int buf_size;

        /* A delayed moov is written alone, and more leading pictures can
         * still join the first fragment, unless its edit list needs them. */
        if (!(mov->flags & FF_MOV_FLAG_DELAY_MOOV) || mov->use_editlist)
            for (i = 0; i < mov->nb_tracks; i++)
                mov_shift_leading_pictures(&mov->tracks[i]);

        /* An empty moov has no initial chunk offsets to calculate. */
        if (!(mov->flags & FF_MOV_FLAG_EMPTY_MOOV) &&
            (ret = mov_set_initial_moov_offsets(s, pos)) < 0)
            return ret;

        avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_HEADER);
        if (mov->flags & FF_MOV_FLAG_DELAY_MOOV &&
            !(mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED))
            mov_write_identification(s->pb, s);
        /* The manifest needs the extradata, like the moov. */
        if (mov->flags & FF_MOV_FLAG_DELAY_MOOV && mov->flags & FF_MOV_FLAG_ISML)
            mov_write_isml_manifest(s->pb, mov, s);
        if ((ret = mov_write_initial_moov_tag(s->pb, mov, s)) < 0)
            return ret;
        if (mov->moov_end)
            *mov->moov_end = avio_tell(s->pb);

        if (mov->flags & FF_MOV_FLAG_DELAY_MOOV) {
            if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX)
                mov->reserved_header_pos = avio_tell(s->pb);
            avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_FLUSH_POINT);
            mov->moov_written = 1;
            return 0;
        }

        if (mov->mdat_buf) {
            buf_size = mov_get_dyn_buf(mov->mdat_buf, &buf);
            if (buf_size < 0)
                return buf_size;
            avio_wb32(s->pb, buf_size + 8);
            ffio_wfourcc(s->pb, "mdat");
            avio_write(s->pb, buf, buf_size);
            ffio_reset_dyn_buf(mov->mdat_buf);
        }

        if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX)
            mov->reserved_header_pos = avio_tell(s->pb);

        mov->moov_written = 1;
        mov->mdat_size = 0;
        for (i = 0; i < mov->nb_tracks; i++)
            if ((ret = mov_finish_fragment(mov, &mov->tracks[i], 0)) < 0)
                return ret;
        avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_FLUSH_POINT);
        return 0;
    }

    for (i = 0; i < mov->nb_tracks; i++)
        mov_shift_leading_pictures(&mov->tracks[i]);

    if (mov->frag_interleave) {
        for (i = 0; i < mov->nb_tracks; i++) {
            MOVTrack *track = &mov->tracks[i];
            int ret;
            if ((ret = mov_flush_fragment_interleaving(s, track)) < 0)
                return ret;
        }

        if (!mov->mdat_buf)
            return 0;
        mdat_size = avio_tell(mov->mdat_buf);
    }

    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        if (mov->flags & FF_MOV_FLAG_SEPARATE_MOOF || mov->frag_interleave)
            track->data_offset = 0;
        else
            track->data_offset = mdat_size;
        if (track->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            has_video = 1;
            if (first_video_track) {
                if (track->entry)
                    starts_with_key = track->cluster[0].flags & MOV_SYNC_SAMPLE;
                first_video_track = 0;
            }
        }
        if (!track->entry)
            continue;
        mov_drop_padding_blocks(track);
        if (track->mdat_buf)
            mdat_size += avio_tell(track->mdat_buf);
        if (first_track < 0)
            first_track = i;
    }

    if (!mdat_size)
        return 0;

    avio_write_marker(s->pb,
                      av_rescale(mov->tracks[first_track].cluster[0].dts, AV_TIME_BASE, mov->tracks[first_track].timescale),
                      (has_video ? starts_with_key : mov->tracks[first_track].cluster[0].flags & MOV_SYNC_SAMPLE) ? AVIO_DATA_MARKER_SYNC_POINT : AVIO_DATA_MARKER_BOUNDARY_POINT);

    for (i = first_track; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];
        int buf_size, write_moof = 1, moof_tracks = -1;
        uint8_t *buf;

        if (!track->entry)
            continue;
        if (mov->flags & FF_MOV_FLAG_SEPARATE_MOOF) {
            mdat_size = avio_tell(track->mdat_buf);
            moof_tracks = i;
        } else {
            write_moof = i == first_track;
        }

        if (write_moof) {
            avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_FLUSH_POINT);

            if ((ret = mov_write_moof_tag(s->pb, mov, moof_tracks, mdat_size)) < 0)
                return ret;
            mov->fragments++;

            avio_wb32(s->pb, mdat_size + 8);
            ffio_wfourcc(s->pb, "mdat");
            mdat_start = avio_tell(s->pb);
        }

        if ((ret = mov_finish_fragment(mov, track, mdat_start)) < 0)
            return ret;
        if (!mov->frag_interleave) {
            if (!track->mdat_buf)
                continue;
            buf_size = mov_get_dyn_buf(track->mdat_buf, &buf);
            if (buf_size < 0)
                return buf_size;
            avio_write(s->pb, buf, buf_size);
            ffio_reset_dyn_buf(track->mdat_buf);
        } else {
            if (!mov->mdat_buf)
                continue;
            buf_size = mov_get_dyn_buf(mov->mdat_buf, &buf);
            if (buf_size < 0)
                return buf_size;
            avio_write(s->pb, buf, buf_size);
            ffio_reset_dyn_buf(mov->mdat_buf);
        }
    }

    mov->mdat_size = 0;

    avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_FLUSH_POINT);
    return 0;
}

/* A failed flush may have written part of a box or consumed samples, so the
 * file cannot be finished; return the same error from then on. */
static int mov_flush_fragment(AVFormatContext *s, int force)
{
    MOVMuxContext *mov = s->priv_data;
    int ret = mov->flush_error;

    if (!ret && (ret = mov_flush_fragment_internal(s, force)) < 0)
        mov->flush_error = ret;
    return ret;
}

static int mov_auto_flush_fragment(AVFormatContext *s, int force)
{
    MOVMuxContext *mov = s->priv_data;
    int had_moov = mov->moov_written;
    int ret = mov_flush_fragment(s, force);
    if (ret < 0)
        return ret;
    // If using delay_moov, the first flush only wrote the moov,
    // not the actual moof+mdat pair, thus flush once again.
    if (!had_moov && mov->flags & FF_MOV_FLAG_DELAY_MOOV)
        ret = mov_flush_fragment(s, force);
    return ret;
}

static int check_pkt(AVFormatContext *s, MOVTrack *trk, AVPacket *pkt,
                     int dts_shifted)
{
    int64_t ref;
    uint64_t duration;

    if (trk->entry) {
        ref = trk->cluster[trk->entry - 1].dts;
    } else if (   trk->start_dts != AV_NOPTS_VALUE
               && !trk->frag_discont) {
        ref = mov_track_end_dts(trk);
    } else {
        ref = pkt->dts; // Skip tests for the first packet
        dts_shifted = 1;
    }

    if (trk->dts_shift != AV_NOPTS_VALUE && !dts_shifted) {
        /* With negative CTS offsets we have set an offset to the DTS,
         * reverse this for the check. */
        ref -= trk->dts_shift;
    }

    duration = pkt->dts - ref;
    if (pkt->dts < ref || duration >= INT_MAX) {
        av_log(s, AV_LOG_WARNING, "Packet duration: %"PRId64" / dts: %"PRId64" in stream %d is out of range\n",
               duration, pkt->dts, pkt->stream_index);

        pkt->dts = ref + 1;
        pkt->pts = AV_NOPTS_VALUE;
    }

    if (pkt->duration < 0 || pkt->duration > INT_MAX) {
        av_log(s, AV_LOG_ERROR, "Application provided duration: %"PRId64" in stream %d is invalid\n", pkt->duration, pkt->stream_index);
        return AVERROR(EINVAL);
    }
    return 0;
}

void ff_mov_set_audio_fragment_bounds(AVFormatContext *s, int stream_index,
                                       MOVFragmentBounds *bounds)
{
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *track = s->streams[stream_index]->priv_data;

    bounds->start = INT64_MAX;
    bounds->end = INT64_MIN;
    if (mov->flags & FF_MOV_FLAG_FRAG_CUSTOM &&
        track->par->codec_type == AVMEDIA_TYPE_AUDIO)
        track->fragment_bounds = bounds;
}

static int mov_frag_needs_pts_continuity(const MOVMuxContext *mov)
{
    return mov_has_local_sidx(mov) || mov->mode == MODE_ISM;
}

int ff_mov_set_fragment_end_hint(AVFormatContext *s, int stream_index,
                                 const AVPacket *pkt, AVRational src_time_base,
                                 int64_t *cut_pts)
{
    MOVMuxContext *mov = s->priv_data;
    AVStream *st;
    MOVTrack *track;
    int64_t offset, dts, pts, candidate_duration, end_pts;
    int needs_pts_continuity;

    if (!(mov->flags & FF_MOV_FLAG_FRAGMENT) ||
        stream_index < 0 || stream_index >= s->nb_streams ||
        pkt->dts == AV_NOPTS_VALUE)
        return 0;

    st = s->streams[stream_index];
    track = st->priv_data;
    if (track->start_dts == AV_NOPTS_VALUE || (!track->entry && !cut_pts))
        return 0;

    if (ff_get_muxer_ts_offset(s, stream_index, &offset) < 0)
        return 0;

    dts = av_rescale_q(pkt->dts, src_time_base, st->time_base) + offset;
    pts = pkt->pts == AV_NOPTS_VALUE
        ? AV_NOPTS_VALUE
        : av_rescale_q(pkt->pts, src_time_base, st->time_base) + offset;
    if (track->dts_shift != AV_NOPTS_VALUE)
        dts += track->dts_shift;

    candidate_duration = av_sat_sub64(dts, track->start_dts);
    if (candidate_duration < 0 ||
        (track->entry && (dts <= track->cluster[track->entry - 1].dts ||
                          dts - (uint64_t)track->cluster[track->entry - 1].dts > INT_MAX)))
        return 0;

    needs_pts_continuity = !track->frag_discont && mov_frag_needs_pts_continuity(mov);
    if (track->end_trimmed && candidate_duration > track->track_duration)
        goto keep_endpoint;
    /* Trailing discard can leave the presentation endpoint before the
     * decode boundary. Now that we have a successor, update the index too:
     * forcing its PTS back to that endpoint would retime it. */
    if (candidate_duration == track->track_duration) {
        int64_t full_end = dts;

        /* Compare presentation endpoints to detect trim in either trun version. */
        if (track->entry) {
            const MOVIentry *last = &track->cluster[track->entry - 1];

            full_end = av_sat_add64(dts, mov_sample_cts(mov, last));
        }
        if (!track->entry || !needs_pts_continuity ||
            track->par->codec_type != AVMEDIA_TYPE_AUDIO || track->end_pts >= full_end)
            goto keep_endpoint;
    }
    if (!track->entry)
        return 0;

    end_pts = pts != AV_NOPTS_VALUE ? pts : dts;
    if (mov_has_local_sidx(mov)) {
        int64_t start_pts = mov_fragment_start(track);

        /* The index stores subsegment_duration as an unsigned 32-bit value. */
        if (end_pts < start_pts || end_pts - (uint64_t)start_pts > UINT32_MAX)
            goto keep_endpoint;
    }
    if (cut_pts)
        *cut_pts = pts;

    mov_set_fragment_end(mov, track, dts, pts);

    return 1;

keep_endpoint:
    if (cut_pts) {
        // If the indexed endpoint is unchanged, it is also the next start.
        *cut_pts = needs_pts_continuity ? track->end_pts : pts;
    }
    return 0;
}

/**
 * Whether the composition offset of pkt does not fit the ctts entry: signed
 * for version 1, as written with negative_cts_offsets, keeping the existing
 * version 0 range otherwise.
 */
static int mov_cts_out_of_range(const MOVMuxContext *mov, const AVPacket *pkt)
{
    uint64_t delta;

    if (pkt->pts == AV_NOPTS_VALUE)
        return 0;
    if (mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS)
        delta = (uint64_t)pkt->pts - pkt->dts;
    else
        delta = (uint64_t)pkt->dts - pkt->pts;
    return delta != (int32_t)delta;
}

int ff_mov_gap_starts_fragment(AVFormatContext *s, int stream_index, int64_t dts)
{
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *track = &mov->tracks[stream_index];
    int64_t offset;

    return track->par->codec_type == AVMEDIA_TYPE_AUDIO && track->entry &&
           !mov_packet_uses_stbl(mov) &&
           ff_get_muxer_ts_offset(s, stream_index, &offset) >= 0 &&
           mov_has_gap(track, dts + offset);
}

static int mov_audio_frame_samples(MOVTrack *track, const AVPacket *pkt,
                                   int *rate)
{
    AVCodecParameters par = *track->par;
    int index = track->last_stsd_index;
    int size = track->extradata_size[index];

    if (av_packet_get_side_data(pkt, AV_PKT_DATA_ENCRYPTION_INFO, NULL))
        return 0;

    if (size) {
        par.extradata      = track->extradata[index];
        par.extradata_size = size;
    }
    if (size && par.codec_id == AV_CODEC_ID_AAC) {
        MPEG4AudioConfig cfg = { 0 };

        if (avpriv_mpeg4audio_get_config2(&cfg, par.extradata, size, 1, NULL) >= 0 &&
            cfg.sample_rate > 0 && cfg.frame_length > 0) {
            int config_rate = cfg.ext_sample_rate ? cfg.ext_sample_rate : cfg.sample_rate;

            par.frame_size = ff_mpeg4audio_frame_length(&cfg);
            if (!index && cfg.object_type == AOT_AAC_LC &&
                cfg.sbr < 0 && par.sample_rate == 2LL * config_rate)
                par.frame_size *= 2;
            else
                par.sample_rate = config_rate;
        }
    } else if (index) {
        par.sample_rate = ff_mov_audio_sample_rate(&par);
    }
    *rate = par.sample_rate;
    return ff_mov_packet_samples(&par, pkt, &track->vorbis_parse);
}

/**
 * Set where the track starts from its first packet, and the priming that
 * its edit list cuts from the leading ones.
 */
static void mov_set_track_start(AVFormatContext *s, MOVTrack *trk, const AVPacket *pkt)
{
    MOVMuxContext *mov = s->priv_data;
    const uint8_t *skip = mov_audio_skip(trk, pkt);
    int64_t leading_skip = skip ? av_rescale(AV_RL32(skip), trk->timescale,
                                             trk->par->sample_rate) : 0;
    int uses_stbl = mov_packet_uses_stbl(mov);

    if (trk->start_dts == AV_NOPTS_VALUE) {
        trk->start_dts = pkt->dts;
        trk->start_pts = (pkt->pts == AV_NOPTS_VALUE ? pkt->dts : pkt->pts) + leading_skip;
        if (trk->frag_discont) {
            trk->start_dts_explicit = 1;
            trk->start_pts = AV_NOPTS_VALUE;
            if (mov->use_editlist) {
                /* Pretend the whole stream started at pts=0, with earlier fragments
                 * already written. If the stream started at pts=0, the duration sum
                 * of earlier fragments would have been pkt->pts. */
                trk->start_dts  = pkt->dts - pkt->pts;
            } else {
                /* Pretend the whole stream started at dts=0, with earlier fragments
                 * already written, with a duration summing up to pkt->dts. */
                trk->start_dts  = 0;
            }
            trk->frag_discont = 0;
        } else if (!uses_stbl) {
            /* The tfdt of the first fragment has a late start, and the
             * whole start time without an edit list; with decode times
             * moved to the presentation times, only a late start. The
             * start the sample tables left out is not in it either. */
            if (trk->dts_shift == AV_NOPTS_VALUE || pkt->dts > trk->dts_shift)
                trk->start_dts = FFMIN(pkt->dts, av_rescale(mov->movie_start, trk->timescale,
                                                            mov->movie_timescale));
            if (trk->start_dts < 0 && mov->moov_written)
                av_log(s, AV_LOG_WARNING,
                       "Track %d starts with a negative dts %"PRId64", while the moov "
                       "already has been written. Set the delay_moov flag to handle "
                       "this case.\n",
                       pkt->stream_index, pkt->dts);
        } else if (!mov->use_editlist) {
            /* A sample table without an edit list has no start time. */
            if (trk->par->codec_type == AVMEDIA_TYPE_VIDEO &&
                pkt->pts != AV_NOPTS_VALUE && pkt->pts > pkt->dts)
                av_log(s, AV_LOG_WARNING, "Stream %d has a reorder delay and there is no edit "
                       "list to remove it, it starts late.\n", pkt->stream_index);
            if (s->avoid_negative_ts == AVFMT_AVOID_NEG_TS_MAKE_ZERO) {
                /* Shifting the first track to start from zero. If the other
                 * streams start from a later timestamp, we won't be able
                 * to signal the difference in starting time without an edit list.
                 * Thus move the timestamp for this first sample to 0, increasing
                 * its duration instead. Not for audio: players ignore that, so the
                 * delay is dropped. */
                int audio = trk->par->codec_type == AVMEDIA_TYPE_AUDIO;

                if (!audio)
                    trk->cluster[0].dts = trk->start_dts = 0;
                if (pkt->dts > 0)
                    av_log(s, AV_LOG_WARNING, "Stream %d starts late and there is no edit list "
                           "to write it, %s.\n", pkt->stream_index,
                           audio ? "the delay is lost" : "its first sample is lengthened");
            }
        }
    }
    if (leading_skip && mov->use_editlist && !mov->moov_written && !trk->start_dts_explicit &&
        pkt->dts <= trk->cluster[0].dts + trk->priming) {
        /* The edit list cuts the priming, a late start counts from its end. */
        trk->priming = pkt->dts - trk->cluster[0].dts + leading_skip;
        if (!uses_stbl)
            trk->start_dts = FFMIN(trk->start_dts, -trk->priming);
    }
}

/**
 * Durations of an audio packet: how long it is presented, and how long its
 * sample is. An edit list with an end cuts a trailing trim, so the sample
 * keeps what it decodes to; in fragmented files and without an edit list the
 * sample is as long as what is presented.
 *
 * @param stored the packet duration or the last known one, replaced by the
 *               duration of the sample
 * @return the presented duration
 */
static int64_t mov_audio_durations(MOVMuxContext *mov, MOVTrack *trk, const AVPacket *pkt,
                                   int64_t *stored)
{
    const AVCodecParameters *par = trk->par;
    const uint8_t *skip = mov_audio_skip(trk, pkt);
    int64_t discard = skip ? AV_RL32(skip + 4) : 0, trim = discard, duration = *stored, coded;
    int blocks = mov_has_audio_blocks(trk);
    int fixed  = !blocks && !trk->audio_vbr && mov_packet_uses_stbl(mov);
    int sample_rate = par->sample_rate, samples;

    /* An IAMF sample holds one frame of each substream. */
    samples = blocks    ? ff_mov_packet_samples(trk->par, pkt, NULL) :
              trk->iamf ? par->frame_size :
              trk->sample_size && !trk->audio_vbr ? trk->cluster[trk->entry].entries :
              mov_audio_frame_samples(trk, pkt, &sample_rate);
    coded = av_rescale(samples, trk->timescale, sample_rate);
    if (coded > 0) {
        /* A later DTS within the packet is not a gap. */
        trk->end_duration = coded;
        /* A last packet of whole blocks may be shorter than its blocks. */
        if (blocks && !trim && pkt->duration > 0)
            trim = FFMAX(samples - av_rescale(pkt->duration, sample_rate, trk->timescale), 0);
        /* Decoders ignore a trim longer than the packet. */
        if (trim && trim <= samples)
            duration = av_rescale(samples - trim, trk->timescale, sample_rate);
        else if (!pkt->duration)
            duration = coded;

        /* An edit list with an end cuts the trim. A fixed sample size cannot
         * be shortened, and a fully discarded packet stays on the timeline. */
        *stored = fixed || !duration || mov_has_finite_edit(mov) ? FFMAX(duration, coded) : duration;
        /* Without an edit list, what is presented is the sample. */
        if (!mov->use_editlist && duration)
            duration = *stored;
        /* Blocks of different durations are indexed one by one. */
        if (blocks && *stored < coded)
            trk->audio_vbr = 1;
    }
    /* The next DTS can correct an estimated end, never an explicit discard.
     * A discarded packet does not change how the track ends. */
    if (!(pkt->flags & AV_PKT_FLAG_DISCARD))
        trk->end_trimmed = discard && *stored < coded;
    return duration;
}

static void avif_parse_color(MOVTrack *trk, const uint8_t *buf, int size)
{
    AV1RawSequenceHeader seq;

    if (ff_av1_parse_seq_header(&seq, buf, size) > 0) {
        trk->av1_color = seq.color_config;
        trk->av1_depth = ff_av1_bit_depth(&trk->av1_color);
    }
}

int ff_mov_write_packet(AVFormatContext *s, AVPacket *pkt)
{
    MOVMuxContext *mov = s->priv_data;
    AVIOContext *pb = s->pb;
    MOVTrack *trk;
    AVCodecParameters *par;
    AVProducerReferenceTime *prft;
    const AVPacketSideData *sd = NULL;
    unsigned int samples_in_chunk = 0;
    int64_t duration, sample_duration, end_pts;
    int size = pkt->size, ret = 0, offset = 0, coded_samples = 0;
    size_t prft_size;
    uint8_t *reformatted_data = NULL;

    if (pkt->stream_index < s->nb_streams)
        trk = s->streams[pkt->stream_index]->priv_data;
    else // Timecode or chapter
        trk = &mov->tracks[pkt->stream_index];
    par = trk->par;

    ret = check_pkt(s, trk, pkt, 1);
    if (ret < 0)
        return ret;

    if (mov_cts_out_of_range(mov, pkt)) {
        av_log(s, AV_LOG_WARNING, "pts/dts pair unsupported\n");
        return AVERROR_PATCHWELCOME;
    }

    /* The first frame gives the 720-line DV family. */
    if (par->codec_id == AV_CODEC_ID_DVVIDEO && par->height == 720 &&
        !trk->entry && !mov->moov_written && trk->mode == MODE_MOV &&
        s->strict_std_compliance >= FF_COMPLIANCE_NORMAL &&
        mov_is_dv_720_tag(trk->tag)) {
        const AVDVProfile *sys = av_dv_frame_profile(NULL, pkt->data, pkt->size);
        if (sys && sys->height == 720) {
            if (sys->dsf)
                trk->tag = MKTAG('d','v','h','q');
            else if (trk->tag != MKTAG('d','v','h','4'))
                trk->tag = MKTAG('d','v','h','p');
        }
    }

    int fixed_block = mov_has_audio_blocks(trk);
    if (fixed_block) {
        coded_samples = mov_prepare_audio_blocks(s, trk, pkt);
        if (coded_samples <= 0)
            return coded_samples;
        size = pkt->size;
    }
    if (trk->sample_size)
        samples_in_chunk = size / trk->sample_size;
    else
        samples_in_chunk = 1;

    if (samples_in_chunk < 1) {
        av_log(s, AV_LOG_ERROR, "fatal error, input packet contains no samples\n");
        return AVERROR_PATCHWELCOME;
    }

    if (pkt->size && pkt->side_data_elems)
        sd = av_packet_side_data_get(pkt->side_data, pkt->side_data_elems,
                                     AV_PKT_DATA_NEW_EXTRADATA);

    /* copy extradata if it exists */
    if (trk->extradata_size[0] == 0 && par->extradata_size > 0 &&
        !TAG_IS_AVCI(trk->tag) && par->codec_id != AV_CODEC_ID_EAC3 &&
        (par->codec_id != AV_CODEC_ID_DNXHD)) {
        ret = mov_set_extradata(trk, 0, par->extradata, par->extradata_size);
        if (ret < 0)
            goto err;
    }

    if ((par->codec_id == AV_CODEC_ID_DNXHD ||
         par->codec_id == AV_CODEC_ID_H264 ||
         par->codec_id == AV_CODEC_ID_HEVC ||
         par->codec_id == AV_CODEC_ID_VVC ||
         par->codec_id == AV_CODEC_ID_VP9 ||
         par->codec_id == AV_CODEC_ID_AV1 ||
         par->codec_id == AV_CODEC_ID_EVC ||
         par->codec_id == AV_CODEC_ID_LCEVC ||
         par->codec_id == AV_CODEC_ID_AC3 ||
         par->codec_id == AV_CODEC_ID_EAC3 ||
         par->codec_id == AV_CODEC_ID_TRUEHD) && !trk->extradata_size[0] &&
         !TAG_IS_AVCI(trk->tag)) {
        /* copy frame to create needed atoms */
        ret = mov_set_extradata(trk, 0, pkt->data, size);
        if (ret < 0)
            goto err;
    }

    int prev_stsd_index = trk->last_stsd_index;
    /* AVIF allows one sample description only */
    if (sd && sd->size > 0 && mov->mode != MODE_AVIF) {
        int i;
        for (i = 0; i < trk->stsd_count; i++) {
            if (trk->extradata_size[i] == sd->size && !memcmp(trk->extradata[i], sd->data, sd->size))
                break;
        }

        if (i < trk->stsd_count)
            trk->last_stsd_index = i;
        else if (trk->stsd_count <= INT_MAX - 1) {
            int new_count = trk->stsd_count + 1;
            uint8_t **extradata = av_realloc_array(trk->extradata, new_count, sizeof(*trk->extradata));
            if (!extradata)
                return AVERROR(ENOMEM);
            trk->extradata = extradata;

            int *extradata_size = av_realloc_array(trk->extradata_size, new_count, sizeof(*trk->extradata_size));
            if (!extradata_size)
                return AVERROR(ENOMEM);
            trk->extradata_size = extradata_size;

            trk->extradata[trk->stsd_count] = NULL;
            ret = mov_set_extradata(trk, trk->stsd_count, sd->data, sd->size);
            if (ret < 0)
                goto err;
            trk->last_stsd_index = trk->stsd_count;
            trk->stsd_count = new_count;
        } else
            return AVERROR(ENOMEM);
    }

    int64_t end = mov_track_end_dts(trk);
    int uses_stbl = mov_packet_uses_stbl(mov);
    int gap = par->codec_type == AVMEDIA_TYPE_AUDIO && mov_has_gap(trk, pkt->dts);

    if (gap && trk->entry && mov->flags & FF_MOV_FLAG_FRAGMENT &&
        !(mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED)) {
        /* The tfdt of a new fragment has the gap. */
        mov_set_fragment_end(mov, trk, pkt->dts, pkt->pts);
        if ((ret = mov_auto_flush_fragment(s, -1)) < 0)
            return ret;
        uses_stbl = mov_packet_uses_stbl(mov);
    }
    if (gap && uses_stbl && pkt->dts - end >= trk->end_duration) {
        /* Fixed-size samples follow each other in the media, whatever their timestamps. */
        if (!trk->audio_vbr)
            end = trk->start_dts + trk->sample_count + trk->gaps_duration;
        if (pkt->dts > end) {
            const MOVGap new_gap = { end, pkt->dts - end };

            if (!mov->use_editlist && !trk->nb_gaps)
                av_log(s, AV_LOG_WARNING, "Audio stream %d has a gap and no edit list to "
                       "write it, it is lost.\n", pkt->stream_index);
            if (!av_dynarray2_add((void **)&trk->gaps, &trk->nb_gaps, sizeof(new_gap),
                                  (const uint8_t *)&new_gap))
                return AVERROR(ENOMEM);
            trk->gaps_duration += new_gap.duration;
        }
    } else if (pkt->dts == end && trk->entry && trk->end_trimmed) {
        /* A contiguous trim ends the audio run without cutting the video GOP. */
        trk->cluster[trk->entry - 1].flags |= MOV_END_TRUN;
    }

    if (mov->flags & FF_MOV_FLAG_FRAGMENT || mov->mode == MODE_AVIF) {
        int ret;
        if (mov->moov_written || mov->flags & FF_MOV_FLAG_EMPTY_MOOV) {
            if (mov->frag_interleave && mov->fragments > 0) {
                if (trk->entry - trk->entries_flushed >= mov->frag_interleave) {
                    if ((ret = mov_flush_fragment_interleaving(s, trk)) < 0)
                        return ret;
                }
            }

            if (!trk->mdat_buf) {
                if ((ret = avio_open_dyn_buf(&trk->mdat_buf)) < 0)
                    return ret;
            }
            pb = trk->mdat_buf;
        } else {
            if (!mov->mdat_buf) {
                if ((ret = avio_open_dyn_buf(&mov->mdat_buf)) < 0)
                    return ret;
            }
            pb = mov->mdat_buf;
        }
    }

    if (par->codec_id == AV_CODEC_ID_VORBIS && (!trk->sample_count || prev_stsd_index != trk->last_stsd_index)) {
        av_vorbis_parse_free(&trk->vorbis_parse);
        trk->vorbis_parse = av_vorbis_parse_init(trk->extradata[trk->last_stsd_index],
                                                 trk->extradata_size[trk->last_stsd_index]);
    }

    if (par->codec_id == AV_CODEC_ID_AAC && pkt->size > 2 &&
        (AV_RB16(pkt->data) & 0xfff0) == 0xfff0) {
        if (!trk->st->nb_frames) {
            av_log(s, AV_LOG_ERROR, "Malformed AAC bitstream detected: "
                   "use the audio bitstream filter 'aac_adtstoasc' to fix it "
                   "('-bsf:a aac_adtstoasc' option with ffmpeg)\n");
            return -1;
        }
        av_log(s, AV_LOG_WARNING, "aac bitstream error\n");
    }
    if (par->codec_id == AV_CODEC_ID_H264 && trk->extradata_size[trk->last_stsd_index] > 0 &&
        *(uint8_t *)trk->extradata[trk->last_stsd_index] != 1 && !TAG_IS_AVCI(trk->tag)) {
        /* from x264 or from bytestream H.264 */
        /* NAL reformatting needed */
        if (trk->hint_track >= 0 && trk->hint_track < mov->nb_tracks) {
            ret = ff_nal_parse_units_buf(pkt->data, &reformatted_data,
                                             &size);
            if (ret < 0)
                return ret;
            avio_write(pb, reformatted_data, size);
        } else {
            if (trk->cenc.aes_ctr || trk->cenc.aes_cbc) {
                av_assert0(size == pkt->size);
                size = ff_mov_cenc_parse_nal_units(&trk->cenc, pb, pkt, 0);
                if (size < 0) {
                    ret = size;
                    goto err;
                }
            } else {
                size = ff_nal_parse_units(pb, pkt->data, pkt->size);
            }
        }
    } else if (par->codec_id == AV_CODEC_ID_HEVC && trk->extradata_size[trk->last_stsd_index] > 6 &&
               (AV_RB24(trk->extradata[trk->last_stsd_index]) == 1 || AV_RB32(trk->extradata[trk->last_stsd_index]) == 1)) {
        /* extradata is Annex B, assume the bitstream is too and convert it */
        int filter_ps = (trk->tag == MKTAG('h','v','c','1'));
        if (trk->hint_track >= 0 && trk->hint_track < mov->nb_tracks) {
            ret = ff_hevc_annexb2mp4_buf(pkt->data, &reformatted_data,
                                         &size, filter_ps, NULL);
            if (ret < 0)
                return ret;
            avio_write(pb, reformatted_data, size);
        } else {
            if (trk->cenc.aes_ctr || trk->cenc.aes_cbc) {
                av_assert0(size == pkt->size);
                size = ff_mov_cenc_parse_nal_units(&trk->cenc, pb, pkt, filter_ps);
                if (size < 0) {
                    ret = size;
                    goto err;
                }
            } else {
                size = ff_hevc_annexb2mp4(pb, pkt->data, pkt->size, filter_ps, NULL);
            }
        }
    } else if (par->codec_id == AV_CODEC_ID_VVC && trk->extradata_size[trk->last_stsd_index] > 6 &&
             (AV_RB24(trk->extradata[trk->last_stsd_index]) == 1 || AV_RB32(trk->extradata[trk->last_stsd_index]) == 1)) {
        /* extradata is Annex B, assume the bitstream is too and convert it */
        if (trk->hint_track >= 0 && trk->hint_track < mov->nb_tracks) {
            ret = ff_vvc_annexb2mp4_buf(pkt->data, &reformatted_data,
                                        &size, 0, NULL);
            if (ret < 0)
                return ret;
            avio_write(pb, reformatted_data, size);
        } else {
            size = ff_vvc_annexb2mp4(pb, pkt->data, pkt->size, 0, NULL);
        }
    } else if (par->codec_id == AV_CODEC_ID_LCEVC && trk->extradata_size[trk->last_stsd_index] > 0 &&
              *(uint8_t *)trk->extradata[trk->last_stsd_index] != 1) {
        /* extradata is Annex B, assume the bitstream is too and convert it */
        if (trk->hint_track >= 0 && trk->hint_track < mov->nb_tracks) {
            ret = ff_nal_parse_units_buf(pkt->data, &reformatted_data, &size);
            if (ret < 0)
                return ret;
            avio_write(pb, reformatted_data, size);
        } else {
            if (trk->cenc.aes_ctr) {
                av_assert0(size == pkt->size);
                size = ff_mov_cenc_parse_nal_units(&trk->cenc, pb, pkt, 0);
                if (size < 0) {
                    ret = size;
                    goto err;
                }
            } else {
                size = ff_nal_parse_units(pb, pkt->data, pkt->size);
            }
        }
    } else if (par->codec_id == AV_CODEC_ID_AV1 && !trk->cenc.aes_ctr && !trk->cenc.aes_cbc) {
        if (trk->mode == MODE_AVIF && trk == mov->tracks && !trk->av1_depth)
            avif_parse_color(trk, pkt->data, pkt->size);

        if (trk->hint_track >= 0 && trk->hint_track < mov->nb_tracks) {
            ret = ff_av1_filter_obus_buf(pkt->data, &reformatted_data,
                                         &size, &offset);
            if (ret < 0)
                return ret;
            avio_write(pb, reformatted_data, size);
        } else {
            size = ff_av1_filter_obus(pb, pkt->data, pkt->size);
            if (trk->mode == MODE_AVIF && !mov->avif_extent_length[pkt->stream_index]) {
                mov->avif_extent_length[pkt->stream_index] = size;
            }
        }

    } else if (par->codec_id == AV_CODEC_ID_EIA_608) {
        size = 8;

        for (int i = 0; i < pkt->size; i += 3) {
            if (pkt->data[i] == 0xFC) {
                size += 2;
            }
        }
        avio_wb32(pb, size);
        ffio_wfourcc(pb, "cdat");
        for (int i = 0; i < pkt->size; i += 3) {
            if (pkt->data[i] == 0xFC) {
                avio_w8(pb, pkt->data[i + 1]);
                avio_w8(pb, pkt->data[i + 2]);
            }
        }
    } else if (par->codec_id == AV_CODEC_ID_APV) {
        ff_isom_parse_apvc(trk->apv, pkt, s);
        avio_wb32(s->pb, pkt->size);
        size += 4;

        avio_write(s->pb, pkt->data, pkt->size);
    } else {
        if (trk->cenc.aes_ctr || trk->cenc.aes_cbc) {
            uint8_t *extradata = trk->extradata[trk->last_stsd_index];
            int extradata_size = trk->extradata_size[trk->last_stsd_index];
            if (par->codec_id == AV_CODEC_ID_H264 && extradata_size > 4) {
                int nal_size_length = (extradata[4] & 0x3) + 1;
                av_assert0(size == pkt->size);
                ret = ff_mov_cenc_write_units(&trk->cenc, nal_size_length, pb, pkt);
            } else if(par->codec_id == AV_CODEC_ID_HEVC && extradata_size > 21) {
                int nal_size_length = (extradata[21] & 0x3) + 1;
                av_assert0(size == pkt->size);
                ret = ff_mov_cenc_write_units(&trk->cenc, nal_size_length, pb, pkt);
            } else if(par->codec_id == AV_CODEC_ID_VVC) {
                ret = AVERROR_PATCHWELCOME;
            } else if(par->codec_id == AV_CODEC_ID_AV1) {
                av_assert0(size == pkt->size);
                ret = ff_mov_cenc_write_units(&trk->cenc, 0, pb, pkt);
                if (!ret)
                    goto end;
            } else if(par->codec_id == AV_CODEC_ID_VP9) {
                av_assert0(size == pkt->size);
                ret = ff_mov_cenc_write_units(&trk->cenc, 0, pb, pkt);
            } else {
                ret = ff_mov_cenc_write_packet(&trk->cenc, pb, pkt->data, size);
            }

            if (ret < 0)
                goto err;
            if (ret > 0) {
                size = ret;
                ret = 0;
            }
        } else {
            avio_write(pb, pkt->data, size);
        }
    }

    if (trk->entry >= trk->cluster_capacity) {
        unsigned new_capacity = trk->entry + MOV_INDEX_CLUSTER_SIZE;
        void *cluster = av_realloc_array(trk->cluster, new_capacity, sizeof(*trk->cluster));
        if (!cluster) {
            ret = AVERROR(ENOMEM);
            goto err;
        }
        trk->cluster          = cluster;
        trk->cluster_capacity = new_capacity;
    }

    trk->cluster[trk->entry].pos              = avio_tell(pb) - size;
    trk->cluster[trk->entry].stsd_index       = trk->last_stsd_index;
    trk->cluster[trk->entry].size             = size;
    trk->cluster[trk->entry].entries          = samples_in_chunk;
    trk->cluster[trk->entry].dts              = pkt->dts;
    trk->cluster[trk->entry].pts              = pkt->pts;
    if (!trk->squash_fragment_samples_to_one &&
        !trk->entry && trk->start_dts != AV_NOPTS_VALUE) {
        trk->frag_gap = !trk->frag_discont && mov_has_gap(trk, pkt->dts);
        if (!trk->frag_discont && !trk->frag_gap) {
            /* First packet of a new fragment. We already wrote the duration
             * of the last packet of the previous fragment based on track_duration,
             * which might not exactly match our dts. Therefore adjust the dts
             * of this packet to be what the previous packets duration implies. */
            trk->cluster[trk->entry].dts = mov_track_end_dts(trk);
            /* We also may have written the pts and the corresponding duration
             * in sidx/tfrf/tfxd tags; make sure the sidx pts and duration match up with
             * the next fragment. This means the cts of the first sample must
             * be the same in all fragments, unless end_pts was updated by
             * the packet causing the fragment to be written. */
            if (mov_frag_needs_pts_continuity(mov))
                pkt->pts = pkt->dts + trk->end_pts - trk->cluster[trk->entry].dts;
        } else if (trk->frag_discont) {
            /* New fragment, but discontinuous from previous fragments.
             * Pretend the duration sum of the earlier fragments is
             * pkt->dts - trk->start_dts. */
            trk->end_pts = trk->elst_end_pts = AV_NOPTS_VALUE;
            trk->frag_discont = 0;
        }
    }

    mov_set_track_start(s, trk, pkt);

    duration = pkt->duration;
    /* Use the last known duration if the packet has none. */
    if (!duration && par->codec_type != AVMEDIA_TYPE_SUBTITLE)
        duration = trk->entry ? pkt->dts - trk->cluster[trk->entry - 1].dts : trk->last_duration;
    sample_duration = duration;
    trk->end_duration = pkt->duration;
    if (par->codec_type == AVMEDIA_TYPE_AUDIO && par->sample_rate > 0)
        duration = mov_audio_durations(mov, trk, pkt, &sample_duration);
    trk->track_duration = pkt->dts - trk->start_dts + sample_duration;
    trk->last_sample_is_subtitle_end = 0;

    if (pkt->pts == AV_NOPTS_VALUE) {
        av_log(s, AV_LOG_WARNING, "pts has no value\n");
        pkt->pts = pkt->dts;
    }
    if (pkt->dts != pkt->pts)
        trk->flags |= MOV_TRACK_CTTS;
    trk->cluster[trk->entry].cts   = pkt->pts - pkt->dts;
    trk->cluster[trk->entry].flags = 0;
    if (trk->start_cts == AV_NOPTS_VALUE || (pkt->dts <= 0 && trk->start_cts > pkt->pts - pkt->dts))
        trk->start_cts = pkt->pts - pkt->dts;
    if (par->codec_type == AVMEDIA_TYPE_VIDEO)
        trk->start_pts = FFMIN(trk->start_pts, pkt->pts);
    end_pts = trk->cluster[trk->entry].dts + mov_sample_cts(mov, &trk->cluster[trk->entry]);
    if (trk->end_pts == AV_NOPTS_VALUE)
        trk->elst_end_pts = end_pts;
    end_pts += duration;
    trk->end_pts = FFMAX(trk->end_pts, end_pts);
    if (!(pkt->flags & AV_PKT_FLAG_DISCARD))
        trk->elst_end_pts = FFMAX(trk->elst_end_pts, end_pts);
    mov_update_edit(mov, trk);

    if (par->codec_id == AV_CODEC_ID_VC1) {
        mov_parse_vc1_frame(pkt, trk);
    } else if (par->codec_id == AV_CODEC_ID_TRUEHD) {
        mov_parse_truehd_frame(pkt, trk);
    } else if (pkt->flags & AV_PKT_FLAG_KEY) {
        if (mov->mode == MODE_MOV && par->codec_id == AV_CODEC_ID_MPEG2VIDEO &&
            trk->entry > 0) { // force sync sample for the first key frame
            mov_parse_mpeg2_frame(pkt, &trk->cluster[trk->entry].flags);
            if (trk->cluster[trk->entry].flags & MOV_PARTIAL_SYNC_SAMPLE)
                trk->flags |= MOV_TRACK_STPS;
        } else {
            trk->cluster[trk->entry].flags = MOV_SYNC_SAMPLE;
        }
        if (trk->cluster[trk->entry].flags & MOV_SYNC_SAMPLE)
            trk->has_keyframes++;
    }
    if (pkt->flags & AV_PKT_FLAG_DISPOSABLE) {
        trk->cluster[trk->entry].flags |= MOV_DISPOSABLE_SAMPLE;
        trk->has_disposable++;
    }

    prft = (AVProducerReferenceTime *)av_packet_get_side_data(pkt, AV_PKT_DATA_PRFT, &prft_size);
    if (prft && prft_size == sizeof(AVProducerReferenceTime))
        memcpy(&trk->cluster[trk->entry].prft, prft, prft_size);
    else
        memset(&trk->cluster[trk->entry].prft, 0, sizeof(AVProducerReferenceTime));

    trk->entry++;
    trk->sample_count += samples_in_chunk;
    mov->mdat_size    += size;

    if (trk->hint_track >= 0 && trk->hint_track < mov->nb_tracks)
        ff_mov_add_hinted_packet(s, pkt, trk->hint_track,
                                 fixed_block ? 0 : trk->entry,
                                 reformatted_data ? reformatted_data + offset
                                                  : NULL, size);

end:
err:

    if (pkt->data != reformatted_data)
        av_free(reformatted_data);
    return ret;
}

static int mov_write_single_packet(AVFormatContext *s, AVPacket *pkt)
{
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *trk = s->streams[pkt->stream_index]->priv_data;
    AVCodecParameters *par = trk->par;
    int64_t frag_duration = 0;
    int size = pkt->size;

    if (mov_has_audio_blocks(trk) && trk->start_dts != AV_NOPTS_VALUE &&
        !trk->frag_discont && !(mov->flags & FF_MOV_FLAG_FRAG_DISCONT) && !trk->end_trimmed)
        pkt->pts = pkt->dts = mov_audio_blocks_end(trk);

    int ret = check_pkt(s, trk, pkt, 0);
    if (ret < 0)
        return ret;

    if (mov->flags & FF_MOV_FLAG_FRAG_DISCONT) {
        for (int i = 0; i < mov->nb_streams; i++)
            mov->tracks[i].frag_discont = 1;
        mov->flags &= ~FF_MOV_FLAG_FRAG_DISCONT;
    }

    if (mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS) {
        if (trk->dts_shift == AV_NOPTS_VALUE)
            trk->dts_shift = pkt->pts - pkt->dts;
        pkt->dts += trk->dts_shift;
    }

    if (mov_has_ms_audio_tag(trk) || trk->tag == MKTAG('w','m','a',' ') ||
            trk->par->codec_id == AV_CODEC_ID_MP4ALS ||
            trk->par->codec_id == AV_CODEC_ID_AAC ||
            trk->par->codec_id == AV_CODEC_ID_AV1 ||
            trk->par->codec_id == AV_CODEC_ID_FLAC) {
        size_t side_size;
        uint8_t *side = av_packet_get_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA, &side_size);
        /* Overwrite extradata only on flush packets, when no extradata was available during init
         * or on the first AVIF packet, as AVIF allows one sample description only */
        if (side_size > 0 && (!pkt->size || !trk->extradata_size[trk->last_stsd_index] ||
                              (mov->mode == MODE_AVIF && !trk->entry))) {
            ret = mov_set_extradata(trk, trk->last_stsd_index, side, side_size);
            if (ret < 0)
                return ret;
        }
    }

    if (!pkt->size) {
        if (trk->start_dts == AV_NOPTS_VALUE && trk->frag_discont) {
            trk->start_dts = pkt->dts;
            trk->start_dts_explicit = 1;
            if (pkt->pts != AV_NOPTS_VALUE) {
                /* The caller supplied the shift for the original timeline.
                 * Keep it even if a delayed header will write an edit. */
                trk->dts_shift_final = 1;
                trk->start_cts = pkt->pts - pkt->dts;
            } else {
                trk->start_cts = 0;
            }
        }

        return 0;             /* Discard 0 sized packets */
    }
    if (mov->writing_trailer)
        return ff_mov_write_packet(s, pkt);

    if (trk->entry && pkt->stream_index < mov->nb_streams)
        frag_duration = av_rescale_q(pkt->dts - trk->cluster[0].dts,
                s->streams[pkt->stream_index]->time_base,
                AV_TIME_BASE_Q);
    if ((mov->max_fragment_duration &&
                frag_duration >= mov->max_fragment_duration) ||
            (mov->max_fragment_size && mov->mdat_size + size >= mov->max_fragment_size) ||
            (mov->flags & FF_MOV_FLAG_FRAG_KEYFRAME &&
             par->codec_type == AVMEDIA_TYPE_VIDEO &&
             trk->entry && pkt->flags & AV_PKT_FLAG_KEY) ||
            (mov->flags & FF_MOV_FLAG_FRAG_EVERY_FRAME)) {
        if (frag_duration >= mov->min_fragment_duration) {
            int64_t dts_shift = trk->dts_shift;
            if (trk->entry && !trk->end_trimmed &&
                !(trk->frag_discont && mov_has_audio_blocks(trk))) {
                // Set the duration of this track to line up with the next
                // sample in this track. This avoids relying on AVPacket
                // duration, but only helps for this particular track, not
                // for the other ones that are flushed at the same time.
                //
                // If we have trk->entry == 0, no fragment will be written
                // for this track, and we can't adjust the track end here.
                mov_set_fragment_end(mov, trk, pkt->dts, pkt->pts);
            }
            if ((ret = mov_auto_flush_fragment(s, 0)) < 0)
                return ret;
            /* The flush may have lowered the shift for leading pictures. */
            if (dts_shift != AV_NOPTS_VALUE)
                pkt->dts += trk->dts_shift - dts_shift;
        }
    }

    return ff_mov_write_packet(s, pkt);
}

static int mov_write_subtitle_end_packet(AVFormatContext *s,
                                         int stream_index,
                                         int64_t dts) {
    MOVMuxContext *mov = s->priv_data;
    AVPacket *end = mov->pkt;
    uint8_t data[2] = {0};
    int ret;

    end->size = sizeof(data);
    end->data = data;
    end->pts = dts;
    end->dts = dts;
    end->duration = 0;
    end->stream_index = stream_index;

    ret = mov_write_single_packet(s, end);
    av_packet_unref(end);

    return ret;
}

#if CONFIG_IAMFENC
static int mov_build_iamf_packet(AVFormatContext *s, MOVTrack *trk, AVPacket *pkt)
{
    uint8_t *data;
    int ret;

    if (pkt->stream_index == trk->first_iamf_idx) {
        ret = ff_iamf_write_parameter_blocks(trk->iamf, trk->iamf_buf, pkt, s);
        if (ret < 0)
            return ret;
    }

    ret = ff_iamf_write_audio_frame(trk->iamf, trk->iamf_buf,
                                    s->streams[pkt->stream_index]->id, pkt);
    if (ret < 0)
        return ret;

    if (pkt->stream_index != trk->last_iamf_idx)
        return AVERROR(EAGAIN);

    ret = avio_close_dyn_buf(trk->iamf_buf, &data);
    trk->iamf_buf = NULL;
    if (!ret) {
        if (pkt->size) {
            // Either all or none of the packets for a single
            // IA Sample may be empty.
            av_log(s, AV_LOG_ERROR, "Unexpected packet from "
                                     "stream #%d\n", pkt->stream_index);
            ret = AVERROR_INVALIDDATA;
        }
        av_free(data);
        return ret;
    }

    av_buffer_unref(&pkt->buf);
    pkt->buf = av_buffer_create(data, ret, NULL, NULL, 0);
    if (!pkt->buf) {
        av_free(data);
        return AVERROR(ENOMEM);
    }
    pkt->data = data;
    pkt->size = ret;
    pkt->stream_index = trk->first_iamf_idx;

    return avio_open_dyn_buf(&trk->iamf_buf);
}
#endif

static int mov_write_emsg_tag(AVIOContext *pb, AVStream *st, AVPacket *pkt)
{
    int64_t pos = avio_tell(pb);
    const char *scheme_id_uri = "https://aomedia.org/emsg/ID3";
    const char *value = "";

    av_assert0(st->time_base.num == 1);

    avio_write_marker(pb,
                      av_rescale_q(pkt->pts, st->time_base, AV_TIME_BASE_Q),
                      AVIO_DATA_MARKER_BOUNDARY_POINT);

    avio_wb32(pb, 0); /* size */
    ffio_wfourcc(pb, "emsg");
    avio_w8(pb, 1); /* version */
    avio_wb24(pb, 0);
    avio_wb32(pb, st->time_base.den); /* timescale */
    avio_wb64(pb, pkt->pts); /* presentation_time */
    avio_wb32(pb, 0xFFFFFFFFU); /* event_duration */
    avio_wb32(pb, 0); /* id */
    /* null terminated UTF8 strings */
    avio_write(pb, scheme_id_uri, strlen(scheme_id_uri) + 1);
    avio_write(pb, value, strlen(value) + 1);
    avio_write(pb, pkt->data, pkt->size);

    return update_size(pb, pos);
}

static int mov_write_packet(AVFormatContext *s, AVPacket *pkt)
{
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *trk;

    if (mov->flush_error)
        return mov->flush_error;

    if (!pkt) {
        int ret = mov_flush_fragment(s, 1);

        if (ret < 0)
            return ret;
        return !(mov->flags & FF_MOV_FLAG_FRAGMENT && mov->mdat_size);
    }

    if (s->streams[pkt->stream_index]->codecpar->codec_id == AV_CODEC_ID_TIMED_ID3) {
        mov_write_emsg_tag(s->pb, s->streams[pkt->stream_index], pkt);
        return 0;
    }

    trk = s->streams[pkt->stream_index]->priv_data;

    /* Reject unsupported AMR blocks before the packet can change a fragment. */
    if (pkt->size && (trk->par->codec_id == AV_CODEC_ID_AMR_NB ||
                      trk->par->codec_id == AV_CODEC_ID_AMR_WB)) {
        int ret = ff_amr_check_frame_block(trk->par->codec_id, pkt->data, pkt->size, 1);
        if (ret < 0) {
            av_log(s, AV_LOG_ERROR, "Invalid or unsupported AMR packet\n");
            return ret;
        }
    }

#if CONFIG_IAMFENC
    if (trk->iamf) {
        int ret = mov_build_iamf_packet(s, trk, pkt);
        if (ret < 0) {
            if (ret == AVERROR(EAGAIN))
                return 0;
            av_log(s, AV_LOG_ERROR, "Error assembling an IAMF packet "
                                    "for stream #%d\n", trk->st->index);
            return ret;
        }
    }
#endif

    if (is_cover_image(trk->st)) {
        int ret;

        if (trk->st->nb_frames >= 1) {
            if (trk->st->nb_frames == 1)
                av_log(s, AV_LOG_WARNING, "Got more than one picture in stream %d,"
                       " ignoring.\n", pkt->stream_index);
            return 0;
        }

        if ((ret = av_packet_ref(trk->cover_image, pkt)) < 0)
            return ret;

        return 0;
    } else {
        int i;

        if (!pkt->size)
            return mov_write_single_packet(s, pkt); /* Passthrough. */

        /*
         * Subtitles require special handling.
         *
         * 1) For full compliance, every track must have a sample at
         * dts == 0, which is rarely true for subtitles. So, as soon
         * as we see any packet with dts > 0, write an empty subtitle
         * at dts == 0 for any subtitle track with no samples in it.
         *
         * 2) For each subtitle track, check if the current packet's
         * dts is past the duration of the last subtitle sample. If
         * so, we now need to write an end sample for that subtitle.
         *
         * This must be done conditionally to allow for subtitles that
         * immediately replace each other, in which case an end sample
         * is not needed, and is, in fact, actively harmful.
         *
         * 3) See mov_write_trailer for how the final end sample is
         * handled.
         *
         * 4) Split long empty intervals before check_pkt's signed duration
         * limit when the next packet belongs to this subtitle track. Adding
         * intermediate samples for another track can alter fragment timing.
         */
        for (i = 0; i < mov->nb_tracks; i++) {
            MOVTrack *trk = &mov->tracks[i];
            int64_t dts, end;
            int ret, end_written = 0;

            if (trk->par->codec_id != AV_CODEC_ID_MOV_TEXT ||
                pkt->dts == AV_NOPTS_VALUE)
                continue;

            dts = av_rescale_q(pkt->dts, s->streams[pkt->stream_index]->time_base,
                               (AVRational){1, trk->timescale});
            if (trk->dts_shift != AV_NOPTS_VALUE)
                dts = av_sat_add64(dts, trk->dts_shift);
            end = trk->start_dts != AV_NOPTS_VALUE
                ? av_sat_add64(trk->start_dts, trk->track_duration) : 0;
            while (end < dts) {
                int64_t previous_end = end;
                int splitting = 0;

                if (!end_written &&
                    (trk->entry == 0 || !trk->last_sample_is_subtitle_end)) {
                    if (trk->start_dts != AV_NOPTS_VALUE)
                        end = av_sat_add64(trk->start_dts, trk->track_duration);
                } else if (pkt->stream_index == trk->st->index &&
                           av_sat_sub64(dts, end) >= INT_MAX) {
                    end += INT_MAX - 1;
                    splitting = 1;
                } else {
                    break;
                }

                ret = mov_write_subtitle_end_packet(s, i,
                    trk->dts_shift != AV_NOPTS_VALUE ? av_sat_sub64(end, trk->dts_shift) : end);
                if (ret < 0) return ret;
                trk->last_sample_is_subtitle_end = 1;
                end_written = 1;
                if (trk->start_dts != AV_NOPTS_VALUE)
                    end = av_sat_add64(trk->start_dts, trk->track_duration);
                if (splitting && end <= previous_end) {
                    av_log(s, AV_LOG_ERROR,
                           "Subtitle gap splitting did not advance DTS in stream %d\n",
                           trk->st->index);
                    return AVERROR_INVALIDDATA;
                }
            }
        }

        if (trk->squash_fragment_samples_to_one) {
            /*
             * If the track has to have its samples squashed into one sample,
             * we just take it into the track's queue.
             * This will then be utilized as the samples get written in either
             * mov_flush_fragment or when the mux is finalized in
             * mov_write_trailer.
             */
            int ret = AVERROR_BUG;

            if (pkt->pts == AV_NOPTS_VALUE) {
                av_log(s, AV_LOG_ERROR,
                       "Packets without a valid presentation timestamp are "
                       "not supported with packet squashing!\n");
                return AVERROR(EINVAL);
            }

            /* The following will reset pkt and is only allowed to be used
             * because we return immediately. afterwards. */
            if ((ret = ff_packet_list_put(&trk->squashed_packet_queue,
                                              pkt, NULL, 0)) < 0) {
                return ret;
            }

            return 0;
        }


        if (trk->mode == MODE_MOV && trk->par->codec_type == AVMEDIA_TYPE_VIDEO) {
            AVPacket *opkt = pkt;
            int reshuffle_ret, ret;
            if (trk->is_unaligned_qt_rgb) {
                int64_t bpc = trk->par->bits_per_coded_sample != 15 ? trk->par->bits_per_coded_sample : 16;
                int expected_stride = ((trk->par->width * bpc + 15) >> 4)*2;
                reshuffle_ret = ff_reshuffle_raw_rgb(s, &pkt, trk->par, expected_stride);
                if (reshuffle_ret < 0)
                    return reshuffle_ret;
            } else
                reshuffle_ret = 0;
            if (trk->par->format == AV_PIX_FMT_PAL8 && !trk->pal_done) {
                ret = ff_get_packet_palette(s, opkt, reshuffle_ret, trk->palette);
                if (ret < 0)
                    goto fail;
                if (ret)
                    trk->pal_done++;
            } else if (trk->par->codec_id == AV_CODEC_ID_RAWVIDEO &&
                       (trk->par->format == AV_PIX_FMT_GRAY8 ||
                       trk->par->format == AV_PIX_FMT_MONOBLACK)) {
                ret = av_packet_make_writable(pkt);
                if (ret < 0)
                    goto fail;
                for (i = 0; i < pkt->size; i++)
                    pkt->data[i] = ~pkt->data[i];
            }
            if (reshuffle_ret) {
                ret = mov_write_single_packet(s, pkt);
fail:
                if (reshuffle_ret)
                    av_packet_free(&pkt);
                return ret;
            }
        }

        return mov_write_single_packet(s, pkt);
    }
}

// QuickTime chapters involve an additional text track with the chapter names
// as samples, and a tref pointing from the other tracks to the chapter one.
static int mov_create_chapter_track(AVFormatContext *s, int tracknum)
{
    static const uint8_t stub_header[] = {
        // TextSampleEntry
        0x00, 0x00, 0x00, 0x01, // displayFlags
        0x00, 0x00,             // horizontal + vertical justification
        0x00, 0x00, 0x00, 0x00, // bgColourRed/Green/Blue/Alpha
        // BoxRecord
        0x00, 0x00, 0x00, 0x00, // defTextBoxTop/Left
        0x00, 0x00, 0x00, 0x00, // defTextBoxBottom/Right
        // StyleRecord
        0x00, 0x00, 0x00, 0x00, // startChar + endChar
        0x00, 0x01,             // fontID
        0x00, 0x00,             // fontStyleFlags + fontSize
        0x00, 0x00, 0x00, 0x00, // fgColourRed/Green/Blue/Alpha
        // FontTableBox
        0x00, 0x00, 0x00, 0x0D, // box size
        'f', 't', 'a', 'b',     // box atom name
        0x00, 0x01,             // entry count
        // FontRecord
        0x00, 0x01,             // font ID
        0x00,                   // font name length
    };
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *track = &mov->tracks[tracknum];
    AVPacket *pkt = mov->pkt;
    int i, len;
    int ret;

    track->mode = mov->mode;
    track->tag = MKTAG('t','e','x','t');
    track->language = MOV_LANG_UND;
    /* A large movie timescale can overflow the chapter sample durations. */
    track->timescale = FFMIN(mov->movie_timescale, MOV_TIMESCALE);
    track->par = avcodec_parameters_alloc();
    if (!track->par)
        return AVERROR(ENOMEM);
    track->par->codec_type = AVMEDIA_TYPE_SUBTITLE;
    ret = ff_alloc_extradata(track->par, sizeof(stub_header));
    if (ret < 0)
        return ret;
    memcpy(track->par->extradata, stub_header, sizeof(stub_header));

    if (track->extradata == NULL) {
        track->stsd_count     = 1;
        track->extradata      = av_calloc(1, sizeof(*track->extradata));
        track->extradata_size = av_calloc(1, sizeof(*track->extradata_size));
        if (!track->extradata || !track->extradata_size)
            return AVERROR(ENOMEM);
    }

    track->extradata[0] = av_memdup(stub_header, sizeof(stub_header));
    if (!track->extradata[0])
        return AVERROR(ENOMEM);
    track->extradata_size[0] = sizeof(stub_header);

    pkt->stream_index = tracknum;
    pkt->flags = AV_PKT_FLAG_KEY;

    for (i = 0; i < s->nb_chapters; i++) {
        AVChapter *c = s->chapters[i];
        AVDictionaryEntry *t;

        if ((t = av_dict_get(c->metadata, "title", NULL, 0))) {
            static const char encd[12] = {
                0x00, 0x00, 0x00, 0x0C,
                'e',  'n',  'c',  'd',
                0x00, 0x00, 0x01, 0x00 };
            AVRational tb = { 1, track->timescale };
            int64_t start, end;

            /* Nero can carry chapters without a known end. */
            if (c->end == AV_NOPTS_VALUE)
                continue;
            start = av_rescale_q(c->start, c->time_base, tb);
            end   = av_rescale_q(c->end, c->time_base, tb);
            if (start == INT64_MIN || end == INT64_MIN) {
                av_packet_unref(pkt);
                av_log(s, AV_LOG_ERROR, "Chapter endpoint is out of range\n");
                return AVERROR(EINVAL);
            }
            pkt->pts = pkt->dts = start;
            pkt->duration = av_sat_sub64(end, start);

            len      = strlen(t->value);
            pkt->size = len + 2 + 12;
            pkt->data = av_malloc(pkt->size);
            if (!pkt->data) {
                av_packet_unref(pkt);
                return AVERROR(ENOMEM);
            }
            AV_WB16(pkt->data, len);
            memcpy(pkt->data + 2, t->value, len);
            memcpy(pkt->data + len + 2, encd, sizeof(encd));
            ret = ff_mov_write_packet(s, pkt);
            av_freep(&pkt->data);
            /* check_pkt() moves an excessive forward gap to the previous DTS + 1. */
            if (ret >= 0 && pkt->dts < start) {
                av_packet_unref(pkt);
                av_log(s, AV_LOG_ERROR, "Chapter start is out of range\n");
                return AVERROR(EINVAL);
            }
        }
    }

    av_packet_unref(mov->pkt);

    /* A lone sample at DTS zero includes the chapter's initial offset. */
    if (track->entry == 1 && track->track_duration > INT_MAX) {
        av_log(s, AV_LOG_ERROR, "Chapter sample duration is too large\n");
        return AVERROR(EINVAL);
    }

    if (track->entry && (mov->flags & FF_MOV_FLAG_EMPTY_MOOV) &&
        ((mov->flags & FF_MOV_FLAG_GLOBAL_SIDX && !(mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED)) ||
         mov_has_local_sidx(mov))) {
        /* All chapter samples are in the first fragment. Account for the
         * index's clipping at PTS zero. */
        int64_t end = track->end_pts;
        int64_t start = FFMAX(track->cluster[0].dts, 0);

        if (end > start && (uint64_t)end - start > UINT32_MAX) {
            av_log(s, AV_LOG_ERROR, "Chapter segment index duration is too large\n");
            return AVERROR(EINVAL);
        }
    }

    return 0;
}


static int mov_check_timecode_track(AVFormatContext *s, AVTimecode *tc, AVStream *src_st, const char *tcstr)
{
    int ret;

    /* compute the frame number */
    ret = av_timecode_init_from_string(tc, src_st->avg_frame_rate, tcstr, s);
    return ret;
}

static int mov_create_timecode_track(AVFormatContext *s, int index, int src_index, AVTimecode tc)
{
    MOVMuxContext *mov  = s->priv_data;
    MOVTrack *track     = &mov->tracks[index];
    AVStream *src_st    = mov->tracks[src_index].st;
    uint8_t data[4];
    AVPacket *pkt = mov->pkt;
    AVRational rate = src_st->avg_frame_rate;
    int ret;

    /* tmcd track based on video stream */
    track->mode      = mov->mode;
    track->tag       = MKTAG('t','m','c','d');
    track->language  = MOV_LANG_UND;
    track->src_track = av_malloc(sizeof(*track->src_track));
    if (!track->src_track)
        return AVERROR(ENOMEM);
    *track->src_track = src_index;
    track->nb_src_track = 1;
    if (tc.flags & AV_TIMECODE_FLAG_DROPFRAME)
        track->timescale = tc.fps * 1000;
    else if (tc.rate.den == 1001)
        track->timescale = tc.rate.num;
    else
        track->timescale = tc.fps;
    if (tc.flags & AV_TIMECODE_FLAG_DROPFRAME)
        track->timecode_flags |= MOV_TIMECODE_FLAG_DROPFRAME;

    /* set st to src_st for metadata access*/
    track->st = src_st;

    /* encode context: tmcd data stream */
    track->par = avcodec_parameters_alloc();
    if (!track->par)
        return AVERROR(ENOMEM);
    track->par->codec_type = AVMEDIA_TYPE_DATA;
    track->par->codec_tag  = track->tag;
    track->st->avg_frame_rate = rate;

    /* the tmcd track just contains one packet with the frame number */
    pkt->data = data;
    pkt->stream_index = index;
    pkt->flags = AV_PKT_FLAG_KEY;
    pkt->pts = pkt->dts = av_rescale_q(tc.start, av_inv_q(rate), (AVRational){ 1, track->timescale });
    pkt->size = 4;
    AV_WB32(pkt->data, tc.start);
    ret = ff_mov_write_packet(s, pkt);
    av_packet_unref(pkt);
    return ret;
}

/*
 * st->disposition controls the "enabled" flag in the tkhd tag.
 * QuickTime will not play a track if it is not enabled.  So make sure
 * that one track of each type (audio, video, subtitle) is enabled.
 *
 * Subtitles are special.  For audio and video, setting "enabled" also
 * makes the track "default" (i.e. it is rendered when played). For
 * subtitles, an "enabled" subtitle is not rendered by default, but
 * if no subtitle is enabled, the subtitle menu in QuickTime will be
 * empty!
 */
static void enable_tracks(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    int i;
    int enabled[AVMEDIA_TYPE_NB];
    int first[AVMEDIA_TYPE_NB];

    for (i = 0; i < AVMEDIA_TYPE_NB; i++) {
        enabled[i] = 0;
        first[i] = -1;
    }

    for (i = 0; i < mov->nb_streams; i++) {
        AVStream *st = mov->tracks[i].st;

        if (st->codecpar->codec_type <= AVMEDIA_TYPE_UNKNOWN ||
            st->codecpar->codec_type >= AVMEDIA_TYPE_NB ||
            is_cover_image(st))
            continue;

        if (first[st->codecpar->codec_type] < 0)
            first[st->codecpar->codec_type] = i;
        if (st->disposition & AV_DISPOSITION_DEFAULT) {
            mov->tracks[i].flags |= MOV_TRACK_ENABLED;
            enabled[st->codecpar->codec_type]++;
        }
    }

    for (i = 0; i < AVMEDIA_TYPE_NB; i++) {
        switch (i) {
        case AVMEDIA_TYPE_VIDEO:
        case AVMEDIA_TYPE_AUDIO:
        case AVMEDIA_TYPE_SUBTITLE:
            if (enabled[i] > 1)
                mov->per_stream_grouping = 1;
            if (!enabled[i] && first[i] >= 0)
                mov->tracks[first[i]].flags |= MOV_TRACK_ENABLED;
            break;
        }
    }
}

static void mov_free(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;

    for (int i = 0; i < s->nb_streams; i++)
        s->streams[i]->priv_data = NULL;

    if (!mov->tracks)
        return;

    if (mov->chapter_track) {
        avcodec_parameters_free(&mov->tracks[mov->chapter_track].par);
    }

    for (int i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *const track = &mov->tracks[i];

        if (track->tag == MKTAG('r','t','p',' '))
            ff_mov_close_hinting(track);
        else if (track->tag == MKTAG('t','m','c','d') && mov->nb_meta_tmcd)
            av_freep(&track->par);
        av_freep(&track->cluster);
        av_freep(&track->cluster_written);
        av_freep(&track->gaps);
        av_freep(&track->frag_info);
        av_packet_free(&track->cover_image);

        for (int j = 0; track->extradata && j < track->stsd_count; j++)
            av_freep(&track->extradata[j]);
        av_freep(&track->extradata);
        av_freep(&track->extradata_size);
        av_vorbis_parse_free(&track->vorbis_parse);

        for (int i = 0; i < track->nb_tref_tags; i++)
            av_freep(&track->tref_tags[i].id);
        av_freep(&track->tref_tags);
        av_freep(&track->src_track);

        ff_mov_cenc_free(&track->cenc);
        ffio_free_dyn_buf(&track->mdat_buf);

#if CONFIG_IAMFENC
        ffio_free_dyn_buf(&track->iamf_buf);
        if (track->iamf)
            ff_iamf_uninit_context(track->iamf);
        av_freep(&track->iamf);
#endif
        ff_isom_close_apvc(&track->apv);

        ff_packet_list_free(&track->squashed_packet_queue);
    }

    av_freep(&mov->tracks);
    ffio_free_dyn_buf(&mov->mdat_buf);
}

static uint32_t rgb_to_yuv(uint32_t rgb)
{
    uint8_t r, g, b;
    int y, cb, cr;

    r = (rgb >> 16) & 0xFF;
    g = (rgb >>  8) & 0xFF;
    b = (rgb      ) & 0xFF;

    y  = av_clip_uint8(( 16000 +  257 * r + 504 * g +  98 * b)/1000);
    cb = av_clip_uint8((128000 -  148 * r - 291 * g + 439 * b)/1000);
    cr = av_clip_uint8((128000 +  439 * r - 368 * g -  71 * b)/1000);

    return (y << 16) | (cr << 8) | cb;
}

static int mov_create_dvd_sub_decoder_specific_info(MOVTrack *track,
                                                    AVStream *st)
{
    int i, width = 720, height = 480;
    int have_palette = 0, have_size = 0;
    uint32_t palette[16];
    char *cur = st->codecpar->extradata;

    while (cur && *cur) {
        if (strncmp("palette:", cur, 8) == 0) {
            int i, count;
            uint32_t tmp[16];
            count = sscanf(cur + 8,
                "%06"PRIx32", %06"PRIx32", %06"PRIx32", %06"PRIx32", "
                "%06"PRIx32", %06"PRIx32", %06"PRIx32", %06"PRIx32", "
                "%06"PRIx32", %06"PRIx32", %06"PRIx32", %06"PRIx32", "
                "%06"PRIx32", %06"PRIx32", %06"PRIx32", %06"PRIx32"",
                &tmp[ 0], &tmp[ 1], &tmp[ 2], &tmp[ 3],
                &tmp[ 4], &tmp[ 5], &tmp[ 6], &tmp[ 7],
                &tmp[ 8], &tmp[ 9], &tmp[10], &tmp[11],
                &tmp[12], &tmp[13], &tmp[14], &tmp[15]);

            if (count == 16) {
                for (i = 0; i < count; i++) {
                    palette[i] = rgb_to_yuv(tmp[i]);
                }
                have_palette = 1;
            }
        } else if (!strncmp("size:", cur, 5)) {
            sscanf(cur + 5, "%dx%d", &width, &height);
            have_size = 1;
        }
        if (have_palette && have_size)
            break;
        cur += strcspn(cur, "\n\r");
        cur += strspn(cur, "\n\r");
    }
    if (have_palette) {
        track->extradata[track->last_stsd_index] = av_malloc(16*4 + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!track->extradata[track->last_stsd_index])
            return AVERROR(ENOMEM);
        for (i = 0; i < 16; i++) {
            AV_WB32(track->extradata[track->last_stsd_index] + i * 4, palette[i]);
        }
        memset(track->extradata[track->last_stsd_index] + 16*4, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        track->extradata_size[track->last_stsd_index] = 16 * 4;
    }
    st->codecpar->width = width;
    st->codecpar->height = track->height = height;

    return 0;
}

#if CONFIG_IAMFENC
static int mov_init_iamf_track(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *track;
    IAMFContext *iamf;
    int first_iamf_idx = INT_MAX, last_iamf_idx = 0;
    int nb_audio_elements = 0, nb_mix_presentations = 0;
    int ret;

    for (int i = 0; i < s->nb_stream_groups; i++) {
        const AVStreamGroup *stg = s->stream_groups[i];

        if (stg->type == AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT)
            nb_audio_elements++;
        if (stg->type == AV_STREAM_GROUP_PARAMS_IAMF_MIX_PRESENTATION)
            nb_mix_presentations++;
    }

    if (!nb_audio_elements && !nb_mix_presentations)
        return 0;

    if (nb_audio_elements < 1 || nb_audio_elements > 2 || nb_mix_presentations < 1) {
        av_log(s, AV_LOG_ERROR, "There must be >= 1 and <= 2 IAMF_AUDIO_ELEMENT and at least "
                                "one IAMF_MIX_PRESENTATION stream groups to write a IMAF track\n");
        return AVERROR(EINVAL);
    }

    iamf = av_mallocz(sizeof(*iamf));
    if (!iamf)
        return AVERROR(ENOMEM);


    for (int i = 0; i < s->nb_stream_groups; i++) {
        const AVStreamGroup *stg = s->stream_groups[i];
        switch(stg->type) {
        case AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT:
            for (int j = 0; j < stg->nb_entries; j++) {
                first_iamf_idx = FFMIN(stg->entries[j]->stream->index, first_iamf_idx);
                last_iamf_idx  = FFMAX(stg->entries[j]->stream->index, last_iamf_idx);
            }

            ret = ff_iamf_add_audio_element(iamf, stg, s);
            break;
        case AV_STREAM_GROUP_PARAMS_IAMF_MIX_PRESENTATION:
            ret = ff_iamf_add_mix_presentation(iamf, stg, s);
            break;
        default:
            av_assert0(0);
        }
        if (ret < 0) {
            ff_iamf_uninit_context(iamf);
            av_free(iamf);
            return ret;
        }
    }

    track = &mov->tracks[first_iamf_idx];
    track->iamf = iamf;
    track->first_iamf_idx = first_iamf_idx;
    track->last_iamf_idx = last_iamf_idx;
    track->tag = MKTAG('i','a','m','f');

    for (int i = 0; i < s->nb_stream_groups; i++) {
        AVStreamGroup *stg = s->stream_groups[i];
        if (stg->type != AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT)
            continue;
        for (int j = 0; j < stg->nb_entries; j++)
            stg->entries[j]->stream->priv_data = track;
    }

    ret = avio_open_dyn_buf(&track->iamf_buf);
    if (ret < 0)
        return ret;

    return 0;
}
#endif

static int mov_init_track(AVFormatContext *s, MOVTrack *track,
                          AVStream *st, int idx)
{
    MOVMuxContext *mov = s->priv_data;
    AVDictionaryEntry *lang = av_dict_get(st->metadata, "language", NULL,0);
    size_t lang_len = lang ? strcspn(lang->value, ",-") : 0;
    char primary[4] = { 0 };
    int ret;

    /* Use the primary subtag of the first language. */
    if (lang_len < sizeof(primary))
        for (size_t j = 0; j < lang_len; j++)
            primary[j] = av_tolower(lang->value[j]);
    track->language = ff_mov_pack_lang(primary);
    if (track->language < 0)
        track->language = MOV_LANG_UND;
    track->mode = mov->mode;
    if (track->mode == MODE_MP4 &&
        s->strict_std_compliance >= FF_COMPLIANCE_STRICT &&
        st->codecpar->codec_id == AV_CODEC_ID_MP3 &&
        ff_toupper4(st->codecpar->codec_tag) == MKTAG('.', 'M', 'P', '3'))
        st->codecpar->codec_tag = MKTAG('m', 'p', '4', 'a');
    if (is_cover_image(st))
        track->tag = ff_codec_get_tag(codec_cover_image_tags, st->codecpar->codec_id);
    else if (!track->tag)
        track->tag = st->codecpar->codec_tag = mov_find_codec_tag(s, track);
    if (!track->tag) {
        av_log(s, AV_LOG_ERROR, "Could not find tag for codec %s in stream #%d, "
               "codec not currently supported in container\n",
               avcodec_get_name(st->codecpar->codec_id), idx);
        return AVERROR(EINVAL);
    }
    /* If hinting of this track is enabled by a later hint track,
     * this is updated. */
    track->hint_track = -1;
    track->start_dts  = AV_NOPTS_VALUE;
    track->start_cts  = AV_NOPTS_VALUE;
    track->start_pts  = AV_NOPTS_VALUE;
    track->end_pts    = AV_NOPTS_VALUE;
    track->dts_shift  = AV_NOPTS_VALUE;
    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
        if (track->tag == MKTAG('m','x','3','p') || track->tag == MKTAG('m','x','3','n') ||
            track->tag == MKTAG('m','x','4','p') || track->tag == MKTAG('m','x','4','n') ||
            track->tag == MKTAG('m','x','5','p') || track->tag == MKTAG('m','x','5','n')) {
            if (st->codecpar->width != 720 || (st->codecpar->height != 608 && st->codecpar->height != 512)) {
                av_log(s, AV_LOG_ERROR, "D-10/IMX must use 720x608 or 720x512 video resolution\n");
                return AVERROR(EINVAL);
            }
            track->height = track->tag >> 24 == 'n' ? 486 : 576;
        }
        if (mov->video_track_timescale) {
            track->timescale = mov->video_track_timescale;
            if (mov->mode == MODE_ISM && mov->video_track_timescale != 10000000)
                av_log(s, AV_LOG_WARNING, "Warning: some tools, like mp4split, assume a timescale of 10000000 for ISMV.\n");
        } else {
            track->timescale = st->time_base.den;
            while(track->timescale < 10000)
                track->timescale *= 2;
        }
        if (st->codecpar->width > 65535 || st->codecpar->height > 65535) {
            av_log(s, AV_LOG_ERROR, "Resolution %dx%d too large for mov/mp4\n", st->codecpar->width, st->codecpar->height);
            return AVERROR(EINVAL);
        }
        if (track->mode == MODE_MOV && track->timescale > 100000)
            av_log(s, AV_LOG_WARNING,
                   "WARNING codec timebase is very high. If duration is too long,\n"
                   "file may not be playable by quicktime. Specify a shorter timebase\n"
                   "or choose different container.\n");
        if (track->mode == MODE_MOV &&
            track->par->codec_id == AV_CODEC_ID_RAWVIDEO &&
            track->tag == MKTAG('r','a','w',' ')) {
            enum AVPixelFormat pix_fmt = track->par->format;
            if (pix_fmt == AV_PIX_FMT_NONE && track->par->bits_per_coded_sample == 1)
                pix_fmt = AV_PIX_FMT_MONOWHITE;
            track->is_unaligned_qt_rgb =
                    pix_fmt == AV_PIX_FMT_RGB24 ||
                    pix_fmt == AV_PIX_FMT_BGR24 ||
                    pix_fmt == AV_PIX_FMT_PAL8 ||
                    pix_fmt == AV_PIX_FMT_GRAY8 ||
                    pix_fmt == AV_PIX_FMT_MONOWHITE ||
                    pix_fmt == AV_PIX_FMT_MONOBLACK;
        }
        if (track->par->codec_id == AV_CODEC_ID_VP9 && track->mode != MODE_MP4) {
            av_log(s, AV_LOG_ERROR, "%s only supported in MP4.\n", avcodec_get_name(track->par->codec_id));
            return AVERROR(EINVAL);
        } else if (track->par->codec_id == AV_CODEC_ID_AV1 &&
                   track->mode != MODE_MP4 && track->mode != MODE_AVIF) {
            av_log(s, AV_LOG_ERROR, "%s only supported in MP4 and AVIF.\n", avcodec_get_name(track->par->codec_id));
            return AVERROR(EINVAL);
        } else if (track->par->codec_id == AV_CODEC_ID_VP8) {
            /* altref frames handling is not defined in the spec as of version v1.0,
             * so just forbid muxing VP8 streams altogether until a new version does */
            av_log(s, AV_LOG_ERROR, "VP8 muxing is currently not supported.\n");
            return AVERROR_PATCHWELCOME;
        } else if (track->par->codec_id == AV_CODEC_ID_APV) {
            ret = ff_isom_init_apvc(&track->apv, s);
            if (ret < 0)
                return ret;
        }
        if (is_cover_image(st)) {
            track->cover_image = av_packet_alloc();
            if (!track->cover_image)
                return AVERROR(ENOMEM);
        }
    } else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
        AVCodecParameters *par = st->codecpar;
        int channels = par->ch_layout.nb_channels;
        int bits = av_get_exact_bits_per_sample(par->codec_id);
        int block_align = par->block_align;
        int block_samples = 0;
        QDesignConfig config;

        if ((par->codec_id == AV_CODEC_ID_QDM2 || par->codec_id == AV_CODEC_ID_QDMC) &&
            block_align <= 0 &&
            (!ff_qdesign_read_extradata(&config, par->codec_id, par->extradata, par->extradata_size) ||
             (block_align = config.block_size) <= 0)) {
            av_log(s, AV_LOG_ERROR, "track %d: missing block alignment for %s\n",
                   idx, avcodec_get_name(par->codec_id));
            return AVERROR(EINVAL);
        }

        if ((par->codec_id == AV_CODEC_ID_AMR_NB || par->codec_id == AV_CODEC_ID_AMR_WB) &&
            channels != 1) {
            av_log(s, AV_LOG_ERROR, "track %d: AMR requires mono audio\n", idx);
            return AVERROR(EINVAL);
        }

        /* The encoder and some containers do not give the alignment. */
        if (par->codec_id == AV_CODEC_ID_ADPCM_G726 && par->bits_per_coded_sample > 0)
            block_align = par->bits_per_coded_sample / av_gcd(par->bits_per_coded_sample, 8);

        track->timescale = par->sample_rate;
        if (par->codec_id >= AV_CODEC_ID_FIRST_AUDIO && par->codec_id < AV_CODEC_ID_ADPCM_IMA_QT &&
            bits >= 8 && !(bits % 8) && channels > 0 && channels <= INT_MAX / (bits / 8)) {
            block_align   = channels * (bits / 8);
            block_samples = 1;
        } else if (channels > 0 && (!bits || bits >= 8) &&
                   block_align > 0 && block_align <= INT_MAX / 2) {
            /* Exclude bitrate estimates and fixed packet durations. */
            AVCodecParameters geometry = *par;
            geometry.bit_rate = 0;
            block_samples = av_get_audio_frame_duration2(&geometry, block_align);
            if (av_get_audio_frame_duration2(&geometry, 2 * block_align) != 2LL * block_samples)
                block_samples = 0;
        }
        if (!block_samples && track->mode == MODE_MOV &&
            (par->codec_id == AV_CODEC_ID_ADPCM_MS ||
             par->codec_id == AV_CODEC_ID_ADPCM_IMA_WAV)) {
            av_log(s, AV_LOG_ERROR, "track %d: invalid WAV ADPCM block geometry\n", idx);
            return AVERROR(EINVAL);
        }
        if (block_samples > 0) {
            track->sample_size = block_align;
            par->block_align = block_align;
            par->frame_size = block_samples;
        }

        /* Whether each sample has its own duration: always for frames, and for
         * blocks unless version 1 counts them in PCM samples. */
        track->audio_vbr = !track->sample_size ||
                           (block_samples > 1 &&
                            ((track->mode == MODE_MOV && mov->flags & FF_MOV_FLAG_FRAGMENT) ||
                             mov_uses_sound_description_v2(track)));
        if (track->mode != MODE_MOV &&
            track->par->codec_id == AV_CODEC_ID_MP3 && track->timescale < 16000) {
            if (s->strict_std_compliance >= FF_COMPLIANCE_NORMAL) {
                av_log(s, AV_LOG_ERROR, "track %d: muxing mp3 at %dhz is not standard, to mux anyway set strict to -1\n",
                    idx, track->par->sample_rate);
                return AVERROR(EINVAL);
            } else {
                av_log(s, AV_LOG_WARNING, "track %d: muxing mp3 at %dhz is not standard in MP4\n",
                       idx, track->par->sample_rate);
            }
        }
        if (track->par->codec_id == AV_CODEC_ID_TRUEHD) {
            if (track->mode != MODE_MP4) {
                av_log(s, AV_LOG_ERROR, "%s only supported in MP4.\n", avcodec_get_name(track->par->codec_id));
                return AVERROR(EINVAL);
            }
            if (track->par->codec_id == AV_CODEC_ID_TRUEHD &&
                s->strict_std_compliance > FF_COMPLIANCE_EXPERIMENTAL) {
                av_log(s, AV_LOG_ERROR,
                       "%s in MP4 support is experimental, add "
                       "'-strict %d' if you want to use it.\n",
                       avcodec_get_name(track->par->codec_id), FF_COMPLIANCE_EXPERIMENTAL);
                return AVERROR_EXPERIMENTAL;
            }
        }
    } else if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE) {
        track->timescale = st->time_base.den;

        if (track->par->codec_id == AV_CODEC_ID_TTML) {
            /* 14496-30 requires us to use a single sample per fragment
               for TTML, for which we define a per-track flag.

               We set the flag in case we are receiving TTML paragraphs
               from the input, in other words in case we are not doing
               stream copy. */
            track->squash_fragment_samples_to_one =
                ff_is_ttml_stream_paragraph_based(track->par);

            if (track->mode != MODE_ISM &&
                track->par->codec_tag == MOV_ISMV_TTML_TAG &&
                s->strict_std_compliance > FF_COMPLIANCE_UNOFFICIAL) {
                av_log(s, AV_LOG_ERROR,
                       "ISMV style TTML support with the 'dfxp' tag in "
                       "non-ISMV formats is not officially supported. Add "
                       "'-strict unofficial' if you want to use it.\n");
                return AVERROR_EXPERIMENTAL;
            }
        }
    } else if (st->codecpar->codec_type == AVMEDIA_TYPE_DATA) {
        track->timescale = st->time_base.den;
        if (track->tag == MKTAG('t','m','c','d') &&
            st->codecpar->extradata_size >= 8)
            track->timecode_flags = AV_RB32(st->codecpar->extradata + 4);
    } else {
        track->timescale = mov->movie_timescale;
    }
    if (!track->height)
        track->height = st->codecpar->height;
    /* The Protected Interoperable File Format (PIFF) standard, used by ISMV recommends but
       doesn't mandate a track timescale of 10,000,000. The muxer allows a custom timescale
       for video tracks, so if user-set, it isn't overwritten */
    if (mov->mode == MODE_ISM &&
        (st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO ||
        (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !mov->video_track_timescale))) {
         track->timescale = 10000000;
    }

    avpriv_set_pts_info(st, 64, 1, track->timescale);

    /* Store six audio blocks per E-AC-3 sample. */
    if (st->codecpar->codec_id == AV_CODEC_ID_EAC3) {
        ret = ff_stream_add_bitstream_filter(st, "eac3_frame_merge", NULL);
        if (ret < 0)
            return ret;
    }

    if (mov->encryption_scheme != MOV_ENC_NONE) {
        track->cenc.spec_version = mov->cenc_version;
        if (mov->encryption_scheme == MOV_ENC_CENC_AES_CTR && mov->cenc_version >= MOV_ENC_CENC_VERSION_3 && track->par->codec_type == AVMEDIA_TYPE_VIDEO &&
                track->par->codec_id != AV_CODEC_ID_H264 && track->par->codec_id != AV_CODEC_ID_HEVC &&
                track->par->codec_id != AV_CODEC_ID_AV1 && track->par->codec_id != AV_CODEC_ID_VP9) {
            av_log(s, AV_LOG_ERROR, "%s is not supported with encryption_version %d\n", avcodec_get_name(track->par->codec_id), mov->cenc_version);
            return AVERROR(EINVAL);
        } else if ((mov->encryption_scheme == MOV_ENC_CENC_AES_CBC || track->par->codec_id == AV_CODEC_ID_VP9 || track->par->codec_id == AV_CODEC_ID_AV1) && mov->cenc_version < MOV_ENC_CENC_VERSION_3) {
            track->cenc.spec_version = MOV_ENC_CENC_VERSION_3;
        } else if (track->par->codec_id == AV_CODEC_ID_HEVC && mov->cenc_version < MOV_ENC_CENC_VERSION_3) {
            av_log(s, AV_LOG_WARNING, "CENC v3 is preferable for HEVC. It can be set with encryption_version.\n");
        }
        track->cenc.use_saiz_versions = mov->use_saiz_versions;
    }

    if (mov->encryption_scheme == MOV_ENC_CENC_AES_CTR) {
        ret = ff_mov_cenc_init(&track->cenc, mov->encryption_scheme_str, mov->encryption_key, NULL,
            (track->par->codec_id == AV_CODEC_ID_H264 || track->par->codec_id == AV_CODEC_ID_HEVC ||
                track->par->codec_id == AV_CODEC_ID_VVC || track->par->codec_id == AV_CODEC_ID_AV1 ||
                track->par->codec_id == AV_CODEC_ID_VP9), track->par->codec_id, s->flags & AVFMT_FLAG_BITEXACT,
                (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED || !(mov->flags & FF_MOV_FLAG_FRAGMENT) || !(mov->flags & FF_MOV_FLAG_EMPTY_MOOV)), s);
        if (ret)
            return ret;
        if (track->cenc.spec_version >= MOV_ENC_CENC_VERSION_3) {
            ret = ff_mov_cenc_set_extradata(&track->cenc, track->par->codec_type, track->par);
            if (ret)
                return ret;
        }
    } else if (mov->encryption_scheme == MOV_ENC_CENC_AES_CBC) {
        if (track->iamf) {
            av_log(s, AV_LOG_ERROR, "CBCS encryption is unsupported for IAMF tracks\n");
            return AVERROR(ENOSYS);
        }
        if ((track->par->codec_type != AVMEDIA_TYPE_AUDIO &&
                track->par->codec_type != AVMEDIA_TYPE_VIDEO) ||
                (track->par->codec_type == AVMEDIA_TYPE_AUDIO &&
                track->par->codec_id >= AV_CODEC_ID_PCM_S16LE && track->par->codec_id <= AV_CODEC_ID_PCM_F64LE)) {
            av_log(s, AV_LOG_ERROR, "CBCS encryption is unsupported for %s tracks\n",
                    avcodec_get_name(track->par->codec_id));
            return AVERROR(ENOSYS);
        }

        ret = ff_mov_cenc_init(&track->cenc, mov->encryption_scheme_str, mov->encryption_key,
            mov->encryption_iv, 1, track->par->codec_id, s->flags & AVFMT_FLAG_BITEXACT,
            (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED || !(mov->flags & FF_MOV_FLAG_FRAGMENT) || !(mov->flags & FF_MOV_FLAG_EMPTY_MOOV)), s);
        if (ret)
            return ret;
        ret = ff_mov_cenc_set_extradata(&track->cenc, track->par->codec_type, track->par);
        if (ret)
            return ret;
    }

    return 0;
}

static int mov_init(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    int use_cenc = mov->encryption_scheme_str &&
                   !strcmp(mov->encryption_scheme_str, "cenc-aes-ctr");
    int use_cbcs = mov->encryption_scheme_str &&
                   !strcmp(mov->encryption_scheme_str, "cenc-aes-cbc");
    if ((use_cenc || use_cbcs) && mov->cenc_version != MOV_ENC_CENC_VERSION_1 &&
        mov->cenc_version != MOV_ENC_CENC_VERSION_3) {
        av_log(s, AV_LOG_ERROR, "Unsupported encryption_version: %d\n", mov->cenc_version);
        return AVERROR(EINVAL);
    }
    int has_iamf = 0;
    int i, ret;

    mov->fc = s;
    mov->pkt = ffformatcontext(s)->pkt;

    /* Default mode == MP4 */
    mov->mode = MODE_MP4;

#define IS_MODE(muxer, config) (CONFIG_ ## config ## _MUXER && !strcmp(#muxer, s->oformat->name))
    if      (IS_MODE(3gp,   TGP)) mov->mode = MODE_3GP;
    else if (IS_MODE(3g2,   TG2)) mov->mode = MODE_3GP|MODE_3G2;
    else if (IS_MODE(mov,   MOV)) mov->mode = MODE_MOV;
    else if (IS_MODE(psp,   PSP)) mov->mode = MODE_PSP;
    else if (IS_MODE(ipod, IPOD)) mov->mode = MODE_IPOD;
    else if (IS_MODE(ismv, ISMV)) mov->mode = MODE_ISM;
    else if (IS_MODE(f4v,   F4V)) mov->mode = MODE_F4V;
    else if (IS_MODE(avif, AVIF)) mov->mode = MODE_AVIF;
#undef IS_MODE

    if ((use_cenc || use_cbcs) && mov->use_saiz_versions && mov->mode != MODE_MP4 && mov->mode != MODE_ISM) {
        av_log(s, AV_LOG_ERROR, "Unsupported option allow_saiz_version with current mode of the muxer.\n");
        return AVERROR(EINVAL);
    }

    if ((use_cenc || use_cbcs) && mov->use_saiz_versions && (mov->flags & FF_MOV_FLAG_CMAF)) {
        av_log(s, AV_LOG_ERROR, "allow_saiz_version is incompatible with CMAF.\n");
        return AVERROR(EINVAL);
    }

    if (mov->flags & FF_MOV_FLAG_DELAY_MOOV)
        mov->flags |= FF_MOV_FLAG_EMPTY_MOOV;

    if (mov->mode == MODE_AVIF)
        mov->flags |= FF_MOV_FLAG_DELAY_MOOV;

    /* Set the FRAGMENT flag if any of the fragmentation methods are
     * enabled. */
    if (mov->max_fragment_duration || mov->max_fragment_size ||
        mov->flags & (FF_MOV_FLAG_EMPTY_MOOV |
                      FF_MOV_FLAG_FRAG_KEYFRAME |
                      FF_MOV_FLAG_FRAG_CUSTOM |
                      FF_MOV_FLAG_FRAG_EVERY_FRAME))
        mov->flags |= FF_MOV_FLAG_FRAGMENT;

    if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED &&
        mov->flags & FF_MOV_FLAG_FASTSTART) {
        av_log(s, AV_LOG_ERROR, "Setting both hybrid_fragmented and faststart is not supported.\n");
        return AVERROR(EINVAL);
    }

    /* Set other implicit flags immediately */
    if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED)
        mov->flags |= FF_MOV_FLAG_FRAGMENT;

    if (mov->mode == MODE_ISM)
        mov->flags |= FF_MOV_FLAG_EMPTY_MOOV | FF_MOV_FLAG_SEPARATE_MOOF |
                      FF_MOV_FLAG_FRAGMENT | FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS;
    if (mov->flags & FF_MOV_FLAG_DASH)
        mov->flags |= FF_MOV_FLAG_FRAGMENT | FF_MOV_FLAG_EMPTY_MOOV |
                      FF_MOV_FLAG_DEFAULT_BASE_MOOF;
    if (mov->flags & FF_MOV_FLAG_CMAF)
        mov->flags |= FF_MOV_FLAG_FRAGMENT | FF_MOV_FLAG_EMPTY_MOOV |
                      FF_MOV_FLAG_DEFAULT_BASE_MOOF | FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS;

    /* global_sidx is inserted in a second pass, shifting all fragments. Use
     * moof-relative addressing so that tfhd offsets remain valid after that
     * shift, unless absolute offsets are already avoided (omit_tfhd_offset,
     * ISMV) or no sidx is inserted (hybrid_fragmented). */
    if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX &&
        mov->flags & FF_MOV_FLAG_FRAGMENT &&
        !(mov->flags & (FF_MOV_FLAG_OMIT_TFHD_OFFSET |
                        FF_MOV_FLAG_HYBRID_FRAGMENTED)) &&
        mov->mode != MODE_ISM)
        mov->flags |= FF_MOV_FLAG_DEFAULT_BASE_MOOF;

    if (mov->flags & FF_MOV_FLAG_EMPTY_MOOV && s->flags & AVFMT_FLAG_AUTO_BSF) {
        av_log(s, AV_LOG_VERBOSE, "Empty MOOV enabled; disabling automatic bitstream filtering\n");
        s->flags &= ~AVFMT_FLAG_AUTO_BSF;
    }

    if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX && mov->flags & FF_MOV_FLAG_SKIP_SIDX) {
        av_log(s, AV_LOG_WARNING, "Global SIDX enabled; Ignoring skip_sidx option\n");
        mov->flags &= ~FF_MOV_FLAG_SKIP_SIDX;
    }

    if (mov->flags & FF_MOV_FLAG_FASTSTART) {
        mov->reserved_moov_size = -1;
    }

    if (mov->use_editlist < 0) {
        mov->use_editlist = 1;
        if (mov->flags & FF_MOV_FLAG_EMPTY_MOOV &&
            !(mov->flags & FF_MOV_FLAG_DELAY_MOOV)) {
            // An empty moov has no samples to calculate an edit list
            // from, so shift the tracks instead.
            if (s->avoid_negative_ts == AVFMT_AVOID_NEG_TS_AUTO ||
                s->avoid_negative_ts == AVFMT_AVOID_NEG_TS_MAKE_ZERO)
                mov->use_editlist = 0;
        }
    }
    if (mov->flags & FF_MOV_FLAG_EMPTY_MOOV &&
        !(mov->flags & FF_MOV_FLAG_DELAY_MOOV) && mov->use_editlist)
        av_log(s, AV_LOG_WARNING, "No meaningful edit list will be written when using empty_moov without delay_moov\n");

    if (mov->flags & FF_MOV_FLAG_CMAF && mov->use_editlist)
        mov->flags &= ~FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS;

    if (!mov->use_editlist && s->avoid_negative_ts == AVFMT_AVOID_NEG_TS_AUTO &&
        !(mov->flags & FF_MOV_FLAG_NEGATIVE_CTS_OFFSETS))
        s->avoid_negative_ts = AVFMT_AVOID_NEG_TS_MAKE_ZERO;

    /* Fragment-relative auxiliary offsets require an explicit moof
     * base. Preserve the existing PIFF addressing in ISMV. */
    if ((use_cenc || use_cbcs) && mov->flags & FF_MOV_FLAG_FRAGMENT &&
        mov->flags & FF_MOV_FLAG_OMIT_TFHD_OFFSET && mov->mode != MODE_ISM)
        mov->flags |= FF_MOV_FLAG_DEFAULT_BASE_MOOF;

    /* Clear the omit_tfhd_offset flag if default_base_moof is set;
     * if the latter is set that's enough and omit_tfhd_offset doesn't
     * add anything extra on top of that. */
    if (mov->flags & FF_MOV_FLAG_OMIT_TFHD_OFFSET &&
        mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF)
        mov->flags &= ~FF_MOV_FLAG_OMIT_TFHD_OFFSET;

    if (mov->frag_interleave &&
        mov->flags & (FF_MOV_FLAG_OMIT_TFHD_OFFSET | FF_MOV_FLAG_SEPARATE_MOOF)) {
        av_log(s, AV_LOG_ERROR,
               "Sample interleaving in fragments is mutually exclusive with "
               "omit_tfhd_offset and separate_moof\n");
        return AVERROR(EINVAL);
    }

    /* Non-seekable output is ok if using fragmentation. If ism_lookahead
     * is enabled, we don't support non-seekable output at all. */
    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL) &&
        (!(mov->flags & FF_MOV_FLAG_FRAGMENT) || mov->ism_lookahead ||
         mov->mode == MODE_AVIF)) {
        av_log(s, AV_LOG_ERROR, "muxer does not support non seekable output\n");
        return AVERROR(EINVAL);
    }

#if CONFIG_AVIF_MUXER
    /* AVIF output must have at most two video streams (one for YUV and one for
     * alpha). */
    if (mov->mode == MODE_AVIF) {
        if (s->nb_streams > 2) {
            av_log(s, AV_LOG_ERROR, "AVIF output requires exactly one or two streams\n");
            return AVERROR(EINVAL);
        }
        if (s->streams[0]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO ||
            (s->nb_streams > 1 && s->streams[1]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO)) {
            av_log(s, AV_LOG_ERROR, "AVIF output supports only video streams\n");
            return AVERROR(EINVAL);
        }
        if (!av_pix_fmt_desc_get(s->streams[0]->codecpar->format)) {
            av_log(s, AV_LOG_ERROR, "AVIF output requires a known pixel format\n");
            return AVERROR(EINVAL);
        }
        if (s->nb_streams > 1) {
            const AVPixFmtDescriptor *pixdesc =
                av_pix_fmt_desc_get(s->streams[1]->codecpar->format);
            if (!pixdesc || pixdesc->nb_components != 1) {
                av_log(s, AV_LOG_ERROR, "Second stream for AVIF (alpha) output must have exactly one plane\n");
                return AVERROR(EINVAL);
            }
        }
        s->streams[0]->disposition |= AV_DISPOSITION_DEFAULT;
    }
#endif

    for (i = 0; i < s->nb_stream_groups; i++) {
        AVStreamGroup *stg = s->stream_groups[i];

        for (int j = 0; j < stg->nb_entries; j++) {
            if (stg->entries[j]->type != AV_STREAM_GROUP_ENTRY_STREAM) {
                av_log(s, AV_LOG_ERROR, "Unsupported Stream Group entry #%d "
                                        "in Stream Group id %"PRId64"\n",
                       i, stg->id);
                return AVERROR(EINVAL);
            }
        }

        if (stg->type == AV_STREAM_GROUP_PARAMS_LCEVC) {
            if (stg->nb_entries != 2) {
                av_log(s, AV_LOG_ERROR, "Exactly two Streams are supported for Stream Groups of type LCEVC\n");
                return AVERROR(EINVAL);
            }
            AVStreamGroupLayeredVideo *lcevc = stg->params.layered_video;
            if (lcevc->el_index > 1)
                return AVERROR(EINVAL);
            AVStream *st = stg->entries[lcevc->el_index]->stream;
            if (st->codecpar->codec_id != AV_CODEC_ID_LCEVC) {
                av_log(s, AV_LOG_ERROR, "Stream #%u is not an LCEVC stream\n", lcevc->el_index);
                return AVERROR(EINVAL);
            }
        }

#if CONFIG_IAMFENC
        if (stg->type != AV_STREAM_GROUP_PARAMS_IAMF_AUDIO_ELEMENT)
            continue;

        for (int j = 0; j < stg->nb_entries; j++) {
            AVStream *st = stg->entries[j]->stream;

            if (st->priv_data) {
                av_log(s, AV_LOG_ERROR, "Stream %d is present in more than one Stream Group of type "
                                        "IAMF Audio Element\n", j);
                return AVERROR(EINVAL);
            }
            st->priv_data = st;
        }
        has_iamf = 1;

        if (!mov->nb_tracks) // We support one track for the entire IAMF structure
            mov->nb_tracks++;
#endif
    }

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        if (st->priv_data)
            continue;
        // Don't produce a track in the output file for timed ID3 streams.
        if (st->codecpar->codec_id == AV_CODEC_ID_TIMED_ID3) {
            // Leave priv_data set to NULL for these AVStreams that don't
            // have a corresponding track.
            continue;
        }
        st->priv_data = st;
        mov->nb_tracks++;
    }

    mov->nb_streams = mov->nb_tracks;

    if (mov->mode & (MODE_MP4|MODE_MOV|MODE_IPOD) && s->nb_chapters)
        mov->chapter_track = mov->nb_tracks++;

    if (mov->flags & FF_MOV_FLAG_RTP_HINT) {
        for (i = 0; i < s->nb_streams; i++)
            if (rtp_hinting_needed(s->streams[i]))
                mov->nb_tracks++;
    }

    if (mov->write_btrt < 0) {
        mov->write_btrt = mov->mode == MODE_MP4;
    }

    if (   mov->write_tmcd == -1 && (mov->mode == MODE_MOV || mov->mode == MODE_MP4)
        || mov->write_tmcd == 1) {
        AVDictionaryEntry *global_tcr = av_dict_get(s->metadata, "timecode",
                                                    NULL, 0);

        /* +1 tmcd track for each video stream with a timecode */
        for (i = 0; i < s->nb_streams; i++) {
            AVStream *st = s->streams[i];
            AVDictionaryEntry *t = global_tcr;
            if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                (t || (t=av_dict_get(st->metadata, "timecode", NULL, 0)))) {
                AVTimecode tc;
                ret = mov_check_timecode_track(s, &tc, st, t->value);
                if (ret >= 0)
                    mov->nb_meta_tmcd++;
            }
        }

        /* check if there is already a tmcd track to remux */
        if (mov->nb_meta_tmcd) {
            for (i = 0; i < s->nb_streams; i++) {
                AVStream *st = s->streams[i];
                if (st->codecpar->codec_tag == MKTAG('t','m','c','d')) {
                    av_log(s, AV_LOG_WARNING, "You requested a copy of the original timecode track "
                           "so timecode metadata are now ignored\n");
                    mov->nb_meta_tmcd = 0;
                }
            }
        }

        mov->nb_tracks += mov->nb_meta_tmcd;
    }

    // Reserve an extra stream for chapters for the case where chapters
    // are written in the trailer
    mov->tracks = av_calloc(mov->nb_tracks + 1, sizeof(*mov->tracks));
    if (!mov->tracks)
        return AVERROR(ENOMEM);

    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *track = &mov->tracks[i];

        track->stsd_count     = 1;
        track->extradata      = av_calloc(track->stsd_count, sizeof(*track->extradata));
        track->extradata_size = av_calloc(track->stsd_count, sizeof(*track->extradata_size));
        if (!track->extradata || !track->extradata_size)
            return AVERROR(ENOMEM);
    }

    if (mov->encryption_scheme_str != NULL && strcmp(mov->encryption_scheme_str, "none") != 0) {
        if (use_cenc) {
            if (mov->mode == MODE_MOV) {
                av_log(s, AV_LOG_ERROR, "Common encryption is not supported in QuickTime MOV\n");
                return AVERROR(EINVAL);
            }
            mov->encryption_scheme = MOV_ENC_CENC_AES_CTR;

            if (mov->encryption_key_len != AES_CTR_KEY_SIZE) {
                av_log(s, AV_LOG_ERROR, "Invalid encryption key len %d expected %d\n",
                       mov->encryption_key_len, AES_CTR_KEY_SIZE);
                return AVERROR(EINVAL);
            }

            if (mov->encryption_kid_len != CENC_KID_SIZE) {
                av_log(s, AV_LOG_ERROR, "Invalid encryption kid len %d expected %d\n",
                       mov->encryption_kid_len, CENC_KID_SIZE);
                return AVERROR(EINVAL);
            }
        } else if (use_cbcs) {
            mov->encryption_scheme = MOV_ENC_CENC_AES_CBC;

            if (mov->mode != MODE_MP4) {
                av_log(s, AV_LOG_ERROR, "CBCS encryption is only compatible with MP4\n");
                return AVERROR(EINVAL);
            }

            if (mov->flags & FF_MOV_FLAG_RTP_HINT) {
                av_log(s, AV_LOG_ERROR, "CBCS encryption is incompatible with RTP hint tracks\n");
                return AVERROR(EINVAL);
            }

            if (mov->encryption_key_len != AES_CTR_KEY_SIZE) {
                av_log(s, AV_LOG_ERROR, "Invalid encryption key len %d expected %d\n",
                    mov->encryption_key_len, AES_CTR_KEY_SIZE);
                return AVERROR(EINVAL);
            }

            if (mov->encryption_iv_len != 0 && mov->encryption_iv_len != CBCS_IV_SIZE) {
                av_log(s, AV_LOG_ERROR, "Invalid iv len %d expected %d\n",
                    mov->encryption_iv_len, CBCS_IV_SIZE);
                return AVERROR(EINVAL);
            }

            if (mov->encryption_kid_len != CENC_KID_SIZE) {
                av_log(s, AV_LOG_ERROR, "Invalid encryption kid len %d expected %d\n",
                    mov->encryption_kid_len, CENC_KID_SIZE);
                return AVERROR(EINVAL);
            }
        } else {
            av_log(s, AV_LOG_ERROR, "unsupported encryption scheme %s\n",
                mov->encryption_scheme_str);
            return AVERROR(EINVAL);
        }

        if (mov->flags & FF_MOV_FLAG_FRAGMENT &&
            mov->flags & FF_MOV_FLAG_DEFAULT_BASE_MOOF && mov->major_brand) {
            static const char early_brands[][5] = {
                "isom", "avc1", "iso2", "iso3", "iso4", "mp41",
            };
            for (int i = 0; i < FF_ARRAY_ELEMS(early_brands); i++) {
                if (!strncmp(mov->major_brand, early_brands[i], 4)) {
                    av_log(s, AV_LOG_WARNING,
                            "Brand %.4s conflicts with default-base-is-moof. "
                            "For MP4, omit -brand to select the default.\n",
                            mov->major_brand);
                    break;
                }
            }
        }
    }

#if CONFIG_IAMFENC
    ret = mov_init_iamf_track(s);
    if (ret < 0)
        return ret;
#endif

    for (int j = 0, i = 0; j < s->nb_streams; j++) {
        AVStream *st = s->streams[j];

        if (st != st->priv_data) {
            if (has_iamf)
                i += has_iamf--;
            continue;
        }
        st->priv_data = &mov->tracks[i++];
    }

    AVRational movie_timescale = (AVRational) { 0, 1 };
    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st= s->streams[i];
        MOVTrack *track = st->priv_data;

        if (!track)
            continue;

        if (!track->st) {
            track->st  = st;
            track->par = st->codecpar;
        }

        /* Cover images are metadata and have no presentation timeline. */
        if (!is_cover_image(st))
            movie_timescale = av_gcd_q(movie_timescale, st->time_base, INT_MAX, (AVRational){1,0});
    }
    if (!movie_timescale.den)
        movie_timescale = MOV_TIMESCALE_Q;

    if (!mov->movie_timescale)
        mov->movie_timescale = FFMAX(movie_timescale.den, MOV_TIMESCALE);

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st= s->streams[i];
        MOVTrack *track = st->priv_data;

        if (!track)
            continue;

        ret = mov_init_track(s, track, st, i);
        if (ret < 0)
            return ret;
    }

    for (i = 0; i < s->nb_stream_groups; i++) {
        AVStreamGroup *stg = s->stream_groups[i];

        switch (stg->type) {
        case AV_STREAM_GROUP_PARAMS_LCEVC: {
            AVStreamGroupLayeredVideo *lcevc = stg->params.layered_video;
            AVStream *st    = stg->entries[lcevc->el_index]->stream;
            MOVTrack *track = st->priv_data;

            for (int j = 0; j < mov->nb_tracks; j++) {
                MOVTrack *trk = &mov->tracks[j];

                if (trk->st == stg->entries[!lcevc->el_index]->stream) {
                    track->src_track = av_malloc(sizeof(*track->src_track));
                    if (!track->src_track)
                        return AVERROR(ENOMEM);
                    *track->src_track = j;
                    track->nb_src_track = 1;
                    break;
                }
            }

            track->par->width = lcevc->width;
            track->par->height = track->height = lcevc->height;
            break;
        }
        case AV_STREAM_GROUP_PARAMS_TREF: {
            const AVStreamGroupTREF *tref = stg->params.tref;
            MOVTrack *track;

            if (tref->metadata_index >= stg->nb_entries)
                return AVERROR(EINVAL);

            track = stg->entries[tref->metadata_index]->stream->priv_data;
            for (int j = 0; j < stg->nb_entries; j++) {
                const AVStream *st2 = stg->entries[j]->stream;
                int index = -1;

                if (j == tref->metadata_index)
                    continue;

                for (int k = 0; k < mov->nb_tracks; k++) {
                    if (mov->tracks[k].st != st2)
                        continue;
                    index = k;
                    break;
                }
                if (index < 0)
                    return AVERROR(EINVAL);

                int *tmp = av_realloc(track->src_track,
                                      (track->nb_src_track + 1) * sizeof(*track->src_track));
                if (!tmp)
                    return AVERROR(ENOMEM);
                track->src_track = tmp;
                track->src_track[track->nb_src_track++] = index;
            }
            break;
        }
        default:
            break;
        }
    }

    /* fill src_track for tmcd tracks not covered by stream groups or
     * created by this muxer, retaining the old behavior of src_track
     * being arbitrarily 0. */
    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        MOVTrack *track = st->priv_data;
        if (st->codecpar->codec_tag != MKTAG('t','m','c','d') ||
            track->nb_src_track)
            continue;

        track->src_track = av_malloc(sizeof(*track->src_track));
        if (!track->src_track)
            return AVERROR(ENOMEM);
        *track->src_track = 0;
        track->nb_src_track = 1;
    }

    enable_tracks(s);
    return 0;
}

static int mov_write_header(AVFormatContext *s)
{
    AVIOContext *pb = s->pb;
    MOVMuxContext *mov = s->priv_data;
    int ret, hint_track = 0, tmcd_track = 0, nb_tracks = mov->nb_streams;

    if (mov->mode & (MODE_MP4|MODE_MOV|MODE_IPOD) && s->nb_chapters)
        nb_tracks++;

    if (mov->flags & FF_MOV_FLAG_RTP_HINT) {
        hint_track = nb_tracks;
        for (int i = 0; i < mov->nb_streams; i++) {
            if (rtp_hinting_needed(mov->tracks[i].st))
                nb_tracks++;
        }
    }

    if (mov->nb_meta_tmcd)
        tmcd_track = nb_tracks;

    for (int i = 0; i < mov->nb_streams; i++) {
        MOVTrack *track = &mov->tracks[i];
        AVStream *st = track->st;

        /* copy extradata if it exists */
        if (st->codecpar->extradata_size) {
            if (st->codecpar->codec_id == AV_CODEC_ID_DVD_SUBTITLE)
                mov_create_dvd_sub_decoder_specific_info(track, st);
            else if (!TAG_IS_AVCI(track->tag) && st->codecpar->codec_id != AV_CODEC_ID_DNXHD &&
                     st->codecpar->codec_id != AV_CODEC_ID_EAC3) {
                ret = mov_set_extradata(track, track->last_stsd_index,
                                        st->codecpar->extradata, st->codecpar->extradata_size);
                if (ret < 0)
                    return ret;
            }
        }

        if (st->codecpar->codec_type != AVMEDIA_TYPE_AUDIO ||
            av_channel_layout_compare(&track->par->ch_layout,
                                      &(AVChannelLayout)AV_CHANNEL_LAYOUT_MONO))
            continue;

        for (int j = 0; j < mov->nb_streams; j++) {
            AVStream *stj= mov->tracks[j].st;
            MOVTrack *trackj= &mov->tracks[j];
            if (j == i)
                continue;

            if (stj->codecpar->codec_type == AVMEDIA_TYPE_AUDIO &&
                (trackj->par->ch_layout.nb_channels != 1 ||
                 !av_channel_layout_compare(&trackj->par->ch_layout,
                                            &(AVChannelLayout)AV_CHANNEL_LAYOUT_MONO))
            )
                track->mono_as_fc = -1;

            if (stj->codecpar->codec_type == AVMEDIA_TYPE_AUDIO &&
                av_channel_layout_compare(&trackj->par->ch_layout,
                                          &(AVChannelLayout)AV_CHANNEL_LAYOUT_MONO) &&
                trackj->par->ch_layout.nb_channels == 1 && track->mono_as_fc >= 0
            )
                track->mono_as_fc++;

            if (stj->codecpar->codec_type != AVMEDIA_TYPE_AUDIO ||
                av_channel_layout_compare(&trackj->par->ch_layout,
                                          &(AVChannelLayout)AV_CHANNEL_LAYOUT_MONO) ||
                trackj->language != track->language ||
                trackj->tag != track->tag
            )
                continue;
            track->multichannel_as_mono++;
        }
    }

    if (!(mov->flags & FF_MOV_FLAG_DELAY_MOOV) ||
        (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED)) {
        if ((ret = mov_write_identification(pb, s)) < 0)
            return ret;
    }

    if (mov->reserved_moov_size){
        mov->reserved_header_pos = avio_tell(pb);
        if (mov->reserved_moov_size > 0)
            avio_skip(pb, mov->reserved_moov_size);
    }

    if (mov->flags & FF_MOV_FLAG_FRAGMENT) {
        /* If no fragmentation options have been set, set a default. */
        if (!(mov->flags & (FF_MOV_FLAG_FRAG_KEYFRAME |
                            FF_MOV_FLAG_FRAG_CUSTOM |
                            FF_MOV_FLAG_FRAG_EVERY_FRAME)) &&
            !mov->max_fragment_duration && !mov->max_fragment_size)
            mov->flags |= FF_MOV_FLAG_FRAG_KEYFRAME;
        if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED) {
            avio_wb32(pb, 8); // placeholder for extended size field (64 bit)
            ffio_wfourcc(pb, mov->mode == MODE_MOV ? "wide" : "free");
            mov->mdat_pos = avio_tell(pb);
            // The free/wide header that later will be converted into an
            // mdat, covering the initial moov and all the fragments.
            avio_wb32(pb, 0);
            ffio_wfourcc(pb, mov->mode == MODE_MOV ? "wide" : "free");
            // Write an ftyp atom, hidden in a free/wide. This is neither
            // exposed while the file is written, as fragmented, nor when the
            // file is finalized into non-fragmented form. However, this allows
            // accessing a pristine, sequential ftyp+moov init segment, even
            // after the file is finalized. It also allows dumping the whole
            // contents of the mdat box, to get the fragmented form of the
            // file.
            if ((ret = mov_write_identification(pb, s)) < 0)
                return ret;
            update_size(pb, mov->mdat_pos);
        }
    } else if (mov->mode != MODE_AVIF) {
        if (mov->flags & FF_MOV_FLAG_FASTSTART)
            mov->reserved_header_pos = avio_tell(pb);
        mov_write_mdat_tag(pb, mov);
    }

    ff_parse_creation_time_metadata(s, &mov->time, 1);
    if (mov->time)
        mov->time += 0x7C25B080; // 1970 based -> 1904 based

    if (mov->chapter_track)
        if ((ret = mov_create_chapter_track(s, mov->chapter_track)) < 0)
            return ret;

    if (mov->flags & FF_MOV_FLAG_RTP_HINT) {
        for (int i = 0; i < mov->nb_streams; i++) {
            if (rtp_hinting_needed(mov->tracks[i].st)) {
                if ((ret = ff_mov_init_hinting(s, hint_track, i)) < 0)
                    return ret;
                hint_track++;
            }
        }
    }

    if (mov->nb_meta_tmcd) {
        const AVDictionaryEntry *t, *global_tcr = av_dict_get(s->metadata,
                                                              "timecode", NULL, 0);
        /* Initialize the tmcd tracks */
        for (int i = 0; i < mov->nb_streams; i++) {
            AVStream *st = mov->tracks[i].st;
            t = global_tcr;

            if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
                AVTimecode tc;
                if (!t)
                    t = av_dict_get(st->metadata, "timecode", NULL, 0);
                if (!t)
                    continue;
                if (mov_check_timecode_track(s, &tc, st, t->value) < 0)
                    continue;
                if ((ret = mov_create_timecode_track(s, tmcd_track, i, tc)) < 0)
                    return ret;
                tmcd_track++;
            }
        }
    }

    avio_flush(pb);

    if (mov->flags & FF_MOV_FLAG_ISML && !(mov->flags & FF_MOV_FLAG_DELAY_MOOV))
        mov_write_isml_manifest(pb, mov, s);

    if (mov->flags & FF_MOV_FLAG_EMPTY_MOOV &&
        !(mov->flags & FF_MOV_FLAG_DELAY_MOOV)) {
        if ((ret = mov_write_initial_moov_tag(pb, mov, s)) < 0)
            return ret;
        mov->moov_written = 1;
        if (mov->moov_end)
            *mov->moov_end = avio_tell(pb);
        if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX)
            mov->reserved_header_pos = avio_tell(pb);
    }

    return 0;
}

static int get_moov_size(AVFormatContext *s)
{
    int ret, size;
    AVIOContext *moov_buf;
    MOVMuxContext *mov = s->priv_data;

    if ((ret = ffio_open_null_buf(&moov_buf)) < 0)
        return ret;
    ret = mov_write_moov_tag(moov_buf, mov, s);
    size = ffio_close_null_buf(moov_buf);
    return ret < 0 ? ret : size;
}

static int get_sidx_size(AVFormatContext *s)
{
    int ret, size;
    AVIOContext *buf;
    MOVMuxContext *mov = s->priv_data;

    if ((ret = ffio_open_null_buf(&buf)) < 0)
        return ret;
    ret = mov_write_sidx_tags(buf, mov, -1, 0);
    size = ffio_close_null_buf(buf);
    return ret < 0 ? ret : size;
}

/*
 * This function gets the moov size if moved to the top of the file: the chunk
 * offset table can switch between stco (32-bit entries) to co64 (64-bit
 * entries) when the moov is moved to the beginning, so the size of the moov
 * would change. It also updates the chunk offset tables.
 */
static int compute_moov_size(AVFormatContext *s)
{
    int i, moov_size, moov_size2;
    MOVMuxContext *mov = s->priv_data;

    moov_size = get_moov_size(s);
    if (moov_size < 0)
        return moov_size;

    for (i = 0; i < mov->nb_tracks; i++)
        mov->tracks[i].data_offset += moov_size;

    moov_size2 = get_moov_size(s);
    if (moov_size2 < 0)
        return moov_size2;

    /* if the size changed, we just switched from stco to co64 and need to
     * update the offsets */
    if (moov_size2 != moov_size)
        for (i = 0; i < mov->nb_tracks; i++)
            mov->tracks[i].data_offset += moov_size2 - moov_size;

    return moov_size2;
}

static int compute_sidx_size(AVFormatContext *s)
{
    int i, sidx_size;
    MOVMuxContext *mov = s->priv_data;

    sidx_size = get_sidx_size(s);
    if (sidx_size < 0)
        return sidx_size;

    for (i = 0; i < mov->nb_tracks; i++)
        mov->tracks[i].data_offset += sidx_size;

    return sidx_size;
}

static int shift_data(AVFormatContext *s)
{
    int moov_size;
    MOVMuxContext *mov = s->priv_data;

    if (mov->flags & FF_MOV_FLAG_FRAGMENT)
        moov_size = compute_sidx_size(s);
    else
        moov_size = compute_moov_size(s);
    if (moov_size < 0)
        return moov_size;

    return ff_format_shift_data(s, mov->reserved_header_pos, moov_size);
}

static void mov_write_mdat_size(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    AVIOContext *pb = s->pb;

    /* Write size of mdat tag */
    if (mov->mdat_size + 8 <= UINT32_MAX) {
        avio_seek(pb, mov->mdat_pos, SEEK_SET);
        avio_wb32(pb, mov->mdat_size + 8);
        if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED)
            ffio_wfourcc(pb, "mdat"); // overwrite the original free/wide into a mdat
    } else {
        /* overwrite 'wide' placeholder atom */
        avio_seek(pb, mov->mdat_pos - 8, SEEK_SET);
        /* special value: real atom size will be 64 bit value after
         * tag field */
        avio_wb32(pb, 1);
        ffio_wfourcc(pb, "mdat");
        avio_wb64(pb, mov->mdat_size + 16);
    }
}

static int mov_write_trailer(AVFormatContext *s)
{
    MOVMuxContext *mov = s->priv_data;
    AVIOContext *pb = s->pb;
    int res = 0;
    int i;
    int64_t moov_pos;

    if (mov->flush_error)
        return mov->flush_error;

    /*
     * Before actually writing the trailer, make sure that there are no
     * dangling subtitles, that need a terminating sample.
     */
    for (i = 0; i < mov->nb_tracks; i++) {
        MOVTrack *trk = &mov->tracks[i];
        if (trk->par->codec_id == AV_CODEC_ID_MOV_TEXT &&
            !trk->last_sample_is_subtitle_end) {
            int64_t end = trk->start_dts != AV_NOPTS_VALUE
                ? av_sat_add64(trk->start_dts, trk->track_duration)
                : trk->track_duration;
            if (trk->dts_shift != AV_NOPTS_VALUE)
                end = av_sat_sub64(end, trk->dts_shift);
            if ((res = mov_write_subtitle_end_packet(s, i, end)) < 0)
                return res;
            trk->last_sample_is_subtitle_end = 1;
        }
    }

    // Check if we have any tracks that require squashing.
    // In that case, we'll have to write the packet here.
    if ((res = mov_write_squashed_packets(s)) < 0)
        return res;

    // If there were no chapters when the header was written, but there
    // are chapters now, write them in the trailer.  This only works
    // when we are not doing fragments.
    if (!mov->chapter_track && !(mov->flags & FF_MOV_FLAG_FRAGMENT)) {
        if (mov->mode & (MODE_MP4|MODE_MOV|MODE_IPOD) && s->nb_chapters) {
            mov->chapter_track = mov->nb_tracks++;
            if ((res = mov_create_chapter_track(s, mov->chapter_track)) < 0)
                return res;
        }
    }

    if (!(mov->flags & FF_MOV_FLAG_FRAGMENT) ||
        mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED) {
        if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED) {
            if ((res = mov_auto_flush_fragment(s, 1)) < 0)
                return res;
            mov->mdat_size = avio_tell(pb) - mov->mdat_pos - 8;
            for (i = 0; i < mov->nb_tracks; i++) {
                MOVTrack *track = &mov->tracks[i];
                track->data_offset = 0;
                av_free(track->cluster);
                track->cluster = track->cluster_written;
                track->entry   = track->entry_written;
                track->cluster_written = NULL;
                track->entry_written   = 0;
                track->chunkCount = 0; // Force build_chunks to rebuild the list of chunks
            }
            // Clear the empty_moov flag, as we do want the moov to include
            // all the samples at this point.
            mov->flags &= ~FF_MOV_FLAG_EMPTY_MOOV;
        } else {
            mov_align_video_start(mov);
        }

        moov_pos = avio_tell(pb);

        if (!(mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED))
            mov_write_mdat_size(s);

        avio_seek(pb, mov->reserved_moov_size > 0 ? mov->reserved_header_pos : moov_pos, SEEK_SET);

        if (mov->flags & FF_MOV_FLAG_FASTSTART) {
            av_log(s, AV_LOG_INFO, "Starting second pass: moving the moov atom to the beginning of the file\n");
            res = shift_data(s);
            if (res < 0)
                return res;
            avio_seek(pb, mov->reserved_header_pos, SEEK_SET);
            if ((res = mov_write_moov_tag(pb, mov, s)) < 0)
                return res;
        } else if (mov->reserved_moov_size > 0) {
            int64_t size;
            if ((res = mov_write_moov_tag(pb, mov, s)) < 0)
                return res;
            size = mov->reserved_moov_size - (avio_tell(pb) - mov->reserved_header_pos);
            if (size < 8){
                av_log(s, AV_LOG_ERROR, "reserved_moov_size is too small, needed %"PRId64" additional\n", 8-size);
                return AVERROR(EINVAL);
            }
            avio_wb32(pb, size);
            ffio_wfourcc(pb, "free");
            ffio_fill(pb, 0, size - 8);
            avio_seek(pb, moov_pos, SEEK_SET);
        } else {
            if ((res = mov_write_moov_tag(pb, mov, s)) < 0)
                return res;
        }

        if (mov->flags & FF_MOV_FLAG_HYBRID_FRAGMENTED) {
            // With hybrid fragmentation, only write the mdat size (hiding
            // the original moov and all the fragments within the mdat)
            // after we've successfully written the complete moov, to avoid
            // risk for an unreadable file if writing the final moov fails.
            mov_write_mdat_size(s);
        }

        res = 0;
    } else {
        mov->writing_trailer = 1;
        if ((res = mov_auto_flush_fragment(s, 1)) < 0)
            return res;
        for (i = 0; i < mov->nb_tracks; i++)
           mov->tracks[i].data_offset = 0;
        if (mov->flags & FF_MOV_FLAG_GLOBAL_SIDX) {
            int64_t end;
            av_log(s, AV_LOG_INFO, "Starting second pass: inserting sidx atoms\n");
            res = shift_data(s);
            if (res < 0)
                return res;
            end = avio_tell(pb);
            avio_seek(pb, mov->reserved_header_pos, SEEK_SET);
            if ((res = mov_write_sidx_tags(pb, mov, -1, 0)) < 0)
                return res;
            avio_seek(pb, end, SEEK_SET);
        }
        if (!(mov->flags & FF_MOV_FLAG_SKIP_TRAILER)) {
            avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_TRAILER);
            res = mov_write_mfra_tag(pb, mov);
            if (res < 0)
                return res;
        }
    }

    return res;
}

static int mov_check_bitstream(AVFormatContext *s, AVStream *st,
                               const AVPacket *pkt)
{
    int ret = 1;

    if (st->codecpar->codec_id == AV_CODEC_ID_AAC) {
        if (pkt->size > 2 && (AV_RB16(pkt->data) & 0xfff0) == 0xfff0)
            ret = ff_stream_add_bitstream_filter(st, "aac_adtstoasc", NULL);
    } else if (st->codecpar->codec_id == AV_CODEC_ID_VP9) {
        ret = ff_stream_add_bitstream_filter(st, "vp9_superframe", NULL);
    }

    return ret;
}

#if CONFIG_AVIF_MUXER
static int avif_write_trailer(AVFormatContext *s)
{
    AVIOContext *pb = s->pb;
    MOVMuxContext *mov = s->priv_data;
    MOVTrack *trk = &mov->tracks[0];
    int64_t pos_backup, extent_offsets[2];
    uint8_t *buf;
    int buf_size;

    if (mov->moov_written) return 0;

    /* Prefer the first in-band sequence header over extradata. */
    if (!trk->av1_depth) {
        avif_parse_color(trk, trk->extradata[0], trk->extradata_size[0]);
        if (!trk->av1_depth && !av_pix_fmt_desc_get(trk->par->format)->nb_components)
            return AVERROR_INVALIDDATA;
    }

    mov->is_animated_avif = s->streams[0]->nb_frames > 1;
    if (mov->is_animated_avif && mov->nb_streams > 1) {
        // For animated avif with alpha channel, we need to write a tref tag
        // with type "auxl".
        MovTag *tag = mov_add_tref_tag(mov, &mov->tracks[1], MKTAG('a', 'u', 'x', 'l'));
        if (!tag)
            return AVERROR(ENOMEM);

        int ret = mov_add_tref_id(mov, tag, 1);
        if (ret < 0)
            return ret;
    }
    mov_write_identification(pb, s);
    mov_write_meta_tag(pb, mov, s);

    if (mov->is_animated_avif) {
        int ret, moov_size = get_moov_size(s);
        if (moov_size < 0)
            return moov_size;
        for (int i = 0; i < mov->nb_tracks; i++)
            mov->tracks[i].data_offset = avio_tell(pb) + moov_size + 8;

        if ((ret = mov_write_moov_tag(pb, mov, s)) < 0)
            return ret;
    }

    buf_size = mov_get_dyn_buf(mov->mdat_buf, &buf);
    if (buf_size < 0)
        return buf_size;
    avio_wb32(pb, buf_size + 8);
    ffio_wfourcc(pb, "mdat");

    // The offset for the YUV planes is the starting position of mdat.
    extent_offsets[0] = avio_tell(pb);
    // The offset for alpha plane is YUV offset + YUV size.
    extent_offsets[1] = extent_offsets[0] + mov->avif_extent_length[0];

    avio_write(pb, buf, buf_size);

    // write extent offsets.
    pos_backup = avio_tell(pb);
    for (int i = 0; i < mov->nb_streams; i++) {
        if (extent_offsets[i] != (uint32_t)extent_offsets[i]) {
            av_log(s, AV_LOG_ERROR, "extent offset does not fit in 32 bits\n");
            return AVERROR_INVALIDDATA;
        }
        avio_seek(pb, mov->avif_extent_pos[i], SEEK_SET);
        avio_wb32(pb, extent_offsets[i]); /* rewrite offset */
    }
    avio_seek(pb, pos_backup, SEEK_SET);

    return 0;
}
#endif

#if CONFIG_TGP_MUXER || CONFIG_TG2_MUXER
static const AVCodecTag codec_3gp_tags[] = {
    { AV_CODEC_ID_H263,     MKTAG('s','2','6','3') },
    { AV_CODEC_ID_H264,     MKTAG('a','v','c','1') },
    { AV_CODEC_ID_MPEG4,    MKTAG('m','p','4','v') },
    { AV_CODEC_ID_AAC,      MKTAG('m','p','4','a') },
    { AV_CODEC_ID_AMR_NB,   MKTAG('s','a','m','r') },
    { AV_CODEC_ID_AMR_WB,   MKTAG('s','a','w','b') },
    { AV_CODEC_ID_MOV_TEXT, MKTAG('t','x','3','g') },
    { AV_CODEC_ID_NONE, 0 },
};
static const AVCodecTag *const codec_3gp_tags_list[] = { codec_3gp_tags, NULL };
#endif

#define MP4_ONLY_TAG_COUNT 3
static const AVCodecTag codec_mp4_tags[] = {
    /* PSP and ISMV skip these MP4-only entries. */
    { AV_CODEC_ID_FLAC,            MKTAG('f', 'L', 'a', 'C') },
    { AV_CODEC_ID_OPUS,            MKTAG('O', 'p', 'u', 's') },
    { AV_CODEC_ID_MP3,             MKTAG('.', 'm', 'p', '3') },
    { AV_CODEC_ID_MPEG4,           MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_H264,            MKTAG('a', 'v', 'c', '1') },
    { AV_CODEC_ID_H264,            MKTAG('a', 'v', 'c', '3') },
    { AV_CODEC_ID_HEVC,            MKTAG('h', 'e', 'v', '1') },
    { AV_CODEC_ID_HEVC,            MKTAG('h', 'v', 'c', '1') },
    { AV_CODEC_ID_HEVC,            MKTAG('d', 'v', 'h', '1') },
    { AV_CODEC_ID_VVC,             MKTAG('v', 'v', 'c', '1') },
    { AV_CODEC_ID_VVC,             MKTAG('v', 'v', 'i', '1') },
    { AV_CODEC_ID_EVC,             MKTAG('e', 'v', 'c', '1') },
    { AV_CODEC_ID_LCEVC,           MKTAG('l', 'v', 'c', '1') },
    { AV_CODEC_ID_APV,             MKTAG('a', 'p', 'v', '1') },
    { AV_CODEC_ID_MPEG2VIDEO,      MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_MPEG1VIDEO,      MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_MJPEG,           MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_PNG,             MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_JPEG2000,        MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_VC1,             MKTAG('v', 'c', '-', '1') },
    { AV_CODEC_ID_DIRAC,           MKTAG('d', 'r', 'a', 'c') },
    { AV_CODEC_ID_TSCC2,           MKTAG('m', 'p', '4', 'v') },
    { AV_CODEC_ID_VP9,             MKTAG('v', 'p', '0', '9') },
    { AV_CODEC_ID_AV1,             MKTAG('a', 'v', '0', '1') },
    { AV_CODEC_ID_AV1,             MKTAG('d', 'a', 'v', '1') },
    { AV_CODEC_ID_AAC,             MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_APPLE_APAC,      MKTAG('a', 'p', 'a', 'c') },
    { AV_CODEC_ID_ALAC,            MKTAG('a', 'l', 'a', 'c') },
    { AV_CODEC_ID_MP4ALS,          MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_MP3,             MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_MP2,             MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_AC3,             MKTAG('a', 'c', '-', '3') },
    { AV_CODEC_ID_EAC3,            MKTAG('e', 'c', '-', '3') },
    { AV_CODEC_ID_DTS,             MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_TRUEHD,          MKTAG('m', 'l', 'p', 'a') },
    { AV_CODEC_ID_VORBIS,          MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_QCELP,           MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_EVRC,            MKTAG('m', 'p', '4', 'a') },
    { AV_CODEC_ID_DVD_SUBTITLE,    MKTAG('m', 'p', '4', 's') },
    { AV_CODEC_ID_MOV_TEXT,        MKTAG('t', 'x', '3', 'g') },
    { AV_CODEC_ID_BIN_DATA,        MKTAG('g', 'p', 'm', 'd') },
    { AV_CODEC_ID_BIN_DATA,        MOV_MP4_DJMD_TAG          },
    { AV_CODEC_ID_BIN_DATA,        MOV_MP4_DBGI_TAG          },
    { AV_CODEC_ID_MPEGH_3D_AUDIO,  MKTAG('m', 'h', 'm', '1') },
    { AV_CODEC_ID_TTML,            MOV_MP4_TTML_TAG          },
    { AV_CODEC_ID_TTML,            MOV_ISMV_TTML_TAG         },
    { AV_CODEC_ID_FFV1,            MKTAG('F', 'F', 'V', '1') },

    /* ISO/IEC 23003-5 integer formats */
    { AV_CODEC_ID_PCM_S16BE,       MOV_MP4_IPCM_TAG          },
    { AV_CODEC_ID_PCM_S16LE,       MOV_MP4_IPCM_TAG          },
    { AV_CODEC_ID_PCM_S24BE,       MOV_MP4_IPCM_TAG          },
    { AV_CODEC_ID_PCM_S24LE,       MOV_MP4_IPCM_TAG          },
    { AV_CODEC_ID_PCM_S32BE,       MOV_MP4_IPCM_TAG          },
    { AV_CODEC_ID_PCM_S32LE,       MOV_MP4_IPCM_TAG          },
    /* ISO/IEC 23003-5 floating-point formats */
    { AV_CODEC_ID_PCM_F32BE,       MOV_MP4_FPCM_TAG          },
    { AV_CODEC_ID_PCM_F32LE,       MOV_MP4_FPCM_TAG          },
    { AV_CODEC_ID_PCM_F64BE,       MOV_MP4_FPCM_TAG          },
    { AV_CODEC_ID_PCM_F64LE,       MOV_MP4_FPCM_TAG          },

    { AV_CODEC_ID_AVS3,            MKTAG('a', 'v', 's', '3') },

    { AV_CODEC_ID_NONE,               0 },
};

static const AVCodecTag codec_ism_tags[] = {
    { AV_CODEC_ID_WMAV2       , MKTAG('w', 'm', 'a', ' ') },
    { AV_CODEC_ID_WMAPRO      , MKTAG('w', 'm', 'a', ' ') },
    { AV_CODEC_ID_TTML        , MOV_ISMV_TTML_TAG         },
    { AV_CODEC_ID_NONE        ,    0 },
};

static const AVCodecTag codec_ipod_tags[] = {
    { AV_CODEC_ID_H264,     MKTAG('a','v','c','1') },
    { AV_CODEC_ID_MPEG4,    MKTAG('m','p','4','v') },
    { AV_CODEC_ID_AAC,      MKTAG('m','p','4','a') },
    { AV_CODEC_ID_ALAC,     MKTAG('a','l','a','c') },
    { AV_CODEC_ID_AC3,      MKTAG('a','c','-','3') },
    { AV_CODEC_ID_MOV_TEXT, MKTAG('t','x','3','g') },
    { AV_CODEC_ID_MOV_TEXT, MKTAG('t','e','x','t') },
    { AV_CODEC_ID_NONE, 0 },
};

static const AVCodecTag codec_f4v_tags[] = {
    { AV_CODEC_ID_MP3,    MKTAG('.','m','p','3') },
    { AV_CODEC_ID_AAC,    MKTAG('m','p','4','a') },
    { AV_CODEC_ID_H264,   MKTAG('a','v','c','1') },
    { AV_CODEC_ID_VP6A,   MKTAG('V','P','6','A') },
    { AV_CODEC_ID_VP6F,   MKTAG('V','P','6','F') },
    { AV_CODEC_ID_NONE, 0 },
};

#if CONFIG_AVIF_MUXER

static const AVOption avif_options[] = {
    { "movie_timescale", "set movie timescale", offsetof(MOVMuxContext, movie_timescale), AV_OPT_TYPE_INT, {.i64 = MOV_TIMESCALE}, 1, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM},
    { "loop", "Number of times to loop animated AVIF: 0 - infinite loop", offsetof(MOVMuxContext, avif_loop_count), AV_OPT_TYPE_INT, {.i64 = 0}, 0, INT_MAX, AV_OPT_FLAG_ENCODING_PARAM, .unit = 0 },
    { NULL },
};
static const AVCodecTag codec_avif_tags[] = {
    { AV_CODEC_ID_AV1,     MKTAG('a','v','0','1') },
    { AV_CODEC_ID_NONE, 0 },
};
static const AVCodecTag *const codec_avif_tags_list[] = { codec_avif_tags, NULL };

static const AVClass mov_avif_muxer_class = {
    .class_name = "avif muxer",
    .item_name  = av_default_item_name,
    .option     = avif_options,
    .version    = LIBAVUTIL_VERSION_INT,
};
#endif

#if CONFIG_MOV_MUXER
const FFOutputFormat ff_mov_muxer = {
    .p.name            = "mov",
    .p.long_name       = NULL_IF_CONFIG_SMALL("QuickTime / MOV"),
    .p.extensions      = "mov",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AAC,
    .p.video_codec     = CONFIG_LIBX264_ENCODER ?
                         AV_CODEC_ID_H264 : AV_CODEC_ID_MPEG4,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE | AVFMT_VARIABLE_FPS,
    .p.codec_tag       = (const AVCodecTag* const []){
        ff_codec_movvideo_tags, ff_codec_movaudio_tags, ff_codec_movsubtitle_tags, 0
    },
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_TGP_MUXER
const FFOutputFormat ff_tgp_muxer = {
    .p.name            = "3gp",
    .p.long_name       = NULL_IF_CONFIG_SMALL("3GP (3GPP file format)"),
    .p.extensions      = "3gp",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AMR_NB,
    .p.video_codec     = AV_CODEC_ID_H263,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE,
    .p.codec_tag       = codec_3gp_tags_list,
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_MP4_MUXER
const FFOutputFormat ff_mp4_muxer = {
    .p.name            = "mp4",
    .p.long_name       = NULL_IF_CONFIG_SMALL("MP4 (MPEG-4 Part 14)"),
    .p.mime_type       = "video/mp4",
    .p.extensions      = "mp4",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AAC,
    .p.video_codec     = CONFIG_LIBX264_ENCODER ?
                         AV_CODEC_ID_H264 : AV_CODEC_ID_MPEG4,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE | AVFMT_VARIABLE_FPS,
    .p.codec_tag       = (const AVCodecTag* const []){ codec_mp4_tags, NULL },
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_PSP_MUXER
const FFOutputFormat ff_psp_muxer = {
    .p.name            = "psp",
    .p.long_name       = NULL_IF_CONFIG_SMALL("PSP MP4 (MPEG-4 Part 14)"),
    .p.extensions      = "mp4,psp",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AAC,
    .p.video_codec     = CONFIG_LIBX264_ENCODER ?
                         AV_CODEC_ID_H264 : AV_CODEC_ID_MPEG4,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE,
    .p.codec_tag       = (const AVCodecTag* const []){
        codec_mp4_tags + MP4_ONLY_TAG_COUNT, NULL },
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_TG2_MUXER
const FFOutputFormat ff_tg2_muxer = {
    .p.name            = "3g2",
    .p.long_name       = NULL_IF_CONFIG_SMALL("3GP2 (3GPP2 file format)"),
    .p.extensions      = "3g2",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AMR_NB,
    .p.video_codec     = AV_CODEC_ID_H263,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE,
    .p.codec_tag       = codec_3gp_tags_list,
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_IPOD_MUXER
const FFOutputFormat ff_ipod_muxer = {
    .p.name            = "ipod",
    .p.long_name       = NULL_IF_CONFIG_SMALL("iPod H.264 MP4 (MPEG-4 Part 14)"),
    .p.mime_type       = "video/mp4",
    .p.extensions      = "m4v,m4a,m4b",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AAC,
    .p.video_codec     = AV_CODEC_ID_H264,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE,
    .p.codec_tag       = (const AVCodecTag* const []){ codec_ipod_tags, 0 },
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_ISMV_MUXER
const FFOutputFormat ff_ismv_muxer = {
    .p.name            = "ismv",
    .p.long_name       = NULL_IF_CONFIG_SMALL("ISMV/ISMA (Smooth Streaming)"),
    .p.mime_type       = "video/mp4",
    .p.extensions      = "ismv,isma",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AAC,
    .p.video_codec     = AV_CODEC_ID_H264,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER | AVFMT_TS_NEGATIVE,
    .p.codec_tag       = (const AVCodecTag* const []){
        codec_mp4_tags + MP4_ONLY_TAG_COUNT, codec_ism_tags, NULL },
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_F4V_MUXER
const FFOutputFormat ff_f4v_muxer = {
    .p.name            = "f4v",
    .p.long_name       = NULL_IF_CONFIG_SMALL("F4V Adobe Flash Video"),
    .p.mime_type       = "application/f4v",
    .p.extensions      = "f4v",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_AAC,
    .p.video_codec     = AV_CODEC_ID_H264,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = mov_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER,
    .p.codec_tag       = (const AVCodecTag* const []){ codec_f4v_tags, 0 },
    .check_bitstream   = mov_check_bitstream,
    .p.priv_class      = &mov_isobmff_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
#if CONFIG_AVIF_MUXER
const FFOutputFormat ff_avif_muxer = {
    .p.name            = "avif",
    .p.long_name       = NULL_IF_CONFIG_SMALL("AVIF"),
    .p.mime_type       = "image/avif",
    .p.extensions      = "avif",
    .priv_data_size    = sizeof(MOVMuxContext),
    .p.video_codec     = AV_CODEC_ID_AV1,
    .init              = mov_init,
    .write_header      = mov_write_header,
    .write_packet      = mov_write_packet,
    .write_trailer     = avif_write_trailer,
    .deinit            = mov_free,
    .p.flags           = AVFMT_GLOBALHEADER,
    .p.codec_tag       = codec_avif_tags_list,
    .p.priv_class      = &mov_avif_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH,
};
#endif
