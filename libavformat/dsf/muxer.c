/*
 * DSD Stream File (DSF) muxer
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

#include "libavutil/channel_layout.h"
#include "libavutil/dict.h"
#include "libavformat/avformat.h"
#include "libavformat/avio_internal.h"
#include "libavformat/dsf.h"
#include "libavformat/id3v2.h"
#include "libavformat/internal.h"
#include "libavformat/mux.h"

#define DSF_BLOCK_SIZE          4096
#define DSF_TOTAL_SIZE_OFFSET   12
#define DSF_METADATA_OFFSET     20
#define DSF_SAMPLE_COUNT_OFFSET 64
#define DSF_DATA_CHUNK_OFFSET   80
#define DSF_DATA_SIZE_OFFSET    84

typedef struct DSFMuxContext {
    int channel_type;
    /** DSD bytes written per channel, padding excluded. */
    int64_t bytes_per_channel;
    /** Set once a partial block was written: it must be the last one. */
    int padded;
} DSFMuxContext;

/**
 * DSF names the surround pair back left and back right; SACD and most
 * sources call them side channels, at the same position in the order.
 */
static uint64_t dsf_channel_mask(const AVChannelLayout *layout)
{
    AVChannelLayout native = { 0 };
    uint64_t mask;

    if (layout->order == AV_CHANNEL_ORDER_NATIVE)
        native = *layout;
    else if (layout->order == AV_CHANNEL_ORDER_UNSPEC)
        av_channel_layout_default(&native, layout->nb_channels);
    if (native.order != AV_CHANNEL_ORDER_NATIVE)
        return 0;

    mask = native.u.mask;
    if (!(mask & (AV_CH_BACK_LEFT | AV_CH_BACK_RIGHT)) &&
        (mask & AV_CH_SIDE_LEFT) && (mask & AV_CH_SIDE_RIGHT))
        mask ^= AV_CH_SIDE_LEFT | AV_CH_SIDE_RIGHT |
                AV_CH_BACK_LEFT | AV_CH_BACK_RIGHT;
    return mask;
}

static int dsf_channel_type(const AVChannelLayout *layout)
{
    uint64_t mask = dsf_channel_mask(layout);

    for (int type = 1; type < FF_ARRAY_ELEMS(dsf_channel_layout); type++)
        if (mask == dsf_channel_layout[type].u.mask)
            return type;
    return 0;
}

static int dsf_query_codec(enum AVCodecID codec_id, int std_compliance)
{
    return codec_id == AV_CODEC_ID_DSD_LSBF_PLANAR ||
           codec_id == AV_CODEC_ID_DSD_MSBF_PLANAR;
}

static int dsf_init(AVFormatContext *s)
{
    DSFMuxContext *dsf = s->priv_data;
    AVCodecParameters *par;

    if (s->nb_streams != 1 ||
        s->streams[0]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
        av_log(s, AV_LOG_ERROR, "DSF files hold exactly one audio stream\n");
        return AVERROR(EINVAL);
    }
    par = s->streams[0]->codecpar;

    if (!dsf_query_codec(par->codec_id, s->strict_std_compliance)) {
        av_log(s, AV_LOG_ERROR, "Only dsd_lsbf_planar and dsd_msbf_planar are supported\n");
        return AVERROR(EINVAL);
    }

    if (par->sample_rate <= 0 || par->sample_rate > INT_MAX / 8) {
        av_log(s, AV_LOG_ERROR, "Invalid sample rate %d\n", par->sample_rate);
        return AVERROR(EINVAL);
    }
    if (par->sample_rate * 8 != 2822400 && par->sample_rate * 8 != 5644800)
        av_log(s, AV_LOG_WARNING, "DSD rate %d Hz is not in the DSF specification, "
               "some players may not support it\n", par->sample_rate * 8);

    dsf->channel_type = dsf_channel_type(&par->ch_layout);
    if (!dsf->channel_type) {
        char name[64];
        av_channel_layout_describe(&par->ch_layout, name, sizeof(name));
        av_log(s, AV_LOG_ERROR, "Channel layout %s is not supported by DSF\n", name);
        return AVERROR(EINVAL);
    }

    if (!(s->pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        av_log(s, AV_LOG_ERROR, "DSF needs seekable output to write its sizes\n");
        return AVERROR(EINVAL);
    }

    return 0;
}

/** Sizes, the sample count and the ID3v2 pointer are left zero for the trailer. */
static int dsf_write_header(AVFormatContext *s)
{
    DSFMuxContext *dsf = s->priv_data;
    AVCodecParameters *par = s->streams[0]->codecpar;
    AVIOContext *pb = s->pb;

    ffio_wfourcc(pb, "DSD ");
    avio_wl64(pb, 28);
    avio_wl64(pb, 0);
    avio_wl64(pb, 0);

    ffio_wfourcc(pb, "fmt ");
    avio_wl64(pb, 52);
    avio_wl32(pb, 1);
    avio_wl32(pb, 0);
    avio_wl32(pb, dsf->channel_type);
    avio_wl32(pb, par->ch_layout.nb_channels);
    avio_wl32(pb, par->sample_rate * 8);
    avio_wl32(pb, par->codec_id == AV_CODEC_ID_DSD_LSBF_PLANAR ? 1 : 8);
    avio_wl64(pb, 0);
    avio_wl32(pb, DSF_BLOCK_SIZE);
    avio_wl32(pb, 0);

    ffio_wfourcc(pb, "data");
    avio_wl64(pb, 0);

    return 0;
}

/**
 * Each packet is one planar block, as the planar DSD encoders and the
 * DSF demuxer produce; only the last one may be short and is zero-padded.
 */
static int dsf_write_packet(AVFormatContext *s, AVPacket *pkt)
{
    DSFMuxContext *dsf = s->priv_data;
    AVIOContext *pb = s->pb;
    int channels = s->streams[0]->codecpar->ch_layout.nb_channels;
    int bytes_per_channel = pkt->size / channels;

    if (!pkt->size)
        return 0;

    if (pkt->size % channels || bytes_per_channel > DSF_BLOCK_SIZE) {
        av_log(s, AV_LOG_ERROR, "Packet of %d bytes is not a DSF block\n", pkt->size);
        return AVERROR(EINVAL);
    }

    if (dsf->padded) {
        av_log(s, AV_LOG_ERROR, "Only the last packet may hold a partial block\n");
        return AVERROR(EINVAL);
    }

    if (bytes_per_channel == DSF_BLOCK_SIZE) {
        avio_write(pb, pkt->data, pkt->size);
    } else {
        for (int ch = 0; ch < channels; ch++) {
            avio_write(pb, pkt->data + ch * bytes_per_channel, bytes_per_channel);
            ffio_fill(pb, 0, DSF_BLOCK_SIZE - bytes_per_channel);
        }
        dsf->padded = 1;
    }

    dsf->bytes_per_channel += bytes_per_channel;
    return 0;
}

static int write_field(AVIOContext *pb, int64_t offset, uint64_t value)
{
    int64_t ret = avio_seek(pb, offset, SEEK_SET);

    if (ret < 0)
        return ret;
    avio_wl64(pb, value);
    return 0;
}

static int dsf_write_trailer(AVFormatContext *s)
{
    DSFMuxContext *dsf = s->priv_data;
    AVIOContext *pb = s->pb;
    int64_t data_end = avio_tell(pb);
    int64_t metadata_pos = 0;
    int64_t file_size, ret;

    if (av_dict_count(s->metadata) || s->nb_chapters) {
        metadata_pos = data_end;
        if ((ret = ff_id3v2_write_simple(s, 4, ID3v2_DEFAULT_MAGIC)) < 0)
            return ret;
    }
    file_size = avio_tell(pb);

    if ((ret = write_field(pb, DSF_TOTAL_SIZE_OFFSET, file_size)) < 0 ||
        (ret = write_field(pb, DSF_METADATA_OFFSET, metadata_pos)) < 0 ||
        (ret = write_field(pb, DSF_SAMPLE_COUNT_OFFSET, dsf->bytes_per_channel * 8)) < 0 ||
        (ret = write_field(pb, DSF_DATA_SIZE_OFFSET, data_end - DSF_DATA_CHUNK_OFFSET)) < 0 ||
        (ret = avio_seek(pb, file_size, SEEK_SET)) < 0)
        return ret;
    return 0;
}

const FFOutputFormat ff_dsf_muxer = {
    .p.name           = "dsf",
    .p.long_name      = NULL_IF_CONFIG_SMALL("DSD Stream File (DSF)"),
    .p.extensions     = "dsf",
    .p.audio_codec    = AV_CODEC_ID_DSD_LSBF_PLANAR,
    .p.video_codec    = AV_CODEC_ID_NONE,
    .p.subtitle_codec = AV_CODEC_ID_NONE,
    .p.flags          = AVFMT_NOTIMESTAMPS,
    .priv_data_size   = sizeof(DSFMuxContext),
    .init             = dsf_init,
    .write_header     = dsf_write_header,
    .write_packet     = dsf_write_packet,
    .write_trailer    = dsf_write_trailer,
    .query_codec      = dsf_query_codec,
};
