/*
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
 * Decode one packet carrying AV_PKT_DATA_SKIP_SAMPLES and print how many
 * samples are output, for skips at the start and padding at the end of the
 * frame, alone, together and overlapping, and for a skip that is still pending
 * when the decoder is flushed.
 * With a file, decode it with a skip on its first packet and an end discard
 * on each packet or just the first. Also check that a side-data-only packet
 * does not drain the decoder and that flushing clears the overlap.
 */

#include <stdio.h>
#include <string.h>

#include "config.h"

#include "libavcodec/avcodec.h"
#if CONFIG_AVFORMAT
#include "libavformat/avformat.h"
#endif
#include "libavutil/adler32.h"
#include "libavutil/channel_layout.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/macros.h"

#if CONFIG_AVFORMAT
static int add_trim(AVPacket *pkt, int skip, int discard)
{
    uint8_t *side = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);

    if (!side)
        return AVERROR(ENOMEM);
    AV_WL32(side,     skip);
    AV_WL32(side + 4, discard);
    side[8] = !!skip;
    side[9] = 0;
    return 0;
}

static int decode(AVCodecContext *ctx, AVPacket *pkt, AVFrame *frame,
                  int64_t *trim)
{
    int nb_samples = 0, ret;

    if ((ret = avcodec_send_packet(ctx, pkt)) < 0)
        return ret;
    while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
        const AVFrameSideData *sd =
            av_frame_get_side_data(frame, AV_FRAME_DATA_SKIP_SAMPLES);
        uint32_t skip = 0;

        if (ctx->codec_id == AV_CODEC_ID_WMAV2 && !(frame->flags & AV_FRAME_FLAG_KEY))
            return AVERROR_INVALIDDATA;
        if (sd && sd->size >= 10) {
            uint32_t discard = AV_RL32(sd->data + 4);
            skip = AV_RL32(sd->data);

            /* Only WMAv2's initial decoder delay has no packet reason. */
            if (skip && sd->data[8] != 1 &&
                (ctx->codec_id != AV_CODEC_ID_WMAV2 || ctx->frame_num > 1))
                return AVERROR_INVALIDDATA;
            *trim += skip + discard;
        }
        /* A batched recovery must leave the held frame untouched. */
        if (ctx->codec_id == AV_CODEC_ID_WMAV2 && pkt && pkt->size > ctx->block_align)
            printf(" %d skip %"PRIu32, frame->nb_samples, skip);
        nb_samples += frame->nb_samples;
        av_frame_unref(frame);
    }
    return ret == (pkt ? AVERROR(EAGAIN) : AVERROR_EOF) ? nb_samples : ret;
}

enum Test {
    TRIM_ALL, TRIM_FIRST, TRIM_METADATA, EMPTY_PACKET, DISCARD_PACKET, DISCARD_RESUMED, TRIM_RECOVERY,
    TRIM_OVERLAP, TRIM_CODED, FAILED_PACKET, DISCARD_DRAIN, DISCARD_SECOND, SKIP_LOST,
    RECOVERY_PTS, RETRY_PACKET, TRIM_BATCH, SKIP_DRAIN, SKIP_NEXT, SKIP_BATCH,
    DAMAGED_PACKET,
};

static int get_buffer(AVCodecContext *ctx, AVFrame *frame, int flags)
{
    if (ctx->opaque)
        return AVERROR(ENOMEM);
    return avcodec_default_get_buffer2(ctx, frame, flags);
}

static int decode_file(const char *url, enum Test test, int manual)
{
    const int failure = test == FAILED_PACKET ? AVERROR(ENOMEM) :
                        test == DAMAGED_PACKET ? AVERROR_INVALIDDATA : 0;
    const int batched = test == TRIM_BATCH || test == SKIP_BATCH;
    const int metadata_only = test == TRIM_METADATA;
    const int first_only = test == TRIM_FIRST || metadata_only;
    const int skip = 100, discard = metadata_only ? 0 : first_only ? 256 : 1;
    AVFormatContext *fmt = NULL;
    AVCodecContext *ctx = NULL;
    AVPacket *pkt = av_packet_alloc();
    AVPacket *batch = batched ? av_packet_alloc() : NULL;
    AVFrame *frame = av_frame_alloc();
    const AVCodec *codec;
    int64_t trim = 0;
    int packets = 0, ret, st;

    if (!pkt || !frame || (batched && !batch)) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    if ((ret = avformat_open_input(&fmt, url, NULL, NULL)) < 0 ||
        (ret = avformat_find_stream_info(fmt, NULL)) < 0 ||
        (ret = st = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0)) < 0)
        goto end;
    if (!(ctx = avcodec_alloc_context3(codec))) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    if ((ret = avcodec_parameters_to_context(ctx, fmt->streams[st]->codecpar)) < 0)
        goto end;
    ctx->pkt_timebase = fmt->streams[st]->time_base;
    if (test == FAILED_PACKET || test == RECOVERY_PTS || test == RETRY_PACKET)
        ctx->get_buffer2 = get_buffer;
    if (manual)
        ctx->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;
    if ((ret = avcodec_open2(ctx, codec, NULL)) < 0)
        goto end;

    if (test == RECOVERY_PTS) {
        /* Seek to packet 2, then fail an allocation after its first output.
         * Packet 3 is still in sequence and must include the overlap. */
        for (int i = 1; i <= 3; i++) {
            if (i == 2)
                avcodec_flush_buffers(ctx);
            if ((ret = av_read_frame(fmt, pkt)) < 0 ||
                (ret = avcodec_send_packet(ctx, pkt)) < 0)
                goto end;
            av_packet_unref(pkt);
            while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
                if (i == 3) {
                    printf("resumed pts %"PRId64"\n", frame->pts);
                    goto end;
                }
                if (i == 2) {
                    printf("seek pts %"PRId64" ", frame->pts);
                    ctx->opaque = ctx;
                }
                av_frame_unref(frame);
            }
            ctx->opaque = NULL;
            if (ret != (i == 2 ? AVERROR(ENOMEM) : AVERROR(EAGAIN)))
                goto end;
        }
        ret = AVERROR_INVALIDDATA;
        goto end;
    }

    if (test == EMPTY_PACKET) {
        if ((ret = av_read_frame(fmt, pkt)) < 0 ||
            (ret = decode(ctx, pkt, frame, &trim)) < 0)
            goto end;
        printf("first %d", ret);
        av_packet_unref(pkt);
        if ((ret = add_trim(pkt, 0, 0)) < 0)
            goto end;
        if ((ret = decode(ctx, pkt, frame, &trim)) < 0)
            goto end;
        printf(" empty %d", ret);
        avcodec_flush_buffers(ctx);
        if ((ret = decode(ctx, NULL, frame, &trim)) < 0)
            goto end;
        printf(" after flush %d", ret);
        ret = 0;
        goto end;
    }

    if (test == TRIM_OVERLAP || test == TRIM_CODED || test == SKIP_DRAIN ||
        test == SKIP_NEXT || test == SKIP_BATCH) {
        /* The mono packets leave a coded frame plus overlap or just overlap.
         * In the stereo cases the resumed packet outputs only the held tail.
         * Its own skip belongs to the drain or the next coded packet. */
        const int drop = test == SKIP_DRAIN ? 27 :
                         test == SKIP_NEXT || test == SKIP_BATCH ? 2 : 0;
        const int last = drop ? drop + 1 : test == TRIM_CODED ? 1 : 17;
        const int padding = test == TRIM_CODED ? 192 : test == TRIM_OVERLAP ? 64 : 0;

        for (int i = 1; i <= last; i++) {
            if ((ret = av_read_frame(fmt, pkt)) < 0)
                goto end;
            if (i == last && test == SKIP_BATCH) {
                /* Submit the same two recovery blocks in one packet. */
                if ((ret = av_read_frame(fmt, batch)) < 0 ||
                    (ret = av_grow_packet(pkt, batch->size)) < 0)
                    goto end;
                memcpy(pkt->data + pkt->size - batch->size, batch->data, batch->size);
                printf(" batched%s", manual ? " manual" : "");
            }
            if (i == last && (ret = add_trim(pkt, drop ? skip : 0, padding)) < 0)
                goto end;
            if (i != drop)
                ret = decode(ctx, pkt, frame, &trim);
            av_packet_unref(pkt);
            if (ret < 0)
                goto end;
        }
        if (test != SKIP_BATCH) {
            if (drop)
                printf("%sheld %d", manual ? " manual " : "", ret);
            else
                printf(" %s %d", test == TRIM_CODED ? "coded" : "overlap", ret);
            trim = 0;
            if (test == SKIP_NEXT && (ret = av_read_frame(fmt, pkt)) < 0)
                goto end;
            if ((ret = decode(ctx, test == SKIP_NEXT ? pkt : NULL, frame, &trim)) < 0)
                goto end;
            printf("+%d", ret);
            if (manual)
                printf(" skip %"PRId64, trim);
        }
        if (manual && test != SKIP_NEXT)
            printf("\n");
        goto end;
    }

    if (test == DISCARD_PACKET || test == DISCARD_RESUMED || test == TRIM_RECOVERY || failure) {
        const int check_tail = test == TRIM_RECOVERY && !manual;

        /* Drop packet 6. Packet 5 owns the first 128 recovered samples. */
        for (int i = 1; i <= (check_tail ? 18 : 7); i++) {
            if ((ret = av_read_frame(fmt, pkt)) < 0)
                goto end;
            if (test == TRIM_RECOVERY && (i == 5 || i == 7 || i == 18)) {
                if ((ret = add_trim(pkt, i == 7 ? skip : 0, i == 7 ? 0 : 64)) < 0)
                    goto end;
                trim = 0;
            } else if (i == (test == DISCARD_PACKET ? 5 : 7))
                pkt->flags |= AV_PKT_FLAG_DISCARD;
            if (i == 7 && test == FAILED_PACKET)
                ctx->opaque = pkt;
            if (i == 7 && test == DAMAGED_PACKET && pkt->size > 3) {
                /* Keep the superframe header and fail in block decoding. */
                if ((ret = av_packet_make_writable(pkt)) < 0)
                    goto end;
                memset(pkt->data + 3, 0xff, pkt->size - 3);
            }
            if (i != 6)
                ret = decode(ctx, pkt, frame, &trim);
            av_packet_unref(pkt);
            if (ret < 0)
                break;
            if (test == TRIM_RECOVERY && manual && i == 5) {
                /* Replace packet 5's end discard and skip the next 256 samples. */
                if ((ret = add_trim(pkt, 256, 32)) < 0 ||
                    (ret = decode(ctx, pkt, frame, &trim)) < 0)
                    goto end;
                av_packet_unref(pkt);
            }
            if (check_tail && i == 7)
                printf(" trimmed %d", ret);
        }
        if (failure) {
            if (ret != failure) {
                ret = AVERROR_INVALIDDATA;
                goto end;
            }
            ctx->opaque = NULL;
            ret = decode(ctx, NULL, frame, &trim);
        }
        if (ret < 0)
            goto end;
        if (manual)
            printf(" manual %d trim %"PRId64, ret, trim);
        else if (check_tail) {
            /* All 64 discarded samples must come from the drain. */
            printf(" tail %d", ret);
            if ((ret = decode(ctx, NULL, frame, &trim)) < 0)
                goto end;
            printf("+%d", ret);
        } else
            printf(test == DAMAGED_PACKET ? " damaged drain %d\n" :
                   test == FAILED_PACKET ? " drain %d" :
                   test == DISCARD_RESUMED ? " flagged resumed %d" : " recovery %d", ret);
        goto end;
    }

    if (batch)
        printf("batched skip %d%s:", skip, manual ? " manual" : "");
    else if (test == RETRY_PACKET)
        printf("retry packet:");
    else if (test == DISCARD_SECOND)
        printf("flagged second packet skip %d%s:", skip, manual ? " manual" : "");
    else if (test == SKIP_LOST)
        printf("lost and continuation skip %d%s:", skip, manual ? " manual" : "");
    else if (test == DISCARD_DRAIN)
        printf("flagged packet:");
    else
        printf("skip %d discard %d%s%s:", skip, discard,
               metadata_only ? " metadata" : first_only ? " first" : "",
               manual ? " manual" : "");
    while ((ret = av_read_frame(fmt, pkt)) >= 0) {
        if (pkt->stream_index != st) {
            av_packet_unref(pkt);
            continue;
        }
        if (batch) {
            if ((ret = av_grow_packet(batch, pkt->size)) < 0)
                goto end;
            memcpy(batch->data + batch->size - pkt->size, pkt->data, pkt->size);
            av_packet_unref(pkt);
            continue;
        }
        packets++;
        if (test == SKIP_LOST) {
            /* Losing packet 2 invalidates packet 1. Packet 5 only completes
             * packet 4. Neither skip belongs to the recovered frames. */
            if (packets == 2) {
                av_packet_unref(pkt);
                continue;
            }
            if ((packets == 1 || packets == 5) && (ret = add_trim(pkt, skip, 0)) < 0)
                goto end;
        } else if (test == DISCARD_DRAIN || test == DISCARD_SECOND) {
            if (test == DISCARD_DRAIN || packets == 2)
                pkt->flags |= AV_PKT_FLAG_DISCARD;
            if (test == DISCARD_SECOND && packets == 2 && (ret = add_trim(pkt, skip, 0)) < 0)
                goto end;
        } else if (!metadata_only && (packets == 1 || !first_only) &&
                   (ret = add_trim(pkt, packets == 1 ? skip : 0, discard)) < 0)
            goto end;
        if (test == RETRY_PACKET && packets == 2) {
            /* Packet 2 completes a frame buffered from packet 1. */
            ctx->opaque = pkt;
            ret = avcodec_send_packet(ctx, pkt);
            ctx->opaque = NULL;
            if (ret != AVERROR(ENOMEM)) {
                ret = AVERROR_INVALIDDATA;
                goto end;
            }
        }
        ret = decode(ctx, pkt, frame, &trim);
        av_packet_unref(pkt);
        if (ret < 0)
            goto end;
        printf(" %d", ret);
        /* Packet 2's frames are returned while processing packet 3. */
        if (test == DISCARD_SECOND && manual && trim != (packets >= 3 ? skip : 0)) {
            ret = AVERROR_INVALIDDATA;
            goto end;
        }
        if (metadata_only && packets == 1) {
            if ((ret = add_trim(pkt, skip, 0)) < 0)
                goto end;
            ret = decode(ctx, pkt, frame, &trim);
            av_packet_unref(pkt);
            if (ret < 0)
                goto end;
            if (ret) {
                ret = AVERROR_INVALIDDATA;
                goto end;
            }
        }
        if (test == DISCARD_DRAIN)
            break;
    }
    if (ret < 0 && ret != AVERROR_EOF)
        goto end;
    if (batch) {
        if ((ret = add_trim(batch, skip, 0)) < 0 ||
            (ret = decode(ctx, batch, frame, &trim)) < 0)
            goto end;
        printf(" %d", ret);
    }

    if (test == TRIM_ALL) {
        static const char title[] = "title\0test";
        uint8_t *sd = av_packet_new_side_data(pkt, AV_PKT_DATA_STRINGS_METADATA, sizeof(title));

        if (!sd) {
            ret = AVERROR(ENOMEM);
            goto end;
        }
        memcpy(sd, title, sizeof(title));
        ret = decode(ctx, pkt, frame, &trim);
        av_packet_unref(pkt);
        if (ret < 0)
            goto end;
    }

    if ((ret = decode(ctx, NULL, frame, &trim)) < 0)
        goto end;
    printf(" drain %d", ret);
    if (manual)
        printf(", trim %"PRId64, trim);
    printf("\n");
    ret = 0;

end:
    av_packet_free(&batch);
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    avformat_close_input(&fmt);
    return ret;
}

static int test_wma(const char *mode, const char *url)
{
    if (!strcmp(mode, "recovery-pts"))
        return decode_file(url, RECOVERY_PTS, 0) < 0;
    if (!strcmp(mode, "skip-drain"))
        return decode_file(url, SKIP_DRAIN, 0) < 0 ||
               decode_file(url, SKIP_DRAIN, 1) < 0;
    if (!strcmp(mode, "skip-next"))
        return decode_file(url, SKIP_NEXT, 0) < 0 ||
               decode_file(url, SKIP_NEXT, 1) < 0 ||
               decode_file(url, SKIP_BATCH, 0) < 0 ||
               decode_file(url, SKIP_BATCH, 1) < 0;
    if (!strcmp(mode, "empty"))
        return decode_file(url, EMPTY_PACKET, 1) < 0 ||
               decode_file(url, DISCARD_PACKET, 0) < 0 ||
               decode_file(url, DISCARD_RESUMED, 0) < 0 ||
               decode_file(url, TRIM_RECOVERY, 0) < 0 ||
               decode_file(url, TRIM_RECOVERY, 1) < 0 ||
               decode_file(url, TRIM_CODED, 0) < 0 ||
               decode_file(url, TRIM_OVERLAP, 0) < 0 ||
               decode_file(url, FAILED_PACKET, 0) < 0 ||
               decode_file(url, DAMAGED_PACKET, 0) < 0;
    if (!strcmp(mode, "wmalossless")) {
        static const enum Test trims[] = { TRIM_ALL, TRIM_FIRST, TRIM_METADATA, TRIM_BATCH };
        for (int manual = 0; manual < 2; manual++) {
            for (int i = 0; i < FF_ARRAY_ELEMS(trims); i++) {
                int ret = decode_file(url, trims[i], manual);
                if (ret < 0) {
                    fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
                    return 1;
                }
            }
        }
        return decode_file(url, DISCARD_DRAIN, 0) < 0 ||
               decode_file(url, DISCARD_SECOND, 0) < 0 ||
               decode_file(url, DISCARD_SECOND, 1) < 0 ||
               decode_file(url, SKIP_LOST, 0) < 0 ||
               decode_file(url, SKIP_LOST, 1) < 0 ||
               decode_file(url, RETRY_PACKET, 0) < 0;
    }
    return 1;
}
#endif

#define FRAME_SAMPLES 1000

static uint32_t frame_checksum(uint32_t sum, const AVFrame *frame)
{
    const int channels = frame->ch_layout.nb_channels;
    const int planar = av_sample_fmt_is_planar(frame->format);

    for (int j = 0; j < frame->nb_samples; j++)
        for (int ch = 0; ch < channels; ch++) {
            const int16_t *samples = (const int16_t *)frame->extended_data[planar ? ch : 0];
            uint8_t sample[2];
            AV_WL16(sample, samples[planar ? j : j * channels + ch]);
            sum = av_adler32_update(sum, sample, sizeof(sample));
        }
    return sum;
}

static int make_trimmed_packet(AVPacket *pkt, int size, uint32_t skip, uint32_t discard)
{
    uint8_t *side;
    int ret = av_new_packet(pkt, size);
    if (ret < 0)
        return ret;
    memset(pkt->data, 0, size);
    side = av_packet_new_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, 10);
    if (!side)
        return AVERROR(ENOMEM);
    AV_WL32(side, skip);
    AV_WL32(side + 4, discard);
    return 0;
}

/**
 * @param flush decode the packet with the side data, flush the decoder and
 *              return the number of samples of a second packet without it
 */
static int decoded_samples(const AVCodec *codec, int size, uint32_t skip, uint32_t discard,
                           int drain, int flush)
{
    int ilbc = codec && codec->id == AV_CODEC_ID_ILBC;
    AVCodecContext *ctx = NULL;
    AVPacket *pkt = NULL;
    AVFrame *frame = NULL;
    uint32_t sum = 0;
    int nb_samples = 0;
    int ret;

    ctx   = avcodec_alloc_context3(codec);
    pkt   = av_packet_alloc();
    frame = av_frame_alloc();
    if (!codec || !ctx || !pkt || !frame) {
        ret = AVERROR(ENOMEM);
        goto end;
    }

    ctx->sample_rate  = ilbc ? 8000 : 48000;
    ctx->pkt_timebase = (AVRational){ 1, ctx->sample_rate };
    ctx->block_align  = ilbc ? 38 : 0;
    if (ilbc)
        ctx->max_samples = 160;
    av_channel_layout_default(&ctx->ch_layout, 1);
    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
        goto end;

    ret = make_trimmed_packet(pkt, size, skip, discard);
    if (ret < 0)
        goto end;
    if (ilbc) {
        for (int i = 0; i < size / 38; i++) {
            pkt->data[38 * i + 2] = 0x07; /* start index 1, scalar state first */
            pkt->data[38 * i + 3] = (i + 1) << 5;
        }
    }
    pkt->pts = ilbc ? 1000 : 0;
    if (ilbc && !drain) {
        /* Replay the packet after flushing a decoder with predictor history. */
        ret = avcodec_send_packet(ctx, pkt);
        if (ret < 0)
            goto end;
        while ((ret = avcodec_receive_frame(ctx, frame)) >= 0)
            av_frame_unref(frame);
        if (ret != AVERROR(EAGAIN))
            goto end;
        avcodec_flush_buffers(ctx);
    }

    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    if (flush) {
        while ((ret = avcodec_receive_frame(ctx, frame)) >= 0)
            av_frame_unref(frame);
        if (ret != AVERROR(EAGAIN))
            goto end;
        avcodec_flush_buffers(ctx);

        av_packet_free_side_data(pkt);
        ret = avcodec_send_packet(ctx, pkt);
        if (ret < 0)
            goto end;
    }
    if (drain) {
        ret = avcodec_send_packet(ctx, NULL);
        if (ret < 0)
            goto end;
    }
    while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
        if (ilbc)
            sum = frame_checksum(sum, frame);
        nb_samples += frame->nb_samples;
        av_frame_unref(frame);
    }
    ret = ret == (drain ? AVERROR_EOF : AVERROR(EAGAIN)) ? nb_samples : ret;
    if (ilbc && ret >= 0)
        printf("adler %08"PRIx32"\n", sum);

end:
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    return ret;
}

static int test_flac(void)
{
    /* 256 samples of mono silence at 48 kHz. */
    static const uint8_t data[] = {
        0xff, 0xf8, 0x8a, 0x08, 0x00, 0xae, 0x00, 0x00, 0x00, 0x3a, 0x87
    };
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_FLAC);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVPacket *plain = NULL;
    AVFrame *frame = av_frame_alloc();
    int ret = AVERROR(ENOMEM);

    if (!codec || !ctx || !pkt || !frame)
        goto end;
    ctx->thread_count = 3;
    ctx->pkt_timebase = (AVRational){ 1, 48000 };
    ctx->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;
    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
        goto end;
    if (!(ctx->active_thread_type & FF_THREAD_FRAME)) {
        ret = AVERROR(ENOSYS);
        goto end;
    }

    ret = make_trimmed_packet(pkt, sizeof(data), 17, 0);
    if (ret < 0)
        goto end;
    memcpy(pkt->data, data, sizeof(data));
    pkt->pts = 0;
    pkt->dts = -16;
    pkt->duration = 256;

    /* Change skip mode between packets and the parent time base before draining. */
    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    ctx->flags2 &= ~AV_CODEC_FLAG2_SKIP_MANUAL;

    /* A new skip would mask any leftover manual skip. */
    plain = av_packet_clone(pkt);
    if (!plain) {
        ret = AVERROR(ENOMEM);
        goto end;
    }
    av_packet_free_side_data(plain);
    plain->pts += plain->duration;
    plain->dts += plain->duration;
    ret = avcodec_send_packet(ctx, plain);
    if (ret < 0)
        goto end;

    pkt->pts += 2 * pkt->duration;
    pkt->dts += 2 * pkt->duration;
    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    ctx->pkt_timebase = (AVRational){ 1, 1000 };
    ret = avcodec_send_packet(ctx, NULL);
    if (ret < 0)
        goto end;
    while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
        const AVFrameSideData *sd = av_frame_get_side_data(frame, AV_FRAME_DATA_SKIP_SAMPLES);
        printf("%d samples, pts=%"PRId64", dts=%"PRId64", duration=%"PRId64", skip %u\n",
               frame->nb_samples, frame->pts, frame->pkt_dts, frame->duration,
               sd ? AV_RL32(sd->data) : 0);
    }
    if (ret != AVERROR_EOF)
        goto end;

    /* Leave 17 samples pending, then seek to an untrimmed frame. */
    avcodec_flush_buffers(ctx);
    ctx->pkt_timebase = (AVRational){ 1, 48000 };
    AV_WL32(av_packet_get_side_data(pkt, AV_PKT_DATA_SKIP_SAMPLES, NULL), 256 + 17);
    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    ret = avcodec_receive_frame_flags(ctx, frame, AV_CODEC_RECEIVE_FRAME_FLAG_SYNCHRONOUS);
    if (ret != AVERROR(EAGAIN)) {
        ret = AVERROR_INVALIDDATA;
        goto end;
    }

    avcodec_flush_buffers(ctx);
    plain->pts = plain->dts = 0;
    ret = avcodec_send_packet(ctx, plain);
    if (ret < 0)
        goto end;
    ret = avcodec_receive_frame_flags(ctx, frame, AV_CODEC_RECEIVE_FRAME_FLAG_SYNCHRONOUS);
    if (ret >= 0)
        printf("after flush: %d samples, pts=%"PRId64", dts=%"PRId64"\n",
               frame->nb_samples, frame->pts, frame->pkt_dts);

end:
    av_frame_free(&frame);
    av_packet_free(&plain);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    return ret < 0;
}

static int test_blocks(const char *name)
{
    static const struct {
        enum AVCodecID id;
        int block_align, channels, bits, size, skip, discard, short_block;
    } configs[] = {
        { AV_CODEC_ID_GSM_MS,        65, 1, 0, 130, 40,  80 },
        /* Five 10-byte blocks despite the declared 8-byte alignment. */
        { AV_CODEC_ID_G729,           8, 1, 0,  50,  0,  20 },
        /* Two full blocks and a half block, trimmed in the half block. */
        { AV_CODEC_ID_ADPCM_MS,      64, 2, 4, 160,  0,  16, 1 },
        { AV_CODEC_ID_ADPCM_IMA_WAV, 64, 1, 4, 160,  0,  40, 1 },
        /* Three blocks, the end discard is longer than the last one. */
        { AV_CODEC_ID_ADPCM_IMA_QT,  68, 2, 4, 204, 40,  80 },
    };
    const AVCodec *codec = avcodec_find_decoder_by_name(name);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    unsigned i = 0;
    int ret = AVERROR(ENOMEM);

    while (codec && i < FF_ARRAY_ELEMS(configs) && configs[i].id != codec->id)
        i++;
    if (!codec || i == FF_ARRAY_ELEMS(configs) || !ctx || !pkt || !frame)
        goto end;
    ctx->sample_rate  = 8000;
    ctx->pkt_timebase = (AVRational){ 1, ctx->sample_rate };
    ctx->block_align  = configs[i].block_align;
    ctx->bits_per_coded_sample = configs[i].bits;
    av_channel_layout_default(&ctx->ch_layout, configs[i].channels);
    ret = avcodec_open2(ctx, codec, NULL);
    if (ret < 0)
        goto end;

    if (codec->id == AV_CODEC_ID_GSM_MS) {
        AVCodecParameters par = { .codec_id = AV_CODEC_ID_GSM, .sample_rate = 8000 };
        printf("GSM without alignment, estimated samples: %d\n", av_get_audio_frame_duration2(&par, 66));
    }
    /* Decode one packet of several coded blocks and print each output frame. */
    ret = make_trimmed_packet(pkt, configs[i].size, configs[i].skip, configs[i].discard);
    if (ret < 0)
        goto end;
    if (codec->id == AV_CODEC_ID_G729)
        for (int j = 0; j < pkt->size; j++)
            pkt->data[j] = j + 1;
    if (codec->id == AV_CODEC_ID_ADPCM_IMA_QT)
        for (int j = 34; j < pkt->size; j += 68)
            AV_WB16(pkt->data + j, 256); /* Nonzero right-channel predictor. */
    pkt->pts = pkt->dts = 1000;
    pkt->duration = av_get_audio_frame_duration(ctx, pkt->size);
    if (configs[i].short_block)
        printf("short final block, discard %d, estimated samples: %"PRId64"\n",
               configs[i].discard, pkt->duration);
    else
        printf("grouped %s, estimated samples: %"PRId64"\n", codec->name, pkt->duration);

    ret = avcodec_send_packet(ctx, pkt);
    if (ret < 0)
        goto end;
    while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
        printf("%d samples, pts=%"PRId64", %08"PRIx32", duration=%"PRId64"\n",
               frame->nb_samples, frame->pts, frame_checksum(1, frame), frame->duration);
        av_frame_unref(frame);
    }
    if (ret == AVERROR(EAGAIN))
        ret = 0;

end:
    av_frame_free(&frame);
    av_packet_free(&pkt);
    avcodec_free_context(&ctx);
    if (ret < 0)
        fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
    return ret < 0;
}

int main(int argc, char **argv)
{
    static const uint32_t cases[][2] = {
        {   0,    0 },
        { 300,    0 },
        {   0,  400 },
        { 300,  400 },
        { 300,  700 },
        { 300,  800 },
        { 300, 1100 },
    };

#if CONFIG_AVFORMAT
    if (argc == 3)
        return test_wma(argv[1], argv[2]);
#endif

    if (argc > 1 && (!strcmp(argv[1], "ilbc") || !strcmp(argv[1], "libilbc"))) {
        const AVCodec *codec = avcodec_find_decoder_by_name(argv[1]);
        static const int blocks[][4] = {
            { 3,  10,  20, 1 },
            { 7, 960,   0, 1 }, /* Six skipped blocks, then a retained frame and EOF. */
            { 7, 960,   0, 0 }, /* Same prefix, but without draining or queuing input. */
        };
        for (int i = 0; i < FF_ARRAY_ELEMS(blocks); i++) {
            int ret = decoded_samples(codec, 38 * blocks[i][0], blocks[i][1], blocks[i][2],
                                      blocks[i][3], 0);
            if (ret < 0) {
                fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
                return 1;
            }
            printf("ilbc %d blocks skip %d discard %d%s: %d samples\n",
                   blocks[i][0], blocks[i][1], blocks[i][2],
                   blocks[i][3] ? "" : " (live after flush)", ret);
        }
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "flac"))
        return test_flac();
    if (argc > 1)
        return test_blocks(argv[1]);

    for (int i = 0; i < FF_ARRAY_ELEMS(cases); i++) {
        int ret = decoded_samples(avcodec_find_decoder(AV_CODEC_ID_PCM_S16LE), FRAME_SAMPLES * 2,
                                  cases[i][0], cases[i][1], 1, 0);
        if (ret < 0) {
            fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
            return 1;
        }
        printf("frame %d skip %4"PRIu32" discard %4"PRIu32": %d samples\n",
               FRAME_SAMPLES, cases[i][0], cases[i][1], ret);
    }

    /* skips shorter and longer than the packet before the flush */
    for (int skip = 300; skip <= 3300; skip += 1500) {
        int ret = decoded_samples(avcodec_find_decoder(AV_CODEC_ID_PCM_S16LE), FRAME_SAMPLES * 2,
                                  skip, 0, 1, 1);
        if (ret < 0) {
            fprintf(stderr, "decoding failed: %s\n", av_err2str(ret));
            return 1;
        }
        printf("frame %d after skip %4d and a flush: %d samples\n",
               FRAME_SAMPLES, skip, ret);
    }
    return 0;
}
