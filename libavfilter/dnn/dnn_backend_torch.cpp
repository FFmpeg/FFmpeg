/*
 * Copyright (c) 2024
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
 * DNN Torch backend implementation.
 */

#include <torch/torch.h>
#include <torch/script.h>

extern "C" {
#include "config.h"
#include "dnn_io_proc.h"
#include "dnn_backend_common.h"
#include "libavutil/opt.h"
#include "libavutil/mem.h"
#include "libavutil/cpu.h"
#if CONFIG_CUDA
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext_cuda.h"
#include "libavutil/hwcontext_cuda_internal.h"
#include "libavutil/pixfmt.h"
#endif
#include "queue.h"
#include "safe_queue.h"
}

typedef struct THModel {
    DNNModel model;
    DnnContext *ctx;
    torch::jit::Module *jit_model;
    SafeQueue *request_queue;
    Queue *task_queue;
    Queue *lltask_queue;
    int nb_requests;
} THModel;

typedef struct THInferRequest {
    torch::Tensor *output;
    torch::Tensor *input_tensor;
} THInferRequest;

typedef struct THRequestItem {
    THInferRequest *infer_request;
    LastLevelTaskItem **lltasks;
    uint32_t lltask_count;
    DNNAsyncExecModule exec_module;
} THRequestItem;

#define OFFSET(x) offsetof(THOptions, x)
#define FLAGS AV_OPT_FLAG_FILTERING_PARAM
static const AVOption dnn_th_options[] = {
    { "optimize", "turn on graph executor optimization", OFFSET(optimize), AV_OPT_TYPE_INT, { .i64 = 0 }, 0, 1, FLAGS},
    { NULL }
};

static int extract_lltask_from_task(TaskItem *task, Queue *lltask_queue)
{
    THModel *th_model = (THModel *)task->model;
    DnnContext *ctx = th_model->ctx;
    LastLevelTaskItem *lltask = (LastLevelTaskItem *)av_malloc(sizeof(*lltask));
    if (!lltask) {
        av_log(ctx, AV_LOG_ERROR, "Failed to allocate memory for LastLevelTaskItem\n");
        return AVERROR(ENOMEM);
    }
    task->inference_todo = 1;
    task->inference_done = 0;
    lltask->task = task;
    if (ff_queue_push_back(lltask_queue, lltask) < 0) {
        av_log(ctx, AV_LOG_ERROR, "Failed to push back lltask_queue.\n");
        av_freep(&lltask);
        return AVERROR(ENOMEM);
    }
    return 0;
}

static void th_free_request(THInferRequest *request)
{
    if (!request)
        return;
    if (request->output) {
        delete(request->output);
        request->output = NULL;
    }
    if (request->input_tensor) {
        delete(request->input_tensor);
        request->input_tensor = NULL;
    }
    return;
}

static inline void destroy_request_item(THRequestItem **arg)
{
    THRequestItem *item;
    if (!arg || !*arg) {
        return;
    }
    item = *arg;
    th_free_request(item->infer_request);
    av_freep(&item->infer_request);
    av_freep(&item->lltasks);
    ff_dnn_async_module_cleanup(&item->exec_module);
    av_freep(arg);
}

static void dnn_free_model_th(DNNModel **model)
{
    THModel *th_model;
    if (!model || !*model)
        return;

    th_model = (THModel *)(*model);

    if (th_model->request_queue) {
        ff_dnn_wait_requests(th_model->request_queue, th_model->nb_requests);
        while (ff_safe_queue_size(th_model->request_queue) != 0) {
            THRequestItem *item = (THRequestItem *)ff_safe_queue_pop_front(th_model->request_queue);
            destroy_request_item(&item);
        }
        ff_safe_queue_destroy(th_model->request_queue);
    }

    if (th_model->lltask_queue) {
        while (ff_queue_size(th_model->lltask_queue) != 0) {
            LastLevelTaskItem *item = (LastLevelTaskItem *)ff_queue_pop_front(th_model->lltask_queue);
            av_freep(&item);
        }
        ff_queue_destroy(th_model->lltask_queue);
    }
    if (th_model->task_queue) {
        while (ff_queue_size(th_model->task_queue) != 0) {
            TaskItem *item = (TaskItem *)ff_queue_pop_front(th_model->task_queue);
            if (item->out_frame == item->in_frame)
                item->out_frame = NULL;
            av_frame_free(&item->in_frame);
            av_frame_free(&item->out_frame);
            av_freep(&item);
        }
        ff_queue_destroy(th_model->task_queue);
    }

    if (th_model->jit_model)
        delete th_model->jit_model;

    av_freep(&th_model);
    *model = NULL;
}

static int get_input_th(DNNModel *model, DNNData *input, const char *input_name)
{
    THModel *th_model = (THModel *)model;

    input->order = DCO_RGB;
    input->layout = DL_NCHW;
    input->dims[0] = 1;
    input->dims[1] = 3;
    input->dims[2] = -1;
    input->dims[3] = -1;

    switch (th_model->ctx->input_dtype) {
    case DNN_FLOAT:
        input->dt = DNN_FLOAT;
        break;
    case DNN_UINT8:
        input->dt = DNN_UINT8;
        break;
    case DNN_AUTO:
    default:
        input->dt = DNN_FLOAT;

        /* save/reload via torch::jit::load() erases graph scalar types, so
         * detection rarely succeeds; set input_dtype=uint8 when it fails. */
        try {
            auto forward_method = th_model->jit_model->get_method("forward");
            auto graph = forward_method.graph();
            auto graph_inputs = graph->inputs();
            for (auto gi : graph_inputs) {
                if (auto tt = gi->type()->cast<c10::TensorType>()) {
                    if (tt->scalarType().has_value()) {
                        if (*tt->scalarType() == c10::kByte) {
                            input->dt = DNN_UINT8;
                            av_log(th_model->ctx, AV_LOG_VERBOSE,
                                   "Detected UINT8 input tensor dtype from model graph\n");
                        }
                        break;
                    }
                }
            }
        } catch (const c10::Error& e) {
            av_log(th_model->ctx, AV_LOG_VERBOSE,
                   "Could not inspect model graph for input dtype, defaulting to DNN_FLOAT\n");
        }
        break;
    }

    return 0;
}

static void deleter(void *arg)
{
    av_freep(&arg);
}

#if CONFIG_CUDA
static void cuda_tensor_deleter(void *arg)
{
    /* No-op: GPU memory is owned by FFmpeg AVBuffer ref-counting.
     * LibTorch must not free it. */
    (void)arg;
}

/**
 * Map a CUDA frame's GPU pointer directly into a LibTorch tensor,
 * bypassing any host-device memory copy.
 *
 * The resulting tensor is a zero-copy view over the frame's VRAM
 * buffer; the AVBuffer reference keeps the memory alive.
 */
static int fill_model_input_th_cuda(THModel *th_model, THRequestItem *request)
{
    THInferRequest *infer_request = request->infer_request;
    LastLevelTaskItem *lltask = request->lltasks[0];
    TaskItem *task = lltask->task;
    AVFrame *frame = task->in_frame;


    int height = frame->height;
    int width  = frame->width;
    /* linesize[0] is in bytes; for packed RGB/BGR it equals width * channels
     * plus alignment padding. Use it as the stride so PyTorch respects the
     * actual memory layout. */
    int stride_bytes = frame->linesize[0];
    int channels     = stride_bytes / width;   /* 3 for RGB24, 4 for RGB0/BGR0 */

    /* Wrap the GPU device pointer in a LibTorch tensor (no copy). */
    torch::Tensor byte_tensor = torch::from_blob(
        frame->data[0],
        {1, height, width, channels},
        {(long)(height * stride_bytes), (long)stride_bytes,
         (long)channels, 1L},
        cuda_tensor_deleter,
        torch::TensorOptions().dtype(torch::kUInt8).device(torch::kCUDA));

    /* Convert NHWC uint8 → NCHW float32 in [0, 1] and keep on GPU. */
    *infer_request->input_tensor =
        byte_tensor.to(torch::kFloat32).div(255.0f)
                   .permute({0, 3, 1, 2})   /* NHWC → NCHW */
                   .slice(1, 0, 3)          /* drop alpha if present */
                   .contiguous();

    return 0;
}

static void fill_model_output_th_cuda(THModel *th_model, TaskItem *task, torch::Tensor &out_slice)
{
    AVHWFramesContext *hw_frames_ctx =
        (AVHWFramesContext *)task->out_frame->hw_frames_ctx->data;

    /* Determine channel layout from sw_format. */
    int hw_channels = 3;
    int rgb_start   = 0;
    bool needs_flip = false;
    switch (hw_frames_ctx->sw_format) {
    case AV_PIX_FMT_RGB24:
        hw_channels = 3; rgb_start = 0; needs_flip = false;
        break;
    case AV_PIX_FMT_BGR24:
        hw_channels = 3; rgb_start = 0; needs_flip = true;
        break;
    case AV_PIX_FMT_RGB0:
        hw_channels = 4; rgb_start = 0; needs_flip = false;
        break;
    case AV_PIX_FMT_BGR0:
        hw_channels = 4; rgb_start = 0; needs_flip = true;
        break;
    case AV_PIX_FMT_0RGB:
        hw_channels = 4; rgb_start = 1; needs_flip = false;
        break;
    case AV_PIX_FMT_0BGR:
        hw_channels = 4; rgb_start = 1; needs_flip = true;
        break;
    default:
        av_log(th_model->ctx, AV_LOG_ERROR,
               "Unsupported sw_format for CUDA zero-copy output\n");
        hw_channels = 3;
        break;
    }

    /* Convert model output: NCHW float [0,1] → NHWC uint8 [0,255]. */
    torch::Tensor out_u8 =
        out_slice.mul(255.0f)
                 .permute({0, 2, 3, 1})
                 .to(torch::kUInt8)
                 .contiguous();
    if (needs_flip)
        out_u8 = out_u8.flip({3});

    int out_h = (int)out_u8.size(1);
    int out_w = (int)out_u8.size(2);

    /* Map the output frame's VRAM into a tensor with correct
     * stride (linesize includes alignment padding). */
    torch::Tensor out_frame_tensor = torch::from_blob(
        task->out_frame->data[0],
        {1, out_h, out_w, hw_channels},
        {(long)(out_h * task->out_frame->linesize[0]),
         (long)task->out_frame->linesize[0],
         (long)hw_channels, 1L},
        cuda_tensor_deleter,
        torch::TensorOptions()
            .dtype(torch::kUInt8)
            .device(torch::kCUDA));

    /* Device-to-Device copy into the correct channel slice. */
    out_frame_tensor.slice(3, rgb_start, rgb_start + 3)
                    .copy_(out_u8);

    /* Flush the CUDA stream before the encoder reads the frame. */
    torch::cuda::synchronize();
}
#endif /* CONFIG_CUDA */

static int fill_model_input_th(THModel *th_model, THRequestItem *request)
{
    LastLevelTaskItem *lltask = NULL;
    TaskItem *task = NULL;
    THInferRequest *infer_request = NULL;
    DNNData input = { 0 };
    DnnContext *ctx = th_model->ctx;
    int ret, width_idx, height_idx, channel_idx;
    int batch_size = ctx->batch_size;
    void *batch_data = NULL;
    size_t input_tensor_size;
    int frame_size = 0;

    infer_request = request->infer_request;

    ret = get_input_th(&th_model->model, &input, NULL);
    if (ret != 0) {
        goto err;
    }
    width_idx = dnn_get_width_idx_by_layout(input.layout);
    height_idx = dnn_get_height_idx_by_layout(input.layout);
    channel_idx = dnn_get_channel_idx_by_layout(input.layout);

    lltask = (LastLevelTaskItem *)ff_queue_peek_front(th_model->lltask_queue);
    if (!lltask) {
        ret = AVERROR(EINVAL);
        goto err;
    }
    task = lltask->task;
    input.dims[height_idx] = task->in_frame->height;
    input.dims[width_idx] = task->in_frame->width;

    frame_size = input.dims[height_idx] * input.dims[width_idx] * input.dims[channel_idx];
    input_tensor_size = (input.dt == DNN_UINT8) ? sizeof(uint8_t) : sizeof(float);
    batch_data = av_malloc(batch_size * frame_size * input_tensor_size);
    if (!batch_data) {
        ret = AVERROR(ENOMEM);
        goto err;
    }

    for (int i = 0; i < batch_size; i++) {
        lltask = (LastLevelTaskItem *)ff_queue_pop_front(th_model->lltask_queue);
        if (!lltask)
            break;

        request->lltasks[i] = lltask;
        request->lltask_count = i + 1;
        task = lltask->task;

        input.data = (char *)batch_data + i * frame_size * input_tensor_size;

        switch (th_model->model.func_type) {
        case DFT_PROCESS_FRAME:
            input.scale = (input.dt == DNN_UINT8) ? 1 : 255;
            if (task->do_ioproc) {
                if (th_model->model.frame_pre_proc != NULL) {
                    th_model->model.frame_pre_proc(task->in_frame, &input, th_model->model.filter_ctx);
                } else {
                    ff_proc_from_frame_to_dnn(task->in_frame, &input, ctx);
                }
            }
            break;
        default:
            avpriv_report_missing_feature(NULL, "model function type %d", th_model->model.func_type);
            break;
        }
    }

    infer_request->input_tensor = new torch::Tensor();
    infer_request->output = new torch::Tensor();
    *infer_request->input_tensor = torch::from_blob(batch_data,
        {request->lltask_count, input.dims[channel_idx], input.dims[height_idx], input.dims[width_idx]},
        deleter, (input.dt == DNN_UINT8) ? torch::kUInt8 : torch::kFloat32);

    return 0;

err:
    if (batch_data)
        av_freep(&batch_data);
    th_free_request(infer_request);
    return ret;
}

static int th_start_inference(void *args)
{
    THRequestItem *request = (THRequestItem *)args;
    THInferRequest *infer_request = NULL;
    LastLevelTaskItem *lltask = NULL;
    TaskItem *task = NULL;
    THModel *th_model = NULL;
    DnnContext *ctx = NULL;
    std::vector<torch::jit::IValue> inputs;
    torch::NoGradGuard no_grad;

    if (!request) {
        av_log(NULL, AV_LOG_ERROR, "THRequestItem is NULL\n");
        return AVERROR(EINVAL);
    }
    infer_request = request->infer_request;
    lltask = request->lltasks[0];
    task = lltask->task;
    th_model = (THModel *)task->model;
    ctx = th_model->ctx;

    if (ctx->torch_option.optimize)
        torch::jit::setGraphExecutorOptimize(true);
    else
        torch::jit::setGraphExecutorOptimize(false);

    if (!infer_request->input_tensor || !infer_request->output) {
        av_log(ctx, AV_LOG_ERROR, "input or output tensor is NULL\n");
        return DNN_GENERIC_ERROR;
    }
    // Transfer tensor to the same device as model
    const char *device_name = ctx->device ? ctx->device : "cpu";
    c10::Device device(device_name);
    if (infer_request->input_tensor->device() != device)
        *infer_request->input_tensor = infer_request->input_tensor->to(device);
    inputs.push_back(*infer_request->input_tensor);

    *infer_request->output = th_model->jit_model->forward(inputs).toTensor();

    return 0;
}

static void infer_completion_callback(void *args) {
    THRequestItem *request = (THRequestItem*)args;
    THInferRequest *infer_request = request->infer_request;
    LastLevelTaskItem *lltask = request->lltasks[0];
    THModel *th_model = (THModel *)lltask->task->model;
    torch::Tensor *output = infer_request->output;
    DNNData outputs = { 0 };
    std::vector<torch::Tensor> slices;
    int ret = 0;

    if (output->dim() < 1) {
        avpriv_report_missing_feature(th_model->ctx, "Support of this kind of model");
        ret = AVERROR(ENOSYS);
        goto err;
    }
    if (output->size(0) < (int64_t)request->lltask_count) {
        av_log(th_model->ctx, AV_LOG_ERROR,
               "Model output batch size (%" PRId64 ") is smaller than expected batch size (%u)\n",
               (int64_t)output->size(0), request->lltask_count);
        ret = AVERROR(EINVAL);
        goto err;
    }

    slices = torch::split(*output, /*split_size=*/1, /*dim=*/0);
    for (uint32_t i = 0; i < request->lltask_count; i++) {
        lltask = request->lltasks[i];
        TaskItem *task = lltask->task;
        ret = 0;
        torch::Tensor out_slice = slices[i];
        c10::IntArrayRef sizes = out_slice.sizes();

        outputs.order = DCO_RGB;
        outputs.layout = DL_NCHW;
        outputs.dt = (out_slice.dtype() == torch::kUInt8) ? DNN_UINT8 : DNN_FLOAT;

        if (sizes.size() == 4) {
            // 4 dimensions: [batch_size, channel, height, width]
            // this format of data is normally used for video frame SR
            outputs.dims[0] = sizes.at(0); // N
            outputs.dims[1] = sizes.at(1); // C
            outputs.dims[2] = sizes.at(2); // H
            outputs.dims[3] = sizes.at(3); // W
        } else {
            avpriv_report_missing_feature(th_model->ctx, "Support of this kind of model");
            ret = AVERROR(ENOSYS);
            goto err;
        }

        switch (th_model->model.func_type) {
        case DFT_PROCESS_FRAME:
            if (task->do_ioproc) {
#if CONFIG_CUDA
                if (task->out_frame->format == AV_PIX_FMT_CUDA) {
                    if (outputs.dt == DNN_UINT8) {
                        av_log(th_model->ctx, AV_LOG_ERROR,
                               "UINT8 output is not supported for CUDA frames; the "
                               "model must return a FLOAT tensor for CUDA inference\n");
                        ret = AVERROR(ENOSYS);
                        goto err;
                    }
                    fill_model_output_th_cuda(th_model, task, out_slice);
                } else {
#endif
                    if (out_slice.device() != torch::kCPU)
                        out_slice = out_slice.to(torch::kCPU);
                    outputs.scale = (outputs.dt == DNN_UINT8) ? 1 : 255;
                    outputs.data = out_slice.data_ptr();
                    if (th_model->model.frame_post_proc != NULL) {
                        ret = th_model->model.frame_post_proc(task->out_frame, &outputs,
                                                              th_model->model.filter_ctx);
                    } else {
                        ret = ff_proc_from_dnn_to_frame(task->out_frame, &outputs,
                                                        th_model->ctx);
                    }
#if CONFIG_CUDA
                }
#endif
            } else {
                task->out_frame->width = outputs.dims[dnn_get_width_idx_by_layout(outputs.layout)];
                task->out_frame->height = outputs.dims[dnn_get_height_idx_by_layout(outputs.layout)];
            }
            break;
        default:
            avpriv_report_missing_feature(th_model->ctx, "model function type %d", th_model->model.func_type);
            ret = AVERROR(ENOSYS);
            goto err;
        }
        ff_dnn_complete_lltask(task, ret);
        av_freep(&request->lltasks[i]);
    }

err:
    for (uint32_t i = 0; i < request->lltask_count; i++) {
        if (!request->lltasks[i])
            continue;
        ff_dnn_complete_lltask(request->lltasks[i]->task, ret < 0 ? ret : AVERROR_BUG);
        av_freep(&request->lltasks[i]);
    }
    request->lltask_count = 0;

    th_free_request(infer_request);

    if (ff_safe_queue_push_back(th_model->request_queue, request) < 0) {
        destroy_request_item(&request);
        av_log(th_model->ctx, AV_LOG_ERROR, "Unable to push back request_queue when failed to start inference.\n");
    }
}

static int execute_model_th(THRequestItem *request, Queue *lltask_queue)
{
    THModel *th_model = NULL;
    LastLevelTaskItem *lltask;
    TaskItem *task = NULL;
    int ret = 0;

    if (ff_queue_size(lltask_queue) == 0) {
        destroy_request_item(&request);
        return 0;
    }

    lltask = (LastLevelTaskItem *)ff_queue_peek_front(lltask_queue);
    if (lltask == NULL) {
        av_log(NULL, AV_LOG_ERROR, "Failed to get LastLevelTaskItem\n");
        ret = AVERROR(EINVAL);
        goto err;
    }
    task = lltask->task;
    th_model = (THModel *)task->model;

#if CONFIG_CUDA
    if (task->in_frame->format == AV_PIX_FMT_CUDA) {
        DNNData input = { 0 };

        ret = get_input_th(&th_model->model, &input, NULL);
        if (ret != 0) {
            goto err;
        }
        if (input.dt == DNN_UINT8) {
            av_log(th_model->ctx, AV_LOG_ERROR,
                   "UINT8 input is not supported for CUDA frames; use software "
                   "frames, or set input_dtype=float for CUDA inference\n");
            ret = AVERROR(ENOSYS);
            goto err;
        }
        ret = fill_model_input_th_cuda(th_model, request);
    } else {
        ret = fill_model_input_th(th_model, request);
    }
#else
    ret = fill_model_input_th(th_model, request);
#endif
    if (ret != 0) {
        goto err;
    }

    if (task->async) {
        ret = ff_dnn_start_inference_async(th_model->ctx, &request->exec_module);
        if (ret != 0) {
            goto err;
        }
        return 0;
    } else {
        // Synchronous execution path
        ret = th_start_inference((void *)(request));
        if (ret != 0) {
            goto err;
        }
        infer_completion_callback(request);
        return (task->inference_done == task->inference_todo) ? 0 : DNN_GENERIC_ERROR;
    }

err:
    th_free_request(request->infer_request);
    if (ff_safe_queue_push_back(th_model->request_queue, request) < 0) {
        destroy_request_item(&request);
    }
    return ret;
}

static int get_output_th(DNNModel *model, const char *input_name, int input_width, int input_height,
                                   const char *output_name, int *output_width, int *output_height)
{
    int ret = 0;
    THModel *th_model = (THModel*) model;
    DnnContext *ctx = th_model->ctx;
    TaskItem task = { 0 };
    THRequestItem *request = NULL;
    DNNExecBaseParams exec_params = {
        .input_name     = input_name,
        .output_names   = &output_name,
        .nb_output      = 1,
        .in_frame       = NULL,
        .out_frame      = NULL,
    };
    ret = ff_dnn_fill_gettingoutput_task(&task, &exec_params, th_model, input_height, input_width, ctx);
    if ( ret != 0) {
        goto err;
    }

    ret = extract_lltask_from_task(&task, th_model->lltask_queue);
    if ( ret != 0) {
        av_log(ctx, AV_LOG_ERROR, "unable to extract last level task from task.\n");
        goto err;
    }

    request = (THRequestItem*) ff_safe_queue_pop_front(th_model->request_queue);
    if (!request) {
        av_log(ctx, AV_LOG_ERROR, "unable to get infer request.\n");
        ret = AVERROR(EINVAL);
        goto err;
    }

    ret = execute_model_th(request, th_model->lltask_queue);
    if (ret == 0 && task.status < 0)
        ret = task.status;
    if (ret == 0) {
        *output_width = task.out_frame->width;
        *output_height = task.out_frame->height;
    }

err:
    av_frame_free(&task.out_frame);
    av_frame_free(&task.in_frame);
    return ret;
}

static THInferRequest *th_create_inference_request(void)
{
    THInferRequest *request = (THInferRequest *)av_malloc(sizeof(THInferRequest));
    if (!request) {
        return NULL;
    }
    request->input_tensor = NULL;
    request->output = NULL;
    return request;
}

static DNNModel *dnn_load_model_th(DnnContext *ctx, DNNFunctionType func_type, AVFilterContext *filter_ctx)
{
    DNNModel *model = NULL;
    THModel *th_model = NULL;
    THRequestItem *item = NULL;
    const char *device_name = ctx->device ? ctx->device : "cpu";

    th_model = (THModel *)av_mallocz(sizeof(THModel));
    if (!th_model)
        return NULL;
    model = &th_model->model;
    th_model->ctx = ctx;

    c10::Device device = c10::Device(device_name);
    if (device.is_xpu()) {
        if (!at::hasXPU()) {
            av_log(ctx, AV_LOG_ERROR, "No XPU device found\n");
            goto fail;
        }
#if TORCH_VERSION_MAJOR > 2 || (TORCH_VERSION_MAJOR == 2 && TORCH_VERSION_MINOR >= 6)
        at::detail::getXPUHooks().init();
#else
        at::detail::getXPUHooks().initXPU();
#endif
    } else if (device.is_cuda()) {
        // CUDA device - works for both NVIDIA CUDA and AMD ROCm (which uses CUDA-compatible API)
        if (!torch::cuda::is_available()) {
            av_log(ctx, AV_LOG_ERROR, "CUDA/ROCm is not available\n");
            goto fail;
        }
        av_log(ctx, AV_LOG_INFO, "Using CUDA/ROCm device: %s\n", device_name);
    } else if (!device.is_cpu()) {
        av_log(ctx, AV_LOG_ERROR, "Not supported device:\"%s\"\n", device_name);
        goto fail;
    }

    try {
        th_model->jit_model = new torch::jit::Module;
        (*th_model->jit_model) = torch::jit::load(ctx->model_filename);
        th_model->jit_model->to(device);
    } catch (const c10::Error& e) {
        av_log(ctx, AV_LOG_ERROR, "Failed to load torch model\n");
        goto fail;
    }

    if (ctx->nireq <= 0) {
        ctx->nireq = av_cpu_count() / 2 + 1;
    }

    th_model->request_queue = ff_safe_queue_create();
    if (!th_model->request_queue) {
        goto fail;
    }

    for (int i = 0; i < ctx->nireq; i++) {
        item = (THRequestItem *)av_mallocz(sizeof(THRequestItem));
        if (!item) {
            goto fail;
        }
        item->infer_request = th_create_inference_request();
        if (!item->infer_request) {
            goto fail;
        }
        item->lltasks = (LastLevelTaskItem **)av_malloc_array(ctx->batch_size, sizeof(*item->lltasks));
        if (!item->lltasks) {
            goto fail;
        }
        item->lltask_count = 0;

        item->exec_module.start_inference = &th_start_inference;
        item->exec_module.callback = &infer_completion_callback;
        item->exec_module.args = item;

        if (ff_safe_queue_push_back(th_model->request_queue, item) < 0) {
            goto fail;
        }
        th_model->nb_requests++;
        item = NULL;
    }

    th_model->task_queue = ff_queue_create();
    th_model->lltask_queue = ff_queue_create();

    model->get_input = &get_input_th;
    model->get_output = &get_output_th;
    model->filter_ctx = filter_ctx;
    model->func_type = func_type;
    return model;

fail:
    if (item) {
        destroy_request_item(&item);
    }
    dnn_free_model_th(&model);
    return NULL;
}

static int dnn_execute_model_th(const DNNModel *model, DNNExecBaseParams *exec_params)
{
    THModel *th_model = (THModel *)model;
    DnnContext *ctx = th_model->ctx;
    TaskItem *task;
    THRequestItem *request;
    int ret = 0;

    ret = ff_check_exec_params(ctx, DNN_TH, model->func_type, exec_params);
    if (ret != 0) {
        av_log(ctx, AV_LOG_ERROR, "exec parameter checking fail.\n");
        return ret;
    }

    task = (TaskItem *)av_malloc(sizeof(TaskItem));
    if (!task) {
        av_log(ctx, AV_LOG_ERROR, "unable to alloc memory for task item.\n");
        return AVERROR(ENOMEM);
    }

    ret = ff_dnn_fill_task(task, exec_params, th_model, ctx->async, 1);
    if (ret != 0) {
        av_freep(&task);
        av_log(ctx, AV_LOG_ERROR, "unable to fill task.\n");
        return ret;
    }

    ret = ff_queue_push_back(th_model->task_queue, task);
    if (ret < 0) {
        av_freep(&task);
        av_log(ctx, AV_LOG_ERROR, "unable to push back task_queue.\n");
        return ret;
    }

    ret = extract_lltask_from_task(task, th_model->lltask_queue);
    if (ret != 0) {
        av_log(ctx, AV_LOG_ERROR, "unable to extract last level task from task.\n");
        return ret;
    }

    while (ff_queue_size(th_model->lltask_queue) >= ctx->batch_size) {
        request = (THRequestItem *)ff_safe_queue_pop_front(th_model->request_queue);
        if (!request) {
            av_log(ctx, AV_LOG_ERROR, "unable to get infer request.\n");
            return AVERROR(EINVAL);
        }

        ret = execute_model_th(request, th_model->lltask_queue);
        if (ret != 0) {
            return ret;
        }
    }

    return 0;
}

static DNNAsyncStatusType dnn_get_result_th(const DNNModel *model, AVFrame **in, AVFrame **out, int *status)
{
    THModel *th_model = (THModel *)model;
    return ff_dnn_get_result_common(th_model->task_queue, in, out, status);
}

static int dnn_flush_th(const DNNModel *model)
{
    THModel *th_model = (THModel *)model;
    THRequestItem *request;

    if (ff_queue_size(th_model->lltask_queue) == 0)
        // no pending task need to flush
        return 0;

    request = (THRequestItem *)ff_safe_queue_pop_front(th_model->request_queue);
    if (!request) {
        av_log(th_model->ctx, AV_LOG_ERROR, "unable to get infer request.\n");
        return AVERROR(EINVAL);
    }

    return execute_model_th(request, th_model->lltask_queue);
}

extern const DNNModule ff_dnn_backend_torch = {
    .clazz          = DNN_DEFINE_CLASS(dnn_th),
    .type           = DNN_TH,
    .load_model     = dnn_load_model_th,
    .execute_model  = dnn_execute_model_th,
    .get_result     = dnn_get_result_th,
    .flush          = dnn_flush_th,
    .free_model     = dnn_free_model_th,
};
