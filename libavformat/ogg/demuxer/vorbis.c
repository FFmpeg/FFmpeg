/*
 * Copyright (C) 2005  Michael Ahlberg, Måns Rullgård
 *
 * Permission is hereby granted, free of charge, to any person
 * obtaining a copy of this software and associated documentation
 * files (the "Software"), to deal in the Software without
 * restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies
 * of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 *  The above copyright notice and this permission notice shall be
 *  included in all copies or substantial portions of the Software.
 *
 *  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 *  EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 *  MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 *  NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 *  HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 *  WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 *  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 *  DEALINGS IN THE SOFTWARE.
 */

#include <stdlib.h>

#include "libavutil/dict.h"
#include "libavutil/mem.h"

#include "libavcodec/bytestream.h"
#include "libavcodec/vorbis_parser.h"

#include "libavformat/avformat.h"
#include "libavformat/demux.h"
#include "libavformat/internal.h"
#include "libavformat/ogg/demuxer.h"
#include "libavformat/vorbis/comment.h"
#include "libavformat/replaygain.h"

/*
 * Parse the vorbis header
 *
 * Vorbis Identification header from Vorbis_I_spec.html#vorbis-spec-codec
 * [vorbis_version] = read 32 bits as unsigned integer | Not used
 * [audio_channels] = read 8 bit integer as unsigned | Used
 * [audio_sample_rate] = read 32 bits as unsigned integer | Used
 * [bitrate_maximum] = read 32 bits as signed integer | Not used yet
 * [bitrate_nominal] = read 32 bits as signed integer | Not used yet
 * [bitrate_minimum] = read 32 bits as signed integer | Used as bitrate
 * [blocksize_0] = read 4 bits as unsigned integer | Not Used
 * [blocksize_1] = read 4 bits as unsigned integer | Not Used
 * [framing_flag] = read one bit | Not Used
 */

enum VorbisPacketType {
    VORBIS_PACKET_DATA,
    VORBIS_PACKET_ID,
    VORBIS_PACKET_COMMENT,
    VORBIS_PACKET_SETUP,
    VORBIS_PACKET_RESERVED,
};

struct oggvorbis_private {
    unsigned int len[3];
    unsigned char *packet[3];
    enum VorbisPacketType last_packet; ///< type of the last packet seen by vorbis_packet()
    AVVorbisParseContext *vp;
    int64_t bos_page_pos;
    int ts_offset;
    int64_t last_page_granule;
    int eos_page_duration;
    int start_trim; ///< samples before time zero, trimmed after the priming packet
    int initial_link_started; ///< the first data page of the initial link was read
};

static int fixup_vorbis_headers(AVFormatContext *as,
                                struct oggvorbis_private *priv,
                                uint8_t **buf)
{
    int i, offset, len, err;
    int buf_len;
    unsigned char *ptr;
    uint64_t total_len;

    total_len = (uint64_t)priv->len[0] + priv->len[1] + priv->len[2];
    if (total_len + total_len / 255 + 64 > INT_MAX)
        return AVERROR_INVALIDDATA;

    len = total_len;
    buf_len = len + len / 255 + 64;

    if (*buf)
        return AVERROR_INVALIDDATA;

    ptr = *buf = av_realloc(NULL, buf_len);
    if (!ptr)
        return AVERROR(ENOMEM);
    memset(*buf, '\0', buf_len);

    ptr[0]  = 2;
    offset  = 1;
    offset += av_xiphlacing(&ptr[offset], priv->len[0]);
    offset += av_xiphlacing(&ptr[offset], priv->len[1]);
    for (i = 0; i < 3; i++) {
        memcpy(&ptr[offset], priv->packet[i], priv->len[i]);
        offset += priv->len[i];
        av_freep(&priv->packet[i]);
    }
    if ((err = av_reallocp(buf, offset + AV_INPUT_BUFFER_PADDING_SIZE)) < 0)
        return err;
    return offset;
}

static void vorbis_cleanup(AVFormatContext *s, int idx)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os = ogg->streams + idx;
    struct oggvorbis_private *priv = os->private;
    int i;
    if (os->private) {
        av_vorbis_parse_free(&priv->vp);
        for (i = 0; i < 3; i++)
            av_freep(&priv->packet[i]);
    }
}

int ff_vorbis_update_metadata(AVFormatContext *s, AVStream *st,
                              const uint8_t *buf, int size)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os = ogg->streams + st->index;
    int ret;

    /* New metadata packet; release old data. */
    av_dict_free(&st->metadata);
    ret = ff_vorbis_comment_read_stream(s, st, buf, size);
    if (ret < 0)
        return ret;

    /* Update the metadata if possible. */
    av_freep(&os->new_metadata);
    if (st->metadata) {
        os->new_metadata = av_packet_pack_dictionary(st->metadata, &os->new_metadata_size);
    /* Send an empty dictionary to indicate that metadata has been cleared. */
    } else {
        os->new_metadata = av_mallocz(1);
        os->new_metadata_size = 0;
    }

    return ret;
}

static int vorbis_parse_header(AVFormatContext *s, AVStream *st,
                               const uint8_t *p, unsigned int psize)
{
    unsigned blocksize, bs0, bs1;
    int srate;
    int channels;

    if (psize != 30)
        return AVERROR_INVALIDDATA;

    p += 7; /* skip "\001vorbis" tag */

    if (bytestream_get_le32(&p) != 0) /* vorbis_version */
        return AVERROR_INVALIDDATA;

    channels = bytestream_get_byte(&p);
    if (st->codecpar->ch_layout.nb_channels &&
        channels != st->codecpar->ch_layout.nb_channels) {
        av_log(s, AV_LOG_ERROR, "Channel change is not supported\n");
        return AVERROR_PATCHWELCOME;
    }
    st->codecpar->ch_layout.nb_channels = channels;
    srate               = bytestream_get_le32(&p);
    p += 4; // skip maximum bitrate
    st->codecpar->bit_rate = bytestream_get_le32(&p); // nominal bitrate
    p += 4; // skip minimum bitrate

    blocksize = bytestream_get_byte(&p);
    bs0       = blocksize & 15;
    bs1       = blocksize >> 4;

    if (bs0 > bs1)
        return AVERROR_INVALIDDATA;
    if (bs0 < 6 || bs1 > 13)
        return AVERROR_INVALIDDATA;

    if (bytestream_get_byte(&p) != 1) /* framing_flag */
        return AVERROR_INVALIDDATA;

    st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    st->codecpar->codec_id   = AV_CODEC_ID_VORBIS;

    if (srate > 0) {
        if (st->codecpar->sample_rate &&
            srate != st->codecpar->sample_rate) {
            av_log(s, AV_LOG_ERROR, "Sample rate change is not supported\n");
            return AVERROR_PATCHWELCOME;
        }

        st->codecpar->sample_rate = srate;
        avpriv_set_pts_info(st, 64, 1, srate);
    }

    return 1;
}

static int vorbis_update_metadata(AVFormatContext *s, int idx)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os = ogg->streams + idx;
    AVStream *st = s->streams[idx];

    if (os->psize <= 8)
        return 0;

    return ff_vorbis_update_metadata(s, st, os->buf + os->pstart + 7,
                                     os->psize - 8);
}

static int vorbis_header(AVFormatContext *s, int idx)
{
    struct ogg *ogg = s->priv_data;
    AVStream *st    = s->streams[idx];
    struct ogg_stream *os = ogg->streams + idx;
    struct oggvorbis_private *priv;
    int pkt_type = os->buf[os->pstart];

    if (!os->private)
        os->private = av_mallocz(sizeof(struct oggvorbis_private));

    if (!os->private)
        return AVERROR(ENOMEM);

    priv = os->private;
    priv->bos_page_pos = -1;

    if (!(pkt_type & 1))
        return priv->vp ? 0 : AVERROR_INVALIDDATA;

    if (pkt_type > 5) {
        av_log(s, AV_LOG_VERBOSE, "Ignoring packet with unknown type %d\n", pkt_type);
        return 1;
    }

    if (os->psize < 1)
        return AVERROR_INVALIDDATA;

    if (priv->packet[pkt_type >> 1])
        return AVERROR_INVALIDDATA;
    if (pkt_type > 1 && !priv->packet[0] || pkt_type > 3 && !priv->packet[1])
        return priv->vp ? 0 : AVERROR_INVALIDDATA;

    priv->len[pkt_type >> 1]    = os->psize;
    priv->packet[pkt_type >> 1] = av_memdup(os->buf + os->pstart, os->psize);
    if (!priv->packet[pkt_type >> 1])
        return AVERROR(ENOMEM);
    if (pkt_type == 1)
        return vorbis_parse_header(s, st, os->buf + os->pstart, os->psize);

    if (pkt_type == 3) {
        if (vorbis_update_metadata(s, idx) >= 0 && priv->len[1] > 10) {
            unsigned new_len;

            int ret = ff_replaygain_export(st, st->metadata);
            if (ret < 0)
                return ret;

            // drop all metadata we parsed and which is not required by libvorbis
            new_len = 7 + 4 + AV_RL32(priv->packet[1] + 7) + 4 + 1;
            if (new_len >= 16 && new_len < os->psize) {
                AV_WL32(priv->packet[1] + new_len - 5, 0);
                priv->packet[1][new_len - 1] = 1;
                priv->len[1]                 = new_len;
            }
        }
    } else {
        int ret;

        if (priv->vp)
             return AVERROR_INVALIDDATA;

        ret = fixup_vorbis_headers(s, priv, &st->codecpar->extradata);
        if (ret < 0) {
            st->codecpar->extradata_size = 0;
            return ret;
        }
        st->codecpar->extradata_size = ret;

        priv->vp = av_vorbis_parse_init(st->codecpar->extradata, st->codecpar->extradata_size);
        if (!priv->vp) {
            av_freep(&st->codecpar->extradata);
            st->codecpar->extradata_size = 0;
            return AVERROR_UNKNOWN;
        }
    }

    return 1;
}

/**
 * Check that a packet follows the identification, comment, setup order of a
 * chained stream's headers, and record it as the last packet.
 *
 * An identification header starts a new set. A misplaced packet discards the
 * buffered headers, so an incomplete or misordered set is never packed.
 * Reserved packet types are ignored, per Vorbis I §1.3.2.
 *
 * @return 0 if the packet is in order, AVERROR_INVALIDDATA otherwise
 */
static int vorbis_check_packet_order(AVFormatContext *s,
                                     struct oggvorbis_private *priv,
                                     enum VorbisPacketType type)
{
    enum VorbisPacketType last = priv->last_packet;
    const char *error = NULL;

    switch (type) {
    case VORBIS_PACKET_RESERVED:
        return 0;
    case VORBIS_PACKET_DATA:
        if (last == VORBIS_PACKET_ID || last == VORBIS_PACKET_COMMENT)
            error = "data packet before the setup header";
        break;
    case VORBIS_PACKET_ID:
        if (last == VORBIS_PACKET_ID || last == VORBIS_PACKET_COMMENT)
            error = "identification header before the setup header";
        break;
    case VORBIS_PACKET_COMMENT:
        if (last != VORBIS_PACKET_ID)
            error = "comment header without identification header";
        break;
    case VORBIS_PACKET_SETUP:
        if (last != VORBIS_PACKET_COMMENT)
            error = "setup header without comment header";
        break;
    }

    if (error)
        av_log(s, AV_LOG_WARNING,
               "Invalid chained stream headers: %s, discarding them\n", error);

    if (error || type == VORBIS_PACKET_ID)
        for (int i = 0; i < 3; i++)
            av_freep(&priv->packet[i]);

    priv->last_packet = error && type != VORBIS_PACKET_ID ? VORBIS_PACKET_DATA : type;
    return error ? AVERROR_INVALIDDATA : 0;
}

/**
 * Timestamp of the current packet, the first one of its page, from the page
 * granule and the durations of the packets the page completes. If requested,
 * also report the duration of the next packet, if it completes on this page.
 */
static int64_t vorbis_page_start_pts(struct ogg_stream *os,
                                     struct oggvorbis_private *priv,
                                     int *next_duration)
{
    int64_t page_duration = os->pduration;
    int flags = 0;
    uint8_t *first_next = os->buf + os->pstart + os->psize;
    uint8_t *last_pkt = first_next;
    uint8_t *next_pkt = first_next;

    for (int seg = os->segp; seg < os->nsegs; seg++) {
        next_pkt += os->segments[seg];
        if (os->segments[seg] < 255 && next_pkt != last_pkt) {
            int pkt_flags = 0;
            int d = av_vorbis_parse_frame_flags(priv->vp, last_pkt, 1, &pkt_flags);
            if (d < 0) {
                page_duration = os->granule;
                break;
            }
            if (next_duration && last_pkt == first_next)
                *next_duration = d;
            page_duration += d;
            last_pkt = next_pkt;
        }
    }
    /* Restore the parser state to the one following the current packet. */
    av_vorbis_parse_frame_flags(priv->vp, os->buf + os->pstart, 1, &flags);

    return os->granule - page_duration;
}

static int vorbis_packet(AVFormatContext *s, int idx)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os = ogg->streams + idx;
    struct oggvorbis_private *priv = os->private;
    int duration, flags = 0;
    int bos, skip_packet = 0;
    int ret;

    if (os->psize == 0)
        return AVERROR_INVALIDDATA;

    if (!priv->vp)
        return AVERROR_INVALIDDATA;

    /* Track the page holding the first data packet by its file position,
     * which stays stable when probing rescans the start of the stream. */
    if (priv->bos_page_pos < 0)
        priv->bos_page_pos = os->page_pos;

    bos = os->page_start && os->page_pos == priv->bos_page_pos;

    if (bos || (os->page_start && os->lastpts == AV_NOPTS_VALUE)) {
        av_vorbis_parse_reset(priv->vp);
        priv->start_trim = 0;
    }
    if (bos)
        priv->last_page_granule = 0;

    /* The priming packet returns no samples, so the packet after it carries
     * the start trim. It is on the same page: a seek may read the priming
     * packet alone, then resume anywhere. */
    os->start_trimming = os->page_pos == priv->bos_page_pos ? priv->start_trim : 0;
    priv->start_trim   = 0;

    duration = av_vorbis_parse_frame_flags(priv->vp, os->buf + os->pstart, 1, &flags);
    if (duration < 0) {
        os->pflags |= AV_PKT_FLAG_CORRUPT;
        return 0;
    }
    os->pduration = duration;

    /* Save ts_offset from the very first chained stream to account for the
     * first priming packet. This only shifts timestamps; the Vorbis decoder
     * discards the leading priming samples itself, so we do not set
     * codecpar->initial_padding. */
    if (!priv->ts_offset)
        priv->ts_offset = os->pduration;

    /* Initial position shift to account for encoder delay, or page scan
     * to recover the page start timestamp after a seek. */
    if (bos) {
        int64_t first_pts = AV_NOPTS_VALUE;
        int64_t trim = 0;
        int overlap = 0;

        if (!(os->flags & OGG_FLAG_EOS) && (int64_t)os->granule > 0)
            first_pts = vorbis_page_start_pts(os, priv, &overlap);
        if (first_pts != AV_NOPTS_VALUE)
            trim = -first_pts - os->pduration;

        /* Vorbis I A.2 limits start trim to the overlap of the first
         * two audio packets. Do not discard later packets on a bad granule. */
        if (trim > 0 && trim <= overlap) {
            priv->start_trim = trim;
            os->lastpts =
            os->lastdts = first_pts;
            if (s->streams[idx]->start_time == AV_NOPTS_VALUE)
                s->streams[idx]->start_time = 0;
            /* The packets of this page are indexed before zero, and the
             * primer may start on an earlier page. */
            if (!priv->initial_link_started)
                av_add_index_entry(s->streams[idx], os->sync_pos, 0, 0, 0,
                                   AVINDEX_KEYFRAME);
        } else {
            if (os->lastpts != AV_NOPTS_VALUE) {
                if (s->streams[idx]->start_time == AV_NOPTS_VALUE) {
                    s->streams[idx]->start_time = os->lastpts;
                    if (s->streams[idx]->duration != AV_NOPTS_VALUE)
                        s->streams[idx]->duration -= s->streams[idx]->start_time;
                }
                os->lastpts -= priv->ts_offset;
            }
            if (os->lastdts != AV_NOPTS_VALUE)
                os->lastdts -= priv->ts_offset;
        }
        priv->initial_link_started = 1;
    } else if (os->page_start && os->lastpts == AV_NOPTS_VALUE &&
               !(os->flags & OGG_FLAG_EOS) && (int64_t)os->granule >= 0) {
        os->lastpts =
        os->lastdts = vorbis_page_start_pts(os, priv, NULL);
    }

    /* Broken files may have granule=0 on pages that contain audio data.
     * In that case timestamps are unreliable, so discard them.
     * See https://trac.ffmpeg.org/ticket/3710 */
    if (!os->granule && os->pduration)
        os->lastpts = os->lastdts = AV_NOPTS_VALUE;

    if (os->flags & OGG_FLAG_EOS) {
        /* The priming packet returns no samples. */
        int samples = bos ? 0 : os->pduration;

        /* Reset at the start of the EOS page to avoid carrying over stale
         * duration from a previously processed EOS page, as can happen on
         * short or chained ogg streams and when probing rescans the page.
         * os->segp has already been advanced past the current packet by
         * ogg_packet(), so rely on os->page_start to detect the page start. */
        if (os->page_start)
            priv->eos_page_duration = 0;

        if (os->segp != os->nsegs) {
            priv->eos_page_duration += samples;
        } else {
            int64_t skip = priv->eos_page_duration + samples -
                           (os->granule - priv->last_page_granule);
            if (skip > 0)
                os->end_trimming = skip;
        }
    } else
        priv->last_page_granule = os->granule;

    /* Handle in-stream header packets from chained streams. The packet is
     * skipped; the headers are buffered and attached as extradata to the
     * first data packet that follows. */
    if (flags & VORBIS_FLAG_HEADER) {
        vorbis_check_packet_order(s, priv, VORBIS_PACKET_ID);

        ret = vorbis_parse_header(s, s->streams[idx], os->buf + os->pstart, os->psize);
        if (ret < 0)
            return ret;

        ret = av_reallocp(&priv->packet[0], os->psize);
        if (ret < 0)
            return ret;

        memcpy(priv->packet[0], os->buf + os->pstart, os->psize);
        priv->len[0] = os->psize;

        skip_packet = 1;
    }

    if (flags & VORBIS_FLAG_COMMENT) {
        if (vorbis_check_packet_order(s, priv, VORBIS_PACKET_COMMENT) < 0)
            return 1;

        ret = vorbis_update_metadata(s, idx);
        if (ret < 0)
            return ret;

        ret = av_reallocp(&priv->packet[1], os->psize);
        if (ret < 0)
            return ret;

        memcpy(priv->packet[1], os->buf + os->pstart, os->psize);
        priv->len[1] = os->psize;

        flags = 0;
        skip_packet = 1;
    }

    if (flags & VORBIS_FLAG_SETUP) {
        if (vorbis_check_packet_order(s, priv, VORBIS_PACKET_SETUP) < 0)
            return 1;

        ret = av_reallocp(&priv->packet[2], os->psize);
        if (ret < 0)
            return ret;

        memcpy(priv->packet[2], os->buf + os->pstart, os->psize);
        priv->len[2] = os->psize;

        skip_packet = 1;
    }

    if (!skip_packet)
        vorbis_check_packet_order(s, priv, os->buf[os->pstart] & 1 ?
                                  VORBIS_PACKET_RESERVED : VORBIS_PACKET_DATA);

    /* All three headers for the new chained stream have been collected;
     * pack them into new extradata to be attached to the next data packet. */
    if (priv->packet[0] && priv->packet[1] && priv->packet[2]) {
        av_freep(&os->new_extradata);
        ret = fixup_vorbis_headers(s, priv, &os->new_extradata);
        if (ret < 0) {
            os->new_extradata_size = 0;
            return ret;
        }
        os->new_extradata_size = ret;

        av_vorbis_parse_free(&priv->vp);
        priv->vp = av_vorbis_parse_init(os->new_extradata, os->new_extradata_size);
        if (!priv->vp) {
            av_log(s, AV_LOG_ERROR, "Failed to re-initialize Vorbis parser\n");
            return AVERROR_INVALIDDATA;
        }

        /* Reset bos_page_pos so the next packet will initialize it for the
         * new chained stream. */
        priv->bos_page_pos = -1;
    }

    return skip_packet;
}

const struct ogg_codec ff_vorbis_codec = {
    .magic     = "\001vorbis",
    .magicsize = 7,
    .header    = vorbis_header,
    .packet    = vorbis_packet,
    .cleanup   = vorbis_cleanup,
    .nb_header = 3,
};
