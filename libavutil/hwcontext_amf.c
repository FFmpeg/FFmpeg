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

#include "mem.h"
#include "buffer.h"
#include "pixfmt.h"
#include "pixdesc.h"
#include "imgutils.h"
#include "hwcontext.h"
#include "hwcontext_amf.h"
#include "hwcontext_internal.h"
#include "hwcontext_amf_internal.h"
#include "internal.h"

#include "libavutil/thread.h"
#include "libavutil/avassert.h"

#include <AMF/core/Surface.h>
#include <AMF/core/Trace.h>

#if CONFIG_VULKAN
#include <AMF/core/VulkanAMF.h>
#include "hwcontext_vulkan.h"
#endif
#if CONFIG_D3D11VA
#include "libavutil/hwcontext_d3d11va.h"
#endif
#if CONFIG_D3D12VA
#include "libavutil/hwcontext_d3d12va.h"
#endif
#if CONFIG_DXVA2
#define COBJMACROS
#include "libavutil/hwcontext_dxva2.h"
#endif
#ifdef _WIN32
#include "compat/w32dlfcn.h"
#else
#include <dlfcn.h>
#endif
#define FFMPEG_AMF_WRITER_ID L"ffmpeg_amf"

typedef struct AMFDevicePriv {
    AVAMFDeviceContext p;
    int                own_context;
#if CONFIG_VULKAN
    AMFVulkanDevice    vk_dev;
#endif
} AMFDevicePriv;

static void amf_lock_default(void *opaque)
{
    ff_mutex_lock((AVMutex*)opaque);
}

static void amf_unlock_default(void *opaque)
{
    ff_mutex_unlock((AVMutex*)opaque);
}

static const AVClass amf_trace_class = {
    .class_name = "AMF",
    .item_name  = av_default_item_name,
    .category   = AV_CLASS_CATEGORY_HWDEVICE,
    .version    = LIBAVUTIL_VERSION_INT,
};

static const AVClass *amf_trace_log_ctx = &amf_trace_class;

static void AMF_CDECL_CALL AMFTraceWriter_Write(AMFTraceWriter *pThis,
    const wchar_t *scope, const wchar_t *message)
{
    av_log(&amf_trace_log_ctx, AV_LOG_DEBUG, "%ls: %ls", scope, message); // \n is provided from AMF
}

static void AMF_CDECL_CALL AMFTraceWriter_Flush(AMFTraceWriter *pThis)
{
}

static const AMFTraceWriterVtbl amf_trace_writer_vtbl = {
    .Write = AMFTraceWriter_Write,
    .Flush = AMFTraceWriter_Flush,
};

static AMFTraceWriter amf_trace_writer = { &amf_trace_writer_vtbl };
static AVMutex        amf_trace_lock   = AV_MUTEX_INITIALIZER;
static int            amf_trace_users;

/**
 * We still need AVHWFramesContext to utilize our hardware memory
 * otherwise, we will receive the error "HW format requires hw_frames_ctx to be non-NULL".
 * (libavfilter\buffersrc.c function query_formats)
*/
typedef struct {
    void *dummy;
} AMFFramesContext;

typedef struct AVAMFFormatMap {
    enum AVPixelFormat       av_format;
    enum AMF_SURFACE_FORMAT  amf_format;
} FormatMap;

const FormatMap format_map[] =
{
    { AV_PIX_FMT_NONE,          AMF_SURFACE_UNKNOWN },
    { AV_PIX_FMT_NV12,          AMF_SURFACE_NV12 },
    { AV_PIX_FMT_BGR0,          AMF_SURFACE_BGRA },
    { AV_PIX_FMT_RGB0,          AMF_SURFACE_RGBA },
    { AV_PIX_FMT_BGRA,          AMF_SURFACE_BGRA },
    { AV_PIX_FMT_ARGB,          AMF_SURFACE_ARGB },
    { AV_PIX_FMT_RGBA,          AMF_SURFACE_RGBA },
    { AV_PIX_FMT_GRAY8,         AMF_SURFACE_GRAY8 },
    { AV_PIX_FMT_YUV420P,       AMF_SURFACE_YUV420P },
    { AV_PIX_FMT_YUYV422,       AMF_SURFACE_YUY2 },
    { AV_PIX_FMT_P010,          AMF_SURFACE_P010 },
    { AV_PIX_FMT_X2BGR10,       AMF_SURFACE_R10G10B10A2 },
    { AV_PIX_FMT_RGBAF16,       AMF_SURFACE_RGBA_F16},
};

enum AMF_SURFACE_FORMAT av_av_to_amf_format(enum AVPixelFormat fmt)
{
    int i;
    for (i = 0; i < amf_countof(format_map); i++) {
        if (format_map[i].av_format == fmt) {
            return format_map[i].amf_format;
        }
    }
    return AMF_SURFACE_UNKNOWN;
}

enum AVPixelFormat av_amf_to_av_format(enum AMF_SURFACE_FORMAT fmt)
{
    int i;
    for (i = 0; i < amf_countof(format_map); i++) {
        if (format_map[i].amf_format == fmt) {
            return format_map[i].av_format;
        }
    }
    return AV_PIX_FMT_NONE;
}

enum AMF_VIDEO_CONVERTER_COLOR_PROFILE_ENUM av_amf_get_color_profile(enum AVColorRange color_range, enum AVColorSpace color_space)
{
    switch (color_space) {
    case AVCOL_SPC_SMPTE170M:
        if (color_range == AVCOL_RANGE_JPEG) {
            return AMF_VIDEO_CONVERTER_COLOR_PROFILE_FULL_601;
        } else {
            return AMF_VIDEO_CONVERTER_COLOR_PROFILE_601;
        }
        break;
    case AVCOL_SPC_BT709:
        if (color_range == AVCOL_RANGE_JPEG) {
            return AMF_VIDEO_CONVERTER_COLOR_PROFILE_FULL_709;
        } else {
            return AMF_VIDEO_CONVERTER_COLOR_PROFILE_709;
        }
        break;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:
        if (color_range == AVCOL_RANGE_JPEG) {
            return AMF_VIDEO_CONVERTER_COLOR_PROFILE_FULL_2020;
        } else {
            return AMF_VIDEO_CONVERTER_COLOR_PROFILE_2020;
        }
        break;

    default:
        return AMF_VIDEO_CONVERTER_COLOR_PROFILE_UNKNOWN;
    }
}

int av_amf_display_mastering_meta_to_hdrmeta(const AVMasteringDisplayMetadata *display_meta, AMFHDRMetadata *hdrmeta)
{
    if (!display_meta || !hdrmeta)
        return AVERROR(EINVAL);

    if (display_meta->has_luminance) {
        const unsigned int luma_den = 10000;
        hdrmeta->maxMasteringLuminance =
            (amf_uint32)(luma_den * av_q2d(display_meta->max_luminance));
        hdrmeta->minMasteringLuminance =
            FFMIN((amf_uint32)(luma_den * av_q2d(display_meta->min_luminance)), hdrmeta->maxMasteringLuminance);
    }

    if (display_meta->has_primaries) {
        const unsigned int chroma_den = 50000;
        hdrmeta->redPrimary[0] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->display_primaries[0][0])), chroma_den);
        hdrmeta->redPrimary[1] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->display_primaries[0][1])), chroma_den);
        hdrmeta->greenPrimary[0] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->display_primaries[1][0])), chroma_den);
        hdrmeta->greenPrimary[1] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->display_primaries[1][1])), chroma_den);
        hdrmeta->bluePrimary[0] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->display_primaries[2][0])), chroma_den);
        hdrmeta->bluePrimary[1] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->display_primaries[2][1])), chroma_den);
        hdrmeta->whitePoint[0] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->white_point[0])), chroma_den);
        hdrmeta->whitePoint[1] =
            FFMIN((amf_uint16)(chroma_den * av_q2d(display_meta->white_point[1])), chroma_den);
    }

    return 0;
}

int av_amf_light_metadata_to_hdrmeta(const AVContentLightMetadata *light_meta, AMFHDRMetadata *hdrmeta)
{
    if (!light_meta || !hdrmeta)
        return AVERROR(EINVAL);

    hdrmeta->maxContentLightLevel = (amf_uint16)light_meta->MaxCLL;
    hdrmeta->maxFrameAverageLightLevel = (amf_uint16)light_meta->MaxFALL;

    return 0;
}

int av_amf_extract_hdr_metadata(const AVFrame *frame, AMFHDRMetadata *hdrmeta)
{
    AVFrameSideData *sidedata;
    AVContentLightMetadata *content_light = NULL;
    AVMasteringDisplayMetadata *mastering_display = NULL;

    if (!frame || !hdrmeta)
        return AVERROR(EINVAL);

    sidedata = av_frame_get_side_data(frame, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
    if (sidedata) {
        mastering_display = (AVMasteringDisplayMetadata *)sidedata->data;
        if (av_amf_display_mastering_meta_to_hdrmeta(mastering_display, hdrmeta) != 0)
            mastering_display = NULL;
    }

    sidedata = av_frame_get_side_data(frame, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL);
    if (sidedata) {
        content_light = (AVContentLightMetadata *)sidedata->data;
        if (av_amf_light_metadata_to_hdrmeta(content_light, hdrmeta) != 0)
            content_light = NULL;
    }

    if (!mastering_display && !content_light)
        return AVERROR(ENODATA);

    return 0;
}

int av_amf_attach_hdr_metadata(AVFrame *frame, const AMFHDRMetadata *hdrmeta) {
    if (!hdrmeta || !frame)
        return AVERROR(EINVAL);

    AVMasteringDisplayMetadata *mastering =
        av_mastering_display_metadata_create_side_data(frame);
    const int chroma_den = 50000;
    const int luma_den = 10000;

    if (!mastering)
      return AVERROR(ENOMEM);

    mastering->display_primaries[0][0] =
        av_make_q(hdrmeta->redPrimary[0], chroma_den);
    mastering->display_primaries[0][1] =
        av_make_q(hdrmeta->redPrimary[1], chroma_den);

    mastering->display_primaries[1][0] =
        av_make_q(hdrmeta->greenPrimary[0], chroma_den);
    mastering->display_primaries[1][1] =
        av_make_q(hdrmeta->greenPrimary[1], chroma_den);

    mastering->display_primaries[2][0] =
        av_make_q(hdrmeta->bluePrimary[0], chroma_den);
    mastering->display_primaries[2][1] =
        av_make_q(hdrmeta->bluePrimary[1], chroma_den);

    mastering->white_point[0] = av_make_q(hdrmeta->whitePoint[0], chroma_den);
    mastering->white_point[1] = av_make_q(hdrmeta->whitePoint[1], chroma_den);

    mastering->max_luminance =
        av_make_q(hdrmeta->maxMasteringLuminance, luma_den);
    mastering->min_luminance =
        av_make_q(hdrmeta->maxMasteringLuminance, luma_den);

    mastering->has_luminance = 1;
    mastering->has_primaries = 1;
    if (hdrmeta->maxContentLightLevel) {
      AVContentLightMetadata *light =
          av_content_light_metadata_create_side_data(frame);

      if (!light)
        return AVERROR(ENOMEM);

      light->MaxCLL = hdrmeta->maxContentLightLevel;
      light->MaxFALL = hdrmeta->maxFrameAverageLightLevel;
    }

    return 0;
}

static const enum AVPixelFormat supported_formats[] = {
    AV_PIX_FMT_NV12,
    AV_PIX_FMT_YUV420P,
    AV_PIX_FMT_BGRA,
    AV_PIX_FMT_RGBA,
    AV_PIX_FMT_BGR0,
    AV_PIX_FMT_P010,
    AV_PIX_FMT_X2BGR10,
    AV_PIX_FMT_RGBAF16,
#if CONFIG_D3D11VA
    AV_PIX_FMT_D3D11,
#endif
#if CONFIG_D3D12VA
    AV_PIX_FMT_D3D12,
#endif
#if CONFIG_DXVA2
    AV_PIX_FMT_DXVA2_VLD,
#endif
};

static const enum AVPixelFormat supported_transfer_formats[] = {
    AV_PIX_FMT_NV12,
    AV_PIX_FMT_YUV420P,
    AV_PIX_FMT_BGRA,
    AV_PIX_FMT_RGBA,
    AV_PIX_FMT_P010,
    AV_PIX_FMT_X2BGR10,
    AV_PIX_FMT_RGBAF16,
    AV_PIX_FMT_NONE,
};

static int amf_frames_get_constraints(AVHWDeviceContext *ctx,
                                       const void *hwconfig,
                                       AVHWFramesConstraints *constraints)
{
    int i;

    constraints->valid_sw_formats = av_malloc_array(FF_ARRAY_ELEMS(supported_formats) + 1,
                                                    sizeof(*constraints->valid_sw_formats));
    if (!constraints->valid_sw_formats)
        return AVERROR(ENOMEM);

    for (i = 0; i < FF_ARRAY_ELEMS(supported_formats); i++)
        constraints->valid_sw_formats[i] = supported_formats[i];
    constraints->valid_sw_formats[FF_ARRAY_ELEMS(supported_formats)] = AV_PIX_FMT_NONE;

    constraints->valid_hw_formats = av_malloc_array(2, sizeof(*constraints->valid_hw_formats));
    if (!constraints->valid_hw_formats)
        return AVERROR(ENOMEM);

    constraints->valid_hw_formats[0] = AV_PIX_FMT_AMF_SURFACE;
    constraints->valid_hw_formats[1] = AV_PIX_FMT_NONE;

    return 0;
}

static void amf_dummy_free(void *opaque, uint8_t *data)
{

}

static AVBufferRef *amf_pool_alloc(void *opaque, size_t size)
{
    AVHWFramesContext *hwfc = (AVHWFramesContext *)opaque;
    AVBufferRef *buf;

    buf = av_buffer_create(NULL, 0, amf_dummy_free, hwfc, AV_BUFFER_FLAG_READONLY);
    if (!buf) {
        av_log(hwfc, AV_LOG_ERROR, "Failed to create buffer for AMF context.\n");
        return NULL;
    }
    return buf;
}

static int amf_frames_init(AVHWFramesContext *ctx)
{
    int i;

    for (i = 0; i < FF_ARRAY_ELEMS(supported_formats); i++) {
        if (ctx->sw_format == supported_formats[i])
            break;
    }
    if (i == FF_ARRAY_ELEMS(supported_formats)) {
        av_log(ctx, AV_LOG_ERROR, "Pixel format '%s' is not supported\n",
               av_get_pix_fmt_name(ctx->sw_format));
        return AVERROR(ENOSYS);
    }

    ffhwframesctx(ctx)->pool_internal =
            av_buffer_pool_init2(sizeof(AMFSurface), ctx,
                                 &amf_pool_alloc, NULL);

    return 0;
}


static int amf_get_buffer(AVHWFramesContext *ctx, AVFrame *frame)
{
    frame->buf[0] = av_buffer_pool_get(ctx->pool);
    if (!frame->buf[0])
        return AVERROR(ENOMEM);

    frame->data[0] = frame->buf[0]->data;
    frame->format  = AV_PIX_FMT_AMF_SURFACE;
    frame->width   = ctx->width;
    frame->height  = ctx->height;
    return 0;
}

static int amf_transfer_get_formats(AVHWFramesContext *ctx,
                                     enum AVHWFrameTransferDirection dir,
                                     enum AVPixelFormat **formats)
{
    enum AVPixelFormat *fmts;
    int i;

    fmts = av_malloc_array(FF_ARRAY_ELEMS(supported_transfer_formats), sizeof(*fmts));
    if (!fmts)
        return AVERROR(ENOMEM);
    for (i = 0; i < FF_ARRAY_ELEMS(supported_transfer_formats); i++)
        fmts[i] = supported_transfer_formats[i];

    *formats = fmts;

    return 0;
}

static void amf_free_amfsurface(void *opaque, uint8_t *data)
{
    AVBufferRef *device_ref = opaque;
    if(!!data){
        AMFSurface *surface = (AMFSurface*)(data);
        surface->pVtbl->Release(surface);
    }
    av_buffer_unref(&device_ref);
}

static int amf_transfer_data_to(AVHWFramesContext *ctx, AVFrame *dst,
                                 const AVFrame *src)
{
    AMFSurface* surface = (AMFSurface*)dst->data[0];
    AVBufferRef *device_ref = NULL;
    AMFPlane *plane;
    uint8_t  *dst_data[4];
    int       dst_linesize[4];
    int       planes;
    int       i;
    int       res;
    int w = FFMIN(dst->width,  src->width);
    int h = FFMIN(dst->height, src->height);

    if (dst->hw_frames_ctx->data != (uint8_t *)ctx || src->format != ctx->sw_format)
        return AVERROR(EINVAL);

    if (!surface) {
        AVHWDeviceContext   *hwdev_ctx = ctx->device_ctx;
        AVAMFDeviceContext  *amf_device_ctx = (AVAMFDeviceContext *)hwdev_ctx->hwctx;
        AMF_SURFACE_FORMAT  format = av_av_to_amf_format(ctx->sw_format);
        res = amf_device_ctx->context->pVtbl->AllocSurface(amf_device_ctx->context, AMF_MEMORY_HOST, format, dst->width, dst->height, &surface);
        AMF_RETURN_IF_FALSE(ctx, res == AMF_OK, AVERROR(ENOMEM), "AllocSurface() failed  with error %d\n", res);
        device_ref = av_buffer_ref(ctx->device_ref);
        if (device_ref)
            dst->buf[1] = av_buffer_create((uint8_t *)surface, sizeof(surface),
                                           amf_free_amfsurface,
                                           device_ref,
                                           AV_BUFFER_FLAG_READONLY);
        if (!dst->buf[1]) {
            av_buffer_unref(&device_ref);
            surface->pVtbl->Release(surface);
            av_log(ctx, AV_LOG_ERROR, "av_buffer_create for amf surface failed.\n");
            return AVERROR(ENOMEM);
        }
        dst->data[0] = (uint8_t *)surface;
    }

    planes = (int)surface->pVtbl->GetPlanesCount(surface);
    av_assert0(planes < FF_ARRAY_ELEMS(dst_data));

    for (i = 0; i < planes; i++) {
        plane = surface->pVtbl->GetPlaneAt(surface, i);
        dst_data[i] = plane->pVtbl->GetNative(plane);
        dst_linesize[i] = plane->pVtbl->GetHPitch(plane);
    }
    av_image_copy2(dst_data, dst_linesize,
                   src->data, src->linesize, src->format,
                   w, h);

    return 0;
}

static int amf_transfer_data_from(AVHWFramesContext *ctx, AVFrame *dst,
                                    const AVFrame *src)
{
    AMFSurface* surface = (AMFSurface*)src->data[0];
    AVAMFDeviceContext *amf_ctx = ctx->device_ctx->hwctx;
    const AMFGuid guid = IID_AMFSurface();
    AMFData  *data;
    AMFPlane *plane;
    uint8_t  *src_data[4];
    int       src_linesize[4];
    int       planes;
    int       i;
    int w = FFMIN(dst->width,  src->width);
    int h = FFMIN(dst->height, src->height);
    int ret;

    if (src->hw_frames_ctx->data != (uint8_t *)ctx || dst->format != ctx->sw_format)
        return AVERROR(EINVAL);

    if (surface->pVtbl->GetMemoryType(surface) == AMF_MEMORY_HOST) {
        surface->pVtbl->Acquire(surface);
    } else {
        amf_ctx->lock(amf_ctx->lock_ctx);
        ret = surface->pVtbl->Duplicate(surface, AMF_MEMORY_HOST, &data);
        amf_ctx->unlock(amf_ctx->lock_ctx);
        AMF_RETURN_IF_FALSE(ctx, ret == AMF_OK, AVERROR_UNKNOWN, "Duplicate(AMF_MEMORY_HOST) failed with error %d\n", ret);
        ret = data->pVtbl->QueryInterface(data, &guid, (void**)&surface);
        data->pVtbl->Release(data);
        AMF_RETURN_IF_FALSE(ctx, ret == AMF_OK, AVERROR_UNKNOWN, "QueryInterface(AMFSurface) failed with error %d\n", ret);
    }

    planes = (int)surface->pVtbl->GetPlanesCount(surface);
    av_assert0(planes < FF_ARRAY_ELEMS(src_data));

    for (i = 0; i < planes; i++) {
        plane = surface->pVtbl->GetPlaneAt(surface, i);
        src_data[i] = plane->pVtbl->GetNative(plane);
        src_linesize[i] = plane->pVtbl->GetHPitch(plane);
    }
    av_image_copy2(dst->data, dst->linesize,
                   src_data, src_linesize, dst->format,
                   w, h);
    surface->pVtbl->Release(surface);
    return 0;
}



static void amf_device_uninit(AVHWDeviceContext *device_ctx)
{
    AMFDevicePriv      *priv = device_ctx->hwctx;
    AVAMFDeviceContext *amf_ctx = &priv->p;
    AMF_RESULT          res = AMF_NOT_INITIALIZED;
    AMFTrace           *trace;

    if (amf_ctx->context) {
        if (amf_ctx->lock)
            amf_ctx->lock(amf_ctx->lock_ctx);
        if (priv->own_context)
            amf_ctx->context->pVtbl->Terminate(amf_ctx->context);
        amf_ctx->context->pVtbl->Release(amf_ctx->context);
        if (amf_ctx->unlock)
            amf_ctx->unlock(amf_ctx->lock_ctx);
        amf_ctx->context = NULL;
    }

    if (amf_ctx->trace_writer == &amf_trace_writer) {
        if (amf_ctx->factory)
            res = amf_ctx->factory->pVtbl->GetTrace(amf_ctx->factory, &trace);

        ff_mutex_lock(&amf_trace_lock);
        if (!--amf_trace_users && res == AMF_OK)
            trace->pVtbl->UnregisterWriter(trace, FFMPEG_AMF_WRITER_ID);
        ff_mutex_unlock(&amf_trace_lock);
        amf_ctx->trace_writer = NULL;
    }

    if(amf_ctx->library) {
        dlclose(amf_ctx->library);
        amf_ctx->library = NULL;
    }
    if (amf_ctx->lock == amf_lock_default) {
        ff_mutex_destroy((AVMutex*)amf_ctx->lock_ctx);
        av_freep(&amf_ctx->lock_ctx);
        amf_ctx->lock = NULL;
        amf_ctx->unlock = NULL;
    }

    amf_ctx->version = 0;
}

enum AMF_MEMORY_TYPE av_amf_get_memory_type(AVAMFDeviceContext *amf_ctx)
{
    AMFContext  *context = amf_ctx->context;
    AMFContext1 *context1 = NULL;
    AMFGuid guid1 = IID_AMFContext1();
    void * device = NULL;

#ifdef _WIN32
    // At the moment used only for DX12.
    AMFContext2 *context2 = NULL;

    /*
    Work around the incorrect C Context2 IID in unpatched AMF 1.5.2 headers;
    mostly pedantic fix as it works as it is in practice.
    TODO: replace with AMFGuid guid2 = IID_AMFContext2()
    once AMF 1.5.3 is available to public and marked as required version in ffmpeg.
    */
    static const AMFGuid guid2 = {
        0x726241d3, 0xbd46, 0x4e90,
        0x99, 0x68, 0x93, 0xe0, 0x7e, 0xa2, 0x98, 0x4d
    };
#endif

    if (!amf_ctx)
        return AMF_MEMORY_UNKNOWN;

#ifdef _WIN32
    if (AMF_IFACE_CALL(context, QueryInterface, &guid2, (void**)&context2) == AMF_OK)
    {
        device = AMF_IFACE_CALL(context2, GetDX12Device, AMF_DX12);
        AMF_IFACE_CALL(context2, Release);

        if (device)
            return AMF_MEMORY_DX12;
    }

    if (AMF_IFACE_CALL(context, GetDX11Device, AMF_DX11_1))
        return AMF_MEMORY_DX11;

    if (AMF_IFACE_CALL(context, GetDX9Device, AMF_DX9))
        return AMF_MEMORY_DX9;
#endif

    if (AMF_IFACE_CALL(context, QueryInterface, &guid1, (void**)&context1) != AMF_OK)
        return AMF_MEMORY_UNKNOWN;

    device = AMF_IFACE_CALL(context1, GetVulkanDevice);
    AMF_IFACE_CALL(context1, Release);
    if (device)
        return AMF_MEMORY_VULKAN;

    return AMF_MEMORY_UNKNOWN;
}

static int amf_load_library(AVAMFDeviceContext* amf_ctx,  void* avcl)
{
    AMFInit_Fn         init_fun;
    AMFQueryVersion_Fn version_fun;
    AMFFactory        *factory;
    amf_uint64         version;
    AMF_RESULT         res;
    void              *library;

    library = dlopen(AMF_DLL_NAMEA, RTLD_NOW | RTLD_LOCAL);
    AMF_RETURN_IF_FALSE(avcl, library != NULL,
        AVERROR_UNKNOWN, "DLL %s failed to open\n", AMF_DLL_NAMEA);

    init_fun = (AMFInit_Fn)dlsym(library, AMF_INIT_FUNCTION_NAME);
    if (!init_fun) {
        av_log(avcl, AV_LOG_ERROR, "DLL %s failed to find function %s\n", AMF_DLL_NAMEA, AMF_INIT_FUNCTION_NAME);
        goto fail;
    }

    version_fun = (AMFQueryVersion_Fn)dlsym(library, AMF_QUERY_VERSION_FUNCTION_NAME);
    if (!version_fun) {
        av_log(avcl, AV_LOG_ERROR, "DLL %s failed to find function %s\n", AMF_DLL_NAMEA, AMF_QUERY_VERSION_FUNCTION_NAME);
        goto fail;
    }

    res = version_fun(&version);
    if (res != AMF_OK) {
        av_log(avcl, AV_LOG_ERROR, "%s failed with error %d\n", AMF_QUERY_VERSION_FUNCTION_NAME, res);
        goto fail;
    }
    res = init_fun(AMF_FULL_VERSION, &factory);
    if (res != AMF_OK) {
        av_log(avcl, AV_LOG_ERROR, "%s failed with error %d\n", AMF_INIT_FUNCTION_NAME, res);
        goto fail;
    }

    amf_ctx->library = library;
    amf_ctx->factory = factory;
    amf_ctx->version = version;
    return 0;

fail:
    dlclose(library);
    return AVERROR_UNKNOWN;
}

static int amf_device_init(AVHWDeviceContext *ctx)
{
    AVAMFDeviceContext *amf_ctx = ctx->hwctx;
    AMFContext  *context = amf_ctx->context;
    AMFContext1 *context1 = NULL;
    AMFGuid guid1 = IID_AMFContext1();
    AMF_RESULT res;

#ifdef _WIN32
    AMFContext2 *context2 = NULL;
    static const AMFGuid guid2 = {
        0x726241d3, 0xbd46, 0x4e90,
        0x99, 0x68, 0x93, 0xe0, 0x7e, 0xa2, 0x98, 0x4d
    };
#endif

    if (!context) {
        av_log(ctx, AV_LOG_ERROR, "No AMF context was set.\n");
        return AVERROR(EINVAL);
    }

    if (!amf_ctx->factory) {
        int ret = amf_load_library(amf_ctx, ctx);
        if (ret < 0)
            return ret;
    } else if (!amf_ctx->version) {
        av_log(ctx, AV_LOG_ERROR, "The AMF runtime version must be set together with the factory.\n");
        return AVERROR(EINVAL);
    }

    if (!amf_ctx->lock) {
        amf_ctx->lock_ctx = av_mallocz(sizeof(AVMutex));
        if (!amf_ctx->lock_ctx) {
            return AVERROR(ENOMEM);
        }
        ff_mutex_init((AVMutex*)amf_ctx->lock_ctx, NULL);
        amf_ctx->lock   = amf_lock_default;
        amf_ctx->unlock = amf_unlock_default;
    }

    if (av_amf_get_memory_type(amf_ctx) != AMF_MEMORY_UNKNOWN) {
        av_log(ctx, AV_LOG_VERBOSE, "AMF is already initialized, skipping init.\n");
        return 0;
    }

#ifdef _WIN32
    res = AMF_IFACE_CALL(context, InitDX11, NULL, AMF_DX11_1);
    if (res == AMF_OK) {
        av_log(ctx, AV_LOG_VERBOSE, "Successfully initialized AMF via D3D11.\n");
        return 0;
    }

    res = AMF_IFACE_CALL(context, QueryInterface, &guid2, (void**)&context2);
    if (res == AMF_OK) {
        res = AMF_IFACE_CALL(context2, InitDX12, NULL, AMF_DX12);
        AMF_IFACE_CALL(context2, Release);
        if (res == AMF_OK) {
            av_log(ctx, AV_LOG_VERBOSE, "Successfully initialized AMF via D3D12.\n");
            return 0;
        }
    } else {
        av_log(ctx, AV_LOG_VERBOSE, "QueryInterface(AMFContext2) failed with error %d, trying older D3D APIs...\n", res);
    }

    res = AMF_IFACE_CALL(context, InitDX9, NULL);
    if (res == AMF_OK) {
        av_log(ctx, AV_LOG_VERBOSE, "Successfully initialized AMF via D3D9.\n");
        return 0;
    }

    av_log(ctx, AV_LOG_WARNING, "AMF failed to initialize with any of supported versions of DirectX, trying Vulkan instead...\n");
#endif

    res = AMF_IFACE_CALL(context, QueryInterface, &guid1, (void**)&context1);
    if (res != AMF_OK) {
        av_log(ctx, AV_LOG_ERROR, "QueryInterface(AMFContext1) failed with error %d\n", res);
        return AVERROR_UNKNOWN;
    }

    res = AMF_IFACE_CALL(context1, InitVulkan, NULL);
    AMF_IFACE_CALL(context1, Release);

    if (res == AMF_OK) {
        av_log(ctx, AV_LOG_VERBOSE, "Successfully initialized AMF via Vulkan.\n");
    } else {
        if (res == AMF_NOT_SUPPORTED)
            av_log(ctx, AV_LOG_ERROR, "AMF via Vulkan is not supported on the given device.\n");
        else
            av_log(ctx, AV_LOG_ERROR, "Failed to initialize AMF via Vulkan, error %d\n", res);

        return AVERROR(ENOSYS);
    }

    return 0;
}

static int amf_device_create(AVHWDeviceContext *device_ctx,
                              const char *device,
                              AVDictionary *opts, int flags)
{
    AVAMFDeviceContext        *ctx = device_ctx->hwctx;
    AMFTrace           *trace;
    int ret;
    if ((ret = amf_load_library(ctx, device_ctx)) == 0) {
        ret = ctx->factory->pVtbl->GetTrace(ctx->factory, &trace);
        if (ret == AMF_OK) {
            int level_ff = av_log_get_level();
            int level_amf = AMF_TRACE_TRACE;
            amf_bool enable_log = true;
            switch(level_ff)
            {
            case AV_LOG_QUIET:
                level_amf = AMF_TRACE_ERROR;
                enable_log = false;
                break;
            case AV_LOG_PANIC:
            case AV_LOG_FATAL:
            case AV_LOG_ERROR:
                level_amf = AMF_TRACE_ERROR;
                break;
            case AV_LOG_WARNING:
            case AV_LOG_INFO:
                level_amf = AMF_TRACE_WARNING;
                break;
            case AV_LOG_VERBOSE:
                level_amf = AMF_TRACE_INFO;
                break;
            case AV_LOG_DEBUG:
                level_amf = AMF_TRACE_DEBUG;
                break;
            case AV_LOG_TRACE:
                level_amf = AMF_TRACE_TRACE;
                break;
            }
            if(ctx->version == AMF_MAKE_FULL_VERSION(1, 4, 35, 0)){// get around a bug in trace in AMF runtime driver 24.20
                level_amf = AMF_TRACE_WARNING;
            }

            trace->pVtbl->EnableWriter(trace, AMF_TRACE_WRITER_CONSOLE, 0);
            trace->pVtbl->SetGlobalLevel(trace, level_amf);

            // connect AMF logger to av_log
            ff_mutex_lock(&amf_trace_lock);
            if (!amf_trace_users++)
                trace->pVtbl->RegisterWriter(trace, FFMPEG_AMF_WRITER_ID, &amf_trace_writer, 1);
            trace->pVtbl->SetWriterLevel(trace, FFMPEG_AMF_WRITER_ID, level_amf);
            trace->pVtbl->EnableWriter(trace, FFMPEG_AMF_WRITER_ID, enable_log);
            ff_mutex_unlock(&amf_trace_lock);
            ctx->trace_writer = &amf_trace_writer;
            trace->pVtbl->SetWriterLevel(trace, AMF_TRACE_WRITER_DEBUG_OUTPUT, level_amf);
            trace->pVtbl->EnableWriter(trace, AMF_TRACE_WRITER_DEBUG_OUTPUT, enable_log);
        }


        ret = ctx->factory->pVtbl->CreateContext(ctx->factory, &ctx->context);
        if (ret == AMF_OK) {
            ((AMFDevicePriv *)device_ctx->hwctx)->own_context = 1;
            AMF_ASSIGN_PROPERTY_INT64(ret, ctx->context, L"DeviceSurfaceCacheSize", 50 );
            return 0;
        }
        av_log(device_ctx, AV_LOG_ERROR, "CreateContext() failed with error %d.\n", ret);
        ret = AVERROR_EXTERNAL;
    }
    return ret;
}

#if CONFIG_DXVA2
static int amf_init_from_dxva2_device(AMFDevicePriv *priv, AVHWDeviceContext *child_device_ctx)
{
    AVAMFDeviceContext *amf_ctx = &priv->p;
    AVDXVA2DeviceContext *hwctx = child_device_ctx->hwctx;
    IDirect3DDevice9    *device;
    HANDLE              device_handle;
    HRESULT             hr;
    AMF_RESULT          res;
    int ret;

    hr = IDirect3DDeviceManager9_OpenDeviceHandle(hwctx->devmgr, &device_handle);
    if (FAILED(hr)) {
        av_log(child_device_ctx, AV_LOG_ERROR, "Failed to open device handle for Direct3D9 device: %lx.\n", (unsigned long)hr);
        return AVERROR_EXTERNAL;
    }

    hr = IDirect3DDeviceManager9_LockDevice(hwctx->devmgr, device_handle, &device, FALSE);
    if (SUCCEEDED(hr)) {
        IDirect3DDeviceManager9_UnlockDevice(hwctx->devmgr, device_handle, FALSE);
        ret = 0;
    } else {
        av_log(child_device_ctx, AV_LOG_ERROR, "Failed to lock device handle for Direct3D9 device: %lx.\n", (unsigned long)hr);
        ret = AVERROR_EXTERNAL;
    }


    IDirect3DDeviceManager9_CloseDeviceHandle(hwctx->devmgr, device_handle);

    if (ret < 0)
        return ret;

    res = amf_ctx->context->pVtbl->InitDX9(amf_ctx->context, device);

    IDirect3DDevice9_Release(device);

    if (res != AMF_OK && res != AMF_ALREADY_INITIALIZED) {
        if (res == AMF_NOT_SUPPORTED)
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF via D3D9 is not supported on the given device.\n");
        else
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF failed to initialise on given D3D9 device: %d.\n", res);
        return AVERROR(ENODEV);
    }
    av_log(child_device_ctx, AV_LOG_INFO, "AMF via DXVA2.\n");
    return 0;
}
#endif

#if CONFIG_D3D11VA
static int amf_init_from_d3d11_device(AMFDevicePriv *priv, AVHWDeviceContext *child_device_ctx)
{
    AVAMFDeviceContext *amf_ctx = &priv->p;
    AMF_RESULT res;
    AVD3D11VADeviceContext *hwctx = child_device_ctx->hwctx;
    res = amf_ctx->context->pVtbl->InitDX11(amf_ctx->context, hwctx->device, AMF_DX11_1);
    if (res != AMF_OK && res != AMF_ALREADY_INITIALIZED) {
        if (res == AMF_NOT_SUPPORTED)
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF via D3D11 is not supported on the given device.\n");
        else
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF failed to initialise on the given D3D11 device: %d.\n", res);
        return AVERROR(ENODEV);
    }
    av_log(child_device_ctx, AV_LOG_INFO, "AMF via D3D11.\n");
    hwctx->BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    return 0;
}
#endif

#if CONFIG_D3D12VA
static int amf_init_from_d3d12_device(AMFDevicePriv *priv, AVHWDeviceContext *child_device_ctx)
{
    AVAMFDeviceContext *amf_ctx = &priv->p;
    AVD3D12VADeviceContext *hwctx = child_device_ctx->hwctx;
    AMF_RESULT res;
    AMFContext2 *context2 = NULL;
    AMFGuid guid = IID_AMFContext2();
    res = amf_ctx->context->pVtbl->QueryInterface(amf_ctx->context, &guid, (void**)&context2);
    AMF_RETURN_IF_FALSE(child_device_ctx, res == AMF_OK, AVERROR_UNKNOWN, "CreateContext2() failed with error %d\n", res);
    res = context2->pVtbl->InitDX12(context2, hwctx->device, AMF_DX12);
    context2->pVtbl->Release(context2);
    if (res != AMF_OK && res != AMF_ALREADY_INITIALIZED) {
        if (res == AMF_NOT_SUPPORTED)
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF via D3D12 is not supported on the given device.\n");
        else
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF failed to initialise on the given D3D12 device: %d.\n", res);
        return AVERROR(ENODEV);
    }
    av_log(child_device_ctx, AV_LOG_INFO, "AMF via D3D12.\n");
    return 0;
}
#endif

#if CONFIG_VULKAN
static int amf_vk_ext_enabled(const char * const *exts, int nb_exts, const char *name)
{
    for (int i = 0; i < nb_exts; i++)
        if (!strcmp(exts[i], name))
            return 1;
    return 0;
}

// AMF loads vkGetPhysicalDeviceProperties2KHR and the VK_KHR_swapchain entry points (swapchain depends on VK_KHR_surface).
static void amf_vulkan_log_missing_exts(AVHWDeviceContext *child_device_ctx, const AVVulkanDeviceContext *hwctx)
{
    static const struct {
        const char *name;
        int dev;
    } required_exts[] = {
        { VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME, 0 },
        { VK_KHR_SURFACE_EXTENSION_NAME,                          0 },
        { VK_KHR_SWAPCHAIN_EXTENSION_NAME,                        1 },
    };
    int missing = 0;

    for (int i = 0; i < FF_ARRAY_ELEMS(required_exts); i++) {
        int enabled = required_exts[i].dev ?
            amf_vk_ext_enabled(hwctx->enabled_dev_extensions,  hwctx->nb_enabled_dev_extensions,  required_exts[i].name) :
            amf_vk_ext_enabled(hwctx->enabled_inst_extensions, hwctx->nb_enabled_inst_extensions, required_exts[i].name);
        if (!enabled) {
            av_log(child_device_ctx, AV_LOG_ERROR, "Vulkan %s extension %s is not enabled.\n",
                   required_exts[i].dev ? "device" : "instance", required_exts[i].name);
            missing = 1;
        }
    }

    if (missing)
        av_log(child_device_ctx, AV_LOG_ERROR, "AMF requires them, create the Vulkan device with instance_extensions="
               VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME "+" VK_KHR_SURFACE_EXTENSION_NAME
               ",device_extensions=" VK_KHR_SWAPCHAIN_EXTENSION_NAME ".\n");
}

#if FF_API_VULKAN_SYNC_QUEUES
// qf may list a family more than once and in any order. Queues are walked once each, in ascending family and
// queue index order, so that queue locks shared with other users are always taken in the same order.
static int amf_vk_nb_families(const AVVulkanDeviceContext *hwctx)
{
    int nb = 0;
    for (int i = 0; i < hwctx->nb_qf; i++)
        nb = FFMAX(nb, hwctx->qf[i].idx + 1);
    return nb;
}

static int amf_vk_family_queues(const AVVulkanDeviceContext *hwctx, int family)
{
    int num = 0;
    for (int i = 0; i < hwctx->nb_qf; i++)
        if (hwctx->qf[i].idx == family)
            num = FFMAX(num, hwctx->qf[i].num);
    return num;
}

// AMF submits to the queues of the Vulkan device it was derived from, so its lock takes all of them.
// The queue callbacks must allow holding several queue locks at once and need not be recursive, so no FFmpeg
// Vulkan work may be submitted on this thread while they are held.
static void amf_lock_vulkan(void *opaque)
{
    AVHWDeviceContext *vk_ctx = opaque;
    AVVulkanDeviceContext *hwctx = vk_ctx->hwctx;
    int nb_families = amf_vk_nb_families(hwctx);

FF_DISABLE_DEPRECATION_WARNINGS
    for (int i = 0; i < nb_families; i++) {
        int nb_queues = amf_vk_family_queues(hwctx, i);
        for (int j = 0; j < nb_queues; j++)
            hwctx->lock_queue(vk_ctx, i, j);
    }
FF_ENABLE_DEPRECATION_WARNINGS
}

static void amf_unlock_vulkan(void *opaque)
{
    AVHWDeviceContext *vk_ctx = opaque;
    AVVulkanDeviceContext *hwctx = vk_ctx->hwctx;
    int nb_families = amf_vk_nb_families(hwctx);

FF_DISABLE_DEPRECATION_WARNINGS
    for (int i = 0; i < nb_families; i++) {
        int nb_queues = amf_vk_family_queues(hwctx, i);
        for (int j = 0; j < nb_queues; j++)
            hwctx->unlock_queue(vk_ctx, i, j);
    }
FF_ENABLE_DEPRECATION_WARNINGS
}
#endif

static int amf_init_from_vulkan_device(AMFDevicePriv *priv, AVHWDeviceContext *child_device_ctx)
{
    AVVulkanDeviceContext *hwctx = child_device_ctx->hwctx;
    AMFVulkanDevice *vk_dev = &priv->vk_dev;
    AMFContext1 *context1 = NULL;
    AMFGuid guid = IID_AMFContext1();
    AMF_RESULT res;

    res = AMF_IFACE_CALL(priv->p.context, QueryInterface, &guid, (void**)&context1);
    AMF_RETURN_IF_FALSE(child_device_ctx, res == AMF_OK, AVERROR_UNKNOWN, "QueryInterface(AMFContext1) failed with error %d\n", res);

    vk_dev->cbSizeof        = sizeof(*vk_dev);
    vk_dev->pNext           = NULL;
    vk_dev->hInstance       = hwctx->inst;
    vk_dev->hPhysicalDevice = hwctx->phys_dev;
    vk_dev->hDevice         = hwctx->act_dev;

    AMF_ASSIGN_PROPERTY_BOOL(res, context1, AMF_CONTEXT_VULKAN_USE_TIMELINE_SEMAPHORES, 1);
    if (res != AMF_OK)
        av_log(child_device_ctx, AV_LOG_WARNING, "Failed to enable Vulkan timeline semaphores on the AMF context: %d.\n", res);

#if FF_API_VULKAN_SYNC_QUEUES
    priv->p.lock     = amf_lock_vulkan;
    priv->p.unlock   = amf_unlock_vulkan;
    priv->p.lock_ctx = child_device_ctx;
#endif
    if (priv->p.lock)
        priv->p.lock(priv->p.lock_ctx);
    res = AMF_IFACE_CALL(context1, InitVulkan, vk_dev);
    if (priv->p.unlock)
        priv->p.unlock(priv->p.lock_ctx);
    AMF_IFACE_CALL(context1, Release);
    if (res != AMF_OK && res != AMF_ALREADY_INITIALIZED) {
        if (res == AMF_NOT_SUPPORTED)
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF via Vulkan is not supported on the given device.\n");
        else
            av_log(child_device_ctx, AV_LOG_ERROR, "AMF failed to initialise on the given Vulkan device: %d.\n", res);

        amf_vulkan_log_missing_exts(child_device_ctx, hwctx);
        if (hwctx->queue_flags)
            av_log(child_device_ctx, AV_LOG_ERROR, "The Vulkan queues were created with flags 0x%x (e.g. internally "
                   "synchronized queues), which some AMF runtimes cannot use.\n", hwctx->queue_flags);

        return AVERROR(ENODEV);
    }
    av_log(child_device_ctx, AV_LOG_INFO, "AMF via Vulkan.\n");
    return 0;
}
#endif

static int amf_device_derive(AVHWDeviceContext *device_ctx,
                              AVHWDeviceContext *child_device_ctx, AVDictionary *opts,
                              int flags)
{
    int (*init_from_device)(AMFDevicePriv *, AVHWDeviceContext *);
    int ret;

    switch (child_device_ctx->type) {
#if CONFIG_DXVA2
    case AV_HWDEVICE_TYPE_DXVA2:
        init_from_device = amf_init_from_dxva2_device;
        break;
#endif
#if CONFIG_D3D11VA
    case AV_HWDEVICE_TYPE_D3D11VA:
        init_from_device = amf_init_from_d3d11_device;
        break;
#endif
#if CONFIG_D3D12VA
    case AV_HWDEVICE_TYPE_D3D12VA:
        init_from_device = amf_init_from_d3d12_device;
        break;
#endif
#if CONFIG_VULKAN
    case AV_HWDEVICE_TYPE_VULKAN:
        init_from_device = amf_init_from_vulkan_device;
        break;
#endif
    default:
        av_log(child_device_ctx, AV_LOG_ERROR, "AMF initialisation from a %s device is not supported.\n",
               av_hwdevice_get_type_name(child_device_ctx->type));
        return AVERROR(ENOSYS);
    }

    ret = amf_device_create(device_ctx, "", opts, flags);
    if (ret < 0)
        return ret;

    return init_from_device(device_ctx->hwctx, child_device_ctx);
}

static void amf_unmap_frame(AVHWFramesContext *ctx, HWMapDescriptor *hwmap)
{
    AVAMFDeviceContext *amf_ctx = ctx->device_ctx->hwctx;
    AMFSurface1 *surface1 = hwmap->priv;
    amf_ctx->lock(amf_ctx->lock_ctx);
    AMF_IFACE_CALL(surface1, Unmap);
    amf_ctx->unlock(amf_ctx->lock_ctx);
    AMF_IFACE_CALL(surface1, Release);
}

#if CONFIG_D3D11VA
static int amf_same_d3d11_device(ID3D11Device *a, ID3D11Device *b)
{
    static const GUID iid_unknown = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
    IUnknown *unk_a, *unk_b;
    int same;

    if (a == b)
        return 1;
    if (!a || !b)
        return 0;
    if (FAILED(a->lpVtbl->QueryInterface(a, &iid_unknown, (void **)&unk_a)))
        return 0;
    if (FAILED(b->lpVtbl->QueryInterface(b, &iid_unknown, (void **)&unk_b))) {
        unk_a->lpVtbl->Release(unk_a);
        return 0;
    }
    same = unk_a == unk_b;
    unk_a->lpVtbl->Release(unk_a);
    unk_b->lpVtbl->Release(unk_b);
    return same;
}

static int amf_map_to_d3d11(AVHWFramesContext *ctx, AVFrame *dst, const AVFrame *src)
{
    AVAMFDeviceContext *amf_ctx = ctx->device_ctx->hwctx;
    AVHWFramesContext *dst_fc;
    AVD3D11VADeviceContext *d3d11_ctx;
    AMFSurface *surface = (AMFSurface *)src->data[0];
    D3D11_TEXTURE2D_DESC desc;
    ID3D11Texture2D *texture;
    AMFPlane *plane;
    int ret;

    AMF_RETURN_IF_FALSE(ctx, surface, AVERROR(EINVAL), "Source surface is null\n");
    if (!dst->hw_frames_ctx)
        return AVERROR(EINVAL);
    dst_fc    = (AVHWFramesContext *)dst->hw_frames_ctx->data;
    if (dst_fc->device_ctx->type != AV_HWDEVICE_TYPE_D3D11VA)
        return AVERROR(ENOSYS);
    d3d11_ctx = dst_fc->device_ctx->hwctx;
    if (dst_fc->sw_format != ctx->sw_format ||
        dst_fc->width != ctx->width || dst_fc->height != ctx->height)
        return AVERROR(ENOSYS);
    if (!amf_same_d3d11_device(AMF_IFACE_CALL(amf_ctx->context, GetDX11Device, AMF_DX11_0),
                               d3d11_ctx->device)) {
        av_log(ctx, AV_LOG_DEBUG, "The AMF context does not use the D3D11 device of the target frames.\n");
        return AVERROR(ENOSYS);
    }
    if (AMF_IFACE_CALL(surface, GetMemoryType) != AMF_MEMORY_DX11)
        return AVERROR(ENOSYS);

    plane = AMF_IFACE_CALL(surface, GetPlaneAt, 0);
    AMF_RETURN_IF_FALSE(ctx, plane, AVERROR(EINVAL), "Surface has no plane\n");
    texture = plane->pVtbl->GetNative(plane);
    AMF_RETURN_IF_FALSE(ctx, texture, AVERROR(EINVAL), "Surface has no D3D11 texture\n");
    for (int i = 1; i < AMF_IFACE_CALL(surface, GetPlanesCount); i++) {
        plane = AMF_IFACE_CALL(surface, GetPlaneAt, i);
        if (!plane || plane->pVtbl->GetNative(plane) != texture)
            return AVERROR(ENOSYS);
    }
    texture->lpVtbl->GetDesc(texture, &desc);
    if (desc.ArraySize > 1 ||
        desc.Width != dst_fc->width || desc.Height != dst_fc->height)
        return AVERROR(ENOSYS);

    ret = ff_hwframe_map_create(dst->hw_frames_ctx, dst, src, NULL, NULL);
    if (ret < 0)
        return ret;

    dst->data[0] = (uint8_t *)texture;
    dst->data[1] = 0;
    dst->width   = src->width;
    dst->height  = src->height;
    return 0;
}
#endif

static int amf_map_frame(AVHWFramesContext *device_ctx, AVFrame *dst, const AVFrame *src, int flags)
{
    AVAMFDeviceContext *amf_ctx = device_ctx->device_ctx->hwctx;
    AMFSurface *surface = (AMFSurface *)src->data[0];
    AMFSurface1 *surface1 = NULL;
    size_t *linesizes = NULL;
    uint8_t **map = NULL;
    int amf_mem_flags = AMF_MEMORY_CPU_NONE;
    const AMFGuid guid = IID_AMFSurface1();
    AMF_RESULT res = AMF_FAIL;
    size_t plane_count = 0;
    enum AVPixelFormat format = dst->format;
    enum AVPixelFormat sw_format;
    AMF_SURFACE_FORMAT amf_format;
    int ret = -1;

    if (format == AV_PIX_FMT_NONE && dst->hw_frames_ctx)
        format = ((AVHWFramesContext *)dst->hw_frames_ctx->data)->format;
#if CONFIG_D3D11VA
    if (format == AV_PIX_FMT_D3D11) {
        ret = amf_map_to_d3d11(device_ctx, dst, src);
        if (ret >= 0)
            dst->format = AV_PIX_FMT_D3D11;
        return ret;
    }
#endif
    if (format != AV_PIX_FMT_NONE &&
        av_pix_fmt_desc_get(format)->flags & AV_PIX_FMT_FLAG_HWACCEL)
        return AVERROR(ENOSYS);

    AMF_RETURN_IF_FALSE(device_ctx, surface != NULL, AVERROR(EINVAL) , "Source surface is null");

    amf_format = AMF_IFACE_CALL(surface, GetFormat);
    sw_format = av_amf_to_av_format(amf_format);
    if (sw_format == AV_PIX_FMT_NONE)
        return AVERROR(ENOSYS);
    if (format != AV_PIX_FMT_NONE && format != sw_format) {
        if (format != device_ctx->sw_format ||
            av_av_to_amf_format(format) != amf_format)
            return AVERROR(ENOSYS);
        sw_format = format;
    }

    res = AMF_IFACE_CALL(surface, QueryInterface, &guid, (void**)&surface1);
    AMF_RETURN_IF_FALSE(device_ctx, res == AMF_OK, AVERROR_UNKNOWN, "QueryInterface(AMFSurface1) failed with error %d\n", res);

    if (flags & AV_HWFRAME_MAP_READ)
        amf_mem_flags |= AMF_MEMORY_CPU_READ;

    if (flags & AV_HWFRAME_MAP_WRITE)
        amf_mem_flags |= AMF_MEMORY_CPU_WRITE;

    plane_count = AMF_IFACE_CALL(surface, GetPlanesCount);
    linesizes = av_malloc_array(sizeof(size_t), plane_count);
    AMF_GOTO_FAIL_IF_FALSE(device_ctx, linesizes, AVERROR(ENOMEM), "Unable to allocate line sizes array\n");

    map = av_malloc_array(sizeof(uint8_t *), plane_count);
    AMF_GOTO_FAIL_IF_FALSE(device_ctx, map, AVERROR(ENOMEM), "Unable to allocate mapping buffer\n");

    amf_ctx->lock(amf_ctx->lock_ctx);
    res = AMF_IFACE_CALL(surface1, Map, amf_mem_flags, plane_count, linesizes, (void**)map);
    amf_ctx->unlock(amf_ctx->lock_ctx);
    AMF_GOTO_FAIL_IF_FALSE(device_ctx, res == AMF_OK, AVERROR_UNKNOWN, "AMFSurface1->Map() failed with error %d\n", res);

    ret = ff_hwframe_map_create(src->hw_frames_ctx, dst, src, &amf_unmap_frame, surface1);
    AMF_GOTO_FAIL_IF_FALSE(device_ctx, ret >= 0, ret, "ff_hwframe_map_create failed with error %d\n", ret);

    dst->format = sw_format;
    dst->width  = src->width;
    dst->height = src->height;
    av_frame_copy_props(dst, src);

    // The dst frame is no longer a hardware frame, from the perspective of any dst frame consumer.
    av_buffer_unref(&dst->hw_frames_ctx);

    for (int plane = 0; plane < plane_count; ++plane)
    {
        dst->data[plane] = map[plane];
        dst->linesize[plane] = linesizes[plane];
    }

fail:
    if (map)
        av_free(map);

    if (linesizes)
        av_free(linesizes);

    if (ret < 0 && surface1 != NULL)
        AMF_IFACE_CALL(surface1, Release);

    return ret;
}

const HWContextType ff_hwcontext_type_amf = {
    .type                 = AV_HWDEVICE_TYPE_AMF,
    .name                 = "AMF",

    .device_hwctx_size    = sizeof(AMFDevicePriv),
    .frames_hwctx_size    = sizeof(AMFFramesContext),

    .device_create        = amf_device_create,
    .device_derive        = amf_device_derive,
    .device_init          = amf_device_init,
    .device_uninit        = amf_device_uninit,
    .frames_get_constraints = amf_frames_get_constraints,
    .frames_init          = amf_frames_init,
    .frames_get_buffer    = amf_get_buffer,
    .transfer_get_formats = amf_transfer_get_formats,
    .transfer_data_to     = amf_transfer_data_to,
    .transfer_data_from   = amf_transfer_data_from,
    .map_from             = amf_map_frame,

    .pix_fmts             = (const enum AVPixelFormat[]){ AV_PIX_FMT_AMF_SURFACE, AV_PIX_FMT_NONE },
};
