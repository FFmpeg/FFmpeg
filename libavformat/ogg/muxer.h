/*
 * Ogg muxer
 * Copyright (c) 2007 Baptiste Coudurier <baptiste dot coudurier at free dot fr>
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

#ifndef AVFORMAT_OGG_MUXER_H
#define AVFORMAT_OGG_MUXER_H

#include <stdint.h>

#include "libavutil/dict.h"
#include "libavformat/avformat.h"

#define MAX_PAGE_SIZE 65025

typedef struct OGGPage {
    int64_t start_granule;
    int64_t granule;
    int stream_index;
    uint8_t flags;
    uint8_t header; ///< holds header packets, which precede all data pages
    uint8_t segments_count;
    uint8_t segments[255];
    uint8_t data[MAX_PAGE_SIZE];
    uint16_t size;
} OGGPage;

typedef struct OGGMuxerMapping OGGMuxerMapping;

/**
 * Pre-roll kept before the start of a link cut mid-stream.
 */
enum OGGStartPreroll {
    OGG_START_PREROLL_NONE,
    /** OGGMuxerMapping.start_preroll_us, for the decoder to converge. */
    OGG_START_PREROLL_DURATION,
    /**
     * The last packet before the start: the decoder outputs nothing for its
     * first packet, and the granule of the first page trims the next one.
     */
    OGG_START_PREROLL_PRIMER,
};

typedef struct OGGStreamContext {
    unsigned page_counter;
    uint8_t *header[3];
    int header_len[3];
    const OGGMuxerMapping *mapping;
    void *priv_data; ///< state of the mapping
    /**
     * Granule layout, set by the mapping. The timestamp of a granule is its
     * high part, above granule_shift bits, plus its granule_delta_mask bits.
     */
    unsigned granule_shift;
    int64_t granule_delta_mask;
    int64_t granule_key_mask;  ///< bits all clear on keyframes, 0 when no granule marks one
    int packet_granule_offset; ///< added to the end timestamp of a packet without packet_granule
    int codec_start_trim; ///< start trim of the input headers, the encoder priming
    int eos;
    unsigned page_count; ///< number of page buffered
    OGGPage page; ///< current page
    unsigned serial_num; ///< serial number
    int64_t last_granule; ///< last packet granule
    int packet_seen; ///< true when packets have been submitted
    int rebased; ///< the link follows another one, its timestamps restart
    int link_start_pending; ///< the next packet sets link_pts_offset
    int64_t link_pts_offset; ///< input timestamp at which the current link starts presenting
    /** End of the first packet of a later link, which the second one anchors to. */
    int64_t link_anchor;
    int64_t next_link_pts; ///< end of the previous audio packet in its link
    /** End trim of the last packet, taken off the granule of the last page of the link. */
    int64_t end_trim;
    int end_trim_signalled; ///< end_trim comes from side data, not from a short duration
    int start_pending; ///< no packet of the link is written yet
    /** The header pages are held until the start trim of the link is written in them. */
    int headers_held;
    /** Expected link timestamp of the next packet before the start of the link. */
    int64_t coded_start;
    int64_t last_dropped_pts; ///< input link timestamp of the last dropped packet
    int64_t start_skip; ///< samples the input decoder still skips before the start
    int64_t start_offset; ///< positive start offset until a second packet arrives
    AVPacket *primer; ///< packet before the start of an OGG_START_PREROLL_PRIMER link
    /** Start trim in the granule of the open first page, ended by the next packet. */
    int64_t start_page_trim;
    int start_primer_segments; ///< primer laces at the start of the open page
    int dropped_packets; ///< pre-roll packets dropped at the start of the link
    int64_t dropped_samples; ///< duration of dropped_packets
} OGGStreamContext;

/**
 * Codec mapping of the muxer: the parts of the Ogg encapsulation that depend
 * on the codec.
 */
struct OGGMuxerMapping {
    enum AVCodecID codec_id;
    size_t priv_data_size;  ///< size of OGGStreamContext.priv_data
    int optional_extradata; ///< the headers can be built without extradata
    int new_links;          ///< a new link can replace the current one
    enum OGGStartPreroll start_preroll;
    int start_preroll_us;   ///< for OGG_START_PREROLL_DURATION
    int max_start_trim;     ///< largest start trim set_start_trim can write
    /**
     * Build the header packets in OGGStreamContext.header, adjusting the
     * stream time base when the codec sets its own.
     */
    int (*init)(AVFormatContext *s, AVStream *st);
    /**
     * Write the start trim of the link into OGGStreamContext.header, and into
     * the granules when they count it.
     */
    void (*set_start_trim)(AVStream *st, int64_t trim);
    /**
     * @return why a new link cannot start with this packet, NULL if it can.
     *         When the callback is NULL, the codec imposes no additional
     *         packet restriction.
     */
    const char *(*new_link_refused)(const AVStream *st, const AVPacket *pkt,
                                    const uint8_t *new_extradata, size_t size);
    /**
     * @param pts the packet timestamp within its link
     * @return the granule of a packet. When NULL, the granule is the
     *         packet's end timestamp plus OGGStreamContext.packet_granule_offset.
     */
    int64_t (*packet_granule)(AVStream *st, const AVPacket *pkt, int64_t pts);
    /**
     * Set when the codec lets the duration of a packet be read from its data.
     * The granules of a link then count these durations from its first
     * packet, whatever the timestamps. Without it, they follow the packet
     * durations while the timestamps agree with them within their rounding,
     * see ogg_timestamp_rounding().
     *
     * Called on every packet, in order.
     *
     * @return the duration of a packet in the stream time base, or a negative
     *         value when it cannot be read
     */
    int (*packet_samples)(AVStream *st, const AVPacket *pkt);
    /**
     * Free what init allocated in OGGStreamContext.priv_data.
     */
    void (*deinit)(AVStream *st);
};

/**
 * Allocate a comment header packet holding a VorbisComment. The metadata is
 * converted to VorbisComment field names in place.
 *
 * @param offset      the number of zeroed bytes before the VorbisComment, left
 *                    for the codec's packet type
 * @param header_len  set to the packet size
 * @param framing_bit whether the packet ends with a framing bit
 * @return the packet, to free with av_free(), or NULL on error
 */
uint8_t *ff_ogg_write_vorbiscomment(int64_t offset, int bitexact,
                                    int *header_len, AVDictionary **m, int framing_bit,
                                    AVChapter **chapters, unsigned int nb_chapters);

/**
 * Build the headers of a codec using the Xiph header layout: identification,
 * comment and setup packets laced in the extradata.
 *
 * @param first_header_size the size of the identification header
 * @param comment_type      the packet type of the comment header
 * @param name              the codec name in the comment header
 * @param framing_bit       whether the comment header ends with a framing bit
 */
int ff_ogg_build_xiph_headers(AVFormatContext *s, AVStream *st,
                              int first_header_size, int comment_type,
                              const char *name, int framing_bit);

extern const OGGMuxerMapping ff_ogg_flac_muxer_mapping;
extern const OGGMuxerMapping ff_ogg_opus_muxer_mapping;
extern const OGGMuxerMapping ff_ogg_speex_muxer_mapping;
extern const OGGMuxerMapping ff_ogg_theora_muxer_mapping;
extern const OGGMuxerMapping ff_ogg_vorbis_muxer_mapping;
extern const OGGMuxerMapping ff_ogg_vp8_muxer_mapping;

#endif /* AVFORMAT_OGG_MUXER_H */
