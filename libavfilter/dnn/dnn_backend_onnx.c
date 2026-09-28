/*
 * Copyright (c) 2026 Advanced Micro Devices, Inc.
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
 * DNN ONNX Runtime backend implementation.
 */

#include "libavutil/opt.h"
#include "libavutil/avassert.h"
#include "libavutil/detection_bbox.h"
#include "libavutil/imgutils.h"
#include "libavutil/mem.h"
#include "libavutil/avstring.h"
#include "libavutil/thread.h"
#include "libavutil/wchar_filename.h"
#include "../filters.h"
#include "dnn_io_proc.h"
#include "dnn_backend_common.h"
#include "queue.h"
#include "safe_queue.h"
#include <onnxruntime_c_api.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#if CONFIG_DNN_ONNX_D3D12
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext_d3d12va.h"
#include "dnn_onnx_d3d12.h"
#endif

typedef struct ONNXModel {
    DNNModel model;
    DnnContext *ctx;
    OrtEnv *env;
    OrtSession *session;
    OrtSessionOptions *session_options;
    OrtAllocator *allocator;
    char *ep_registration;
    SafeQueue *request_queue;
    Queue *task_queue;
    Queue *lltask_queue;
    DNNData input_info;
    int     input_resolved;
    int     output_resolved;
#if CONFIG_DNN_ONNX_D3D12
    DnnOnnxD3D12Ctx *hw_ctx;
#endif
} ONNXModel;

typedef struct ONNXInferRequest {
    OrtValue  *input_tensor;
    OrtValue **output_tensors;
    uint32_t   nb_outputs;
    void      *input_data;
#if CONFIG_DNN_ONNX_D3D12
    void     *hw_in_tensor;
    void     *hw_out_tensor;
#endif
} ONNXInferRequest;

typedef struct ONNXRequestItem {
    ONNXInferRequest *infer_request;
    LastLevelTaskItem *lltask;
    DNNAsyncExecModule exec_module;
} ONNXRequestItem;

#define OFFSET(x) offsetof(ONNXOptions, x)
#define FLAGS AV_OPT_FLAG_FILTERING_PARAM
static const AVOption dnn_onnx_options[] = {
    { "threads_per_operation", "number of CPU threads per ORT operator (device=cpu only)",
      OFFSET(num_threads),       AV_OPT_TYPE_INT,    { .i64 = 0 },    0, INT_MAX, FLAGS },
    { "ep_library", "path to an ONNX Runtime plugin execution provider library (device=migraphx only)",
      OFFSET(ep_library),        AV_OPT_TYPE_STRING, { .str = NULL }, 0, 0,       FLAGS },
    { NULL }
};

AVFILTER_DEFINE_CLASS(dnn_onnx);

static const OrtApi *g_ort = NULL;
static AVOnce g_ort_init_once = AV_ONCE_INIT;
#if ORT_API_VERSION >= 22
/* Serializes plugin EP (un)registration: ORT's device registry is
 * process-wide even though each ONNXModel has its own OrtEnv. */
static AVMutex g_ort_ep_mutex = AV_MUTEX_INITIALIZER;
#endif

static void init_ort_api(void)
{
    g_ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
}

#define ORT_ABORT_ON_ERROR(expr)                                \
    do {                                                        \
        OrtStatus *status = (expr);                             \
        if (status != NULL) {                                   \
            const char *msg = g_ort->GetErrorMessage(status);   \
            av_log(ctx, AV_LOG_ERROR, "ONNX Runtime error: %s\n", msg); \
            g_ort->ReleaseStatus(status);                       \
            goto err;                                           \
        }                                                       \
    } while (0)

static int contain_valid_detection_bbox(AVFrame *frame)
{
    AVFrameSideData *sd;
    const AVDetectionBBoxHeader *header;
    const AVDetectionBBox *bbox;

    sd = av_frame_get_side_data(frame, AV_FRAME_DATA_DETECTION_BBOXES);
    if (!sd)
        return 0;

    if (!sd->size)
        return 0;

    header = (const AVDetectionBBoxHeader *)sd->data;
    if (!header->nb_bboxes)
        return 0;

    for (uint32_t i = 0; i < header->nb_bboxes; i++) {
        bbox = av_get_detection_bbox(header, i);
        if (bbox->x < 0 || bbox->w < 0 || bbox->x + bbox->w > frame->width)
            return 0;
        if (bbox->y < 0 || bbox->h < 0 || bbox->y + bbox->h > frame->height)
            return 0;
        if (bbox->classify_count == AV_NUM_DETECTION_BBOX_CLASSIFY)
            return 0;
    }

    return 1;
}

static int extract_lltask_from_task(DNNFunctionType func_type, TaskItem *task,
                                    Queue *lltask_queue, DNNExecBaseParams *exec_params)
{
    ONNXModel     *onnx_model = (ONNXModel *)task->model;
    DnnContext           *ctx = onnx_model->ctx;

    switch (func_type) {
    case DFT_PROCESS_FRAME:
    case DFT_ANALYTICS_DETECT:
    {
        LastLevelTaskItem *lltask = av_malloc(sizeof(*lltask));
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
    case DFT_ANALYTICS_CLASSIFY:
    {
        const AVDetectionBBoxHeader *header;
        AVFrame *frame = task->in_frame;
        AVFrameSideData *sd;
        DNNExecClassificationParams *params = (DNNExecClassificationParams *)exec_params;

        task->inference_todo = 0;
        task->inference_done = 0;

        if (!contain_valid_detection_bbox(frame))
            return 0;

        sd = av_frame_get_side_data(frame, AV_FRAME_DATA_DETECTION_BBOXES);
        header = (const AVDetectionBBoxHeader *)sd->data;

        for (uint32_t i = 0; i < header->nb_bboxes; i++) {
            LastLevelTaskItem *lltask;
            const AVDetectionBBox *bbox = av_get_detection_bbox(header, i);

            if (params->target) {
                if (av_strncasecmp(bbox->detect_label, params->target, sizeof(bbox->detect_label)) != 0)
                    continue;
            }

            lltask = av_malloc(sizeof(*lltask));
            if (!lltask) {
                av_log(ctx, AV_LOG_ERROR, "Failed to allocate memory for LastLevelTaskItem\n");
                return AVERROR(ENOMEM);
            }
            task->inference_todo++;
            lltask->task = task;
            lltask->bbox_index = i;
            if (ff_queue_push_back(lltask_queue, lltask) < 0) {
                av_log(ctx, AV_LOG_ERROR, "Failed to push back lltask_queue.\n");
                av_freep(&lltask);
                return AVERROR(ENOMEM);
            }
        }
        return 0;
    }
    default:
        avpriv_report_missing_feature(ctx, "model function type %d", func_type);
        return AVERROR(ENOSYS);
    }
}

static void onnx_free_request(ONNXInferRequest *request)
{
    if (!request)
        return;
    if (request->input_tensor) {
        g_ort->ReleaseValue(request->input_tensor);
        request->input_tensor = NULL;
    }
    av_freep(&request->input_data);
    if (request->output_tensors) {
        for (uint32_t i = 0; i < request->nb_outputs; i++) {
            if (request->output_tensors[i]) {
                g_ort->ReleaseValue(request->output_tensors[i]);
                request->output_tensors[i] = NULL;
            }
        }
        av_freep(&request->output_tensors);
    }
    request->nb_outputs = 0;
#if CONFIG_DNN_ONNX_D3D12
    /* Borrowed references owned by ONNXModel.hw_ctx; never release here. */
    request->hw_in_tensor  = NULL;
    request->hw_out_tensor = NULL;
#endif
}

static inline void destroy_request_item(ONNXRequestItem **arg)
{
    ONNXRequestItem *item;
    if (!arg || !*arg)
        return;
    item = *arg;
    onnx_free_request(item->infer_request);
    av_freep(&item->infer_request);
    av_freep(&item->lltask);
    ff_dnn_async_module_cleanup(&item->exec_module);
    av_freep(arg);
}

static void dnn_free_model_onnx(DNNModel **model)
{
    ONNXModel *onnx_model;
    if (!model || !*model)
        return;

    onnx_model = (ONNXModel *)(*model);

    ff_dnn_wait_requests(onnx_model->request_queue, onnx_model->ctx->nireq);
    while (ff_safe_queue_size(onnx_model->request_queue) != 0) {
        ONNXRequestItem *item = (ONNXRequestItem *)ff_safe_queue_pop_front(onnx_model->request_queue);
        destroy_request_item(&item);
    }
    ff_safe_queue_destroy(onnx_model->request_queue);

    while (ff_queue_size(onnx_model->lltask_queue) != 0) {
        LastLevelTaskItem *item = (LastLevelTaskItem *)ff_queue_pop_front(onnx_model->lltask_queue);
        av_freep(&item);
    }
    ff_queue_destroy(onnx_model->lltask_queue);

#if CONFIG_DNN_ONNX_D3D12
    ff_dnn_onnx_d3d12_sync(onnx_model->hw_ctx);
#endif

    while (ff_queue_size(onnx_model->task_queue) != 0) {
        TaskItem *item = (TaskItem *)ff_queue_pop_front(onnx_model->task_queue);
        av_frame_free(&item->in_frame);
        av_frame_free(&item->out_frame);
        av_freep(&item);
    }
    ff_queue_destroy(onnx_model->task_queue);

    if (onnx_model->session)
        g_ort->ReleaseSession(onnx_model->session);
    if (onnx_model->session_options)
        g_ort->ReleaseSessionOptions(onnx_model->session_options);
#if ORT_API_VERSION >= 22
    if (onnx_model->ep_registration) {
        OrtStatus *status;
        ff_mutex_lock(&g_ort_ep_mutex);
        status = g_ort->UnregisterExecutionProviderLibrary(onnx_model->env,
                                                            onnx_model->ep_registration);
        ff_mutex_unlock(&g_ort_ep_mutex);
        if (status)
            g_ort->ReleaseStatus(status);
    }
#endif
    av_freep(&onnx_model->ep_registration);
    if (onnx_model->env)
        g_ort->ReleaseEnv(onnx_model->env);

#if CONFIG_DNN_ONNX_D3D12
    /* Must be released after the session and session_options above have
     * let go of the DirectML device and shared command queue it wraps. */
    ff_dnn_onnx_d3d12_free(&onnx_model->hw_ctx);
#endif

    av_freep(&onnx_model);
    *model = NULL;
}

#if CONFIG_DNN_ONNX_D3D12
static void append_d3d12_dml_ep(ONNXModel *onnx_model)
{
    DnnContext *ctx = onnx_model->ctx;
    AVHWFramesContext *frames_ctx;
    AVHWDeviceContext *dev_ctx;
    AVD3D12VADeviceContext *d3d12_hwctx;
    int is_uma = 0;

    if (!ctx->hw_frames_ctx)
        return;

    frames_ctx = (AVHWFramesContext *)ctx->hw_frames_ctx->data;
    dev_ctx = frames_ctx->device_ctx;
    if (dev_ctx->type != AV_HWDEVICE_TYPE_D3D12VA) {
        av_log(ctx, AV_LOG_WARNING,
               "dnn_onnx_d3d12: hw_frames_ctx is not backed by a D3D12VA "
               "device; falling back to host I/O\n");
        return;
    }
    d3d12_hwctx = (AVD3D12VADeviceContext *)dev_ctx->hwctx;

    if (ff_dnn_onnx_d3d12_probe(d3d12_hwctx->device, DNN_ONNX_D3D12_TENSOR_GPU, &is_uma, ctx) < 0)
        return;

    onnx_model->hw_ctx = ff_dnn_onnx_d3d12_create(d3d12_hwctx->device, DNN_ONNX_D3D12_TENSOR_GPU, ctx);
    if (!onnx_model->hw_ctx)
        return;

    if (ff_dnn_onnx_d3d12_append_ep(onnx_model->hw_ctx, onnx_model->session_options) < 0) {
        av_log(ctx, AV_LOG_WARNING,
               "Failed to register the DirectML EP on the frames' D3D12 "
               "device; D3D12 hardware-frame input will fail to configure, "
               "only software-frame input can use the default-device DirectML EP\n");
        ff_dnn_onnx_d3d12_free(&onnx_model->hw_ctx);
        return;
    }

    ctx->zero_copy_negotiated = 1;
    av_log(ctx, AV_LOG_INFO,
           "Using DirectML execution provider on the frames' own D3D12 device%s\n",
           is_uma ? " (UMA)" : "");
}
#endif

#if ORT_API_VERSION >= 22
/*
 * Registers a plugin execution provider library (e.g. the MIGraphX EP that
 * Windows ML installs) and appends the device_id-th GPU device it exposes.
 */
static int append_plugin_ep_unlocked(ONNXModel *onnx_model, const char *library, const char *ep_name)
{
    DnnContext *ctx = onnx_model->ctx;
    const OrtEpDevice *const *devices;
    const OrtEpDevice **devices_before = NULL;
    const OrtEpDevice *selected = NULL;
    const OrtHardwareDevice *hw;
    const char *desc;
    size_t nb_devices, nb_devices_before;
    int gpu_index = 0;
    OrtStatus *status;
#ifdef _WIN32
    wchar_t *wlibrary = NULL;
#endif

    /* The OrtEnv is shared by the whole process, so remember which devices
     * exist before the registration and only pick from the new ones. */
    status = g_ort->GetEpDevices(onnx_model->env, &devices, &nb_devices_before);
    if (status)
        goto fail;
    if (nb_devices_before) {
        devices_before = av_memdup(devices, nb_devices_before * sizeof(*devices));
        if (!devices_before)
            return AVERROR(ENOMEM);
    }

    onnx_model->ep_registration = av_asprintf("%s.%p", ep_name, (void *)onnx_model);
    if (!onnx_model->ep_registration) {
        av_free(devices_before);
        return AVERROR(ENOMEM);
    }
#ifdef _WIN32
    if (utf8towchar(library, &wlibrary) || !wlibrary) {
        av_freep(&onnx_model->ep_registration);
        av_free(devices_before);
        return AVERROR(ENOMEM);
    }
    status = g_ort->RegisterExecutionProviderLibrary(onnx_model->env,
                                                     onnx_model->ep_registration, wlibrary);
    av_free(wlibrary);
#else
    status = g_ort->RegisterExecutionProviderLibrary(onnx_model->env,
                                                     onnx_model->ep_registration, library);
#endif
    if (status) {
        av_freep(&onnx_model->ep_registration);
        goto fail;
    }

    status = g_ort->GetEpDevices(onnx_model->env, &devices, &nb_devices);
    if (status)
        goto fail;
    for (size_t i = 0; i < nb_devices && !selected; i++) {
        const OrtHardwareDevice *hw = g_ort->EpDevice_Device(devices[i]);
        const char *name = g_ort->EpDevice_EpName(devices[i]);
        int is_new = 1;

        for (size_t j = 0; j < nb_devices_before; j++)
            is_new &= devices[i] != devices_before[j];
        av_log(ctx, AV_LOG_DEBUG, "EP device %zu: %s, hardware type %d%s\n", i, name,
               (int)g_ort->HardwareDevice_Type(hw), is_new ? ", added by this registration" : "");
        /* Some plugin EPs, such as the MIGraphX one from Windows ML, take the
         * registration name as their EP name. */
        if (!is_new || (strcmp(name, ep_name) && strcmp(name, onnx_model->ep_registration)) ||
            g_ort->HardwareDevice_Type(hw) != OrtHardwareDeviceType_GPU)
            continue;
        if (gpu_index++ == ctx->device_id)
            selected = devices[i];
    }
    av_free(devices_before);
    devices_before = NULL;
    if (!selected) {
        av_log(ctx, AV_LOG_WARNING, "'%s' provides no %s GPU device with index %d\n",
               library, ep_name, ctx->device_id);
        return AVERROR(ENODEV);
    }

    status = g_ort->SessionOptionsAppendExecutionProvider_V2(onnx_model->session_options,
                                                             onnx_model->env, &selected, 1,
                                                             NULL, NULL, 0);
    if (status)
        goto fail;

    hw = g_ort->EpDevice_Device(selected);
    desc = g_ort->GetKeyValue(g_ort->HardwareDevice_Metadata(hw), "Description");
    av_log(ctx, AV_LOG_INFO, "Using %s from '%s' on device %d (%s)\n",
           ep_name, library, ctx->device_id, desc ? desc : "unknown GPU");
    return 0;

fail:
    av_free(devices_before);
    av_log(ctx, AV_LOG_WARNING, "%s\n", g_ort->GetErrorMessage(status));
    g_ort->ReleaseStatus(status);
    return AVERROR_EXTERNAL;
}

/* Guards UnregisterExecutionProviderLibrary() in dnn_free_model_onnx(). */
static int append_plugin_ep(ONNXModel *onnx_model, const char *library, const char *ep_name)
{
    int ret;
    ff_mutex_lock(&g_ort_ep_mutex);
    ret = append_plugin_ep_unlocked(onnx_model, library, ep_name);
    ff_mutex_unlock(&g_ort_ep_mutex);
    return ret;
}
#endif

static int get_input_onnx(DNNModel *model, DNNData *input, const char *input_name)
{
    ONNXModel  *onnx_model = (ONNXModel *)model;
    DnnContext        *ctx = onnx_model->ctx;
    OrtTypeInfo *type_info = NULL;
    const OrtTensorTypeAndShapeInfo *tensor_info = NULL;
    size_t num_dims;
    size_t input_count = 0;
    size_t input_index = 0;
    int    found_input = 0;
    int64_t *dims;
    ONNXTensorElementDataType tensor_type;
    OrtStatus *status;

    if (!input_name || !*input_name) {
        av_log(ctx, AV_LOG_ERROR, "ONNX input name is not specified\n");
        return AVERROR(EINVAL);
    }

    if (onnx_model->input_resolved) {
        *input = onnx_model->input_info;
        return 0;
    }

    status = g_ort->SessionGetInputCount(onnx_model->session, &input_count);
    if (status != NULL) {
        const char *msg = g_ort->GetErrorMessage(status);
        av_log(ctx, AV_LOG_ERROR, "Failed to get input count: %s\n", msg);
        g_ort->ReleaseStatus(status);
        return AVERROR(EINVAL);
    }

    for (size_t i = 0; i < input_count; i++) {
        char *name = NULL;
        status = g_ort->SessionGetInputName(onnx_model->session, i,
                                            onnx_model->allocator, &name);
        if (status != NULL) {
            g_ort->ReleaseStatus(status);
            continue;
        }
        if (!strcmp(name, input_name)) {
            input_index = i;
            found_input = 1;
        }
        onnx_model->allocator->Free(onnx_model->allocator, name);
        if (found_input)
            break;
    }

    if (!found_input) {
        av_log(ctx, AV_LOG_ERROR, "Input name '%s' not found in ONNX model\n",
               input_name);
        return AVERROR(EINVAL);
    }

    status = g_ort->SessionGetInputTypeInfo(onnx_model->session, input_index,
                                            &type_info);
    if (status != NULL) {
        const char *msg = g_ort->GetErrorMessage(status);
        av_log(ctx, AV_LOG_ERROR, "Failed to get input type info: %s\n", msg);
        g_ort->ReleaseStatus(status);
        return AVERROR(EINVAL);
    }

    status = g_ort->CastTypeInfoToTensorInfo(type_info, &tensor_info);
    if (status != NULL) {
        g_ort->ReleaseTypeInfo(type_info);
        g_ort->ReleaseStatus(status);
        return AVERROR(EINVAL);
    }

    status = g_ort->GetDimensionsCount(tensor_info, &num_dims);
    if (status != NULL) {
        g_ort->ReleaseTypeInfo(type_info);
        g_ort->ReleaseStatus(status);
        return AVERROR(EINVAL);
    }

    if (num_dims != 4) {
        avpriv_report_missing_feature(ctx, "Support for %zu dimensional input", num_dims);
        g_ort->ReleaseTypeInfo(type_info);
        return AVERROR(ENOSYS);
    }

    dims = av_malloc(num_dims * sizeof(int64_t));
    if (!dims) {
        g_ort->ReleaseTypeInfo(type_info);
        return AVERROR(ENOMEM);
    }

    g_ort->GetDimensions(tensor_info, dims, num_dims);
    g_ort->GetTensorElementType(tensor_info, &tensor_type);

    if (dims[0] > 1) {
        av_log(ctx, AV_LOG_ERROR,
               "ONNX model has fixed batch size %"PRId64", but the backend "
               "only supports a batch size of 1\n", dims[0]);
        av_free(dims);
        g_ort->ReleaseTypeInfo(type_info);
        return AVERROR(ENOSYS);
    }

    for (size_t i = 1; i < num_dims; i++) {
        if (dims[i] > INT_MAX) {
            av_log(ctx, AV_LOG_ERROR,
                   "ONNX model input dimension %zu (%"PRId64") is too large to be represented\n",
                   i, dims[i]);
            av_free(dims);
            g_ort->ReleaseTypeInfo(type_info);
            return AVERROR(ENOSYS);
        }
    }

    /*
     * The ONNX backend assumes a 4-D NCHW input tensor (the rank check
     * above already rejects anything else).
     */
    input->layout = DL_NCHW;
    input->dims[0] = dims[0] > 0 ? dims[0] : 1;
    input->dims[1] = dims[1] > 0 ? dims[1] : 3;
    input->dims[2] = dims[2] > 0 ? dims[2] : -1;
    input->dims[3] = dims[3] > 0 ? dims[3] : -1;

    if (tensor_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
        input->dt = DNN_FLOAT;
    } else if (tensor_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8) {
        input->dt = DNN_UINT8;
    } else {
        av_log(ctx, AV_LOG_ERROR, "Unsupported input tensor data type, "
               "only float and uint8 are supported\n");
        av_free(dims);
        g_ort->ReleaseTypeInfo(type_info);
        return AVERROR(ENOSYS);
    }

    /*
     * The DCO_RGB setting below is only consulted by the dnn_detect and dnn_classify;
     * the dnn_processing path lets the source AVFrame pixel format determine the
     * tensor channel order, so both RGB24 and BGR24 inputs work transparently
     * for that flow.
     */
    input->order = DCO_RGB;
    av_free(dims);
    g_ort->ReleaseTypeInfo(type_info);

    onnx_model->input_info = *input;
    onnx_model->input_resolved = 1;
    return 0;
}

static int fill_model_input_onnx(ONNXModel *onnx_model, ONNXRequestItem *request)
{
    LastLevelTaskItem       *lltask = NULL;
    TaskItem                  *task = NULL;
    ONNXInferRequest *infer_request = NULL;
    DNNData                   input = { 0 };
    DnnContext                 *ctx = onnx_model->ctx;
    int ret, width_idx, height_idx, channel_idx;
    int64_t input_shape[4];
    size_t input_tensor_size;
    OrtMemoryInfo *memory_info;
    OrtStatus *status;

    lltask = (LastLevelTaskItem *)ff_queue_pop_front(onnx_model->lltask_queue);
    if (!lltask) {
        ret = AVERROR(EINVAL);
        goto err;
    }
    request->lltask = lltask;
    task = lltask->task;
    infer_request = request->infer_request;

    ret = get_input_onnx(&onnx_model->model, &input, task->input_name);
    if (ret != 0) {
        goto err;
    }

    width_idx   = dnn_get_width_idx_by_layout(input.layout);
    height_idx  = dnn_get_height_idx_by_layout(input.layout);
    channel_idx = dnn_get_channel_idx_by_layout(input.layout);

    if (input.dims[height_idx] < 0)
        input.dims[height_idx] = task->in_frame->height;
    if (input.dims[width_idx] < 0)
        input.dims[width_idx] = task->in_frame->width;

    if (input.dims[0] <= 0 || input.dims[channel_idx] <= 0 ||
        input.dims[height_idx] <= 0 || input.dims[width_idx] <= 0) {
        av_log(ctx, AV_LOG_ERROR, "ONNX input tensor has a non-positive dimension\n");
        ret = AVERROR(EINVAL);
        goto err;
    }

    ret = av_image_check_size((unsigned)input.dims[width_idx],
                              (unsigned)input.dims[height_idx], 0, ctx);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR, "ONNX input image dimensions %dx%d are not supported\n",
               input.dims[width_idx], input.dims[height_idx]);
        goto err;
    }

    input_shape[0] = input.dims[0];
    input_shape[1] = input.dims[channel_idx];
    input_shape[2] = input.dims[height_idx];
    input_shape[3] = input.dims[width_idx];

#if CONFIG_DNN_ONNX_D3D12
    /*
     * task->in_frame may lack hw_frames_ctx (e.g. get_output_onnx()'s
     * shape probe); such frames fall through to the host-memory tensor
     * path, which still works via the DML EP from
     * ff_dnn_onnx_d3d12_append_ep(), just without zero-copy.
     */
    if (ctx->zero_copy_negotiated && task->in_frame->hw_frames_ctx) {
        ret = ff_dnn_onnx_d3d12_config(onnx_model->hw_ctx,
                                        task->in_frame->width, task->in_frame->height,
                                        task->out_frame->width, task->out_frame->height,
                                        input.dt, input.layout, input.dims[channel_idx]);
        if (ret < 0)
            goto err;

        ret = ff_dnn_onnx_d3d12_fill_input(onnx_model->hw_ctx, task->in_frame,
                                            &infer_request->hw_in_tensor,
                                            &infer_request->hw_out_tensor);
        if (ret < 0)
            goto err;

        return 0;
    }
#endif

    /*
     * Build the byte count with checked size_t multiplications instead of
     * multiplying four int64_t shape values in one expression.
     */
    input_tensor_size = (input.dt == DNN_UINT8) ? sizeof(uint8_t) : sizeof(float);
    if (av_size_mult(input_tensor_size, (size_t)input_shape[0], &input_tensor_size) < 0 ||
        av_size_mult(input_tensor_size, (size_t)input_shape[1], &input_tensor_size) < 0 ||
        av_size_mult(input_tensor_size, (size_t)input_shape[2], &input_tensor_size) < 0 ||
        av_size_mult(input_tensor_size, (size_t)input_shape[3], &input_tensor_size) < 0) {
        av_log(ctx, AV_LOG_ERROR, "ONNX input tensor size overflows\n");
        ret = AVERROR(EINVAL);
        goto err;
    }

    input.data = av_malloc(input_tensor_size);
    if (!input.data) {
        ret = AVERROR(ENOMEM);
        goto err;
    }
    infer_request->input_data = input.data;

    switch (onnx_model->model.func_type) {
    case DFT_PROCESS_FRAME:
        input.scale = (input.dt == DNN_UINT8) ? 1 : 255;
        if (task->do_ioproc) {
            if (onnx_model->model.frame_pre_proc != NULL) {
                ret = onnx_model->model.frame_pre_proc(task->in_frame, &input,
                                                       onnx_model->model.filter_ctx);
            } else {
                ret = ff_proc_from_frame_to_dnn(task->in_frame, &input, ctx);
            }
            if (ret < 0)
                goto err;
        }
        break;
    case DFT_ANALYTICS_DETECT:
        ret = ff_frame_to_dnn_detect(task->in_frame, &input, ctx);
        if (ret < 0)
            goto err;
        break;
    case DFT_ANALYTICS_CLASSIFY:
        ret = ff_frame_to_dnn_classify(task->in_frame, &input, lltask->bbox_index, ctx);
        if (ret < 0)
            goto err;
        break;
    default:
        avpriv_report_missing_feature(ctx, "model function type %d", onnx_model->model.func_type);
        ret = AVERROR(ENOSYS);
        goto err;
    }

    status = g_ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &memory_info);
    if (status != NULL) {
        ret = AVERROR(ENOMEM);
        goto err;
    }

    status = g_ort->CreateTensorWithDataAsOrtValue(
        memory_info, input.data, input_tensor_size,
        input_shape, 4,
        (input.dt == DNN_UINT8) ? ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8
                                : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT,
        &infer_request->input_tensor);

    g_ort->ReleaseMemoryInfo(memory_info);

    if (status != NULL) {
        const char *msg = g_ort->GetErrorMessage(status);
        av_log(ctx, AV_LOG_ERROR, "Failed to create input tensor: %s\n", msg);
        g_ort->ReleaseStatus(status);
        ret = AVERROR(ENOMEM);
        goto err;
    }

    return 0;

err:
    onnx_free_request(infer_request);
    return ret;
}

static int onnx_start_inference(void *args)
{
    ONNXRequestItem        *request = (ONNXRequestItem *)args;
    ONNXInferRequest *infer_request = NULL;
    LastLevelTaskItem       *lltask = NULL;
    TaskItem                  *task = NULL;
    ONNXModel           *onnx_model = NULL;
    DnnContext                 *ctx = NULL;
    OrtStatus *status;
    const char *input_names[1];
    int ret = DNN_GENERIC_ERROR;

    if (!request) {
        av_log(NULL, AV_LOG_ERROR, "ONNXRequestItem is NULL\n");
        return AVERROR(EINVAL);
    }

    infer_request = request->infer_request;
    lltask = request->lltask;
    task = lltask->task;
    onnx_model = (ONNXModel *)task->model;
    ctx = onnx_model->ctx;

    if (!task->input_name || !task->output_names || !task->output_names[0]) {
        av_log(ctx, AV_LOG_ERROR,
               "ONNX backend: input/output tensor name was not resolved at load time\n");
        return AVERROR(EINVAL);
    }

#if CONFIG_DNN_ONNX_D3D12
    if (infer_request->hw_in_tensor) {
        if (!infer_request->hw_out_tensor) {
            av_log(ctx, AV_LOG_ERROR, "D3D12 output tensor is NULL\n");
            return DNN_GENERIC_ERROR;
        }
    } else
#endif
    if (!infer_request->input_tensor) {
        av_log(ctx, AV_LOG_ERROR, "Input tensor is NULL\n");
        return DNN_GENERIC_ERROR;
    }

    if (!onnx_model->output_resolved) {
        size_t output_count = 0;
        int    found_output = 0;

        status = g_ort->SessionGetOutputCount(onnx_model->session, &output_count);
        if (status != NULL) {
            const char *msg = g_ort->GetErrorMessage(status);
            av_log(ctx, AV_LOG_ERROR, "Failed to get output count: %s\n", msg);
            g_ort->ReleaseStatus(status);
            return AVERROR(EINVAL);
        }

        for (uint32_t req = 0; req < task->nb_output; req++) {
            found_output = 0;
            for (size_t i = 0; i < output_count; i++) {
                char *name = NULL;
                status = g_ort->SessionGetOutputName(onnx_model->session, i,
                                                     onnx_model->allocator, &name);
                if (status != NULL) {
                    g_ort->ReleaseStatus(status);
                    continue;
                }
                if (!strcmp(name, task->output_names[req]))
                    found_output = 1;
                onnx_model->allocator->Free(onnx_model->allocator, name);
                if (found_output)
                    break;
            }
            if (!found_output) {
                av_log(ctx, AV_LOG_ERROR,
                       "Output name '%s' not found in ONNX model\n",
                       task->output_names[req]);
                return AVERROR(EINVAL);
            }
        }

        onnx_model->output_resolved = 1;
    }

    input_names[0] = task->input_name;

#if CONFIG_DNN_ONNX_D3D12
    if (infer_request->hw_in_tensor) {
        return ff_dnn_onnx_d3d12_run(onnx_model->hw_ctx, onnx_model->session,
                                      input_names[0], task->output_names[0],
                                      infer_request->hw_in_tensor,
                                      infer_request->hw_out_tensor);
    }
#endif

    /* ORT writes task->nb_output result handles into this array; it must be
     * allocated (and NULL-initialised) before Run() so ORT owns each slot. */
    av_freep(&infer_request->output_tensors);
    infer_request->output_tensors = av_calloc(task->nb_output,
                                              sizeof(*infer_request->output_tensors));
    if (!infer_request->output_tensors) {
        infer_request->nb_outputs = 0;
        return AVERROR(ENOMEM);
    }
    infer_request->nb_outputs = task->nb_output;

    status = g_ort->Run(onnx_model->session, NULL,
        input_names, (const OrtValue *const *)&infer_request->input_tensor, 1,
        task->output_names, task->nb_output, infer_request->output_tensors);

    if (status != NULL) {
        const char *msg = g_ort->GetErrorMessage(status);
        av_log(ctx, AV_LOG_ERROR, "ONNX inference failed: %s\n", msg);
        g_ort->ReleaseStatus(status);
        goto err;
    }

    return 0;

err:
    av_freep(&infer_request->output_tensors);
    infer_request->nb_outputs = 0;
    return ret;
}

static void infer_completion_callback(void *args)
{
    ONNXRequestItem  *request = (ONNXRequestItem *)args;
    LastLevelTaskItem *lltask = request->lltask;
    TaskItem            *task = lltask->task;
    DNNData          *outputs = NULL;
    ONNXInferRequest *infer_request = request->infer_request;
    ONNXModel           *onnx_model = (ONNXModel *)task->model;
    DnnContext                 *ctx = onnx_model->ctx;
    OrtTensorTypeAndShapeInfo *tensor_info;
    ONNXTensorElementDataType tensor_type;
    size_t num_dims;
    int64_t *dims;
    OrtStatus *status;
    int ret = 0;

#if CONFIG_DNN_ONNX_D3D12
    if (infer_request->hw_in_tensor) {
        ret = ff_dnn_onnx_d3d12_writeback(onnx_model->hw_ctx, task->out_frame);
        if (ret < 0)
            av_log(ctx, AV_LOG_ERROR, "D3D12 writeback failed (%d)\n", ret);
        ff_dnn_complete_lltask(task, ret);
        goto err;
    }
#endif

    outputs = av_calloc(infer_request->nb_outputs, sizeof(*outputs));
    if (!outputs) {
        av_log(ctx, AV_LOG_ERROR, "Failed to allocate output DNNData array\n");
        goto err;
    }

    for (uint32_t i = 0; i < infer_request->nb_outputs; i++) {
        status = g_ort->GetTensorTypeAndShape(infer_request->output_tensors[i],
                                              &tensor_info);
        if (status != NULL) {
            av_log(ctx, AV_LOG_ERROR, "Failed to get output tensor[%u] type/shape\n", i);
            g_ort->ReleaseStatus(status);
            goto err;
        }

        status = g_ort->GetDimensionsCount(tensor_info, &num_dims);
        if (status != NULL) {
            av_log(ctx, AV_LOG_ERROR, "Failed to get output tensor[%u] dimension count\n", i);
            g_ort->ReleaseStatus(status);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        dims = av_malloc(num_dims * sizeof(int64_t));
        if (!dims) {
            av_log(ctx, AV_LOG_ERROR, "Failed to allocate dims array\n");
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        status = g_ort->GetDimensions(tensor_info, dims, num_dims);
        if (status != NULL) {
            av_log(ctx, AV_LOG_ERROR, "Failed to get output tensor[%u] dimensions\n", i);
            g_ort->ReleaseStatus(status);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        for (size_t d = 0; d < num_dims; d++) {
            if (dims[d] < 0 || dims[d] > INT_MAX) {
                av_log(ctx, AV_LOG_ERROR,
                       "Output tensor[%u] dimension %zu (%"PRId64") is out of representable range\n",
                       i, d, dims[d]);
                av_free(dims);
                g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
                goto err;
            }
        }

        status = g_ort->GetTensorElementType(tensor_info, &tensor_type);
        if (status != NULL) {
            av_log(ctx, AV_LOG_ERROR, "Failed to get output tensor[%u] element type\n", i);
            g_ort->ReleaseStatus(status);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }
        if (tensor_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            outputs[i].dt = DNN_FLOAT;
        } else if (tensor_type == ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8) {
            outputs[i].dt = DNN_UINT8;
        } else {
            av_log(ctx, AV_LOG_ERROR,
                   "Unsupported output tensor[%u] data type, "
                   "only float and uint8 are supported\n", i);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        if (outputs[i].dt == DNN_UINT8 &&
            onnx_model->model.func_type != DFT_PROCESS_FRAME) {
            av_log(ctx, AV_LOG_ERROR,
                   "UINT8 output tensors are only supported for frame processing\n");
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        if (i == 0 && ctx->zero_copy_negotiated && onnx_model->model.func_type == DFT_PROCESS_FRAME &&
            (num_dims != 4 || dims[1] != 1)) {
            av_log(ctx, AV_LOG_ERROR,
                   "D3D12 zero-copy requires a [1,1,H,W] output tensor, got rank %zu with dims[1]=%"PRId64"\n",
                   num_dims, num_dims > 1 ? dims[1] : 0);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        /* Output is interpreted as NCHW, matching the input assumption. */
        outputs[i].layout = DL_NCHW;
        outputs[i].order  = DCO_RGB;

        if (num_dims == 4) {
            outputs[i].dims[0] = dims[0];
            outputs[i].dims[1] = dims[1];
            outputs[i].dims[2] = dims[2];
            outputs[i].dims[3] = dims[3];
        } else if (num_dims == 3) {
            /* Some detection models output [1, N, D]; promote it to [1, 1, N, D]. */
            outputs[i].dims[0] = dims[0];
            outputs[i].dims[1] = 1;
            outputs[i].dims[2] = dims[1];
            outputs[i].dims[3] = dims[2];
        } else if (num_dims == 2) {
            /* [N, C] -> [N, C, 1, 1] */
            outputs[i].dims[0] = dims[0];
            outputs[i].dims[1] = dims[1];
            outputs[i].dims[2] = 1;
            outputs[i].dims[3] = 1;
        } else if (num_dims == 1) {
            /* [C] -> [1, C, 1, 1] */
            outputs[i].dims[0] = 1;
            outputs[i].dims[1] = dims[0];
            outputs[i].dims[2] = 1;
            outputs[i].dims[3] = 1;
        } else {
            avpriv_report_missing_feature(ctx,
                "Support for %zu-dimensional output (tensor[%u])", num_dims, i);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        if (outputs[i].dims[0] != 1) {
            av_log(ctx, AV_LOG_ERROR,
                   "Output tensor[%u] batch size %d unsupported, must be 1\n",
                   i, outputs[i].dims[0]);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        status = g_ort->GetTensorMutableData(infer_request->output_tensors[i], &outputs[i].data);
        if (status != NULL) {
            av_log(ctx, AV_LOG_ERROR, "Failed to get tensor[%u] data pointer\n", i);
            g_ort->ReleaseStatus(status);
            av_free(dims);
            g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
            goto err;
        }

        av_free(dims);
        g_ort->ReleaseTensorTypeAndShapeInfo(tensor_info);
    }

    switch (onnx_model->model.func_type) {
    case DFT_PROCESS_FRAME:
        if (task->do_ioproc) {
            outputs[0].scale = (outputs[0].dt == DNN_UINT8) ? 1 : 255;
            if (onnx_model->model.frame_post_proc != NULL) {
                ret = onnx_model->model.frame_post_proc(task->out_frame, outputs, onnx_model->model.filter_ctx);
            } else {
                ret = ff_proc_from_dnn_to_frame(task->out_frame, outputs, ctx);
            }
        } else {
            task->out_frame->width  = outputs[0].dims[dnn_get_width_idx_by_layout(outputs[0].layout)];
            task->out_frame->height = outputs[0].dims[dnn_get_height_idx_by_layout(outputs[0].layout)];
        }
        break;
    case DFT_ANALYTICS_DETECT:
        ret = onnx_model->model.detect_post_proc(task->in_frame, outputs,
                                                 infer_request->nb_outputs,
                                                 onnx_model->model.filter_ctx);
        if (ret < 0)
            goto err;
        break;
    case DFT_ANALYTICS_CLASSIFY:
        if (!onnx_model->model.classify_post_proc) {
            av_log(ctx, AV_LOG_ERROR, "classify filter needs to provide classify_post_proc\n");
            goto err;
        }
        onnx_model->model.classify_post_proc(task->in_frame, outputs,
                                             request->lltask->bbox_index,
                                             onnx_model->model.filter_ctx);
        break;
    default:
        avpriv_report_missing_feature(ctx, "model function type %d", onnx_model->model.func_type);
        goto err;
    }

    ff_dnn_complete_lltask(task, ret);

err:
    av_freep(&outputs);
    av_freep(&request->lltask);
    onnx_free_request(infer_request);
    if (ff_safe_queue_push_back(onnx_model->request_queue, request) < 0) {
        destroy_request_item(&request);
        av_log(ctx, AV_LOG_ERROR, "Unable to push back request_queue.\n");
    }
}

static int execute_model_onnx(ONNXModel *onnx_model, ONNXRequestItem *request, Queue *lltask_queue)
{
    LastLevelTaskItem *lltask;
    TaskItem *task = NULL;
    int ret = 0;

    if (ff_queue_size(lltask_queue) == 0) {
        if (ff_safe_queue_push_back(onnx_model->request_queue, request) < 0) {
            destroy_request_item(&request);
        }
        return 0;
    }

    /* Drain all lltasks for the current frame. */
    for (;;) {
        lltask = (LastLevelTaskItem *)ff_queue_peek_front(lltask_queue);
        if (lltask == NULL) {
            av_log(NULL, AV_LOG_ERROR, "Failed to get LastLevelTaskItem\n");
            ret = AVERROR(EINVAL);
            goto err;
        }
        task = lltask->task;

        ret = fill_model_input_onnx(onnx_model, request);
        if (ret != 0) {
            goto err;
        }

        if (task->async) {
            avpriv_report_missing_feature(onnx_model->ctx, "ONNX async inference");
            ret = AVERROR(ENOSYS);
            goto err;
        }

        ret = onnx_start_inference((void *)request);
        if (ret != 0) {
            goto err;
        }
        infer_completion_callback(request);

        if (ff_queue_size(lltask_queue) == 0) {
            break;
        }
        request = (ONNXRequestItem *)ff_safe_queue_pop_front(onnx_model->request_queue);
    }

    return (task->inference_done == task->inference_todo) ? 0 : DNN_GENERIC_ERROR;

err:
    av_freep(&request->lltask);
    onnx_free_request(request->infer_request);
    if (ff_safe_queue_push_back(onnx_model->request_queue, request) < 0) {
        destroy_request_item(&request);
    }
    return ret;
}

static int get_output_onnx(DNNModel *model, const char *input_name, int input_width, int input_height,
                           const char *output_name, int *output_width, int *output_height)
{
    int ret = 0;
    ONNXModel    *onnx_model = (ONNXModel *)model;
    DnnContext          *ctx = onnx_model->ctx;
    TaskItem            task = { 0 };
    ONNXRequestItem *request = NULL;
    DNNExecBaseParams exec_params = {
        .input_name   = input_name,
        .output_names = &output_name,
        .nb_output    = 1,
        .in_frame     = NULL,
        .out_frame    = NULL,
    };

    ret = ff_dnn_fill_gettingoutput_task(&task, &exec_params, onnx_model, input_height, input_width, ctx);
    if (ret != 0) {
        goto err;
    }

    ret = extract_lltask_from_task(DFT_PROCESS_FRAME, &task, onnx_model->lltask_queue, NULL);
    if (ret != 0) {
        av_log(ctx, AV_LOG_ERROR, "Unable to extract last level task from task.\n");
        goto err;
    }

    request = (ONNXRequestItem *)ff_safe_queue_pop_front(onnx_model->request_queue);
    if (!request) {
        av_log(ctx, AV_LOG_ERROR, "Unable to get infer request.\n");
        ret = AVERROR(EINVAL);
        goto err;
    }

    ret = execute_model_onnx(onnx_model, request, onnx_model->lltask_queue);
    *output_width = task.out_frame->width;
    *output_height = task.out_frame->height;

err:
    av_frame_free(&task.out_frame);
    av_frame_free(&task.in_frame);
    return ret;
}

static ONNXInferRequest *onnx_create_inference_request(void)
{
    ONNXInferRequest *request = av_mallocz(sizeof(ONNXInferRequest));
    if (!request)
        return NULL;
    return request;
}

static DNNModel *dnn_load_model_onnx(DnnContext *ctx, DNNFunctionType func_type, AVFilterContext *filter_ctx)
{
    DNNModel       *model = NULL;
    ONNXModel *onnx_model = NULL;
    ONNXRequestItem *item = NULL;
    ONNXOptions  *options = &ctx->onnx_option;
    OrtStatus *status;

    ff_thread_once(&g_ort_init_once, init_ort_api);
    if (!g_ort) {
        av_log(ctx, AV_LOG_ERROR, "Failed to get ONNX Runtime API\n");
        return NULL;
    }

    onnx_model = av_mallocz(sizeof(ONNXModel));
    if (!onnx_model)
        return NULL;

    model = &onnx_model->model;
    onnx_model->ctx = ctx;

    if (ctx->nireq > 1) {
        av_log(ctx, AV_LOG_WARNING,
               "nireq=%d is not supported by the ONNX Runtime backend, "
               "which only allocates a single, synchronous inference "
               "request. Rolling back to nireq=1.\n", ctx->nireq);
    }
    ctx->nireq = 1;

    status = g_ort->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "FFmpeg", &onnx_model->env);
    if (status != NULL) {
        av_log(ctx, AV_LOG_ERROR, "Failed to create ONNX Runtime environment\n");
        goto fail;
    }

    status = g_ort->CreateSessionOptions(&onnx_model->session_options);
    if (status != NULL) {
        av_log(ctx, AV_LOG_ERROR, "Failed to create session options\n");
        goto fail;
    }

    if (options->num_threads > 0 &&
        (!ctx->device || av_strcasecmp(ctx->device, "cpu") == 0)) {
        g_ort->SetIntraOpNumThreads(onnx_model->session_options, options->num_threads);
    }
    if (options->ep_library && (!ctx->device || av_strcasecmp(ctx->device, "migraphx") != 0))
        av_log(ctx, AV_LOG_WARNING, "ep_library is only used with device=migraphx, ignoring it\n");
    g_ort->SetSessionGraphOptimizationLevel(onnx_model->session_options, ORT_ENABLE_ALL);

    /*
     * device=dml is registered below exactly like cuda/vitisai, but with
     * one extra detail: if ctx->hw_frames_ctx is already set,
     * append_d3d12_dml_ep() binds the DirectML EP directly to that D3D12
     * device, instead of letting ONNX Runtime pick its own default one.
     */
    if (ctx->device && av_strcasecmp(ctx->device, "cpu") != 0) {
        if (av_strcasecmp(ctx->device, "cuda") == 0) {
            if (g_ort->SessionOptionsAppendExecutionProvider_CUDA) {
                OrtCUDAProviderOptions cuda_options;
                memset(&cuda_options, 0, sizeof(cuda_options));
                cuda_options.device_id = ctx->device_id;

                status = g_ort->SessionOptionsAppendExecutionProvider_CUDA(
                    onnx_model->session_options, &cuda_options);
                if (status != NULL) {
                    const char *msg = g_ort->GetErrorMessage(status);
                    av_log(ctx, AV_LOG_WARNING, "Failed to enable CUDA (device %d): %s. Falling back to CPU\n",
                           ctx->device_id, msg);
                    g_ort->ReleaseStatus(status);
                } else {
                    av_log(ctx, AV_LOG_INFO, "Using CUDA execution provider on device %d\n", ctx->device_id);
                }
            } else {
                av_log(ctx, AV_LOG_WARNING, "CUDA provider function not available in this ONNX Runtime API version. Falling back to CPU\n");
            }
        } else if (av_strcasecmp(ctx->device, "dml") == 0) {
#ifdef _WIN32
            const char* dml_options_keys[] = {"device_id"};
            const char* dml_options_values[] = {NULL};
            char device_id_str[32];
            snprintf(device_id_str, sizeof(device_id_str), "%d", ctx->device_id);
            dml_options_values[0] = device_id_str;

            /* DirectML cannot use ORT's memory-pattern optimizer and only
             * supports sequential execution. */
            status = g_ort->SetSessionExecutionMode(onnx_model->session_options, ORT_SEQUENTIAL);
            if (status)
                g_ort->ReleaseStatus(status);
            status = g_ort->DisableMemPattern(onnx_model->session_options);
            if (status)
                g_ort->ReleaseStatus(status);

#if CONFIG_DNN_ONNX_D3D12
            /* No-op unless the filter already set ctx->hw_frames_ctx via
             * ff_dnn_set_hw_frames_ctx(); if set, binds the DirectML EP to
             * that device so tensor I/O can stay in VRAM. */
            append_d3d12_dml_ep(onnx_model);
#endif

            if (ctx->zero_copy_negotiated) {
                /* Device-bound DirectML EP already appended above. */
            } else if (g_ort->SessionOptionsAppendExecutionProvider) {
                status = g_ort->SessionOptionsAppendExecutionProvider(
                    onnx_model->session_options, "DML",
                    dml_options_keys, dml_options_values, 1);
                if (status != NULL) {
                    const char *msg = g_ort->GetErrorMessage(status);
                    av_log(ctx, AV_LOG_WARNING, "Failed to enable DirectML (device %d): %s. Falling back to CPU\n",
                           ctx->device_id, msg);
                    g_ort->ReleaseStatus(status);
                } else {
                    av_log(ctx, AV_LOG_INFO, "Using DirectML execution provider on device %d\n", ctx->device_id);
                }
            } else {
                av_log(ctx, AV_LOG_WARNING, "DirectML provider function not available in this ONNX Runtime API version. Falling back to CPU\n");
            }
#else
            av_log(ctx, AV_LOG_WARNING, "DirectML is only available on Windows. Falling back to CPU\n");
#endif
        } else if (av_strcasecmp(ctx->device, "vitisai") == 0) {
            if (g_ort->SessionOptionsAppendExecutionProvider) {
                status = g_ort->SessionOptionsAppendExecutionProvider(
                    onnx_model->session_options, "VitisAI",
                    NULL, NULL, 0);
                if (status != NULL) {
                    const char *msg = g_ort->GetErrorMessage(status);
                    av_log(ctx, AV_LOG_WARNING,
                           "Failed to enable VitisAI EP: %s. Falling back to CPU\n", msg);
                    g_ort->ReleaseStatus(status);
                } else {
                    av_log(ctx, AV_LOG_INFO, "Using VitisAI execution provider (AMD Ryzen AI NPU)\n");
                }
            } else {
                av_log(ctx, AV_LOG_WARNING,
                       "VitisAI provider function not available in this ONNX Runtime API version. Falling back to CPU.\n");
            }
        } else if (av_strcasecmp(ctx->device, "migraphx") == 0) {
            const char* migraphx_options_keys[] = {"device_id"};
            const char* migraphx_options_values[] = {NULL};
            char device_id_str[32];
            snprintf(device_id_str, sizeof(device_id_str), "%d", ctx->device_id);
            migraphx_options_values[0] = device_id_str;

            if (options->ep_library) {
#if ORT_API_VERSION >= 22
                if (append_plugin_ep(onnx_model, options->ep_library, "MIGraphXExecutionProvider") < 0)
                    av_log(ctx, AV_LOG_WARNING,
                           "Failed to enable the MIGraphX plugin execution provider. Falling back to CPU\n");
#else
                av_log(ctx, AV_LOG_WARNING,
                       "ep_library requires FFmpeg to be built against ONNX Runtime 1.22 or later. "
                       "Falling back to CPU\n");
#endif
            } else if (g_ort->SessionOptionsAppendExecutionProvider) {
                /* OrtMIGraphXProviderOptions changed layout in ONNX Runtime 1.23,
                 * so use the string-keyed API, which accepts MIGraphX since 1.23. */
                status = g_ort->SessionOptionsAppendExecutionProvider(
                    onnx_model->session_options, "MIGraphX",
                    migraphx_options_keys, migraphx_options_values, 1);
                if (status != NULL) {
                    const char *msg = g_ort->GetErrorMessage(status);
                    av_log(ctx, AV_LOG_WARNING,
                           "Failed to enable MIGraphX (device %d): %s. MIGraphX requires ONNX Runtime 1.23 "
                           "or later built with MIGraphX support, or a MIGraphX plugin execution provider "
                           "set with ep_library. Falling back to CPU\n",
                           ctx->device_id, msg);
                    g_ort->ReleaseStatus(status);
                } else {
                    av_log(ctx, AV_LOG_INFO, "Using MIGraphX execution provider on device %d\n", ctx->device_id);
                }
            } else {
                av_log(ctx, AV_LOG_WARNING,
                       "MIGraphX provider function not available in this ONNX Runtime API version. Falling back to CPU\n");
            }
        } else {
#ifdef _WIN32
            av_log(ctx, AV_LOG_WARNING,
                   "Unknown device '%s'. Supported: cpu, cuda, dml, vitisai, migraphx. Using CPU\n",
                   ctx->device);
#else
            av_log(ctx, AV_LOG_WARNING,
                   "Unknown device '%s'. Supported: cpu, cuda, vitisai, migraphx. Using CPU\n",
                   ctx->device);
#endif
        }
    } else {
        av_log(ctx, AV_LOG_INFO, "Using CPU execution provider\n");
    }

#ifdef _WIN32
    {
        wchar_t *wfilename = NULL;
        if (utf8towchar(ctx->model_filename, &wfilename)) {
            av_log(ctx, AV_LOG_ERROR, "Failed to convert model filename to UTF-16\n");
            goto fail;
        }
        if (!wfilename) {
            av_log(ctx, AV_LOG_ERROR, "Failed to convert model filename to UTF-16\n");
            goto fail;
        }

        status = g_ort->CreateSession(onnx_model->env, wfilename,
                                      onnx_model->session_options, &onnx_model->session);
        av_free(wfilename);
    }
#else
    status = g_ort->CreateSession(onnx_model->env, ctx->model_filename,
                                  onnx_model->session_options, &onnx_model->session);
#endif
    if (status != NULL) {
        const char *msg = g_ort->GetErrorMessage(status);
        av_log(ctx, AV_LOG_ERROR, "Failed to create ONNX session: %s\n", msg);
        g_ort->ReleaseStatus(status);
        goto fail;
    }

    status = g_ort->GetAllocatorWithDefaultOptions(&onnx_model->allocator);
    if (status != NULL) {
        av_log(ctx, AV_LOG_ERROR, "Failed to get allocator\n");
        goto fail;
    }

    /*
     * The ONNX backend binds exactly one input tensor to Run(), so only
     * single-input models are supported.
     */
    {
        size_t input_count = 0;
        status = g_ort->SessionGetInputCount(onnx_model->session, &input_count);
        if (status != NULL) {
            const char *msg = g_ort->GetErrorMessage(status);
            av_log(ctx, AV_LOG_ERROR, "Failed to get model input count: %s\n", msg);
            g_ort->ReleaseStatus(status);
            goto fail;
        }
        if (input_count == 0) {
            av_log(ctx, AV_LOG_ERROR, "ONNX model exposes no input tensors\n");
            goto fail;
        }
        if (input_count > 1) {
            av_log(ctx, AV_LOG_ERROR,
                   "ONNX model exposes %zu input tensors; the ONNX backend "
                   "supports single-input models only.\n",
                   input_count);
            goto fail;
        }
    }

    /* Auto-detect the input tensor name when the user did not pass input=NAME. */
    if (!ctx->model_inputname || !*ctx->model_inputname) {
        char *name = NULL;
        status = g_ort->SessionGetInputName(onnx_model->session, 0,
                                            onnx_model->allocator, &name);
        if (status != NULL) {
            const char *msg = g_ort->GetErrorMessage(status);
            av_log(ctx, AV_LOG_ERROR, "Failed to get model input name: %s\n", msg);
            g_ort->ReleaseStatus(status);
            goto fail;
        }
        av_freep(&ctx->model_inputname);
        ctx->model_inputname = av_strdup(name);
        onnx_model->allocator->Free(onnx_model->allocator, name);
        if (!ctx->model_inputname)
            goto fail;
        av_log(ctx, AV_LOG_INFO, "Auto-detected ONNX input tensor '%s'\n",
               ctx->model_inputname);
    }

    /* Auto-detect the output tensor name when the user did not pass output=NAME. */
    if (!ctx->model_outputnames) {
        size_t output_count = 0;
        char *name = NULL;
        status = g_ort->SessionGetOutputCount(onnx_model->session, &output_count);
        if (status != NULL) {
            const char *msg = g_ort->GetErrorMessage(status);
            av_log(ctx, AV_LOG_ERROR, "Failed to get model output count: %s\n", msg);
            g_ort->ReleaseStatus(status);
            goto fail;
        }
        if (output_count == 0) {
            av_log(ctx, AV_LOG_ERROR, "ONNX model exposes no output tensors\n");
            goto fail;
        }
        status = g_ort->SessionGetOutputName(onnx_model->session, 0,
                                             onnx_model->allocator, &name);
        if (status != NULL) {
            const char *msg = g_ort->GetErrorMessage(status);
            av_log(ctx, AV_LOG_ERROR, "Failed to get model output name: %s\n", msg);
            g_ort->ReleaseStatus(status);
            goto fail;
        }
        ctx->model_outputnames = av_calloc(1, sizeof(*ctx->model_outputnames));
        if (!ctx->model_outputnames) {
            onnx_model->allocator->Free(onnx_model->allocator, name);
            goto fail;
        }
        ctx->model_outputnames[0] = av_strdup(name);
        onnx_model->allocator->Free(onnx_model->allocator, name);
        if (!ctx->model_outputnames[0]) {
            av_freep(&ctx->model_outputnames);
            goto fail;
        }
        ctx->nb_outputs = 1;
        if (output_count == 1) {
            av_log(ctx, AV_LOG_INFO, "Auto-detected ONNX output tensor '%s'\n",
                   ctx->model_outputnames[0]);
        } else {
            av_log(ctx, AV_LOG_WARNING,
                   "ONNX model exposes %zu output tensors; auto-using index 0 ('%s'). "
                   "Specify output=NAME to choose a different one.\n",
                   output_count, ctx->model_outputnames[0]);
        }
    }

    onnx_model->request_queue = ff_safe_queue_create();
    if (!onnx_model->request_queue) {
        goto fail;
    }

    item = av_mallocz(sizeof(ONNXRequestItem));
    if (!item) {
        goto fail;
    }
    item->lltask = NULL;
    item->infer_request = onnx_create_inference_request();
    if (!item->infer_request) {
        av_log(ctx, AV_LOG_ERROR, "Failed to allocate memory for ONNX inference request\n");
        goto fail;
    }
    item->exec_module.start_inference = &onnx_start_inference;
    item->exec_module.callback = &infer_completion_callback;
    item->exec_module.args = item;

    if (ff_safe_queue_push_back(onnx_model->request_queue, item) < 0) {
        goto fail;
    }
    item = NULL;

    onnx_model->task_queue = ff_queue_create();
    if (!onnx_model->task_queue) {
        goto fail;
    }

    onnx_model->lltask_queue = ff_queue_create();
    if (!onnx_model->lltask_queue) {
        goto fail;
    }

    model->get_input  = &get_input_onnx;
    model->get_output = &get_output_onnx;
    model->filter_ctx = filter_ctx;
    model->func_type  = func_type;

    return model;

fail:
    if (item) {
        destroy_request_item(&item);
    }
    dnn_free_model_onnx(&model);
    return NULL;
}

static int dnn_execute_model_onnx(const DNNModel *model, DNNExecBaseParams *exec_params)
{
    ONNXModel *onnx_model = (ONNXModel *)model;
    DnnContext *ctx = onnx_model->ctx;
    TaskItem *task;
    ONNXRequestItem *request;
    int ret = 0;

    ret = ff_check_exec_params(ctx, DNN_ONNX, model->func_type, exec_params);
    if (ret != 0) {
        av_log(ctx, AV_LOG_ERROR, "Exec parameter checking failed.\n");
        return ret;
    }

    task = av_malloc(sizeof(TaskItem));
    if (!task) {
        av_log(ctx, AV_LOG_ERROR, "Unable to alloc memory for task item.\n");
        return AVERROR(ENOMEM);
    }

    ret = ff_dnn_fill_task(task, exec_params, onnx_model, 0, 1);
    if (ret != 0) {
        av_freep(&task);
        av_log(ctx, AV_LOG_ERROR, "Unable to fill task.\n");
        return ret;
    }

    ret = ff_queue_push_back(onnx_model->task_queue, task);
    if (ret < 0) {
        av_freep(&task);
        av_log(ctx, AV_LOG_ERROR, "Unable to push back task_queue.\n");
        return ret;
    }

    ret = extract_lltask_from_task(model->func_type, task, onnx_model->lltask_queue, exec_params);
    if (ret != 0) {
        av_log(ctx, AV_LOG_ERROR, "Unable to extract last level task from task.\n");
        return ret;
    }

    /* No lltasks queued, nothing to infer. */
    if (ff_queue_size(onnx_model->lltask_queue) == 0) {
        return 0;
    }

    request = (ONNXRequestItem *)ff_safe_queue_pop_front(onnx_model->request_queue);
    if (!request) {
        av_log(ctx, AV_LOG_ERROR, "Unable to get infer request.\n");
        return AVERROR(EINVAL);
    }

    return execute_model_onnx(onnx_model, request, onnx_model->lltask_queue);
}

static DNNAsyncStatusType dnn_get_result_onnx(const DNNModel *model, AVFrame **in, AVFrame **out, int *status)
{
    ONNXModel *onnx_model = (ONNXModel *)model;
    return ff_dnn_get_result_common(onnx_model->task_queue, in, out, status);
}

static int dnn_flush_onnx(const DNNModel *model)
{
    ONNXModel *onnx_model = (ONNXModel *)model;
    ONNXRequestItem *request;

    if (ff_queue_size(onnx_model->lltask_queue) == 0)
        return 0;

    request = (ONNXRequestItem *)ff_safe_queue_pop_front(onnx_model->request_queue);
    if (!request) {
        av_log(onnx_model->ctx, AV_LOG_ERROR, "Unable to get infer request.\n");
        return AVERROR(EINVAL);
    }

    return execute_model_onnx(onnx_model, request, onnx_model->lltask_queue);
}

const DNNModule ff_dnn_backend_onnx = {
    .clazz = DNN_DEFINE_CLASS(dnn_onnx),
    .type = DNN_ONNX,
    .load_model = dnn_load_model_onnx,
    .execute_model = dnn_execute_model_onnx,
    .get_result = dnn_get_result_onnx,
    .flush = dnn_flush_onnx,
    .free_model = dnn_free_model_onnx,
};
