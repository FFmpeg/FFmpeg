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

#include "config_components.h"

#include <stdint.h>

#include "libavutil/crc.h"
#include "libavutil/mathematics.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/random_seed.h"
#include "libavcodec/bytestream.h"
#include "libavcodec/xiph.h"
#include "libavformat/avformat.h"
#include "libavformat/avio_internal.h"
#include "libavformat/internal.h"
#include "libavformat/metadata.h"
#include "libavformat/mux.h"
#include "libavformat/version.h"
#include "libavformat/vorbis/comment.h"
#include "muxer.h"

typedef struct OGGPageList {
    OGGPage page;
    struct OGGPageList *next;
} OGGPageList;

typedef struct OGGContext {
    const AVClass *class;
    OGGPageList *page_list;
    int64_t pref_duration;      ///< preferred page duration (0 => fill all segments)
    int serial_offset;
    int64_t start_preroll;      ///< pre-roll kept before a cut, -1 for the mapping's
    int failed; // if true all packet submission will fail.
    int ended;  ///< a new link could not be started, the packets that follow are dropped
} OGGContext;

#define OFFSET(x) offsetof(OGGContext, x)
#define PARAM AV_OPT_FLAG_ENCODING_PARAM

static int ogg_write_trailer(AVFormatContext *s);

static void ogg_free_pages(AVFormatContext *s)
{
    OGGContext *ogg = s->priv_data;
    OGGPageList *p = ogg->page_list;

    while (p) {
        OGGPageList *next = p->next;
        av_free(p);
        p = next;
    }
    ogg->page_list = NULL;
}

static const AVOption options[] = {
    { "serial_offset", "serial number offset, -1 to derive it from the stream headers",
        OFFSET(serial_offset), AV_OPT_TYPE_INT, { .i64 = -1 }, -1, INT_MAX, PARAM },
    { "page_duration", "preferred page duration, in microseconds",
        OFFSET(pref_duration), AV_OPT_TYPE_INT64, { .i64 = 1000000 }, 0, INT64_MAX, PARAM },
    { "start_preroll", "pre-roll kept before the start of a link cut mid-stream, -1us for what the codec needs",
        OFFSET(start_preroll), AV_OPT_TYPE_DURATION, { .i64 = -1 }, -1, INT_MAX, PARAM },
    { NULL },
};

static const AVClass ogg_muxer_class = {
    .class_name = "Ogg (audio/video/Speex/Opus) muxer",
    .item_name  = av_default_item_name,
    .option     = options,
    .version    = LIBAVUTIL_VERSION_INT,
};

static void ogg_cleanup_stream(AVStream *st)
{
    OGGStreamContext *oggstream = st->priv_data;

    for (int i = 0; i < 3; i++)
        av_freep(&oggstream->header[i]);
    av_packet_free(&oggstream->primer);
    if (oggstream->priv_data && oggstream->mapping->deinit)
        oggstream->mapping->deinit(st);
    av_freep(&oggstream->priv_data);
}

static void ogg_write_page(AVFormatContext *s, OGGPage *page, int extra_flags)
{
    OGGStreamContext *oggstream = s->streams[page->stream_index]->priv_data;
    uint8_t buf[4 + 1 + 1 + 8 + 4 + 4 + 4 + 1 + 255], *ptr = buf, *crc_pos;
    const AVCRC *crc_table = av_crc_get_table(AV_CRC_32_IEEE);
    /* Header pages held past ogg_write_header() are still marked as such. */
    enum AVIODataMarkerType marker = ffiocontext(s->pb)->current_type;
    int mark_header = page->header && marker != AVIO_DATA_MARKER_HEADER;
    uint32_t crc;

    bytestream_put_le32(&ptr, MKTAG('O', 'g', 'g', 'S'));
    bytestream_put_byte(&ptr, 0);
    bytestream_put_byte(&ptr, page->flags | extra_flags);
    bytestream_put_le64(&ptr, page->granule);
    bytestream_put_le32(&ptr, oggstream->serial_num);
    bytestream_put_le32(&ptr, oggstream->page_counter++);
    crc_pos = ptr;
    bytestream_put_le32(&ptr, 0);
    bytestream_put_byte(&ptr, page->segments_count);
    bytestream_put_buffer(&ptr, page->segments, page->segments_count);

    crc = av_crc(crc_table, 0, buf, ptr - buf);
    crc = av_crc(crc_table, crc, page->data, page->size);
    bytestream_put_be32(&crc_pos, crc);

    if (mark_header)
        avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_HEADER);
    avio_write(s->pb, buf, ptr - buf);
    avio_write(s->pb, page->data, page->size);
    if (mark_header)
        avio_write_marker(s->pb, AV_NOPTS_VALUE,
                          marker == AVIO_DATA_MARKER_TRAILER ? marker : AVIO_DATA_MARKER_UNKNOWN);
    avio_write_marker(s->pb, AV_NOPTS_VALUE, AVIO_DATA_MARKER_FLUSH_POINT);
    oggstream->page_count--;
}

static int ogg_key_granule(const OGGStreamContext *oggstream, int64_t granule)
{
    return oggstream->granule_key_mask && !(granule & oggstream->granule_key_mask);
}

static int64_t ogg_granule_to_timestamp(const OGGStreamContext *oggstream, int64_t granule)
{
    return (granule >> oggstream->granule_shift) + (granule & oggstream->granule_delta_mask);
}

static int ogg_compare_granule(AVFormatContext *s, OGGPage *next, OGGPage *page)
{
    AVStream *st2 = s->streams[next->stream_index];
    AVStream *st  = s->streams[page->stream_index];
    int64_t next_granule, cur_granule;

    if (next->granule == -1 || page->granule == -1)
        return 0;

    next_granule = av_rescale_q(ogg_granule_to_timestamp(st2->priv_data, next->granule),
                                st2->time_base, AV_TIME_BASE_Q);
    cur_granule  = av_rescale_q(ogg_granule_to_timestamp(st->priv_data, page->granule),
                                st ->time_base, AV_TIME_BASE_Q);
    return next_granule > cur_granule;
}

static int ogg_reset_cur_page(OGGStreamContext *oggstream)
{
    oggstream->page.granule = -1;
    oggstream->page.flags = 0;
    oggstream->page.header = 0;
    oggstream->page.segments_count = 0;
    oggstream->page.size = 0;
    return 0;
}

static int ogg_buffer_page(AVFormatContext *s, OGGStreamContext *oggstream)
{
    OGGContext *ogg = s->priv_data;
    OGGPageList **p = &ogg->page_list;
    const OGGPage *page = &oggstream->page;
    OGGPageList *l = av_malloc(sizeof(*l));
    unsigned earlier_pages = oggstream->page_count;

    if (!l) {
        ogg_reset_cur_page(oggstream);
        return AVERROR(ENOMEM);
    }
    l->page.start_granule  = page->start_granule;
    l->page.granule        = page->granule;
    l->page.stream_index   = page->stream_index;
    l->page.flags          = page->flags;
    l->page.header         = page->header;
    l->page.segments_count = page->segments_count;
    l->page.size           = page->size;
    memcpy(l->page.segments, page->segments, page->segments_count);
    memcpy(l->page.data, page->data, page->size);

    oggstream->page.start_granule = ogg_granule_to_timestamp(oggstream, oggstream->page.granule);
    oggstream->page_count++;
    ogg_reset_cur_page(oggstream);

    /* A page with no completed packet has no granule to sort by. Keep
     * each logical stream's pages in packet order across such pages. */
    while (*p) {
        if ((*p)->page.stream_index == l->page.stream_index)
            earlier_pages--;
        else if (!earlier_pages && !(*p)->page.header &&
                 ogg_compare_granule(s, &(*p)->page, &l->page))
            break;
        p = &(*p)->next;
    }
    l->next = *p;
    *p = l;

    return 0;
}

/**
 * @param keep_open leave the page completing the packet open until the
 *                  caller ends it
 */
static int ogg_buffer_data(AVFormatContext *s, AVStream *st,
                           const uint8_t *data, unsigned size, int64_t granule,
                           int header, int keep_open)
{
    OGGStreamContext *oggstream = st->priv_data;
    OGGContext *ogg = s->priv_data;
    int total_segments = size / 255 + 1;
    const uint8_t *p = data;
    int i, segments, len, ret, flush = 0;

    // Handles VFR by flushing page because this frame needs to have a timestamp
    // For theora and VP8, keyframes also need to have a timestamp to correctly mark
    // them as such, otherwise seeking will not work correctly at the very
    // least with old libogg versions.
    // Do not try to flush header packets though, that will create broken files.
    if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !header &&
        (ogg_granule_to_timestamp(oggstream, granule) >
         ogg_granule_to_timestamp(oggstream, oggstream->last_granule) + 1 ||
         ogg_key_granule(oggstream, granule))) {
        if (oggstream->page.granule != -1 &&
            (ret = ogg_buffer_page(s, oggstream)) < 0)
            return ret;
        flush = 1;
    }

    /* A page kept open can be full. Otherwise avoid a continued page. */
    if (oggstream->page.segments_count == 255 ||
        (!header && oggstream->page.size > 0 &&
         MAX_PAGE_SIZE - oggstream->page.size < size)) {
        if ((ret = ogg_buffer_page(s, oggstream)) < 0)
            return ret;
    }

    for (i = 0; i < total_segments; ) {
        OGGPage *page = &oggstream->page;

        segments = FFMIN(total_segments - i, 255 - page->segments_count);

        if (i && !page->segments_count)
            page->flags |= 1; // continued packet
        page->header |= header;

        memset(page->segments+page->segments_count, 255, segments - 1);
        page->segments_count += segments - 1;

        len = FFMIN(size, segments*255);
        page->segments[page->segments_count++] = len - (segments-1)*255;
        if (len)
            memcpy(page->data+page->size, p, len);
        p += len;
        size -= len;
        i += segments;
        page->size += len;

        if (i == total_segments)
            page->granule = granule;

        {
            AVRational time_base = s->streams[page->stream_index]->time_base;

            int64_t start = av_rescale_q(page->start_granule, time_base,
                                         AV_TIME_BASE_Q);
            int64_t next  = av_rescale_q(ogg_granule_to_timestamp(oggstream, page->granule),
                                         time_base, AV_TIME_BASE_Q);

            if (page->segments_count == 255) {
                if ((!keep_open || i < total_segments) &&
                    (ret = ogg_buffer_page(s, oggstream)) < 0)
                    return ret;
            } else if (!header && !keep_open) {
                if (ogg->pref_duration > 0 && next - start >= ogg->pref_duration) {
                    if ((ret = ogg_buffer_page(s, oggstream)) < 0)
                        return ret;
                }
            }
        }
    }

    if (flush && oggstream->page.granule != -1 &&
        (ret = ogg_buffer_page(s, oggstream)) < 0)
        return ret;

    return 0;
}

uint8_t *ff_ogg_write_vorbiscomment(int64_t offset, int bitexact,
                                    int *header_len, AVDictionary **m, int framing_bit,
                                    AVChapter **chapters, unsigned int nb_chapters)
{
    const char *vendor = bitexact ? "ffmpeg" : LIBAVFORMAT_IDENT;
    FFIOContext pb;
    int64_t size;
    uint8_t *p;

    ff_metadata_conv(m, ff_vorbis_comment_metadata_conv, NULL);

    size = ff_vorbis_comment_length(*m, vendor, chapters, nb_chapters);
    if (size < 0)
        return NULL;
    size += offset + framing_bit;
    if (size > INT_MAX)
        return NULL;
    p = av_mallocz(size);
    if (!p)
        return NULL;

    ffio_init_write_context(&pb, p + offset, size - offset);
    ff_vorbis_comment_write(&pb.pub, *m, vendor, chapters, nb_chapters);
    if (framing_bit)
        avio_w8(&pb.pub, 1);

    *header_len = size;
    return p;
}

int ff_ogg_build_xiph_headers(AVFormatContext *s, AVStream *st,
                              int first_header_size, int comment_type,
                              const char *name, int framing_bit)
{
    OGGStreamContext *oggstream = st->priv_data;
    const uint8_t *header[3];
    uint8_t *p;

    if (avpriv_split_xiph_headers(st->codecpar->extradata, st->codecpar->extradata_size,
                                  first_header_size, header, oggstream->header_len) < 0 ||
        oggstream->header_len[0] < first_header_size) {
        av_log(s, AV_LOG_ERROR, "Extradata corrupted\n");
        return AVERROR_INVALIDDATA;
    }

    oggstream->header[0] = av_memdup(header[0], oggstream->header_len[0]);
    oggstream->header[2] = av_memdup(header[2], oggstream->header_len[2]);
    if (!oggstream->header[0] || !oggstream->header[2])
        return AVERROR(ENOMEM);

    p = ff_ogg_write_vorbiscomment(7, s->flags & AVFMT_FLAG_BITEXACT,
                                   &oggstream->header_len[1], &st->metadata,
                                   framing_bit, NULL, 0);
    oggstream->header[1] = p;
    if (!p)
        return AVERROR(ENOMEM);

    bytestream_put_byte(&p, comment_type);
    bytestream_put_buffer(&p, name, 6);

    return 0;
}

static const OGGMuxerMapping *const ogg_mappings[] = {
    &ff_ogg_flac_muxer_mapping,
    &ff_ogg_opus_muxer_mapping,
    &ff_ogg_speex_muxer_mapping,
    &ff_ogg_theora_muxer_mapping,
    &ff_ogg_vorbis_muxer_mapping,
    &ff_ogg_vp8_muxer_mapping,
};

static const OGGMuxerMapping *ogg_find_mapping(enum AVCodecID codec_id)
{
    for (int i = 0; i < FF_ARRAY_ELEMS(ogg_mappings); i++)
        if (ogg_mappings[i]->codec_id == codec_id)
            return ogg_mappings[i];
    return NULL;
}

static void ogg_write_pages(AVFormatContext *s, int flush)
{
    OGGContext *ogg = s->priv_data;
    OGGPageList *next, *p;

    if (!ogg->page_list)
        return;

    for (p = ogg->page_list; p; ) {
        OGGStreamContext *oggstream =
            s->streams[p->page.stream_index]->priv_data;
        /* Data pages are queued behind header pages, see ogg_buffer_page(). */
        if (oggstream->headers_held && flush != 1)
            break;
        /* The last data page of a stream waits for EOS. A page still
         * being filled is later than any page already in the queue. */
        if (oggstream->page_count < 2 && !oggstream->page.segments_count &&
            !flush && !p->page.header)
            break;
        ogg_write_page(s, &p->page,
                       flush == 1 && oggstream->page_count == 1 ? 4 : 0); // eos
        next = p->next;
        av_freep(&p);
        p = next;
    }
    ogg->page_list = p;
}

/**
 * Derive a bitexact serial number from the stream's header packets, which
 * makes links muxed apart unlikely to share one, though not certain not to.
 */
static unsigned ogg_bitexact_serial(const OGGStreamContext *oggstream, unsigned seed)
{
    const AVCRC *table = av_crc_get_table(AV_CRC_32_IEEE);
    uint32_t crc = seed;

    for (int i = 0; i < 3; i++)
        if (oggstream->header_len[i])
            crc = av_crc(table, crc, oggstream->header[i], oggstream->header_len[i]);

    return crc;
}

static int ogg_serial_in_use(AVFormatContext *s, const AVStream *st, unsigned serial_num)
{
    for (int i = 0; i < s->nb_streams; i++) {
        const OGGStreamContext *oggstream = s->streams[i]->priv_data;
        if (s->streams[i] != st && oggstream && oggstream->serial_num == serial_num)
            return 1;
    }
    return 0;
}

static void ogg_set_serial(AVFormatContext *s, AVStream *st)
{
    OGGContext *ogg = s->priv_data;
    OGGStreamContext *oggstream = st->priv_data;
    unsigned serial_num;

    if (s->flags & AVFMT_FLAG_BITEXACT && ogg->serial_offset >= 0)
        serial_num = st->index + ogg->serial_offset;
    else if (s->flags & AVFMT_FLAG_BITEXACT)
        serial_num = ogg_bitexact_serial(oggstream, st->index);
    else
        serial_num = av_get_random_seed();
    while (ogg_serial_in_use(s, st, serial_num))
        serial_num = s->flags & AVFMT_FLAG_BITEXACT ? serial_num + 1
                                                    : av_get_random_seed();
    oggstream->serial_num = serial_num;
}

// This function can be used on an initialized context to reinitialize the
// streams.
static int ogg_init(AVFormatContext *s)
{
    OGGStreamContext *oggstream = NULL;
    int i;

    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        const OGGMuxerMapping *mapping = ogg_find_mapping(st->codecpar->codec_id);
        int err;

        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            avpriv_set_pts_info(st, 64, 1, st->codecpar->sample_rate);

        if (!mapping) {
            av_log(s, AV_LOG_ERROR, "Unsupported codec id in stream %d\n", i);
            return AVERROR(EINVAL);
        }

        if ((!st->codecpar->extradata || !st->codecpar->extradata_size) &&
            !mapping->optional_extradata) {
            av_log(s, AV_LOG_ERROR, "No extradata present\n");
            return AVERROR_INVALIDDATA;
        }
        oggstream = st->priv_data;

        if (!oggstream) {
            oggstream = av_mallocz(sizeof(*oggstream));
            if (!oggstream)
                return AVERROR(ENOMEM);
            st->priv_data = oggstream;
        } else {
            ogg_cleanup_stream(st);
            memset(oggstream, 0, sizeof(*oggstream));
        }

        oggstream->page.stream_index = i;
        oggstream->mapping = mapping;
        oggstream->link_anchor = AV_NOPTS_VALUE;
        oggstream->next_link_pts = AV_NOPTS_VALUE;
        oggstream->coded_start   = AV_NOPTS_VALUE;
        oggstream->start_pending = st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
        /* Held headers stop the pages of all streams, the start trim is
         * only written into those of a single stream. */
        oggstream->headers_held  = oggstream->start_pending && mapping->set_start_trim &&
                                   s->nb_streams == 1;
        if (mapping->priv_data_size) {
            oggstream->priv_data = av_mallocz(mapping->priv_data_size);
            if (!oggstream->priv_data)
                return AVERROR(ENOMEM);
        }

        av_dict_copy(&st->metadata, s->metadata, AV_DICT_DONT_OVERWRITE);

        err = mapping->init(s, st);
        if (err < 0)
            return err;

        ogg_set_serial(s, st);
    }

    return 0;
}

static int ogg_write_header(AVFormatContext *s)
{
    OGGStreamContext *oggstream = NULL;
    int i, j, ret;

    for (j = 0; j < s->nb_streams; j++) {
        oggstream = s->streams[j]->priv_data;
        oggstream->page.flags |= 2; // bos
        ret = ogg_buffer_data(s, s->streams[j], oggstream->header[0],
                              oggstream->header_len[0], 0, 1, 0);
        if (ret < 0)
            return ret;
        /* 255 lacing values end the page within ogg_buffer_data(). */
        if (oggstream->page.segments_count &&
            (ret = ogg_buffer_page(s, oggstream)) < 0)
            return ret;
    }
    for (j = 0; j < s->nb_streams; j++) {
        AVStream *st = s->streams[j];
        oggstream = st->priv_data;
        for (i = 1; i < 3; i++) {
            if (oggstream->header_len[i]) {
                ret = ogg_buffer_data(s, st, oggstream->header[i],
                                      oggstream->header_len[i], 0, 1, 0);
                if (ret < 0)
                    return ret;
            }
        }
        oggstream->page.header = 1;
        ret = ogg_buffer_page(s, oggstream);
        if (ret < 0)
            return ret;
    }

    oggstream->page.start_granule = AV_NOPTS_VALUE;

    ogg_write_pages(s, 2);

    return 0;
}

/**
 * Keep the current link when a new one cannot be started. New metadata is
 * then dropped, while new extradata ends the output, as the packets that
 * follow need its headers.
 */
static int ogg_skip_new_link(AVFormatContext *s, const uint8_t *new_extradata,
                             const char *reason)
{
    OGGContext *ogg = s->priv_data;

    if (!new_extradata) {
        av_log(s, AV_LOG_WARNING, "%s: new metadata ignored\n", reason);
        return 0;
    }

    av_log(s, AV_LOG_WARNING, "%s: ending the output at the current link\n", reason);
    ogg->ended = 1;
    return 0;
}

static int ogg_check_new_link(AVFormatContext *s, AVPacket *pkt)
{
    int ret = 0, replaced, rebased;
    const char *refused;
    size_t metadata_size, extradata_size;
    OGGContext *oggcontext = s->priv_data;
    AVStream *st = s->streams[pkt->stream_index];
    AVCodecParameters *par = st->codecpar;
    OGGStreamContext *oggstream = st->priv_data;
    const uint8_t *side_metadata = av_packet_get_side_data(pkt, AV_PKT_DATA_STRINGS_METADATA, &metadata_size);
    const uint8_t *new_extradata = av_packet_get_side_data(pkt, AV_PKT_DATA_NEW_EXTRADATA, &extradata_size);

    if (new_extradata && extradata_size == par->extradata_size &&
        !memcmp(new_extradata, par->extradata, extradata_size))
        new_extradata = NULL;

    if (!side_metadata && !new_extradata)
        return 0;

    /* The headers of the first link are written from codecpar before any packet. */
    if (!oggstream->packet_seen) {
        if (new_extradata)
            av_log(s, AV_LOG_WARNING, "New extradata on the first packet ignored: "
                   "the stream headers are already written!\n");
        return 0;
    }

    if (s->nb_streams > 1)
        return ogg_skip_new_link(s, new_extradata, "Multiple streams present");

    if (!oggstream->mapping->new_links)
        return ogg_skip_new_link(s, new_extradata,
                                 "This codec does not support starting a new Ogg link");

    if (oggstream->mapping->new_link_refused &&
        (refused = oggstream->mapping->new_link_refused(st, pkt, new_extradata, extradata_size)))
        return ogg_skip_new_link(s, new_extradata, refused);

    /* A link of which nothing is written yet is replaced, keeping its timing. */
    replaced  = oggstream->headers_held && oggstream->start_pending;
    rebased   = replaced ? oggstream->rebased : 1;
    if (replaced)
        ogg_free_pages(s);
    else if ((ret = ogg_write_trailer(s)) < 0)
        goto end;

    if (side_metadata) {
        av_dict_free(&st->metadata);
        ret = av_packet_unpack_dictionary(side_metadata, metadata_size, &st->metadata);
        if (ret < 0)
            goto end;
    }

    if (new_extradata) {
        if (extradata_size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) {
            ret = AVERROR_INVALIDDATA;
            goto end;
        }
        ret = ff_alloc_extradata(par, extradata_size);
        if (ret < 0)
            goto end;
        memcpy(par->extradata, new_extradata, extradata_size);
    }

    ret = ogg_init(s);
    if (ret < 0)
        goto end;

    /* Each link restarts its timestamps, the input packets do not. */
    oggstream->rebased            = rebased;
    oggstream->link_start_pending = rebased && par->codec_type == AVMEDIA_TYPE_AUDIO;

    ret = ogg_write_header(s);

end:
    oggcontext->failed = ret < 0;
    return ret;
}

/**
 * Number of samples to skip from the start of pkt, from its side data.
 */
static int64_t ogg_packet_start_trim(const AVPacket *pkt)
{
    size_t size;
    const uint8_t *skip = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &size);

    return skip && size >= 10 ? AV_RL32(skip) : 0;
}

/**
 * Number of samples to discard from the end of pkt, from its side data.
 */
static int64_t ogg_packet_end_trim(const AVPacket *pkt)
{
    size_t size;
    const uint8_t *skip = av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, &size);

    return skip && size >= 10 ? AV_RL32(skip + 4) : 0;
}

/**
 * Buffer a data packet at its link timestamp link_pts.
 *
 * @param keep_open see ogg_buffer_data()
 */
static int ogg_buffer_packet(AVFormatContext *s, AVStream *st,
                             const AVPacket *pkt, int64_t link_pts, int keep_open)
{
    OGGStreamContext *oggstream = st->priv_data;
    int64_t granule;
    int ret;

    if (oggstream->mapping->packet_granule)
        granule = oggstream->mapping->packet_granule(st, pkt, link_pts);
    else
        granule = link_pts + pkt->duration + oggstream->packet_granule_offset;

    /* In the units of ogg_granule_to_timestamp(), which ends the page. */
    if (oggstream->page.start_granule == AV_NOPTS_VALUE)
        oggstream->page.start_granule = oggstream->mapping->packet_granule ? link_pts :
                                        link_pts + oggstream->packet_granule_offset;

    ret = ogg_buffer_data(s, st, pkt->data, pkt->size, granule, 0, keep_open);
    if (ret < 0)
        return ret;

    oggstream->last_granule = granule;

    return 0;
}

/**
 * Write the start trim of a link into its held header packets and
 * identification header page.
 */
static void ogg_set_start_trim(AVFormatContext *s, AVStream *st, int64_t trim)
{
    OGGContext *ogg = s->priv_data;
    OGGStreamContext *oggstream = st->priv_data;

    oggstream->mapping->set_start_trim(st, trim);
    /* The identification header starts the first page of the link. */
    for (OGGPageList *p = ogg->page_list; p; p = p->next)
        if (p->page.stream_index == st->index && (p->page.flags & 2)) {
            memcpy(p->page.data, oggstream->header[0],
                   FFMIN(oggstream->header_len[0], p->page.size));
            break;
        }
    if (s->flags & AVFMT_FLAG_BITEXACT && ogg->serial_offset < 0)
        ogg_set_serial(s, st);
}

/**
 * Largest error of timestamps rounded by the input: Matroska rounds them to
 * the millisecond.
 */
static int64_t ogg_timestamp_rounding(const AVStream *st)
{
    return av_rescale_q(1, (AVRational){ 1, 1000 }, st->time_base);
}

/**
 * Samples the input decoder skips at the start of pkt, the first packet of a
 * link: its start skip, or else the pre-skip of the input headers.
 */
static int64_t ogg_decoder_start_skip(const OGGStreamContext *oggstream,
                                      const AVPacket *pkt)
{
    int64_t skip = ogg_packet_start_trim(pkt);

    return skip ? skip : oggstream->codec_start_trim;
}

/**
 * Samples of pre-roll the decoder needs to converge, in the stream time base.
 */
static int64_t ogg_start_preroll(const AVFormatContext *s, const AVStream *st)
{
    const OGGContext *ogg = s->priv_data;
    const OGGStreamContext *oggstream = st->priv_data;
    const OGGMuxerMapping *mapping = oggstream->mapping;

    if (mapping->start_preroll != OGG_START_PREROLL_DURATION)
        return 0;
    return av_rescale_q(ogg->start_preroll >= 0 ? ogg->start_preroll : mapping->start_preroll_us,
                        AV_TIME_BASE_Q, st->time_base);
}

/**
 * Link timestamp of the first coded sample of pkt, a packet before the start
 * of the link, and the samples the input decoder skips from there on.
 */
static int64_t ogg_preroll_packet_start(const AVStream *st, const AVPacket *pkt,
                                        int64_t link_pts)
{
    OGGStreamContext *oggstream = st->priv_data;
    int64_t skip = ogg_packet_start_trim(pkt);

    if (oggstream->coded_start == AV_NOPTS_VALUE) {
        oggstream->start_skip = ogg_decoder_start_skip(oggstream, pkt);
        /* Matroska rounds the timestamp, the pre-skip is exact. */
        if (oggstream->mapping->set_start_trim &&
            FFABS(link_pts + oggstream->start_skip) < ogg_timestamp_rounding(st))
            return -oggstream->start_skip;
        return link_pts;
    }
    /* The decoder replaces the skip left with a new one. */
    if (skip)
        oggstream->start_skip = skip;
    /* Duplicate Opus timestamps do not undo the progress made by the
     * dropped packet. A distinct timestamp can still mark a real gap. */
    if ((oggstream->mapping->packet_samples && link_pts == oggstream->last_dropped_pts) ||
        FFABS(link_pts - oggstream->coded_start) <= ogg_timestamp_rounding(st))
        return oggstream->coded_start;
    return link_pts;
}

static void ogg_log_dropped_preroll(AVFormatContext *s, const AVStream *st)
{
    const OGGStreamContext *oggstream = st->priv_data;

    if (oggstream->dropped_packets)
        av_log(s, AV_LOG_VERBOSE, "Stream %d: dropped %d %s pre-roll packets "
               "(%"PRId64" samples) before the start\n", st->index,
               oggstream->dropped_packets, avcodec_get_name(st->codecpar->codec_id),
               oggstream->dropped_samples);
}

/**
 * Write the start trim of a link, and report what its headers cannot
 * signal.
 *
 * @param trim samples to skip before the start of the presentation
 * @return the start trim written
 */
static int64_t ogg_write_start_trim(AVFormatContext *s, AVStream *st, int64_t trim)
{
    OGGStreamContext *oggstream = st->priv_data;
    const OGGMuxerMapping *mapping = oggstream->mapping;
    const char *codec = avcodec_get_name(st->codecpar->codec_id);
    int64_t converge = ogg_start_preroll(s, st);
    int64_t written;

    if (!mapping->set_start_trim)
        written = 0;
    else if (!oggstream->headers_held)
        written = oggstream->codec_start_trim;
    else
        written = FFMIN(trim, mapping->max_start_trim);

    ogg_log_dropped_preroll(s, st);
    if (trim > written)
        av_log(s, AV_LOG_WARNING, "Stream %d: %"PRId64" samples before the start "
               "cannot be trimmed in %s and are played\n", st->index,
               trim - written, codec);
    else if (trim < written)
        av_log(s, AV_LOG_WARNING, "Stream %d: the headers were written before "
               "the first packet, they skip %"PRId64" presented samples\n",
               st->index, written - trim);
    else if (trim < converge &&
             (trim != oggstream->codec_start_trim || oggstream->dropped_packets))
        av_log(s, AV_LOG_WARNING, "Stream %d: the link starts mid-stream with "
               "%"PRId64" samples of pre-roll, less than the %"PRId64" %s needs to "
               "converge\n", st->index, trim, converge, codec);

    if (mapping->set_start_trim && oggstream->headers_held)
        ogg_set_start_trim(s, st, written);
    return written;
}

/**
 * Buffer the held primer, ending at the link timestamp end.
 */
static int ogg_write_primer(AVFormatContext *s, AVStream *st, int64_t end)
{
    OGGStreamContext *oggstream = st->priv_data;
    int ret = ogg_buffer_packet(s, st, oggstream->primer,
                                end - oggstream->primer->duration, 1);

    av_packet_free(&oggstream->primer);
    return ret;
}

/**
 * Write a primer held when no presented packet follows yet, as the start of
 * its link. Called by a flush and by the trailer.
 */
static int ogg_commit_primer(AVFormatContext *s, AVStream *st, int flush)
{
    OGGStreamContext *oggstream = st->priv_data;
    /* A page completing only the primer cannot have a negative granule. */
    int64_t end = FFMAX(oggstream->coded_start, 0);

    if (!oggstream->primer)
        return 0;
    if (flush && oggstream->coded_start < 0)
        av_log(s, AV_LOG_WARNING, "Stream %d: flushed before the first presented "
               "packet, %"PRId64" samples before the start are played\n", st->index,
               -oggstream->coded_start);
    oggstream->start_pending   = 0;
    oggstream->link_pts_offset = oggstream->primer->pts + oggstream->primer->duration - end;
    oggstream->next_link_pts   = end;
    return ogg_write_primer(s, st, end);
}

/**
 * Handle a packet of an OGG_START_PREROLL_PRIMER link of which no packet is
 * written yet. The last packet ending before the start is held as the
 * primer, earlier ones are dropped. The packet after the primer is the first
 * presented: both go on the first page, whose granule trims the start, see
 * Vorbis I A.2.
 *
 * @return 1 when pkt is to be written, 0 when it was dropped or held
 */
static int ogg_start_primed_link(AVFormatContext *s, AVStream *st,
                                 const AVPacket *pkt, int64_t link_pts)
{
    OGGStreamContext *oggstream = st->priv_data;
    int64_t coded = ogg_preroll_packet_start(st, pkt, link_pts);
    int64_t trim  = FFMAX(oggstream->start_skip, -coded);
    AVPacket *primer = oggstream->primer;
    int ret;

    /* The decoder outputs nothing for the first packet it is given. */
    if (!primer || (pkt->duration > 0 && trim >= pkt->duration)) {
        if (primer) {
            oggstream->dropped_packets++;
            oggstream->dropped_samples += primer->duration;
        } else if (!(oggstream->primer = primer = av_packet_alloc())) {
            return AVERROR(ENOMEM);
        }
        av_packet_unref(primer);
        if ((ret = av_packet_ref(primer, pkt)) < 0) {
            av_packet_free(&oggstream->primer);
            return ret;
        }
        oggstream->start_skip       = FFMAX(oggstream->start_skip - pkt->duration, 0);
        oggstream->coded_start      = coded + pkt->duration;
        /* A primer clamped to the start does not repeat a pre-roll timestamp. */
        oggstream->last_dropped_pts = link_pts < 0 ? link_pts : AV_NOPTS_VALUE;
        return 0;
    }

    ogg_log_dropped_preroll(s, st);
    /* A later link restarts its timestamps where its decoder starts output. */
    if (oggstream->rebased)
        coded = -trim;
    if (trim > 0 && coded > -trim) {
        int64_t written = FFMAX(-coded, 0);

        av_log(s, AV_LOG_WARNING, "Stream %d: %"PRId64" samples skipped by the input "
               "cannot be trimmed at this Vorbis start timestamp and are played\n",
               st->index, trim - written);
        trim = written;
    }
    if (trim > 0 && (primer->size / 255 + pkt->size / 255 + 2 > 255 ||
                     primer->size + pkt->size > MAX_PAGE_SIZE)) {
        av_log(s, AV_LOG_WARNING, "Stream %d: the primer and the first presented "
               "packet do not fit in one page, %"PRId64" samples before the start "
               "are played\n", st->index, trim);
        coded = 0;
        trim  = 0;
    }
    oggstream->start_pending   = 0;
    oggstream->link_pts_offset = pkt->pts - coded;
    oggstream->start_page_trim = trim;
    /* A start in the granules must not share its page with the end trim,
     * see Vorbis I A.2. */
    oggstream->start_offset    = FFMAX(coded, 0);
    ret = ogg_write_primer(s, st, coded);
    return ret < 0 ? ret : 1;
}

/**
 * Handle a packet of a link of which no packet is written yet. Packets
 * presenting no sample are dropped once the pre-roll kept covers what the
 * decoder needs; the first packet kept sets the start trim.
 *
 * @return 1 when pkt is to be written, 0 when it was dropped
 */
static int ogg_start_link(AVFormatContext *s, AVStream *st,
                          const AVPacket *pkt, int64_t link_pts)
{
    OGGStreamContext *oggstream = st->priv_data;
    const OGGMuxerMapping *mapping = oggstream->mapping;
    /* Encoder priming is kept whole. */
    int64_t preroll = FFMAX(ogg_start_preroll(s, st), oggstream->codec_start_trim);
    int64_t max_trim = oggstream->headers_held ? mapping->max_start_trim
                                               : oggstream->codec_start_trim;
    int64_t coded, trim, next_trim, written;

    if (mapping->start_preroll == OGG_START_PREROLL_PRIMER)
        return ogg_start_primed_link(s, st, pkt, link_pts);
    coded     = ogg_preroll_packet_start(st, pkt, link_pts);
    trim      = FFMAX(oggstream->start_skip, -coded);
    next_trim = FFMAX(oggstream->start_skip - pkt->duration, -(coded + pkt->duration));

    /* A packet of unknown duration may hold presented samples. Written
     * headers keep their trim, which must not skip presented samples. */
    if (pkt->duration > 0 && trim >= pkt->duration &&
        (next_trim >= preroll ||
         (mapping->set_start_trim && trim > max_trim &&
          (oggstream->headers_held || next_trim >= max_trim)))) {
        oggstream->dropped_packets++;
        oggstream->dropped_samples += pkt->duration;
        oggstream->start_skip       = FFMAX(oggstream->start_skip - pkt->duration, 0);
        oggstream->coded_start      = coded + pkt->duration;
        oggstream->last_dropped_pts = link_pts;
        return 0;
    }

    oggstream->start_pending = 0;
    written = ogg_write_start_trim(s, st, trim);
    /* What the start trim cannot skip is presented from the start. */
    coded = FFMAX(coded, coded + trim - written);
    oggstream->link_pts_offset = pkt->pts - coded;
    /* A start in the granules must not share its page with the end trim,
     * see RFC 7845 4.5. */
    if (mapping->set_start_trim)
        oggstream->start_offset = FFMAX(coded + oggstream->packet_granule_offset, 0);

    return 1;
}

static int ogg_write_packet_internal(AVFormatContext *s, AVPacket *pkt)
{
    AVStream *st = s->streams[pkt->stream_index];
    OGGContext *oggcontext = s->priv_data;
    OGGStreamContext *oggstream = st->priv_data;
    int64_t link_pts, end_trim = ogg_packet_end_trim(pkt);
    int ret, new_link = 0, starting, end_trim_signalled = 1, samples = -1;

    if (oggcontext->failed)
        return AVERROR_INVALIDDATA;
    if (oggcontext->ended)
        return 0;

    ret = ogg_check_new_link(s, pkt);
    if (ret < 0 || oggcontext->ended)
        return ret;
    oggstream->packet_seen = 1;

    /* Keep a start page open until the next packet needs its own page. A
     * queued last page can block other streams. */
    if (oggstream->start_offset || oggstream->start_page_trim) {
        if (oggstream->page.segments_count &&
            (ret = ogg_buffer_page(s, oggstream)) < 0)
            return ret;
        oggstream->start_offset          = 0;
        oggstream->start_page_trim       = 0;
        oggstream->start_primer_segments = 0;
    }

    if (oggstream->mapping->packet_samples) {
        samples = oggstream->mapping->packet_samples(st, pkt);
        /* Without explicit end padding, a duration shorter than the coded
         * samples by more than its rounding ends the presentation early,
         * as MP4 does. Start skip on the same packet is independent. */
        if (samples >= 0 && pkt->duration > 0 &&
            samples - pkt->duration > ogg_timestamp_rounding(st) &&
            !end_trim) {
            end_trim = samples - pkt->duration;
            end_trim_signalled = 0;
        }
        if (samples >= 0)
            pkt->duration = samples;
    }
    starting = oggstream->start_pending || oggstream->link_start_pending;

    if (oggstream->link_start_pending) {
        oggstream->link_pts_offset    = pkt->pts + ogg_decoder_start_skip(oggstream, pkt);
        oggstream->link_start_pending = 0;
        new_link = 1;
    }
    link_pts = pkt->pts - oggstream->link_pts_offset;

    if (oggstream->start_pending) {
        ret = ogg_start_link(s, st, pkt, link_pts);
        if (ret <= 0)
            return ret;
        link_pts = pkt->pts - oggstream->link_pts_offset;
        /* If a positive-start Vorbis link ends on this packet, its end
         * trim needs a page of its own. Defer the split when both packets
         * fit, so an interior trim does not split the initial page. */
        if (oggstream->start_offset && end_trim &&
            oggstream->mapping->start_preroll == OGG_START_PREROLL_PRIMER) {
            int primer_segments = oggstream->page.segments_count;

            if (primer_segments + pkt->size / 255 + 1 <= 255)
                oggstream->start_primer_segments = primer_segments;
            else if ((ret = ogg_buffer_page(s, oggstream)) < 0)
                return ret;
        }
    }
    /* The first packet of a later link may carry the timestamps of the
     * previous link. */
    if (oggstream->link_anchor != AV_NOPTS_VALUE) {
        if (FFABS(link_pts - oggstream->link_anchor) > ogg_timestamp_rounding(st)) {
            oggstream->link_pts_offset = pkt->pts - oggstream->link_anchor;
            link_pts = oggstream->link_anchor;
        }
        oggstream->link_anchor = AV_NOPTS_VALUE;
    }

    /* Audio granules count samples: the packet durations are followed while
     * the timestamps agree with them within their rounding, and always when
     * the durations are read from the packets. */
    if (oggstream->next_link_pts != AV_NOPTS_VALUE &&
        (samples >= 0 ||
         FFABS(link_pts - oggstream->next_link_pts) <= ogg_timestamp_rounding(st)))
        link_pts = oggstream->next_link_pts;

    ret = ogg_buffer_packet(s, st, pkt, link_pts,
                            oggstream->start_offset || oggstream->start_page_trim);
    if (ret < 0)
        return ret;
    if (oggstream->mapping->packet_samples) {
        if (oggstream->end_trim && oggstream->end_trim_signalled)
            av_log(s, AV_LOG_WARNING, "Stream %d: %"PRId64" samples discarded "
                   "inside the link cannot be signalled and are played\n",
                   st->index, oggstream->end_trim);
        oggstream->end_trim = av_clip64(end_trim, 0, pkt->duration);
        oggstream->end_trim_signalled = end_trim_signalled;
        /* An end trim can put this packet wholly before the presentation. */
        if (oggstream->last_granule - oggstream->end_trim > oggstream->packet_granule_offset ||
            pkt->duration <= 0)
            oggstream->headers_held = 0;
        if (!starting && ogg_packet_start_trim(pkt))
            av_log(s, AV_LOG_WARNING, "Stream %d: %"PRId64" samples skipped "
                   "inside the link cannot be signalled and are played\n",
                   st->index, ogg_packet_start_trim(pkt));
    }
    if (new_link && pkt->duration > 0)
        oggstream->link_anchor = link_pts + pkt->duration;
    if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
        oggstream->next_link_pts = pkt->duration > 0 ? link_pts + pkt->duration
                                                     : AV_NOPTS_VALUE;

    ogg_write_pages(s, 0);

    return 0;
}

/**
 * Take the end trim of the last packet of the link off the granule of the
 * page it completes on, which ends the link. Called before that page is
 * written by the trailer.
 */
static void ogg_apply_end_trim(AVFormatContext *s, AVStream *st)
{
    OGGContext *ogg = s->priv_data;
    OGGStreamContext *oggstream = st->priv_data;
    OGGPage *last = oggstream->page.granule == oggstream->last_granule ? &oggstream->page : NULL;
    int64_t end_trim = oggstream->end_trim;

    oggstream->end_trim = 0;
    if (!end_trim)
        return;
    for (OGGPageList *p = ogg->page_list; p && !last; p = p->next)
        if (p->page.stream_index == st->index && p->page.granule == oggstream->last_granule)
            last = &p->page;
    if (last) {
        last->granule -= end_trim;
        /* A single Opus page cannot carry both a start offset and an end
         * trim, see RFC 7845 4.5. The pre-skip must not exceed the granule. */
        if (oggstream->start_offset &&
            oggstream->mapping->start_preroll != OGG_START_PREROLL_PRIMER) {
            last->granule = FFMAX(last->granule - oggstream->start_offset,
                                  oggstream->packet_granule_offset);
            av_log(s, AV_LOG_WARNING, "Stream %d: keeping the end trim, "
                   "the positive start offset of %"PRId64" samples is lost\n",
                   st->index, oggstream->start_offset);
        }
    } else {
        av_log(s, AV_LOG_WARNING, "Stream %d: the last page was flushed before "
               "the end of the link, its end trim of %"PRId64" samples is played\n",
               st->index, end_trim);
    }
}

static int ogg_write_packet(AVFormatContext *s, AVPacket *pkt)
{
    int i, ret;

    if (pkt)
        return pkt->size || !pkt->side_data_elems ? ogg_write_packet_internal(s, pkt) : 0;

    for (i = 0; i < s->nb_streams; i++) {
        OGGStreamContext *oggstream = s->streams[i]->priv_data;
        if ((ret = ogg_commit_primer(s, s->streams[i], 1)) < 0)
            return ret;
        /* A flush writes the headers, whatever the start trim. */
        oggstream->headers_held = 0;
        oggstream->start_primer_segments = 0;
        if (oggstream->page.segments_count &&
            (ret = ogg_buffer_page(s, oggstream)) < 0)
            return ret;
    }

    ogg_write_pages(s, 2);
    return 1;
}

/**
 * A link ending inside its pre-roll presents nothing: its headers, still
 * held, skip all samples up to its trimmed EOS granule.
 */
static void ogg_end_preroll_link(AVFormatContext *s, AVStream *st)
{
    OGGStreamContext *oggstream = st->priv_data;

    int64_t end_granule = oggstream->last_granule - oggstream->end_trim;

    if (!oggstream->headers_held || oggstream->start_pending ||
        end_granule >= oggstream->packet_granule_offset)
        return;
    ogg_set_start_trim(s, st, end_granule);
}

/**
 * Let the primer establish the positive start on its own page, so the EOS
 * page can trim the following packet.
 */
static int ogg_split_primer_page(AVFormatContext *s, OGGStreamContext *oggstream)
{
    OGGPage *page = &oggstream->page;
    int primer_segments = oggstream->start_primer_segments;
    int primer_size = (primer_segments - 1) * 255 + page->segments[primer_segments - 1];
    int audio_segments = page->segments_count - primer_segments;
    int audio_size = page->size - primer_size;
    int64_t granule = page->granule;
    int ret;

    page->segments_count = primer_segments;
    page->size           = primer_size;
    page->granule        = oggstream->start_offset;
    ret = ogg_buffer_page(s, oggstream);
    if (ret < 0)
        return ret;

    /* ogg_buffer_page() resets the counters but leaves the arrays intact. */
    memmove(page->segments, page->segments + primer_segments, audio_segments);
    memmove(page->data, page->data + primer_size, audio_size);
    page->segments_count = audio_segments;
    page->size           = audio_size;
    page->granule        = granule;
    oggstream->start_primer_segments = 0;
    return 0;
}

static int ogg_write_trailer(AVFormatContext *s)
{
    int i, ret;

    /* flush current page if needed */
    for (i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        OGGStreamContext *oggstream = st->priv_data;

        if ((ret = ogg_commit_primer(s, st, 0)) < 0)
            return ret;
        if (oggstream->start_primer_segments && oggstream->end_trim &&
            (ret = ogg_split_primer_page(s, oggstream)) < 0)
            return ret;
        /* An EOS granule only trims the end, see Vorbis I A.2: the samples
         * before the start are played, then all of the link. */
        if (oggstream->start_page_trim && oggstream->page.segments_count) {
            av_log(s, AV_LOG_WARNING, "Stream %d: the link ends on its first page, "
                   "%"PRId64" samples before the start are played\n", st->index,
                   oggstream->start_page_trim);
            oggstream->page.granule += oggstream->start_page_trim;
            oggstream->last_granule  = oggstream->page.granule;
        }
        oggstream->start_page_trim = 0;
        ogg_end_preroll_link(s, st);
        ogg_apply_end_trim(s, st);

        if (oggstream->page.segments_count &&
            (ret = ogg_buffer_page(s, oggstream)) < 0)
            return ret;
    }

    ogg_write_pages(s, 1);

    return 0;
}

static void ogg_free(AVFormatContext *s)
{
    for (int i = 0; i < s->nb_streams; i++) {
        AVStream *st = s->streams[i];
        if (st->priv_data)
            ogg_cleanup_stream(st);
    }

    ogg_free_pages(s);
}

#if CONFIG_OGG_MUXER
const FFOutputFormat ff_ogg_muxer = {
    .p.name            = "ogg",
    .p.long_name       = NULL_IF_CONFIG_SMALL("Ogg"),
    .p.mime_type       = "application/ogg",
    .p.extensions      = "ogg"
#if !CONFIG_OGV_MUXER
                         ",ogv"
#endif
#if !CONFIG_SPX_MUXER
                         ",spx"
#endif
#if !CONFIG_OPUS_MUXER
                         ",opus"
#endif
                         ,
    .priv_data_size    = sizeof(OGGContext),
    .p.audio_codec     = CONFIG_LIBVORBIS_ENCODER ?
                         AV_CODEC_ID_VORBIS : AV_CODEC_ID_FLAC,
    .p.video_codec     = AV_CODEC_ID_THEORA,
    .init              = ogg_init,
    .write_header      = ogg_write_header,
    .write_packet      = ogg_write_packet,
    .write_trailer     = ogg_write_trailer,
    .deinit            = ogg_free,
    .p.flags           = AVFMT_TS_NEGATIVE | AVFMT_TS_NONSTRICT,
    .p.priv_class      = &ogg_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH | FF_OFMT_FLAG_NO_PRE_TRAILER_FLUSH,
};
#endif

#if CONFIG_OGA_MUXER
const FFOutputFormat ff_oga_muxer = {
    .p.name            = "oga",
    .p.long_name       = NULL_IF_CONFIG_SMALL("Ogg Audio"),
    .p.mime_type       = "audio/ogg",
    .p.extensions      = "oga",
    .priv_data_size    = sizeof(OGGContext),
    .p.audio_codec     = AV_CODEC_ID_FLAC,
    .init              = ogg_init,
    .write_header      = ogg_write_header,
    .write_packet      = ogg_write_packet,
    .write_trailer     = ogg_write_trailer,
    .deinit            = ogg_free,
    .p.flags           = AVFMT_TS_NEGATIVE,
    .p.priv_class      = &ogg_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH | FF_OFMT_FLAG_NO_PRE_TRAILER_FLUSH,
};
#endif

#if CONFIG_OGV_MUXER
const FFOutputFormat ff_ogv_muxer = {
    .p.name            = "ogv",
    .p.long_name       = NULL_IF_CONFIG_SMALL("Ogg Video"),
    .p.mime_type       = "video/ogg",
    .p.extensions      = "ogv",
    .priv_data_size    = sizeof(OGGContext),
    .p.audio_codec     = CONFIG_LIBVORBIS_ENCODER ?
                         AV_CODEC_ID_VORBIS : AV_CODEC_ID_FLAC,
    .p.video_codec     = CONFIG_LIBTHEORA_ENCODER ?
                         AV_CODEC_ID_THEORA : AV_CODEC_ID_VP8,
    .init              = ogg_init,
    .write_header      = ogg_write_header,
    .write_packet      = ogg_write_packet,
    .write_trailer     = ogg_write_trailer,
    .deinit            = ogg_free,
    .p.flags           = AVFMT_TS_NEGATIVE | AVFMT_TS_NONSTRICT,
    .p.priv_class      = &ogg_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH | FF_OFMT_FLAG_NO_PRE_TRAILER_FLUSH,
};
#endif

#if CONFIG_SPX_MUXER
const FFOutputFormat ff_spx_muxer = {
    .p.name            = "spx",
    .p.long_name       = NULL_IF_CONFIG_SMALL("Ogg Speex"),
    .p.mime_type       = "audio/ogg",
    .p.extensions      = "spx",
    .priv_data_size    = sizeof(OGGContext),
    .p.audio_codec     = AV_CODEC_ID_SPEEX,
    .init              = ogg_init,
    .write_header      = ogg_write_header,
    .write_packet      = ogg_write_packet,
    .write_trailer     = ogg_write_trailer,
    .deinit            = ogg_free,
    .p.flags           = AVFMT_TS_NEGATIVE,
    .p.priv_class      = &ogg_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH | FF_OFMT_FLAG_NO_PRE_TRAILER_FLUSH,
};
#endif

#if CONFIG_OPUS_MUXER
const FFOutputFormat ff_opus_muxer = {
    .p.name            = "opus",
    .p.long_name       = NULL_IF_CONFIG_SMALL("Ogg Opus"),
    .p.mime_type       = "audio/ogg",
    .p.extensions      = "opus",
    .priv_data_size    = sizeof(OGGContext),
    .p.audio_codec     = AV_CODEC_ID_OPUS,
    .init              = ogg_init,
    .write_header      = ogg_write_header,
    .write_packet      = ogg_write_packet,
    .write_trailer     = ogg_write_trailer,
    .deinit            = ogg_free,
    .p.flags           = AVFMT_TS_NEGATIVE,
    .p.priv_class      = &ogg_muxer_class,
    .flags_internal    = FF_OFMT_FLAG_ALLOW_FLUSH | FF_OFMT_FLAG_NO_PRE_TRAILER_FLUSH,
};
#endif
