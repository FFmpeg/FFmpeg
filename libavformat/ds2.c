/*
 * Digital Speech Standard Pro (DS2) demuxer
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
 * DS2 (DSS Pro) demuxer
 *
 * DS2 is an evolution of the Digital Speech Standard (DSS) format used by
 * Olympus dictation recorders. This demuxer reads QP (Quality Play, 16000 Hz,
 * CELP with a C(64,11) codebook). SP, variable rate SP and LP files carry
 * exactly the DSS payload behind a bigger header, so the DSS demuxer reads
 * those.
 *
 * Block layout and demuxing follow hirparak/dss-codec CODEC_SPECIFICATION.md.
 */

#include "libavutil/channel_layout.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"

#include "avformat.h"
#include "avio_internal.h"
#include "demux.h"
#include "internal.h"
#include "ds2crypto.h"
#include "dss_block.h"
#include "dss_metadata.h"

#define DS2_BLOCK_PAYLOAD_SIZE (DSS_BLOCK_SIZE - DSS_AUDIO_BLOCK_HEADER_SIZE)

#define DS2_QP_FRAME_SIZE 56         /* 448 bits = 56 bytes */
#define DS2_QP_SAMPLES_PER_FRAME 256 /* 64 samples * 4 subframes */
#define DS2_QP_SAMPLE_RATE 16000
#define DS2_QP7_NOISE_FRAME_SIZE 12

#define DS2_FORMATS_DSS (1 << DSS_ACODEC_DSS_SP | 1 << DSS_ACODEC_DSS_SP_VR | \
                         1 << DSS_ACODEC_G723_1 | 1 << DSS_ACODEC_G723_1_ALT)
typedef struct DS2DemuxContext {
    AVClass *class;
    int header_size;      /* in bytes, from dss_ds2_header_size() */
    int format_type;      /* format of the first block that holds frames */
    int formats;
    int accept;
    int mixed;            /* packets lead with the format byte */
    int block_format;
    int frame_format;
    int format_warned;
    int counter;          /* bytes remaining in current block payload */
    int64_t size;         /* of the input, or negative where it does not tell */
    int64_t total_frames; /* total frame count from block headers */
    int64_t frames_read;  /* frames read so far */
    int resync_drop;      /* QP: partial frame orphaned at a re-sync block */
    int frame_size;       /* QP: size of the frame being read */
    int blk_frames;       /* frames still to start in the current block */
    int lost;             /* the input did not go back to the first block */
    AVIOContext *pb;      /* s->pb, or decrypt_pb in an encrypted file */
    AVIOContext *decrypt_pb;
    char *password;
    enum DS2ExtractMode extract;
    AVFormatContext *dss;
    int64_t frames_out;   /* frames returned so far */
    DS2Annotations annotations;
} DS2DemuxContext;

#define OFFSET(x) offsetof(DS2DemuxContext, x)
#define DEC AV_OPT_FLAG_DECODING_PARAM

/* A block without frames keeps its byte 4, so that a block the frame limit
 * empties does not take a format that would let it hold frames. */
static void ds2_block_format(int *format, uint8_t *hdr) {
    if (!dss_block_frames(hdr))
        return;
    if (!dss_format_known(hdr)) {
        if (*format >= 0)
            hdr[4] = *format;
    } else {
        *format = hdr[4];
    }
}

static int ds2_probe_format(const uint8_t *buf, int size, int pos) {
    int copy;

    while (pos + DSS_AUDIO_BLOCK_HEADER_SIZE <= size) {
        copy = dss_header_copy_blocks(buf + pos);
        if (copy) {
            pos += copy * DSS_BLOCK_SIZE;
            continue;
        }
        if (dss_block_frames(buf + pos) && dss_format_known(buf + pos))
            return buf[pos + 4];
        pos += DSS_BLOCK_SIZE;
    }
    return -1;
}

static int ds2_probe(const AVProbeData *p) {
    int format;

    /* bytes 1..3 are the "ds2" tag, or "enc" in an encrypted file, whose block
     * headers are in the clear */
    if (p->buf_size < 4 || (AV_RL32(p->buf) != DS2_ENCRYPTED_MAGIC &&
        (p->buf[1] != 'd' || p->buf[2] != 's' || p->buf[3] != '2')))
        return 0;
    if (!p->buf[0])
        return 0;

    /* SP, variable rate SP and LP files belong to the DSS demuxer. A long
     * header can put the first block past the probe buffer; ask for more. */
    format = ds2_probe_format(p->buf, p->buf_size,
                              dss_ds2_header_size(p->buf, p->buf_size));
    if (format < 0)
        return AVPROBE_SCORE_RETRY;
    if (format == DSS_ACODEC_DSS_SP || format == DSS_ACODEC_DSS_SP_VR ||
        format == DSS_ACODEC_G723_1 || format == DSS_ACODEC_G723_1_ALT)
        return 0;

    return AVPROBE_SCORE_MAX;
}

static int64_t ds2_qp_count_output_frames(const DS2DemuxContext *ctx) {
    int64_t f, n = 0;

    for (f = 0; f < ctx->total_frames; f++) {
        if (ff_dss_ds2_frame_included(&ctx->annotations, ctx->extract, f))
            n++;
    }
    return n;
}

/*
 * Payload offset of the first frame that starts in a block, past the tail of
 * a frame carried over from the previous block. The header gives it in bits
 * from the block start, in byte 1 and the top half of byte 0, or where both
 * are 0, as in Philips's pause blocks, in the bottom half of byte 0 and byte 3.
 */
static int ds2_block_anchor(const uint8_t *hdr) {
    int bits = hdr[1] << 4 | hdr[0] >> 4;

    if (!bits)
        bits = (hdr[0] & 0x0f) << 8 | hdr[3];
    return av_clip((bits >> 3) - DSS_AUDIO_BLOCK_HEADER_SIZE,
                   0, DS2_BLOCK_PAYLOAD_SIZE);
}

static int ds2_block_qp_frames(const DS2DemuxContext *ctx,
                               const uint8_t *hdr) {
    if ((hdr[4] != DSS_ACODEC_QP && hdr[4] != DSS_ACODEC_QP7) ||
        !(ctx->accept & 1 << hdr[4]))
        return 0;
    return dss_block_frames(hdr);
}

/*
 * Frames that start in a block, from its header and the size bytes of it the
 * file holds, as the reader takes them: from the anchor on, up to the stated
 * count and while they start in the block. So a block whose count does not
 * fit stops at the block end. A QP block that states more than 13 holds
 * none. In QP7 the type bit gives each frame's size, so a frame starts only
 * where the block holds its first 16-bit word: not on the last byte of a
 * block that states an odd offset. In a cut file only frames whose first byte
 * is there count; the reader returns the last one zero-filled. *need is set to
 * the bytes the last frame of a whole block takes from the blocks after it.
 */
static int ds2_block_frames_held(const DS2DemuxContext *ctx,
                                 const uint8_t *buf, int size, int *need) {
    int frame_count = ds2_block_qp_frames(ctx, buf), n = 0;
    int off = DSS_AUDIO_BLOCK_HEADER_SIZE + ds2_block_anchor(buf);
    int qp7 = buf[4] == DSS_ACODEC_QP7;

    while (n < frame_count && off < size) {
        if (qp7 && off + 1 >= DSS_BLOCK_SIZE)
            break;
        n++;
        if (qp7 && off + 1 < size && !(buf[off + 1] & 0x80))
            off += DS2_QP7_NOISE_FRAME_SIZE;
        else
            off += DS2_QP_FRAME_SIZE;
    }
    *need = size == DSS_BLOCK_SIZE ? FFMAX(off - DSS_BLOCK_SIZE, 0) : 0;
    return n;
}

/*
 * Whether the reader drops a frame that the block at pos ends need bytes into.
 * It takes the rest from the next block if that block's anchor is where the
 * rest ends, and drops the frame at a re-sync block, whose anchor is elsewhere.
 * A block that states no frames passes up to its anchor's worth on to the
 * block after it. Where the file ends, the reader keeps the frame. An error
 * of the input is returned: it does not tell what the reader will do.
 */
static int ds2_frame_dropped(AVFormatContext *s, int64_t pos, int format,
                             int need) {
    DS2DemuxContext *ctx = s->priv_data;
    AVIOContext *pb = ctx->pb;
    uint8_t hdr[DSS_AUDIO_BLOCK_HEADER_SIZE];
    int copy, ret;

    while (need > 0) {
        pos += DSS_BLOCK_SIZE;
        ret = dss_seek_to(pb, pos);
        if (ret >= 0) {
            ret = avio_read(pb, hdr, sizeof(hdr));
            ret = ret == sizeof(hdr) ? 0 : dss_read_error(pb, ret);
        }
        if (ret < 0)
            return ret == AVERROR_EOF ? 0 : ret;
        if ((copy = dss_header_copy_blocks(hdr))) {
            pos += (copy - 1) * DSS_BLOCK_SIZE;
            continue;
        }
        ds2_block_format(&format, hdr);
        if (ds2_block_qp_frames(ctx, hdr))
            return ds2_block_anchor(hdr) != need;
        need -= ds2_block_anchor(hdr);
    }
    return 0;
}

/* The bytes of the block at pos that the input holds, or a whole block to
 * try where the input does not tell its size. */
static int ds2_block_len(const DS2DemuxContext *ctx, int64_t pos) {
    if (ctx->size < 0)
        return DSS_BLOCK_SIZE;
    return av_clip64(ctx->size - pos, 0, DSS_BLOCK_SIZE);
}

/*
 * Read the header of the block at pos, and the rest of its len bytes where
 * the scan needs them: in QP7, whose frame sizes are in the payload, and in
 * an input that does not tell its size, where only reading tells how much of
 * its last block is there. Returns the bytes of the block that the file
 * holds, AVERROR_EOF where no block starts, or the error of the input.
 */
static int ds2_read_block(AVFormatContext *s, int64_t pos, uint8_t *buf,
                          int len, int *format) {
    DS2DemuxContext *ctx = s->priv_data;
    AVIOContext *pb = ctx->pb;
    int ret;

    if (len < DSS_AUDIO_BLOCK_HEADER_SIZE)
        return AVERROR_EOF;
    if ((ret = dss_seek_to(pb, pos)) < 0)
        return ret;
    ret = avio_read(pb, buf, DSS_AUDIO_BLOCK_HEADER_SIZE);
    if (ret != DSS_AUDIO_BLOCK_HEADER_SIZE)
        return dss_read_error(pb, ret);
    if (dss_header_copy_blocks(buf))
        return len;
    ds2_block_format(format, buf);
    if (buf[4] == DSS_ACODEC_QP7 || ctx->size < 0) {
        int want = len - DSS_AUDIO_BLOCK_HEADER_SIZE;
        int got  = avio_read(pb, buf + DSS_AUDIO_BLOCK_HEADER_SIZE, want);

        if (got != want) {
            ret = dss_read_error(pb, got);
            if (ret != AVERROR_EOF || ctx->size >= 0)
                return ret;
            len = DSS_AUDIO_BLOCK_HEADER_SIZE + FFMAX(got, 0);
        }
    }
    return len;
}

/*
 * Frames the reader returns that start in the block at pos, of which buf holds
 * the size bytes the file has.
 */
static int ds2_block_frames_read(AVFormatContext *s, int64_t pos,
                                 const uint8_t *buf, int size) {
    int need, n = ds2_block_frames_held(s->priv_data, buf, size, &need);
    int ret;

    if (need) {
        ret = ds2_frame_dropped(s, pos, buf[4], need);
        if (ret < 0)
            return ret;
        n -= ret;
    }
    return n;
}

/*
 * Frames in the file, or 0 if the input cannot seek. An input that does not
 * tell its size is read block by block up to its end. An error of the input
 * is returned rather than the frames counted up to it.
 */
static int64_t ds2_count_total_frames(AVFormatContext *s) {
    DS2DemuxContext *ctx = s->priv_data;
    AVIOContext *pb = ctx->pb;
    int64_t size = ctx->size, total = 0, pos;
    uint8_t buf[DSS_BLOCK_SIZE];
    int copy, len, n, format = ctx->format_type;

    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL))
        return 0;
    if (size >= 0 && size < ctx->header_size)
        return AVERROR_INVALIDDATA;

    for (pos = ctx->header_size; size < 0 || pos < size; pos += DSS_BLOCK_SIZE) {
        len = ds2_read_block(s, pos, buf, ds2_block_len(ctx, pos), &format);
        if (len == AVERROR_EOF)
            break;
        if (len < 0)
            return len;
        if ((copy = dss_header_copy_blocks(buf))) {
            pos += (copy - 1) * DSS_BLOCK_SIZE;
            continue;
        }
        n = ds2_block_frames_read(s, pos, buf, len);
        if (n < 0)
            return n;
        if (n > 0 || (buf[4] < 8 && dss_block_frames(buf)))
            ctx->formats |= 1 << buf[4];
        total += n;
    }

    return total;
}

static int ds2_first_format(AVFormatContext *s) {
    DS2DemuxContext *ctx = s->priv_data;
    AVIOContext *pb = ctx->pb;
    uint8_t hdr[DSS_AUDIO_BLOCK_HEADER_SIZE];
    int64_t pos = ctx->header_size, end = INT64_MAX;
    int copy, ret, first = -1;

    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        end = pos + FFMAX(FFMIN(s->probesize, INT_MAX / 2),
                          DSS_FORMAT_SCAN_BLOCKS * DSS_BLOCK_SIZE);
        if (avio_seek(pb, 0, SEEK_SET) < 0)
            return DSS_ACODEC_QP;
        if ((ret = ffio_ensure_seekback(pb, end + 255 * DSS_BLOCK_SIZE +
                                        DSS_AUDIO_BLOCK_HEADER_SIZE)) < 0)
            return ret;
    }

    for (;; pos += DSS_BLOCK_SIZE) {
        ret = dss_seek_to(pb, pos);
        if (ret == AVERROR_EOF)
            break;
        if (ret < 0)
            return ret;
        ret = avio_read(pb, hdr, sizeof(hdr));
        if (ret < 0 && ret != AVERROR_EOF)
            return ret;
        if (ret != sizeof(hdr))
            break;
        /* From a pipe the scan stops at a window. Where the input goes on past
         * it, a block whose format counts may follow, so do not fall back to
         * the first block with frames or to the default format. */
        if (pos >= end)
            return AVERROR_INVALIDDATA;
        copy = dss_header_copy_blocks(hdr);
        if (copy)
            pos += (copy - 1) * DSS_BLOCK_SIZE;
        else if (dss_block_frames(hdr)) {
            if (dss_format_known(hdr))
                return hdr[4];
            if (first < 0)
                first = hdr[4];
        }
    }
    if (pb->error < 0)
        return pb->error;
    return first >= 0 ? first : DSS_ACODEC_QP;
}

/* Skip bytes of the input. Past its end this gives AVERROR_EOF or leaves that
 * to the next read; an error of the input is returned as it is. */
static int ds2_skip(AVIOContext *pb, int len) {
    return dss_seek_to(pb, avio_tell(pb) + len);
}

static int ds2_load_block(AVFormatContext *s, int in_frame_offset) {
    DS2DemuxContext *ctx = s->priv_data;
    AVIOContext *pb = ctx->pb;
    uint8_t hdr[DSS_AUDIO_BLOCK_HEADER_SIZE];
    int ret, frame_count, anchor, aligned, copy;

    if (ctx->total_frames > 0 && ctx->frames_read >= ctx->total_frames)
        return AVERROR_EOF;

    for (;;) {
        ret = avio_read(pb, hdr, sizeof(hdr));
        if (ret != DSS_AUDIO_BLOCK_HEADER_SIZE)
            return dss_read_error(pb, ret);
        if (!(copy = dss_header_copy_blocks(hdr)))
            break;
        ret = ds2_skip(pb, copy * DSS_BLOCK_SIZE - DSS_AUDIO_BLOCK_HEADER_SIZE);
        if (ret < 0)
            return ret;
    }

    ds2_block_format(&ctx->block_format, hdr);
    frame_count = ds2_block_qp_frames(ctx, hdr);
    anchor      = ds2_block_anchor(hdr);
    if (!frame_count && dss_block_frames(hdr) && !ctx->format_warned) {
        av_log(s, AV_LOG_WARNING, "Skipping blocks of format %d in a file of "
               "format %d\n", hdr[4], ctx->format_type);
        ctx->format_warned = 1;
    }

    ctx->blk_frames  = frame_count;

    if (frame_count == 0) {
        ctx->counter = anchor;
    } else {
        /*
         * QP frames re-anchor at every block, at the payload offset that
         * ds2_block_anchor() gives. On gap-free audio the anchor coincides with the
         * straddle carried from the previous block, so a flat concatenation is
         * correct. At a segment boundary the recorder emits a re-sync block whose
         * anchor jumps: the leading bytes are an orphaned straddle tail, the
         * partial frame in flight is stale, and framing must restart at the anchor.
         * A block whose count does not fit stops at the block end. A QP block
         * that states more than 13 holds none.
         */
        aligned = (!in_frame_offset && !anchor) ||
                  (in_frame_offset && in_frame_offset + anchor == ctx->frame_size);
        if (!aligned) {
            ctx->resync_drop = 1;
            if (anchor > 0 && (ret = ds2_skip(pb, anchor)) < 0)
                return ret;
            ctx->counter = DS2_BLOCK_PAYLOAD_SIZE - anchor;
            return 0;
        }

        ctx->counter = DS2_BLOCK_PAYLOAD_SIZE;
    }

    return 0;
}

/*
 * Skip the rest of the current block and load the next one. A pause block
 * holds padding after its last frame. The file header is a whole number of
 * blocks, so blocks are aligned to their size in the file.
 */
static int ds2_next_block(AVFormatContext *s, int in_frame_offset) {
    DS2DemuxContext *ctx = s->priv_data;
    int64_t in_block = avio_tell(ctx->pb) % DSS_BLOCK_SIZE;
    int ret;

    ctx->counter = 0;
    ctx->resync_drop = 0;
    if (in_block > 0 &&
        (ret = ds2_skip(ctx->pb, DSS_BLOCK_SIZE - in_block)) < 0)
        return ret;

    return ds2_load_block(s, in_frame_offset);
}

/*
 * Move to where the next frame starts: in a block that has one left to start
 * and holds its first byte, and in QP7 its first 16-bit word, whose type bit
 * gives the frame size. A recorder starts QP7 frames on whole words, so only
 * a block that states an odd offset can end one byte into a frame.
 */
static int ds2_frame_start(AVFormatContext *s) {
    DS2DemuxContext *ctx = s->priv_data;
    int ret;

    while (ctx->blk_frames <= 0 ||
           ctx->counter < 1 + (ctx->block_format == DSS_ACODEC_QP7)) {
        ret = ds2_next_block(s, 0);
        if (ret < 0)
            return ret;
    }
    return 0;
}

/* Start over from the first block. The first read loads it: a file cut out
 * of a longer recording can start with the tail of a frame, before the
 * block's anchor. Where the input does not go back there, the reader is
 * lost: nothing tells where the input is, so the next read or seek starts
 * with this again, and no frame is read from anywhere else. */
static int ds2_rewind(AVFormatContext *s) {
    DS2DemuxContext *ctx = s->priv_data;
    int ret;

    ctx->frames_read  = 0;
    ctx->frames_out   = 0;
    ctx->counter      = 0;
    ctx->blk_frames   = 0;
    ctx->block_format = ctx->format_type;
    ret = dss_seek_to(ctx->pb, ctx->header_size);
    ctx->lost = ret < 0;
    return ret;
}

static int ds2_open_dss(AVFormatContext *s) {
    extern const FFInputFormat ff_dss_demuxer;
    DS2DemuxContext *ctx = s->priv_data;
    AVStream *st = s->streams[0], *in;
    AVDictionary *opts = NULL;
    int64_t ret64;
    int ret;

    ff_ds2_decrypt_close(&ctx->decrypt_pb);
    ctx->pb = s->pb;
    if ((ret64 = avio_seek(s->pb, 0, SEEK_SET)) < 0)
        return (int)ret64;

    if (!(ctx->dss = avformat_alloc_context()))
        return AVERROR(ENOMEM);
    if ((ret = ff_copy_whiteblacklists(ctx->dss, s)) < 0) {
        avformat_free_context(ctx->dss);
        ctx->dss = NULL;
        return ret;
    }
    ctx->dss->pb = s->pb;
    ctx->dss->probesize = s->probesize;
    ctx->dss->interrupt_callback = s->interrupt_callback;
    ctx->dss->io_open = NULL;

    ret = av_dict_set_int(&opts, "extract", ctx->extract, 0);
    if (ret >= 0 && ctx->password)
        ret = av_dict_set(&opts, "password", ctx->password, 0);
    if (ret >= 0)
        ret = avformat_open_input(&ctx->dss, "", &ff_dss_demuxer.p, &opts);
    av_dict_free(&opts);
    if (ret < 0)
        return ret;
    if (ctx->dss->nb_streams != 1)
        return AVERROR_BUG;

    in = ctx->dss->streams[0];
    if ((ret = avcodec_parameters_copy(st->codecpar, in->codecpar)) < 0)
        return ret;
    avpriv_set_pts_info(st, 64, in->time_base.num, in->time_base.den);
    st->start_time = in->start_time;
    st->duration   = in->duration;
    st->nb_frames  = in->nb_frames;
    s->duration    = ctx->dss->duration;
    s->bit_rate    = ctx->dss->bit_rate;
    return av_dict_copy(&s->metadata, ctx->dss->metadata,
                        AV_DICT_DONT_OVERWRITE);
}

static int ds2_read_header(AVFormatContext *s) {
    DS2DemuxContext *ctx = s->priv_data;
    AVIOContext *pb = s->pb;
    AVStream *st;
    uint8_t file_magic[DSS_BLOCK_SIZE + 4];
    int ret, samples_per_frame;
    int64_t ret64, out_frames;

    if ((ret64 = avio_seek(pb, 0, SEEK_SET)) < 0)
        return (int)ret64;
    ret = avio_read(pb, file_magic, sizeof(file_magic));
    if (ret < 4)
        return ret < 0 ? ret : AVERROR_EOF;
    if (!file_magic[0] || (memcmp(file_magic + 1, "ds2", 3) &&
                            AV_RL32(file_magic) != DS2_ENCRYPTED_MAGIC))
        return AVERROR_INVALIDDATA;
    ctx->header_size = dss_ds2_header_size(file_magic, ret);

    if (!(pb->seekable & AVIO_SEEKABLE_NORMAL)) {
        if (!avformat_new_stream(s, NULL))
            return AVERROR(ENOMEM);
        return ds2_open_dss(s);
    }

    ctx->pb = s->pb;
    if (AV_RL32(file_magic) == DS2_ENCRYPTED_MAGIC) {
        ret = ff_ds2_decrypt_open(s, ctx->password, ctx->header_size,
                                  &ctx->decrypt_pb);
        if (ret < 0)
            return ret;
        ctx->pb = ctx->decrypt_pb;
    }
    pb = ctx->pb;

    st = avformat_new_stream(s, NULL);
    if (!st)
        return AVERROR(ENOMEM);

    ret = ff_dss_read_ds2_metadata(s, ctx->header_size);
    if (ret < 0)
        av_log(s, AV_LOG_WARNING, "Failed to read DS2 metadata\n");

    ret = ds2_first_format(s);
    if (ret < 0)
        return ret;
    ctx->format_type = ret;

    ctx->accept = 1 << DSS_ACODEC_QP | 1 << DSS_ACODEC_QP7;
    ctx->block_format = ctx->format_type;
    ctx->size = avio_size(pb);
    ret64 = ds2_count_total_frames(s);
    if (ret64 < 0)
        return (int)ret64;
    ctx->total_frames = ret64;

    if (ctx->formats & DS2_FORMATS_DSS)
        return ds2_open_dss(s);

    ctx->mixed = ctx->formats == (1 << DSS_ACODEC_QP | 1 << DSS_ACODEC_QP7);
    if (!ctx->mixed && ctx->format_type >= 0 && ctx->format_type < 8)
        ctx->accept = 1 << ctx->format_type;

    st->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
    st->codecpar->codec_id = ctx->mixed ? AV_CODEC_ID_DSS_MIXED : AV_CODEC_ID_DS2;
    st->codecpar->codec_tag = ctx->mixed ? 0 : ctx->format_type;
    st->codecpar->ch_layout = (AVChannelLayout)AV_CHANNEL_LAYOUT_MONO;

    if (ctx->format_type == DSS_ACODEC_DSS_SP ||
        ctx->format_type == DSS_ACODEC_DSS_SP_VR ||
        ctx->format_type == DSS_ACODEC_G723_1 ||
        ctx->format_type == DSS_ACODEC_G723_1_ALT) {
        av_log(s, AV_LOG_ERROR, "DS2 SP and LP files are read by the dss demuxer\n");
        return AVERROR_INVALIDDATA;
    } else if (ctx->format_type == DSS_ACODEC_QP ||
               ctx->format_type == DSS_ACODEC_QP7) {
        st->codecpar->sample_rate = DS2_QP_SAMPLE_RATE;
        samples_per_frame = DS2_QP_SAMPLES_PER_FRAME;

        ret = ff_dss_read_ds2_annotations(s, ctx->header_size,
                                          DS2_QP_SAMPLES_PER_FRAME * 1000 /
                                          DS2_QP_SAMPLE_RATE, &ctx->annotations);
        if (ret < 0)
            return ret;
        if (ctx->extract == DS2_EXTRACT_ANNOTATIONS && !ctx->annotations.nb)
            av_log(s, AV_LOG_WARNING, "No annotations to extract\n");
    } else {
        avpriv_request_sample(s, "DS2 format type %d", ctx->format_type);
        return AVERROR_PATCHWELCOME;
    }

    out_frames = ctx->extract == DS2_EXTRACT_ALL ? ctx->total_frames
                                                 : ds2_qp_count_output_frames(ctx);

    avpriv_set_pts_info(st, 64, 1, st->codecpar->sample_rate);
    st->start_time = 0;
    if (out_frames > 0) {
        int64_t nb_samples = (int64_t)out_frames * samples_per_frame;
        int64_t total_duration = av_rescale(ctx->total_frames * samples_per_frame,
                                            AV_TIME_BASE, st->codecpar->sample_rate);
        int frame_bytes = DS2_QP_FRAME_SIZE;
        int64_t file_size = ctx->size;

        st->duration = nb_samples;
        s->duration  = av_rescale_q(nb_samples, (AVRational){1, st->codecpar->sample_rate},
                                    AV_TIME_BASE_Q);

        if (file_size > ctx->header_size && total_duration > 0)
            s->bit_rate = (file_size - ctx->header_size) * 8LL * AV_TIME_BASE / total_duration;
        else
            s->bit_rate = 8LL * frame_bytes * st->codecpar->sample_rate / samples_per_frame;

        st->codecpar->bit_rate = s->bit_rate;
    }

    return ds2_rewind(s);
}

static int ds2_qp_read_frame(AVFormatContext *s, AVPacket *pkt) {
    DS2DemuxContext *ctx = s->priv_data;
    int ret, offset = 0;

    if (ctx->total_frames > 0 && ctx->frames_read >= ctx->total_frames)
        return AVERROR_EOF;

    if ((ret = ds2_frame_start(s)) < 0)
        return ret;

    ret = av_new_packet(pkt, DS2_QP_FRAME_SIZE);
    if (ret < 0)
        return ret;

    pkt->duration = DS2_QP_SAMPLES_PER_FRAME;
    pkt->pts = ctx->frames_read * DS2_QP_SAMPLES_PER_FRAME;
    pkt->stream_index = 0;

    /*
     * Frames are 56 bytes, or 12 for a QP7 noise frame, in a continuous
     * bitstream across blocks. Frames can span block boundaries, so we read
     * in pieces if needed.
     */
    ctx->frame_size = DS2_QP_FRAME_SIZE;
    while (offset < ctx->frame_size) {
        int to_read = FFMIN(ctx->frame_size - offset, ctx->counter);
        if (to_read <= 0) {
            ret = ds2_next_block(s, offset);
            if (ret == AVERROR_EOF && offset > 0 && !ctx->resync_drop)
                goto truncated;
            if (ret < 0)
                return ret;
            if (ctx->resync_drop) {
                offset = 0;
                ctx->frame_size = DS2_QP_FRAME_SIZE;
                if ((ret = ds2_frame_start(s)) < 0)
                    return ret;
            }
            to_read = FFMIN(ctx->frame_size - offset, ctx->counter);
            if (to_read <= 0)
                continue;
        }

        if (!offset)
            ctx->frame_format = ctx->block_format;
        /* QP7: the type bit in the first 16-bit word gives the frame size */
        if (ctx->frame_format == DSS_ACODEC_QP7 && !offset)
            to_read = FFMIN(to_read, 2);

        if (!offset)
            pkt->pos = avio_tell(ctx->pb);
        ret = avio_read(ctx->pb, pkt->data + offset, to_read);
        if (ret < to_read) {
            int err = dss_read_error(ctx->pb, ret);

            if (err != AVERROR_EOF)
                return err;
            if (ret > 0)
                offset += ret;
            if (!offset)
                return AVERROR_EOF;
            goto truncated;
        }

        if (!offset) {
            ctx->blk_frames--;
            if (ctx->frame_format == DSS_ACODEC_QP7 && !(pkt->data[1] & 0x80))
                ctx->frame_size = DS2_QP7_NOISE_FRAME_SIZE;
        }
        offset += to_read;
        ctx->counter -= to_read;
    }

    if (ctx->frame_size != DS2_QP_FRAME_SIZE)
        av_shrink_packet(pkt, ctx->frame_size);

    ctx->frames_read++;
    return 0;

truncated:
    /* The file ends inside a frame its block still counts. Return that
     * frame, with the missing bytes zeroed. */
    memset(pkt->data + offset, 0, ctx->frame_size - offset);
    if (ctx->frame_size != DS2_QP_FRAME_SIZE)
        av_shrink_packet(pkt, ctx->frame_size);
    ctx->counter = 0;
    ctx->frames_read++;
    return 0;
}

static int ds2_qp_read_packet(AVFormatContext *s, AVPacket *pkt) {
    DS2DemuxContext *ctx = s->priv_data;
    int ret, skipped = 0;

    if (ctx->dss)
        return av_read_frame(ctx->dss, pkt);

    if (ctx->lost && (ret = ds2_rewind(s)) < 0)
        return ret;

    for (;;) {
        ret = ds2_qp_read_frame(s, pkt);
        if (ret < 0)
            return ret;

        if (ff_dss_ds2_frame_included(&ctx->annotations, ctx->extract,
                                      ctx->frames_read - 1)) {
            pkt->pts = ctx->frames_out++ * DS2_QP_SAMPLES_PER_FRAME;
            if (skipped)
                pkt->flags |= AV_PKT_FLAG_DECODER_RESET;
            if (ctx->mixed) {
                if ((ret = av_grow_packet(pkt, 1)) < 0)
                    return ret;
                memmove(pkt->data + 1, pkt->data, pkt->size - 1);
                pkt->data[0] = ctx->frame_format == DSS_ACODEC_QP7 ? DSS_ACODEC_QP7
                                                                   : DSS_ACODEC_QP;
            }
            return 0;
        }

        av_packet_unref(pkt);
        skipped = 1;
    }
}

static int ds2_read_seek(AVFormatContext *s, int stream_index,
                         int64_t timestamp, int flags) {
    DS2DemuxContext *ctx = s->priv_data;
    int64_t ret, seekto, target = timestamp / DS2_QP_SAMPLES_PER_FRAME, frames = 0;
    int64_t last = -1, last_frames = 0;
    uint8_t buf[DSS_BLOCK_SIZE];
    int copy, frame_count, len, format = ctx->format_type, last_format = -1;

    if (ctx->dss)
        return av_seek_frame(ctx->dss, 0, timestamp, flags);

    if (target < 0)
        target = 0;

    /* With extract, timestamps count the frames returned: find the frame of
     * the file that the target is, or past the end the last one returned. */
    if (ctx->extract != DS2_EXTRACT_ALL) {
        int64_t out = target, f;

        for (f = target = 0; f < ctx->total_frames; f++) {
            if (!ff_dss_ds2_frame_included(&ctx->annotations, ctx->extract, f))
                continue;
            target = f;
            if (!out--)
                break;
        }
    }

    /* Find the block in which the target frame starts, or past the end the
     * last block that holds frames. Only the end of the input ends the scan:
     * an error of the input does not tell where the target is. */
    for (seekto = ctx->header_size; ; seekto += DSS_BLOCK_SIZE) {
        len = ds2_read_block(s, seekto, buf, ds2_block_len(ctx, seekto),
                             &format);
        if (len == AVERROR_EOF && last >= 0) {
            seekto = last;
            frames = last_frames;
            format = last_format;
            break;
        }
        if (len < 0) {
            ret = len;
            goto fail;
        }
        if ((copy = dss_header_copy_blocks(buf))) {
            seekto += (copy - 1) * DSS_BLOCK_SIZE;
            continue;
        }
        frame_count = ds2_block_frames_read(s, seekto, buf, len);
        if (frame_count < 0) {
            ret = frame_count;
            goto fail;
        }
        if (frames + frame_count > target)
            break;
        if (frame_count) {
            last        = seekto;
            last_frames = frames;
            last_format = format;
        }
        frames += frame_count;
    }

    /* The next read loads this block and starts at its anchor, skipping the
     * tail of a frame that began in the previous block. */
    ret = dss_seek_to(ctx->pb, seekto);
    if (ret < 0)
        goto fail;
    ctx->frames_read = frames;
    ctx->frames_out  = 0;
    for (frames = 0; frames < ctx->frames_read; frames++)
        ctx->frames_out += ff_dss_ds2_frame_included(&ctx->annotations,
                                                     ctx->extract, frames);
    ctx->counter     = 0;
    ctx->blk_frames  = 0;
    ctx->block_format = format;
    ctx->lost        = 0;

    return 0;

fail:
    /* The scan moved the input: leave the reader at the first block, where
     * it and the input agree, rather than part way through a frame. If the
     * input does not go back there either, the next read tries again. */
    ds2_rewind(s);
    return ret;
}

static int ds2_read_close(AVFormatContext *s) {
    DS2DemuxContext *ctx = s->priv_data;

    ff_ds2_decrypt_close(&ctx->decrypt_pb);
    avformat_close_input(&ctx->dss);
    return 0;
}

static const AVOption ds2_options[] = {
    { "password", "Decryption password for encrypted DS2 (max 16 bytes)",
      OFFSET(password), AV_OPT_TYPE_STRING, { .str = NULL }, 0, 0, DEC },
    { "extract", "select DS2 recording content to demux",
      OFFSET(extract), AV_OPT_TYPE_INT,
      { .i64 = DS2_EXTRACT_ALL }, DS2_EXTRACT_ALL, DS2_EXTRACT_ANNOTATIONS,
      DEC, .unit = "extract" },
    { "all", "full recording in original order", 0, AV_OPT_TYPE_CONST,
      { .i64 = DS2_EXTRACT_ALL }, 0, 0, DEC, .unit = "extract" },
    { "main", "main dictation only (skip annotations)", 0, AV_OPT_TYPE_CONST,
      { .i64 = DS2_EXTRACT_MAIN }, 0, 0, DEC, .unit = "extract" },
    { "annotations", "annotation segments only", 0, AV_OPT_TYPE_CONST,
      { .i64 = DS2_EXTRACT_ANNOTATIONS }, 0, 0, DEC, .unit = "extract" },
    { NULL },
};

static const AVClass ds2_demuxer_class = {
    .class_name = "ds2 demuxer",
    .item_name  = av_default_item_name,
    .option     = ds2_options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFInputFormat ff_ds2_demuxer = {
    .p.name = "ds2",
    .p.long_name = NULL_IF_CONFIG_SMALL("Digital Speech Standard Pro (DS2)"),
    .p.extensions = "ds2",
    .p.flags = AVFMT_NO_BYTE_SEEK | AVFMT_NOGENSEARCH,
    .p.priv_class = &ds2_demuxer_class,
    .priv_data_size = sizeof(DS2DemuxContext),
    .flags_internal = FF_INFMT_FLAG_INIT_CLEANUP,
    .read_probe = ds2_probe,
    .read_header = ds2_read_header,
    .read_packet = ds2_qp_read_packet,
    .read_seek = ds2_read_seek,
    .read_close = ds2_read_close,
};
