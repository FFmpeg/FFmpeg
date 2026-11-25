/*
 * Core Audio Format demuxer
 * Copyright (c) 2007 Justin Ruggles
 * Copyright (c) 2009 Peter Ross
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

/**
 * @file
 * Core Audio Format demuxer
 */

#include <inttypes.h>

#include "avformat.h"
#include "avformat_internal.h"
#include "avio_internal.h"
#include "demux.h"
#include "internal.h"
#include "isom.h"
#include "libavutil/attributes.h"
#include "mov_chan.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/intfloat.h"
#include "libavutil/dict.h"
#include "libavutil/mem.h"
#include "caf.h"

#define CAF_MAX_PKT_SIZE 4096

typedef struct CafContext {
    int bytes_per_packet;           ///< bytes in a packet, or 0 if variable
    int frames_per_packet;          ///< frames in a packet, or 0 if variable
    int64_t indexed_bytes;          ///< total size from a variable packet table, or -1

    int64_t packet_cnt;             ///< packet counter
    int64_t frame_cnt;              ///< frame counter

    int64_t data_start;             ///< data start position, in bytes
    int64_t data_size;              ///< raw data size, in bytes

    unsigned priming;               ///< frames to discard from the start
    unsigned remainder;             ///< frames to discard from the end
    unsigned skip_samples;          ///< decoded samples to skip on the next packet

    int pcm_packet_size;            ///< bytes per aggregated PCM packet
} CafContext;

static int probe(const AVProbeData *p)
{
    if (AV_RB32(p->buf) != MKBETAG('c','a','f','f'))
        return 0;
    if (AV_RB16(&p->buf[4]) != 1)
        return 0;
    if (AV_RB32(p->buf + 8) != MKBETAG('d','e','s','c'))
        return 0;
    if (AV_RB64(p->buf + 12) != 32)
        return 0;
    return AVPROBE_SCORE_MAX;
}

/** Read audio description chunk */
static int read_desc_chunk(AVFormatContext *s)
{
    AVIOContext *pb = s->pb;
    CafContext *caf = s->priv_data;
    AVStream *st;
    int flags;

    /* new audio stream */
    st = avformat_new_stream(s, NULL);
    if (!st)
        return AVERROR(ENOMEM);

    /* parse format description */
    st->codecpar->codec_type  = AVMEDIA_TYPE_AUDIO;
    st->codecpar->sample_rate = av_clipd(av_int2double(avio_rb64(pb)), 0, INT_MAX);
    st->codecpar->codec_tag   = avio_rl32(pb);
    flags = avio_rb32(pb);
    caf->bytes_per_packet  = avio_rb32(pb);
    st->codecpar->block_align = caf->bytes_per_packet;
    caf->frames_per_packet = avio_rb32(pb);
    st->codecpar->ch_layout.nb_channels = avio_rb32(pb);
    st->codecpar->bits_per_coded_sample = avio_rb32(pb);

    if (caf->bytes_per_packet < 0 || caf->frames_per_packet < 0 || st->codecpar->ch_layout.nb_channels < 0)
        return AVERROR_INVALIDDATA;

    /* calculate bit rate for constant size packets */
    if (caf->frames_per_packet > 0 && caf->bytes_per_packet > 0) {
        st->codecpar->bit_rate = (uint64_t)st->codecpar->sample_rate * (uint64_t)caf->bytes_per_packet * 8
                                 / (uint64_t)caf->frames_per_packet;
    } else {
        st->codecpar->bit_rate = 0;
    }

    /* determine codec */
    if (st->codecpar->codec_tag == MKTAG('l','p','c','m'))
        st->codecpar->codec_id = ff_mov_get_lpcm_codec_id(st->codecpar->bits_per_coded_sample, (flags ^ 0x2) | 0x4);
    else
        st->codecpar->codec_id = ff_codec_get_id(ff_codec_caf_tags, st->codecpar->codec_tag);

    if (st->codecpar->codec_id == AV_CODEC_ID_ALAC ||
        st->codecpar->codec_id == AV_CODEC_ID_FLAC) {
        static const uint8_t bits_per_sample[] = { 0, 16, 20, 24, 32 };
        if ((unsigned)flags < FF_ARRAY_ELEMS(bits_per_sample))
            st->codecpar->bits_per_raw_sample = bits_per_sample[flags];
    }
    if (caf->frames_per_packet == 1 && caf->bytes_per_packet &&
        av_get_exact_bits_per_sample(st->codecpar->codec_id))
        caf->pcm_packet_size = CAF_MAX_PKT_SIZE / caf->bytes_per_packet * caf->bytes_per_packet;
    else
        st->codecpar->frame_size = caf->frames_per_packet;
    return 0;
}

/**
 * Store the priming in the OpusHead pre-skip, which is limited to 16 bits.
 * initial_padding keeps the full priming.
 */
static void set_opus_pre_skip(AVFormatContext *s, AVCodecParameters *par)
{
    if (par->initial_padding > UINT16_MAX)
        av_log(s, AV_LOG_WARNING, "priming of %d frames does not fit "
               "in the Opus pre-skip, clamping\n", par->initial_padding);
    AV_WL16A(par->extradata + 10, FFMIN(par->initial_padding, UINT16_MAX));
}

/** Read magic cookie chunk */
static int read_kuki_chunk(AVFormatContext *s, int64_t size)
{
    AVIOContext *pb = s->pb;
    AVStream *st      = s->streams[0];
    int ret;

    if (size < 0 || size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE)
        return -1;

    if (st->codecpar->codec_id == AV_CODEC_ID_AAC) {
        ret = ff_mov_read_esds(s, pb);
        if (ret < 0)
            return ret;
        if (!st->codecpar->extradata || st->codecpar->codec_id != AV_CODEC_ID_AAC) {
            av_log(s, AV_LOG_ERROR, "invalid AAC magic cookie\n");
            return AVERROR_INVALIDDATA;
        }
    } else if (st->codecpar->codec_id == AV_CODEC_ID_ALAC) {
#define ALAC_PREAMBLE 12
#define ALAC_HEADER   36
#define ALAC_NEW_KUKI 24
        uint8_t preamble[12];
        if (size < ALAC_NEW_KUKI) {
            av_log(s, AV_LOG_ERROR, "invalid ALAC magic cookie\n");
            avio_skip(pb, size);
            return AVERROR_INVALIDDATA;
        }
        if ((ret = ffio_read_size(pb, preamble, ALAC_PREAMBLE)) < 0) {
            av_log(s, AV_LOG_ERROR, "failed to read preamble\n");
            return ret;
        }

        if ((ret = ff_alloc_extradata(st->codecpar, ALAC_HEADER)) < 0)
            return ret;

        /* For the old style cookie, we skip 12 bytes, then read 36 bytes.
         * The new style cookie only contains the last 24 bytes of what was
         * 36 bytes in the old style cookie, so we fabricate the first 12 bytes
         * in that case to maintain compatibility. */
        if (!memcmp(&preamble[4], "frmaalac", 8)) {
            if (size < ALAC_PREAMBLE + ALAC_HEADER) {
                av_log(s, AV_LOG_ERROR, "invalid ALAC magic cookie\n");
                av_freep(&st->codecpar->extradata);
                return AVERROR_INVALIDDATA;
            }
            if (avio_read(pb, st->codecpar->extradata, ALAC_HEADER) != ALAC_HEADER) {
                av_log(s, AV_LOG_ERROR, "failed to read kuki header\n");
                av_freep(&st->codecpar->extradata);
                return AVERROR_INVALIDDATA;
            }
            avio_skip(pb, size - ALAC_PREAMBLE - ALAC_HEADER);
        } else {
            AV_WB32(st->codecpar->extradata, 36);
            memcpy(&st->codecpar->extradata[4], "alac", 4);
            AV_WB32(&st->codecpar->extradata[8], 0);
            memcpy(&st->codecpar->extradata[12], preamble, 12);
            if (avio_read(pb, &st->codecpar->extradata[24], ALAC_NEW_KUKI - 12) != ALAC_NEW_KUKI - 12) {
                av_log(s, AV_LOG_ERROR, "failed to read new kuki header\n");
                av_freep(&st->codecpar->extradata);
                return AVERROR_INVALIDDATA;
            }
            avio_skip(pb, size - ALAC_NEW_KUKI);
        }
    } else if (st->codecpar->codec_id == AV_CODEC_ID_FLAC) {
        /* The first word can also be the size of the embedded dfLa box. */
        if (size < 8 || avio_rb32(pb) >> 24 || avio_rl32(pb) != MKTAG('d', 'f', 'L', 'a')) {
            av_log(s, AV_LOG_ERROR, "invalid FLAC magic cookie\n");
            return AVERROR_INVALIDDATA;
        }
        return ff_isom_read_dfla(s, st->codecpar, pb, size - 8);
    } else if (st->codecpar->codec_id == AV_CODEC_ID_OPUS) {
        // The data layout for Opus is currently unknown, so we generate
        // extradata using known sane values. Multichannel streams are not supported.
        if (st->codecpar->ch_layout.nb_channels > 2) {
            avpriv_request_sample(s, "multichannel Opus in CAF");
            return AVERROR_PATCHWELCOME;
        }

        ret = ff_alloc_extradata(st->codecpar, 19);
        if (ret < 0)
            return ret;

        AV_WB32A(st->codecpar->extradata, MKBETAG('O','p','u','s'));
        AV_WB32A(st->codecpar->extradata + 4, MKBETAG('H','e','a','d'));
        AV_WB8(st->codecpar->extradata + 8, 1); /* OpusHead version */
        AV_WB8(st->codecpar->extradata + 9, st->codecpar->ch_layout.nb_channels);
        AV_WL32A(st->codecpar->extradata + 12, st->codecpar->sample_rate);
        AV_WL16A(st->codecpar->extradata + 16, 0);
        AV_WB8(st->codecpar->extradata + 18, 0);

        avio_skip(pb, size);
    } else if (st->codecpar->codec_id == AV_CODEC_ID_ADPCM_MS ||
               st->codecpar->codec_id == AV_CODEC_ID_ADPCM_IMA_WAV) {
        /* The cookie holds the same atoms as the MOV wave atom. */
        unsigned atom_size;

        if (size < 20)
            return 0;
        avio_skip(pb, 12); /* frma */
        atom_size = avio_rb32(pb);
        if (avio_rl32(pb) == st->codecpar->codec_tag && atom_size >= 8 && atom_size <= size - 12)
            return ff_mov_read_wfex(s, pb, st->codecpar, atom_size - 8);
        if (pb->eof_reached)
            return AVERROR_INVALIDDATA;
    } else if ((ret = ff_get_extradata(s, st->codecpar, pb, size)) < 0) {
        return ret;
    }

    return 0;
}

/** Read packet table chunk */
static int read_pakt_chunk(AVFormatContext *s)
{
    AVIOContext *pb = s->pb;
    AVStream *st      = s->streams[0];
    CafContext *caf   = s->priv_data;
    int64_t num_packets;
    int i;
    int ret;

    num_packets = avio_rb64(pb);
    if (num_packets < 0 || INT32_MAX / sizeof(AVIndexEntry) < num_packets)
        return AVERROR_INVALIDDATA;

    st->nb_frames  = avio_rb64(pb); /* valid frames */
    caf->priming   = avio_rb32(pb); /* priming frames */
    caf->remainder = avio_rb32(pb); /* remainder frames */
    /* both are SInt32 */
    if (caf->priming > INT32_MAX || caf->remainder > INT32_MAX ||
        st->nb_frames < 0 || INT64_MAX - caf->priming - caf->remainder < st->nb_frames)
        return AVERROR_INVALIDDATA;

    caf->frame_cnt = -(int64_t)caf->priming;
    st->nb_frames += caf->priming;
    st->nb_frames += caf->remainder;

    if (caf->bytes_per_packet > 0 && caf->frames_per_packet > 0) {
        if (!num_packets) {
            if (caf->data_size < 0)
                return AVERROR_INVALIDDATA;
            if (caf->data_size)
                num_packets = caf->data_size / caf->bytes_per_packet;
            else /* no data chunk yet */
                num_packets = st->nb_frames / caf->frames_per_packet +
                              !!(st->nb_frames % caf->frames_per_packet);
            if (num_packets > INT64_MAX / FFMAX(caf->bytes_per_packet,
                                                caf->frames_per_packet))
                return AVERROR_INVALIDDATA;
        }
        st->duration = caf->frames_per_packet * num_packets - caf->priming;
    } else {
        int64_t pos = 0;

        st->duration = caf->frame_cnt;
        for (i = 0; i < num_packets; i++) {
            int bytes  = caf->bytes_per_packet  ? caf->bytes_per_packet  : ff_mp4_read_descr_len(pb);
            int frames = caf->frames_per_packet ? caf->frames_per_packet : ff_mp4_read_descr_len(pb);

            if (pb->eof_reached)
                return AVERROR_INVALIDDATA;
            /* cafenc records the FLAC encoder's final STREAMINFO update as
             * an empty packet. Its entire frame slot must be padding. */
            if (!bytes && i + 1 == num_packets &&
                frames == caf->frames_per_packet && caf->remainder >= frames &&
                st->nb_frames == st->duration + caf->priming + frames) {
                st->nb_frames  -= frames;
                caf->remainder -= frames;
                break;
            }
            if (!bytes || !frames)
                return AVERROR_INVALIDDATA;
            ret = av_add_index_entry(st, pos, st->duration, 0, 0, AVINDEX_KEYFRAME);
            if (ret < 0)
                return ret;
            pos          += bytes;
            st->duration += frames;
        }
        caf->indexed_bytes = pos;
    }
    if (st->duration < caf->remainder)
        return AVERROR_INVALIDDATA;
    st->duration -= caf->remainder;

    return 0;
}

/** Read information chunk */
static void read_info_chunk(AVFormatContext *s, int64_t size)
{
    AVIOContext *pb = s->pb;
    unsigned int i;
    unsigned int nb_entries = avio_rb32(pb);

    if (3LL * nb_entries > size)
        return;

    for (i = 0; i < nb_entries && !avio_feof(pb); i++) {
        char key[32];
        char value[1024];
        avio_get_str(pb, INT_MAX, key, sizeof(key));
        avio_get_str(pb, INT_MAX, value, sizeof(value));
        if (!*key)
            continue;
        av_dict_set(&s->metadata, key, value, 0);
    }
}

static int64_t trim_samples(const AVStream *st, int64_t frames)
{
    /* With implicit SBR, desc can already use the decoded rate while the
     * cookie gives only the core rate. */
    if (st->codecpar->codec_id == AV_CODEC_ID_AAC &&
        st->time_base.den == 2LL * st->codecpar->sample_rate)
        return frames;
    return av_rescale(frames, st->codecpar->sample_rate, st->time_base.den);
}

static int read_header(AVFormatContext *s)
{
    AVIOContext *pb = s->pb;
    CafContext *caf = s->priv_data;
    AVStream *st;
    uint32_t tag = 0;
    int ret, time_scale;
    int64_t size, pos, priming;

    caf->indexed_bytes = -1;

    avio_skip(pb, 8); /* magic, version, file flags */

    /* audio description chunk */
    if (avio_rb32(pb) != MKBETAG('d','e','s','c')) {
        av_log(s, AV_LOG_ERROR, "desc chunk not present\n");
        return AVERROR_INVALIDDATA;
    }
    size = avio_rb64(pb);
    if (size != 32)
        return AVERROR_INVALIDDATA;

    ret = read_desc_chunk(s);
    if (ret)
        return ret;
    st = s->streams[0];
    time_scale = st->codecpar->sample_rate;

    /* parse each chunk */
    while (!avio_feof(pb)) {
        tag  = avio_rb32(pb);
        size = avio_rb64(pb);
        pos  = avio_tell(pb);
        if (avio_feof(pb))
            break;

        switch (tag) {
        case MKBETAG('d','a','t','a'):
            if (size < 4 && size != -1)
                return AVERROR_INVALIDDATA;
            avio_rb32(pb); /* edit count, required even without audio packets */
            caf->data_start = avio_tell(pb);
            caf->data_size  = size < 0 ? caf->indexed_bytes : size - 4;
            if (pb->eof_reached || caf->data_start <= 0 || caf->data_size > INT64_MAX - caf->data_start)
                return AVERROR_INVALIDDATA;
            if (size < 0 || !(pb->seekable & AVIO_SEEKABLE_NORMAL))
                goto end_of_chunks;
            break;

        case MKBETAG('c','h','a','n'):
            if ((ret = ff_mov_read_chan(s, s->pb, &st->codecpar->ch_layout, size,
                                        st->codecpar->ch_layout.nb_channels ? 0 : INT_MAX)) < 0)
                return ret;
            break;

        /* magic cookie chunk */
        case MKBETAG('k','u','k','i'):
            if (read_kuki_chunk(s, size))
                return AVERROR_INVALIDDATA;
            break;

        /* packet table chunk */
        case MKBETAG('p','a','k','t'):
            if (read_pakt_chunk(s))
                return AVERROR_INVALIDDATA;
            break;

        case MKBETAG('i','n','f','o'):
            read_info_chunk(s, size);
            break;

        default:
            av_log(s, AV_LOG_WARNING,
                   "skipping CAF chunk: %08"PRIX32" (%s), size %"PRId64"\n",
                   tag, av_fourcc2str(av_bswap32(tag)), size);
            av_fallthrough;
        case MKBETAG('f','r','e','e'):
        /* AAC layers, also described by 'desc' and the magic cookie */
        case MKBETAG('l','d','s','c'):
            if (size < 0)
                goto end_of_chunks;
            break;
        }

        /* skip the rest of the chunk */
        if (size < 0 || pos > INT64_MAX - size || avio_tell(pb) > pos + size)
            return AVERROR_INVALIDDATA;
        avio_seek(pb, pos + size, SEEK_SET);
    }

end_of_chunks:
    if (!caf->data_start)
        return AVERROR_INVALIDDATA;

    /* Packet timestamps use the desc rate. Skip and discard count decoded samples. */
    if (st->codecpar->sample_rate <= 0)
        return AVERROR_INVALIDDATA;
    if (time_scale <= 0)
        time_scale = st->codecpar->sample_rate;
    avpriv_set_pts_info(st, 64, 1, time_scale);

    priming = trim_samples(st, caf->priming);
    if (priming > INT_MAX)
        return AVERROR_INVALIDDATA;
    caf->skip_samples = st->codecpar->initial_padding = priming;
    if (st->codecpar->codec_id == AV_CODEC_ID_OPUS && st->codecpar->extradata_size)
        set_opus_pre_skip(s, st->codecpar);

    if (st->duration == AV_NOPTS_VALUE && !caf->data_size)
        st->duration = 0;

    if (caf->bytes_per_packet > 0 && caf->frames_per_packet > 0) {
        if (caf->data_size > 0 && caf->data_size / caf->bytes_per_packet < INT64_MAX / caf->frames_per_packet)
            st->nb_frames = (caf->data_size / caf->bytes_per_packet) * caf->frames_per_packet;
    } else if (!ffstream(st)->nb_index_entries && (caf->data_size || st->nb_frames)) {
        av_log(s, AV_LOG_ERROR, "Missing packet table. It is required when "
                                "block size or frame size are variable.\n");
        return AVERROR_INVALIDDATA;
    } else if (caf->data_size > 0 && st->nb_frames > 0) {
        st->codecpar->bit_rate = FFMAX(av_rescale_rnd(caf->data_size, 8LL * time_scale,
                                                      st->nb_frames, AV_ROUND_DOWN), 0);
    }

    st->start_time = 0;
    /* The packet table fixes the first DTS even before probing. */
    if (caf->priming)
        ffstream(st)->first_dts = caf->frame_cnt;

    /* position the stream at the start of data */
    if (caf->data_size >= 0)
        avio_seek(pb, caf->data_start, SEEK_SET);

    if (!ff_is_intra_only(st->codecpar->codec_id))
        ffstream(st)->need_parsing = AVSTREAM_PARSE_HEADERS;

    return 0;
}

static int read_packet(AVFormatContext *s, AVPacket *pkt)
{
    AVIOContext *pb = s->pb;
    AVStream *st      = s->streams[0];
    FFStream *const sti = ffstream(st);
    CafContext *caf   = s->priv_data;
    int res, pkt_size, pkt_frames;
    int64_t discard = 0;
    int64_t left      = INT64_MAX;

    if (avio_feof(pb))
        return AVERROR_EOF;

    /* don't read past end of data chunk */
    if (caf->data_size >= 0) {
        left = (caf->data_start + caf->data_size) - avio_tell(pb);
        if (!left)
            return AVERROR_EOF;
        if (left < 0)
            return AVERROR_INVALIDDATA;
    }

    pkt_frames = caf->frames_per_packet;
    pkt_size   = caf->bytes_per_packet;

    if (caf->pcm_packet_size) {
        pkt_size   = FFMIN(caf->pcm_packet_size, left);
        pkt_frames = pkt_size / caf->bytes_per_packet;
    } else if (sti->nb_index_entries) {
        const AVIndexEntry *entry;

        if (caf->packet_cnt >= sti->nb_index_entries)
            return AVERROR_INVALIDDATA;
        entry = &sti->index_entries[caf->packet_cnt];
        if (caf->packet_cnt < sti->nb_index_entries - 1) {
            pkt_size   = entry[1].pos       - entry[0].pos;
            pkt_frames = entry[1].timestamp - entry[0].timestamp;
        } else {
            pkt_size   = caf->indexed_bytes - entry->pos;
            pkt_frames = st->duration + caf->remainder - entry->timestamp;
        }
    }

    if (pkt_size <= 0 || pkt_frames <= 0 || pkt_size > left)
        return AVERROR_INVALIDDATA;

    res = av_get_packet(pb, pkt, pkt_size);
    if (res < 0)
        return res;

    /* Short blocks can also occur inside a looped stream. Count only
     * coded samples so their unused space is not discarded again at EOF. */
    if (caf->remainder && caf->frames_per_packet &&
        (st->codecpar->codec_id == AV_CODEC_ID_ALAC ||
         st->codecpar->codec_id == AV_CODEC_ID_FLAC ||
         st->codecpar->codec_id == AV_CODEC_ID_OPUS)) {
        int64_t coded = ff_mov_packet_samples(st->codecpar, pkt, NULL);
        coded = av_rescale(coded, st->time_base.den, st->codecpar->sample_rate);
        if (coded > 0 && coded < pkt_frames)
            pkt_frames = coded;
    }
    pkt->duration = pkt_frames;
    if (caf->remainder)
        discard = trim_samples(st, av_clip64(caf->frame_cnt + pkt_frames - st->duration,
                                             0, pkt_frames));

    if (caf->skip_samples || discard) {
        uint8_t* side_data = av_packet_new_side_data(pkt,
                                                     AV_PKT_DATA_SKIP_SAMPLES,
                                                     10);
        if (!side_data)
            return AVERROR(ENOMEM);

        AV_WL32A(side_data, caf->skip_samples);
        AV_WL32A(side_data + 4, FFMIN(discard, UINT32_MAX));
        caf->skip_samples = 0;
    }

    pkt->stream_index   = 0;
    pkt->dts = pkt->pts = caf->frame_cnt;

    caf->packet_cnt++;
    caf->frame_cnt += pkt_frames;

    return 0;
}

static int read_seek(AVFormatContext *s, int stream_index,
                     int64_t timestamp, int flags)
{
    AVStream *st = s->streams[0];
    FFStream *const sti = ffstream(st);
    CafContext *caf = s->priv_data;
    int64_t pos, packet_cnt, frame_cnt;

    timestamp = FFMAX(timestamp, 0);

    if (caf->frames_per_packet > 0 && caf->bytes_per_packet > 0) {
        int64_t limit = caf->data_size >= 0 ? caf->data_size : INT64_MAX;

        /* Keep the earlier landing for fixed-block decoder history. */
        packet_cnt = FFMIN(timestamp / caf->frames_per_packet, limit / caf->bytes_per_packet);
        pos        = caf->bytes_per_packet  * packet_cnt;
        frame_cnt  = caf->frames_per_packet * packet_cnt - caf->priming;
    } else if (sti->nb_index_entries) {
        /* Keep priming packets when restarting indexed streams. */
        if (!timestamp && (flags & AVSEEK_FLAG_BACKWARD))
            timestamp = -(int64_t)caf->priming;
        packet_cnt = av_index_search_timestamp(st, timestamp, flags);
        if (packet_cnt < 0)
            return -1;
        frame_cnt  = sti->index_entries[packet_cnt].timestamp;
        pos        = sti->index_entries[packet_cnt].pos;
    } else {
        return -1;
    }

    if (pos > INT64_MAX - caf->data_start)
        return -1;
    if (avio_seek(s->pb, pos + caf->data_start, SEEK_SET) < 0)
        return -1;

    caf->skip_samples = trim_samples(st, FFMAX(-frame_cnt, 0));
    caf->packet_cnt = packet_cnt;
    caf->frame_cnt  = frame_cnt;

    return 0;
}

const FFInputFormat ff_caf_demuxer = {
    .p.name         = "caf",
    .p.long_name    = NULL_IF_CONFIG_SMALL("Apple CAF (Core Audio Format)"),
    .p.codec_tag    = ff_caf_codec_tags_list,
    .priv_data_size = sizeof(CafContext),
    .read_probe     = probe,
    .read_header    = read_header,
    .read_packet    = read_packet,
    .read_seek      = read_seek,
};
