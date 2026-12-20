/*
 * Copyright (C) 2024      Niklas Haas
 * Copyright (C) 2003-2011 Michael Niedermayer <michaelni@gmx.at>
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

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include <stdarg.h>
#include <signal.h>

#undef HAVE_AV_CONFIG_H
#include "libavutil/cpu.h"
#include "libavutil/avstring.h"
#include "libavutil/bprint.h"
#include "libavutil/imgutils.h"
#include "libavutil/intreadwrite.h"
#include "libavutil/mem.h"
#include "libavutil/parseutils.h"
#include "libavutil/pixdesc.h"
#include "libavutil/lfg.h"
#include "libavutil/md5.h"
#include "libavutil/sfc64.h"
#include "libavutil/slicethread.h"
#include "libavutil/thread.h"
#include "libavutil/threadmessage.h"
#include "libavutil/frame.h"
#include "libavutil/opt.h"
#include "libavutil/time.h"
#include "libavutil/pixfmt.h"
#include "libavutil/avassert.h"
#include "libavutil/macros.h"
#include "libavutil/hwcontext.h"

#include "libswscale/swscale.h"
#include "libswscale/format.h"
#include "libswscale/swscale_internal.h"

#define IMPL_NEW    0
#define IMPL_LEGACY 1

/* Settings used for auxiliary conversions */
enum {
    AUX_BACKENDS = SWS_BACKEND_ALL,
    AUX_FLAGS    = SWS_BILINEAR | SWS_BITEXACT | SWS_ACCURATE_RND,
};

struct options {
    enum AVPixelFormat src_fmt;
    enum AVPixelFormat dst_fmt;
    double prob;
    int w, h;
    int dst_w;
    int dst_h;
    int threads;
    int runners;
    int iters;
    int bench;
    int flags;
    int dither;
    int scaler;
    int scaler_sub;
    int align_src;
    int align_dst;
    int api;
    int pretty;
    int backends;
    int coverage;
    int scaler_params;
};

struct mode {
    SwsFlags flags;
    SwsDither dither;
    SwsScaler scaler;
    SwsScaler scaler_sub;
};

struct test_results {
    float ssim[4];
    float loss;
    int64_t time;
    int iters;
};

struct runner {
    /* reused between tests for efficiency */
    SwsContext *sws_ref_src;
    SwsContext *sws_src_dst;
    SwsContext *sws_dst_out;
    AVFrame *src;
    AVFrame *hw_src;
};

struct test_case {
    enum AVPixelFormat src_fmt;
    enum AVPixelFormat dst_fmt;
    int dst_w, dst_h;
    struct mode mode;
    int has_ref;
    struct test_results ref_r;
};

const SwsFlags flags[] = {
    0, // test defaults
    SWS_FAST_BILINEAR,
    SWS_BILINEAR,
    SWS_BICUBIC,
    SWS_X | SWS_BITEXACT,
    SWS_POINT,
    SWS_AREA | SWS_ACCURATE_RND,
    SWS_BICUBIC | SWS_FULL_CHR_H_INT | SWS_FULL_CHR_H_INP,
};

static struct {
    FFSFC64 prng_state;

    AVBufferRef *hw_device_ctx;
    AVHWFramesConstraints *hw_device_constr;

    AVMutex speedup_lock;
    double speedup_logavg;
    double speedup_min;
    double speedup_max;
    int speedup_count;

    int coverage_total;
    int coverage_supported;
    struct AVMD5 *coverage_md5;

    struct runner *runners;
    AVFrame *ref;
    FILE *fp;

    /* Tests waiting for a runner, if running concurrently */
    AVThreadMessageQueue *queue;
} state = {
    .speedup_lock = AV_MUTEX_INITIALIZER,
    .speedup_min  = 1e10,
};

static const char *speedup_color(double ratio)
{
    return ratio > 10.00 ? "\033[1;94m" : /* bold blue */
           ratio >  2.00 ? "\033[1;32m" : /* bold green */
           ratio >  1.02 ? "\033[32m"   : /* green */
           ratio >  0.98 ? ""           : /* default */
           ratio >  0.90 ? "\033[33m"   : /* yellow */
           ratio >  0.75 ? "\033[31m"   : /* red */
            "\033[1;31m";  /* bold red */
}

static void exit_handler(int sig)
{
    if (state.speedup_count) {
        double ratio = exp(state.speedup_logavg / state.speedup_count);
        fprintf(stderr, "Overall speedup=%.3fx %s%s\033[0m, min=%.3fx max=%.3fx\n", ratio,
                speedup_color(ratio), ratio >= 1.0 ? "faster" : "slower",
                state.speedup_min, state.speedup_max);
    }

    exit(sig);
}

/* Estimate luma variance assuming uniform dither noise distribution */
static float estimate_quantization_noise(enum AVPixelFormat fmt)
{
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(fmt);
    float variance = 1.0 / 12;
    if (desc->comp[0].depth < 8) {
        /* Extra headroom for very low bit depth output */
        variance *= (8 - desc->comp[0].depth);
    }

    if (desc->flags & AV_PIX_FMT_FLAG_FLOAT) {
        return 0.0;
    } else if (desc->flags & AV_PIX_FMT_FLAG_RGB) {
        const float r = 0.299 / (1 << desc->comp[0].depth);
        const float g = 0.587 / (1 << desc->comp[1].depth);
        const float b = 0.114 / (1 << desc->comp[2].depth);
        return (r * r + g * g + b * b) * variance;
    } else {
        const float y = 1.0 / (1 << desc->comp[0].depth);
        return y * y * variance;
    }
}

static int fmt_comps(enum AVPixelFormat fmt)
{
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(fmt);
    int comps = desc->nb_components >= 3 ? 0x7 : 0x1;
    if (desc->flags & AV_PIX_FMT_FLAG_ALPHA)
        comps |= 0x8;
    return comps;
}

static void get_ssim(float ssim[4], const AVFrame *out, const AVFrame *ref, int comps)
{
    av_assert1(out->format == AV_PIX_FMT_YUVA444P);
    av_assert1(ref->format == out->format);
    av_assert1(ref->width == out->width && ref->height == out->height);

    for (int p = 0; p < 4; p++) {
        const int stride_a = out->linesize[p];
        const int stride_b = ref->linesize[p];
        const int w = out->width;
        const int h = out->height;

        const int is_chroma = p == 1 || p == 2;
        const uint8_t def = is_chroma ? 128 : 0xFF;
        const int has_ref = comps & (1 << p);
        double sum = 0;
        int count = 0;

        /* 4x4 SSIM */
        for (int y = 0; y < (h & ~3); y += 4) {
            for (int x = 0; x < (w & ~3); x += 4) {
                const float c1 = .01 * .01 * 255 * 255 * 64;
                const float c2 = .03 * .03 * 255 * 255 * 64 * 63;
                int s1 = 0, s2 = 0, ss = 0, s12 = 0, var, covar;

                for (int yy = 0; yy < 4; yy++) {
                    for (int xx = 0; xx < 4; xx++) {
                        int a = out->data[p][(y + yy) * stride_a + x + xx];
                        int b = has_ref ? ref->data[p][(y + yy) * stride_b + x + xx] : def;
                        s1  += a;
                        s2  += b;
                        ss  += a * a + b * b;
                        s12 += a * b;
                    }
                }

                var = ss * 64 - s1 * s1 - s2 * s2;
                covar = s12 * 64 - s1 * s2;
                sum += (2 * s1 * s2 + c1) * (2 * covar + c2) /
                       ((s1 * s1 + s2 * s2 + c1) * (var + c2));
                count++;
            }
        }

        ssim[p] = count ? sum / count : 0.0;
    }
}

static float get_loss(const float ssim[4])
{
    const float weights[3] = { 0.8, 0.1, 0.1 }; /* tuned for Y'CbCr */

    float sum = 0;
    for (int i = 0; i < 3; i++)
        sum += weights[i] * ssim[i];
    sum *= ssim[3]; /* ensure alpha errors get caught */

    return 1.0 - sum;
}

static void unref_buffers(AVFrame *frame)
{
    for (int i = 0; i < FF_ARRAY_ELEMS(frame->buf); i++) {
        if (!frame->buf[i])
            break;
        av_buffer_unref(&frame->buf[i]);
    }

    memset(frame->data, 0, sizeof(frame->data));
    memset(frame->linesize, 0, sizeof(frame->linesize));
}

/* A negative alignment allocates a vertically flipped (negative stride) frame */
static int get_buffer(AVFrame *frame, int align)
{
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(frame->format);
    int ret = av_frame_get_buffer(frame, FFABS(align));
    if (ret < 0 || align >= 0)
        return ret;

    const int nb_planes = av_pix_fmt_count_planes(frame->format);
    for (int p = 0; p < nb_planes; p++) {
        const int is_chroma = p == 1 || p == 2;
        const int h = is_chroma ? AV_CEIL_RSHIFT(frame->height, desc->log2_chroma_h)
                                : frame->height;
        frame->data[p] += (h - 1) * frame->linesize[p];
        frame->linesize[p] = -frame->linesize[p];
    }

    return 0;
}

static int checked_sws_scale_frame(SwsContext *c, AVFrame *dst, const AVFrame *src)
{
    int ret = sws_scale_frame(c, dst, src);
    if (ret < 0) {
        av_log(NULL, AV_LOG_ERROR, "Failed %s ---> %s\n",
               av_get_pix_fmt_name(src->format), av_get_pix_fmt_name(dst->format));
    }
    return ret;
}

static int scale_new(struct runner *runner, AVFrame *dst, const AVFrame *src,
                     const struct mode *mode, const struct options *opts,
                     int64_t *out_time)
{
    SwsContext *sws_src_dst = runner->sws_src_dst;
    sws_src_dst->flags      = mode->flags;
    sws_src_dst->dither     = mode->dither;
    sws_src_dst->scaler     = mode->scaler;
    sws_src_dst->scaler_sub = mode->scaler_sub;
    sws_src_dst->threads    = opts->threads;
    sws_src_dst->backends   = opts->backends;

    int ret = sws_frame_setup(sws_src_dst, dst, src);
    if (ret < 0) {
        av_log(NULL, AV_LOG_ERROR, "Failed to setup %s ---> %s\n",
               av_get_pix_fmt_name(src->format), av_get_pix_fmt_name(dst->format));
        return ret;
    }

    int64_t time = av_gettime_relative();
    for (int i = 0; ret >= 0 && i < opts->iters; i++) {
        unref_buffers(dst);
        if (opts->align_dst) {
            ret = get_buffer(dst, opts->align_dst);
            if (ret < 0)
                return ret;
        }

        ret = checked_sws_scale_frame(sws_src_dst, dst, src);
    }
    *out_time = av_gettime_relative() - time;

    return ret;
}

static int scale_legacy(AVFrame *dst, const AVFrame *src,
                        const struct mode *mode, const struct options *opts,
                        int64_t *out_time)
{
    SwsContext *sws_legacy;
    int ret;

    sws_legacy = sws_alloc_context();
    if (!sws_legacy)
        return -1;

    sws_legacy->src_w      = src->width;
    sws_legacy->src_h      = src->height;
    sws_legacy->src_format = src->format;
    sws_legacy->dst_w      = dst->width;
    sws_legacy->dst_h      = dst->height;
    sws_legacy->dst_format = dst->format;
    sws_legacy->flags      = mode->flags;
    sws_legacy->dither     = mode->dither;
    sws_legacy->scaler     = mode->scaler;
    sws_legacy->scaler_sub = mode->scaler_sub;
    sws_legacy->threads    = opts->threads;

    av_frame_unref(dst);
    dst->width  = sws_legacy->dst_w;
    dst->height = sws_legacy->dst_h;
    dst->format = sws_legacy->dst_format;
    ret = get_buffer(dst, opts->align_dst);
    if (ret < 0)
        goto error;

    ret = sws_init_context(sws_legacy, NULL, NULL);
    if (ret < 0)
        goto error;

    int64_t time = av_gettime_relative();
    for (int i = 0; ret >= 0 && i < opts->iters; i++)
        ret = checked_sws_scale_frame(sws_legacy, dst, src);
    *out_time = av_gettime_relative() - time;

error:
    sws_freeContext(sws_legacy);
    return ret;
}

static int alloc_hw_frame(AVFrame **frame, const AVFrame *sw)
{
    AVBufferRef *ref = av_hwframe_ctx_alloc(state.hw_device_ctx);
    if (!ref)
        return AVERROR(ENOMEM);

    AVHWFramesContext *ctx = (AVHWFramesContext *)ref->data;
    ctx->format    = AV_PIX_FMT_VULKAN;
    ctx->sw_format = sw->format;
    ctx->width     = sw->width;
    ctx->height    = sw->height;

    int ret = av_hwframe_ctx_init(ref);
    if (ret < 0) {
        if (ret != AVERROR(ENOTSUP))
            av_log(NULL, AV_LOG_ERROR, "Failed to create HW frames context: %s\n",
                   av_err2str(ret));
        goto end;
    }

    *frame = av_frame_alloc();
    if (!*frame) {
        ret = AVERROR(ENOMEM);
        goto end;
    }

    ret = av_hwframe_get_buffer(ref, *frame, 0);
    if (ret < 0) {
        av_log(NULL, AV_LOG_ERROR, "Failed to allocate HW frame: %s\n",
               av_err2str(ret));
        av_frame_free(frame);
    }

end:
    av_buffer_unref(&ref);
    return ret;
}

static int scale_hw(struct runner *runner, AVFrame *dst, const AVFrame *src,
                    const struct mode *mode, const struct options *opts,
                    int64_t *out_time)
{
    SwsContext *sws_hw = NULL;
    AVFrame *out_f = NULL;
    int ret;

    sws_hw = sws_alloc_context();
    if (!sws_hw) {
        ret = AVERROR(ENOMEM);
        goto error;
    }

    sws_hw->flags      = mode->flags;
    sws_hw->dither     = mode->dither;
    sws_hw->scaler     = mode->scaler;
    sws_hw->scaler_sub = mode->scaler_sub;
    sws_hw->threads    = opts->threads;
    sws_hw->backends   = opts->backends;

    if (!runner->hw_src) {
        ret = alloc_hw_frame(&runner->hw_src, src);
        if (ret < 0)
            goto error;

        ret = av_hwframe_transfer_data(runner->hw_src, src, 0);
        if (ret < 0) {
            av_log(NULL, AV_LOG_ERROR, "Failed to upload HW frame\n");
            av_frame_free(&runner->hw_src);
            goto error;
        }
    }

    ret = alloc_hw_frame(&out_f, dst);
    if (ret < 0)
        goto error;

    int64_t time = av_gettime_relative();
    for (int i = 0; ret >= 0 && i < opts->iters; i++) {
        ret = checked_sws_scale_frame(sws_hw, out_f, runner->hw_src);
        if (ret < 0)
            goto error;
    }
    *out_time = av_gettime_relative() - time;

    ret = av_frame_get_buffer(dst, 0);
    if (ret < 0)
        goto error;

    ret = av_hwframe_transfer_data(dst, out_f, 0);
    if (ret < 0) {
        av_log(NULL, AV_LOG_ERROR, "Failed to download HW frame\n");
        goto error;
    }

    ret = 0;

error:
    av_frame_free(&out_f);
    sws_free_context(&sws_hw);
    return ret;
}

static void print_test_params(AVBPrint *bp,
                              const AVFrame *src, const AVFrame *dst,
                              const struct mode *mode, const struct options *opts)
{
    av_bprintf(bp,
               "%-*s %*dx%*d -> %-*s %*dx%*d, flags=0x%0*x dither=%u scaler=%d/%d",
               opts->pretty ? 14 : 0, av_get_pix_fmt_name(src->format),
               opts->pretty ?  4 : 0, src->width,
               opts->pretty ?  4 : 0, src->height,
               opts->pretty ? 14 : 0, av_get_pix_fmt_name(dst->format),
               opts->pretty ?  4 : 0, dst->width,
               opts->pretty ?  4 : 0, dst->height,
               opts->pretty ?  8 : 0, mode->flags,
               mode->dither,
               mode->scaler,
               mode->scaler_sub);
}

static void print_results(const AVFrame *ref, const AVFrame *src, const AVFrame *dst,
                          int dst_w, int dst_h,
                          const struct mode *mode, const struct options *opts,
                          const struct test_results *r,
                          const struct test_results *ref_r,
                          float expected_loss)
{
    AVBPrint bprint, *bp = &bprint;
    av_bprint_init(bp, 0, AV_BPRINT_SIZE_AUTOMATIC);

    if (av_log_get_level() >= AV_LOG_INFO) {
        print_test_params(bp, src, dst, mode, opts);

        if (!opts->bench || !ref_r) {
            av_bprintf(bp, ", SSIM={Y=%f U=%f V=%f A=%f} loss=%e",
                       r->ssim[0], r->ssim[1], r->ssim[2], r->ssim[3],
                       r->loss);
            if (ref_r)
                av_bprintf(bp, " (ref=%e)", ref_r->loss);
        }

        if (opts->bench) {
            av_bprintf(bp, ", time=%*"PRId64"/%u us",
                       opts->pretty ? 7 : 0, r->time, opts->iters);
            if (ref_r) {
                double ratio = ((double) ref_r->time / ref_r->iters)
                             / ((double) r->time / opts->iters);
                if (FFMIN(r->time, ref_r->time) > 100 /* don't pollute stats with low precision */) {
                    ff_mutex_lock(&state.speedup_lock);
                    state.speedup_min = FFMIN(state.speedup_min, ratio);
                    state.speedup_max = FFMAX(state.speedup_max, ratio);
                    state.speedup_logavg += log(ratio);
                    state.speedup_count++;
                    ff_mutex_unlock(&state.speedup_lock);
                }

                av_bprintf(bp, " (ref=%*"PRId64"/%u us), speedup=%*.3fx %s%s\033[0m",
                           opts->pretty ? 7 : 0, ref_r->time, ref_r->iters,
                           opts->pretty ? 6 : 0, ratio,
                           speedup_color(ratio), ratio >= 1.0 ? "faster" : "slower");
            }
        }
        av_bprintf(bp, "\n");

        if (av_bprint_is_complete(bp)) {
            fputs(bp->str, stdout);
            fflush(stdout);
        }
    }

    if (r->loss - expected_loss > 1e-4 && dst_w >= ref->width && dst_h >= ref->height) {
        const int bad = r->loss - expected_loss > 1e-2;
        const int level = bad ? AV_LOG_ERROR : AV_LOG_WARNING;
        const char *worse_str = bad ? "WORSE" : "worse";
        av_bprint_clear(bp);
        if (bad) {
            print_test_params(bp, src, dst, mode, opts);
            av_bprintf(bp, "\n");
        }
        av_bprintf(bp, "  loss %e is %s by %e, expected loss %e\n",
                   r->loss, worse_str, r->loss - expected_loss, expected_loss);
        if (av_bprint_is_complete(bp))
            av_log(NULL, level, "%s", bp->str);
    }

    if (ref_r && r->loss - ref_r->loss > 1e-4) {
        /**
         * The new scaling code does not (yet) perform error diffusion for
         * low bit depth output, which impacts the SSIM score slightly for
         * very low bit-depth formats (e.g. monow, monob). Since this is an
         * expected result, drop the badness from an error to a warning for
         * such cases. This can be removed again once error diffusion is
         * implemented in the new ops code.
         */
        const int dst_bits = av_pix_fmt_desc_get(dst->format)->comp[0].depth;
        const int bad = r->loss - ref_r->loss > 1e-2 && dst_bits > 1;
        const int level = bad ? AV_LOG_ERROR : AV_LOG_WARNING;
        const char *worse_str = bad ? "WORSE" : "worse";
        av_bprint_clear(bp);
        if (bad) {
            print_test_params(bp, src, dst, mode, opts);
            av_bprintf(bp, "\n");
        }
        av_bprintf(bp, "  loss %e is %s by %e, ref loss %e SSIM={Y=%f U=%f V=%f A=%f}\n",
                   r->loss, worse_str, r->loss - ref_r->loss, ref_r->loss,
                   ref_r->ssim[0], ref_r->ssim[1], ref_r->ssim[2], ref_r->ssim[3]);
        if (av_bprint_is_complete(bp))
            av_log(NULL, level, "%s", bp->str);
    }
}

static int init_frame(AVFrame **pframe, const AVFrame *ref,
                      int width, int height, enum AVPixelFormat format)
{
    AVFrame *frame = av_frame_alloc();
    if (!frame)
        return AVERROR(ENOMEM);
    av_frame_copy_props(frame, ref);
    frame->width  = width;
    frame->height = height;
    frame->format = format;
    *pframe = frame;
    return 0;
}

static const char *backend_name(SwsBackend backend)
{
    switch (backend) {
    case SWS_BACKEND_LEGACY:  return "legacy";
    case SWS_BACKEND_C:       return "c";
    case SWS_BACKEND_MEMCPY:  return "memcpy";
    case SWS_BACKEND_X86:     return "x86";
    case SWS_BACKEND_AARCH64: return "aarch64";
    case SWS_BACKEND_SPIRV:   return "spirv";
    default:                  return "unknown";
    }
}

static void describe_passes(AVBPrint *bp, const SwsGraph *graph)
{
    if (graph->noop) {
        av_bprintf(bp, "noop");
        return;
    }

    for (int i = 0; i < graph->num_passes; i++) {
        const SwsPass *pass = graph->passes[i];
        av_bprintf(bp, "%s%s", i ? ", " : "", backend_name(pass->backend));
        if (pass->cpu_flags)
            av_bprintf(bp, "/0x%x", pass->cpu_flags);
    }
}

static void print_coverage_result(const AVFrame *src, const AVFrame *dst,
                                  const struct mode *mode,
                                  const struct options *opts,
                                  const SwsGraph *graph)
{
    AVBPrint bp;

    av_bprint_init(&bp, 0, AV_BPRINT_SIZE_AUTOMATIC);
    print_test_params(&bp, src, dst, mode, opts);
    av_bprintf(&bp, ", ");
    if (graph) {
        describe_passes(&bp, graph);
    } else {
        av_bprintf(&bp, "unsupported");
    }
    av_bprintf(&bp, "\n");

    av_md5_update(state.coverage_md5, (const uint8_t *) bp.str, strlen(bp.str));

    if (av_log_get_level() >= AV_LOG_INFO) {
        fputs(bp.str, stdout);
        fflush(stdout);
    }
}

/* Sets up the src -> dst conversion without running it, and records whether
 * the selected backends support it and which passes they use */
static int check_coverage(struct runner *runner, const struct test_case *t,
                          const struct mode *mode, const struct options *opts)
{
    const AVFrame *ref = state.ref;
    SwsContext *sws_src_dst = runner->sws_src_dst;
    AVFrame *src = NULL;
    AVFrame *dst = NULL;
    const SwsGraph *graph = NULL;
    int ret;

    ret = init_frame(&src, ref, ref->width, ref->height, t->src_fmt);
    if (ret < 0)
        goto error;
    ret = init_frame(&dst, ref, t->dst_w, t->dst_h, t->dst_fmt);
    if (ret < 0)
        goto error;

    sws_src_dst->flags      = mode->flags;
    sws_src_dst->dither     = mode->dither;
    sws_src_dst->scaler     = mode->scaler;
    sws_src_dst->scaler_sub = mode->scaler_sub;
    sws_src_dst->threads    = opts->threads;
    sws_src_dst->backends   = opts->backends;

    ret = sws_frame_setup(sws_src_dst, dst, src);
    if (ret < 0 && ret != AVERROR(ENOTSUP))
        goto error;

    state.coverage_total++;
    if (ret >= 0) {
        graph = sws_internal(sws_src_dst)->graph[0];
        state.coverage_supported++;
    }

    print_coverage_result(src, dst, mode, opts, graph);

    ret = 0;

error:
    av_frame_free(&src);
    av_frame_free(&dst);
    return ret;
}

static const SwsFlags coverage_flags[] = {
    0,
    SWS_ACCURATE_RND,
    SWS_BITEXACT,
    SWS_ACCURATE_RND | SWS_BITEXACT,
};

static int run_coverage(struct runner *runner, const struct test_case *t,
                        const struct options *opts)
{
    if (opts->flags >= 0)
        return check_coverage(runner, t, &t->mode, opts);

    for (int i = 0; i < FF_ARRAY_ELEMS(coverage_flags); i++) {
        struct mode flags_mode = t->mode;
        flags_mode.flags |= coverage_flags[i];
        int ret = check_coverage(runner, t, &flags_mode, opts);
        if (ret < 0)
            return ret;
    }

    return 0;
}

static void print_coverage_summary(void)
{
    uint8_t md5[16];

    av_md5_final(state.coverage_md5, md5);
    for (int i = 0; i < sizeof(md5); i++)
        printf("%02x", md5[i]);
    printf(" %d/%d\n", state.coverage_supported, state.coverage_total);
}

/* Runs a series of ref -> src -> dst -> out, and compares out vs ref */
static int run_test(struct runner *runner, const struct test_case *t,
                    const struct options *opts)
{
    const AVFrame *ref = state.ref;
    const struct test_results *ref_r = t->has_ref ? &t->ref_r : NULL;
    AVFrame *src = runner->src;
    AVFrame *dst = NULL, *out = NULL;
    const int comps = fmt_comps(t->src_fmt) & fmt_comps(t->dst_fmt);
    int ret;

    /* Estimate the expected amount of loss from bit depth reduction */
    const float c1 = 0.01 * 0.01; /* stabilization constant */
    const float ref_var = 1.0 / 12.0; /* uniformly distributed signal */
    const float src_var = estimate_quantization_noise(t->src_fmt);
    const float dst_var = estimate_quantization_noise(t->dst_fmt);
    const float out_var = estimate_quantization_noise(ref->format);
    const float total_var = src_var + dst_var + out_var;
    const float ssim_luma = (2 * ref_var + c1) / (2 * ref_var + total_var + c1);
    const float ssim_expected[4] = { ssim_luma, 1, 1, 1 }; /* for simplicity */
    const float expected_loss = get_loss(ssim_expected);

    struct test_results r = { 0 };

    if (!src || src->format != t->src_fmt) {
        av_frame_free(&runner->src);
        av_frame_free(&runner->hw_src);
        ret = init_frame(&src, ref, ref->width, ref->height, t->src_fmt);
        if (ret < 0)
            goto error;
        if (opts->align_src) {
            ret = get_buffer(src, opts->align_src);
            if (ret < 0) {
                av_frame_free(&src);
                goto error;
            }
        }

        ret = checked_sws_scale_frame(runner->sws_ref_src, src, ref);
        if (ret < 0) {
            av_frame_free(&src);
            goto error;
        }
        runner->src = src;
    }

    ret = init_frame(&dst, ref, t->dst_w, t->dst_h, t->dst_fmt);
    if (ret < 0)
        goto error;

    ret = (opts->api == IMPL_LEGACY) ? scale_legacy(dst, src, &t->mode, opts, &r.time)
        : state.hw_device_ctx        ? scale_hw(runner, dst, src, &t->mode, opts, &r.time)
        :                              scale_new(runner, dst, src, &t->mode, opts, &r.time);
    if (ret < 0) {
        if (ret == AVERROR(ENOTSUP))
            ret = 0;
        goto error;
    }

    ret = init_frame(&out, ref, ref->width, ref->height, ref->format);
    if (ret < 0)
        goto error;

    ret = checked_sws_scale_frame(runner->sws_dst_out, out, dst);
    if (ret < 0)
        goto error;

    get_ssim(r.ssim, out, ref, comps);

    if (opts->api == IMPL_LEGACY) {
        /* Legacy swscale does not perform bit accurate upconversions of low
         * bit depth RGB. This artificially improves the SSIM score because the
         * resulting error deletes some of the input dither noise. This gives
         * it an unfair advantage when compared against a bit exact reference.
         * Work around this by ensuring that the resulting SSIM score is not
         * higher than it theoretically "should" be. */
        if (src_var > dst_var) {
            const float src_loss = (2 * ref_var + c1) / (2 * ref_var + src_var + c1);
            r.ssim[0] = FFMIN(r.ssim[0], src_loss);
        }
    }

    r.loss = get_loss(r.ssim);
    if ((opts->api != IMPL_LEGACY) && r.loss - expected_loss > 1e-2 && t->dst_w >= ref->width && t->dst_h >= ref->height) {
        ret = -1;
        goto bad_loss;
    }

    if (ref_r && r.loss - ref_r->loss > 1e-2) {
        ret = -1;
        goto bad_loss;
    }

    ret = 0; /* fall through */

bad_loss:
    print_results(ref, src, dst,
                  t->dst_w, t->dst_h,
                  &t->mode, opts,
                  &r, ref_r,
                  expected_loss);

 error:
    av_frame_free(&dst);
    av_frame_free(&out);
    return ret;
}

static inline int fmt_is_subsampled(enum AVPixelFormat fmt)
{
    return av_pix_fmt_desc_get(fmt)->log2_chroma_w != 0 ||
           av_pix_fmt_desc_get(fmt)->log2_chroma_h != 0;
}

static inline int fmt_is_supported_by_hw(enum AVPixelFormat fmt)
{
    /* Semi-planar formats are only supported by the legacy path, which
     * does not support hardware frames. */
    if (fmt == AV_PIX_FMT_NV24 || fmt == AV_PIX_FMT_P410 ||
        fmt == AV_PIX_FMT_P412 || fmt == AV_PIX_FMT_P416)
        return 0;
    for (int i = 0;
         state.hw_device_constr->valid_sw_formats[i] != AV_PIX_FMT_NONE; i++) {
        if (state.hw_device_constr->valid_sw_formats[i] == fmt)
            return 1;
    }
    return 0;
}

static inline int fmt_disabled(const struct options *opts, enum AVPixelFormat fmt)
{
    const int scaler_sub = opts->scaler_sub ? opts->scaler_sub : opts->scaler;
    return (state.hw_device_constr && !fmt_is_supported_by_hw(fmt)) ||
           (scaler_sub < 0 && fmt_is_subsampled(fmt));
}

static inline int test_formats(const struct options *opts,
                               enum AVPixelFormat src, enum AVPixelFormat dst)
{
    /* Test auxiliary conversions */
    if (!ff_sws_test_pixfmt_backend(AUX_BACKENDS, src, 1) ||
        !ff_sws_test_pixfmt_backend(AUX_BACKENDS, dst, 0))
        return 0;

    /* Test main conversion */
    enum SwsBackend backend = opts->backends ? opts->backends : SWS_BACKEND_STABLE;
    if (opts->api == IMPL_LEGACY)
        backend = SWS_BACKEND_LEGACY; /* Legacy API forces legacy backend */
    return ff_sws_test_pixfmt_backend(backend, src, 0) &&
           ff_sws_test_pixfmt_backend(backend, dst, 1);
}

static int push_test(const struct test_case *t, const struct options *opts)
{
    if (state.queue)
        return av_thread_message_queue_send(state.queue, (void *) t, 0);
    if (opts->coverage)
        return run_coverage(&state.runners[0], t, opts);
    return run_test(&state.runners[0], t, opts);
}

static int run_self_tests(const struct options *opts)
{
    const int dst_w_values[] = { opts->w, opts->w - opts->w / 3, opts->w + opts->w / 3 };
    const int dst_h_values[] = { opts->h, opts->h - opts->h / 3, opts->h + opts->h / 3 };

    enum AVPixelFormat src_fmt, dst_fmt,
                       src_fmt_min = 0,
                       dst_fmt_min = 0,
                       src_fmt_max = AV_PIX_FMT_NB - 1,
                       dst_fmt_max = AV_PIX_FMT_NB - 1;

    int ret = 0;

    if (opts->src_fmt != AV_PIX_FMT_NONE)
        src_fmt_min = src_fmt_max = opts->src_fmt;
    if (opts->dst_fmt != AV_PIX_FMT_NONE)
        dst_fmt_min = dst_fmt_max = opts->dst_fmt;

    for (src_fmt = src_fmt_min; src_fmt <= src_fmt_max; src_fmt++) {
        if (fmt_disabled(opts, src_fmt))
            continue;
        for (dst_fmt = dst_fmt_min; dst_fmt <= dst_fmt_max; dst_fmt++) {
            if (fmt_disabled(opts, dst_fmt))
                continue;
            if (!test_formats(opts, src_fmt, dst_fmt))
                continue;
            for (int h = 0; h < FF_ARRAY_ELEMS(dst_h_values); h++) {
                for (int w = 0; w < FF_ARRAY_ELEMS(dst_w_values); w++) {
                    for (int f = 0; f < FF_ARRAY_ELEMS(flags); f++) {
                        struct mode mode = {
                            .flags      = opts->flags      >= 0 ? opts->flags      : flags[f],
                            .dither     = opts->dither     >= 0 ? opts->dither     : SWS_DITHER_AUTO,
                            .scaler     = opts->scaler     >= 0 ? opts->scaler     : SWS_SCALE_AUTO,
                            .scaler_sub = opts->scaler_sub >= 0 ? opts->scaler_sub : SWS_SCALE_AUTO,
                        };
                        int dst_w = (opts->dst_w >= 0) ? opts->dst_w : dst_w_values[w];
                        int dst_h = (opts->dst_h >= 0) ? opts->dst_h : dst_h_values[h];

                        if (opts->scaler > SWS_SCALE_AUTO && opts->w == dst_w && opts->h == dst_h)
                            continue;

                        if (ff_sfc64_get(&state.prng_state) <= UINT64_MAX * opts->prob) {
                            const struct test_case test = {
                                .src_fmt = src_fmt,
                                .dst_fmt = dst_fmt,
                                .dst_w   = dst_w,
                                .dst_h   = dst_h,
                                .mode    = mode,
                            };

                            ret = push_test(&test, opts);
                            if (ret < 0)
                                goto error;
                        }

                        if (opts->flags >= 0 || opts->scaler != SWS_SCALE_AUTO)
                            break;
                    }
                    if (opts->dst_w >= 0 || opts->dst_h >= 0)
                        break;
                    if (opts->scaler < 0)
                        break;
                }
                if (opts->dst_w >= 0 || opts->dst_h >= 0)
                    break;
                if (opts->scaler < 0)
                    break;
            }
        }
    }

    ret = 0;

error:
    return ret;
}

static int run_file_tests(const struct options *opts)
{
    const AVFrame *ref = state.ref;
    FILE *fp = state.fp;
    char buf[256];
    int ret = 0;

    for (int line = 1; fgets(buf, sizeof(buf), fp); line++) {
        char src_fmt_str[21], dst_fmt_str[21];
        enum AVPixelFormat src_fmt;
        enum AVPixelFormat dst_fmt;
        int sw, sh, dw, dh;
        struct test_results r = { 0 };
        struct mode mode;
        int n = 0;

        ret = sscanf(buf,
                     "%20s %dx%d -> %20s %dx%d, flags=0x%x dither=%u scaler=%u/%u, "
                     "SSIM={Y=%f U=%f V=%f A=%f} loss=%e%n",
                     src_fmt_str, &sw, &sh, dst_fmt_str, &dw, &dh,
                     &mode.flags, &mode.dither,
                     &mode.scaler, &mode.scaler_sub,
                     &r.ssim[0], &r.ssim[1], &r.ssim[2], &r.ssim[3],
                     &r.loss, &n);
        if (ret != 15) {
            av_log(NULL, AV_LOG_FATAL,
                   "Malformed reference file in line %d\n", line);
            goto error;
        }
        if (opts->bench) {
            ret = sscanf(buf + n,
                         ", time=%"PRId64"/%u us",
                         &r.time, &r.iters);
            if (ret != 2) {
                av_log(NULL, AV_LOG_FATAL,
                       "Missing benchmarks from reference file in line %d\n",
                       line);
                goto error;
            }
        }

        src_fmt = av_get_pix_fmt(src_fmt_str);
        dst_fmt = av_get_pix_fmt(dst_fmt_str);
        if (src_fmt == AV_PIX_FMT_NONE || dst_fmt == AV_PIX_FMT_NONE) {
            av_log(NULL, AV_LOG_FATAL,
                   "Unknown pixel formats (%s and/or %s) in line %d\n",
                   src_fmt_str, dst_fmt_str, line);
            goto error;
        }

        if (sw != ref->width || sh != ref->height) {
            av_log(NULL, AV_LOG_FATAL,
                   "Mismatching dimensions %dx%d (ref is %dx%d) in line %d\n",
                   sw, sh, ref->width, ref->height, line);
            goto error;
        }

        if (opts->src_fmt != AV_PIX_FMT_NONE && src_fmt != opts->src_fmt ||
            opts->dst_fmt != AV_PIX_FMT_NONE && dst_fmt != opts->dst_fmt)
            continue;

        const struct test_case test = {
            .src_fmt = src_fmt,
            .dst_fmt = dst_fmt,
            .dst_w   = dw,
            .dst_h   = dh,
            .mode    = mode,
            .has_ref = 1,
            .ref_r   = r,
        };

        ret = push_test(&test, opts);
        if (ret < 0)
            goto error;
    }

    ret = 0;

error:
    return ret;
}

static int runner_init(struct runner *runner)
{
    runner->sws_ref_src = sws_alloc_context();
    runner->sws_src_dst = sws_alloc_context();
    runner->sws_dst_out = sws_alloc_context();
    if (!runner->sws_ref_src || !runner->sws_src_dst || !runner->sws_dst_out)
        return AVERROR(ENOMEM);
    runner->sws_ref_src->flags = AUX_FLAGS;
    runner->sws_dst_out->flags = AUX_FLAGS;
    runner->sws_ref_src->backends = AUX_BACKENDS;
    runner->sws_dst_out->backends = AUX_BACKENDS;
    return 0;
}

static void runner_free(struct runner *runner)
{
    sws_free_context(&runner->sws_ref_src);
    sws_free_context(&runner->sws_src_dst);
    sws_free_context(&runner->sws_dst_out);
    av_frame_free(&runner->hw_src);
    av_frame_free(&runner->src);
}

static int run_tests(const struct options *opts)
{
    return state.fp ? run_file_tests(opts) : run_self_tests(opts);
}

static int run_producer(void *priv)
{
    const struct options *opts = priv;
    int ret = run_tests(opts);
    /* Let the runners finish all remaining tests */
    av_thread_message_queue_set_err_recv(state.queue, AVERROR_EOF);
    return ret;
}

static int run_runner(void *priv, int jobnr, int threadnr, int nb_jobs, int nb_threads)
{
    const struct options *opts = priv;
    struct runner *runner = &state.runners[jobnr];
    struct test_case test;

    while (!av_thread_message_queue_recv(state.queue, &test, 0)) {
        int ret = run_test(runner, &test, opts);
        if (ret < 0) {
            /* Stop the producer and all other runners */
            av_thread_message_queue_set_err_send(state.queue, ret);
            av_thread_message_queue_set_err_recv(state.queue, ret);
            av_thread_message_flush(state.queue);
            return ret;
        }
    }

    return 0;
}

static int init_ref(AVFrame *ref, const struct options *opts)
{
    SwsContext *ctx = sws_alloc_context();
    AVFrame *rgb = av_frame_alloc();
    AVLFG rand;
    int ret = -1;

    if (!ctx || !rgb)
        goto error;

    rgb->width  = opts->w > 32 ? opts->w / 12 : opts->w;
    rgb->height = opts->h > 32 ? opts->h / 12 : opts->h;
    rgb->format = AV_PIX_FMT_RGBA;
    ret = av_frame_get_buffer(rgb, 32);
    if (ret < 0)
        goto error;

    av_lfg_init(&rand, 1);
    for (int y = 0; y < rgb->height; y++) {
        for (int x = 0; x < rgb->width; x++) {
            for (int c = 0; c < 4; c++)
                rgb->data[0][y * rgb->linesize[0] + x * 4 + c] = av_lfg_get(&rand);
        }
    }

    ctx->flags = SWS_BILINEAR | SWS_BITEXACT | SWS_ACCURATE_RND;
    ret = checked_sws_scale_frame(ctx, ref, rgb);

error:
    sws_free_context(&ctx);
    av_frame_free(&rgb);
    return ret;
}

static int parse_size(struct options *opts, const char *str, char **pbuf)
{
    int ret = av_parse_video_size(&opts->w, &opts->h, str);
    if (ret < 0 && strchr(str, ':')) {
        av_freep(pbuf);
        char *buf = av_strdup(str);
        if (!buf)
            return AVERROR(ENOMEM);
        *pbuf = buf;
        char *saveptr = NULL;
        char *s = av_strtok(buf, ":", &saveptr);
        if (s) {
            ret = av_parse_video_size(&opts->w, &opts->h, s);
            if (ret >= 0) {
                s = av_strtok(NULL, ":", &saveptr);
                if (s) {
                    ret = av_parse_video_size(&opts->dst_w, &opts->dst_h, s);
                }
            }
        }
    }
    return ret;
}

/* Parses [threads][:runners] */
static int parse_threads(struct options *opts, const char *str)
{
    const char *sep = strchr(str, ':');
    const char *str_threads = sep == str ? NULL : str;
    const char *str_runners = sep ? sep + 1 : NULL;
    int threads = str_threads ? atoi(str_threads) : 1;
    int runners = str_runners ? atoi(str_runners) : 1;
    if (threads < 0 || runners < 0)
        return AVERROR(EINVAL);

    if (!runners) {
        runners = av_cpu_count();
        runners = FFMAX(runners, 1);
    }

    opts->threads = threads;
    opts->runners = runners;
    return 0;
}

static int parse_implementation(const char *str)
{
    if (!strcmp(str, "legacy"))
        return IMPL_LEGACY;
    if (!strcmp(str, "new"))
        return IMPL_NEW;
    return -1;
}

static int parse_options(int argc, char **argv, struct options *opts, FILE **fp)
{
    SwsContext *dummy = sws_alloc_context();
    char *buf = NULL;
    int ret;

    for (int i = 1; i < argc; i += 2) {
        if (!strcmp(argv[i], "-help") || !strcmp(argv[i], "--help")) {
            fprintf(stderr,
                    "swscale [options...]\n"
                    "   -help\n"
                    "       This text\n"
                    "   -ref <file>\n"
                    "       Uses file as reference to compare tests against. Tests that have become worse will contain the string worse or WORSE\n"
                    "   -p <number between 0.0 and 1.0>\n"
                    "       The proportion of tests or comparisons to perform.\n"
                    "       It is often convenient to perform a random subset\n"
                    "   -dst <pixfmt>\n"
                    "       Only test the specified destination pixel format\n"
                    "   -src <pixfmt>\n"
                    "       Only test the specified source pixel format\n"
                    "   -s <size>[:<size>]\n"
                    "       Set frame size (WxH or abbreviation)\n"
                    "       Optionally set destination frame size (after a ':' separator character).\n"
                    "   -bench <iters>\n"
                    "       Run benchmarks with the specified number of iterations. This mode also sets the frame size to 1920x1080 (unless -s is specified)\n"
                    "   -flags <flags>\n"
                    "       Test with a specific combination of flags\n"
                    "   -dither <mode>\n"
                    "       Test with a specific dither mode\n"
                    "   -backends <backends>\n"
                    "       Restrict to the given set of allowed swscale backends\n"
                    "   -scaler <algorithm>\n"
                    "       Test with a specified scaler algorithm\n"
                    "       If 'none', test only conversions that do not involve scaling\n"
                    "   -scaler_sub <algorithm>\n"
                    "       Test with a specified scaler algorithm for chroma planes\n"
                    "   -align_src <alignment>\n"
                    "       If nonzero, allocate source buffers with a custom stride alignment\n"
                    "       If negative, the buffers are also vertically flipped (negative stride)\n"
                    "   -align_dst <alignment>\n"
                    "       If nonzero, allocate destination buffers with a custom stride alignment\n"
                    "       If negative, the buffers are also vertically flipped (negative stride)\n"
                    "   -api <new or legacy>\n"
                    "       Use selected swscale API for the main conversion (default: new)\n"
                    "   -hw <device>\n"
                    "       Use Vulkan hardware acceleration on the specified device for the main conversion\n"
                    "       If 'default', use the default device, and skip all tests if none is available\n"
                    "   -threads [<threads>][:<runners>]\n"
                    "       Use the specified number of threads per conversion (default: 1)\n"
                    "       Optionally run multiple tests concurrently on <runners> threads (default: 1)\n"
                    "       A value of 0 picks the number of threads automatically\n"
                    "       Benchmark results may be skewed when using multiple runners\n"
                    "   -cpuflags <cpuflags>\n"
                    "       Uses the specified cpuflags in the tests\n"
                    "   -pretty <1 or 0>\n"
                    "       Align fields while printing results\n"
                    "   -coverage <1 or 0>\n"
                    "       Set up each conversion without running it, and print the backend and\n"
                    "       CPU flags of each of its passes. Also print a summary with how many\n"
                    "       conversions are supported and an MD5 of the per-conversion lines.\n"
                    "   -scaler_params <1 or 0>\n"
                    "       Run scaler parameter validation and YUV-to-RGB LUT bounds tests\n"
                    "   -v <level>\n"
                    "       Enable log verbosity at given level\n"
            );
            exit(0);
        }
        if (argv[i][0] != '-' || i + 1 == argc)
            goto bad_option;
        if (!strcmp(argv[i], "-ref")) {
            *fp = fopen(argv[i + 1], "r");
            if (!*fp) {
                fprintf(stderr, "could not open '%s'\n", argv[i + 1]);
                ret = AVERROR(errno);
                goto end;
            }
        } else if (!strcmp(argv[i], "-cpuflags")) {
            unsigned flags = av_get_cpu_flags();
            ret = av_parse_cpu_caps(&flags, argv[i + 1]);
            if (ret < 0) {
                fprintf(stderr, "invalid cpu flags %s\n", argv[i + 1]);
                goto end;
            }
            av_force_cpu_flags(flags);
        } else if (!strcmp(argv[i], "-src")) {
            opts->src_fmt = av_get_pix_fmt(argv[i + 1]);
            if (opts->src_fmt == AV_PIX_FMT_NONE) {
                fprintf(stderr, "invalid pixel format %s\n", argv[i + 1]);
                ret = AVERROR(EINVAL);
                goto end;
            }
        } else if (!strcmp(argv[i], "-dst")) {
            opts->dst_fmt = av_get_pix_fmt(argv[i + 1]);
            if (opts->dst_fmt == AV_PIX_FMT_NONE) {
                fprintf(stderr, "invalid pixel format %s\n", argv[i + 1]);
                ret = AVERROR(EINVAL);
                goto end;
            }
        } else if (!strcmp(argv[i], "-s")) {
            ret = parse_size(opts, argv[i + 1], &buf);
            if (ret < 0) {
                fprintf(stderr, "invalid frame size %s\n", argv[i + 1]);
                goto end;
            }
        } else if (!strcmp(argv[i], "-bench")) {
            int iters = atoi(argv[i + 1]);
            if (iters <= 0) {
                opts->bench = 0;
                opts->iters = 1;
            } else {
                opts->bench = 1;
                opts->iters = iters;
            }
        } else if (!strcmp(argv[i], "-flags")) {
            const AVOption *flags_opt = av_opt_find(dummy, "sws_flags", NULL, 0, 0);
            ret = av_opt_eval_flags(dummy, flags_opt, argv[i + 1], &opts->flags);
            if (ret < 0) {
                fprintf(stderr, "invalid flags %s\n", argv[i + 1]);
                goto end;
            }
        } else if (!strcmp(argv[i], "-backends")) {
            const AVOption *backends_opt = av_opt_find(dummy, "sws_backends", NULL, 0, 0);
            ret = av_opt_eval_flags(dummy, backends_opt, argv[i + 1], &opts->backends);
            if (ret < 0) {
                fprintf(stderr, "invalid backends %s\n", argv[i + 1]);
                goto end;
            }
        } else if (!strcmp(argv[i], "-dither")) {
            opts->dither = atoi(argv[i + 1]);
        } else if (!strcmp(argv[i], "-scaler") || !strcmp(argv[i], "-scaler_sub")) {
            int opt_is_scaler = !strcmp(argv[i], "-scaler");
            if (opt_is_scaler && !strcmp(argv[i + 1], "none")) {
                opts->scaler = -1;
                continue;
            }
            const AVOption *scaler_opt = av_opt_find(dummy, "scaler", NULL, 0, 0);
            ret = av_opt_eval_int(dummy, scaler_opt, argv[i + 1], opt_is_scaler ? &opts->scaler : &opts->scaler_sub);
            if (ret < 0) {
                fprintf(stderr, "invalid scaler algorithm %s\n", argv[i + 1]);
                goto end;
            }
        } else if (!strcmp(argv[i], "-align_src")) {
            opts->align_src = atoi(argv[i + 1]);
            const unsigned align = FFABSU(opts->align_src);
            if (align > INT_MAX || (align & (align - 1))) {
                fprintf(stderr, "invalid alignment %s\n", argv[i + 1]);
                return -1;
            }
        } else if (!strcmp(argv[i], "-align_dst")) {
            opts->align_dst = atoi(argv[i + 1]);
            const unsigned align = FFABSU(opts->align_dst);
            if (align > INT_MAX || (align & (align - 1))) {
                fprintf(stderr, "invalid alignment %s\n", argv[i + 1]);
                return -1;
            }
        } else if (!strcmp(argv[i], "-api")) {
            ret = parse_implementation(argv[i + 1]);
            if (ret < 0) {
                fprintf(stderr, "invalid api %s\n", argv[i + 1]);
                goto end;
            }
            opts->api = ret;
        } else if (!strcmp(argv[i], "-hw")) {
            const int hw_default = !strcmp(argv[i + 1], "default");
            ret = av_hwdevice_ctx_create(&state.hw_device_ctx,
                                         AV_HWDEVICE_TYPE_VULKAN,
                                         hw_default ? NULL : argv[i + 1], NULL, 0);
            if (ret < 0) {
                if (hw_default) {
                    fprintf(stderr, "No Vulkan device available, skipping.\n");
                    ret = AVERROR(ENOTSUP);
                } else {
                    fprintf(stderr, "Failed to create Vulkan device '%s'\n",
                            argv[i + 1]);
                }
                goto end;
            }
            state.hw_device_constr =
                av_hwdevice_get_hwframe_constraints(state.hw_device_ctx, NULL);
            if (!state.hw_device_constr) {
                fprintf(stderr, "Failed to retrieve Vulkan device constraints '%s'\n",
                        argv[i + 1]);
                ret = AVERROR(ENOMEM);
                goto end;
            }
        } else if (!strcmp(argv[i], "-threads")) {
            ret = parse_threads(opts, argv[i + 1]);
            if (ret < 0) {
                fprintf(stderr, "invalid thread count %s\n", argv[i + 1]);
                goto end;
            }
        } else if (!strcmp(argv[i], "-p")) {
            opts->prob = atof(argv[i + 1]);
        } else if (!strcmp(argv[i], "-pretty")) {
            opts->pretty = atoi(argv[i + 1]);
        } else if (!strcmp(argv[i], "-coverage")) {
            opts->coverage = atoi(argv[i + 1]);
        } else if (!strcmp(argv[i], "-scaler_params")) {
            opts->scaler_params = atoi(argv[i + 1]);
        } else if (!strcmp(argv[i], "-v")) {
            av_log_set_level(atoi(argv[i + 1]));
        } else {
bad_option:
            fprintf(stderr, "bad option or argument missing (%s) see -help\n", argv[i]);
            ret = AVERROR(EINVAL);
            goto end;
        }
    }

    if (opts->coverage &&
        (state.hw_device_ctx || opts->api == IMPL_LEGACY || opts->runners > 1)) {
        fprintf(stderr, "-coverage is not supported with -hw, -api legacy or multiple runners\n");
        ret = AVERROR(EINVAL);
        goto end;
    }

    if (opts->w < 0 || opts->h < 0) {
        opts->w = opts->bench ? 1920 : 96;
        opts->h = opts->bench ? 1080 : 96;
    }

    ret = 0;

end:
    sws_free_context(&dummy);
    av_freep(&buf);
    return ret;
}

typedef struct ParamCase {
    const char *name;
    enum AVPixelFormat dst_fmt;
    int src_w, src_h;
    int dst_w, dst_h;
    int flags;
    double param[2];
    int expect_ok;
    int full_range_checkerboard;
    int saturation;
    int low_chroma_u;
    int check_bytes;
    uint8_t expected_pixel[8];
    int has_alpha;
} ParamCase;

static int run_param_case(const ParamCase *tc)
{
    const enum AVPixelFormat src_fmt = tc->has_alpha ? AV_PIX_FMT_YUVA420P :
                                                       AV_PIX_FMT_YUV422P10LE;
    struct SwsContext *ctx;
    uint8_t *src_data[4] = { NULL };
    uint8_t *dst_data[4] = { NULL };
    int src_linesize[4] = { 0 };
    int dst_linesize[4] = { 0 };
    int ret = 0;

    if (tc->has_alpha && !CONFIG_SWSCALE_ALPHA)
        return 0;

    ctx = sws_getContext(tc->src_w, tc->src_h, src_fmt,
                         tc->dst_w, tc->dst_h, tc->dst_fmt,
                         tc->flags, NULL, NULL, tc->param);
    if (tc->expect_ok) {
        if (!ctx) {
            fprintf(stderr, "FAIL: %s expected success, got NULL\n", tc->name);
            return 1;
        }
        if (av_image_alloc(src_data, src_linesize, tc->src_w, tc->src_h,
                           src_fmt, 32) < 0 ||
            av_image_alloc(dst_data, dst_linesize, tc->dst_w, tc->dst_h,
                           tc->dst_fmt, 32) < 0) {
            fprintf(stderr, "FAIL: %s allocation failed\n", tc->name);
            ret = 1;
            goto cleanup;
        }
        if ((tc->full_range_checkerboard || tc->saturation) &&
            sws_setColorspaceDetails(ctx, sws_getCoefficients(SWS_CS_DEFAULT),
                                     tc->full_range_checkerboard,
                                     sws_getCoefficients(SWS_CS_DEFAULT), 0,
                                     0, 1 << 16,
                                     tc->saturation ? tc->saturation : 1 << 16) < 0) {
            fprintf(stderr, "FAIL: %s colorspace setup failed\n", tc->name);
            ret = 1;
            goto cleanup;
        }
        if (tc->has_alpha) {
            int cw = (tc->src_w + 1) >> 1;
            int ch = (tc->src_h + 1) >> 1;
            for (int y = 0; y < tc->src_h; y++) {
                uint8_t *py = src_data[0] + y * src_linesize[0];
                uint8_t *pa = src_data[3] + y * src_linesize[3];
                for (int x = 0; x < tc->src_w; x++) {
                    py[x] = ((x + y) & 1) ? 255 : 0;
                    pa[x] = ((x + y) & 1) ? 255 : 0;
                }
            }
            for (int plane = 1; plane <= 2; plane++) {
                for (int y = 0; y < ch; y++) {
                    uint8_t *p = src_data[plane] + y * src_linesize[plane];
                    for (int x = 0; x < cw; x++)
                        p[x] = plane == 1 ? (((x + y) & 1) ? 255 : 0) : 128;
                }
            }
        } else {
            for (int y = 0; y < tc->src_h; y++) {
                uint8_t *p = src_data[0] + y * src_linesize[0];
                for (int x = 0; x < tc->src_w; x++)
                    AV_WL16(p + 2 * x, ((x + (tc->full_range_checkerboard ? y : 0)) & 1) ? 1023 : 0);
            }
            for (int plane = 1; plane <= 2; plane++) {
                int cw = (tc->src_w + 1) >> 1;
                for (int y = 0; y < tc->src_h; y++) {
                    uint8_t *p = src_data[plane] + y * src_linesize[plane];
                    for (int x = 0; x < cw; x++)
                        AV_WL16(p + 2 * x, tc->full_range_checkerboard ?
                                (plane == 1 ? (tc->low_chroma_u ? 0 : 1023) : 512) :
                                (((x + y) & 1) ? 1023 : 0));
                }
            }
        }
        if (sws_scale(ctx, (const uint8_t *const *)src_data, src_linesize,
                      0, tc->src_h, dst_data, dst_linesize) != tc->dst_h) {
            fprintf(stderr, "FAIL: %s sws_scale returned unexpected height\n", tc->name);
            ret = 1;
        }
        if (tc->check_bytes &&
            memcmp(dst_data[0] + 2 * dst_linesize[0], tc->expected_pixel, tc->check_bytes)) {
            const uint8_t *got = dst_data[0] + 2 * dst_linesize[0];
            fprintf(stderr, "FAIL: %s pixel (0,2): got ", tc->name);
            for (int j = 0; j < tc->check_bytes; j++)
                fprintf(stderr, "%02x", got[j]);
            fprintf(stderr, ", expected ");
            for (int j = 0; j < tc->check_bytes; j++)
                fprintf(stderr, "%02x", tc->expected_pixel[j]);
            fprintf(stderr, "\n");
            ret = 1;
        }
    } else if (ctx) {
        fprintf(stderr, "FAIL: %s expected rejection, got valid SwsContext\n", tc->name);
        ret = 1;
    }

cleanup:
    av_freep(&src_data[0]);
    av_freep(&dst_data[0]);
    sws_freeContext(ctx);
    return ret;
}

enum { RGB4_MAX_WIDTH = 258 };

static int compare_rgb4_row(SwsInternal *c, const int16_t luma[2],
                            const int16_t chroma[2], int width, int y)
{
    int16_t lum[2][RGB4_MAX_WIDTH];
    int16_t zero[RGB4_MAX_WIDTH] = { 0 };
    int16_t u[2][RGB4_MAX_WIDTH / 2], v[2][RGB4_MAX_WIDTH / 2];
    const int16_t *lum_src[] = { lum[0], lum[1], zero };
    const int16_t *u_src[] = { u[0], u[1] }, *v_src[] = { v[0], v[1] };
    const int16_t luma_clipped[3] = { luma[0], luma[1], 2 };
    uint8_t output[RGB4_MAX_WIDTH / 2 + 1], reference[sizeof(output)];
    const int bytes = (width + 1) / 2;
    const int64_t safe_min = c->yuv2rgb_safe_min, safe_max = c->yuv2rgb_safe_max;
    const int all_safe = c->yuv2rgb_all_safe;

    /* The writer consumes two luma samples even for the final odd pixel. */
    for (int x = 0; x < 2 * bytes; x++) {
        lum[0][x] = (x + y) & 1 ? INT16_MIN : INT16_MAX;
        lum[1][x] = x % 7 ? -1 - lum[0][x] : x * 127;
    }
    for (int x = 0; x < bytes; x++) {
        u[0][x] = (x + y / 2) & 1 ? INT16_MIN : INT16_MAX;
        u[1][x] = -1 - u[0][x];
        v[0][x] = x % 3 ? u[1][x] : u[0][x];
        v[1][x] = -1 - v[0][x];
    }

    memset(output, 0xa5, sizeof(output));
    memset(reference, 0x5a, sizeof(reference));
    c->yuv2packedX(c, luma, lum_src, 2, chroma, u_src, v_src, 2,
                   NULL, output, width, y);

    /* Force both input clipping (via a zero-row 3rd tap pushing lum_sum > 8192)
     * and clamped LUT lookups in the same C writer with the same tables. */
    c->yuv2rgb_all_safe = 0;
    c->yuv2rgb_safe_min = 1;
    c->yuv2rgb_safe_max = 0;
    c->yuv2packedX(c, luma_clipped, lum_src, 3, chroma, u_src, v_src, 2,
                   NULL, reference, width, y);
    c->yuv2rgb_all_safe = all_safe;
    c->yuv2rgb_safe_min = safe_min;
    c->yuv2rgb_safe_max = safe_max;

    for (size_t i = 0; i < sizeof(output); i++) {
        if (i < (size_t)bytes ? output[i] != reference[i] :
            output[i] != 0xa5 || reference[i] != 0x5a) {
            fprintf(stderr, "FAIL: %s width %d row %d byte %zu (tap sums %d/%d): %s\n",
                    av_get_pix_fmt_name(c->opts.dst_format), width, y, i,
                    FFABS(luma[0]) + FFABS(luma[1]),
                    FFABS(chroma[0]) + FFABS(chroma[1]),
                    i < (size_t)bytes ? "output mismatch" : "write past end of row");
            return 1;
        }
    }
    return 0;
}

static int test_rgb4_lut_paths(enum AVPixelFormat format)
{
    static const int widths[] = { 1, 7, 257, 258 };
    /* Luma absolute tap sums: 8191, 8192 (fit), 8193, 13312 (clip). */
    static const int16_t lum_taps[][2] = {
        { 6143, -2048 }, { 6144, -2048 }, { 6145, -2048 }, { 8704, -4608 },
    };
    /* Chroma absolute tap sums: 4095, 4096, 4097, 8192 (fit), 8193, 13312 (clip). */
    static const int16_t chr_taps[][2] = {
        { 3071, -1024 }, { 3072, -1024 }, { 3073, -1024 }, { 6144, -2048 },
        { 6145, -2048 }, { 8704, -4608 },
    };
    SwsContext *sws = sws_getContext(257, 237, AV_PIX_FMT_YUV420P, 258, 384,
                                     format, SWS_BICUBIC, NULL, NULL, NULL);
    int failed = 0, fast_cases = 0, lum_clip_cases = 0, chr_clip_cases = 0;

    if (!sws) {
        fprintf(stderr, "FAIL: %s could not initialize scaler\n",
                av_get_pix_fmt_name(format));
        return 1;
    }

    SwsInternal *c = sws_internal(sws);

    /* Select the C writer even when the build has platform overrides. */
    ff_sws_init_output_funcs(c, &c->yuv2plane1, &c->yuv2planeX, &c->yuv2nv12cX,
                             &c->yuv2packed1, &c->yuv2packed2,
                             &c->yuv2packedX, &c->yuv2anyX);
    if (!c->yuv2rgb_all_safe) {
        fprintf(stderr, "FAIL: %s default tables do not permit the fast path\n",
                av_get_pix_fmt_name(format));
        failed = 1;
    } else {
        for (size_t l = 0; l < FF_ARRAY_ELEMS(lum_taps) && !failed; l++) {
            int lum_fits = FFABS(lum_taps[l][0]) + FFABS(lum_taps[l][1]) <=
                           YUVRGB_TABLE_LUMA_HEADROOM * 16;
            for (size_t h = 0; h < FF_ARRAY_ELEMS(chr_taps) && !failed; h++) {
                int chr_fits = FFABS(chr_taps[h][0]) + FFABS(chr_taps[h][1]) <=
                               YUVRGB_TABLE_HEADROOM * 16;
                if (lum_fits && chr_fits)
                    fast_cases++;
                else {
                    if (!lum_fits)
                        lum_clip_cases++;
                    if (!chr_fits)
                        chr_clip_cases++;
                }
                for (int y = 0; y < 8 && !failed; y++)
                    for (size_t w = 0; w < FF_ARRAY_ELEMS(widths) && !failed; w++)
                        failed = compare_rgb4_row(c, lum_taps[l], chr_taps[h],
                                                  widths[w], y);
            }
        }
        if (!failed && (!fast_cases || !lum_clip_cases || !chr_clip_cases)) {
            fprintf(stderr, "FAIL: %s did not cover fast (%d), luma-clipped (%d), and chroma-clipped (%d) paths\n",
                    av_get_pix_fmt_name(format), fast_cases, lum_clip_cases, chr_clip_cases);
            failed = 1;
        }
    }
    sws_freeContext(sws);
    return failed;
}

static int test_default_all_safe(enum AVPixelFormat format)
{
    SwsContext *sws = sws_getContext(256, 237, AV_PIX_FMT_YUV420P, 256, 384,
                                     format, SWS_BICUBIC, NULL, NULL, NULL);
    int failed = 0;

    if (!sws) {
        fprintf(stderr, "FAIL: %s could not initialize scaler\n",
                av_get_pix_fmt_name(format));
        return 1;
    }
    if (!sws_internal(sws)->yuv2rgb_all_safe) {
        fprintf(stderr, "FAIL: %s default tables do not permit the fast path\n",
                av_get_pix_fmt_name(format));
        failed = 1;
    }
    sws_freeContext(sws);
    return failed;
}

static int test_alpha_clip_overflow(enum AVPixelFormat format)
{
    if (!CONFIG_SWSCALE_ALPHA)
        return 0;

    SwsContext *sws = sws_getContext(16, 16, AV_PIX_FMT_YUVA420P, 32, 32,
                                     format, SWS_BICUBIC, NULL, NULL, NULL);
    static const int16_t luma[2] = { 16384, -12288 };
    static const int16_t chroma[2] = { 4096, 0 };
    int16_t lum[2][4] = { { 0 }, { 0 } };
    int16_t uv[2][2] = { { 128 << 7, 128 << 7 }, { 128 << 7, 128 << 7 } };
    int16_t alp[2][4] = { { 32767, 0, 32767, 0 }, { 0, 32767, 0, 32767 } };
    const int16_t *lum_src[] = { lum[0], lum[1] };
    const int16_t *uv_src[]  = { uv[0], uv[1] };
    const int16_t *alp_src[] = { alp[0], alp[1] };
    uint32_t out[4] = { 0 };
    int sh = (format == AV_PIX_FMT_RGB32_1 || format == AV_PIX_FMT_BGR32_1) ? 0 : 24;
    int failed = 0;

    if (!sws) {
        fprintf(stderr, "FAIL: %s could not initialize alpha scaler\n",
                av_get_pix_fmt_name(format));
        return 1;
    }

    SwsInternal *c = sws_internal(sws);
    ff_sws_init_output_funcs(c, &c->yuv2plane1, &c->yuv2planeX, &c->yuv2nv12cX,
                             &c->yuv2packed1, &c->yuv2packed2,
                             &c->yuv2packedX, &c->yuv2anyX);

    /* A1 = 1024 (0x400), A2 = -768 (0xfffffd00): neither sets bit 0x100. */
    for (int safe = 1; safe >= 0 && !failed; safe--) {
        if (!safe) {
            c->yuv2rgb_all_safe = 0;
            c->yuv2rgb_safe_min = 1;
            c->yuv2rgb_safe_max = 0;
        }
        c->yuv2packedX(c, luma, lum_src, 2, chroma, uv_src, uv_src, 2,
                       alp_src, (uint8_t *)out, 2, 0);
        if (((out[0] >> sh) & 0xFF) != 0xFF || ((out[1] >> sh) & 0xFF) != 0x00 ||
            (out[0] & ~(0xFFu << sh)) != (out[1] & ~(0xFFu << sh))) {
            fprintf(stderr, "FAIL: %s alpha clip overflow (safe=%d): out=%08x/%08x\n",
                    av_get_pix_fmt_name(format), safe, out[0], out[1]);
            failed = 1;
        }
    }
    sws_freeContext(sws);
    return failed;
}

static int test_scaler_params(void)
{
    const ParamCase cases[] = {
        /* Issue #26809 reproducer and related out-of-range bicubic params */
        { "bicubic_rgb4_issue26809",  AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, 139.0390625 }, 0 },
        { "bicubic_bgr4_issue26809",  AV_PIX_FMT_BGR4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, 139.0390625 }, 0 },
        { "bicubic_rgb565_extreme",   AV_PIX_FMT_RGB565LE, 257, 237, 257, 384, SWS_BICUBIC, { 0.5, 139.0390625 }, 0 },
        { "bicubic_rgb24_extreme",    AV_PIX_FMT_RGB24,    256, 236, 256, 384, SWS_BICUBIC, { 0.5, 139.0390625 }, 0 },
        { "bicubic_c_8",              AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, 8.0 },         1 },
        { "bicubic_b_10",             AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 10.0, 0.5 },        1 },
        { "bicubic_b_10_full_rgb4",   AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 10.0, 0.5 },        1, 1 },
        { "bicubic_b_10_full_bgr4",   AV_PIX_FMT_BGR4,     257, 237, 257, 384, SWS_BICUBIC, { 10.0, 0.5 },        1, 1 },
        { "bicubic_b_10_full_rgb4b",  AV_PIX_FMT_RGB4_BYTE, 256, 237, 256, 384, SWS_BICUBIC, { 10.0, 0.5 },       1, 1 },
        { "bicubic_b_10_full_bgr4b",  AV_PIX_FMT_BGR4_BYTE, 256, 237, 256, 384, SWS_BICUBIC, { 10.0, 0.5 },       1, 1 },
        { "bicubic_b_10_full_rgb8_sat2", AV_PIX_FMT_RGB8,  256, 237, 256, 384, SWS_BICUBIC,
          { 10.0, 0.5 }, 1, 1, 2 << 16 },
        { "bicubic_b_10_full_bgr8_sat2", AV_PIX_FMT_BGR8,  256, 237, 256, 384, SWS_BICUBIC,
          { 10.0, 0.5 }, 1, 1, 2 << 16 },
        { "bicubic_b_10_full_bgr565_sat2", AV_PIX_FMT_BGR565LE, 257, 237, 257, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 2 << 16, 0, 4, { 0x00, 0x00, 0xff, 0xff } },
        { "bicubic_b_10_full_rgb24_sat2", AV_PIX_FMT_RGB24, 256, 237, 256, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 2 << 16, 0, 6, { 0x00, 0x00, 0x00, 0xff, 0xff, 0xff } },
        { "bicubic_b_10_full_rgba_sat2", AV_PIX_FMT_RGBA, 256, 237, 256, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 2 << 16, 0, 8, { 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff } },
        { "bicubic_b_10_yuva_rgba",      AV_PIX_FMT_RGBA, 256, 237, 256, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 0, 0, 0, 8, { 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff }, 1 },
        { "bicubic_b_10_yuva_argb_sat2", AV_PIX_FMT_ARGB, 256, 237, 256, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 2 << 16, 0, 8, { 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff }, 1 },
        { "bicubic_b_10_full_x2rgb10_sat2", AV_PIX_FMT_X2RGB10LE, 256, 237, 256, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 2 << 16, 0, 8, { 0x00, 0x00, 0x00, 0xc0, 0xff, 0xff, 0xff, 0xff } },
        { "bicubic_def_full_rgb24_sat8", AV_PIX_FMT_RGB24, 256, 237, 256, 384, SWS_BICUBIC,
          { SWS_PARAM_DEFAULT, SWS_PARAM_DEFAULT }, 1, 1, 8 << 16 },
        { "bicubic_def_full_rgba_sat8", AV_PIX_FMT_RGBA, 256, 237, 256, 384, SWS_BICUBIC,
          { SWS_PARAM_DEFAULT, SWS_PARAM_DEFAULT }, 1, 1, 8 << 16 },
        { "bicubic_def_full_x2rgb10_sat8", AV_PIX_FMT_X2RGB10LE, 256, 237, 256, 384, SWS_BICUBIC,
          { SWS_PARAM_DEFAULT, SWS_PARAM_DEFAULT }, 1, 1, 8 << 16 },
        { "bicubic_b_10_full_rgb4_sat8", AV_PIX_FMT_RGB4, 257, 237, 257, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 8 << 16, 1, 1, { 0xe0 } },
        { "bicubic_b_10_full_bgr4_sat8", AV_PIX_FMT_BGR4, 257, 237, 257, 384, SWS_BICUBIC | SWS_BITEXACT,
          { 10.0, 0.5 }, 1, 1, 8 << 16, 1, 1, { 0x70 } },
        { "bicubic_c_2",              AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.0, 2.0 },         1 },
        { "bicubic_b_neg",            AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { -0.01, 0.5 },       1 },
        { "bicubic_c_neg",            AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, -0.01 },       1 },
        { "bicubic_b_gt1",            AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 1.01, 0.5 },        1 },
        { "bicubic_c_gt1",            AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, 1.01 },        1 },
        { "bicubic_b_nan",            AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { NAN, 0.5 },         0 },
        { "bicubic_c_inf",            AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, INFINITY },    0 },
        { "bicubic_c_ninf",           AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.5, -INFINITY },   0 },

        /* Out-of-range params for Lanczos, Gauss, and Experimental (SWS_X) */
        { "lanczos_neg",              AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { -1.0, SWS_PARAM_DEFAULT },     0 },
        { "lanczos_zero",             AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 0.0, SWS_PARAM_DEFAULT },      0 },
        { "lanczos_lt1",              AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 0.5, SWS_PARAM_DEFAULT },      1 },
        { "lanczos_tiny",             AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 0x1p-100, SWS_PARAM_DEFAULT }, 1 },
        { "lanczos_gt25",             AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 25.1, SWS_PARAM_DEFAULT },     0 },
        { "lanczos_nan",              AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { NAN, SWS_PARAM_DEFAULT },      0 },
        { "gauss_neg",                AV_PIX_FMT_RGB24,    257, 237, 257, 384, SWS_GAUSS,   { -0.1, SWS_PARAM_DEFAULT },     1 },
        { "gauss_neg_sum_up",         AV_PIX_FMT_RGB24,    257, 237, 257, 384, SWS_GAUSS,   { -0.35, SWS_PARAM_DEFAULT },    0 },
        { "gauss_neg_sum_down",       AV_PIX_FMT_RGB24,   1000,1000, 256, 256, SWS_GAUSS,   { -0.35, SWS_PARAM_DEFAULT },    0 },
        { "gauss_neg_border",         AV_PIX_FMT_RGB24,    257, 237, 257, 384, SWS_GAUSS,   { -0.45, SWS_PARAM_DEFAULT },    0 },
        { "gauss_neg_overflow",       AV_PIX_FMT_RGB24,    257, 237, 257, 384, SWS_GAUSS,   { -1000.0, SWS_PARAM_DEFAULT }, 0 },
        { "gauss_inf",                AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_GAUSS,   { INFINITY, SWS_PARAM_DEFAULT }, 0 },
        { "x_zero",                   AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_X,       { 0.0, SWS_PARAM_DEFAULT },      0 },
        { "x_neg",                    AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_X,       { -1.0, SWS_PARAM_DEFAULT },     0 },
        { "x_nan",                    AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_X,       { NAN, SWS_PARAM_DEFAULT },      0 },

        /* Valid boundary cases that must initialize and scale cleanly */
        { "bicubic_default_rgb4",     AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { SWS_PARAM_DEFAULT, SWS_PARAM_DEFAULT }, 1 },
        { "bicubic_0_0_rgb4",         AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 0.0, 0.0 },         1 },
        { "bicubic_1_1_rgb4",         AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_BICUBIC, { 1.0, 1.0 },         1 },
        { "bicubic_05_05_rgb24",      AV_PIX_FMT_RGB24,    256, 236, 256, 384, SWS_BICUBIC, { 0.5, 0.5 },         1 },
        { "lanczos_1_rgb4",           AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 1.0, SWS_PARAM_DEFAULT },  1 },
        { "lanczos_3_rgb4",           AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 3.0, SWS_PARAM_DEFAULT },  1 },
        { "lanczos_25_rgb4",          AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_LANCZOS, { 25.0, SWS_PARAM_DEFAULT }, 1 },
        { "gauss_0_rgb4",             AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_GAUSS,   { 0.0, SWS_PARAM_DEFAULT },  1 },
        { "gauss_3_rgb4",             AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_GAUSS,   { 3.0, SWS_PARAM_DEFAULT },  1 },
        { "x_1_rgb4",                 AV_PIX_FMT_RGB4,     257, 237, 257, 384, SWS_X,       { 1.0, SWS_PARAM_DEFAULT },  1 },
    };
    int log_level = av_log_get_level();
    int failed = 0;

    av_log_set_level(AV_LOG_QUIET);

    for (size_t i = 0; i < FF_ARRAY_ELEMS(cases); i++)
        failed += run_param_case(&cases[i]);

    failed += test_rgb4_lut_paths(AV_PIX_FMT_RGB4);
    failed += test_rgb4_lut_paths(AV_PIX_FMT_BGR4);
    failed += test_alpha_clip_overflow(AV_PIX_FMT_RGBA);
    failed += test_alpha_clip_overflow(AV_PIX_FMT_ARGB);
    failed += test_default_all_safe(AV_PIX_FMT_RGB565LE);
    failed += test_default_all_safe(AV_PIX_FMT_RGB555LE);
    failed += test_default_all_safe(AV_PIX_FMT_RGB444LE);
    failed += test_default_all_safe(AV_PIX_FMT_RGB8);
    failed += test_default_all_safe(AV_PIX_FMT_RGB24);
    failed += test_default_all_safe(AV_PIX_FMT_RGBA);
    failed += test_default_all_safe(AV_PIX_FMT_X2RGB10LE);

    av_log_set_level(log_level);
    return failed ? AVERROR_EXTERNAL : 0;
}

int main(int argc, char **argv)
{
    struct options opts = {
        .src_fmt    = AV_PIX_FMT_NONE,
        .dst_fmt    = AV_PIX_FMT_NONE,
        .w          = -1,
        .h          = -1,
        .dst_w      = -1,
        .dst_h      = -1,
        .threads    = 1,
        .runners    = 1,
        .iters      = 1,
        .prob       = 1.0,
        .flags      = -1,
        .dither     = -1,
        .scaler     = SWS_SCALE_AUTO,
        .scaler_sub = SWS_SCALE_AUTO,
    };

    AVSliceThread *slicethread = NULL;

    int ret = parse_options(argc, argv, &opts, &state.fp);
    if (ret == AVERROR(ENOTSUP)) {
        ret = 0;
        goto error;
    }
    if (ret < 0)
        goto error;

    if (opts.scaler_params) {
        ret = test_scaler_params();
        goto error;
    }

    ff_sfc64_init(&state.prng_state, 0, 0, 0, 12);
    signal(SIGINT, exit_handler);

    state.runners = av_calloc(opts.runners, sizeof(*state.runners));
    if (!state.runners) {
        ret = AVERROR(ENOMEM);
        goto error;
    }

    for (int i = 0; i < opts.runners; i++) {
        ret = runner_init(&state.runners[i]);
        if (ret < 0)
            goto error;
    }

    state.ref = av_frame_alloc();
    if (!state.ref) {
        ret = AVERROR(ENOMEM);
        goto error;
    }
    state.ref->width  = opts.w;
    state.ref->height = opts.h;
    state.ref->format = AV_PIX_FMT_YUVA444P;

    if (opts.coverage) {
        state.coverage_md5 = av_md5_alloc();
        if (!state.coverage_md5) {
            ret = AVERROR(ENOMEM);
            goto error;
        }
        av_md5_init(state.coverage_md5);
    } else {
        ret = init_ref(state.ref, &opts);
        if (ret < 0)
            goto error;
    }

    if (opts.runners > 1) {
        ret = av_thread_message_queue_alloc(&state.queue, opts.runners,
                                            sizeof(struct test_case));
        if (ret < 0)
            goto error;

        ret = avpriv_slicethread_create2(&slicethread, &opts, run_runner,
                                         run_producer, opts.runners);
        if (ret < 0) {
            fprintf(stderr, "Failed to create %d runner threads: %s\n",
                    opts.runners, av_err2str(ret));
            goto error;
        }
        ret = avpriv_slicethread_execute2(slicethread, opts.runners, 1);
    } else {
        ret = run_tests(&opts);
    }

    if (opts.coverage && ret >= 0)
        print_coverage_summary();

    /* fall through */
error:
    avpriv_slicethread_free(&slicethread);
    av_thread_message_queue_free(&state.queue);
    for (int i = 0; state.runners && i < opts.runners; i++)
        runner_free(&state.runners[i]);
    av_freep(&state.runners);
    av_buffer_unref(&state.hw_device_ctx);
    av_hwframe_constraints_free(&state.hw_device_constr);
    av_frame_free(&state.ref);
    av_freep(&state.coverage_md5);
    if (state.fp)
        fclose(state.fp);
    exit_handler(ret);
}
