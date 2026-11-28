/*
 * Core Audio Format muxer
 * Copyright (c) 2011 Carl Eugen Hoyos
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

#include <stdint.h>

#include "avformat.h"
#include "caf.h"
#include "isom.h"
#include "libavcodec/flac.h"
#include "avio_internal.h"
#include "internal.h"
#include "mux.h"
#include "libavutil/intfloat.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/dict.h"
#include "libavutil/mem.h"
#include "libavcodec/opus/tab.h"

#define FRAME_SIZE_OFFSET 40

typedef struct {
    int64_t data;
    int64_t total_duration;
    int64_t packets;
    uint32_t frame_size;
    uint32_t max_frame_size; /* largest block the FLAC STREAMINFO allows */
    uint32_t priming;
    int64_t end_discard;

    uint8_t *pakt_buf;
    unsigned pakt_buf_size;
    unsigned pakt_buf_alloc_size;
} CAFContext;

static uint32_t codec_flags(enum AVCodecID codec_id, int depth) {
    switch (codec_id) {
    case AV_CODEC_ID_ALAC:
    case AV_CODEC_ID_FLAC: {
        static const uint8_t lossless_flags[] = {
            [16] = 1, [20] = 2, [24] = 3, [32] = 4,
        };

        return (unsigned)depth < FF_ARRAY_ELEMS(lossless_flags) ? lossless_flags[depth] : 0;
    }
    case AV_CODEC_ID_PCM_F32BE:
    case AV_CODEC_ID_PCM_F64BE:
        return 1; //< kCAFLinearPCMFormatFlagIsFloat
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S24LE:
    case AV_CODEC_ID_PCM_S32LE:
        return 2; //< kCAFLinearPCMFormatFlagIsLittleEndian
    case AV_CODEC_ID_PCM_F32LE:
    case AV_CODEC_ID_PCM_F64LE:
        return 3; //< kCAFLinearPCMFormatFlagIsFloat | kCAFLinearPCMFormatFlagIsLittleEndian
    default:
        return 0;
    }
}

static uint32_t samples_per_packet(const AVCodecParameters *par) {
    enum AVCodecID codec_id = par->codec_id;
    int channels = par->ch_layout.nb_channels, block_align = par->block_align;
    int frame_size = par->frame_size, sample_rate = par->sample_rate;

    switch (codec_id) {
    case AV_CODEC_ID_PCM_S8:
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S16BE:
    case AV_CODEC_ID_PCM_S24LE:
    case AV_CODEC_ID_PCM_S24BE:
    case AV_CODEC_ID_PCM_S32LE:
    case AV_CODEC_ID_PCM_S32BE:
    case AV_CODEC_ID_PCM_F32LE:
    case AV_CODEC_ID_PCM_F32BE:
    case AV_CODEC_ID_PCM_F64LE:
    case AV_CODEC_ID_PCM_F64BE:
    case AV_CODEC_ID_PCM_ALAW:
    case AV_CODEC_ID_PCM_MULAW:
        return 1;
    case AV_CODEC_ID_MACE3:
    case AV_CODEC_ID_MACE6:
        return 6;
    case AV_CODEC_ID_ADPCM_IMA_QT:
        return 64;
    case AV_CODEC_ID_AMR_NB:
    case AV_CODEC_ID_GSM:
    case AV_CODEC_ID_ILBC:
    case AV_CODEC_ID_QCELP:
        return 160;
    case AV_CODEC_ID_AMR_WB:
    case AV_CODEC_ID_GSM_MS:
        return 320;
    case AV_CODEC_ID_MP1:
        return 384;
    case AV_CODEC_ID_OPUS:
        return frame_size * OPUS_TIMESTAMP_RATE / sample_rate;
    case AV_CODEC_ID_MP2:
    case AV_CODEC_ID_MP3:
        return 1152;
    case AV_CODEC_ID_AC3:
        return 1536;
    case AV_CODEC_ID_QDM2:
    case AV_CODEC_ID_QDMC:
        return 2048 * channels;
    case AV_CODEC_ID_ALAC:
        return par->extradata_size >= 16 ? AV_RB32(par->extradata + 12) : 4096;
    case AV_CODEC_ID_ADPCM_IMA_WAV:
        return (block_align - 4 * channels) * 8 / (4 * channels) + 1;
    case AV_CODEC_ID_ADPCM_MS:
        return (block_align - 7 * channels) * 2 / channels + 2;
    default:
        return 0;
    }
}

static int caf_write_init(struct AVFormatContext *s)
{
    CAFContext *caf = s->priv_data;
    AVCodecParameters *par = s->streams[0]->codecpar;
    unsigned int codec_tag = ff_codec_get_tag(ff_codec_caf_tags, par->codec_id);

    switch (par->codec_id) {
    case AV_CODEC_ID_AAC:
    case AV_CODEC_ID_OPUS:
        av_log(s, AV_LOG_ERROR, "muxing codec currently unsupported\n");
        return AVERROR_PATCHWELCOME;
    }

    if (par->codec_id == AV_CODEC_ID_OPUS && par->ch_layout.nb_channels > 2) {
        av_log(s, AV_LOG_ERROR, "Only mono and stereo are supported for Opus\n");
        return AVERROR_INVALIDDATA;
    }

    if (!codec_tag) {
        av_log(s, AV_LOG_ERROR, "unsupported codec\n");
        return AVERROR_INVALIDDATA;
    }

    caf->end_discard = -1;
    /* AMR-WB trim and packet duration are both measured in sample frames. */
    if (par->codec_id == AV_CODEC_ID_AMR_WB)
        avpriv_set_pts_info(s->streams[0], 64, 1, par->sample_rate);

    // if either block_align or frame_size are 0, we need to check that the output
    // is seekable. Postpone reporting init as complete until caf_write_header()
    if (!par->block_align || !par->frame_size)
        return 1;

    return 0;
}

static int caf_write_header(AVFormatContext *s)
{
    AVIOContext *pb = s->pb;
    AVCodecParameters *par = s->streams[0]->codecpar;
    CAFContext *caf = s->priv_data;
    const AVDictionaryEntry *t = NULL;
    unsigned int codec_tag = ff_codec_get_tag(ff_codec_caf_tags, par->codec_id);
    int64_t chunk_size = 0;
    int sample_rate = par->sample_rate;
    int depth = par->bits_per_raw_sample;
    const uint8_t *streaminfo = NULL;

    if (!par->block_align && !(pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(s, AV_LOG_ERROR, "Muxing variable packet size not supported on non seekable output\n");
        return AVERROR_INVALIDDATA;
    }

    caf->frame_size = par->frame_size;
    if (par->codec_id != AV_CODEC_ID_MP3 || caf->frame_size != 576)
        caf->frame_size = samples_per_packet(par);

    if (!caf->frame_size && !(pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(s, AV_LOG_ERROR, "Muxing variable frame size not supported on non seekable output\n");
        return AVERROR_INVALIDDATA;
    }

    caf->priming = par->initial_padding;
    if (par->codec_id == AV_CODEC_ID_OPUS)
        sample_rate = OPUS_TIMESTAMP_RATE;
    if (par->codec_id == AV_CODEC_ID_ALAC && !depth && par->extradata_size >= 36)
        depth = par->extradata[17]; /* ALACSpecificConfig.bitDepth */
    if (par->codec_id == AV_CODEC_ID_FLAC && par->extradata_size) {
        streaminfo = ff_isom_flac_streaminfo(par->extradata, par->extradata_size);
        if (!streaminfo)
            return AVERROR_INVALIDDATA;
        if (!depth)
            depth = ((AV_RB16(streaminfo + 12) >> 4) & 31) + 1;
        caf->max_frame_size = AV_RB16(streaminfo + 2);
        if (!par->block_align && AV_RB16(streaminfo) == caf->max_frame_size)
            caf->frame_size = caf->max_frame_size;
    }

    ffio_wfourcc(pb, "caff"); //< mFileType
    avio_wb16(pb, 1);         //< mFileVersion
    avio_wb16(pb, 0);         //< mFileFlags

    ffio_wfourcc(pb, "desc");                         //< Audio Description chunk
    avio_wb64(pb, 32);                                //< mChunkSize
    avio_wb64(pb, av_double2int(sample_rate));        //< mSampleRate
    avio_wl32(pb, codec_tag);                         //< mFormatID
    avio_wb32(pb, codec_flags(par->codec_id, depth)); //< mFormatFlags
    avio_wb32(pb, par->block_align);                  //< mBytesPerPacket
    avio_wb32(pb, caf->frame_size);                   //< mFramesPerPacket
    avio_wb32(pb, par->ch_layout.nb_channels);        //< mChannelsPerFrame
    avio_wb32(pb, av_get_bits_per_sample(par->codec_id)); //< mBitsPerChannel

    if (par->ch_layout.order == AV_CHANNEL_ORDER_NATIVE) {
        ffio_wfourcc(pb, "chan");
        avio_wb64(pb, 12);
        ff_mov_write_chan(pb, par->ch_layout.u.mask);
    }

    if (streaminfo) {
        ffio_wfourcc(pb, "kuki");
        avio_wb64(pb, 16 + FLAC_STREAMINFO_SIZE);
        ff_isom_write_dfla(pb, streaminfo);
    } else if (par->codec_id == AV_CODEC_ID_ALAC) {
        ffio_wfourcc(pb, "kuki");
        avio_wb64(pb, 12 + par->extradata_size);
        avio_write(pb, "\0\0\0\14frmaalac", 12);
        avio_write(pb, par->extradata, par->extradata_size);
    } else if (par->codec_id == AV_CODEC_ID_AMR_NB ||
               par->codec_id == AV_CODEC_ID_AMR_WB) {
        ffio_wfourcc(pb, "kuki");
        avio_wb64(pb, 12 + FF_AMR_CONFIG_ATOM_SIZE);
        avio_write(pb, "\0\0\0\14frma", 8);
        avio_wl32(pb, codec_tag);
        ff_amr_write_config_atom(pb, par->codec_id, 1);
    } else if (par->codec_id == AV_CODEC_ID_QDM2 || par->codec_id == AV_CODEC_ID_QDMC) {
        ffio_wfourcc(pb, "kuki");
        avio_wb64(pb, par->extradata_size);
        avio_write(pb, par->extradata, par->extradata_size);
    }

    ff_standardize_creation_time(s);
    if (av_dict_count(s->metadata)) {
        ffio_wfourcc(pb, "info"); //< Information chunk
        while ((t = av_dict_iterate(s->metadata, t))) {
            chunk_size += strlen(t->key) + strlen(t->value) + 2;
        }
        avio_wb64(pb, chunk_size + 4);
        avio_wb32(pb, av_dict_count(s->metadata));
        t = NULL;
        while ((t = av_dict_iterate(s->metadata, t))) {
            avio_put_str(pb, t->key);
            avio_put_str(pb, t->value);
        }
    }

    ffio_wfourcc(pb, "data"); //< Audio Data chunk
    caf->data = avio_tell(pb);
    avio_wb64(pb, -1);        //< mChunkSize
    avio_wb32(pb, 0);         //< mEditCount

    return 0;
}

static uint8_t *put_variable_length_num(uint8_t *buf, uint32_t num)
{
    for (int j = 4; j > 0; j--) {
        unsigned top = num >> j * 7;
        if (top)
            *(buf++) = top | 128;
    }
    *(buf++) = num & 127;
    return buf;
}

static int caf_write_packet(AVFormatContext *s, AVPacket *pkt)
{
    CAFContext *caf = s->priv_data;
    AVStream *const st = s->streams[0];
    AVCodecParameters *par = st->codecpar;
    int64_t duration = pkt->duration;
    int64_t end_discard = -1;
    uint32_t start_skip = 0;

    if (par->codec_id == AV_CODEC_ID_AMR_WB) {
        const AVPacketSideData *sd;
        int ret = ff_amr_check_frame_block(par->codec_id, pkt->data, pkt->size,
                                           par->ch_layout.nb_channels);
        if (ret < 0) {
            av_log(s, AV_LOG_ERROR, "AMR packets must contain one complete frame per channel\n");
            return ret;
        }
        if (par->block_align && pkt->size != par->block_align) {
            av_log(s, AV_LOG_ERROR, "AMR packet size does not match the block alignment\n");
            return AVERROR_INVALIDDATA;
        }

        sd = av_packet_side_data_get(pkt->side_data, pkt->side_data_elems,
                                     AV_PKT_DATA_SKIP_SAMPLES);
        if (sd && sd->size >= 10) {
            end_discard = AV_RL32(sd->data + 4);
            if (end_discard >= caf->frame_size) {
                av_log(s, AV_LOG_ERROR, "AMR end discard must leave samples in the packet\n");
                return AVERROR_INVALIDDATA;
            }
            start_skip = AV_RL32(sd->data);
        }

        /* Only the final AMR frame block can carry tail padding. */
        duration = caf->frame_size;
        if (end_discard >= 0) {
            duration -= end_discard;
        } else if (pkt->duration > 0 && pkt->duration < caf->frame_size) {
            /* Without an explicit discard count, duration is only an estimate:
             * stream-copy rescaling may already have rounded the endpoint. */
            duration = pkt->duration;
        }
    } else if (ff_mov_has_variable_frame_size(par->codec_id)) {
        const AVPacketSideData *sd = av_packet_side_data_get(pkt->side_data, pkt->side_data_elems,
                                                            AV_PKT_DATA_SKIP_SAMPLES);
        /* A short final block can occupy a full slot in the source. */
        int64_t coded = ff_mov_packet_samples(par, pkt, NULL);
        int64_t skip;

        if (!pkt->size)
            return 0;
        if (coded > 0)
            duration = coded;
        if (caf->max_frame_size && duration > caf->max_frame_size) {
            av_log(s, AV_LOG_ERROR, "Audio block exceeds the declared frame size\n");
            return AVERROR_INVALIDDATA;
        }
        if (sd && sd->size >= 10) {
            start_skip  = AV_RL32(sd->data);
            end_discard = AV_RL32(sd->data + 4);
        }
        if (end_discard > duration) {
            /* Decoders do the same. */
            av_log(s, AV_LOG_WARNING, "Ignoring an end discard longer than the packet\n");
            end_discard = 0;
        }
        if (!caf->packets) {
            if (start_skip)
                caf->priming = start_skip;
            /* If no audio follows, this makes the trailer fail. */
            caf->end_discard = end_discard;
        }
        /* Drop a block that the remaining priming and the discard cover:
         * the remainder must be shorter than a packet. */
        skip = av_clip64(caf->priming - caf->total_duration, 0, duration);
        if (end_discard > 0 && skip + end_discard >= duration) {
            caf->priming -= skip;
            return 0;
        }
    } else if (duration == caf->frame_size) {
        const AVPacketSideData *sd = av_packet_side_data_get(pkt->side_data, pkt->side_data_elems,
                                                            AV_PKT_DATA_SKIP_SAMPLES);
        /* A full-length packet carries its end trim as side data. */
        if (sd && sd->size >= 10 && AV_RL32(sd->data + 4) < duration)
            end_discard = AV_RL32(sd->data + 4);
    }

    if (!par->block_align || !caf->frame_size) {
#if SIZE_MAX - 10 < UINT_MAX
        if (caf->pakt_buf_size > SIZE_MAX - 10)
            return AVERROR(ERANGE);
#endif
        uint8_t *pakt_buf = av_fast_realloc(caf->pakt_buf, &caf->pakt_buf_alloc_size,
                                            caf->pakt_buf_size + (size_t)10);
        if (!pakt_buf)
            return AVERROR(ENOMEM);
        caf->pakt_buf = pakt_buf;
        pakt_buf += caf->pakt_buf_size;

        if (!par->block_align)
            pakt_buf = put_variable_length_num(pakt_buf, pkt->size);
        if (!caf->frame_size)
            pakt_buf = put_variable_length_num(pakt_buf, duration);
        caf->pakt_buf_size = pakt_buf - caf->pakt_buf;
    }

    if (par->codec_id == AV_CODEC_ID_AMR_WB) {
        if (caf->end_discard > 0)
            av_log(s, AV_LOG_WARNING, "Ignoring the end discard of a packet before the last one\n");
        if (!st->nb_frames)
            caf->priming = start_skip;
        else if (start_skip)
            av_log(s, AV_LOG_WARNING, "Ignoring the start skip of a packet after the first one\n");
        caf->total_duration = st->nb_frames * caf->frame_size + duration;
        caf->end_discard    = end_discard;
    } else {
        caf->end_discard = end_discard;
        /* Only the final block can be short. */
        if (ff_mov_has_variable_frame_size(par->codec_id) && caf->frame_size)
            caf->total_duration = caf->packets * caf->frame_size;
        caf->total_duration += duration;
    }

    caf->packets++;
    avio_write(s->pb, pkt->data, pkt->size);
    return 0;
}

static int caf_write_trailer(AVFormatContext *s)
{
    CAFContext *caf = s->priv_data;
    AVIOContext *pb = s->pb;
    AVStream *st = s->streams[0];
    AVCodecParameters *par = st->codecpar;
    uint32_t priming = par->initial_padding;
    int64_t valid_frames = caf->frame_size ? caf->packets * caf->frame_size : caf->total_duration;
    int64_t padding = 0;

    if (par->codec_id == AV_CODEC_ID_AMR_WB) {
        int64_t frames = st->nb_frames * caf->frame_size;

        /* Skip-samples side data may carry only the leading trim. */
        if (caf->end_discard <= 0 && par->trailing_padding) {
            if (par->trailing_padding < 0 || par->trailing_padding >= caf->frame_size ||
                par->trailing_padding > frames) {
                av_log(s, AV_LOG_ERROR, "AMR end discard must leave samples in the packet\n");
                return AVERROR(EINVAL);
            }
            caf->total_duration = frames - par->trailing_padding;
        }
        if (caf->priming)
            priming = caf->priming;
        if (priming > INT32_MAX || (priming && priming >= caf->total_duration)) {
            av_log(s, AV_LOG_ERROR, "AMR priming must fit in the packet table and leave valid samples\n");
            return AVERROR(EINVAL);
        }
        if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) &&
            (priming || caf->total_duration < frames)) {
            av_log(s, AV_LOG_ERROR, "AMR padding requires a seekable output\n");
            return AVERROR(EINVAL);
        }
    } else if (ff_mov_has_variable_frame_size(par->codec_id)) {
        int64_t remainder;

        padding   = caf->end_discard > 0 ? caf->end_discard : par->trailing_padding;
        remainder = valid_frames - caf->total_duration + padding;
        priming   = caf->priming;
        if (priming > INT32_MAX || remainder < 0 || remainder > INT32_MAX ||
            (caf->frame_size && remainder >= caf->frame_size) ||
            ((priming || remainder) && priming + remainder >= valid_frames)) {
            av_log(s, AV_LOG_ERROR, "Invalid CAF priming or remainder\n");
            return AVERROR(EINVAL);
        }
        /* A short final block already omits its unused frames. */
        if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) && (priming || padding)) {
            av_log(s, AV_LOG_ERROR, "Padding requires a seekable output\n");
            return AVERROR(EINVAL);
        }
    } else if (caf->end_discard > 0) {
        padding = caf->end_discard;
    }

    if (pb->seekable & AVIO_SEEKABLE_NORMAL) {
        int64_t file_size = avio_tell(pb);
        int64_t packets = (!par->block_align || !caf->frame_size) ? caf->packets : 0;
        unsigned remainder_frames = padding + (valid_frames > caf->total_duration
                                  ? valid_frames - caf->total_duration : 0);

        avio_seek(pb, caf->data, SEEK_SET);
        avio_wb64(pb, file_size - caf->data - 8);

        if (!par->block_align || !caf->frame_size || priming || remainder_frames) {
            valid_frames -= priming;
            valid_frames -= remainder_frames;

            avio_seek(pb, file_size, SEEK_SET);
            ffio_wfourcc(pb, "pakt");
            avio_wb64(pb, 24ULL + caf->pakt_buf_size); // size
            avio_wb64(pb, packets); ///< mNumberPackets
            avio_wb64(pb, valid_frames); ///< mNumberValidFrames
            avio_wb32(pb, priming); ///< mPrimingFrames
            avio_wb32(pb, remainder_frames); ///< mRemainderFrames
            avio_write(pb, caf->pakt_buf, caf->pakt_buf_size);
        }
    }

    return 0;
}

static void caf_write_deinit(AVFormatContext *s)
{
    CAFContext *caf = s->priv_data;

    av_freep(&caf->pakt_buf);
}

const FFOutputFormat ff_caf_muxer = {
    .p.name         = "caf",
    .p.long_name    = NULL_IF_CONFIG_SMALL("Apple CAF (Core Audio Format)"),
    .p.mime_type    = "audio/x-caf",
    .p.extensions   = "caf",
    .priv_data_size = sizeof(CAFContext),
    .p.audio_codec  = AV_CODEC_ID_PCM_S16BE,
    .p.video_codec  = AV_CODEC_ID_NONE,
    .p.subtitle_codec = AV_CODEC_ID_NONE,
    .flags_internal   = FF_OFMT_FLAG_MAX_ONE_OF_EACH,
    .init           = caf_write_init,
    .write_header   = caf_write_header,
    .write_packet   = caf_write_packet,
    .write_trailer  = caf_write_trailer,
    .deinit         = caf_write_deinit,
    .p.codec_tag    = ff_caf_codec_tags_list,
};
