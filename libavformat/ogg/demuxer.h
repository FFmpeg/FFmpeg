/**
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
**/

#ifndef AVFORMAT_OGG_DEMUXER_H
#define AVFORMAT_OGG_DEMUXER_H

#include "libavformat/avformat.h"

struct ogg_codec {
    const int8_t *magic;
    uint8_t magicsize;
    const int8_t *name;
    /**
     * Attempt to process a packet as a header
     * @return 1 if the packet was a valid header,
     *         0 if the packet was not a header (was a data packet)
     *         -1 if an error occurred or for unsupported stream
     */
    int (*header)(AVFormatContext *, int);
    /**
     * Attempt to process a packet as a data packet
     * @return < 0 (AVERROR) code or -1 on error
     *         == 0 if the packet was a regular data packet.
     *         == 1 if the packet was a header from a chained bitstream.
     *            This will cause the packet to be skipped in calling code (ogg_packet()
     */
    int (*packet)(AVFormatContext *, int);
    /**
     * Translate a granule into a timestamp.
     * Will set dts if non-null and known.
     * @return pts
     */
    uint64_t (*gptopts)(AVFormatContext *, int, uint64_t, int64_t *dts);
    /**
     * 1 if granule is the start time of the associated packet.
     * 0 if granule is the end time of the associated packet.
     */
    int granule_is_start;
    /**
     * Number of expected headers
     */
    int nb_header;
    /**
     * Number of packets the decoder takes after a seek before it outputs
     * anything. The seek code handles 0 and 1.
     */
    int priming_packets;
    void (*cleanup)(AVFormatContext *s, int idx);
};

struct ogg_stream {
    uint8_t *buf;
    unsigned int bufsize;
    unsigned int bufpos;
    unsigned int pstart;
    unsigned int psize;
    unsigned int pflags;
    unsigned int pduration;
    uint32_t serial;
    uint64_t granule;
    uint64_t start_granule;
    int64_t lastpts;
    int64_t lastdts;
    int64_t sync_pos;   ///< file offset of the first page needed to reconstruct the current packet
    int64_t page_pos;   ///< file offset of the current page
    int64_t replay_pos; ///< file offset of the page where the first packet that ends on the last page that ended one starts
    int flags;
    const struct ogg_codec *codec;
    int header;
    int nsegs, segp;
    int first_seg; ///< first segment not discarded after a seek
    uint8_t segments[255];
    int incomplete; ///< whether we're expecting a continuation in the next page
    int page_start; ///< current packet is the first one starting in the page
    int page_end;   ///< current packet is the last one completed in the page
    int keyframe_seek;
    int64_t land_dts;   ///< timestamp the last seek that landed gave the stream in lavf, until it returns a packet
    int got_start;
    int at_start;   ///< no packet was timed yet since a read that began at the start of the stream
    int got_data;   ///< 1 if the stream got some data (non-initial packets), 0 otherwise
    int nb_header; ///< set to the number of parsed headers
    int start_trimming; ///< set the number of packets to drop from the start
    int end_trimming; ///< set the number of packets to drop from the end
    int replace; // < set to 1 after initializing a new chained stream
    uint8_t *new_metadata;
    size_t new_metadata_size;
    uint8_t *new_extradata;
    size_t new_extradata_size;
    void *private;
};

struct ogg_state {
    uint64_t pos;
    int curidx;
    struct ogg_state *next;
    int nstreams;
    struct ogg_stream streams[1];
};

struct ogg {
    struct ogg_stream *streams;
    int nstreams;
    int headers;
    int curidx;
    int64_t page_pos;                   ///< file offset of the current page
    int64_t read_pos;                   ///< input position at which the current read state is valid
    struct ogg_state *state;
    int seek_probe;                     ///< set while a seek reads packets: a page of a new link ends the read
    int64_t land_pos;                   ///< a seek landed here from the page before: earlier packets are dropped
    int64_t resume_pos;                 ///< after a seek that failed, packets that end before this page are dropped
    int seek_error;                     ///< first read or allocation error of the running seek
};

/**
 * Set the start time of a stream that has none. Only the first packet timed
 * since a read that began at the start of the stream sets it: a page reached
 * by a seek is not the start.
 *
 * @return 1 if the start time was set
 */
static inline int ogg_set_start_time(AVFormatContext *s, int idx, int64_t start)
{
    struct ogg *ogg = s->priv_data;

    if (!ogg->streams[idx].at_start ||
        s->streams[idx]->start_time != AV_NOPTS_VALUE)
        return 0;
    s->streams[idx]->start_time = start;
    return 1;
}

#define OGG_FLAG_CONT 1
#define OGG_FLAG_BOS  2
#define OGG_FLAG_EOS  4

#define OGG_NOGRANULE_VALUE (-1ull)

extern const struct ogg_codec ff_dirac_codec;
extern const struct ogg_codec ff_flac_codec;
extern const struct ogg_codec ff_ogm_audio_codec;
extern const struct ogg_codec ff_ogm_old_codec;
extern const struct ogg_codec ff_ogm_text_codec;
extern const struct ogg_codec ff_ogm_video_codec;
extern const struct ogg_codec ff_old_dirac_codec;
extern const struct ogg_codec ff_old_flac_codec;
extern const struct ogg_codec ff_opus_codec;
extern const struct ogg_codec ff_skeleton_codec;
extern const struct ogg_codec ff_speex_codec;
extern const struct ogg_codec ff_theora_codec;
extern const struct ogg_codec ff_vorbis_codec;
extern const struct ogg_codec ff_vp8_codec;

/**
 * Parse Vorbis comments, add metadata to an AVStream
 *
 * This function also attaches the metadata to the next decoded
 * packet as AV_PKT_DATA_STRINGS_METADATA
 *
 * @note  The buffer will be temporarily modified by this function,
 *        so it needs to be writable. Furthermore it must be padded
 *        by a single byte (not counted in size).
 *        All changes will have been reverted upon return.
 */
int ff_vorbis_update_metadata(AVFormatContext *s, AVStream *st,
                              const uint8_t *buf, int size);

static inline int
ogg_find_stream (struct ogg * ogg, int serial)
{
    int i;

    for (i = 0; i < ogg->nstreams; i++)
        if (ogg->streams[i].serial == serial)
            return i;

    return -1;
}

static inline uint64_t
ogg_gptopts (AVFormatContext * s, int i, uint64_t gp, int64_t *dts)
{
    struct ogg *ogg = s->priv_data;
    struct ogg_stream *os = ogg->streams + i;
    uint64_t pts = AV_NOPTS_VALUE;

    if(os->codec && os->codec->gptopts){
        pts = os->codec->gptopts(s, i, gp, dts);
    } else {
        pts = gp;
        if (dts)
            *dts = pts;
    }
    if (pts > INT64_MAX && pts != AV_NOPTS_VALUE) {
        // The return type is unsigned, we thus cannot return negative pts
        av_log(s, AV_LOG_ERROR, "invalid pts %"PRId64"\n", pts);
        pts = AV_NOPTS_VALUE;
    }

    return pts;
}

#endif /* AVFORMAT_OGG_DEMUXER_H */
