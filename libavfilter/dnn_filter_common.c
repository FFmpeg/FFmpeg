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

#include "config.h"
#include "dnn_filter_common.h"
#include "libavutil/avstring.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"
#include "libavutil/hwcontext.h"
#include "libavutil/pixdesc.h"

#define MAX_SUPPORTED_OUTPUTS_NB 4

static char **separate_output_names(const char *expr, const char *val_sep, int *separated_nb)
{
    char *val, **parsed_vals = NULL;
    int val_num = 0;
    if (!expr || !val_sep || !separated_nb) {
        return NULL;
    }

    parsed_vals = av_calloc(MAX_SUPPORTED_OUTPUTS_NB + 1, sizeof(*parsed_vals));
    if (!parsed_vals) {
        return NULL;
    }

    do {
        if (val_num >= MAX_SUPPORTED_OUTPUTS_NB) {
            goto err;
        }
        val = av_get_token(&expr, val_sep);
        if(val) {
            parsed_vals[val_num] = val;
            val_num++;
        }
        if (*expr) {
            expr++;
        }
    } while(*expr);

    parsed_vals[val_num] = NULL;
    *separated_nb = val_num;

    return parsed_vals;

err:
    for (int i = 0; i < val_num; i++)
        av_free(parsed_vals[i]);
    av_freep(&parsed_vals);
    return NULL;
}

typedef struct DnnFilterBase {
    const AVClass *class;
    DnnContext dnnctx;
} DnnFilterBase;

int ff_dnn_filter_init_child_class(AVFilterContext *filter) {
    DnnFilterBase *base = filter->priv;
    ff_dnn_init_child_class(&base->dnnctx);
    return 0;
}

void *ff_dnn_filter_child_next(void *obj, void *prev)
{
    DnnFilterBase *base = obj;
    return ff_dnn_child_next(&base->dnnctx, prev);
}

int ff_dnn_init(DnnContext *ctx, DNNFunctionType func_type, AVFilterContext *filter_ctx)
{
    DNNBackendType backend = ctx->backend_type;

    if (!ctx->model_filename) {
        av_log(filter_ctx, AV_LOG_ERROR, "model file for network is not specified\n");
        return AVERROR(EINVAL);
    }

    if (backend == DNN_TH) {
        if (ctx->model_inputname)
            av_log(filter_ctx, AV_LOG_WARNING, "LibTorch backend do not require inputname, "\
                                               "inputname will be ignored.\n");
        if (ctx->model_outputnames)
            av_log(filter_ctx, AV_LOG_WARNING, "LibTorch backend do not require outputname(s), "\
                                               "all outputname(s) will be ignored.\n");
        ctx->nb_outputs = 1;
    } else if (backend == DNN_TF) {
        if (!ctx->model_inputname) {
            av_log(filter_ctx, AV_LOG_ERROR, "input name of the model network is not specified\n");
            return AVERROR(EINVAL);
        }
        ctx->model_outputnames = separate_output_names(ctx->model_outputnames_string, "&", &ctx->nb_outputs);
        if (!ctx->model_outputnames) {
            av_log(filter_ctx, AV_LOG_ERROR, "could not parse model output names\n");
            return AVERROR(EINVAL);
        }
    } else if (backend == DNN_ONNX) {
        /* ONNX: input and output tensor names are optional.
         * Multiple output names may be specified separated by '&'. */
        if (ctx->model_outputnames_string) {
            ctx->model_outputnames = separate_output_names(ctx->model_outputnames_string, "&", &ctx->nb_outputs);
            if (!ctx->model_outputnames) {
                av_log(filter_ctx, AV_LOG_ERROR, "could not parse model output names\n");
                return AVERROR(EINVAL);
            }
        }
    }

    ctx->dnn_module = ff_get_dnn_module(ctx->backend_type, filter_ctx);
    if (!ctx->dnn_module) {
        av_log(filter_ctx, AV_LOG_ERROR, "could not create DNN module for requested backend\n");
        return AVERROR(ENOMEM);
    }
    if (!ctx->dnn_module->load_model) {
        av_log(filter_ctx, AV_LOG_ERROR, "load_model for network is not specified\n");
        return AVERROR(EINVAL);
    }

    if (ctx->backend_options) {
        void *child = NULL;

        av_log(filter_ctx, AV_LOG_WARNING,
               "backend_configs is deprecated, please set backend options directly\n");
        while (child = ff_dnn_child_next(ctx, child)) {
            if (*(const AVClass **)child == &ctx->dnn_module->clazz) {
                int ret = av_opt_set_from_string(child, ctx->backend_options,
                                                 NULL, "=", "&");
                if (ret < 0) {
                    av_log(filter_ctx, AV_LOG_ERROR, "failed to parse options \"%s\"\n",
                           ctx->backend_options);
                    return ret;
                }
            }
        }
    }

    ctx->model = (ctx->dnn_module->load_model)(ctx, func_type, filter_ctx);
    if (!ctx->model) {
        av_log(filter_ctx, AV_LOG_ERROR, "could not load DNN model\n");
        return AVERROR(EINVAL);
    }

    return 0;
}

int ff_dnn_set_frame_proc(DnnContext *ctx, FramePrePostProc pre_proc, FramePrePostProc post_proc)
{
    ctx->model->frame_pre_proc = pre_proc;
    ctx->model->frame_post_proc = post_proc;
    return 0;
}

int ff_dnn_set_detect_post_proc(DnnContext *ctx, DetectPostProc post_proc)
{
    ctx->model->detect_post_proc = post_proc;
    return 0;
}

int ff_dnn_set_classify_post_proc(DnnContext *ctx, ClassifyPostProc post_proc)
{
    ctx->model->classify_post_proc = post_proc;
    return 0;
}

int ff_dnn_get_input(DnnContext *ctx, DNNData *input)
{
    return ctx->model->get_input(ctx->model, input, ctx->model_inputname);
}

int ff_dnn_get_output(DnnContext *ctx, int input_width, int input_height, int *output_width, int *output_height)
{
    char * output_name = ctx->model_outputnames && ctx->backend_type != DNN_TH ?
                         ctx->model_outputnames[0] : NULL;
    return ctx->model->get_output(ctx->model, ctx->model_inputname, input_width, input_height,
                                  (const char *)output_name, output_width, output_height);
}

int ff_dnn_set_hw_frames_ctx(DnnContext *ctx, AVBufferRef *hw_frames_ctx)
{
    av_buffer_unref(&ctx->hw_frames_ctx);
    if (hw_frames_ctx) {
        ctx->hw_frames_ctx = av_buffer_ref(hw_frames_ctx);
        if (!ctx->hw_frames_ctx)
            return AVERROR(ENOMEM);
    }
    return 0;
}

int ff_dnn_execute_model(DnnContext *ctx, AVFrame *in_frame, AVFrame *out_frame)
{
    DNNExecBaseParams exec_params = {
        .input_name     = ctx->model_inputname,
        .output_names   = (const char **)ctx->model_outputnames,
        .nb_output      = ctx->nb_outputs,
        .in_frame       = in_frame,
        .out_frame      = out_frame,
    };
    return (ctx->dnn_module->execute_model)(ctx->model, &exec_params);
}

int ff_dnn_execute_model_classification(DnnContext *ctx, AVFrame *in_frame, AVFrame *out_frame, const char *target)
{
    DNNExecClassificationParams class_params = {
        {
            .input_name     = ctx->model_inputname,
            .output_names   = (const char **)ctx->model_outputnames,
            .nb_output      = ctx->nb_outputs,
            .in_frame       = in_frame,
            .out_frame      = out_frame,
        },
        .target = target,
    };
    return (ctx->dnn_module->execute_model)(ctx->model, &class_params.base);
}

DNNAsyncStatusType ff_dnn_get_result(DnnContext *ctx, AVFrame **in_frame, AVFrame **out_frame, int *status)
{
    return (ctx->dnn_module->get_result)(ctx->model, in_frame, out_frame, status);
}

int ff_dnn_flush(DnnContext *ctx)
{
    return (ctx->dnn_module->flush)(ctx->model);
}

void ff_dnn_uninit(DnnContext *ctx)
{
    if (ctx->dnn_module) {
        (ctx->dnn_module->free_model)(&ctx->model);
    }
    for (void *child = NULL; (child = ff_dnn_child_next(ctx, child));)
        av_opt_free(child);
    if (ctx->model_outputnames) {
        for (int i = 0; i < ctx->nb_outputs; i++)
            av_free(ctx->model_outputnames[i]);

        av_freep(&ctx->model_outputnames);
    }
    av_buffer_unref(&ctx->hw_frames_ctx);
}

#if CONFIG_CUDA
int ff_dnn_zero_copy_supported_cuda(DnnContext *ctx, const AVFilterLink *inlink)
{
    AVBufferRef *hw_frames_ref = avfilter_link_get_hw_frames_ctx((AVFilterLink *)inlink);
    AVHWFramesContext *hw_frames_ctx;

    if (!hw_frames_ref)
        return 0;

    hw_frames_ctx = (AVHWFramesContext *)hw_frames_ref->data;

    if (inlink->format == AV_PIX_FMT_CUDA) {
        if (ctx->batch_size > 1) {
            av_log(inlink->dst, AV_LOG_ERROR, "CUDA zero-copy currently does not support batching.\n");
            av_buffer_unref(&hw_frames_ref);
            return AVERROR(EINVAL);
        }

        if (ctx->backend_type == DNN_TH) {
            switch (hw_frames_ctx->sw_format) {
            case AV_PIX_FMT_RGB24:
            case AV_PIX_FMT_BGR24:
            case AV_PIX_FMT_RGB0:
            case AV_PIX_FMT_0RGB:
            case AV_PIX_FMT_BGR0:
            case AV_PIX_FMT_0BGR:
                break;
            default:
                av_log(inlink->dst, AV_LOG_ERROR,
                       "Zero-copy CUDA path currently only supports RGB24/BGR24 or RGB0/BGR0 variants.\n");
                av_buffer_unref(&hw_frames_ref);
                return AVERROR(EINVAL);
            }
        }
    }

    av_buffer_unref(&hw_frames_ref);
    return 0;
}
#endif

#if CONFIG_DNN_ONNX_D3D12
int ff_dnn_zero_copy_supported_d3d12(DnnContext *ctx, const AVFilterLink *inlink)
{
    AVBufferRef *hw_frames_ref;
    AVHWFramesContext *hw_frames_ctx;

    if (ctx->backend_type != DNN_ONNX) {
        av_log(inlink->dst, AV_LOG_ERROR,
               "D3D12 zero-copy requires the ONNX Runtime backend (dnn_backend=onnx).\n");
        return AVERROR(EINVAL);
    }

    if (ctx->batch_size > 1) {
        av_log(inlink->dst, AV_LOG_ERROR, "D3D12 zero-copy currently does not support batching.\n");
        return AVERROR(EINVAL);
    }

    hw_frames_ref = avfilter_link_get_hw_frames_ctx((AVFilterLink *)inlink);
    if (!hw_frames_ref) {
        av_log(inlink->dst, AV_LOG_ERROR, "D3D12 input has no hw_frames_ctx.\n");
        return AVERROR(EINVAL);
    }
    hw_frames_ctx = (AVHWFramesContext *)hw_frames_ref->data;

    if (hw_frames_ctx->sw_format != AV_PIX_FMT_NV12) {
        av_log(inlink->dst, AV_LOG_ERROR,
               "D3D12 zero-copy currently only supports NV12 hardware frames, got %s.\n",
               av_get_pix_fmt_name(hw_frames_ctx->sw_format));
        av_buffer_unref(&hw_frames_ref);
        return AVERROR(EINVAL);
    }

    av_buffer_unref(&hw_frames_ref);

    if (!ctx->zero_copy_negotiated) {
        av_log(inlink->dst, AV_LOG_ERROR,
               "D3D12 zero-copy was not negotiated by the ONNX Runtime backend. "
               "Check that device=dml is set, that this build's ONNX Runtime "
               "provides a working DirectML execution provider, and that "
               "DirectML.dll and d3dcompiler_47.dll are available in the "
               "application directory or System32.\n");
        return AVERROR(ENOSYS);
    }

    return 0;
}
#endif
