/*
 * Ogg Vorbis muxer mapping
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

#include "libavcodec/vorbis_parser.h"
#include "libavformat/ogg/muxer.h"

typedef struct VorbisMuxerContext {
    AVVorbisParseContext *parser;
    int window_known; ///< a packet was parsed: the next count is exact
} VorbisMuxerContext;

static int vorbis_init(AVFormatContext *s, AVStream *st)
{
    OGGStreamContext *oggstream = st->priv_data;
    VorbisMuxerContext *vorbis = oggstream->priv_data;
    int ret = ff_ogg_build_xiph_headers(s, st, 30, 3, "vorbis", 1);

    if (ret < 0)
        return ret;
    /* Without the parser, the granules follow the timestamps. */
    vorbis->parser = av_vorbis_parse_init(st->codecpar->extradata,
                                          st->codecpar->extradata_size);
    if (vorbis->parser)
        av_vorbis_parse_reset(vorbis->parser);
    vorbis->window_known = 0;
    return 0;
}

static int vorbis_packet_samples(AVStream *st, const AVPacket *pkt)
{
    OGGStreamContext *oggstream = st->priv_data;
    VorbisMuxerContext *vorbis = oggstream->priv_data;
    int samples;

    if (!vorbis->parser)
        return -1;
    samples = av_vorbis_parse_frame(vorbis->parser, pkt->data, pkt->size);
    /* The window before the first packet is a guess: a longer duration
     * tells a longer window. */
    if (!vorbis->window_known && pkt->duration > samples)
        samples = -1;
    vorbis->window_known = 1;
    return samples;
}

static void vorbis_deinit(AVStream *st)
{
    OGGStreamContext *oggstream = st->priv_data;
    VorbisMuxerContext *vorbis = oggstream->priv_data;

    av_vorbis_parse_free(&vorbis->parser);
}

const OGGMuxerMapping ff_ogg_vorbis_muxer_mapping = {
    .codec_id       = AV_CODEC_ID_VORBIS,
    .new_links      = 1,
    .priv_data_size = sizeof(VorbisMuxerContext),
    /* A Vorbis start trim needs its own page layout, see Vorbis I A.2. */
    .start_preroll  = OGG_START_PREROLL_ALL,
    .init           = vorbis_init,
    .packet_samples = vorbis_packet_samples,
    .deinit         = vorbis_deinit,
};
