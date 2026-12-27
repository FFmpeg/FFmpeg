/*
 * General DV muxer/demuxer
 * Copyright (c) 2003 Roman Shaposhnik
 *
 * Many thanks to Dan Dennedy <dan@dennedy.org> for providing wealth
 * of DV technical info.
 *
 * Raw DV format
 * Copyright (c) 2002 Fabrice Bellard
 *
 * 50 Mbps (DVCPRO50) support
 * Copyright (c) 2006 Daniel Maas <dmaas@maasdigital.com>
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
#include <time.h>

#include "libavutil/time_internal.h"
#include "avformat.h"
#include "libavcodec/dv_profile.h"
#include "libavcodec/dv.h"
#include "dv.h"
#include "mux.h"
#include "libavutil/avassert.h"
#include "libavutil/fifo.h"
#include "libavutil/mathematics.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/intmath.h"
#include "libavutil/pixdesc.h"
#include "libavutil/timecode.h"

#define DV_AUDIO_FRAME_BYTES (4 * 1920) /* Maximum PCM bytes per stereo pair */
#define DV_AUDIO_FIFO_LIMIT (100 * 48000 * 4) /* 100 seconds of stereo PCM at 48 kHz */

typedef struct DVMuxContext {
    AVClass          *av_class;
    const AVDVProfile*  sys;           /* current DV profile, e.g.: 525/60, 625/50 */
    int               n_ast;         /* number of stereo audio streams (up to 4) */
    AVStream         *ast[4];        /* stereo audio streams, one per DIF channel */
    AVFifo           *audio_data[4]; /* FIFO for storing excessive amounts of PCM */
    int               frames;        /* number of DV frames written */
    int               smpte;         /* SMPTE 314M/370M (APT != 0) or IEC 61834 data layout */
    int64_t           start_time;    /* recording start time */
    int               has_video;     /* number of queued video frames */
    int               pair_phase;    /* initial 720p picture: 0 for channels 0-1, 1 for 2-3 */
    uint8_t           frame_buf[DV_MAX_FRAME_SIZE]; /* queued video frames */
    uint8_t           pcm[DV_AUDIO_FRAME_BYTES]; /* linearized PCM for one DIF channel */
    AVTimecode        tc;            /* timecode context */
} DVMuxContext;

/* AAUX packs, IEC 61834 main area: source, source control, rec date, rec time */
static const uint8_t dv_aaux_packs_iec[2][9] = {
    { 0xff, 0xff, 0xff, 0x50, 0x51, 0x52, 0x53, 0xff, 0xff }, /* even DIF sequence */
    { 0x50, 0x51, 0x52, 0x53, 0xff, 0xff, 0xff, 0xff, 0xff }, /* odd DIF sequence */
};

/* AAUX packs, SMPTE 314M Table 15 and 370M Table 18, the others are reserved */
static const uint8_t dv_aaux_packs_smpte[2][9] = {
    { 0xff, 0xff, 0xff, 0x50, 0x51, 0xff, 0xff, 0xff, 0xff },
    { 0x50, 0x51, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },
};

/* Subcode packs per SSYB number */
static const uint8_t dv_ssyb_packs_iec[2][12] = {
    { 0x13, 0x13, 0x13, 0x13, 0x13, 0x13, 0x13, 0x13, 0x13, 0x13, 0x13, 0x13 }, /* first half */
    { 0x13, 0x62, 0x63, 0x13, 0x62, 0x63, 0x13, 0x62, 0x63, 0x13, 0x62, 0x63 }, /* second half */
};

/* SMPTE 314M Table 9 and 370M Table 10, plus a time code pack in the
 * reserved SSYB 0 and 6, the only ones Apple and older readers look at */
static const uint8_t dv_ssyb_packs_smpte[2][12] = {
    { 0x13, 0xff, 0xff, 0x13, 0x14, 0x13, 0x13, 0xff, 0xff, 0x13, 0x14, 0x13 },
    { 0x13, 0xff, 0xff, 0x13, 0xff, 0xff, 0x13, 0xff, 0xff, 0x13, 0xff, 0xff },
};

static void brktimegm(time_t secs, struct tm *tm)
{
    tm = gmtime_r(&secs, tm);

    tm->tm_year += 1900; /* unlike gmtime_r we store complete year here */
    tm->tm_mon  += 1;    /* unlike gmtime_r tm_mon is from 1 to 12 */
}

static int dv_audio_frame_size(const AVDVProfile* sys, int frame, int sample_rate)
{
    if (sys->dsf)
        return sample_rate / 25;

    av_assert0(sample_rate == 48000);

    return sys->audio_samples_dist[frame % FF_ARRAY_ELEMS(sys->audio_samples_dist)];
}

static void dv_write_audio_source(const DVMuxContext *c, uint8_t *buf,
                                  int sample_rate, int samples, int second_half)
{
    int audio_type = sample_rate == 32000 ? 2 : sample_rate == 44100;

    buf[0] = DV_AUDIO_SOURCE;
    buf[1] = ((audio_type == 1) << 7) | /* 44.1 kHz is unlocked */
             (1 << 6) | /* reserved */
             (samples - c->sys->audio_min_samples[audio_type]);
    buf[2] = (c->smpte << 4) | /* IEC pair bit, reserved in SMPTE */
             second_half;      /* first or second channel */
    buf[3] = (3 << 6) | (c->sys->dsf << 5) |
             (DV_PROFILE_IS_HD(c->sys) ? 3 : c->sys->video_stype ? 2 : 0);
    buf[4] = (3 << 6) | (audio_type << 3); /* 16-bit linear audio */
}

static void dv_write_pack(enum DVPackType pack_id, DVMuxContext *c, uint8_t *buf,
                          uint32_t timecode)
{
    struct tm tc;
    time_t ct;

    buf[0] = (uint8_t)pack_id;
    switch (pack_id) {
    case DV_TIMECODE:
        AV_WB32(buf + 1, timecode);
        break;
    case DV_BINARY_GROUP:
        AV_WB32(buf + 1, 0);
        break;
    case DV_AUDIO_CONTROL:
        if (c->smpte) {
            buf[1] = (0 << 6) | /* copy protection: 0 -- unrestricted */
                     0x3c     | /* reserved -- always 1 */
                      0;        /* EFC: 0 -- emphasis off */
        } else {
            buf[1] = (0 << 6) | /* copy protection: 0 -- unrestricted */
                     (1 << 4) | /* input source: 1 -- digital input */
                     (3 << 2) | /* compression: 3 -- no information */
                      3;        /* source situation: 3 -- no information */
        }
        buf[2] = (1 << 7) | /* recording start point: 1 -- no */
                 (1 << 6) | /* recording end point: 1 -- no */
                 (1 << 3) | /* IEC recording mode: original; SMPTE reserved */
                  7;        /* IEC insert channel: none; SMPTE reserved */
        buf[3] = (1 << 7) | /* direction: 1 -- forward */
                 (!c->smpte ? 0x20 :         /* speed: normal */
                  c->sys->dsf ? 100 : 120);  /* speed: 100/100 or 120/120 */
        buf[4] = (1 << 7) | /* reserved in both layouts */
                  0x7f;     /* IEC genre category; SMPTE reserved */
        break;
    case DV_AUDIO_RECDATE:
    case DV_VIDEO_RECDATE:  /* VAUX recording date */
        ct = c->start_time + av_rescale_rnd(c->frames, c->sys->time_base.num,
                                            c->sys->time_base.den, AV_ROUND_DOWN);
        brktimegm(ct, &tc);
        buf[1] = 0xff; /* ds, tm, tens of time zone, units of time zone */
                       /* 0xff is very likely to be "unknown" */
        buf[2] = (3 << 6) | /* reserved -- always 1 */
                 ((tc.tm_mday / 10) << 4) | /* Tens of day */
                 (tc.tm_mday % 10);         /* Units of day */
        buf[3] = (tc.tm_wday << 5) |          /* Day of week */
                 ((tc.tm_mon / 10) << 4) |    /* Tens of month */
                 (tc.tm_mon  % 10);           /* Units of month */
        buf[4] = (((tc.tm_year % 100) / 10) << 4) | /* Tens of year */
                 (tc.tm_year % 10);                 /* Units of year */
        break;
    case DV_AUDIO_RECTIME:  /* AAUX recording time */
    case DV_VIDEO_RECTIME:  /* VAUX recording time */
        ct = c->start_time + av_rescale_rnd(c->frames, c->sys->time_base.num,
                                                       c->sys->time_base.den, AV_ROUND_DOWN);
        brktimegm(ct, &tc);
        buf[1] = (3 << 6) | /* reserved -- always 1 */
                 0x3f; /* tens of frame, units of frame: 0x3f - "unknown" ? */
        buf[2] = (1 << 7) | /* reserved -- always 1 */
                 ((tc.tm_sec / 10) << 4) | /* Tens of seconds */
                 (tc.tm_sec % 10);         /* Units of seconds */
        buf[3] = (1 << 7) | /* reserved -- always 1 */
                 ((tc.tm_min / 10) << 4) | /* Tens of minutes */
                 (tc.tm_min % 10);         /* Units of minutes */
        buf[4] = (3 << 6) | /* reserved -- always 1 */
                 ((tc.tm_hour / 10) << 4) | /* Tens of hours */
                 (tc.tm_hour % 10);         /* Units of hours */
        break;
    default:
        buf[1] = buf[2] = buf[3] = buf[4] = 0xff;
    }
}

static void dv_inject_audio(DVMuxContext *c, int channel, int difchan, uint8_t* frame_ptr, int size)
{
    const uint8_t (*packs)[9] = c->smpte ? dv_aaux_packs_smpte : dv_aaux_packs_iec;
    int stride = 2 * c->sys->audio_stride;

    /* dv_write_frame() has already checked that the entire unit is ready. */
    av_assert0(size <= DV_AUDIO_FRAME_BYTES);
    if (size)
        av_fifo_peek(c->audio_data[channel], c->pcm, size, 0);

    frame_ptr += difchan * c->sys->difseg_size * 150 * 80;
    for (int i = 0; i < c->sys->difseg_size; i++) {
        if (c->smpte)
            frame_ptr[5] = (frame_ptr[5] & 0x7f) | (!size << 7); /* TF1 */
        frame_ptr += 6 * 80; /* skip DIF segment header */
        for (int j = 0; j < 9; j++, frame_ptr += 16 * 80) {
            int offset = 2 * c->sys->audio_shuffle[i][j];

            /* Clear the old AAUX and PCM, including unused sample words. */
            memset(frame_ptr + 3, 0xff, 77);
            if (!size)
                continue;

            if (packs[i & 1][j] == DV_AUDIO_SOURCE)
                dv_write_audio_source(c, frame_ptr + 3, c->ast[channel]->codecpar->sample_rate,
                                      size / 4, i >= c->sys->difseg_size / 2);
            else
                dv_write_pack(packs[i & 1][j], c, frame_ptr + 3, 0);
            for (int pos = 8; pos < 80 && offset < size; pos += 2, offset += stride) {
                unsigned sample = AV_RL16(c->pcm + offset);

                AV_WB16(frame_ptr + pos, sample == 0x8000 ? 0x8001 : sample);
            }
        }
    }
}

static void dv_inject_metadata(DVMuxContext *c, uint8_t *frame, int frame_num)
{
    const uint8_t (*ssyb_packs)[12] = c->smpte ? dv_ssyb_packs_smpte : dv_ssyb_packs_iec;
    uint32_t timecode = av_timecode_get_smpte_from_framenum(&c->tc, frame_num);
    int j, k;
    uint8_t* buf;
    int seq;

    if (c->smpte)
        /* LTC polarity correction, with zero binary groups (ST 12-1 9.2.3). */
        timecode |= (1U ^ (av_popcount(timecode) & 1)) << (c->sys->dsf ? 7 : 23);
    else /* IEC 61834-4 title time code: BF, reserved bits and the PAL arbitrary bit. */
        timecode |= 1U<<31 | c->sys->dsf<<30 | 1<<23 | 1<<15 | 1<<7 | 1<<6;

    for (buf = frame; buf < frame + c->sys->frame_size; buf += 150 * 80) {
        int rebuild = c->smpte && (buf[7] & 0x80); /* TF3 */
        int second_half;

        seq = (buf[1] >> 4) % c->sys->difseg_size;
        second_half = seq >= c->sys->difseg_size / 2;

        /* DV subcode: 2nd and 3d DIFs, SSYB 0-5 and 6-11 */
        for (j = 0; j < 2; j++) {
            uint8_t *block = buf + 80 * (j + 1);

            if (rebuild) {
                block[0] = DV_SECT_SUBCODE;
                block[1] = buf[1];
                block[2] = j;
                memset(block + 51, 0xff, 29); /* reserved */
            }
            for (k = 0; k < 6; k++) {
                int number = j * 6 + k;
                uint8_t *ssyb = block + 3 + 8 * k;

                if (c->smpte)
                    ff_dv_write_ssyb_id(ssyb, number, !second_half, buf[4] & 7, buf[7] & 7);
                else /* Number IEC SSYBs by slot, including blank IDs. */
                    ssyb[1] = (ssyb[1] & 0xf0) | number;
                dv_write_pack(ssyb_packs[second_half][number], c, ssyb + 3, timecode);
            }
        }
        if (rebuild)
            buf[7] &= 0x7f;

        /* DV VAUX: IEC 61834 main area, after the VS and VSC packs */
        if (!c->smpte) {
            uint8_t *p = seq & 1 ? &buf[80 * 3 + 3 + 5 * 2] : &buf[80 * 5 + 3 + 5 * 11];
            dv_write_pack(DV_VIDEO_RECDATE, c, p,     0);
            dv_write_pack(DV_VIDEO_RECTIME, c, p + 5, 0);
        }
    }
}

static int dv_init_timecode(AVFormatContext *s)
{
    DVMuxContext *dvc = s->priv_data;
    AVDictionaryEntry *tcr = av_dict_get(s->metadata, "timecode", NULL, 0);
    AVRational rate;

    /* Interpret metadata and -timecode at the video rate, as before. */
    rate.num = dvc->sys->ltc_divisor;
    rate.den = 1;
    if (!tcr) { // no global timecode, look into the streams
        int i;
        for (i = 0; i < s->nb_streams; i++) {
            tcr = av_dict_get(s->streams[i]->metadata, "timecode", NULL, 0);
            if (tcr)
                break;
        }
    }
    if (tcr && av_timecode_init_from_string(&dvc->tc, rate, tcr->value, s) >= 0) {
        /* Both pictures carry the same LTC label without a field bit. */
        if (dvc->sys->height == 720) {
            if (dvc->tc.start & 1)
                av_log(s, AV_LOG_WARNING, "Rounding 720p timecode down to picture-pair precision.\n");
            dvc->tc.start &= ~1;
        }
        return 0;
    }
    return av_timecode_init(&dvc->tc, rate, 0, 0, s);
}

/*
 * The following 3 functions constitute our interface to the world
 */

/* Write the frame once every participating DIF channel has enough audio. */
static int dv_write_frame(AVFormatContext *s, DVMuxContext *c, uint8_t *frame)
{
    /* 720p frames carry DIF channels 0-1 or 2-3 */
    int is_720p = c->sys->height == 720;
    int first_chan = is_720p && !(frame[1] & 0x04) ? 2 : 0;
    int end_chan = FFMIN(first_chan + c->sys->n_difchan, c->n_ast);
    /* Audio and time code span two 720p pictures (SMPTE 370M 3.1.4). */
    int audio_frame = is_720p ? (c->frames + c->pair_phase) / 2 : c->frames;
    int sizes[FF_ARRAY_ELEMS(c->ast)] = { 0 };

    for (int i = first_chan; i < end_chan; i++) {
        sizes[i] = 4 * dv_audio_frame_size(c->sys, audio_frame, c->ast[i]->codecpar->sample_rate);
        if (av_fifo_can_read(c->audio_data[i]) < sizes[i])
            return 0;
    }

    c->smpte = !!(frame[4] & 0x07); /* APT */
    dv_inject_metadata(c, frame, is_720p ? 2 * audio_frame : audio_frame);
    if (c->n_ast) {
        for (int i = 0; i < c->sys->n_difchan; i++) {
            int channel = first_chan + i;
            int audio_size = sizes[channel];

            dv_inject_audio(c, channel, i, frame, audio_size);
            if (audio_size)
                av_fifo_drain2(c->audio_data[channel], audio_size);
        }
    }

    avio_write(s->pb, frame, c->sys->frame_size);

    c->frames++;
    return 1;
}

static int dv_write_packet(AVFormatContext *s, AVPacket *pkt)
{
    DVMuxContext *c = s->priv_data;
    AVStream *st = s->streams[pkt->stream_index];
    const uint8_t *data = pkt->data;
    int data_size = pkt->size;
    /* 720p audio frames span two video frames, so allow one more to be
     * queued while waiting for the audio */
    int max_video = c->sys->height == 720 ? 2 : 1;
    int i, ret;

    /* A rejected second-picture start must also block buffered packets. */
    if (c->n_ast && c->pair_phase == 1)
        return AVERROR_INVALIDDATA;

    switch (st->codecpar->codec_type) {
    case AVMEDIA_TYPE_VIDEO:
        /* FIXME: we have to have more sensible approach than this one */
        if (c->has_video == max_video) {
            av_log(s, AV_LOG_ERROR, "Can't process DV frame #%d. Insufficient audio data or severe sync problem.\n", c->frames);
            return AVERROR(EINVAL);
        }
        if (c->sys->height == 720 && c->pair_phase < 0) {
            const AVDVProfile *coded = av_dv_frame_profile(NULL, data, data_size);
            if (coded && coded->height == 720 && coded->frame_size == data_size)
                c->sys = coded;
        }
        if (data_size != c->sys->frame_size) {
            av_log(s, AV_LOG_ERROR, "Unexpected frame size, %d != %d\n",
                   data_size, c->sys->frame_size);
            return AVERROR(ENOSYS);
        }

        if (c->sys->height == 720) {
            int phase = !(data[1] & 0x04);
            if (c->pair_phase < 0) {
                if (phase && c->n_ast) {
                    c->pair_phase = phase;
                    av_log(s, AV_LOG_ERROR, "A second-picture 720p start with supplied audio requires timestamp alignment.\n");
                    return AVERROR_INVALIDDATA;
                }
                ret = dv_init_timecode(s);
                if (ret < 0)
                    return ret;
                c->pair_phase = phase;
            }
            /* Audio replacement needs alternating pairs and a first-picture start. */
            if (c->n_ast && phase != ((c->frames + c->has_video) & 1)) {
                av_log(s, AV_LOG_ERROR, "Nonalternating 720p DIF channel pairs cannot be muxed with audio.\n");
                return AVERROR_INVALIDDATA;
            }
        }

        memcpy(c->frame_buf + c->has_video * c->sys->frame_size, data, c->sys->frame_size);
        c->has_video++;
        break;
    case AVMEDIA_TYPE_AUDIO:
        for (i = 0; i < c->n_ast && st != c->ast[i]; i++);

        ret = av_fifo_write(c->audio_data[i], data, data_size);
        if (ret == AVERROR(ENOSPC)) {
            av_log(s, AV_LOG_ERROR, "Can't process DV frame #%d. Insufficient video data or severe sync problem.\n", c->frames);
            return AVERROR(EINVAL);
        }
        if (ret < 0)
            return ret;
        break;
    default:
        break;
    }

    /* Let us see if we have enough data to construct DV frames. */
    while (c->has_video && dv_write_frame(s, c, c->frame_buf)) {
        if (--c->has_video)
            memmove(c->frame_buf, c->frame_buf + c->sys->frame_size, c->sys->frame_size);
    }

    return 0;
}

static int dv_init_mux(AVFormatContext* s)
{
    DVMuxContext *c = s->priv_data;
    AVStream *vst = NULL;
    int i, max_ast;

    /* We have to sort out where audio and where video stream is */
    for (i=0; i<s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        switch (st->codecpar->codec_type) {
        case AVMEDIA_TYPE_VIDEO:
            if (vst) {
                av_log(s, AV_LOG_ERROR,
                       "More than one video stream found, only one is accepted.\n");
                return AVERROR_INVALIDDATA;
            }
            if (st->codecpar->codec_id != AV_CODEC_ID_DVVIDEO) {
                av_log(s, AV_LOG_ERROR,
                       "Invalid codec for video stream, only DVVIDEO is supported.\n");
                return AVERROR_INVALIDDATA;
            }
            vst = st;
            break;
        case AVMEDIA_TYPE_AUDIO:
            if (c->n_ast == FF_ARRAY_ELEMS(c->ast)) {
                av_log(s, AV_LOG_ERROR, "Too many DV audio streams.\n");
                return AVERROR_INVALIDDATA;
            }
            /* Some checks -- DV format is very picky about its incoming streams */
            if (st->codecpar->codec_id != AV_CODEC_ID_PCM_S16LE) {
                av_log(s, AV_LOG_ERROR,
                       "Invalid codec for stream %d, only PCM_S16LE is supported\n.", i);
                return AVERROR_INVALIDDATA;
            }
            if (st->codecpar->ch_layout.nb_channels != 2) {
                av_log(s, AV_LOG_ERROR,
                       "Invalid number of audio channels %d for stream %d, only 2 channels are supported\n.",
                       st->codecpar->ch_layout.nb_channels, i);
                return AVERROR_INVALIDDATA;
            }
            if (st->codecpar->sample_rate != 48000 &&
                st->codecpar->sample_rate != 44100 &&
                st->codecpar->sample_rate != 32000) {
                av_log(s, AV_LOG_ERROR,
                       "Invalid audio sample rate %d for stream %d, only 32000, 44100, and 48000 are supported.\n",
                       st->codecpar->sample_rate, i);
                return AVERROR_INVALIDDATA;
            }
            c->ast[c->n_ast++] = st;
            break;
        default:
            av_log(s, AV_LOG_ERROR,
                   "Invalid media type for stream %d, only audio and video are supported.\n", i);
            return AVERROR_INVALIDDATA;
        }
    }

    if (!vst) {
        av_log(s, AV_LOG_ERROR,
               "Missing video stream, must be present\n");
        return AVERROR_INVALIDDATA;
    }

    /* A container time base need not be the coded picture rate. */
    c->sys = av_dv_codec_profile2(vst->codecpar->width, vst->codecpar->height,
                                vst->codecpar->format,
                                vst->codecpar->framerate.num ? av_inv_q(vst->codecpar->framerate) :
                                vst->avg_frame_rate.num ? av_inv_q(vst->avg_frame_rate) : vst->time_base);
    if (!c->sys) {
        av_log(s, AV_LOG_ERROR,
               "Could not find a valid video profile for size:%dx%d format:%s tb:%d%d\n",
               vst->codecpar->width, vst->codecpar->height,
               av_get_pix_fmt_name(vst->codecpar->format),
               vst->time_base.num, vst->time_base.den);
        return AVERROR_INVALIDDATA;
    }

    /* SMPTE profiles require 48kHz, other IEC sample rates are only
     * supported for 625/50 4:2:0 */
    if (!c->sys->dsf || c->sys->pix_fmt != AV_PIX_FMT_YUV420P) {
        for (i = 0; i < c->n_ast; i++) {
            if (c->ast[i]->codecpar->sample_rate != 48000) {
                av_log(s, AV_LOG_ERROR,
                       "Invalid sample rate %d for audio stream #%d for this video profile, must be 48000.\n",
                       c->ast[i]->codecpar->sample_rate, i);
                return AVERROR_INVALIDDATA;
            }
        }
    }

    /* one stereo pair per DIF channel, 720p has 4 DIF channels split in 2 frames */
    max_ast = c->sys->height == 720 ? 4 : c->sys->n_difchan;
    if (c->n_ast > max_ast) {
        av_log(s, AV_LOG_ERROR,
               "Invalid number of audio streams %d, only %d stereo pairs are allowed in this video profile.\n",
               c->n_ast, max_ast);
        return AVERROR_INVALIDDATA;
    }

    /* Ok, everything seems to be in working order */
    c->frames     = 0;
    c->has_video  = 0;
    c->pair_phase = -1;
    ff_parse_creation_time_metadata(s, &c->start_time, 1);

    for (i=0; i < c->n_ast; i++) {
        c->audio_data[i] = av_fifo_alloc2(DV_AUDIO_FRAME_BYTES, 1, AV_FIFO_FLAG_AUTO_GROW);
        if (!c->audio_data[i]) {
            return AVERROR(ENOMEM);
        }
        av_fifo_auto_grow_limit(c->audio_data[i], DV_AUDIO_FIFO_LIMIT);
    }

    return 0;
}

static int dv_write_header(AVFormatContext *s)
{
    int ret;
    DVMuxContext *dvc = s->priv_data;

    if ((ret = dv_init_mux(s)) < 0) {
        av_log(s, AV_LOG_ERROR, "Can't initialize DV format!\n"
                    "Make sure that you supply one DV video stream and\n"
                    "optional stereo PCM audio streams\n");
        return ret;
    }
    /* Both 720p families have the same constraints at init; the first
     * packet can determine the actual coded rate for the timecode. */
    return dvc->sys->height == 720 ? 0 : dv_init_timecode(s);
}

static int dv_write_trailer(AVFormatContext *s)
{
    DVMuxContext *c = s->priv_data;

    if (c->has_video) {
        av_log(s, c->frames ? AV_LOG_WARNING : AV_LOG_ERROR,
               "Discarding %d DV picture(s) with insufficient audio data.\n",
               c->has_video);
        if (!c->frames)
            return AVERROR(EINVAL);
    } else if (c->sys->height == 720 && (c->frames & 1)) {
        for (int i = 2; i < c->n_ast; i++) {
            if (av_fifo_can_read(c->audio_data[i])) {
                av_log(s, AV_LOG_WARNING,
                       "Discarding audio for an absent final second 720p picture.\n");
                break;
            }
        }
    }

    return 0;
}

static void dv_deinit(AVFormatContext *s)
{
    DVMuxContext *c = s->priv_data;

    for (int i = 0; i < c->n_ast; i++)
        av_fifo_freep2(&c->audio_data[i]);
}

const FFOutputFormat ff_dv_muxer = {
    .p.name            = "dv",
    .p.long_name       = NULL_IF_CONFIG_SMALL("DV (Digital Video)"),
    .p.extensions      = "dv",
    .priv_data_size    = sizeof(DVMuxContext),
    .p.audio_codec     = AV_CODEC_ID_PCM_S16LE,
    .p.video_codec     = AV_CODEC_ID_DVVIDEO,
    .flags_internal    = FF_OFMT_FLAG_ONLY_DEFAULT_CODECS,
    .write_header      = dv_write_header,
    .write_packet      = dv_write_packet,
    .write_trailer     = dv_write_trailer,
    .deinit            = dv_deinit,
};
