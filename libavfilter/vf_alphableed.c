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
 * @file
 *
 * alpha bleeding filter
 *
 * Propagates RGB colors into transparent pixels by averaging
 * the RGB values of already-filled 8-connected neighbors.
 */

#include "avfilter.h"
#include "filters.h"
#include "video.h"

#include "libavutil/frame.h"
#include "libavutil/imgutils.h"
#include "libavutil/log.h"
#include "libavutil/opt.h"
#include "libavutil/parseutils.h"
#include "libavutil/pixfmt.h"

#include <errno.h>
#include <stdint.h>

#define ROUNDED_UNSIGNED_DIV(a,b) (((a) + ((b)>>1))/(b))

typedef struct AlphaBleedContext {
    const AVClass *class;
    int radius;
    double threshold;
    char *fill;
    uint8_t fill_color[4];
    int reset_alpha;
    AVFrame *work[2];
} AlphaBleedContext;

#define OFFSET(x) offsetof(AlphaBleedContext, x)
#define FLAGS AV_OPT_FLAG_FILTERING_PARAM | AV_OPT_FLAG_VIDEO_PARAM

static const AVOption alphableed_options[] = {
    {"radius", "Number of bleeding iterations",
     OFFSET(radius), AV_OPT_TYPE_INT,
     {.i64 = 4}, 0, 256, FLAGS },
    {"threshold", "Alpha threshold for selecting color seeds, from 0.0 to 1.0",
     OFFSET(threshold), AV_OPT_TYPE_DOUBLE,
     {.dbl = 0.01}, 0, 1.0, FLAGS },
    {"reset_alpha", "Set alpha to zero for pixels at or below the alpha threshold",
     OFFSET(reset_alpha), AV_OPT_TYPE_BOOL,
     {.i64 = 0}, 0, 1, FLAGS },
    {"fill_color", "Color used to fill pixels that remain unfilled",
     OFFSET(fill), AV_OPT_TYPE_STRING,
     {.str = NULL}, .flags = FLAGS },
    { NULL }
};

AVFILTER_DEFINE_CLASS(alphableed);

static av_cold int init(AVFilterContext *ctx)
{
    AlphaBleedContext *s = ctx->priv;
    if (s->fill) {
        int ret = av_parse_color(s->fill_color, s->fill, -1, ctx);
        if (ret < 0)
            return ret;
    }
    return 0;
}

static int config_input(AVFilterLink *inlink)
{
    AVFilterContext *ctx = inlink->dst;
    AlphaBleedContext *s = ctx->priv;

    if (inlink->alpha_mode == AVALPHA_MODE_PREMULTIPLIED) {
        av_log(ctx, AV_LOG_ERROR, "Premultiplied alpha is not supported\n");
        return AVERROR(EINVAL);
    }

    /*
     * Allocate two temporary video frames.
     * Their alpha channels are used as propagation masks.
     */
    s->work[0] = ff_get_video_buffer(inlink, inlink->w, inlink->h);
    s->work[1] = ff_get_video_buffer(inlink, inlink->w, inlink->h);

    if (!s->work[0] || !s->work[1])
        return AVERROR(ENOMEM);

    return 0;
}

static av_cold void uninit(AVFilterContext *ctx)
{
    AlphaBleedContext *s = ctx->priv;

    av_frame_free(&s->work[0]);
    av_frame_free(&s->work[1]);
}

static int filter_frame(AVFilterLink *inlink, AVFrame *frame)
{
    AVFilterContext *ctx = inlink->dst;
    AlphaBleedContext *s = ctx->priv;
    AVFilterLink *outlink = ctx->outputs[0];
    AVFrame **work = s->work;
    const int width = frame->width;
    const int height = frame->height;
    const int pixel_size = 4;
    const unsigned threshold_val = 255 * s->threshold;
    int current = 0;

    /*
     * Initialize the first working frame.
     *
     * RGB = original RGB
     * A   = original alpha if original alpha > threshold, otherwise 0
     */

    for (int y = 0; y < height; y++) {
        const uint8_t *src = frame->data[0] + y * frame->linesize[0];
        uint8_t *dst = work[0]->data[0] + y * work[0]->linesize[0];

        for (int x = 0; x < width; x++) {
            const uint8_t *p = src + x * pixel_size;
            uint8_t *q = dst + x * pixel_size;

            q[0] = p[0];
            q[1] = p[1];
            q[2] = p[2];
            q[3] = p[3] > threshold_val ? p[3] : 0;
        }
    }

    /*
     * Iterative color propagation.
     *
     * Every iteration reads from one working frame and writes
     * to the other.
     *
     * This guarantees that pixels updated during the current
     * iteration cannot influence other pixels until the next
     * iteration.
     */

    for (int iteration = 0; iteration < s->radius; iteration++) {
        AVFrame *src_frame = work[current];
        AVFrame *dst_frame = work[current ^ 1];
        int changed = 0;

        /* Copy the previous iteration's result. */
        av_image_copy2(dst_frame->data, dst_frame->linesize,
                       src_frame->data, src_frame->linesize,
                       src_frame->format, src_frame->width, src_frame->height);

        /* Process pixels that have not yet received a color. */
        for (int y = 0; y < height; y++) {
            const uint8_t *src = src_frame->data[0] + y * src_frame->linesize[0];
            uint8_t *dst = dst_frame->data[0] + y * dst_frame->linesize[0];

            for (int x = 0; x < width; x++) {
                const uint8_t *center = src + x * pixel_size;
                uint8_t *output = dst + x * pixel_size;

                uint32_t sum_r = 0;
                uint32_t sum_g = 0;
                uint32_t sum_b = 0;
                uint32_t sum_weight = 0;
                uint32_t count = 0;

                /* Skip pixels that already have a color. */
                if (center[3] != 0)
                    continue;

                /* Examine the 8-connected neighborhood. */
                for (int dy = -1; dy <= 1; dy++) {
                    int ny = y + dy;

                    if (ny < 0 || ny >= height)
                        continue;

                    const uint8_t *neighbor_line = src_frame->data[0] + ny * src_frame->linesize[0];

                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = x + dx;

                        if (dx == 0 && dy == 0)
                            continue;

                        if (nx < 0 || nx >= width)
                            continue;

                        const uint8_t *neighbor = neighbor_line + nx * pixel_size;
                        const uint32_t weight = neighbor[3];

                        /*
                         * Only use neighbors that already
                         * have propagated color information.
                         */
                        if (weight == 0)
                            continue;

                        sum_r += neighbor[0] * weight;
                        sum_g += neighbor[1] * weight;
                        sum_b += neighbor[2] * weight;

                        sum_weight += weight;
                        count++;
                    }
                }

                /* Calculate alpha-weighted average. */
                if (count > 0) {
                    output[0] = ROUNDED_UNSIGNED_DIV(sum_r, sum_weight);
                    output[1] = ROUNDED_UNSIGNED_DIV(sum_g, sum_weight);
                    output[2] = ROUNDED_UNSIGNED_DIV(sum_b, sum_weight);

                    /* Propagate average confidence. Note that the result is always nonzero. */
                    output[3] = ROUNDED_UNSIGNED_DIV(sum_weight, count);

                    changed = 1;
                }
            }
        }

        /* Swap working frames. */
        current ^= 1;

        /* Stop if no additional pixels were filled. */
        if (!changed)
            break;
    }

    /* Copy the resulting RGB values back to the original frame. */
    {
        AVFrame *result = work[current];
        for (int y = 0; y < height; y++) {
            uint8_t *dst = frame->data[0] + y * frame->linesize[0];
            const uint8_t *src = result->data[0] + y * result->linesize[0];

            for (int x = 0; x < width; x++) {
                const uint8_t *p = src + x * pixel_size;
                uint8_t *q = dst + x * pixel_size;

                if (p[3]) {
                    q[0] = p[0];
                    q[1] = p[1];
                    q[2] = p[2];
                } else if (s->fill) {
                    q[0] = s->fill_color[0];
                    q[1] = s->fill_color[1];
                    q[2] = s->fill_color[2];
                    q[3] = s->fill_color[3];
                    continue;
                }

                if (s->reset_alpha && q[3] <= threshold_val)
                    q[3] = 0;
            }
        }
    }

    return ff_filter_frame(outlink, frame);
}

static const AVFilterPad alphableed_inputs[] = {
    {
     .name = "default",
     .type = AVMEDIA_TYPE_VIDEO,
     .flags = AVFILTERPAD_FLAG_NEEDS_WRITABLE,
     .filter_frame = filter_frame,
     .config_props = config_input,
    },
};

static const AVFilterPad alphableed_outputs[] = {
    {
     .name = "default",
     .type = AVMEDIA_TYPE_VIDEO,
    },
};


static const enum AVPixelFormat alphableed_formats[] = {
    AV_PIX_FMT_RGBA,
    AV_PIX_FMT_NONE
};

const FFFilter ff_vf_alphableed = {
    .p.name        = "alphableed",
    .p.description = NULL_IF_CONFIG_SMALL("Fill transparent regions with neighboring colors"),
    .p.priv_class  = &alphableed_class,
    .p.flags       = AVFILTER_FLAG_SUPPORT_TIMELINE_GENERIC,
    .priv_size     = sizeof(AlphaBleedContext),
    .init          = init,
    .uninit        = uninit,
    FILTER_INPUTS(alphableed_inputs),
    FILTER_OUTPUTS(alphableed_outputs),
    FILTER_PIXFMTS_ARRAY(alphableed_formats),
};
