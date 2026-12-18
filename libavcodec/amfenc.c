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

#include "libavutil/avassert.h"
#include "libavutil/imgutils.h"
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext_amf.h"
#include "libavutil/hwcontext_amf_internal.h"
#if CONFIG_D3D11VA
#include "libavutil/hwcontext_d3d11va.h"
#endif
#if CONFIG_DXVA2
#define COBJMACROS
#include "libavutil/hwcontext_dxva2.h"
#endif
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "libavutil/thread.h"
#include "libavutil/time.h"

#include "amfenc.h"
#include "encode.h"

#include <AMF/components/PreAnalysis.h>

#define AMF_AV_FRAME_REF    L"av_frame_ref"
#define PTS_PROP            L"PtsProp"

#if CONFIG_D3D11VA
#include <d3d11.h>
#endif

#ifdef _WIN32
#include "compat/w32dlfcn.h"
#else
#include <dlfcn.h>
#endif

#define FFMPEG_AMF_WRITER_ID L"ffmpeg_amf"


const enum AVPixelFormat ff_amf_pix_fmts[] = {
    AV_PIX_FMT_NV12,
    AV_PIX_FMT_YUV420P,
#if CONFIG_D3D11VA
    AV_PIX_FMT_D3D11,
#endif
#if CONFIG_DXVA2
    AV_PIX_FMT_DXVA2_VLD,
#endif
    AV_PIX_FMT_P010,
    AV_PIX_FMT_AMF_SURFACE,
    AV_PIX_FMT_BGR0,
    AV_PIX_FMT_RGB0,
    AV_PIX_FMT_BGRA,
    AV_PIX_FMT_ARGB,
    AV_PIX_FMT_RGBA,
    AV_PIX_FMT_X2BGR10,
    AV_PIX_FMT_RGBAF16,
    AV_PIX_FMT_NONE
};

static AVMutex encoder_index_mutex = AV_MUTEX_INITIALIZER;
static unsigned long long next_encoder_index;

static int amf_init_encoder(AVCodecContext *avctx)
{
    AMFEncoderContext  *ctx = avctx->priv_data;
    const wchar_t      *codec_id = NULL;
    AMF_RESULT          res;
    enum AVPixelFormat  pix_fmt;
    AVHWDeviceContext  *hw_device_ctx = (AVHWDeviceContext*)ctx->device_ctx_ref->data;
    AVAMFDeviceContext *amf_device_ctx = (AVAMFDeviceContext *)hw_device_ctx->hwctx;
    int                 alloc_size;
    wchar_t             name[512];
    unsigned long long  encoder_index;

    ff_mutex_lock(&encoder_index_mutex);
    encoder_index = next_encoder_index++;
    ff_mutex_unlock(&encoder_index_mutex);

    alloc_size = swprintf(name, amf_countof(name), L"%ls%llu", PTS_PROP, encoder_index) + 1;
    ctx->pts_property_name = av_memdup(name, alloc_size * sizeof(wchar_t));
    if(!ctx->pts_property_name)
        return AVERROR(ENOMEM);

    alloc_size = swprintf(name, amf_countof(name), L"%ls%llu", AMF_AV_FRAME_REF, encoder_index) + 1;
    ctx->av_frame_property_name = av_memdup(name, alloc_size * sizeof(wchar_t));
    if(!ctx->av_frame_property_name)
        return AVERROR(ENOMEM);

    switch (avctx->codec->id) {
        case AV_CODEC_ID_H264:
            codec_id = AMFVideoEncoderVCE_AVC;
            break;
        case AV_CODEC_ID_HEVC:
            codec_id = AMFVideoEncoder_HEVC;
            break;
        case AV_CODEC_ID_AV1 :
            codec_id = AMFVideoEncoder_AV1;
            break;
        default:
            break;
    }
    AMF_RETURN_IF_FALSE(ctx, codec_id != NULL, AVERROR(EINVAL), "Codec %d is not supported\n", avctx->codec->id);

    if (avctx->hw_frames_ctx)
        pix_fmt = ((AVHWFramesContext*)avctx->hw_frames_ctx->data)->sw_format;
    else
        pix_fmt = avctx->pix_fmt;

    if (pix_fmt == AV_PIX_FMT_P010) {
        AMF_RETURN_IF_FALSE(ctx, amf_device_ctx->version >= AMF_MAKE_FULL_VERSION(1, 4, 32, 0), AVERROR_UNKNOWN, "10-bit encoder is not supported by AMD GPU drivers versions lower than 23.30.\n");
    }

    ctx->format = av_av_to_amf_format(pix_fmt);
    AMF_RETURN_IF_FALSE(ctx, ctx->format != AMF_SURFACE_UNKNOWN, AVERROR(EINVAL),
                        "Format %s is not supported\n", av_get_pix_fmt_name(pix_fmt));
    // TODO: pass YUV420P input to AMF again once GPUOpen-LibrariesAndSDKs/AMF#631
    // is fixed: with pre-analysis, AMF's conversion of it to NV12 intermittently
    // stalls or deadlocks the encoder.
    if (avctx->pix_fmt == AV_PIX_FMT_YUV420P)
        ctx->format = AMF_SURFACE_NV12;

    res = amf_device_ctx->factory->pVtbl->CreateComponent(amf_device_ctx->factory, amf_device_ctx->context, codec_id, &ctx->encoder);
    AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR_ENCODER_NOT_FOUND, "CreateComponent(%ls) failed with error %d\n", codec_id, res);

    ctx->submitted_frame = 0;
    ctx->encoded_frame = 0;
    ctx->eof = 0;

    return 0;
}

int av_cold ff_amf_encode_close(AVCodecContext *avctx)
{
    AMFEncoderContext *ctx = avctx->priv_data;

    if (ctx->pending_input) {
        AMF_IFACE_CALL(ctx->pending_input, Release);
        ctx->pending_input = NULL;
        ctx->pending_input_frame = NULL;
    }

    if (ctx->encoder) {
        ctx->encoder->pVtbl->Terminate(ctx->encoder);
        ctx->encoder->pVtbl->Release(ctx->encoder);
        ctx->encoder = NULL;
    }

    for (int i = 0; i < ctx->nb_attached_frames; i++)
        av_frame_free(&ctx->attached_frames[i]);
    av_freep(&ctx->attached_frames);
    ctx->nb_attached_frames = 0;

    av_fifo_freep2(&ctx->timestamp_list);

    if (ctx->retry_output) {
        AMF_IFACE_CALL(ctx->retry_output, Release);
        ctx->retry_output = NULL;
    }
    av_buffer_unref(&ctx->device_ctx_ref);
    av_freep(&ctx->pts_property_name);
    av_freep(&ctx->av_frame_property_name);

    return 0;
}

int ff_amf_get_lookahead_depth_max(AVCodecContext *avctx, AMFComponent *encoder, amf_uint64 runtime_version, amf_int64 *out_max)
{
    if (!encoder || !out_max)
        return AVERROR(EINVAL);

    *out_max = MAX_LOOKAHEAD_DEPTH;
#if AMF_VERSION_ATLEAST(1, 5, 3)
    const AMFPropertyInfo *prop_info = NULL;
    AMF_RESULT res;

    if (runtime_version >= AMF_MAKE_FULL_VERSION(1, 5, 3, 0)) {
        res = encoder->pVtbl->GetPropertyInfo(encoder, AMF_PA_LOOKAHEAD_BUFFER_DEPTH, &prop_info);
        if (res == AMF_OK && prop_info && prop_info->type == AMF_VARIANT_INT64) {
            *out_max = prop_info->maxValue.int64Value;
        } else {
            av_log(avctx, AV_LOG_DEBUG, "Failed to query maximum lookahead depth, using %d\n", MAX_LOOKAHEAD_DEPTH);
        }
    }
#endif
    return 0;
}

void ff_amf_clamp_lookahead_depth(AVCodecContext *avctx, AMFEncoderContext *ctx)
{
    AVHWDeviceContext *device_ctx = (AVHWDeviceContext *)ctx->device_ctx_ref->data;
    AVAMFDeviceContext *amf_ctx = device_ctx->hwctx;
    amf_int64 hw_max;
    AMF_RESULT res;

    if (ff_amf_get_lookahead_depth_max(avctx, ctx->encoder, amf_ctx->version, &hw_max) == 0 &&
        ctx->pa_lookahead_buffer_depth > hw_max) {
        av_log(avctx, AV_LOG_WARNING,
            "pa_lookahead_buffer_depth %d exceeds supported maximum %lld, clamping\n",
            ctx->pa_lookahead_buffer_depth, (long long)hw_max);
        ctx->pa_lookahead_buffer_depth = (int)hw_max;
    }

    AMF_ASSIGN_PROPERTY_INT64(res, ctx->encoder, AMF_PA_LOOKAHEAD_BUFFER_DEPTH, ctx->pa_lookahead_buffer_depth);
    if (res != AMF_OK)
        av_log(avctx, AV_LOG_WARNING, "Setting lookahead buffer depth failed with error %d\n", res);
}

void ff_amf_fit_async_depth(AVCodecContext *avctx, AMFEncoderContext *ctx)
{
    AVHWDeviceContext *device_ctx = (AVHWDeviceContext *)ctx->device_ctx_ref->data;
    AVAMFDeviceContext *amf_ctx = device_ctx->hwctx;
    // Size async_depth to the lookahead window in two independent steps:
    //   - bump: widen async_depth to fit the lookahead depth read back from the
    //     encoder (the applied value; only present when preanalysis is enabled).
    //   - cap: limit async_depth to the reported maximum + 1 when it can be queried.
    amf_int64 hw_max;
    AMFVariantStruct var = { 0 };
    AMF_RESULT res;

    res = ctx->encoder->pVtbl->GetProperty(ctx->encoder, AMF_PA_LOOKAHEAD_BUFFER_DEPTH, &var);
    if (res == AMF_OK && var.int64Value >= ctx->hwsurfaces_in_queue_max) {
        av_log(avctx, AV_LOG_WARNING,
            "async_depth (%d) too small for lookahead (%lld), increasing to (%lld)\n",
            ctx->hwsurfaces_in_queue_max, (long long)var.int64Value, (long long)(var.int64Value + 1));
        ctx->hwsurfaces_in_queue_max = (int)(var.int64Value + 1);
    }

    if (ff_amf_get_lookahead_depth_max(avctx, ctx->encoder, amf_ctx->version, &hw_max) == 0 &&
        ctx->hwsurfaces_in_queue_max > hw_max + 1) {
        av_log(avctx, AV_LOG_WARNING,
            "async_depth %d exceeds supported range, clamping to %lld\n",
            ctx->hwsurfaces_in_queue_max, (long long)(hw_max + 1));
        ctx->hwsurfaces_in_queue_max = (int)(hw_max + 1);
    }
}

static int amf_copy_surface(AVCodecContext *avctx, const AVFrame *frame,
    AMFSurface* surface)
{
    AMFPlane *plane;
    uint8_t  *dst_data[4] = {0};
    int       dst_linesize[4] = {0};
    int       planes;
    int       i;

    planes = (int)surface->pVtbl->GetPlanesCount(surface);
    av_assert0(planes < FF_ARRAY_ELEMS(dst_data));

    for (i = 0; i < planes; i++) {
        plane = surface->pVtbl->GetPlaneAt(surface, i);
        dst_data[i] = plane->pVtbl->GetNative(plane);
        dst_linesize[i] = plane->pVtbl->GetHPitch(plane);
    }
    if (frame->format == AV_PIX_FMT_YUV420P && AMF_IFACE_CALL(surface, GetFormat) == AMF_SURFACE_NV12) {
        const int chroma_width  = (avctx->width  + 1) >> 1;
        const int chroma_height = (avctx->height + 1) >> 1;
        av_image_copy_plane(dst_data[0], dst_linesize[0], frame->data[0], frame->linesize[0],
                            avctx->width, avctx->height);
        for (int64_t y = 0; y < chroma_height; y++) {
            const uint8_t *u = frame->data[1] + y * frame->linesize[1];
            const uint8_t *v = frame->data[2] + y * frame->linesize[2];
            uint8_t *uv = dst_data[1] + y * dst_linesize[1];
            for (int x = 0; x < chroma_width; x++) {
                uv[2 * x]     = u[x];
                uv[2 * x + 1] = v[x];
            }
        }
        return 0;
    }
    av_image_copy2(dst_data, dst_linesize,
                   frame->data, frame->linesize, frame->format,
                   avctx->width, avctx->height);

    return 0;
}

static int amf_copy_buffer(AVCodecContext *avctx, AVPacket *pkt, AMFBuffer *buffer)
{
    AMFEncoderContext *ctx = avctx->priv_data;
    AMFVariantStruct var = {0};
    int64_t          timestamp = AV_NOPTS_VALUE;
    enum AVPictureType pict_type = 0;
    int              average_qp = -1;

    memcpy(pkt->data, AMF_IFACE_CALL(buffer, GetNative), pkt->size);

    switch (avctx->codec->id) {
    case AV_CODEC_ID_H264:
        buffer->pVtbl->GetProperty(buffer, AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE, &var);
        pkt->flags |= AV_PKT_FLAG_KEY * (var.int64Value == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_IDR);
        pict_type = var.int64Value == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_IDR ? AV_PICTURE_TYPE_I :
                    var.int64Value == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_I ? AV_PICTURE_TYPE_I :
                    var.int64Value == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_P ? AV_PICTURE_TYPE_P :
                    var.int64Value == AMF_VIDEO_ENCODER_OUTPUT_DATA_TYPE_B ? AV_PICTURE_TYPE_B : 0;

        var.int64Value = -1;
        if ((buffer->pVtbl->GetProperty(buffer, AMF_VIDEO_ENCODER_STATISTIC_AVERAGE_QP, &var)) == AMF_OK) {
            average_qp = FFMAX((int)var.int64Value, -1);
        }
        break;
    case AV_CODEC_ID_HEVC:
        buffer->pVtbl->GetProperty(buffer, AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE, &var);
        pkt->flags |= AV_PKT_FLAG_KEY * (var.int64Value == AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE_IDR);
        pict_type = var.int64Value == AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE_IDR ? AV_PICTURE_TYPE_I :
                    var.int64Value == AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE_I ? AV_PICTURE_TYPE_I :
                    var.int64Value == AMF_VIDEO_ENCODER_HEVC_OUTPUT_DATA_TYPE_P ? AV_PICTURE_TYPE_P : 0;

        var.int64Value = -1;
        if ((buffer->pVtbl->GetProperty(buffer, AMF_VIDEO_ENCODER_HEVC_STATISTIC_AVERAGE_QP, &var)) == AMF_OK) {
            average_qp = FFMAX((int)var.int64Value, -1);
        }
        break;
    case AV_CODEC_ID_AV1:
        buffer->pVtbl->GetProperty(buffer, AMF_VIDEO_ENCODER_AV1_OUTPUT_FRAME_TYPE, &var);
        pkt->flags |= AV_PKT_FLAG_KEY * (var.int64Value == AMF_VIDEO_ENCODER_AV1_OUTPUT_FRAME_TYPE_KEY);
        pict_type = var.int64Value == AMF_VIDEO_ENCODER_AV1_OUTPUT_FRAME_TYPE_KEY ? AV_PICTURE_TYPE_I :
                    var.int64Value == AMF_VIDEO_ENCODER_AV1_OUTPUT_FRAME_TYPE_INTRA_ONLY ? AV_PICTURE_TYPE_I :
                    var.int64Value == AMF_VIDEO_ENCODER_AV1_OUTPUT_FRAME_TYPE_INTER ? AV_PICTURE_TYPE_P : 0;

        var.int64Value = -1;
        if ((buffer->pVtbl->GetProperty(buffer, AMF_VIDEO_ENCODER_AV1_STATISTIC_AVERAGE_Q_INDEX, &var)) == AMF_OK) {
            average_qp = FFMAX((int)var.int64Value, -1); // av1 qindex
            if (average_qp >= 0) {
                average_qp = (average_qp > 244) ? (average_qp <= 249 ? 62 : 63) : (average_qp + 3) >> 2; // av1 quantizer
            }
        }
        break;
    default:
        break;
    }

    if (ctx->qp_stats && average_qp >= 0) {
        ff_encode_add_stats_side_data(pkt, average_qp * FF_QP2LAMBDA, NULL, 0, pict_type);
    }

    buffer->pVtbl->GetProperty(buffer, ctx->pts_property_name, &var);

    pkt->pts = var.int64Value; // original pts

    AMF_RETURN_IF_FALSE(ctx, av_fifo_read(ctx->timestamp_list, &timestamp, 1) >= 0,
                        AVERROR_UNKNOWN, "timestamp_list is empty\n");

    // calc dts shift if max_b_frames > 0
    if ((ctx->max_b_frames > 0 || (ctx->pa_enabled && ctx->pa_adaptive_mini_gop == 1)) && ctx->dts_delay == 0) {
        int64_t timestamp_last = AV_NOPTS_VALUE;
        size_t can_read = av_fifo_can_read(ctx->timestamp_list);

        AMF_RETURN_IF_FALSE(ctx, can_read > 0, AVERROR_UNKNOWN,
            "timestamp_list is empty while max_b_frames = %d\n", avctx->max_b_frames);
        av_fifo_peek(ctx->timestamp_list, &timestamp_last, 1, can_read - 1);
        if (timestamp < 0 || timestamp_last < AV_NOPTS_VALUE) {
            return AVERROR(ERANGE);
        }
        ctx->dts_delay = timestamp_last - timestamp;
    }
    pkt->dts = timestamp - ctx->dts_delay;
    return 0;
}

int ff_amf_init_encoder_component(AVCodecContext *avctx, const wchar_t *pa_enable,
                                  const wchar_t *adaptive_minigop,
                                  void (*set_b_frames)(AVCodecContext *avctx,
                                                       int adaptive_disabled))
{
    AMFEncoderContext *ctx = avctx->priv_data;
    AMFVariantStruct   var = { 0 };
    AMF_RESULT         res;

    res = AMF_IFACE_CALL(ctx->encoder, Init, ctx->format, avctx->width, avctx->height);
    if (res != AMF_OK && ctx->preanalysis == -1 &&
        AMF_IFACE_CALL(ctx->encoder, GetProperty, pa_enable, &var) == AMF_OK &&
        var.type == AMF_VARIANT_BOOL && var.boolValue) {
        av_log(avctx, AV_LOG_WARNING, "Init() failed with error %d with pre-analysis, which the usage "
               "enabled; retrying without it.\n", res);
        res = AMF_IFACE_CALL(ctx->encoder, Terminate);
        AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR_EXTERNAL,
                            "encoder->Terminate() failed with error %d\n", res);
        AMF_ASSIGN_PROPERTY_BOOL(res, ctx->encoder, pa_enable, false);
        AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR_EXTERNAL,
                            "Disabling pre-analysis failed with error %d\n", res);
        if (set_b_frames) {
            int adaptive_disabled = 0;
            if (AMF_IFACE_CALL(ctx->encoder, HasProperty, adaptive_minigop)) {
                res = AMF_IFACE_CALL(ctx->encoder, GetProperty, adaptive_minigop, &var);
                if (res != AMF_OK)
                    av_log(avctx, AV_LOG_WARNING, "Reading adaptive mini-GOP failed with error %d\n", res);
                adaptive_disabled = res == AMF_OK && var.type == AMF_VARIANT_BOOL && var.boolValue;
                AMF_ASSIGN_PROPERTY_BOOL(res, ctx->encoder, adaptive_minigop, false);
                AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR_EXTERNAL,
                                    "Disabling adaptive mini-GOP failed with error %d\n", res);
            }
            set_b_frames(avctx, adaptive_disabled);
        }
        res = AMF_IFACE_CALL(ctx->encoder, Init, ctx->format, avctx->width, avctx->height);
    }
    AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR_BUG, "encoder->Init() failed with error %d\n", res);

    res = AMF_IFACE_CALL(ctx->encoder, GetProperty, pa_enable, &var);
    ctx->pa_enabled = res == AMF_OK && var.type == AMF_VARIANT_BOOL && var.boolValue;
    return 0;
}

static int amf_reserve_fifo_slot(AVFifo *fifo)
{
    size_t limit, used;

    if (av_fifo_can_write(fifo))
        return 0;

    limit = (1024 * 1024) / av_fifo_elem_size(fifo);
    used  = av_fifo_can_read(fifo);
    if (used >= limit)
        return AVERROR(ENOSPC);

    return av_fifo_grow2(fifo, FFMIN(limit - used, FFMAX(used, 1)));
}

// amfenc API implementation
int ff_amf_encode_init(AVCodecContext *avctx)
{
    int ret;
    AMFEncoderContext *ctx = avctx->priv_data;
    AVHWDeviceContext   *hwdev_ctx = NULL;

    // hardcoded to current HW queue size - will auto-realloc if too small
    ctx->timestamp_list = av_fifo_alloc2(avctx->max_b_frames + 16, sizeof(int64_t), 0);
    if (!ctx->timestamp_list) {
        return AVERROR(ENOMEM);
    }
    ctx->dts_delay = 0;

    if (avctx->hw_device_ctx) {
        hwdev_ctx = (AVHWDeviceContext*)avctx->hw_device_ctx->data;
        if (hwdev_ctx->type == AV_HWDEVICE_TYPE_AMF)
        {
            ctx->device_ctx_ref = av_buffer_ref(avctx->hw_device_ctx);
        }
        else {
            ret = av_hwdevice_ctx_create_derived(&ctx->device_ctx_ref, AV_HWDEVICE_TYPE_AMF, avctx->hw_device_ctx, 0);
            AMF_RETURN_IF_FALSE(ctx, ret == 0, ret, "Failed to create derived AMF device context: %s\n", av_err2str(ret));
        }
    } else if (avctx->hw_frames_ctx) {
        AVHWFramesContext *frames_ctx = (AVHWFramesContext*)avctx->hw_frames_ctx->data;
        if (frames_ctx->device_ref ) {
            if (frames_ctx->format == AV_PIX_FMT_AMF_SURFACE) {
                ctx->device_ctx_ref = av_buffer_ref(frames_ctx->device_ref);
            }
            else {
                ret = av_hwdevice_ctx_create_derived(&ctx->device_ctx_ref, AV_HWDEVICE_TYPE_AMF, frames_ctx->device_ref, 0);
                AMF_RETURN_IF_FALSE(ctx, ret == 0, ret, "Failed to create derived AMF device context: %s\n", av_err2str(ret));
            }
        }
    }
    else {
        ret = av_hwdevice_ctx_create(&ctx->device_ctx_ref, AV_HWDEVICE_TYPE_AMF, NULL, NULL, 0);
        AMF_RETURN_IF_FALSE(ctx, ret == 0, ret, "Failed to create  hardware device context (AMF) : %s\n", av_err2str(ret));
    }

    if ((ret = amf_init_encoder(avctx)) == 0) {
        return 0;
    }

    ff_amf_encode_close(avctx);
    return ret;
}

static AMF_RESULT amf_set_property_buffer(AMFSurface *object, const wchar_t *name, AMFBuffer *val)
{
    AMF_RESULT res;
    AMFVariantStruct var;
    res = AMFVariantInit(&var);
    if (res == AMF_OK) {
        AMFGuid guid_AMFInterface = IID_AMFInterface();
        AMFInterface *amf_interface;
        res = val->pVtbl->QueryInterface(val, &guid_AMFInterface, (void**)&amf_interface);

        if (res == AMF_OK) {
            res = AMFVariantAssignInterface(&var, amf_interface);
            amf_interface->pVtbl->Release(amf_interface);
        }
        if (res == AMF_OK) {
            res = object->pVtbl->SetProperty(object, name, var);
        }
        AMFVariantClear(&var);
    }
    return res;
}

static AMF_RESULT amf_store_attached_frame_ref(AMFEncoderContext *ctx, const AVFrame *frame,
                                               AMFSurface *surface, AVFrame **attached_frame)
{
    AMF_RESULT res = AMF_OUT_OF_MEMORY;
    int64_t data = 0;
    AVFrame **attached;
    AVFrame *frame_ref;

    attached = av_fast_realloc(ctx->attached_frames, &ctx->attached_frames_size,
                               (ctx->nb_attached_frames + 1) * sizeof(*attached));
    if (!attached)
        return AMF_OUT_OF_MEMORY;
    ctx->attached_frames = attached;

    frame_ref = av_frame_clone(frame);
    if (frame_ref) {
        memcpy(&data, &frame_ref, sizeof(frame_ref)); // store pointer in 8 bytes
        AMF_ASSIGN_PROPERTY_INT64(res, surface, ctx->av_frame_property_name, data);
        if (res == AMF_OK) {
            ctx->attached_frames[ctx->nb_attached_frames++] = frame_ref;
            *attached_frame = frame_ref;
        } else {
            av_frame_free(&frame_ref);
        }
    }
    return res;
}

static void amf_release_attached_frame_ref(AMFEncoderContext *ctx, AVFrame *frame_ref)
{
    if (!frame_ref)
        return;

    for (int i = 0; i < ctx->nb_attached_frames; i++) {
        if (ctx->attached_frames[i] == frame_ref) {
            ctx->attached_frames[i] = ctx->attached_frames[--ctx->nb_attached_frames];
            av_frame_free(&frame_ref);
            return;
        }
    }
}

#if CONFIG_D3D11VA || CONFIG_DXVA2
static void amf_copy_size(const AVFrame *frame, int *width, int *height)
{
    const AVHWFramesContext  *frames = (AVHWFramesContext *)frame->hw_frames_ctx->data;
    const AVPixFmtDescriptor *desc   = av_pix_fmt_desc_get(frames->sw_format);

    *width  = frame->width  & ~((1 << desc->log2_chroma_w) - 1);
    *height = frame->height & ~((1 << desc->log2_chroma_h) - 1);
}
#endif

#if CONFIG_D3D11VA
static int amf_copy_d3d11_texture(AVCodecContext *avctx, const AVFrame *frame,
                                  const D3D11_TEXTURE2D_DESC *desc, int index,
                                  AMFSurface **surface)
{
    AMFEncoderContext      *ctx = avctx->priv_data;
    AVHWDeviceContext      *hw_device_ctx = (AVHWDeviceContext*)ctx->device_ctx_ref->data;
    AVAMFDeviceContext     *amf_device_ctx = (AVAMFDeviceContext *)hw_device_ctx->hwctx;
    AVHWFramesContext      *frames = (AVHWFramesContext*)frame->hw_frames_ctx->data;
    AVD3D11VADeviceContext *d3d11_hwctx = frames->device_ctx->hwctx;
    ID3D11Texture2D        *texture = (ID3D11Texture2D*)frame->data[0];
    ID3D11Resource         *dst;
    D3D11_BOX               box;
    AMFPlane               *plane;
    AMF_RESULT              res;
    int                     w, h;

    res = AMF_IFACE_CALL(amf_device_ctx->context, AllocSurface, AMF_MEMORY_DX11,
                         ctx->format, frame->width, frame->height, surface);
    AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, res == AMF_OUT_OF_MEMORY ? AVERROR(ENOMEM) : AVERROR_EXTERNAL,
                        "AllocSurface() failed with error %d\n", res);

    plane = AMF_IFACE_CALL(*surface, GetPlaneAt, 0);
    if (!plane) {
        AMF_IFACE_CALL(*surface, Release);
        *surface = NULL;
        av_log(avctx, AV_LOG_ERROR, "GetPlaneAt(0) returned NULL\n");
        return AVERROR_EXTERNAL;
    }

    box.left   = 0;
    box.top    = 0;
    box.front  = 0;
    amf_copy_size(frame, &w, &h);
    box.right  = w;
    box.bottom = h;
    box.back   = 1;

    dst = AMF_IFACE_CALL(plane, GetNative);

    d3d11_hwctx->lock(d3d11_hwctx->lock_ctx);
    d3d11_hwctx->device_context->lpVtbl->CopySubresourceRegion(d3d11_hwctx->device_context,
        dst, 0, 0, 0, 0, (ID3D11Resource*)texture, index * desc->MipLevels, &box);
    d3d11_hwctx->unlock(d3d11_hwctx->lock_ctx);
    return 0;
}
#endif

#if CONFIG_DXVA2
static int amf_copy_dxva2_surface(AVCodecContext *avctx, const AVFrame *frame, AMFSurface **surface)
{
    AMFEncoderContext      *ctx = avctx->priv_data;
    AVHWDeviceContext      *hw_device_ctx = (AVHWDeviceContext*)ctx->device_ctx_ref->data;
    AVAMFDeviceContext     *amf_device_ctx = (AVAMFDeviceContext *)hw_device_ctx->hwctx;
    IDirect3DSurface9      *src = (IDirect3DSurface9 *)frame->data[3];
    RECT                    rect = { 0 };
    IDirect3DDevice9       *device;
    AMFPlane               *plane;
    AMF_RESULT              res;
    HRESULT                 hr;
    int                     w, h;

    res = AMF_IFACE_CALL(amf_device_ctx->context, AllocSurface, AMF_MEMORY_DX9,
                         ctx->format, frame->width, frame->height, surface);
    AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, res == AMF_OUT_OF_MEMORY ? AVERROR(ENOMEM) : AVERROR_EXTERNAL,
                        "AllocSurface() failed with error %d\n", res);

    amf_copy_size(frame, &w, &h);
    rect.right  = w;
    rect.bottom = h;
    plane = AMF_IFACE_CALL(*surface, GetPlaneAt, 0);
    hr = plane ? IDirect3DSurface9_GetDevice(src, &device) : E_FAIL;
    if (SUCCEEDED(hr)) {
        hr = IDirect3DDevice9_StretchRect(device, src, &rect, (IDirect3DSurface9 *)AMF_IFACE_CALL(plane, GetNative),
                                          &rect, D3DTEXF_NONE);
        IDirect3DDevice9_Release(device);
    }
    if (FAILED(hr)) {
        AMF_IFACE_CALL(*surface, Release);
        *surface = NULL;
        av_log(avctx, AV_LOG_ERROR, "Failed to copy the DXVA2 surface: %lx\n", (unsigned long)hr);
        return AVERROR_EXTERNAL;
    }
    return 0;
}
#endif

static void amf_discard_input_surface(AMFEncoderContext *ctx, AMFSurface *surface, AVFrame *attached_frame)
{
    amf_release_attached_frame_ref(ctx, attached_frame);
    AMF_IFACE_CALL(surface, Release);
}

static AMF_RESULT amf_set_frame_properties(AVCodecContext *avctx, AMFSurface *surface,
                                           int64_t pts, enum AVPictureType pict_type,
                                           int crop_width, int crop_height)
{
    AMFEncoderContext *ctx = avctx->priv_data;
    int                key = pict_type == AV_PICTURE_TYPE_I && ctx->forced_idr;
    AMF_RESULT         res, err = AMF_OK;

#define SET_FRAME_PROPERTY(type, name, value) do {              \
        AMF_ASSIGN_PROPERTY_##type(res, surface, name, value);  \
        if (res != AMF_OK && err == AMF_OK)                     \
            err = res;                                          \
    } while (0)

    if (crop_width > 0 && crop_height > 0) {
        res = AMF_IFACE_CALL(surface, SetCrop, 0, 0, crop_width, crop_height);
        if (res != AMF_OK)
            err = res;
    }
    AMF_IFACE_CALL(surface, SetPts, pts);

    SET_FRAME_PROPERTY(INT64, ctx->pts_property_name, pts);

    switch (avctx->codec->id) {
    case AV_CODEC_ID_H264:
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_STATISTICS_FEEDBACK, !!ctx->qp_stats);
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_INSERT_AUD, !!ctx->aud);
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_INSERT_SPS, key);
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_INSERT_PPS, key);
        switch (pict_type) {
        case AV_PICTURE_TYPE_I:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_FORCE_PICTURE_TYPE,
                               key ? AMF_VIDEO_ENCODER_PICTURE_TYPE_IDR : AMF_VIDEO_ENCODER_PICTURE_TYPE_I);
            break;
        case AV_PICTURE_TYPE_P:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_FORCE_PICTURE_TYPE, AMF_VIDEO_ENCODER_PICTURE_TYPE_P);
            break;
        case AV_PICTURE_TYPE_B:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_FORCE_PICTURE_TYPE, AMF_VIDEO_ENCODER_PICTURE_TYPE_B);
            break;
        default:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_FORCE_PICTURE_TYPE, AMF_VIDEO_ENCODER_PICTURE_TYPE_NONE);
            break;
        }
        break;
    case AV_CODEC_ID_HEVC:
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_HEVC_STATISTICS_FEEDBACK, !!ctx->qp_stats);
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_HEVC_INSERT_AUD, !!ctx->aud);
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_HEVC_INSERT_HEADER, key);
        switch (pict_type) {
        case AV_PICTURE_TYPE_I:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_HEVC_FORCE_PICTURE_TYPE,
                               key ? AMF_VIDEO_ENCODER_HEVC_PICTURE_TYPE_IDR : AMF_VIDEO_ENCODER_HEVC_PICTURE_TYPE_I);
            break;
        case AV_PICTURE_TYPE_P:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_HEVC_FORCE_PICTURE_TYPE, AMF_VIDEO_ENCODER_HEVC_PICTURE_TYPE_P);
            break;
        default:
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_HEVC_FORCE_PICTURE_TYPE, AMF_VIDEO_ENCODER_HEVC_PICTURE_TYPE_NONE);
            break;
        }
        break;
    case AV_CODEC_ID_AV1:
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_AV1_STATISTICS_FEEDBACK, !!ctx->qp_stats);
        SET_FRAME_PROPERTY(BOOL, AMF_VIDEO_ENCODER_AV1_FORCE_INSERT_SEQUENCE_HEADER, key);
        if (pict_type == AV_PICTURE_TYPE_I) {
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_AV1_FORCE_FRAME_TYPE,
                               key ? AMF_VIDEO_ENCODER_AV1_FORCE_FRAME_TYPE_KEY : AMF_VIDEO_ENCODER_AV1_FORCE_FRAME_TYPE_INTRA_ONLY);
        } else {
            SET_FRAME_PROPERTY(INT64, AMF_VIDEO_ENCODER_AV1_FORCE_FRAME_TYPE, AMF_VIDEO_ENCODER_AV1_FORCE_FRAME_TYPE_NONE);
        }
        break;
    default:
        break;
    }
#undef SET_FRAME_PROPERTY

    if (err != AMF_OK)
        av_log(avctx, AV_LOG_ERROR, "Setting the per-frame properties failed with error %d\n", err);
    return err;
}

static int amf_submit_frame(AVCodecContext *avctx, AVFrame    *frame, AMFSurface **surface_resubmit)
{
    AMFEncoderContext      *ctx = avctx->priv_data;
    AVHWDeviceContext      *hw_device_ctx = (AVHWDeviceContext*)ctx->device_ctx_ref->data;
    AVAMFDeviceContext     *amf_device_ctx = (AVAMFDeviceContext *)hw_device_ctx->hwctx;
    AMFSurface             *surface;
    AMF_RESULT              res;
    int                     ret;
    AVFrame                *attached_frame = NULL;
    int                     hw_surface = 0;
    int                     crop_width = 0, crop_height = 0;
    int                     output_delay = FFMAX(ctx->max_b_frames, 0) + ((avctx->flags & AV_CODEC_FLAG_LOW_DELAY) ? 0 : 1);

// prepare surface from frame
    switch (frame->format) {
#if CONFIG_D3D11VA
    case AV_PIX_FMT_D3D11:
        {
            static const GUID AMFTextureArrayIndexGUID = { 0x28115527, 0xe7c3, 0x4b66, { 0x99, 0xd3, 0x4f, 0x2a, 0xe6, 0xb4, 0x7f, 0xaf } };
            ID3D11Texture2D *texture = (ID3D11Texture2D*)frame->data[0]; // actual texture
            int index = (intptr_t)frame->data[1]; // index is a slice in texture array is - set to tell AMF which slice to use
            AVHWFramesContext *frames;
                av_assert0(frame->hw_frames_ctx       && avctx->hw_frames_ctx &&
                    frame->hw_frames_ctx->data == avctx->hw_frames_ctx->data);
            frames = (AVHWFramesContext*)frame->hw_frames_ctx->data;
            if (ctx->pa_enabled) {
                D3D11_TEXTURE2D_DESC desc;
                texture->lpVtbl->GetDesc(texture, &desc);
                if (!(desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) ||
                    desc.ArraySize > 1 || frames->initial_pool_size) {
                    ret = amf_copy_d3d11_texture(avctx, frame, &desc, index, &surface);
                    if (ret < 0)
                        return ret;
                    break;
                }
            }
                texture->lpVtbl->SetPrivateData(texture, &AMFTextureArrayIndexGUID, sizeof(index), &index);
                res = amf_device_ctx->context->pVtbl->CreateSurfaceFromDX11Native(amf_device_ctx->context, texture, &surface, NULL); // wrap to AMF surface
            AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR(ENOMEM), "CreateSurfaceFromDX11Native() failed  with error %d\n", res);
                hw_surface = 1;
        }
        break;
#endif
#if CONFIG_DXVA2
    case AV_PIX_FMT_DXVA2_VLD:
        {
            IDirect3DSurface9 *texture = (IDirect3DSurface9 *)frame->data[3]; // actual texture
            AVHWFramesContext *frames = frame->hw_frames_ctx ? (AVHWFramesContext*)frame->hw_frames_ctx->data : NULL;
            if (ctx->pa_enabled && frames && frames->initial_pool_size) {
                ret = amf_copy_dxva2_surface(avctx, frame, &surface);
                if (ret < 0)
                    return ret;
                break;
            }
                res = amf_device_ctx->context->pVtbl->CreateSurfaceFromDX9Native(amf_device_ctx->context, texture, &surface, NULL); // wrap to AMF surface
            AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR(ENOMEM), "CreateSurfaceFromDX9Native() failed  with error %d\n", res);
                hw_surface = 1;
        }
        break;
#endif
    case AV_PIX_FMT_AMF_SURFACE:
        {
            surface = (AMFSurface*)frame->data[0];
            surface->pVtbl->Acquire(surface);
            hw_surface = 1;
        }
        break;
    default:
        {
            res = amf_device_ctx->context->pVtbl->AllocSurface(amf_device_ctx->context, AMF_MEMORY_HOST, ctx->format, avctx->width, avctx->height, &surface);
            AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR(ENOMEM), "AllocSurface() failed  with error %d\n", res);
            amf_copy_surface(avctx, frame, surface);
        }
        break;
    }
    if (hw_surface) {
        res = amf_store_attached_frame_ref(ctx, frame, surface, &attached_frame);
        if (res != AMF_OK) {
            av_log(ctx, AV_LOG_ERROR, "Failed to attach the input frame to its surface: %d\n", res);
            AMF_IFACE_CALL(surface, Release);
            return res == AMF_OUT_OF_MEMORY ? AVERROR(ENOMEM) : AVERROR_UNKNOWN;
        }
        // input HW surfaces can be vertically aligned by 16; tell AMF the real size
        crop_width  = frame->width;
        crop_height = frame->height;
    }
        // HDR10 metadata
    if (frame->color_trc == AVCOL_TRC_SMPTE2084) {
        AMFBuffer * hdrmeta_buffer = NULL;
        res = amf_device_ctx->context->pVtbl->AllocBuffer(amf_device_ctx->context, AMF_MEMORY_HOST, sizeof(AMFHDRMetadata), &hdrmeta_buffer);
        if (res == AMF_OK) {
            AMFHDRMetadata * hdrmeta = (AMFHDRMetadata*)hdrmeta_buffer->pVtbl->GetNative(hdrmeta_buffer);
            if (av_amf_extract_hdr_metadata(frame, hdrmeta) == 0) {
                switch (avctx->codec->id) {
                case AV_CODEC_ID_H264:
                    AMF_ASSIGN_PROPERTY_INTERFACE(res, ctx->encoder, AMF_VIDEO_ENCODER_INPUT_HDR_METADATA, hdrmeta_buffer); break;
                case AV_CODEC_ID_HEVC:
                    AMF_ASSIGN_PROPERTY_INTERFACE(res, ctx->encoder, AMF_VIDEO_ENCODER_HEVC_INPUT_HDR_METADATA, hdrmeta_buffer); break;
                case AV_CODEC_ID_AV1:
                    AMF_ASSIGN_PROPERTY_INTERFACE(res, ctx->encoder, AMF_VIDEO_ENCODER_AV1_INPUT_HDR_METADATA, hdrmeta_buffer); break;
                }
                res = amf_set_property_buffer(surface, L"av_frame_hdrmeta", hdrmeta_buffer);
                if (res != AMF_OK) {
                    av_log(ctx, AV_LOG_ERROR, "SetProperty failed for \"av_frame_hdrmeta\" with error %d\n", res);
                    AMF_IFACE_CALL(hdrmeta_buffer, Release);
                    ret = AVERROR_UNKNOWN;
                    goto fail;
                }
            }
            hdrmeta_buffer->pVtbl->Release(hdrmeta_buffer);
        }
    }
    res = amf_set_frame_properties(avctx, surface, frame->pts, frame->pict_type, crop_width, crop_height);
    if (res != AMF_OK) {
        ret = AVERROR_EXTERNAL;
        goto fail;
    }

    ret = amf_reserve_fifo_slot(ctx->timestamp_list);
    if (ret < 0)
        goto fail;

    // submit surface
    res = ctx->encoder->pVtbl->SubmitInput(ctx->encoder, (AMFData*)surface);
    if (res == AMF_INPUT_FULL) { // handle full queue
        //store surface for later submission
        *surface_resubmit = surface;
        ctx->pending_input_frame = attached_frame;
        ctx->pending_input_pts = frame->pts;
        ctx->pending_input_pict_type = frame->pict_type;
        ctx->pending_input_crop_width  = crop_width;
        ctx->pending_input_crop_height = crop_height;
    } else {
        if (res != AMF_OK && res != AMF_NEED_MORE_INPUT) {
            av_log(ctx, AV_LOG_ERROR, "SubmitInput() failed with error %d\n", res);
            ret = AVERROR_UNKNOWN;
            goto fail;
        }
        surface->pVtbl->Release(surface);
            ctx->submitted_frame++;
        ret = av_fifo_write(ctx->timestamp_list, &frame->pts, 1);
            if (ret < 0)
            return ret;
        if(ctx->submitted_frame <= ctx->encoded_frame + output_delay)
            return AVERROR(EAGAIN); // too soon to poll or wait
    }
    return 0;

fail:
    amf_discard_input_surface(ctx, surface, attached_frame);
    return ret;
}

static int amf_submit_frame_locked(AVCodecContext *avctx, AVFrame *frame, AMFSurface **surface_resubmit)
{
    int ret;
    AMFEncoderContext     *ctx = avctx->priv_data;
    AVHWDeviceContext     *hw_device_ctx = (AVHWDeviceContext*)ctx->device_ctx_ref->data;
    AVAMFDeviceContext    *amf_device_ctx = (AVAMFDeviceContext *)hw_device_ctx->hwctx;

    if (amf_device_ctx->lock)
        amf_device_ctx->lock(amf_device_ctx->lock_ctx);
    ret = amf_submit_frame(avctx, frame, surface_resubmit);
    if (amf_device_ctx->unlock)
        amf_device_ctx->unlock(amf_device_ctx->lock_ctx);

    return ret;
}
static AMF_RESULT amf_query_output(AVCodecContext *avctx, AMFBuffer **buffer)
{
    AMFEncoderContext     *ctx = avctx->priv_data;
    AMFData    *data = NULL;
    AMF_RESULT ret = ctx->encoder->pVtbl->QueryOutput(ctx->encoder, &data);
    *buffer = NULL;
    if (data) {
        AMFGuid guid = IID_AMFBuffer();
        AMFVariantStruct var = { 0 };
        data->pVtbl->QueryInterface(data, &guid, (void**)buffer); // query for buffer interface
        data->pVtbl->Release(data);
        if (AMF_IFACE_CALL(*buffer, GetProperty, ctx->av_frame_property_name, &var) == AMF_OK && var.int64Value) {
            AVFrame *frame_ref;
            memcpy(&frame_ref, &var.int64Value, sizeof(frame_ref));
            amf_release_attached_frame_ref(ctx, frame_ref);
        }
        ctx->encoded_frame++;
    }
    return ret;
}

static AMF_RESULT amf_resubmit_input(AVCodecContext *avctx, AMFSurface **surface)
{
    AMFEncoderContext *ctx = avctx->priv_data;
    AVHWDeviceContext *hw_device_ctx = (AVHWDeviceContext *)ctx->device_ctx_ref->data;
    AVAMFDeviceContext *amf_device_ctx = hw_device_ctx->hwctx;
    AMF_RESULT         res;
    int                ret;

    if (amf_device_ctx->lock)
        amf_device_ctx->lock(amf_device_ctx->lock_ctx);
    res = amf_set_frame_properties(avctx, *surface, ctx->pending_input_pts, ctx->pending_input_pict_type,
                                   ctx->pending_input_crop_width, ctx->pending_input_crop_height);
    if (res == AMF_OK)
        res = AMF_IFACE_CALL(ctx->encoder, SubmitInput, (AMFData *)*surface);
    if (amf_device_ctx->unlock)
        amf_device_ctx->unlock(amf_device_ctx->lock_ctx);

    if (res == AMF_OK || res == AMF_NEED_MORE_INPUT) {
        AMF_IFACE_CALL(*surface, Release);
        *surface = NULL;
        ctx->pending_input_frame = NULL;
        ctx->submitted_frame++;
        ret = av_fifo_write(ctx->timestamp_list, &ctx->pending_input_pts, 1);
        av_assert0(ret >= 0);
    }
    return res;
}

int ff_amf_receive_packet(AVCodecContext *avctx, AVPacket *avpkt)
{
    AMFEncoderContext     *ctx = avctx->priv_data;
    AMFSurface *surface = NULL;
    AMF_RESULT  res;
    int         ret;
    AMF_RESULT  res_query;
    AMFBuffer* buffer = NULL;
    AVFrame    *frame = NULL;
    int         block_and_wait;
    int resuming = ctx->pending_input != NULL;
    int output_delay = FFMAX(ctx->max_b_frames, 0) + ((avctx->flags & AV_CODEC_FLAG_LOW_DELAY) ? 0 : 1);

    if (!ctx->encoder)
        return AVERROR(EINVAL);
    if (ctx->retry_output) {
        buffer = ctx->retry_output;
        ret = ff_get_encode_buffer(avctx, avpkt, AMF_IFACE_CALL(buffer, GetSize), 0);
        if (ret < 0)
            return ret;
        ctx->retry_output = NULL;
        ret = amf_copy_buffer(avctx, avpkt, buffer);
        buffer->pVtbl->Release(buffer);
        return ret;
    }
    if (ctx->pending_input) {
        surface = ctx->pending_input;
        ctx->pending_input = NULL;
        goto poll;
    }

get_frame:
    frame = av_frame_alloc();
    if (!frame)
        return AVERROR(ENOMEM);
    ret = ff_encode_get_frame(avctx, frame);
    if(ret < 0){
        if(ret != AVERROR_EOF){
            av_frame_free(&frame);
            if(ret == AVERROR(EAGAIN)){
                if(ctx->submitted_frame <= ctx->encoded_frame + output_delay) // too soon to poll
                    return ret;
            }
        }
    }
    if(ret != AVERROR(EAGAIN)){
        if (!frame->buf[0]) { // submit drain
            if (!ctx->eof) { // submit drain one time only
                if(!ctx->delayed_drain) {
                    res = ctx->encoder->pVtbl->Drain(ctx->encoder);
                    if (res == AMF_INPUT_FULL) {
                        ctx->delayed_drain = 1; // input queue is full: resubmit Drain() in receive loop
                    } else {
                        if (res != AMF_OK) {
                            av_frame_free(&frame);
                            av_log(ctx, AV_LOG_ERROR, "Drain() failed with error %d\n", res);
                            return AVERROR_UNKNOWN;
                        }
                        ctx->eof = 1; // drain started
                    }
                }
            }
        } else { // submit frame
            ret = amf_submit_frame_locked(avctx, frame, &surface);
            if(ret < 0){
                av_frame_free(&frame);
                return ret;
            }
        }
    }
    av_frame_free(&frame);

poll:
    do {
        block_and_wait = 0;
        // poll data
        res_query = amf_query_output(avctx, &buffer);
        if (buffer) {
            ret = ff_get_encode_buffer(avctx, avpkt, AMF_IFACE_CALL(buffer, GetSize), 0);
            if (ret < 0) {
                ctx->retry_output = buffer;
                goto fail;
            }
            ret = amf_copy_buffer(avctx, avpkt, buffer);
            buffer->pVtbl->Release(buffer);

            if (ret < 0) {
                av_log(ctx, AV_LOG_ERROR, "amf_copy_buffer() failed with error %d\n", ret);
                goto fail;
            }
        } else if (res_query != AMF_OK && res_query != AMF_REPEAT && res_query != AMF_EOF) {
            av_log(ctx, AV_LOG_ERROR, "QueryOutput() failed with error %d\n", res_query);
            ret = AVERROR_UNKNOWN;
            goto fail;
        } else if (ctx->delayed_drain || (ctx->eof && res_query != AMF_EOF) || (ctx->nb_attached_frames >= ctx->hwsurfaces_in_queue_max) || surface) {
            block_and_wait = 1;
            if (ctx->delayed_drain) { // try to resubmit drain
                res = ctx->encoder->pVtbl->Drain(ctx->encoder);
                if (res != AMF_INPUT_FULL) {
                    ctx->delayed_drain = 0;
                    if (res != AMF_OK) {
                        av_log(ctx, AV_LOG_ERROR, "Repeated Drain() failed with error %d\n", res);
                        ret = AVERROR_UNKNOWN;
                        goto fail;
                    }
                    ctx->eof = 1; // drain started
                }
            }
            if (surface) {
                res = amf_resubmit_input(avctx, &surface);
                if (res != AMF_OK && res != AMF_NEED_MORE_INPUT && res != AMF_INPUT_FULL) {
                    av_log(avctx, AV_LOG_ERROR, "Resubmitting the input surface failed with error %d\n", res);
                    amf_discard_input_surface(ctx, surface, ctx->pending_input_frame);
                    surface = NULL;
                    ctx->pending_input_frame = NULL;
                    ret = AVERROR_UNKNOWN;
                    goto fail;
                }
            }
            // Only sleep if the driver doesn't support waiting in QueryOutput()
            // or if we already have output data so we will skip calling it.
            if (!ctx->query_timeout_supported || avpkt->data || avpkt->buf) {
                av_usleep(1000);
            }
        }
    } while (block_and_wait);

    if (res_query == AMF_EOF) {
        ret = AVERROR_EOF;
    } else if (buffer == NULL) {
        if (resuming) {
            resuming = 0;
            goto get_frame;
        }
        ret = AVERROR(EAGAIN);
    } else {
        if (surface) {
            res = amf_resubmit_input(avctx, &surface);
            if (res != AMF_OK && res != AMF_NEED_MORE_INPUT && res != AMF_INPUT_FULL)
                av_log(avctx, AV_LOG_WARNING, "Resubmitting the input surface failed with error %d, retrying\n", res);
        }
        ret = 0;
    }

fail:
    ctx->pending_input = surface;
    return ret;
}

const AVCodecHWConfigInternal *const ff_amfenc_hw_configs[] = {
#if CONFIG_D3D11VA
    HW_CONFIG_ENCODER_FRAMES(D3D11, D3D11VA),
    HW_CONFIG_ENCODER_DEVICE(NONE,  D3D11VA),
#endif
#if CONFIG_DXVA2
    HW_CONFIG_ENCODER_FRAMES(DXVA2_VLD, DXVA2),
    HW_CONFIG_ENCODER_DEVICE(NONE,      DXVA2),
#endif
    HW_CONFIG_ENCODER_FRAMES(AMF_SURFACE,   AMF),
    HW_CONFIG_ENCODER_DEVICE(NONE,          AMF),
    NULL,
};
