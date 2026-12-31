/*
 * Ogg bitstream support
 * Luca Barbato <lu_zero@gentoo.org>
 * Based on tcvp implementation
 */

/*
    Copyright (C) 2005  Michael Ahlberg, Måns Rullgård

    Permission is hereby granted, free of charge, to any person
    obtaining a copy of this software and associated documentation
    files (the "Software"), to deal in the Software without
    restriction, including without limitation the rights to use, copy,
    modify, merge, publish, distribute, sublicense, and/or sell copies
    of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be
    included in all copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
    EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
    NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
    HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
    WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
    DEALINGS IN THE SOFTWARE.
 */

#include <stdio.h>
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavformat/avio_internal.h"
#include "libavformat/demux.h"
#include "demuxer.h"
#include "libavformat/avformat.h"
#include "libavformat/internal.h"

#define MAX_PAGE_SIZE 65307
#define DECODER_BUFFER_SIZE MAX_PAGE_SIZE

static const struct ogg_codec * const ogg_codecs[] = {
    &ff_skeleton_codec,
    &ff_dirac_codec,
    &ff_speex_codec,
    &ff_vorbis_codec,
    &ff_theora_codec,
    &ff_flac_codec,
    &ff_opus_codec,
    &ff_vp8_codec,
    &ff_old_dirac_codec,
    &ff_old_flac_codec,
    &ff_ogm_video_codec,
    &ff_ogm_audio_codec,
    &ff_ogm_text_codec,
    &ff_ogm_old_codec,
    NULL
};

static int64_t ogg_calc_pts(AVFormatContext *s, int idx, int64_t *dts);
static int ogg_new_stream(AVFormatContext *s, uint32_t serial);
static int ogg_restore(AVFormatContext *s);

static void free_stream(AVFormatContext *s, int i)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *stream = &ogg->streams[i];

    av_freep(&stream->buf);
    if (stream->codec &&
        stream->codec->cleanup) {
        stream->codec->cleanup(s, i);
    }

    av_freep(&stream->private);
    av_freep(&stream->new_metadata);
    av_freep(&stream->new_extradata);
}

//FIXME We could avoid some structure duplication
static int ogg_save(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_state *ost =
        av_malloc(sizeof(*ost) + (ogg->nstreams - 1) * sizeof(*ogg->streams));
    int i;
    int ret = 0;

    if (!ost)
        return AVERROR(ENOMEM);

    ost->pos      = avio_tell(s->pb);
    ost->curidx   = ogg->curidx;
    ost->next     = ogg->state;
    ost->nstreams = ogg->nstreams;
    memcpy(ost->streams, ogg->streams, ogg->nstreams * sizeof(*ogg->streams));

    for (i = 0; i < ogg->nstreams; i++) {
        struct ogg_stream *os = ogg->streams + i;
        os->buf = av_mallocz(os->bufsize + AV_INPUT_BUFFER_PADDING_SIZE);
        if (os->buf)
            memcpy(os->buf, ost->streams[i].buf, os->bufpos);
        else
            ret = AVERROR(ENOMEM);
        os->new_metadata       = NULL;
        os->new_metadata_size  = 0;
        os->new_extradata      = NULL;
        os->new_extradata_size = 0;
    }

    ogg->state = ost;

    if (ret < 0)
        ogg_restore(s);

    return ret;
}

static int ogg_restore(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    AVIOContext *bc = s->pb;
    struct ogg_state *ost = ogg->state;
    int i, err;

    if (!ost)
        return 0;

    ogg->state = ost->next;

        for (i = 0; i < ogg->nstreams; i++) {
            struct ogg_stream *stream = &ogg->streams[i];
            av_freep(&stream->buf);
            av_freep(&stream->new_metadata);
            av_freep(&stream->new_extradata);

            if (i >= ost->nstreams || !ost->streams[i].private) {
                free_stream(s, i);
            }
        }

        avio_seek(bc, ost->pos, SEEK_SET);
        ogg->page_pos = -1;
        ogg->curidx   = ost->curidx;
        ogg->read_pos = ost->pos;
        ogg->nstreams = ost->nstreams;
        if ((err = av_reallocp_array(&ogg->streams, ogg->nstreams,
                                     sizeof(*ogg->streams))) < 0) {
            ogg->nstreams = 0;
            return err;
        } else
            memcpy(ogg->streams, ost->streams,
                   ost->nstreams * sizeof(*ogg->streams));

    av_free(ost);

    return 0;
}

static int ogg_reset(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    int i;
    int64_t start_pos = avio_tell(s->pb);

    for (i = 0; i < ogg->nstreams; i++) {
        struct ogg_stream *os = ogg->streams + i;
        os->bufpos     = 0;
        os->pstart     = 0;
        os->psize      = 0;
        os->granule    = -1;
        os->lastpts    = AV_NOPTS_VALUE;
        os->lastdts    = AV_NOPTS_VALUE;
        os->sync_pos   = -1;
        os->page_pos   = 0;
        os->replay_pos = 0;
        os->nsegs      = 0;
        os->segp       = 0;
        os->incomplete = 0;
        os->got_data = 0;
        os->at_start = start_pos <= ffformatcontext(s)->data_offset;
        if (os->at_start)
            os->lastpts = 0;
        os->start_trimming = 0;
        os->end_trimming = 0;
        av_freep(&os->new_metadata);
        os->new_metadata_size = 0;
        av_freep(&os->new_extradata);
        os->new_extradata_size = 0;
    }

    ogg->read_pos = start_pos;
    ogg->page_pos = -1;
    ogg->curidx = -1;
    ogg->land_pos = 0;
    ogg->resume_pos = 0;

    return 0;
}

static const struct ogg_codec *ogg_find_codec(uint8_t *buf, int size)
{
    int i;

    for (i = 0; ogg_codecs[i]; i++)
        if (size >= ogg_codecs[i]->magicsize &&
            !memcmp(buf, ogg_codecs[i]->magic, ogg_codecs[i]->magicsize))
            return ogg_codecs[i];

    return NULL;
}

/**
 * Replace the current stream with a new one. This is a typical webradio
 * situation where a new audio stream spawn (identified with a new serial) and
 * must replace the previous one (track switch).
 */
static int ogg_replace_stream(AVFormatContext *s, uint32_t serial, char *magic, int page_size,
                              int probing)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os;
    const struct ogg_codec *codec;
    int i = 0;

    if (ogg->nstreams != 1) {
        avpriv_report_missing_feature(s, "Changing stream parameters in multistream ogg");
        return AVERROR_PATCHWELCOME;
    }

    /* Check for codecs */
    codec = ogg_find_codec(magic, page_size);
    if (!codec && !probing) {
        av_log(s, AV_LOG_ERROR, "Cannot identify new stream\n");
        return AVERROR_INVALIDDATA;
    }

    os = &ogg->streams[0];
    if (os->codec != codec)
        return AVERROR(EINVAL);

    os->serial  = serial;
    os->codec   = codec;
    os->serial  = serial;
    os->lastpts = 0;
    os->lastdts = 0;
    os->at_start = 1;
    os->flags   = 0;
    os->start_trimming = 0;
    os->end_trimming = 0;
    os->replace = 1;

    return i;
}

static int ogg_new_stream(AVFormatContext *s, uint32_t serial)
{
    struct ogg *ogg = s->priv_data;
    int idx         = ogg->nstreams;
    AVStream *st;
    struct ogg_stream *os;

    if (ogg->state) {
        av_log(s, AV_LOG_ERROR, "New streams are not supposed to be added "
               "in between Ogg context save/restore operations.\n");
        return AVERROR_BUG;
    }

    /* Allocate and init a new Ogg Stream */
    if (!(os = av_realloc_array(ogg->streams, ogg->nstreams + 1,
                                sizeof(*ogg->streams))))
        return AVERROR(ENOMEM);
    ogg->streams = os;
    os           = ogg->streams + idx;
    memset(os, 0, sizeof(*os));
    os->serial        = serial;
    os->bufsize       = DECODER_BUFFER_SIZE;
    os->buf           = av_malloc(os->bufsize + AV_INPUT_BUFFER_PADDING_SIZE);
    os->header        = -1;
    os->at_start      = 1;
    os->start_granule = OGG_NOGRANULE_VALUE;
    os->land_dts      = AV_NOPTS_VALUE;
    if (!os->buf)
        return AVERROR(ENOMEM);

    /* Create the associated AVStream */
    st = avformat_new_stream(s, NULL);
    if (!st) {
        av_freep(&os->buf);
        return AVERROR(ENOMEM);
    }
    st->id = idx;
    avpriv_set_pts_info(st, 64, 1, 1000000);

    ogg->nstreams++;
    return idx;
}

static int data_packets_seen(const struct ogg *ogg)
{
    int i;

    for (i = 0; i < ogg->nstreams; i++)
        if (ogg->streams[i].got_data)
            return 1;
    return 0;
}

static int buf_realloc(struct ogg_stream *os, int size)
{
    /* Even if invalid guarantee there's enough memory to read the page */
    if (os->bufsize - os->bufpos < size) {
        uint8_t *nb;
        if (os->bufsize > (UINT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) / 2)
            return AVERROR(ENOMEM);
        nb = av_realloc(os->buf, 2*os->bufsize + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!nb)
            return AVERROR(ENOMEM);
        os->buf = nb;
        os->bufsize *= 2;
    }

    return 0;
}

/**
 * Header of an Ogg page. ogg_read_page_header() fills it and leaves the
 * input at the page body, ogg_check_page() validates the page once the
 * caller has read the body. Neither touches any stream.
 */
struct ogg_page {
    int64_t pos;       ///< file offset of the page
    int64_t start_pos; ///< file offset after the capture pattern
    uint64_t granule;
    uint32_t serial;
    uint32_t crc;
    int version;
    int flags;
    int nsegs;
    int size;          ///< size of the body
    uint8_t segments[255];
};

static int ogg_read_page_header(AVFormatContext *s, struct ogg_page *page,
                                int seeking)
{
    AVIOContext *bc = s->pb;
    struct ogg *ogg = s->priv_data;
    uint32_t crc_tmp;
    uint8_t sync[4];
    int ret, i = 0;
    int sp = 0;

    ret = avio_read(bc, sync, 4);
    if (ret < 4)
        return ret < 0 ? ret : AVERROR_EOF;

    do {
        int c;

        if (sync[sp & 3] == 'O' &&
            sync[(sp + 1) & 3] == 'g' &&
            sync[(sp + 2) & 3] == 'g' && sync[(sp + 3) & 3] == 'S')
            break;

        if(!i && (bc->seekable & AVIO_SEEKABLE_NORMAL) && ogg->page_pos > 0) {
            memset(sync, 0, 4);
            avio_seek(bc, ogg->page_pos+4, SEEK_SET);
            ogg->page_pos = -1;
        }

        c = avio_r8(bc);

        if (avio_feof(bc))
            return AVERROR_EOF;

        sync[sp++ & 3] = c;
    } while (i++ < MAX_PAGE_SIZE);

    if (i >= MAX_PAGE_SIZE) {
        av_log(s, AV_LOG_INFO, "cannot find sync word\n");
        /* A seek probe can start outside the Ogg bitstream. */
        return seeking ? AVERROR_EOF : AVERROR_INVALIDDATA;
    }

    /* 0x4fa9b05f = av_crc(AV_CRC_32_IEEE, 0x0, "OggS", 4) */
    ffio_init_checksum(bc, ff_crc04C11DB7_update, 0x4fa9b05f);

    /* To rewind if checksum is bad/check magic on switches - this is the max packet size */
    ret = ffio_ensure_seekback(bc, MAX_PAGE_SIZE);
    if (ret < 0)
        return ret;
    page->start_pos = avio_tell(bc);

    page->version = avio_r8(bc);
    page->flags   = avio_r8(bc);
    page->granule = avio_rl64(bc);
    page->serial  = avio_rl32(bc);
    avio_rl32(bc); /* seq */

    crc_tmp    = ffio_get_checksum(bc);
    page->crc  = avio_rb32(bc);
    crc_tmp    = ff_crc04C11DB7_update(crc_tmp, (uint8_t[4]){0}, 4);
    ffio_init_checksum(bc, ff_crc04C11DB7_update, crc_tmp);

    page->nsegs = avio_r8(bc);
    page->pos   = avio_tell(bc) - 27;

    ret = avio_read(bc, page->segments, page->nsegs);
    if (ret < page->nsegs)
        return ret < 0 ? ret : AVERROR_EOF;

    page->size = 0;
    for (i = 0; i < page->nsegs; i++)
        page->size += page->segments[i];

    return 0;
}

/**
 * @return 1 if the page is valid, else 0 with the input moved back to
 *         after its capture pattern
 */
static int ogg_check_page(AVFormatContext *s, const struct ogg_page *page)
{
    AVIOContext *bc = s->pb;

    if (page->crc ^ ffio_get_checksum(bc)) {
        av_log(s, AV_LOG_ERROR, "CRC mismatch!\n");
        avio_seek(bc, page->start_pos, SEEK_SET);
        return 0;
    }

    /* Since we're almost sure its a valid packet, checking the version after
     * the checksum lets the demuxer be more tolerant */
    if (page->version) {
        av_log(s, AV_LOG_ERROR, "Invalid Ogg vers!\n");
        avio_seek(bc, page->start_pos, SEEK_SET);
        return 0;
    }

    return 1;
}

static int ogg_read_page(AVFormatContext *s, int *sid, int probing)
{
    AVIOContext *bc = s->pb;
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os;
    struct ogg_page page;
    int ret, idx;
    int size;
    uint8_t *readout_buf;

    ret = ogg_read_page_header(s, &page, ogg->seek_probe);
    if (ret < 0)
        return ret;
    size = page.size;

    idx = ogg_find_stream(ogg, page.serial);
    if (idx >= 0) {
        os = ogg->streams + idx;

        if (!os->codec && !os->header) {
            os->bufpos = os->pstart = os->psize = 0;
            os->incomplete = 0;
        }

        ret = buf_realloc(os, size);
        if (ret < 0)
            return ret;

        readout_buf = os->buf + os->bufpos;
    } else {
        readout_buf = av_malloc(size);
        if (!readout_buf)
            return AVERROR(ENOMEM);
    }

    ret = avio_read(bc, readout_buf, size);
    if (ret < size) {
        if (idx < 0)
            av_free(readout_buf);
        return ret < 0 ? ret : AVERROR_EOF;
    }

    if (!ogg_check_page(s, &page)) {
        if (idx < 0)
            av_free(readout_buf);
        *sid = -1;
        return 0;
    }

    /* CRC is correct so we can be 99% sure there's an actual change here */
    if (idx < 0) {
        if (ogg->seek_probe && data_packets_seen(ogg)) {
            av_free(readout_buf);
            return AVERROR_EOF;
        }
        if (data_packets_seen(ogg))
            idx = ogg_replace_stream(s, page.serial, readout_buf, size, probing);
        else
            idx = ogg_new_stream(s, page.serial);

        if (idx < 0) {
            av_log(s, AV_LOG_ERROR, "failed to create or replace stream\n");
            av_free(readout_buf);
            return idx;
        }

        os = ogg->streams + idx;

        ret = buf_realloc(os, size);
        if (ret < 0) {
            av_free(readout_buf);
            return ret;
        }

        memcpy(os->buf + os->bufpos, readout_buf, size);
        av_free(readout_buf);
    }

    ogg->page_pos = page.pos;
    os->page_pos  = page.pos;
    os->nsegs     = page.nsegs;
    os->segp      = 0;
    os->got_data  = !(page.flags & OGG_FLAG_BOS);
    os->bufpos   += size;
    os->granule   = page.granule;
    os->flags     = page.flags;
    memcpy(os->segments, page.segments, page.nsegs);
    memset(os->buf + os->bufpos, 0, AV_INPUT_BUFFER_PADDING_SIZE);

    if (page.flags & OGG_FLAG_CONT || os->incomplete) {
        if (!os->psize) {
            // If this is the very first segment we started
            // playback in the middle of a continuation packet.
            // Discard it since we missed the start of it.
            while (os->segp < os->nsegs) {
                int seg = os->segments[os->segp++];
                os->pstart += seg;
                if (seg < 255)
                    break;
            }
            os->sync_pos = os->page_pos;
        }
    } else {
        os->psize    = 0;
        os->sync_pos = os->page_pos;
    }

    os->first_seg  = os->segp;
    /* A page that ends no packet times none: the one before is needed,
     * unless it is a header. */
    if (page.granule != -1 ||
        os->replay_pos < ffformatcontext(s)->data_offset)
        os->replay_pos = os->sync_pos;

    /* This function is always called with sid != NULL */
    *sid = idx;
    ogg->read_pos = avio_tell(bc);

    return 0;
}

/**
 * @brief find the next Ogg packet
 * @param *sid is set to the stream for the packet or -1 if there is
 *             no matching stream, in that case assume all other return
 *             values to be uninitialized.
 * @return negative value on error or EOF.
 */
static int ogg_packet(AVFormatContext *s, int *sid, int *dstart, int *dsize,
                      int64_t *fpos)
{
    FFFormatContext *const si = ffformatcontext(s);
    struct ogg *ogg = s->priv_data;
    int idx, i, ret;
    struct ogg_stream *os;
    int complete = 0;
    int segp     = 0, psize = 0;

    av_log(s, AV_LOG_TRACE, "ogg_packet: curidx=%i\n", ogg->curidx);
    if (sid)
        *sid = -1;

    do {
        idx = ogg->curidx;

        while (idx < 0) {
            ret = ogg_read_page(s, &idx, 0);
            if (ret < 0)
                return ret;
        }

        os = ogg->streams + idx;

        av_log(s, AV_LOG_TRACE, "ogg_packet: idx=%d pstart=%d psize=%d segp=%d nsegs=%d\n",
                idx, os->pstart, os->psize, os->segp, os->nsegs);

        if (!os->codec) {
            if (os->header < 0) {
                os->codec = ogg_find_codec(os->buf, os->bufpos);
                if (!os->codec) {
                    av_log(s, AV_LOG_WARNING, "Codec not found\n");
                    os->header = 0;
                    return 0;
                }
            } else {
                return 0;
            }
        }

        segp  = os->segp;
        psize = os->psize;

        while (os->segp < os->nsegs) {
            int ss = os->segments[os->segp++];
            os->psize += ss;
            if (ss < 255) {
                complete = 1;
                break;
            }
        }

        if (!complete && os->segp == os->nsegs) {
            ogg->curidx    = -1;
            // Do not set incomplete for empty packets.
            // Together with the code in ogg_read_page
            // that discards all continuation of empty packets
            // we would get an infinite loop.
            os->incomplete = !!os->psize;
        }
    } while (!complete);


    if (os->granule == -1)
        av_log(s, AV_LOG_WARNING,
               "Page at %"PRId64" is missing granule\n",
               os->page_pos);

    ogg->curidx    = idx;
    os->incomplete = 0;

    // the packet starts at the first usable segment of this page
    os->page_start = segp == os->first_seg;

    if (os->header) {
        if ((ret = os->codec->header(s, idx)) < 0) {
            av_log(s, AV_LOG_ERROR, "Header processing failed: %s\n", av_err2str(ret));
            return ret;
        }
        os->header = ret;
        if (!os->header) {
            os->segp  = segp;
            os->psize = psize;

            // We have reached the first non-header packet in this stream.
            // Unfortunately more header packets may still follow for others,
            // but if we continue with header parsing we may lose data packets.
            ogg->headers = 1;

            // Update the header state for all streams and
            // compute the data_offset.
            if (!si->data_offset)
                si->data_offset = os->sync_pos;

            for (i = 0; i < ogg->nstreams; i++) {
                struct ogg_stream *cur_os = ogg->streams + i;

                // if we have a partial non-header packet, its start is
                // obviously at or after the data start
                if (cur_os->incomplete)
                    si->data_offset = FFMIN(si->data_offset, cur_os->sync_pos);
            }
        } else {
            os->nb_header++;
            os->pstart += os->psize;
            os->psize   = 0;
        }
    } else {
        os->pflags    = 0;
        os->pduration = 0;

        ret = 0;
        if (os->codec && os->codec->packet) {
            if ((ret = os->codec->packet(s, idx)) < 0) {
                av_log(s, AV_LOG_ERROR, "Packet processing failed: %s\n", av_err2str(ret));
                return ret;
            }
        }
        if (os->lastpts != AV_NOPTS_VALUE)
            os->at_start = 0;

        if (!ret) {
            if (sid)
                *sid = idx;
            if (dstart)
                *dstart = os->pstart;
            if (dsize)
                *dsize = os->psize;
            if (fpos)
                *fpos = os->sync_pos;
        }

        os->pstart  += os->psize;
        os->psize    = 0;
        if(os->pstart == os->bufpos)
            os->bufpos = os->pstart = 0;
        os->sync_pos = os->page_pos;
    }

    // determine whether there are more complete packets in this page
    // if not, the page's granule will apply to this packet
    os->page_end = 1;
    for (i = os->segp; i < os->nsegs; i++)
        if (os->segments[i] < 255) {
            os->page_end = 0;
            break;
        }

    if (os->segp == os->nsegs)
        ogg->curidx = -1;

    return 0;
}

static int ogg_get_length(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    int i, ret;
    int64_t size, end;
    int streams_left=0;

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL))
        return 0;

// already set
    if (s->duration != AV_NOPTS_VALUE)
        return 0;

    size = avio_size(s->pb);
    if (size < 0)
        return 0;
    end = size > MAX_PAGE_SIZE ? size - MAX_PAGE_SIZE : 0;

    ret = ogg_save(s);
    if (ret < 0)
        return ret;
    avio_seek(s->pb, end, SEEK_SET);
    ogg->page_pos = -1;

    while (!ogg_read_page(s, &i, 1)) {
        if (i >= 0 && ogg->streams[i].granule != -1 && ogg->streams[i].granule != 0 &&
            ogg->streams[i].codec) {
            s->streams[i]->duration =
                ogg_gptopts(s, i, ogg->streams[i].granule, NULL);
            if (s->streams[i]->duration == AV_NOPTS_VALUE) {
                streams_left -= (ogg->streams[i].got_start == -1);
                ogg->streams[i].got_start = 0;
            } else if (s->streams[i]->start_time != AV_NOPTS_VALUE) {
                s->streams[i]->duration =
                    av_sat_sub64(s->streams[i]->duration, s->streams[i]->start_time);
                streams_left -= (ogg->streams[i].got_start == -1);
                ogg->streams[i].got_start = 1;
            } else if (!ogg->streams[i].got_start) {
                ogg->streams[i].got_start = -1;
                streams_left++;
            }
        }
    }

    ogg_restore(s);

    ret = ogg_save(s);
    if (ret < 0)
        return ret;

    avio_seek (s->pb, ffformatcontext(s)->data_offset, SEEK_SET);
    ogg_reset(s);
    while (streams_left > 0 && !ogg_packet(s, &i, NULL, NULL, NULL)) {
        int64_t pts;
        if (i < 0) continue;
        pts = ogg_calc_pts(s, i, NULL);
        if (s->streams[i]->duration == AV_NOPTS_VALUE)
            continue;
        if (pts != AV_NOPTS_VALUE && s->streams[i]->start_time == AV_NOPTS_VALUE && !ogg->streams[i].got_start) {
            s->streams[i]->duration = av_sat_sub64(s->streams[i]->duration, pts);
            ogg->streams[i].got_start = 1;
            streams_left--;
        }else if(s->streams[i]->start_time != AV_NOPTS_VALUE && !ogg->streams[i].got_start) {
            ogg->streams[i].got_start= 1;
            streams_left--;
        }
    }
    ogg_restore (s);

    return 0;
}

static int ogg_read_close(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    int i;

    for (i = 0; i < ogg->nstreams; i++) {
        free_stream(s, i);
    }

    ogg->nstreams = 0;

    av_freep(&ogg->streams);
    return 0;
}

static int ogg_read_header(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    int ret, i;

    ogg->curidx = -1;

    //linear headers seek from start
    do {
        ret = ogg_packet(s, NULL, NULL, NULL, NULL);
        if (ret < 0)
            return ret;
    } while (!ogg->headers);
    av_log(s, AV_LOG_TRACE, "found headers\n");

    for (i = 0; i < ogg->nstreams; i++) {
        struct ogg_stream *os = ogg->streams + i;

        if (ogg->streams[i].header < 0) {
            av_log(s, AV_LOG_ERROR, "Header parsing failed for stream %d\n", i);
            ogg->streams[i].codec = NULL;
            ogg->streams[i].header = 0;
            av_freep(&ogg->streams[i].private);
        } else if (os->codec && os->nb_header < os->codec->nb_header) {
            av_log(s, AV_LOG_WARNING,
                   "Headers mismatch for stream %d: "
                   "expected %d received %d.\n",
                   i, os->codec->nb_header, os->nb_header);
            if (s->error_recognition & AV_EF_EXPLODE)
                return AVERROR_INVALIDDATA;
        }
        if (os->start_granule != OGG_NOGRANULE_VALUE)
            os->lastpts = s->streams[i]->start_time =
                ogg_gptopts(s, i, os->start_granule, NULL);
    }

    //linear granulepos seek from end
    ret = ogg_get_length(s);
    if (ret < 0)
        return ret;

    return 0;
}

static int64_t ogg_calc_pts(AVFormatContext *s, int idx, int64_t *dts)
{
    struct ogg *ogg       = s->priv_data;
    struct ogg_stream *os = ogg->streams + idx;
    int64_t pts           = AV_NOPTS_VALUE;

    if (dts)
        *dts = AV_NOPTS_VALUE;

    if (os->lastpts != AV_NOPTS_VALUE) {
        pts         = os->lastpts;
        os->lastpts = AV_NOPTS_VALUE;
    }
    if (os->lastdts != AV_NOPTS_VALUE) {
        if (dts)
            *dts = os->lastdts;
        os->lastdts = AV_NOPTS_VALUE;
    }
    if (os->page_end) {
        if (os->granule != -1LL) {
            if (os->codec && os->codec->granule_is_start)
                pts = ogg_gptopts(s, idx, os->granule, dts);
            else
                os->lastpts = ogg_gptopts(s, idx, os->granule, &os->lastdts);
            os->granule = -1LL;
        }
    }
    return pts;
}

static void ogg_validate_keyframe(AVFormatContext *s, int idx, int pstart, int psize)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os = ogg->streams + idx;
    int invalid = 0;
    if (psize) {
        switch (s->streams[idx]->codecpar->codec_id) {
        case AV_CODEC_ID_THEORA:
            invalid = !!(os->pflags & AV_PKT_FLAG_KEY) != !(os->buf[pstart] & 0x40);
        break;
        case AV_CODEC_ID_VP8:
            invalid = !!(os->pflags & AV_PKT_FLAG_KEY) != !(os->buf[pstart] & 1);
        }
        if (invalid) {
            os->pflags ^= AV_PKT_FLAG_KEY;
            av_log(s, AV_LOG_WARNING, "Broken file, %skeyframe not correctly marked.\n",
                   (os->pflags & AV_PKT_FLAG_KEY) ? "" : "non-");
        }
    }
}

static int ogg_read_packet(AVFormatContext *s, AVPacket *pkt)
{
    struct ogg *ogg;
    struct ogg_stream *os;
    int idx, ret;
    int pstart, psize;
    int64_t fpos, pts, dts;

    if (s->io_repositioned) {
        ogg_reset(s);
        s->io_repositioned = 0;
    }

    //Get an ogg packet
retry:
    do {
        ret = ogg_packet(s, &idx, &pstart, &psize, &fpos);
        if (ret < 0)
            return ret;
    } while (idx < 0 || !s->streams[idx]);

    ogg = s->priv_data;
    os  = ogg->streams + idx;

    // pflags might not be set until after this
    pts = ogg_calc_pts(s, idx, &dts);
    ogg_validate_keyframe(s, idx, pstart, psize);

    if (fpos < ogg->land_pos || os->page_pos < ogg->resume_pos ||
        (os->keyframe_seek && !(os->pflags & AV_PKT_FLAG_KEY))) {
        os->start_trimming = os->end_trimming = 0;
        goto retry;
    }
    os->keyframe_seek = 0;
    os->land_dts      = AV_NOPTS_VALUE;

    //Alloc a pkt
    ret = av_new_packet(pkt, psize);
    if (ret < 0)
        return ret;
    pkt->stream_index = idx;
    memcpy(pkt->data, os->buf + pstart, psize);

    pkt->pts      = pts;
    pkt->dts      = dts;
    pkt->flags    = os->pflags;
    pkt->duration = os->pduration;
    pkt->pos      = fpos;

    if (os->start_trimming || os->end_trimming) {
        uint8_t *side_data = av_packet_new_side_data(pkt,
                                                     AV_PKT_DATA_SKIP_SAMPLES,
                                                     10);
        if(!side_data)
            return AVERROR(ENOMEM);
         AV_WL32(side_data + 0, os->start_trimming);
        AV_WL32(side_data + 4, os->end_trimming);
        os->start_trimming = 0;
        os->end_trimming = 0;
    }

    if (os->replace) {
        os->replace = 0;
        pkt->dts = pkt->pts = AV_NOPTS_VALUE;
    }

    if (os->new_metadata) {
        ret = av_packet_add_side_data(pkt, AV_PKT_DATA_STRINGS_METADATA,
                                      os->new_metadata, os->new_metadata_size);
        if (ret < 0)
            return ret;

        os->new_metadata      = NULL;
        os->new_metadata_size = 0;
    }

    if (os->new_extradata) {
        ret = av_packet_add_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA,
                                      os->new_extradata, os->new_extradata_size);
        if (ret < 0)
            return ret;

        os->new_extradata      = NULL;
        os->new_extradata_size = 0;
    }

    return psize;
}

/**
 * Keep the first error of the running seek. The end of the input is not one,
 * unless a read error caused it.
 */
static void ogg_seek_record_error(AVFormatContext *s, int ret)
{
    struct ogg *ogg = s->priv_data;

    if (ret == AVERROR_EOF && s->pb->error < 0 && s->pb->error != AVERROR(EAGAIN))
        ret = s->pb->error;
    if (ret < 0 && ret != AVERROR_EOF && !ogg->seek_error)
        ogg->seek_error = ret;
}

/**
 * Seeking. ogg_read_seek2() is the only entry point.
 *
 * A landing is a page, judged by the timestamp and duration of the first
 * packet that starts on it, or of its first keyframe, as a read from the
 * page before gives them: a codec may need that page to time the packet.
 *
 * ogg_seek_anchor() searches page headers inside a link and touches no
 * stream state. ogg_seek_refine() reads the landings from the anchor on,
 * ogg_seek_choose() applies the bounds and ogg_seek_land() repositions on
 * the page before the landing and drops its packets.
 */
struct ogg_seek_candidate {
    int64_t pos;      ///< page where the packet starts
    int64_t from;     ///< the page before pos, or the link start: a read from it times the packet
    int64_t pts;      ///< AV_NOPTS_VALUE when no packet has a timestamp
    int64_t duration;
};

/**
 * The timestamp a landing on c is worth. Under a pre-roll seek, it is where
 * the decoder output starts. It is at least the start time of the stream:
 * the samples before it are priming.
 */
static int64_t ogg_seek_value(AVFormatContext *s, int stream_index,
                              const struct ogg_seek_candidate *c)
{
    struct ogg *ogg = s->priv_data;
    const struct ogg_codec *codec = ogg->streams[stream_index].codec;
    int64_t v = c->pts;

    if (v == AV_NOPTS_VALUE)
        return v;
    if (ffformatcontext(s)->seek_has_preroll_flag && codec &&
        codec->priming_packets)
        v = av_sat_add64(v, c->duration);
    return FFMAX(v, s->streams[stream_index]->start_time);
}

/** Landings a read from the anchor passes before the search aims again. */
#define OGG_SEEK_MAX_STEPS 32
/** Shortest span a search looks back by when a read finds no landing. */
#define OGG_SEEK_BACK_STEP 4096

/** A search inside one link, [lo, hi), for the pages of one stream. */
struct ogg_seek {
    int stream_index;
    uint32_t serial;
    int64_t lo;
    int64_t hi;    ///< INT64_MAX when the input has no known size
    int64_t ts;
    int keyframes; ///< the landings are keyframes
    uint8_t *body; ///< scratch for the page bodies, which the CRC covers
};

/**
 * Find the first valid page of the stream that starts in [pos, end), with a
 * timestamp if key is not NULL. Touches no stream.
 *
 * @param key      set to the timestamp of the page granule, a hint only
 * @param page_end set to the offset after the page if not NULL
 * @return the position of the page, or a negative value if none
 */
static int64_t ogg_seek_scan_pages(AVFormatContext *s, const struct ogg_seek *k,
                                   int64_t pos, int64_t end, int64_t *key,
                                   int64_t *page_end)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_page page;
    int64_t ret;

    if (ogg->seek_error)
        return ogg->seek_error;
    ret = avio_seek(s->pb, pos, SEEK_SET);
    if (ret < 0)
        return ret;
    ogg->page_pos = -1;
    for (;;) {
        ret = ogg_read_page_header(s, &page, 1);
        if (ret < 0)
            return ret;
        if (page.pos >= end)
            return AVERROR_EOF;
        ret = avio_read(s->pb, k->body, page.size);
        if (ret < page.size)
            return ret < 0 ? ret : AVERROR_EOF;
        if (!ogg_check_page(s, &page) || page.serial != k->serial)
            continue;
        if (page_end)
            *page_end = avio_tell(s->pb);
        if (!key)
            return page.pos;
        /* The granule of an end page is no hint: OGM muxers count their
         * last pages from zero. */
        if (page.granule == -1ULL || (page.flags & OGG_FLAG_EOS))
            continue;
        *key = ogg_gptopts(s, k->stream_index, page.granule, NULL);
        if (*key != AV_NOPTS_VALUE)
            return page.pos;
    }
}

static int64_t ogg_seek_scan(AVFormatContext *s, const struct ogg_seek *k,
                             int64_t pos, int64_t end, int64_t *key,
                             int64_t *page_end)
{
    int64_t ret = ogg_seek_scan_pages(s, k, pos, end, key, page_end);

    if (ret < 0)
        ogg_seek_record_error(s, ret);
    return ret;
}

/** Span scanned page by page before the size of a page is known. */
#define OGG_SEEK_SPAN 8192
/** Pages of the last size read that the span scanned page by page covers. */
#define OGG_SEEK_SPAN_PAGES 4

/**
 * The bracket of ogg_seek_anchor(): pages before begin have a key at most
 * aim, and none from end on has.
 */
struct ogg_seek_bracket {
    int64_t begin, end;
    int64_t lo_ts;  ///< key at begin
    int64_t hi_ts;  ///< key of the page at hi_pos
    int64_t hi_pos;
    int64_t span;   ///< below this size, the pages are read in order
    int stall;      ///< steps in a row that left more than half of the bracket
    int below;      ///< the last probe read a page with a key at most aim
};

/**
 * Where to read the next page header: estimated from the timestamps at both
 * ends, or the middle once two estimates in a row have not halved the bracket.
 */
static int64_t ogg_seek_probe_pos(const struct ogg_seek_bracket *b, int64_t aim)
{
    int64_t size = b->end - b->begin, pos;

    if (size <= b->span)
        return b->begin;
    if (b->stall >= 2 || b->lo_ts == AV_NOPTS_VALUE ||
        b->hi_ts == AV_NOPTS_VALUE || b->hi_ts <= b->lo_ts ||
        (uint64_t)b->hi_ts - b->lo_ts > INT64_MAX || b->hi_pos <= b->begin)
        return b->begin + size / 2;
    pos = av_rescale(av_clip64(aim, b->lo_ts, b->hi_ts) - b->lo_ts,
                     b->hi_pos - b->begin, b->hi_ts - b->lo_ts);
    pos = av_sat_add64(av_sat_add64(b->begin, pos),
                       (b->below ? b->span : -b->span) / 2);
    return av_clip64(pos, b->begin, b->end - 1);
}

/**
 * Without a size there is no page to bisect to: the search reads on from the
 * last packet the generic index has at or before ts.
 */
static int64_t ogg_seek_indexed(AVFormatContext *s, const struct ogg_seek *k,
                                int64_t ts)
{
    AVStream *st = s->streams[k->stream_index];
    int i = av_index_search_timestamp(st, ts, AVSEEK_FLAG_BACKWARD);
    const AVIndexEntry *e = i < 0 ? NULL : avformat_index_get_entry(st, i);

    return e ? FFMAX(e->pos, k->lo) : k->lo;
}

/**
 * Search the page headers for the last page whose key is at most aim, or
 * the link start if there is none.
 */
static int64_t ogg_seek_anchor(AVFormatContext *s, const struct ogg_seek *k,
                               int64_t aim)
{
    const AVStream *st = s->streams[k->stream_index];
    struct ogg_seek_bracket b = {
        .begin  = k->lo,
        .end    = k->hi,
        .lo_ts  = st->start_time,
        .hi_ts  = AV_NOPTS_VALUE,
        .hi_pos = k->hi,
        .span   = OGG_SEEK_SPAN,
    };
    int64_t anchor = k->lo;

    if (k->hi == INT64_MAX)
        return ogg_seek_indexed(s, k, aim);
    /* ogg_get_length() read the end of the stream when the input was opened. */
    if (st->start_time != AV_NOPTS_VALUE && st->duration != AV_NOPTS_VALUE)
        b.hi_ts = av_sat_add64(st->start_time, st->duration);

    while (b.begin < b.end) {
        int64_t size = b.end - b.begin;
        int64_t probe = ogg_seek_probe_pos(&b, aim);
        int64_t key, page_end, pos = ogg_seek_scan(s, k, probe, b.end, &key,
                                                   &page_end);

        if (pos < 0) {
            if (probe == b.begin)
                break;
            b.end   = probe;
            b.below = 0;
        } else {
            b.span = av_clip64(OGG_SEEK_SPAN_PAGES * (page_end - pos),
                               OGG_SEEK_SPAN / 8, MAX_PAGE_SIZE);
            if (key <= aim) {
                anchor  = pos;
                b.begin = page_end;
                b.lo_ts = key;
                b.below = 1;
            } else {
                b.end    = probe;
                b.hi_pos = pos;
                b.hi_ts  = key;
                b.below  = 0;
            }
        }
        b.stall = b.end - b.begin > size / 2 ? b.stall + 1 : 0;
    }
    return anchor;
}

static int ogg_seek_at_most(AVFormatContext *s, const struct ogg_seek *k,
                            const struct ogg_seek_candidate *c)
{
    return c->pts != AV_NOPTS_VALUE &&
           ogg_seek_value(s, k->stream_index, c) <= k->ts;
}

/** Whether a landing at pts can be read from the start of the link. */
static int ogg_seek_starts_link(AVFormatContext *s, const AVStream *st,
                                int64_t pts)
{
    if (pts > st->start_time)
        return 0;

    for (unsigned i = 0; i < s->nb_streams; i++) {
        const AVStream *other = s->streams[i];

        if (other->start_time == AV_NOPTS_VALUE ||
            av_compare_ts(other->start_time, other->time_base,
                          st->start_time, st->time_base) < 0)
            return 0;
    }
    return 1;
}

/**
 * Read from from up to the first page that starts at end or later, and time
 * the landing of each page as a linear read does: back is the last one worth
 * at most ts, forw the one after it. The first page read is no landing unless
 * it starts the link: no page before it was read to time it.
 *
 * @return 1 if the read stopped on OGG_SEEK_MAX_STEPS landings
 */
static int ogg_seek_linear(AVFormatContext *s, const struct ogg_seek *k,
                           int64_t from, int64_t end,
                           struct ogg_seek_candidate *back,
                           struct ogg_seek_candidate *forw)
{
    struct ogg *ogg = s->priv_data;
    int64_t follow = AV_NOPTS_VALUE, first = -1, page = -1, prev = -1, ret;
    int pages = 0, capped = 0, landed = 0;

    back->pts = forw->pts = AV_NOPTS_VALUE;
    if (ogg->seek_error)
        return 0;
    ret = avio_seek(s->pb, from, SEEK_SET);
    if (ret < 0) {
        ogg_seek_record_error(s, ret);
        return 0;
    }
    ogg_reset(s);

    ogg->seek_probe = 1;
    for (;;) {
        struct ogg_seek_candidate c;
        struct ogg_stream *os;
        int i, pstart, psize;
        int err = ogg_packet(s, &i, &pstart, &psize, &c.pos);

        if (err) {
            ogg_seek_record_error(s, err);
            break;
        }
        if (i != k->stream_index)
            continue;
        if (c.pos != page && page >= end)
            break;
        os    = ogg->streams + i;
        c.pts = ogg_calc_pts(s, i, NULL);
        /* A packet without a timestamp follows the one before it. */
        if (c.pts == AV_NOPTS_VALUE)
            c.pts = follow;
        follow = c.pts == AV_NOPTS_VALUE ? c.pts : av_sat_add64(c.pts, os->pduration);
        if (k->keyframes)
            ogg_validate_keyframe(s, i, pstart, psize);
        if (c.pos != page) {
            if (first < 0)
                first = c.pos;
            prev   = page;
            page   = c.pos;
            landed = 0;
        }
        /* The landing of a page is the first packet that starts on it, or
         * its first keyframe. */
        if (!landed && (!k->keyframes || (os->pflags & AV_PKT_FLAG_KEY))) {
            landed     = 1;
            c.from     = prev < 0 ? from : prev;
            c.duration = os->pduration;
            if (c.pts != AV_NOPTS_VALUE && (c.pos != first || from <= k->lo)) {
                if (!ogg_seek_at_most(s, k, &c)) {
                    *forw = c;
                    break;
                }
                *back = c;
                /* Any equal keyframe would also rewind to the link start. */
                if (k->keyframes && c.pts == k->ts &&
                    ogg_seek_starts_link(s, s->streams[i], c.pts))
                    break;
                /* With a size, the search aims again from here: without one,
                 * only reading on reaches the target. */
                if (++pages == OGG_SEEK_MAX_STEPS && end == INT64_MAX &&
                    k->hi != INT64_MAX) {
                    capped = 1;
                    break;
                }
            }
        }
        if ((os->flags & OGG_FLAG_EOS) && os->page_end)
            break;
    }
    ogg->seek_probe = 0;
    ogg_reset(s);
    return capped;
}

/**
 * Find the last landing worth at most ts and the one after it, reading from
 * the anchor for aim, or from further back while none is at most ts.
 *
 * @return 1 if the read from the anchor stopped on OGG_SEEK_MAX_STEPS
 */
static int ogg_seek_walk(AVFormatContext *s, const struct ogg_seek *k,
                         int64_t aim, struct ogg_seek_candidate *back,
                         struct ogg_seek_candidate *forw)
{
    struct ogg_seek_candidate after = { .pts = AV_NOPTS_VALUE };
    int64_t q = ogg_seek_anchor(s, k, aim), end = INT64_MAX, reach = q;

    for (;;) {
        int capped = ogg_seek_linear(s, k, q, end, back, forw);

        /* A read that ends where the one before began keeps what that one
         * found past it. */
        if (forw->pts == AV_NOPTS_VALUE)
            *forw = after;
        after = *forw;
        if (capped)
            return 1;
        if (back->pts != AV_NOPTS_VALUE || q <= k->lo)
            return 0;
        /* Look back as far as was read: the span doubles each time. */
        reach = FFMAX(reach, avio_tell(s->pb));
        end   = q;
        q     = FFMAX(k->lo, av_sat_sub64(q, FFMAX(reach - q, OGG_SEEK_BACK_STEP)));
    }
}

static void ogg_seek_refine(AVFormatContext *s, const struct ogg_seek *k,
                            struct ogg_seek_candidate *back,
                            struct ogg_seek_candidate *forw)
{
    int64_t key;

    if (!ogg_seek_walk(s, k, k->ts, back, forw) || back->pts == AV_NOPTS_VALUE ||
        ogg_seek_scan(s, k, back->pos, k->hi, &key, NULL) < 0)
        return;
    ogg_seek_walk(s, k, av_sat_add64(k->ts, av_sat_sub64(key, back->pts)),
                  back, forw);
}

static int ogg_seek_fits(AVFormatContext *s, int stream_index,
                         const struct ogg_seek_candidate *c,
                         int64_t min_ts, int64_t max_ts)
{
    int64_t v = ogg_seek_value(s, stream_index, c);

    return v != AV_NOPTS_VALUE && v >= min_ts && v <= max_ts;
}

/**
 * Set *c to the landing at or before ts if it fits the bounds, else to the
 * one after it if that fits. A target before the first landing takes that
 * landing whatever the bounds, as no data is before it. *c is NULL when the
 * stream has no timestamped packet.
 *
 * @return AVERROR(ERANGE) if no landing fits the bounds, else 0
 */
static int ogg_seek_choose(AVFormatContext *s, int stream_index,
                           const struct ogg_seek_candidate *back,
                           const struct ogg_seek_candidate *forw,
                           int64_t min_ts, int64_t max_ts,
                           const struct ogg_seek_candidate **c)
{
    *c = NULL;
    if (ogg_seek_fits(s, stream_index, back, min_ts, max_ts))
        *c = back;
    else if ((back->pts == AV_NOPTS_VALUE && forw->pts != AV_NOPTS_VALUE) ||
             ogg_seek_fits(s, stream_index, forw, min_ts, max_ts))
        *c = forw;
    else if (back->pts != AV_NOPTS_VALUE)
        return AVERROR(ERANGE);
    return 0;
}

/**
 * The packets a stream has before its first timestamp count from its first
 * dts on a read from the link start, as when the input was opened.
 */
static void ogg_seek_restore_first_dts(AVFormatContext *s)
{
    for (unsigned i = 0; i < s->nb_streams; i++) {
        FFStream *sti = ffstream(s->streams[i]);

        if (sti->first_dts != AV_NOPTS_VALUE)
            sti->cur_dts = sti->first_dts;
    }
}

/** Reposition on c, or on the link start when there is no landing. */
static int ogg_seek_land(AVFormatContext *s, const struct ogg_seek *k,
                         const struct ogg_seek_candidate *c)
{
    struct ogg *ogg = s->priv_data;
    const AVStream *st = s->streams[k->stream_index];
    int64_t ret;

    /* A landing on the start of the link is a read from there, which also
     * returns what precedes the landing in any stream. */
    if (c && ogg_seek_starts_link(s, st, c->pts))
        c = NULL;
    ret = avio_seek(s->pb, c ? c->from : k->lo, SEEK_SET);
    if (ret < 0)
        return ret;
    ogg_reset(s);
    /* A landing on the start drops nothing. */
    ogg->land_pos = c ? c->pos : k->lo;
    if (c)
        avpriv_update_cur_dts(s, s->streams[k->stream_index], c->pts);
    else
        ogg_seek_restore_first_dts(s);
    for (int i = 0; i < ogg->nstreams; i++) {
        ogg->streams[i].keyframe_seek = i == k->stream_index && k->keyframes;
        ogg->streams[i].land_dts      = ffstream(s->streams[i])->cur_dts;
    }
    return 0;
}

/**
 * Go on after a seek that failed, from the first page that had not been
 * read. The pages the streams were on are read again to time it, and their
 * packets are dropped.
 *
 * A stream that returned no packet since the seek before gets back the
 * timestamp that seek gave it, which lavf has dropped.
 *
 * @param from       the earliest page needed to read again the page each
 *                   stream was on
 * @param resume_pos first page that had not been read
 * @param land_pos   the landing of the seek before, if any
 * @return 0 if reading is back where it was, an error code if the input
 *         cannot go back
 */
static int ogg_seek_resume(AVFormatContext *s, int64_t from,
                           int64_t resume_pos, int64_t land_pos)
{
    struct ogg *ogg = s->priv_data;
    int64_t ret = avio_seek(s->pb, from, SEEK_SET);

    ogg_reset(s);
    /* An input that cannot go back goes on from where the search read to. */
    if (ret < 0)
        return ret;
    ogg->land_pos   = land_pos;
    ogg->resume_pos = resume_pos;
    for (int i = 0; land_pos && i < ogg->nstreams; i++)
        if (ogg->streams[i].land_dts != AV_NOPTS_VALUE)
            ffstream(s->streams[i])->cur_dts = ogg->streams[i].land_dts;
    return 0;
}

static int ogg_seek_byte(AVFormatContext *s, int64_t pos)
{
    struct ogg *ogg = s->priv_data;
    int64_t ret, size = avio_size(s->pb);

    if (size > 0)
        pos = FFMIN(pos, size - 1);
    pos = FFMAX(pos, ffformatcontext(s)->data_offset);
    ret = avio_seek(s->pb, pos, SEEK_SET);
    if (ret < 0)
        return ret;
    ogg_reset(s);
    for (int i = 0; i < ogg->nstreams; i++)
        ogg->streams[i].keyframe_seek = 0;
    return 0;
}

/**
 * Read the first packet of a stream whose start time is unknown: only a read
 * from the start of the stream sets it, and a seek would read elsewhere first.
 */
static int ogg_seek_stream_start(AVFormatContext *s, const struct ogg_seek *k)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_seek first = *k;
    struct ogg_seek_candidate back, forw;

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL) ||
        s->streams[k->stream_index]->start_time != AV_NOPTS_VALUE)
        return 0;
    first.ts = INT64_MIN;
    ogg_seek_linear(s, &first, k->lo, INT64_MAX, &back, &forw);
    return ogg->seek_error;
}

static int ogg_read_seek2(AVFormatContext *s, int stream_index, int64_t min_ts,
                          int64_t ts, int64_t max_ts, int flags)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_seek_candidate back, forw;
    const struct ogg_seek_candidate *c = NULL;
    struct ogg_seek k;
    int64_t size, from = avio_tell(s->pb);
    int64_t resume_pos = FFMAX(from, ogg->resume_pos);
    int64_t land_pos = ogg->land_pos;
    int caller_error = s->pb->error;
    int ret;

    /* A read error before the seek does not fail it. */
    ogg->seek_error = 0;
    s->pb->error    = 0;

    if (flags & AVSEEK_FLAG_BYTE)
        return ogg_seek_byte(s, ts);
    if (stream_index < 0) {
        stream_index = av_find_default_stream_index(s);
        if (stream_index < 0)
            return AVERROR(EINVAL);
        ff_rescale_interval(AV_TIME_BASE_Q, s->streams[stream_index]->time_base,
                            &min_ts, &ts, &max_ts);
    }
    if (stream_index >= ogg->nstreams)
        return AVERROR(EINVAL);

    /* An input that cannot be repositioned is searched like one without a
     * size: by reading on. */
    size = s->pb->seekable & AVIO_SEEKABLE_NORMAL ? avio_size(s->pb) : -1;
    k = (struct ogg_seek){
        .stream_index = stream_index,
        .serial       = ogg->streams[stream_index].serial,
        .lo           = ffformatcontext(s)->data_offset,
        .hi           = size < 0 ? INT64_MAX : size,
        .ts           = ts,
    };
    /* A seek that fails reads again the page each stream was on, from the
     * start of the first packet that ends on it, unless the stream has
     * ended. */
    for (int i = 0; i < ogg->nstreams; i++) {
        const struct ogg_stream *os = &ogg->streams[i];

        if (os->replay_pos >= k.lo && !(os->flags & OGG_FLAG_EOS))
            from = FFMIN(from, os->replay_pos);
    }

    /* No tick of the stream is inside the bounds. */
    if (min_ts > max_ts) {
        ret = AVERROR(ERANGE);
        goto end;
    }
    ogg_reset(s);
    ret = ogg_seek_stream_start(s, &k);
    if (ret < 0)
        goto end;
    if (k.hi != INT64_MAX) {
        k.body = av_malloc(255 * 255);
        if (!k.body) {
            ret = AVERROR(ENOMEM);
            goto end;
        }
    }
    k.keyframes = !(flags & AVSEEK_FLAG_ANY) &&
                  s->streams[stream_index]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO;
    ogg_seek_refine(s, &k, &back, &forw);
    ret = ogg_seek_choose(s, stream_index, &back, &forw, min_ts, max_ts, &c);
    if (!ret && !c && k.keyframes) {
        /* No keyframe has a timestamp: land on any packet. */
        k.keyframes = 0;
        ogg_seek_refine(s, &k, &back, &forw);
        ret = ogg_seek_choose(s, stream_index, &back, &forw, min_ts, max_ts, &c);
    }
    if (ogg->seek_error)
        ret = ogg->seek_error;
    else if (!ret)
        ret = ogg_seek_land(s, &k, c);
end:
    av_free(k.body);
    if (ret < 0) {
        int seek_error = s->pb->error;

        /* The seek returns the error of its own reads. Once reading is back
         * where it was, only an error of an earlier read stays. */
        if (ogg_seek_resume(s, from, resume_pos, land_pos) >= 0)
            seek_error = 0;
        s->pb->error = seek_error ? seek_error : caller_error;
    }
    return ret;
}

static int ogg_read_flush(AVFormatContext *s)
{
    struct ogg *ogg = s->priv_data;
    int got_data;

    /* without a discontinuity the buffered page is still valid */
    if (avio_tell(s->pb) == ogg->read_pos)
        return 0;

    got_data = data_packets_seen(ogg);
    ogg_reset(s);

    /* flushing must not add streams: the next link of a chain still has to
     * replace the current stream */
    if (got_data)
        ogg->streams[0].got_data = 1;

    return 0;
}

static int ogg_probe(const AVProbeData *p)
{
    if (!memcmp("OggS", p->buf, 5) && p->buf[5] <= 0x7)
        return AVPROBE_SCORE_MAX;
    return 0;
}

const FFInputFormat ff_ogg_demuxer = {
    .p.name         = "ogg",
    .p.long_name    = NULL_IF_CONFIG_SMALL("Ogg"),
    .p.extensions   = "ogg",
    .p.flags        = AVFMT_GENERIC_INDEX | AVFMT_TS_DISCONT | AVFMT_NOBINSEARCH,
    .priv_data_size = sizeof(struct ogg),
    .flags_internal = FF_INFMT_FLAG_INIT_CLEANUP | FF_INFMT_FLAG_READ_FLUSH,
    .read_probe     = ogg_probe,
    .read_header    = ogg_read_header,
    .read_packet    = ogg_read_packet,
    .read_close     = ogg_read_close,
    .read_seek2     = ogg_read_seek2,
    .read_flush     = ogg_read_flush,
};
