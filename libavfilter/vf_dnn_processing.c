/*
 * Copyright (c) 2019 Guo Yejun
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
 * implementing a generic image processing filter using deep learning networks.
 */

#include "config.h"
#include "libavutil/opt.h"
#include "libavutil/pixdesc.h"
#include "libavutil/avassert.h"
#include "libavutil/imgutils.h"
#include "libavutil/hwcontext.h"
#include "libavutil/mathematics.h"
#include "filters.h"
#include "formats.h"
#include "dnn_filter_common.h"
#include "video.h"
#include "libswscale/swscale.h"
#include "libavutil/time.h"

#if CONFIG_DNN_ONNX_D3D12
#include "libavutil/hwcontext_d3d12va.h"
#endif

typedef struct DnnProcessingContext {
    const AVClass *class;
    DnnContext dnnctx;
    struct SwsContext *sws_uv_scale;
    int sws_uv_height;
    AVBufferRef *hw_frames_ctx_out;
} DnnProcessingContext;

#define OFFSET(x) offsetof(DnnProcessingContext, dnnctx.x)
#define FLAGS AV_OPT_FLAG_FILTERING_PARAM | AV_OPT_FLAG_VIDEO_PARAM
static const AVOption dnn_processing_options[] = {
    { "dnn_backend", "DNN backend",                OFFSET(backend_type),     AV_OPT_TYPE_INT,       { .i64 = DNN_TF },    INT_MIN, INT_MAX, FLAGS, .unit = "backend" },
#if (CONFIG_LIBTENSORFLOW == 1)
    { "tensorflow",  "tensorflow backend flag",    0,                        AV_OPT_TYPE_CONST,     { .i64 = DNN_TF },    0, 0, FLAGS, .unit = "backend" },
#endif
#if (CONFIG_LIBOPENVINO == 1)
    { "openvino",    "openvino backend flag",      0,                        AV_OPT_TYPE_CONST,     { .i64 = DNN_OV },    0, 0, FLAGS, .unit = "backend" },
#endif
#if (CONFIG_LIBTORCH == 1)
    { "torch",       "torch backend flag",         0,                        AV_OPT_TYPE_CONST,     { .i64 = DNN_TH },    0, 0, FLAGS, "backend" },
#endif
#if (CONFIG_LIBONNXRUNTIME == 1)
    { "onnx",        "onnx backend flag",          0,                        AV_OPT_TYPE_CONST,     { .i64 = DNN_ONNX },  0, 0, FLAGS, "backend" },
#endif
    { NULL }
};

AVFILTER_DNN_DEFINE_CLASS(dnn_processing, DNN_TF | DNN_OV | DNN_TH | DNN_ONNX);

static av_cold int init(AVFilterContext *context)
{
    /*
     * Model loading is deferred to config_input(): the ONNX Runtime
     * backend's D3D12/DirectML path must bind its execution provider to
     * the input's D3D12 device before the ORT session is created, and
     * hw_frames_ctx is not available yet here.
     */
    return 0;
}

static const enum AVPixelFormat pix_fmts[] = {
    AV_PIX_FMT_RGB24, AV_PIX_FMT_BGR24,
    AV_PIX_FMT_GRAY8, AV_PIX_FMT_GRAYF32,
    AV_PIX_FMT_YUV420P, AV_PIX_FMT_YUV422P,
    AV_PIX_FMT_YUV444P, AV_PIX_FMT_YUV410P, AV_PIX_FMT_YUV411P,
    AV_PIX_FMT_NV12,
#if CONFIG_CUDA
    AV_PIX_FMT_CUDA,
#endif
#if CONFIG_DNN_ONNX_D3D12
    AV_PIX_FMT_D3D12,
#endif
    AV_PIX_FMT_NONE
};

#define LOG_FORMAT_CHANNEL_MISMATCH()                       \
    av_log(ctx, AV_LOG_ERROR,                               \
           "the frame's format %s does not match "          \
           "the model input channel %d\n",                  \
           av_get_pix_fmt_name(fmt),                        \
           model_input->dims[dnn_get_channel_idx_by_layout(model_input->layout)]);

static int check_modelinput_inlink(const DNNData *model_input, const AVFilterLink *inlink,
                                   DNNBackendType backend_type)
{
    AVFilterContext *ctx   = inlink->dst;
    enum AVPixelFormat fmt = inlink->format;
    int width_idx, height_idx;

    width_idx = dnn_get_width_idx_by_layout(model_input->layout);
    height_idx = dnn_get_height_idx_by_layout(model_input->layout);
    // the design is to add explicit scale filter before this filter
    if (model_input->dims[height_idx] != -1 &&
        model_input->dims[height_idx] != inlink->h) {
        av_log(ctx, AV_LOG_ERROR, "the model requires frame height %d but got %d\n",
                                   model_input->dims[height_idx],
                                   inlink->h);
        return AVERROR(EIO);
    }
    if (model_input->dims[width_idx] != -1 &&
        model_input->dims[width_idx] != inlink->w) {
        av_log(ctx, AV_LOG_ERROR, "the model requires frame width %d but got %d\n",
                                   model_input->dims[width_idx],
                                   inlink->w);
        return AVERROR(EIO);
    }
    if (model_input->dt != DNN_FLOAT && model_input->dt != DNN_UINT8) {
        avpriv_report_missing_feature(ctx, "data type other than DNN_FLOAT or DNN_UINT8");
        return AVERROR(EIO);
    }

    if (model_input->dt == DNN_UINT8 && backend_type == DNN_TF) {
        avpriv_report_missing_feature(ctx, "DNN_UINT8 input for the TensorFlow backend");
        return AVERROR(EIO);
    }

    switch (fmt) {
    case AV_PIX_FMT_RGB24:
    case AV_PIX_FMT_BGR24:
        if (model_input->dims[dnn_get_channel_idx_by_layout(model_input->layout)] != 3) {
            LOG_FORMAT_CHANNEL_MISMATCH();
            return AVERROR(EIO);
        }
        return 0;
    case AV_PIX_FMT_GRAY8:
    case AV_PIX_FMT_GRAYF32:
    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUV422P:
    case AV_PIX_FMT_YUV444P:
    case AV_PIX_FMT_YUV410P:
    case AV_PIX_FMT_YUV411P:
    case AV_PIX_FMT_NV12:
        if (model_input->dims[dnn_get_channel_idx_by_layout(model_input->layout)] != 1) {
            LOG_FORMAT_CHANNEL_MISMATCH();
            return AVERROR(EIO);
        }
        return 0;
#if CONFIG_CUDA
    case AV_PIX_FMT_CUDA:
    {
        DnnProcessingContext *dnn_ctx = ctx->priv;
        return ff_dnn_zero_copy_supported_cuda(&dnn_ctx->dnnctx, inlink);
    }
#endif
#if CONFIG_DNN_ONNX_D3D12
    case AV_PIX_FMT_D3D12:
    {
        DnnProcessingContext *dnn_ctx = ctx->priv;
        if (model_input->dims[dnn_get_channel_idx_by_layout(model_input->layout)] != 1) {
            LOG_FORMAT_CHANNEL_MISMATCH();
            return AVERROR(EIO);
        }
        return ff_dnn_zero_copy_supported_d3d12(&dnn_ctx->dnnctx, inlink);
    }
#endif
    default:
        avpriv_report_missing_feature(ctx, "%s", av_get_pix_fmt_name(fmt));
        return AVERROR(EIO);
    }

    return 0;
}

static int config_input(AVFilterLink *inlink)
{
    AVFilterContext *context     = inlink->dst;
    DnnProcessingContext *ctx = context->priv;
    int result;
    DNNData model_input = { 0 };
    int check;

#if CONFIG_DNN_ONNX_D3D12
    if (inlink->format == AV_PIX_FMT_D3D12) {
        FilterLink *inl = ff_filter_link(inlink);
        AVHWFramesContext *frames_ctx;

        if (!inl->hw_frames_ctx) {
            av_log(context, AV_LOG_ERROR,
                   "No hw_frames_ctx on the input link; D3D12 input requires "
                   "D3D12VA hardware frames (e.g. via hwupload or a "
                   "D3D12VA-accelerated decoder)\n");
            return AVERROR(EINVAL);
        }

        frames_ctx = (AVHWFramesContext *)inl->hw_frames_ctx->data;
        if (frames_ctx->sw_format != AV_PIX_FMT_NV12) {
            av_log(context, AV_LOG_ERROR,
                   "D3D12 zero-copy currently only supports NV12 hardware "
                   "frames, got %s\n", av_get_pix_fmt_name(frames_ctx->sw_format));
            return AVERROR(EINVAL);
        }

        result = ff_dnn_set_hw_frames_ctx(&ctx->dnnctx, inl->hw_frames_ctx);
        if (result < 0)
            return result;
    }
#endif

    /*
     * Deferred from init(): the DirectML EP must bind to
     * ctx->dnnctx.hw_frames_ctx (set above for D3D12 input) before
     * ff_dnn_init() creates the ORT session, but hw_frames_ctx isn't
     * available until config_input() runs..
     */
    if (!ctx->dnnctx.model) {
        result = ff_dnn_init(&ctx->dnnctx, DFT_PROCESS_FRAME, context);
        if (result < 0)
            return result;
    }

    result = ff_dnn_get_input(&ctx->dnnctx, &model_input);
    if (result != 0) {
        av_log(ctx, AV_LOG_ERROR, "could not get input from the model\n");
        return result;
    }

    check = check_modelinput_inlink(&model_input, inlink, ctx->dnnctx.backend_type);
    if (check != 0) {
        return check;
    }

    return 0;
}

static av_always_inline int isPlanarYUV(enum AVPixelFormat pix_fmt)
{
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(pix_fmt);
    av_assert0(desc);
    return !(desc->flags & AV_PIX_FMT_FLAG_RGB) && desc->nb_components == 3;
}

static int prepare_uv_scale(AVFilterLink *outlink)
{
    AVFilterContext *context = outlink->src;
    DnnProcessingContext *ctx = context->priv;
    AVFilterLink *inlink = context->inputs[0];
    enum AVPixelFormat fmt = inlink->format;

    if (isPlanarYUV(fmt)) {
        if (inlink->w != outlink->w || inlink->h != outlink->h) {
            if (fmt == AV_PIX_FMT_NV12) {
                ctx->sws_uv_scale = sws_getContext(inlink->w >> 1, inlink->h >> 1, AV_PIX_FMT_YA8,
                                                   outlink->w >> 1, outlink->h >> 1, AV_PIX_FMT_YA8,
                                                   SWS_BICUBIC, NULL, NULL, NULL);
                ctx->sws_uv_height = inlink->h >> 1;
            } else {
                const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(fmt);
                int sws_src_h = AV_CEIL_RSHIFT(inlink->h, desc->log2_chroma_h);
                int sws_src_w = AV_CEIL_RSHIFT(inlink->w, desc->log2_chroma_w);
                int sws_dst_h = AV_CEIL_RSHIFT(outlink->h, desc->log2_chroma_h);
                int sws_dst_w = AV_CEIL_RSHIFT(outlink->w, desc->log2_chroma_w);
                ctx->sws_uv_scale = sws_getContext(sws_src_w, sws_src_h, AV_PIX_FMT_GRAY8,
                                                   sws_dst_w, sws_dst_h, AV_PIX_FMT_GRAY8,
                                                   SWS_BICUBIC, NULL, NULL, NULL);
                ctx->sws_uv_height = sws_src_h;
            }
        }
    }

    return 0;
}

#if CONFIG_DNN_ONNX_D3D12
static int config_output_d3d12(AVFilterLink *outlink)
{
    AVFilterContext  *context = outlink->src;
    DnnProcessingContext *ctx = context->priv;
    AVFilterLink      *inlink = context->inputs[0];
    FilterLink           *inl = ff_filter_link(inlink);
    FilterLink          *outl = ff_filter_link(outlink);
    AVHWFramesContext *in_frames_ctx = (AVHWFramesContext *)inl->hw_frames_ctx->data;
    AVHWFramesContext *frames_ctx;
    AVD3D12VAFramesContext *frames_hwctx;
    int ret;

    if (!ctx->dnnctx.zero_copy_negotiated) {
        av_log(context, AV_LOG_ERROR,
               "Failed to negotiate the D3D12/DirectML zero-copy path for "
               "this model; dnn_processing cannot fall back to host-memory "
               "processing on hardware frames. Check that device=dml, that "
               "the input is a D3D12VA hwframe, that FFmpeg was built "
               "with the DirectML-enabled ONNX Runtime (see dnn_onnx_d3d12 "
               "in configure), and that DirectML.dll and d3dcompiler_47.dll "
               "are available in the application directory or System32.\n");
        return AVERROR(ENOSYS);
    }

    if ((inlink->w | inlink->h | outlink->w | outlink->h) & 1) {
        av_log(context, AV_LOG_ERROR,
               "D3D12 zero-copy requires even NV12 frame dimensions, got %dx%d -> %dx%d\n",
               inlink->w, inlink->h, outlink->w, outlink->h);
        return AVERROR(EINVAL);
    }

    av_buffer_unref(&ctx->hw_frames_ctx_out);

    ctx->hw_frames_ctx_out = av_hwframe_ctx_alloc(in_frames_ctx->device_ref);
    if (!ctx->hw_frames_ctx_out)
        return AVERROR(ENOMEM);

    frames_ctx = (AVHWFramesContext *)ctx->hw_frames_ctx_out->data;
    frames_ctx->format            = AV_PIX_FMT_D3D12;
    frames_ctx->sw_format         = AV_PIX_FMT_NV12;
    frames_ctx->width             = outlink->w;
    frames_ctx->height            = outlink->h;
    frames_ctx->initial_pool_size = 10;
    if (context->extra_hw_frames > 0)
        frames_ctx->initial_pool_size += context->extra_hw_frames;

    frames_hwctx = frames_ctx->hwctx;
    frames_hwctx->format = DXGI_FORMAT_NV12;

    ret = av_hwframe_ctx_init(ctx->hw_frames_ctx_out);
    if (ret < 0) {
        av_buffer_unref(&ctx->hw_frames_ctx_out);
        return ret;
    }

    av_buffer_unref(&outl->hw_frames_ctx);
    outl->hw_frames_ctx = av_buffer_ref(ctx->hw_frames_ctx_out);
    if (!outl->hw_frames_ctx)
        return AVERROR(ENOMEM);

    return 0;
}
#endif

static int config_output(AVFilterLink *outlink)
{
    AVFilterContext *context = outlink->src;
    DnnProcessingContext *ctx = context->priv;
    int result;
    AVFilterLink *inlink = context->inputs[0];
    FilterLink      *inl = ff_filter_link(inlink);
    FilterLink     *outl = ff_filter_link(outlink);

    // have a try run in case that the dnn model resize the frame
    result = ff_dnn_get_output(&ctx->dnnctx, inlink->w, inlink->h, &outlink->w, &outlink->h);
    if (result != 0) {
        av_log(ctx, AV_LOG_ERROR, "could not get output from the model\n");
        return result;
    }

    prepare_uv_scale(outlink);

    if (inl->hw_frames_ctx) {
#if CONFIG_DNN_ONNX_D3D12
    /* D3D12 needs its own pool sized to the model's output. */
    if (inlink->format == AV_PIX_FMT_D3D12)
            return config_output_d3d12(outlink);
#endif
        outl->hw_frames_ctx = av_buffer_ref(inl->hw_frames_ctx);
        if (!outl->hw_frames_ctx)
            return AVERROR(ENOMEM);
    }

    return 0;
}

static int copy_uv_planes(DnnProcessingContext *ctx, AVFrame *out, const AVFrame *in)
{
    const AVPixFmtDescriptor *desc;
    int uv_height;

    if (!ctx->sws_uv_scale) {
        av_assert0(in->height == out->height && in->width == out->width);
        desc = av_pix_fmt_desc_get(in->format);
        uv_height = AV_CEIL_RSHIFT(in->height, desc->log2_chroma_h);
        for (int i = 1; i < 3; ++i) {
            int bytewidth = av_image_get_linesize(in->format, in->width, i);
            if (bytewidth < 0) {
                return AVERROR(EINVAL);
            }
            av_image_copy_plane(out->data[i], out->linesize[i],
                                in->data[i], in->linesize[i],
                                bytewidth, uv_height);
        }
    } else if (in->format == AV_PIX_FMT_NV12) {
        sws_scale(ctx->sws_uv_scale, (const uint8_t **)(in->data + 1), in->linesize + 1,
                  0, ctx->sws_uv_height, out->data + 1, out->linesize + 1);
    } else {
        sws_scale(ctx->sws_uv_scale, (const uint8_t **)(in->data + 1), in->linesize + 1,
                  0, ctx->sws_uv_height, out->data + 1, out->linesize + 1);
        sws_scale(ctx->sws_uv_scale, (const uint8_t **)(in->data + 2), in->linesize + 2,
                  0, ctx->sws_uv_height, out->data + 2, out->linesize + 2);
    }

    return 0;
}

static int flush_frame(AVFilterLink *outlink, int64_t pts, int64_t *out_pts)
{
    DnnProcessingContext *ctx = outlink->src->priv;
    int ret;
    DNNAsyncStatusType async_state;

    ret = ff_dnn_flush(&ctx->dnnctx);
    if (ret != 0) {
        return ret;
    }

    do {
        AVFrame *in_frame = NULL;
        AVFrame *out_frame = NULL;
        int proc_status = 0;
        async_state = ff_dnn_get_result(&ctx->dnnctx, &in_frame, &out_frame, &proc_status);
        if (async_state == DAST_FAIL) {
            av_log(ctx, AV_LOG_ERROR,
                   "DNN post-processing of inference output failed while flushing: %s\n",
                   av_err2str(proc_status));
            return proc_status < 0 ? proc_status : AVERROR_EXTERNAL;
        }
        if (out_frame) {
            if (isPlanarYUV(in_frame->format))
                copy_uv_planes(ctx, out_frame, in_frame);
            av_frame_free(&in_frame);
            ret = ff_filter_frame(outlink, out_frame);
            if (ret < 0)
                return ret;
            if (out_pts)
                *out_pts = out_frame->pts + pts;
        }
        av_usleep(5000);
    } while (async_state >= DAST_NOT_READY);

    return 0;
}

static int activate(AVFilterContext *filter_ctx)
{
    AVFilterLink *inlink = filter_ctx->inputs[0];
    AVFilterLink *outlink = filter_ctx->outputs[0];
    DnnProcessingContext *ctx = filter_ctx->priv;
    AVFrame *in = NULL, *out = NULL;
    int64_t pts;
    int ret, status;
    int got_frame = 0;
    int async_state;

    FF_FILTER_FORWARD_STATUS_BACK(outlink, inlink);

    do {
        // drain all input frames
        ret = ff_inlink_consume_frame(inlink, &in);
        if (ret < 0)
            return ret;
        if (ret > 0) {
            out = ff_get_video_buffer(outlink, outlink->w, outlink->h);
            if (!out) {
                av_frame_free(&in);
                return AVERROR(ENOMEM);
            }
            av_frame_copy_props(out, in);
            if (out->width != in->width || out->height != in->height) {
                out->crop_left   = av_rescale(in->crop_left,   out->width,  in->width);
                out->crop_right  = av_rescale(in->crop_right,  out->width,  in->width);
                out->crop_top    = av_rescale(in->crop_top,    out->height, in->height);
                out->crop_bottom = av_rescale(in->crop_bottom, out->height, in->height);
            }
            if (ff_dnn_execute_model(&ctx->dnnctx, in, out) != 0) {
                return AVERROR(EIO);
            }
        }
    } while (ret > 0);

    // drain all processed frames
    do {
        AVFrame *in_frame = NULL;
        AVFrame *out_frame = NULL;
        int proc_status = 0;
        async_state = ff_dnn_get_result(&ctx->dnnctx, &in_frame, &out_frame, &proc_status);
        if (async_state == DAST_FAIL) {
            av_log(ctx, AV_LOG_ERROR,
                   "DNN post-processing of inference output failed: %s\n",
                   av_err2str(proc_status));
            return proc_status < 0 ? proc_status : AVERROR_EXTERNAL;
        }
        if (out_frame) {
            if (isPlanarYUV(in_frame->format))
                copy_uv_planes(ctx, out_frame, in_frame);
            av_frame_free(&in_frame);
            ret = ff_filter_frame(outlink, out_frame);
            if (ret < 0)
                return ret;
            got_frame = 1;
        }
    } while (async_state == DAST_SUCCESS);

    // if frame got, schedule to next filter
    if (got_frame)
        return 0;

    if (ff_inlink_acknowledge_status(inlink, &status, &pts)) {
        if (status == AVERROR_EOF) {
            int64_t out_pts = pts;
            ret = flush_frame(outlink, pts, &out_pts);
            ff_outlink_set_status(outlink, status, out_pts);
            return ret;
        }
    }

    FF_FILTER_FORWARD_WANTED(outlink, inlink);

    return 0;
}

static av_cold void uninit(AVFilterContext *ctx)
{
    DnnProcessingContext *context = ctx->priv;

    sws_freeContext(context->sws_uv_scale);
    ff_dnn_uninit(&context->dnnctx);
    av_buffer_unref(&context->hw_frames_ctx_out);
}

static const AVFilterPad dnn_processing_inputs[] = {
    {
        .name         = "default",
        .type         = AVMEDIA_TYPE_VIDEO,
        .config_props = config_input,
    },
};

static const AVFilterPad dnn_processing_outputs[] = {
    {
        .name = "default",
        .type = AVMEDIA_TYPE_VIDEO,
        .config_props  = config_output,
    },
};

const FFFilter ff_vf_dnn_processing = {
    .p.name         = "dnn_processing",
    .p.description  = NULL_IF_CONFIG_SMALL("Apply DNN processing filter to the input."),
    .p.priv_class   = &dnn_processing_class,
    .priv_size      = sizeof(DnnProcessingContext),
    .preinit        = ff_dnn_filter_init_child_class,
    .init           = init,
    .uninit         = uninit,
    FILTER_INPUTS(dnn_processing_inputs),
    FILTER_OUTPUTS(dnn_processing_outputs),
    FILTER_PIXFMTS_ARRAY(pix_fmts),
    .activate       = activate,
    .p.flags        = AVFILTER_FLAG_HWDEVICE,
    .flags_internal = FF_FILTER_FLAG_HWFRAME_AWARE,
};
