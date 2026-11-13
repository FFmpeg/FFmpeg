/*
 * General DV demuxer
 * Copyright (c) 2003 Roman Shaposhnik
 *
 * Many thanks to Dan Dennedy <dan@dennedy.org> for providing wealth
 * of DV technical info.
 *
 * Raw DV format
 * Copyright (c) 2002 Fabrice Bellard
 *
 * 50 Mbps (DVCPRO50) and 100 Mbps (DVCPRO HD) support
 * Copyright (c) 2006 Daniel Maas <dmaas@maasdigital.com>
 * Funded by BBC Research & Development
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

#include <time.h>
#include "avformat.h"
#include "avio_internal.h"
#include "demux.h"
#include "internal.h"
#include "libavcodec/dv_profile.h"
#include "libavcodec/dv.h"
#include "libavutil/channel_layout.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/intmath.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"
#include "libavutil/timecode.h"
#include "dv.h"
#include "libavutil/avassert.h"

#if CONFIG_DV_DEMUXER

// Must be kept in sync with AVPacket
typedef struct DVPacket {
    int64_t  pts;
    uint8_t *data;
    int      size;
    int      stream_index;
    int      flags;
    int64_t  pos;
    int64_t  duration;

    int sample_rate;
    int last_sample_rate;
} DVPacket;

struct DVDemuxContext {
    const AVDVProfile*  sys;    /* Current DV profile. E.g.: 525/60, 625/50 */
    AVFormatContext*  fctx;
    AVStream*         vst;
    AVStream*         ast[4];
    struct DVPacket   audio_pkt[4];
    uint8_t           audio_buf[4][8192];

    int64_t           next_pts_video;
    int64_t           next_pts_audio;
    int64_t           first_720p_audio_pts; /* first half of the current audio frame */
};

static inline uint16_t dv_audio_12to16(uint16_t sample)
{
    uint16_t shift, result;

    sample = (sample < 0x800) ? sample : sample | 0xf000;
    shift  = (sample & 0xf00) >> 8;

    if (shift < 0x2 || shift > 0xd) {
        result = sample;
    } else if (shift < 0x8) {
        shift--;
        result = (sample - (256 * shift)) << shift;
    } else {
        shift  = 0xe - shift;
        result = ((sample + ((256 * shift) + 1)) << shift) - 1;
    }

    return result;
}

static const uint8_t *dv_extract_pack(const uint8_t *frame, enum DVPackType t)
{
    int offs;
    int c;

    for (c = 0; c < 10; c++) {
        switch (t) {
        case DV_AUDIO_SOURCE:
            if (c&1)    offs = (80 * 6 + 80 * 16 * 0 + 3 + c*12000);
            else        offs = (80 * 6 + 80 * 16 * 3 + 3 + c*12000);
            break;
        case DV_AUDIO_CONTROL:
            if (c&1)    offs = (80 * 6 + 80 * 16 * 1 + 3 + c*12000);
            else        offs = (80 * 6 + 80 * 16 * 4 + 3 + c*12000);
            break;
        case DV_VIDEO_CONTROL:
            if (c&1)    offs = (80 * 3 + 8      + c*12000);
            else        offs = (80 * 5 + 48 + 5 + c*12000);
            break;
        default:
            return NULL;
        }
        if (frame[offs] == t)
            break;
    }

    return frame[offs] == t ? &frame[offs] : NULL;
}

static const int dv_audio_frequency[3] = {
    48000, 44100, 32000,
};

/* A slot with no supplied audio has all-FF audio DIF payloads. */
static int dv_audio_slot_empty(const uint8_t *channel, int difseg_size)
{
    uint8_t filler[77];

    memset(filler, 0xff, sizeof(filler));
    for (int seq = 0; seq < difseg_size; seq++) {
        const uint8_t *block = channel + seq * 12000 + 6 * 80;

        for (int i = 0; i < 9; i++, block += 16 * 80)
            if (memcmp(block + 3, filler, sizeof(filler)))
                return 0;
    }
    return 1;
}

/*
 * There's a couple of assumptions being made here:
 * 1. By default we silence erroneous (0x8000/16-bit 0x800/12-bit) audio samples.
 *    We can pass them upwards when libavcodec will be ready to deal with them.
 * 2. We don't do software emphasis.
 * 3. Audio is always returned as 16-bit linear samples: 12-bit nonlinear samples
 *    are converted into 16-bit linear ones.
 */
static void dv_extract_audio(DVDemuxContext *c, const uint8_t *frame,
                             int ipcm, int quant, unsigned valid_channels)
{
    const AVDVProfile *sys = c->sys;
    int chan, i, j, d, of, half_ch;
    uint16_t lc, rc;
    uint8_t *pcm;

    half_ch = sys->difseg_size / 2;

    if (ipcm + sys->n_difchan > (quant == 1 ? 2 : 4)) {
        av_log(NULL, AV_LOG_ERROR, "too many dv pcm frames\n");
        return;
    }

    /* for each DIF channel */
    for (chan = 0; chan < sys->n_difchan; chan++) {
        unsigned valid_halves = (valid_channels >> (2 * ipcm)) & 3;
        const DVPacket *pkt;
        int size;

        av_assert0(ipcm < 4);
        pkt = &c->audio_pkt[ipcm++];
        size = pkt->size;
        if (!size) {
            frame += sys->difseg_size * 12000;
            continue;
        }

        pcm = pkt->data;
        if (valid_halves != 3)
            memset(pcm, 0, size);

        /* for each DIF segment */
        for (i = 0; i < sys->difseg_size; i++) {
            if (!(valid_halves & (1U << (i >= half_ch)))) {
                frame += 12000;
                continue;
            }
            frame += 6 * 80; /* skip DIF segment header */
            if (quant == 1 && i == half_ch) {
                /* next stereo channel (12-bit mode only) */
                av_assert0(ipcm < 4);
                pkt = &c->audio_pkt[ipcm++];
                if (!pkt->size)
                    break;
                pcm = pkt->data;
            }

            /* for each AV sequence */
            for (j = 0; j < 9; j++) {
                for (d = 8; d < 80; d += 2 + quant) {
                    if (quant == 0) {  /* 16-bit quantization */
                        of = sys->audio_shuffle[i][j] +
                             (d - 8) / 2 * sys->audio_stride;
                        if (of * 2 >= size)
                            continue;

                        /* FIXME: maybe we have to admit that DV is a
                         * big-endian PCM */
                        pcm[of * 2]     = frame[d + 1];
                        pcm[of * 2 + 1] = frame[d];

                        if (pcm[of * 2 + 1] == 0x80 && pcm[of * 2] == 0x00)
                            pcm[of * 2 + 1] = 0;
                    } else {           /* 12-bit quantization */
                        lc = ((uint16_t)frame[d]     << 4) |
                             ((uint16_t)frame[d + 2] >> 4);
                        rc = ((uint16_t)frame[d + 1] << 4) |
                             ((uint16_t)frame[d + 2] & 0x0f);
                        lc = (lc == 0x800 ? 0 : dv_audio_12to16(lc));
                        rc = (rc == 0x800 ? 0 : dv_audio_12to16(rc));

                        of = sys->audio_shuffle[i % half_ch][j] +
                             (d - 8) / 3 * sys->audio_stride;
                        if (of * 2 >= size)
                            continue;

                        /* FIXME: maybe we have to admit that DV is a
                         * big-endian PCM */
                        pcm[of * 2]     = lc & 0xff;
                        pcm[of * 2 + 1] = lc >> 8;
                        of = sys->audio_shuffle[i % half_ch + half_ch][j] +
                             (d - 8) / 3 * sys->audio_stride;
                        /* FIXME: maybe we have to admit that DV is a
                         * big-endian PCM */
                        pcm[of * 2]     = rc & 0xff;
                        pcm[of * 2 + 1] = rc >> 8;
                    }
                }

                frame += 16 * 80; /* 15 Video DIFs + 1 Audio DIF */
            }
        }
    }
}

static int dv_hd_audio_pack_valid(const AVDVProfile *sys, const uint8_t *p)
{
    int freq = (p[4] >> 3) & 7;
    int samples = p[1] & 0x3f;

    if (p[0] != DV_AUDIO_SOURCE ||
        (p[3] & 0x3f) != (3 | sys->dsf << 5) || (p[4] & 7) ||
        freq >= FF_ARRAY_ELEMS(dv_audio_frequency))
        return 0;
    if (!sys->dsf)
        return !freq && (samples == 20 || samples == 22);

    /* Older FFmpeg muxers allowed 32 and 44.1 kHz in 50 Hz profiles. */
    return sys->audio_min_samples[freq] + samples == dv_audio_frequency[freq] / 25;
}

/* Use the first valid AAUX source pack in each audio block. */
static const uint8_t *dv_hd_audio_source(const AVDVProfile *sys,
                                        const uint8_t *channel, unsigned *halves,
                                        unsigned *invalid_halves,
                                        uint64_t *invalid_counts)
{
    const uint8_t *pack = NULL;
    int half_size = sys->difseg_size / 2;

    *halves = *invalid_halves = *invalid_counts = 0;
    for (int half = 0; half < 2; half++) {
        for (int i = 0; i < half_size; i++) {
            int seq = half * half_size + i;
            const uint8_t *p = channel + seq * 12000 + 80 * 6 + 3 +
                               (seq & 1 ? 0 : 3 * 16 * 80);
            int mode = p[2] & 0x0f;

            if (!dv_hd_audio_pack_valid(sys, p))
                continue;
            if (mode == 15) { /* Explicitly invalid audio block, ST 370 Table 19. */
                *invalid_halves |= 1U << half;
                /* All supported 50 Hz packs describe the same duration. */
                *invalid_counts |= UINT64_C(1) << (sys->dsf ? 24 : (p[1] & 0x3f));
                continue;
            }
            if (mode != half)
                continue;
            *invalid_halves &= ~(1U << half);
            if (pack && (((p[1] ^ pack[1]) & 0x3f) || ((p[4] ^ pack[4]) & 0x38)))
                return NULL;
            pack = p;
            *halves |= 1U << half;
            break;
        }
    }
    return pack;
}

static int dv_extract_audio_info(DVDemuxContext *c, const uint8_t *frame,
                                 int first, unsigned *valid_channels,
                                 int sizes[4], int *quantization)
{
    const uint8_t *packs[4] = { NULL };
    int audio_mask = 0, hd_sample_count = -1;
    unsigned invalid_slots = 0;
    uint64_t invalid_counts = 0;

    *quantization = 0;
    if (DV_PROFILE_IS_HD(c->sys)) {
        for (int ch = 0; ch < c->sys->n_difchan; ch++) {
            const uint8_t *channel = frame + ch * c->sys->difseg_size * 12000;
            unsigned halves, invalid_halves;
            uint64_t counts;
            const uint8_t *pack = dv_hd_audio_source(c->sys, channel,
                                                     &halves, &invalid_halves, &counts);

            if (!pack) {
                if (invalid_halves == 3) {
                    invalid_slots |= 1U << (first + ch);
                    if (c->ast[first + ch])
                        invalid_counts |= counts;
                }
                continue;
            }
            /* 60 Hz tracks share a sample count. At 50 Hz, supported
             * legacy rates all give the same packet duration. */
            if (!c->sys->dsf && hd_sample_count >= 0 && hd_sample_count != (pack[1] & 0x3f))
                continue;
            hd_sample_count = pack[1] & 0x3f;
            packs[first + ch] = pack;
            *valid_channels |= halves << (2 * (first + ch));
        }
        /* With no count in the second picture, use the duration already
         * established by its partner, expressed at the standard 48 kHz. */
        if (first && hd_sample_count < 0 && c->first_720p_audio_pts != AV_NOPTS_VALUE) {
            int samples = av_rescale(c->next_pts_audio - c->first_720p_audio_pts,
                                     48000, DV_TIMESCALE_AUDIO);
            if (c->sys->dsf ? samples == 1920 : samples == 1600 || samples == 1602)
                hd_sample_count = samples - c->sys->audio_min_samples[0];
        }
        /* When all established audio is explicitly marked invalid, its
         * AAUX can still provide cadence without supplying any PCM. */
        if (hd_sample_count < 0 && av_popcount64(invalid_counts) == 1)
            hd_sample_count = ff_ctzll(invalid_counts);
    } else {
        const uint8_t *pack = dv_extract_pack(frame, DV_AUDIO_SOURCE);
        int freq, stype, quant, stereo_pairs;

        if (!pack)
            return 0;
        freq  = pack[4] >> 3 & 0x07; /* 0 - 48 kHz, 1 - 44.1 kHz, 2 - 32 kHz */
        stype = pack[3]      & 0x1f; /* 0 - 2CH, 2 - 4CH, 3 - 8CH */
        quant = pack[4]      & 0x07; /* 0 - 16-bit linear, 1 - 12-bit nonlinear */

        if (freq >= FF_ARRAY_ELEMS(dv_audio_frequency)) {
            av_log(c->fctx, AV_LOG_ERROR,
                   "Unrecognized audio sample rate index (%d)\n", freq);
            return 0;
        }
        if (quant > 1)
            return 0;
        if (stype > 3) {
            av_log(c->fctx, AV_LOG_ERROR, "stype %d is invalid\n", stype);
            return 0;
        }

        stereo_pairs = ((int[4]) { 1, 0, 2, 4 })[stype];
        if (stereo_pairs == 1 && quant && freq == 2)
            stereo_pairs = 2;
        *valid_channels = 0xff;
        if (stype == 2 && !quant && c->sys->n_difchan == 2 &&
            dv_audio_slot_empty(frame + c->sys->difseg_size * 12000,
                                c->sys->difseg_size)) {
            if (c->ast[1])
                *valid_channels &= ~(3U << 2); /* silence an established pair */
            else
                stereo_pairs = 1;
        }
        for (int i = 0; i < stereo_pairs; i++)
            packs[i] = pack;
        *quantization = quant;
    }

    /* Dynamic handling of the audio streams in DV */
    for (int i = 0; i < FF_ARRAY_ELEMS(packs); i++) {
        const uint8_t *pack = packs[i];
        int samples, sr;

        if (pack) {
            int rate_index = (pack[4] >> 3) & 7;

            sr = dv_audio_frequency[rate_index];
            samples = c->sys->audio_min_samples[rate_index] + (pack[1] & 0x3f);
        } else {
            /* An established silent slot follows the cadence of its sibling. */
            if (hd_sample_count < 0 || !c->ast[i] || i < first ||
                i >= first + c->sys->n_difchan ||
                (!(invalid_slots & (1U << i)) &&
                 !dv_audio_slot_empty(frame + (i - first) * c->sys->difseg_size * 12000,
                                      c->sys->difseg_size)))
                continue;
            sr = c->sys->dsf ? c->audio_pkt[i].sample_rate : 48000;
            samples = c->sys->dsf ? sr / 25 : c->sys->audio_min_samples[0] + hd_sample_count;
        }
        sizes[i] = 4 * samples;
        if (!c->ast[i]) {
            c->ast[i] = avformat_new_stream(c->fctx, NULL);
            if (!c->ast[i])
                return AVERROR(ENOMEM);

            avpriv_set_pts_info(c->ast[i], 64, 1, DV_TIMESCALE_AUDIO);
            c->ast[i]->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
            c->ast[i]->codecpar->codec_id   = AV_CODEC_ID_PCM_S16LE;
            c->ast[i]->codecpar->ch_layout  = (AVChannelLayout)AV_CHANNEL_LAYOUT_STEREO;
            c->ast[i]->start_time           = 0;
            c->ast[i]->codecpar->bit_rate   = 2 * sr * 16;

            c->ast[i]->codecpar->sample_rate = sr;
            c->audio_pkt[i].last_sample_rate = sr;

            c->audio_pkt[i].size         = 0;
            c->audio_pkt[i].data         = c->audio_buf[i];
            c->audio_pkt[i].stream_index = c->ast[i]->index;
            c->audio_pkt[i].flags       |= AV_PKT_FLAG_KEY;
            c->audio_pkt[i].pts          = AV_NOPTS_VALUE;
            c->audio_pkt[i].duration     = 0;
            c->audio_pkt[i].pos          = -1;
        }

        c->audio_pkt[i].sample_rate = sr;
        audio_mask |= 1U << i;
    }

    return audio_mask;
}

static int dv_extract_video_info(DVDemuxContext *c, const uint8_t *frame)
{
    const uint8_t *vsc_pack;
    AVCodecParameters *par;
    int apt, is16_9;

    par = c->vst->codecpar;

    c->vst->avg_frame_rate = par->framerate = av_inv_q(c->sys->time_base);

    /* finding out SAR is a little bit messy */
    vsc_pack = dv_extract_pack(frame, DV_VIDEO_CONTROL);
    apt      = frame[4] & 0x07;
    is16_9   = vsc_pack && ff_dv_is_16_9(apt, vsc_pack);
    c->vst->sample_aspect_ratio = c->sys->sar[is16_9];
    par->bit_rate = av_rescale_q(c->sys->frame_size,
                                   (AVRational) { 8, 1 },
                                   c->sys->time_base);
    return c->sys->frame_size;
}

static int dv_extract_timecode(DVDemuxContext* c, const uint8_t* frame, char *tc)
{
    /* Prefer the standard time code copies in this DIF sequence. */
    static const uint8_t offsets[] = {
           80 + 6 + 8 * 3, 2 * 80 + 6 + 8 * 3,
           80 + 6 + 8 * 5, 2 * 80 + 6 + 8 * 5,
           80 + 6,         2 * 80 + 6, /* legacy SSYBs 0 and 6 */
    };
    // For PAL systems, drop frame bit is replaced by an arbitrary
    // bit so its value should not be considered. Drop frame timecode
    // is only relevant for NTSC systems.
    int prevent_df = c->sys->ltc_divisor == 25 || c->sys->ltc_divisor == 50;

    for (int i = 0; i < FF_ARRAY_ELEMS(offsets); i++) {
        const uint8_t *pack = frame + offsets[i];

        if (pack[0] != DV_TIMECODE)
            continue;
        /* Expose frame numbers at the video rate, including for 720p. */
        av_timecode_make_smpte_tc_string2(tc, av_inv_q(c->sys->time_base),
                                        AV_RB32(pack + 1), prevent_df, 1);
        return 1;
    }
    return 0;
}

/* The following 3 functions constitute our interface to the world */

static int dv_init_demux(AVFormatContext *s, DVDemuxContext *c)
{
    c->vst = avformat_new_stream(s, NULL);
    if (!c->vst)
        return AVERROR(ENOMEM);

    c->fctx                   = s;
    c->vst->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
    c->vst->codecpar->codec_id   = AV_CODEC_ID_DVVIDEO;
    c->vst->start_time        = 0;

    avpriv_set_pts_info(c->vst, 64, 1, DV_TIMESCALE_VIDEO);

    c->next_pts_audio = AV_NOPTS_VALUE;
    c->first_720p_audio_pts = AV_NOPTS_VALUE;

    /* Audio streams are added later as they are encountered. */
    s->ctx_flags |= AVFMTCTX_NOHEADER;

    return 0;
}

DVDemuxContext *avpriv_dv_init_demux(AVFormatContext *s)
{
    DVDemuxContext *c;

    c = av_mallocz(sizeof(DVDemuxContext));
    if (!c)
        return NULL;

    if (dv_init_demux(s, c)) {
        av_free(c);
        return NULL;
    }

    return c;
}

int avpriv_dv_get_packet(DVDemuxContext *c, AVPacket *pkt)
{
    int size = -1;
    int i;

    for (i = 0; i < FF_ARRAY_ELEMS(c->audio_pkt); i++) {
        if (c->ast[i] && c->audio_pkt[i].size) {
            DVPacket *dpkt = &c->audio_pkt[i];

            pkt->size         = dpkt->size;
            pkt->data         = dpkt->data;
            pkt->stream_index = dpkt->stream_index;
            pkt->flags        = dpkt->flags;
            pkt->pts          = dpkt->pts;
            pkt->duration     = dpkt->duration;
            pkt->pos          = dpkt->pos;

            dpkt->size = 0;
            size       = pkt->size;

            if (dpkt->last_sample_rate != dpkt->sample_rate) {
                int ret = ff_add_param_change(pkt, 0, 0, dpkt->sample_rate, 0, 0);
                if (ret < 0)
                    return ret;
                dpkt->last_sample_rate = dpkt->sample_rate;
            }

            break;
        }
    }

    return size;
}

int avpriv_dv_produce_packet(DVDemuxContext *c, AVPacket *pkt,
                             uint8_t *buf, int buf_size, int64_t pos)
{
    int64_t pts, duration;
    const AVRational audio_tb = { 1, DV_TIMESCALE_AUDIO };
    unsigned valid_channels = 0;
    int size = 0, i, quant, first, is_720p, audio_mask;
    int sizes[4] = { 0 };

    if (buf_size < DV_PROFILE_BYTES ||
        !(c->sys = av_dv_frame_profile(c->sys, buf, buf_size)) ||
        buf_size < c->sys->frame_size) {
        return AVERROR_INVALIDDATA;
    }

    /* The second 720p picture carries stereo pairs 2 and 3. */
    is_720p = c->sys->height == 720;
    first = is_720p && !(buf[1] & 0x0C) ? 2 : 0;
    audio_mask = dv_extract_audio_info(c, buf, first, &valid_channels, sizes, &quant);
    if (audio_mask < 0)
        return audio_mask;

    if (audio_mask) {
        int first_audio = ff_ctz(audio_mask);

        size = sizes[first_audio];
        duration = av_rescale_q(size / 4,
                                (AVRational){ 1, c->audio_pkt[first_audio].sample_rate },
                                audio_tb);

        if (first && c->first_720p_audio_pts != AV_NOPTS_VALUE) {
            pts = c->first_720p_audio_pts;
        } else {
            int64_t next_pts_video = av_rescale_q(c->next_pts_video, c->vst->time_base, audio_tb);

            /* An audio frame spans both 720p pictures (SMPTE 370M 3.1.4). */
            if (first)
                next_pts_video -= av_rescale_q(1, c->sys->time_base, audio_tb);

            /* Preserve sample continuity, even if the pair's audio is
             * only on the second picture. Re-anchor after a discontinuity. */
            pts = (c->next_pts_audio == AV_NOPTS_VALUE ||
                   FFABS(next_pts_video - c->next_pts_audio) >= duration) ?
                  next_pts_video : c->next_pts_audio;
            c->next_pts_audio = pts + duration;
        }
        c->first_720p_audio_pts = is_720p && !first ? pts : AV_NOPTS_VALUE;
    } else {
        /* End of a 720p audio frame with neither picture carrying audio. */
        if (first && c->first_720p_audio_pts == AV_NOPTS_VALUE)
            c->next_pts_audio = AV_NOPTS_VALUE;
        c->first_720p_audio_pts = AV_NOPTS_VALUE;
    }

    for (i = 0; i < FF_ARRAY_ELEMS(c->audio_pkt); i++) {
        DVPacket *dpkt = &c->audio_pkt[i];

        if (!(audio_mask & (1U << i))) {
            dpkt->size = 0;
            continue;
        }
        dpkt->pos      = pos;
        dpkt->size     = sizes[i];
        dpkt->pts      = pts;
        dpkt->duration = duration;
    }
    if (audio_mask)
        dv_extract_audio(c, buf, first, quant, valid_channels);

    /* return the video packet, if the caller wants it */
    if (pkt) {
        size = dv_extract_video_info(c, buf);

        pkt->data         = buf;
        pkt->pos          = pos;
        pkt->size         = size;
        pkt->flags       |= AV_PKT_FLAG_KEY;
        pkt->stream_index = c->vst->index;
        pkt->pts          = c->next_pts_video;
        pkt->duration     = av_rescale_q(1, c->sys->time_base, c->vst->time_base);

        c->next_pts_video += pkt->duration;
    }

    return size;
}

static int64_t dv_frame_offset(AVFormatContext *s, DVDemuxContext *c,
                               int64_t *timestamp)
{
    // FIXME: sys may be wrong if last dv_read_packet() failed (buffer is junk)
    FFFormatContext *const si = ffformatcontext(s);
    const int frame_size = c->sys->frame_size;
    int64_t  frame_count = av_rescale_q(*timestamp, c->vst->time_base, c->sys->time_base);
    int64_t offset;
    int64_t size       = avio_size(s->pb) - si->data_offset;
    int64_t max_offset = ((size - 1) / frame_size) * frame_size;

    offset = frame_size * frame_count;

    if (size >= 0 && offset > max_offset)
        offset = max_offset;
    else if (offset < 0)
        offset = 0;

    *timestamp = av_rescale_q(offset / frame_size, c->sys->time_base, c->vst->time_base);

    return offset + si->data_offset;
}

void ff_dv_ts_reset(DVDemuxContext *c, int64_t ts)
{
    c->next_pts_video = ts;
    c->first_720p_audio_pts = AV_NOPTS_VALUE;
    c->next_pts_audio = (!c->sys || c->sys->height == 720 || !c->ast[0]) ? AV_NOPTS_VALUE :
                        av_rescale_q(ts, c->vst->time_base, c->ast[0]->time_base);

    c->audio_pkt[0].size = c->audio_pkt[1].size = 0;
    c->audio_pkt[2].size = c->audio_pkt[3].size = 0;
}

/************************************************************
 * Implementation of the easiest DV storage of all -- raw DV.
 ************************************************************/

typedef struct RawDVContext {
    DVDemuxContext  dv_demux;
    uint8_t         buf[DV_MAX_FRAME_SIZE];
} RawDVContext;

static int dv_read_timecode(AVFormatContext *s) {
    int ret;
    char timecode[AV_TIMECODE_STR_SIZE];
    int64_t pos = avio_tell(s->pb);

    // Read 3 DIF blocks: Header block and 2 Subcode blocks.
#define PARTIAL_FRAME_SIZE (3 * 80)
    uint8_t partial_frame[PARTIAL_FRAME_SIZE];
    RawDVContext *c = s->priv_data;

    ret = avio_read(s->pb, partial_frame, PARTIAL_FRAME_SIZE);
    if (ret < 0)
        goto finish;

    if (ret < PARTIAL_FRAME_SIZE) {
        ret = -1;
        goto finish;
    }

    ret = dv_extract_timecode(&c->dv_demux, partial_frame, timecode);
    if (ret)
        av_dict_set(&s->metadata, "timecode", timecode, 0);
    else
        av_log(s, AV_LOG_ERROR, "Detected timecode is invalid\n");

finish:
    avio_seek(s->pb, pos, SEEK_SET);
    return ret;
}

/* Channels 2-3 start a picture in 720p, but are part of a 1080 frame. */
static const AVDVProfile *dv_second_720p_picture_profile(const uint8_t *buf, int size)
{
    const AVDVProfile *sys;

    if (size < DV_PROFILE_BYTES ||
        (AV_RB32(buf) & 0xffffff7f) != 0x1f03003f ||
        buf[80 * 5 + 48] != DV_VIDEO_SOURCE)
        return NULL;

    sys = av_dv_frame_profile(NULL, buf, DV_PROFILE_BYTES);
    return sys && sys->height == 720 ? sys : NULL;
}

static int dv_read_header(AVFormatContext *s)
{
    unsigned state, marker_pos = 0;
    RawDVContext *c = s->priv_data;
    int64_t ret64;
    int ret;

    if ((ret = dv_init_demux(s, &c->dv_demux)) < 0)
        return ret;

    if ((ret = ffio_ensure_seekback(s->pb, DV_PROFILE_BYTES)) < 0)
        return ret;

    state = avio_rb32(s->pb);
    if ((state & 0xffffff7f) == 0x1f03003f) {
        AV_WB32(c->buf, state);
        ret = avio_read(s->pb, c->buf + 4, DV_PROFILE_BYTES - 4);
        if (ret < 0)
            return ret;
        c->dv_demux.sys = dv_second_720p_picture_profile(c->buf, ret + 4);
        ret64 = avio_seek(s->pb, c->dv_demux.sys ? -ret - 4 : -ret, SEEK_CUR);
        if (ret64 < 0)
            return (int)ret64;
        if (c->dv_demux.sys)
            goto found_profile;
    }
    while ((state & 0xffffff7f) != 0x1f07003f) {
        if (avio_feof(s->pb)) {
            av_log(s, AV_LOG_ERROR, "Cannot find DV header.\n");
            return AVERROR_INVALIDDATA;
        }
        if (state == 0x003f0700 || state == 0xff3f0700)
            marker_pos = avio_tell(s->pb);
        if (state == 0xff3f0701 && avio_tell(s->pb) - marker_pos == 80) {
            avio_seek(s->pb, -163, SEEK_CUR);
            state = avio_rb32(s->pb);
            break;
        }
        state = (state << 8) | avio_r8(s->pb);
    }
    AV_WB32(c->buf, state);

    if ((ret = ffio_read_size(s->pb, c->buf + 4, DV_PROFILE_BYTES - 4)) < 0)
        return ret;
    if ((ret64 = avio_seek(s->pb, -DV_PROFILE_BYTES, SEEK_CUR)) < 0)
        return (int)ret64;

    c->dv_demux.sys = av_dv_frame_profile(c->dv_demux.sys,
                                           c->buf,
                                           DV_PROFILE_BYTES);
    if (!c->dv_demux.sys) {
        av_log(s, AV_LOG_ERROR,
               "Can't determine profile of DV input stream.\n");
        return AVERROR_INVALIDDATA;
    }

found_profile:
    s->bit_rate = av_rescale_q(c->dv_demux.sys->frame_size,
                               (AVRational) { 8, 1 },
                               c->dv_demux.sys->time_base);
    c->dv_demux.vst->codecpar->framerate = av_inv_q(c->dv_demux.sys->time_base);

    if (s->pb->seekable & AVIO_SEEKABLE_NORMAL)
        dv_read_timecode(s);

    return 0;
}

static int dv_read_packet(AVFormatContext *s, AVPacket *pkt)
{
    int size;
    RawDVContext *c = s->priv_data;

    size = avpriv_dv_get_packet(&c->dv_demux, pkt);

    if (size < 0) {
        int ret;
        int64_t pos = avio_tell(s->pb);
        if (!c->dv_demux.sys)
            return AVERROR_INVALIDDATA;
        size = c->dv_demux.sys->frame_size;
        ret = avio_read(s->pb, c->buf, size);
        if (ret < 0) {
            return ret;
        } else if (ret == 0) {
            return AVERROR_INVALIDDATA;
        }

        size = avpriv_dv_produce_packet(&c->dv_demux, pkt, c->buf, size, pos);
    }

    return size;
}

static int dv_read_seek(AVFormatContext *s, int stream_index,
                        int64_t timestamp, int flags)
{
    RawDVContext *r   = s->priv_data;
    DVDemuxContext *c = &r->dv_demux;
    int64_t offset;

    // seek using the video stream
    if (stream_index != c->vst->index)
        timestamp = av_rescale_q(timestamp, s->streams[stream_index]->time_base,
                                 c->vst->time_base);

    offset = dv_frame_offset(s, c, &timestamp);

    if (avio_seek(s->pb, offset, SEEK_SET) < 0)
        return -1;

    ff_dv_ts_reset(c, timestamp);
    return 0;
}

static int dv_probe(const AVProbeData *p)
{
    unsigned marker_pos = 0;
    int i;
    int matches           = 0;
    int firstmatch        = 0;
    int secondary_matches = 0;

    if (p->buf_size < 5)
        return 0;

    if (dv_second_720p_picture_profile(p->buf, p->buf_size))
        matches = firstmatch = 1;

    for (i = 0; i < p->buf_size-4; i++) {
        unsigned state = AV_RB32(p->buf+i);
        if ((state & 0x0007f840) == 0x00070000) {
            // any section header, also with seq/chan num != 0,
            // should appear around every 12000 bytes, at least 10 per frame
            if ((state & 0xff07ff7f) == 0x1f07003f) {
                secondary_matches++;
                if ((state & 0xffffff7f) == 0x1f07003f) {
                    matches++;
                    if (!i)
                        firstmatch = 1;
                }
            }
            if (state == 0x003f0700 || state == 0xff3f0700)
                marker_pos = i;
            if (state == 0xff3f0701 && i - marker_pos == 80)
                matches++;
        }
    }

    if (matches && p->buf_size / matches < 1024 * 1024) {
        if (matches > 4 || firstmatch ||
            (secondary_matches >= 10 &&
             p->buf_size / secondary_matches < 24000))
            // not max to avoid dv in mov to match
            return AVPROBE_SCORE_MAX * 3 / 4;
        return AVPROBE_SCORE_MAX / 4;
    }
    return 0;
}

const FFInputFormat ff_dv_demuxer = {
    .p.name         = "dv",
    .p.long_name    = NULL_IF_CONFIG_SMALL("DV (Digital Video)"),
    .p.extensions   = "dv,dif",
    .priv_data_size = sizeof(RawDVContext),
    .read_probe     = dv_probe,
    .read_header    = dv_read_header,
    .read_packet    = dv_read_packet,
    .read_seek      = dv_read_seek,
};

#else // CONFIG_DV_DEMUXER
DVDemuxContext *avpriv_dv_init_demux(AVFormatContext *s)
{
    return NULL;
}

int avpriv_dv_get_packet(DVDemuxContext *c, AVPacket *pkt)
{
    return AVERROR(ENOSYS);
}

int avpriv_dv_produce_packet(DVDemuxContext *c, AVPacket *pkt,
                             uint8_t *buf, int buf_size, int64_t pos)
{
    return AVERROR(ENOSYS);
}
#endif // CONFIG_DV_DEMUXER
