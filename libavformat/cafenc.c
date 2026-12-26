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
#include "riff.h"
#include "libavutil/intfloat.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/dict.h"
#include "libavutil/mem.h"
#include "libavcodec/opus/tab.h"

#define FRAME_SIZE_OFFSET 40

typedef struct {
    int64_t data;
    int64_t total_duration; ///< coded samples, trimmed ones included
    int64_t packets;
    uint32_t frame_size;
    int64_t priming;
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

static int caf_write_init(struct AVFormatContext *s)
{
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

    // if either block_align or frame_size are 0, we need to check that the output
    // is seekable. Postpone reporting init as complete until caf_write_header()
    if (!par->block_align || !par->frame_size)
        return 1;

    return 0;
}

static void write_desc(AVIOContext *pb, const AVCodecParameters *par,
                       int sample_rate, int depth, uint32_t frame_size)
{
    avio_wb64(pb, av_double2int(sample_rate));        //< mSampleRate
    avio_wl32(pb, ff_codec_get_tag(ff_codec_caf_tags, par->codec_id)); //< mFormatID
    avio_wb32(pb, codec_flags(par->codec_id, depth)); //< mFormatFlags
    avio_wb32(pb, par->block_align);                  //< mBytesPerPacket
    avio_wb32(pb, frame_size);                        //< mFramesPerPacket
    avio_wb32(pb, par->ch_layout.nb_channels);        //< mChannelsPerFrame
    avio_wb32(pb, av_get_exact_bits_per_sample(par->codec_id)); //< mBitsPerChannel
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

    caf->frame_size = ff_mov_packet_samples(par, NULL, NULL);
    if (par->codec_id == AV_CODEC_ID_FLAC && par->extradata_size) {
        streaminfo = ff_isom_flac_streaminfo(par->extradata, par->extradata_size);
        if (!streaminfo)
            return AVERROR_INVALIDDATA;
        if (!depth)
            depth = ((AV_RB16(streaminfo + 12) >> 4) & 31) + 1;
    }

    if (!par->block_align && !(pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(s, AV_LOG_ERROR, "Muxing variable packet size not supported on non seekable output\n");
        return AVERROR_INVALIDDATA;
    }

    if (!caf->frame_size && !(pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(s, AV_LOG_ERROR, "Muxing variable frame size not supported on non seekable output\n");
        return AVERROR_INVALIDDATA;
    }

    if (par->codec_id == AV_CODEC_ID_OPUS)
        sample_rate = OPUS_TIMESTAMP_RATE;
    if (par->codec_id == AV_CODEC_ID_ALAC && !depth && par->extradata_size >= 36)
        depth = par->extradata[17]; /* ALACSpecificConfig.bitDepth */

    ffio_wfourcc(pb, "caff"); //< mFileType
    avio_wb16(pb, 1);         //< mFileVersion
    avio_wb16(pb, 0);         //< mFileFlags

    ffio_wfourcc(pb, "desc");                         //< Audio Description chunk
    avio_wb64(pb, 32);                                //< mChunkSize
    write_desc(pb, par, sample_rate, depth, caf->frame_size);

    if (streaminfo && !caf->frame_size) {
        /* Apple's decoder takes the maximum block size from the format list. */
        ffio_wfourcc(pb, "ldsc");
        avio_wb64(pb, 36);
        write_desc(pb, par, sample_rate, depth, AV_RB16(streaminfo + 2));
        avio_wb32(pb, 0xFFFF0000 | par->ch_layout.nb_channels); //< kAudioChannelLayoutTag_Unknown
    }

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
    } else if (par->codec_id == AV_CODEC_ID_ADPCM_MS ||
               par->codec_id == AV_CODEC_ID_ADPCM_IMA_WAV) {
        AVCodecParameters wav = *par;
        /* WAVEFORMATEX and its extradata, 2 bytes for IMA WAV */
        int size = 18 + (par->codec_id == AV_CODEC_ID_ADPCM_IMA_WAV ? 2 : FFALIGN(par->extradata_size, 2));

        wav.codec_tag = ff_codec_get_tag(ff_codec_wav_tags, par->codec_id);
        ffio_wfourcc(pb, "kuki");
        avio_wb64(pb, size + 28);
        avio_write(pb, "\0\0\0\14frma", 8);
        avio_wl32(pb, codec_tag);
        avio_wb32(pb, size + 8);
        avio_wl32(pb, codec_tag);
        if (ff_put_wav_header(s, pb, &wav, FF_PUT_WAV_HEADER_SKIP_EXTENSIBLE) != size)
            return AVERROR_INVALIDDATA;
        avio_wb32(pb, 8); /* terminator atom */
        avio_wb32(pb, 0);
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
    AVRational sample_tb = { 1, par->sample_rate };
    int64_t packets = 1, samples, discard = 0;
    size_t skip_size;
    const uint8_t *skip = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &skip_size);

    if (!pkt->size)
        return 0;
    if (skip && skip_size < 10)
        skip = NULL;

    if (par->block_align)
        packets = (pkt->size + (int64_t)par->block_align - 1) / par->block_align;
    samples = ff_mov_packet_samples(par, pkt, NULL);
    if (!samples && !caf->frame_size)
        samples = av_rescale_q(pkt->duration, st->time_base, sample_tb);
    if (samples <= 0 || caf->frame_size && samples > packets * caf->frame_size) {
        av_log(s, AV_LOG_ERROR, "Invalid audio block size\n");
        return AVERROR_INVALIDDATA;
    }

    if (skip && caf->priming == caf->total_duration)
        caf->priming += AV_RL32(skip);
    /* As in MOV, samples before time zero are not presented. */
    if (!caf->packets && pkt->pts != AV_NOPTS_VALUE &&
        pkt->pts < -av_rescale_q_rnd(caf->priming, sample_tb, st->time_base, AV_ROUND_UP))
        caf->priming = av_rescale_q(-pkt->pts, st->time_base, sample_tb);

    if (skip && AV_RL32(skip + 4))
        discard = AV_RL32(skip + 4);
    else if (pkt->duration > 0 &&
             pkt->duration < av_rescale_q_rnd(samples, sample_tb, st->time_base, AV_ROUND_DOWN))
        discard = samples - av_rescale_q(pkt->duration, st->time_base, sample_tb);
    /* The end trim can cover several packets. */
    caf->end_discard = discard < samples ? discard : caf->end_discard + samples;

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
            pakt_buf = put_variable_length_num(pakt_buf, samples);
        caf->pakt_buf_size = pakt_buf - caf->pakt_buf;
    }

    caf->total_duration += samples;
    caf->packets += packets;
    avio_write(s->pb, pkt->data, pkt->size);
    if (par->block_align) /* pad a short block */
        ffio_fill(s->pb, 0, packets * par->block_align - pkt->size);
    return 0;
}

static int caf_write_trailer(AVFormatContext *s)
{
    CAFContext *caf = s->priv_data;
    AVIOContext *pb = s->pb;
    const AVCodecParameters *par = s->streams[0]->codecpar;
    int64_t priming = FFMIN(caf->priming, caf->total_duration - caf->end_discard);
    /* A short block leaves part of its packet unused. */
    int64_t padding = caf->frame_size ? caf->packets * caf->frame_size - caf->total_duration : 0;
    int64_t remainder = padding + caf->end_discard;

    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL) && (priming || remainder)) {
        av_log(s, AV_LOG_WARNING, "The trim is lost, it requires seekable output\n");
    } else if (priming > INT32_MAX || remainder > INT32_MAX) {
        av_log(s, AV_LOG_ERROR, "The trim is too long for CAF\n");
        return AVERROR(ERANGE);
    }

    if (pb->seekable & AVIO_SEEKABLE_NORMAL) {
        int64_t file_size = avio_tell(pb);
        int64_t packets = (!par->block_align || !caf->frame_size) ? caf->packets : 0;

        avio_seek(pb, caf->data, SEEK_SET);
        avio_wb64(pb, file_size - caf->data - 8);
        avio_seek(pb, file_size, SEEK_SET);

        if (!par->block_align || !caf->frame_size || priming || remainder) {
            ffio_wfourcc(pb, "pakt");
            avio_wb64(pb, 24ULL + caf->pakt_buf_size); // size
            avio_wb64(pb, packets); ///< mNumberPackets
            avio_wb64(pb, caf->total_duration - priming - caf->end_discard); ///< mNumberValidFrames
            avio_wb32(pb, priming); ///< mPrimingFrames
            avio_wb32(pb, remainder); ///< mRemainderFrames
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
    .p.flags          = AVFMT_TS_NEGATIVE,
    .flags_internal   = FF_OFMT_FLAG_MAX_ONE_OF_EACH,
    .init           = caf_write_init,
    .write_header   = caf_write_header,
    .write_packet   = caf_write_packet,
    .write_trailer  = caf_write_trailer,
    .deinit         = caf_write_deinit,
    .p.codec_tag    = ff_caf_codec_tags_list,
};
