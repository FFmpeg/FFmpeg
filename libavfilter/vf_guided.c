/*
 * Copyright (c) 2021 Xuewei Meng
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

#include "libavutil/imgutils.h"
#include "libavutil/common.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/pixdesc.h"
#include "avfilter.h"
#include "filters.h"
#include "framesync.h"
#include "video.h"

enum FilterModes {
    BASIC,
    FAST,
    NB_MODES,
};

enum GuidanceModes {
    OFF,
    ON,
    NB_GUIDANCE_MODES,
};

typedef struct GuidedContext {
    const AVClass *class;
    FFFrameSync fs;

    int radius;
    float eps;
    int mode;
    int sub;
    int guidance;
    int planes;

    int width;
    int height;

    int nb_planes;
    int depth;
    int planewidth[4];
    int planeheight[4];

    int32_t *I;
    void *II;
    int32_t *P;
    void *IP;

    float *A;
    float *B;
    void *box_tmp;
} GuidedContext;

#define OFFSET(x) offsetof(GuidedContext, x)
#define TFLAGS AV_OPT_FLAG_VIDEO_PARAM|AV_OPT_FLAG_FILTERING_PARAM|AV_OPT_FLAG_RUNTIME_PARAM
#define FLAGS AV_OPT_FLAG_VIDEO_PARAM|AV_OPT_FLAG_FILTERING_PARAM

static const AVOption guided_options[] = {
    { "radius",   "set the box radius",                               OFFSET(radius),   AV_OPT_TYPE_INT,   {.i64 = 3    },     1,                    20, TFLAGS },
    { "eps",      "set the regularization parameter (with square)",   OFFSET(eps),      AV_OPT_TYPE_FLOAT, {.dbl = 0.01 },   0.0,                     1, TFLAGS },
    { "mode",     "set filtering mode (0: basic mode; 1: fast mode)", OFFSET(mode),     AV_OPT_TYPE_INT,   {.i64 = BASIC}, BASIC,          NB_MODES - 1, TFLAGS, .unit = "mode" },
    { "basic",    "basic guided filter",                              0,                AV_OPT_TYPE_CONST, {.i64 = BASIC},     0,                     0, TFLAGS, .unit = "mode" },
    { "fast",     "fast guided filter",                               0,                AV_OPT_TYPE_CONST, {.i64 = FAST },     0,                     0, TFLAGS, .unit = "mode" },
    { "sub",      "subsampling ratio for fast mode",                  OFFSET(sub),      AV_OPT_TYPE_INT,   {.i64 = 4    },     2,                    64, TFLAGS },
    { "guidance", "set guidance mode (0: off mode; 1: on mode)",      OFFSET(guidance), AV_OPT_TYPE_INT,   {.i64 = OFF  },   OFF, NB_GUIDANCE_MODES - 1,  FLAGS, .unit = "guidance" },
    { "off",      "only one input is enabled",                        0,                AV_OPT_TYPE_CONST, {.i64 = OFF  },     0,                     0,  FLAGS, .unit = "guidance" },
    { "on",       "two inputs are required",                          0,                AV_OPT_TYPE_CONST, {.i64 = ON   },     0,                     0,  FLAGS, .unit = "guidance" },
    { "planes",   "set planes to filter",                             OFFSET(planes),   AV_OPT_TYPE_INT,   {.i64 = 1    },     0,                   0xF, TFLAGS },
    { NULL }
};

AVFILTER_DEFINE_CLASS(guided);

typedef struct ThreadData {
    int width;
    int height;
    void *plane;
    void *tmp;
} ThreadData;

#define DEFINE_BOX(name, type, sum_type, normalize)                             \
static int box_horizontal_##name(AVFilterContext *ctx, void *arg,               \
                                 int jobnr, int nb_jobs)                        \
{                                                                               \
    GuidedContext *s = ctx->priv;                                               \
    ThreadData *t = arg;                                                        \
    const int width  = t->width;                                                \
    const int height = t->height;                                               \
    const int radius = s->radius;                                               \
    const type *src = t->plane;                                                 \
    type *tmp = t->tmp;                                                         \
                                                                                \
    const int slice_start = ff_slice_pos(height, jobnr, nb_jobs);               \
    const int slice_end   = ff_slice_pos(height, jobnr + 1, nb_jobs);           \
                                                                                \
    for (int i = slice_start; i < slice_end; i++) {                             \
        const type *src_row = src + i * width;                                  \
        type *tmp_row = tmp + i * width;                                        \
        sum_type sum = 0;                                                       \
                                                                                \
        for (int k = -radius; k <= radius; k++)                                 \
            sum += src_row[av_clip(k, 0, width - 1)];                           \
                                                                                \
        for (int j = 0; j < width; j++) {                                       \
            tmp_row[j] = sum;                                                   \
            if (j + 1 < width) {                                                \
                sum += src_row[av_clip(j + radius + 1, 0, width - 1)];          \
                sum -= src_row[av_clip(j - radius, 0, width - 1)];              \
            }                                                                   \
        }                                                                       \
    }                                                                           \
    return 0;                                                                   \
}                                                                               \
                                                                                \
static int box_vertical_##name(AVFilterContext *ctx, void *arg,                 \
                               int jobnr, int nb_jobs)                          \
{                                                                               \
    GuidedContext *s = ctx->priv;                                               \
    ThreadData *t = arg;                                                        \
    const int width  = t->width;                                                \
    const int height = t->height;                                               \
    const int radius = s->radius;                                               \
    const type *tmp = t->tmp;                                                   \
    type *dst = t->plane;                                                       \
    const int slice_start = ff_slice_pos(width, jobnr, nb_jobs);                \
    const int slice_end   = ff_slice_pos(width, jobnr + 1, nb_jobs);            \
    const int box_size = (radius << 1) + 1;                                     \
    const double scale = 1.0 / (box_size * box_size);                           \
    enum { BLOCK_WIDTH = 64 };                                                  \
                                                                                \
    for (int j = slice_start; j < slice_end;) {                                 \
        const int block_width = FFMIN(BLOCK_WIDTH, slice_end - j);              \
        sum_type sum[BLOCK_WIDTH] = { 0 };                                      \
                                                                                \
        for (int k = -radius; k <= radius; k++) {                               \
            const type *row = tmp + av_clip(k, 0, height - 1) * width + j;      \
            for (int x = 0; x < block_width; x++)                               \
                sum[x] += row[x];                                               \
        }                                                                       \
                                                                                \
        for (int i = 0; i + 1 < height; i++) {                                  \
            type *dst_row = dst + i * width + j;                                \
            const type *add = tmp +                                             \
                av_clip(i + radius + 1, 0, height - 1) * width + j;             \
            const type *sub = tmp +                                             \
                av_clip(i - radius, 0, height - 1) * width + j;                 \
                                                                                \
            for (int x = 0; x < block_width; x++) {                             \
                if (normalize)                                                  \
                    dst_row[x] = sum[x] * scale;                                \
                else                                                            \
                    dst_row[x] = sum[x];                                        \
                sum[x] += add[x];                                               \
                sum[x] -= sub[x];                                               \
            }                                                                   \
        }                                                                       \
                                                                                \
        type *dst_row = dst + (height - 1) * width + j;                         \
        for (int x = 0; x < block_width; x++) {                                 \
            if (normalize)                                                      \
                dst_row[x] = sum[x] * scale;                                    \
            else                                                                \
                dst_row[x] = sum[x];                                            \
        }                                                                       \
                                                                                \
        j += block_width;                                                       \
    }                                                                           \
    return 0;                                                                   \
}

DEFINE_BOX(flt, float, double, 1)
// The i32 path blurs samples and 8-bit products (255 * 255 < 65535).
// Even the add-before-subtract update is at most 42 * 41 * 65535.
DEFINE_BOX(i32, int32_t, int32_t, 0)
DEFINE_BOX(i64, int64_t, int64_t, 0)

static void box_blur(AVFilterContext *ctx, ThreadData *t, void *plane,
                     avfilter_action_func *horizontal, avfilter_action_func *vertical)
{
    const int64_t area = (int64_t)t->width * t->height;
    // Keep enough samples per job to amortize the two dispatches.
    const int nb_threads = FFMIN(ff_filter_get_nb_threads(ctx),
                                 FFMAX(1, area / 2048));

    // The horizontal pass finishes reading before the vertical pass overwrites the plane.
    t->plane = plane;
    ff_filter_execute(ctx, horizontal, t, NULL, FFMIN(t->height, nb_threads));
    ff_filter_execute(ctx, vertical, t, NULL, FFMIN(t->width, nb_threads));
}

#define BOX_BLUR(name, plane) \
    box_blur(ctx, &t, plane, box_horizontal_##name, box_vertical_##name)

static const enum AVPixelFormat pix_fmts[] = {
    AV_PIX_FMT_YUVA444P, AV_PIX_FMT_YUV444P, AV_PIX_FMT_YUV440P,
    AV_PIX_FMT_YUVJ444P, AV_PIX_FMT_YUVJ440P,
    AV_PIX_FMT_YUVA422P, AV_PIX_FMT_YUV422P, AV_PIX_FMT_YUVA420P, AV_PIX_FMT_YUV420P,
    AV_PIX_FMT_YUVJ422P, AV_PIX_FMT_YUVJ420P,
    AV_PIX_FMT_YUVJ411P, AV_PIX_FMT_YUV411P, AV_PIX_FMT_YUV410P,
    AV_PIX_FMT_YUV420P9, AV_PIX_FMT_YUV422P9, AV_PIX_FMT_YUV444P9,
    AV_PIX_FMT_YUV420P10, AV_PIX_FMT_YUV422P10, AV_PIX_FMT_YUV444P10,
    AV_PIX_FMT_YUV420P12, AV_PIX_FMT_YUV422P12, AV_PIX_FMT_YUV444P12, AV_PIX_FMT_YUV440P12,
    AV_PIX_FMT_YUV420P14, AV_PIX_FMT_YUV422P14, AV_PIX_FMT_YUV444P14,
    AV_PIX_FMT_YUV420P16, AV_PIX_FMT_YUV422P16, AV_PIX_FMT_YUV444P16,
    AV_PIX_FMT_YUVA420P9, AV_PIX_FMT_YUVA422P9, AV_PIX_FMT_YUVA444P9,
    AV_PIX_FMT_YUVA420P10, AV_PIX_FMT_YUVA422P10, AV_PIX_FMT_YUVA444P10,
    AV_PIX_FMT_YUVA420P16, AV_PIX_FMT_YUVA422P16, AV_PIX_FMT_YUVA444P16,
    AV_PIX_FMT_GBRP, AV_PIX_FMT_GBRP9, AV_PIX_FMT_GBRP10,
    AV_PIX_FMT_GBRP12, AV_PIX_FMT_GBRP14, AV_PIX_FMT_GBRP16,
    AV_PIX_FMT_GBRAP, AV_PIX_FMT_GBRAP10, AV_PIX_FMT_GBRAP12, AV_PIX_FMT_GBRAP16,
    AV_PIX_FMT_GRAY8, AV_PIX_FMT_GRAY9, AV_PIX_FMT_GRAY10, AV_PIX_FMT_GRAY12, AV_PIX_FMT_GRAY14, AV_PIX_FMT_GRAY16,
    AV_PIX_FMT_NONE
};

static int config_input(AVFilterLink *inlink)
{
    AVFilterContext *ctx = inlink->dst;
    GuidedContext *s = ctx->priv;
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(inlink->format);

    if (s->mode == BASIC) {
        s->sub = 1;
    } else if (s->mode == FAST) {
        if (s->radius >= s->sub)
            s->radius = s->radius / s->sub;
        else {
            s->radius = 1;
        }
    }

    s->depth = desc->comp[0].depth;
    s->width = ctx->inputs[0]->w;
    s->height = ctx->inputs[0]->h;

    s->planewidth[1]  = s->planewidth[2] = AV_CEIL_RSHIFT(inlink->w, desc->log2_chroma_w);
    s->planewidth[0]  = s->planewidth[3] = inlink->w;
    s->planeheight[1] = s->planeheight[2] = AV_CEIL_RSHIFT(inlink->h, desc->log2_chroma_h);
    s->planeheight[0] = s->planeheight[3] = inlink->h;

    s->nb_planes = av_pix_fmt_count_planes(inlink->format);
    return 0;
}

#define GUIDED(type, name, product, product_box)                                        \
static int guided_##name(AVFilterContext *ctx, GuidedContext *s,                        \
                          const uint8_t *ssrc, const uint8_t *ssrcRef,                  \
                          uint8_t *ddst, int radius, float eps, int width, int height,  \
                          int src_stride, int src_ref_stride, int dst_stride,           \
                          float maxval)                                                 \
{                                                                                       \
    type *dst = (type *)ddst;                                                           \
    const type *src = (const type *)ssrc;                                               \
    const type *srcRef = (const type *)ssrcRef;                                         \
                                                                                        \
    const int sub = s->sub;                                                             \
    const int guidance = s->guidance;                                                   \
    const int h = (height + sub - 1) / sub;                                             \
    const int w = (width + sub - 1) / sub;                                              \
                                                                                        \
    ThreadData t;                                                                       \
    int32_t *I = s->I;                                                                  \
    product *II = s->II;                                                                \
    int32_t *P = s->P;                                                                  \
    product *IP = s->IP;                                                                \
    float *A = s->A;                                                                    \
    float *B = s->B;                                                                    \
                                                                                        \
    for (int i = 0; i < h; i++) {                                                       \
        for (int j = 0; j < w; j++) {                                                   \
            const int x = i * w + j;                                                    \
            const int32_t v = src[(i * src_stride + j) * sub];                          \
            I[x] = v;                                                                   \
            II[x] = (product)v * v;                                                     \
            if (guidance == ON) {                                                       \
                const int32_t p = srcRef[(i * src_ref_stride + j) * sub];               \
                P[x] = p;                                                               \
                IP[x] = (product)v * p;                                                 \
            }                                                                           \
        }                                                                               \
    }                                                                                   \
                                                                                        \
    t.width = w;                                                                        \
    t.height = h;                                                                       \
    t.tmp = s->box_tmp;                                                                 \
    BOX_BLUR(i32, I);                                                                   \
    BOX_BLUR(product_box, II);                                                          \
    if (guidance == ON) {                                                               \
        BOX_BLUR(i32, P);                                                               \
        BOX_BLUR(product_box, IP);                                                      \
    }                                                                                   \
                                                                                        \
    const int box_size = (radius << 1) + 1;                                             \
    const int window_area = box_size * box_size;                                        \
    const double norm_scale = 1.0 / ((double)window_area * maxval);                     \
                                                                                        \
    for (int i = 0; i < h; i++) {                                                       \
        for (int j = 0; j < w; j++) {                                                   \
            const int x = i * w + j;                                                    \
            const int64_t si = I[x];                                                    \
            const int64_t sii = II[x];                                                  \
            const int64_t sp = guidance == ON ? P[x] : si;                              \
            const int64_t sip = guidance == ON ? IP[x] : sii;                           \
            /* Each product is at most (41 * 41 * 65535)^2 at radius 20. */                   \
            const int64_t var_num = (int64_t)window_area * sii - si * si;               \
            const int64_t cov_num = (int64_t)window_area * sip - si * sp;               \
            const double mean_i = si * norm_scale;                                      \
            const double mean_p = sp * norm_scale;                                      \
            const double var = var_num * norm_scale * norm_scale;                       \
            const double cov = cov_num * norm_scale * norm_scale;                       \
            const double denom = var + eps;                                             \
            const double a = denom != 0.0 ? cov / denom : 0.0;                          \
                                                                                        \
            A[x] = a;                                                                   \
            B[x] = mean_p - a * mean_i;                                                 \
        }                                                                               \
    }                                                                                   \
                                                                                        \
    BOX_BLUR(flt, A);                                                                   \
    BOX_BLUR(flt, B);                                                                   \
                                                                                        \
    for (int i = 0; i < height; i++) {                                                  \
        for (int j = 0; j < width; j++) {                                               \
            const int x = i / sub * w + j / sub;                                        \
            const double q = (double)A[x] * src[i * src_stride + j] +                   \
                             (double)B[x] * maxval;                                     \
            dst[i * dst_stride + j] = av_clipd(q, 0.0, maxval);                         \
        }                                                                               \
    }                                                                                   \
                                                                                        \
    return 0;                                                                           \
}

GUIDED(uint8_t,  byte, int32_t, i32)
GUIDED(uint16_t, word, int64_t, i64)

static int filter_frame(AVFilterContext *ctx, AVFrame **out, AVFrame *in, AVFrame *ref)
{
    GuidedContext *s = ctx->priv;
    AVFilterLink *outlink = ctx->outputs[0];
    *out = ff_get_video_buffer(outlink, outlink->w, outlink->h);
    if (!*out)
        return AVERROR(ENOMEM);
    av_frame_copy_props(*out, in);

    for (int plane = 0; plane < s->nb_planes; plane++) {
        if (!(s->planes & (1 << plane))) {
            av_image_copy_plane((*out)->data[plane], (*out)->linesize[plane],
                                in->data[plane], in->linesize[plane],
                                s->planewidth[plane] * ((s->depth + 7) / 8), s->planeheight[plane]);
            continue;
        }
        if (s->depth <= 8)
            guided_byte(ctx, s, in->data[plane], ref->data[plane], (*out)->data[plane], s->radius, s->eps,
                        s->planewidth[plane], s->planeheight[plane],
                        in->linesize[plane], ref->linesize[plane], (*out)->linesize[plane], (1 << s->depth) - 1.f);
        else
            guided_word(ctx, s, in->data[plane], ref->data[plane], (*out)->data[plane], s->radius, s->eps,
                        s->planewidth[plane], s->planeheight[plane],
                        in->linesize[plane] / 2, ref->linesize[plane] / 2, (*out)->linesize[plane] / 2, (1 << s->depth) - 1.f);
    }

    return 0;
}

static int process_frame(FFFrameSync *fs)
{
    AVFilterContext *ctx = fs->parent;
    AVFilterLink *outlink = ctx->outputs[0];
    AVFrame *out_frame = NULL, *main_frame = NULL, *ref_frame = NULL;
    int ret;
    ret = ff_framesync_dualinput_get(fs, &main_frame, &ref_frame);
    if (ret < 0)
        return ret;

    if (ctx->is_disabled)
        return ff_filter_frame(outlink, main_frame);

    ret = filter_frame(ctx, &out_frame, main_frame, ref_frame);
    if (ret < 0)
        return ret;
    av_frame_free(&main_frame);

    return ff_filter_frame(outlink, out_frame);
}

static int config_output(AVFilterLink *outlink)
{
    AVFilterContext *ctx = outlink->src;
    GuidedContext *s = ctx->priv;
    AVFilterLink *mainlink = ctx->inputs[0];
    FilterLink         *il = ff_filter_link(mainlink);
    FilterLink         *ol = ff_filter_link(outlink);
    FFFrameSyncIn *in;
    int w, h, ret;
    const size_t product_size = s->depth <= 8 ? sizeof(int32_t) : sizeof(int64_t);

    if (s->guidance == ON) {
        if (ctx->inputs[0]->w != ctx->inputs[1]->w ||
            ctx->inputs[0]->h != ctx->inputs[1]->h) {
            av_log(ctx, AV_LOG_ERROR, "Width and height of input videos must be same.\n");
            return AVERROR(EINVAL);
        }
    }

    outlink->w = w = mainlink->w;
    outlink->h = h = mainlink->h;
    outlink->time_base = mainlink->time_base;
    outlink->sample_aspect_ratio = mainlink->sample_aspect_ratio;
    ol->frame_rate = il->frame_rate;

    s->I      = av_calloc(w * h, sizeof(*s->I));
    s->II     = av_calloc(w * h, product_size);

    s->A      = av_calloc(w * h, sizeof(*s->A));
    s->B      = av_calloc(w * h, sizeof(*s->B));
    s->box_tmp = av_calloc(w * h, FFMAX(sizeof(float), product_size));

    if (!s->I || !s->II || !s->A || !s->B || !s->box_tmp)
        return AVERROR(ENOMEM);

    if (s->guidance == OFF)
        return 0;

    s->P      = av_calloc(w * h, sizeof(*s->P));
    s->IP     = av_calloc(w * h, product_size);
    if (!s->P || !s->IP)
        return AVERROR(ENOMEM);

    if ((ret = ff_framesync_init(&s->fs, ctx, 2)) < 0)
        return ret;

    outlink->time_base = s->fs.time_base;

    in = s->fs.in;
    in[0].time_base = mainlink->time_base;
    in[1].time_base = ctx->inputs[1]->time_base;
    in[0].sync   = 2;
    in[0].before = EXT_INFINITY;
    in[0].after  = EXT_INFINITY;
    in[1].sync   = 1;
    in[1].before = EXT_INFINITY;
    in[1].after  = EXT_INFINITY;
    s->fs.opaque   = s;
    s->fs.on_event = process_frame;

    return ff_framesync_configure(&s->fs);
}

static int activate(AVFilterContext *ctx)
{
    GuidedContext *s = ctx->priv;
    AVFilterLink *outlink = ctx->outputs[0];
    AVFilterLink *inlink = ctx->inputs[0];
    AVFrame *frame = NULL;
    AVFrame *out = NULL;
    int ret, status;
    int64_t pts;
    if (s->guidance)
        return ff_framesync_activate(&s->fs);

    FF_FILTER_FORWARD_STATUS_BACK(outlink, inlink);

    if ((ret = ff_inlink_consume_frame(inlink, &frame)) > 0) {
        if (ctx->is_disabled)
            return ff_filter_frame(outlink, frame);

        ret = filter_frame(ctx, &out, frame, frame);
        av_frame_free(&frame);
        if (ret < 0)
            return ret;
        ret = ff_filter_frame(outlink, out);
    }
    if (ret < 0)
        return ret;
    if (ff_inlink_acknowledge_status(inlink, &status, &pts)) {
        ff_outlink_set_status(outlink, status, pts);
        return 0;
    }
    if (ff_outlink_frame_wanted(outlink))
        ff_inlink_request_frame(inlink);
    return 0;
}

static av_cold int init(AVFilterContext *ctx)
{
    GuidedContext *s = ctx->priv;
    AVFilterPad pad = { 0 };
    int ret;

    pad.type         = AVMEDIA_TYPE_VIDEO;
    pad.name         = "source";
    pad.config_props = config_input;

    if ((ret = ff_append_inpad(ctx, &pad)) < 0)
        return ret;

    if (s->guidance == ON) {
        pad.type         = AVMEDIA_TYPE_VIDEO;
        pad.name         = "guidance";
        pad.config_props = NULL;

        if ((ret = ff_append_inpad(ctx, &pad)) < 0)
            return ret;
    }

    return 0;
}

static av_cold void uninit(AVFilterContext *ctx)
{
    GuidedContext *s = ctx->priv;
    if (s->guidance == ON)
        ff_framesync_uninit(&s->fs);

    av_freep(&s->I);
    av_freep(&s->II);
    av_freep(&s->P);
    av_freep(&s->IP);
    av_freep(&s->A);
    av_freep(&s->B);
    av_freep(&s->box_tmp);

    return;
}

static const AVFilterPad guided_outputs[] = {
    {
        .name = "default",
        .type = AVMEDIA_TYPE_VIDEO,
        .config_props  = config_output,
    },
};

const FFFilter ff_vf_guided = {
    .p.name          = "guided",
    .p.description   = NULL_IF_CONFIG_SMALL("Apply Guided filter."),
    .p.priv_class    = &guided_class,
    .p.inputs        = NULL,
    .p.flags         = AVFILTER_FLAG_DYNAMIC_INPUTS | AVFILTER_FLAG_SLICE_THREADS |
                       AVFILTER_FLAG_SUPPORT_TIMELINE_INTERNAL,
    .init            = init,
    .uninit          = uninit,
    .priv_size       = sizeof(GuidedContext),
    .activate        = activate,
    FILTER_OUTPUTS(guided_outputs),
    FILTER_PIXFMTS_ARRAY(pix_fmts),
    .process_command = ff_filter_process_command,
};
