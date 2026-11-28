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
 * Print encoder properties after init.
 * Useful for verifying that encoders correctly set their codec parameters.
 *
 * Usage: encinfo <codec_name> [fields [options]]
 *
 * fields:  ','-separated AVCodecContext option names to print, e.g.
 *          "has_b_frames,frame_size". When empty or missing, prints
 *          bit_rate, block_align, bits_per_coded_sample and frame_size.
 * options: ','-separated key=value pairs passed to avcodec_open2(),
 *          e.g. "ar=48000,ch_layout=mono".
 */

#include <stdio.h>

#include "libavcodec/avcodec.h"
#include "libavutil/avstring.h"
#include "libavutil/channel_layout.h"
#include "libavutil/dict.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"

static int set_defaults(AVCodecContext *ctx, const AVCodec *codec)
{
    const void *fmts;
    int ret;

    if (codec->type == AVMEDIA_TYPE_VIDEO) {
        ctx->width     = 64;
        ctx->height    = 64;
        ctx->time_base = (AVRational){ 1, 25 };
        ret = avcodec_get_supported_config(ctx, NULL, AV_CODEC_CONFIG_PIX_FORMAT, 0, &fmts, NULL);
        if (ret < 0)
            return ret;
        ctx->pix_fmt = fmts ? *(const enum AVPixelFormat *)fmts : AV_PIX_FMT_YUV420P;
        return 0;
    }

    ctx->sample_rate = 44100;
    ret = avcodec_get_supported_config(ctx, NULL, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0, &fmts, NULL);
    if (ret < 0)
        return ret;
    ctx->sample_fmt = fmts ? *(const enum AVSampleFormat *)fmts : AV_SAMPLE_FMT_S16;
    av_channel_layout_default(&ctx->ch_layout, 2);
    return 0;
}

static int print_fields(AVCodecContext *ctx, const char *fields)
{
    char *list = av_strdup(fields);
    char *saveptr = NULL;
    int ret = 0;

    if (!list)
        return AVERROR(ENOMEM);

    printf("%s", ctx->codec->name);
    for (char *name = av_strtok(list, ",", &saveptr); name;
         name = av_strtok(NULL, ",", &saveptr)) {
        uint8_t *value;

        ret = av_opt_get(ctx, name, 0, &value);
        if (ret < 0) {
            fprintf(stderr, "Cannot read field '%s'\n", name);
            break;
        }
        printf(" %s=%s", name, value);
        av_free(value);
    }
    printf("\n");

    av_free(list);
    return ret;
}

int main(int argc, char **argv)
{
    const char *fields  = argc >= 3 ? argv[2] : "";
    const char *options = argc >= 4 ? argv[3] : NULL;
    const AVCodec *codec;
    AVCodecContext *ctx = NULL;
    AVDictionary *opts  = NULL;
    int ret;

    if (argc < 2) {
        fprintf(stderr, "Usage: %s <codec_name> [fields [options]]\n", argv[0]);
        return 1;
    }

    codec = avcodec_find_encoder_by_name(argv[1]);
    if (!codec) {
        fprintf(stderr, "Encoder '%s' not found\n", argv[1]);
        return 1;
    }

    ctx = avcodec_alloc_context3(codec);
    if (!ctx)
        return 1;

    ret = set_defaults(ctx, codec);
    if (ret < 0) {
        fprintf(stderr, "Cannot set encoder defaults: %d\n", ret);
        goto end;
    }

    if (options) {
        ret = av_dict_parse_string(&opts, options, "=", ",", 0);
        if (ret < 0) {
            fprintf(stderr, "Cannot parse options '%s': %d\n", options, ret);
            goto end;
        }
    }

    ret = avcodec_open2(ctx, codec, &opts);
    if (ret < 0) {
        fprintf(stderr, "avcodec_open2 failed: %d\n", ret);
        goto end;
    }

    if (av_dict_count(opts)) {
        fprintf(stderr, "Unused option '%s'\n", av_dict_iterate(opts, NULL)->key);
        ret = AVERROR(EINVAL);
        goto end;
    }

    if (*fields)
        ret = print_fields(ctx, fields);
    else
        printf("%s bit_rate=%"PRId64" block_align=%d bits_per_coded_sample=%d frame_size=%d\n",
               codec->name, ctx->bit_rate, ctx->block_align,
               ctx->bits_per_coded_sample, ctx->frame_size);

end:
    av_dict_free(&opts);
    avcodec_free_context(&ctx);
    return ret < 0;
}
