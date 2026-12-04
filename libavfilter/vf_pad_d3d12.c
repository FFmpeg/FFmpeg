/*
 * D3D12 video padding filter
 *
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

#define COBJMACROS

#include <float.h>

#include "libavutil/eval.h"
#include "libavutil/frame.h"
#include "libavutil/mathematics.h"
#include "libavutil/opt.h"
#include "libavutil/pixdesc.h"

#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext_d3d12va.h"

#include "colorspace.h"
#include "d3d12_vpp.h"
#include "filters.h"
#include "video.h"

static const char *const var_names[] = {
    "in_w",   "iw",
    "in_h",   "ih",
    "out_w",  "ow",
    "out_h",  "oh",
    "x",
    "y",
    "a",
    "sar",
    "dar",
    "hsub",
    "vsub",
    NULL
};

enum var_name {
    VAR_IN_W,   VAR_IW,
    VAR_IN_H,   VAR_IH,
    VAR_OUT_W,  VAR_OW,
    VAR_OUT_H,  VAR_OH,
    VAR_X,
    VAR_Y,
    VAR_A,
    VAR_SAR,
    VAR_DAR,
    VAR_HSUB,
    VAR_VSUB,
    VARS_NB
};

typedef struct PadD3D12Context {
    const AVClass *classCtx;

    /* Filter options */
    char *w_expr;
    char *h_expr;
    char *x_expr;
    char *y_expr;
    uint8_t rgba_color[4];
    AVRational aspect;

    /* Evaluated geometry: w/h is the padded output size, x/y is where the
     * input is placed inside it, and in_w/in_h is the input size the
     * geometry was last evaluated for. */
    int w, h;
    int x, y;
    int in_w, in_h;

    ID3D12Device *device;
    int configured;

    /* Direct queue: picture copy and pad area clear. */
    D3D12CommandContext direct;
    ID3D12DescriptorHeap *rtv_heap;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv_start;
    UINT rtv_increment;
    DXGI_FORMAT rtv_format[2];
    float clear_color[2][4];

    /* Video processor: created on demand to scale a cropped input into the
     * padded canvas; the direct queue then clears the pad area. */
    D3D12VPPContext vpp;

    /* Buffer references */
    AVBufferRef *hw_device_ctx;
    AVBufferRef *hw_frames_ctx_out;

    /* Format and color */
    enum AVPixelFormat sw_format;
    DXGI_FORMAT format;
    int nb_planes;
    int log2_chroma_w, log2_chroma_h;
    int is_rgb;
    int has_alpha;
    int alpha_passthrough;

    /* A failed submit may still use these (see vf_deinterlace_d3d12.c). */
    AVFrame *failed_in;
    AVFrame *failed_out;

    /* Frame color props, refreshed every frame; lazily mapped to DXGI in
     * pad_d3d12_configure_vp(). */
    enum AVColorSpace cs_spc;
    enum AVColorRange cs_range;
    enum AVColorPrimaries cs_primaries;
    enum AVColorTransferCharacteristic cs_trc;
    enum AVChromaLocation cs_chroma_loc;
    int fill_premultiplied;
    int fill_valid;
    int vp_color_dirty;
    const AVPixFmtDescriptor *fmt_desc;
    DXGI_COLOR_SPACE_TYPE colorspace;
    AVRational framerate;

    /* Video processor capabilities */
    D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT process_support;
} PadD3D12Context;

/* Same default as ff_d3d12_filter_get_colorspace(), so the border and the
 * video processor agree on an untagged matrix. */
static enum AVColorSpace pad_d3d12_default_matrix(enum AVColorPrimaries primaries)
{
    switch (primaries) {
    case AVCOL_PRI_BT2020:    return AVCOL_SPC_BT2020_NCL;
    case AVCOL_PRI_BT470BG:   return AVCOL_SPC_BT470BG;
    case AVCOL_PRI_SMPTE170M: return AVCOL_SPC_SMPTE170M;
    default:                  return AVCOL_SPC_BT709;
    }
}

/* Convert the RGBA "color" option to per-plane render target clear values. */
static int pad_d3d12_compute_fill(AVFilterContext *ctx, enum AVColorSpace spc,
                                  enum AVColorRange range,
                                  enum AVColorTransferCharacteristic trc, int premultiplied)
{
    PadD3D12Context *s = ctx->priv;
    const AVPixFmtDescriptor *desc = s->fmt_desc;
    int is_float = !!(desc->flags & AV_PIX_FMT_FLAG_FLOAT);
    double rgb[3], comp[4];

    /* s->colorspace may not be resolved yet (see
     * pad_d3d12_configure_vp()); check trc directly instead. */
    if (s->is_rgb && trc == AVCOL_TRC_LINEAR) {
        av_log(ctx, AV_LOG_ERROR, "Padding linear-light RGB output is not supported\n");
        return AVERROR(ENOSYS);
    }

    comp[3] = s->rgba_color[3] / 255.0;
    for (int i = 0; i < 3; i++)
        rgb[i] = s->rgba_color[i] / 255.0 * (premultiplied ? comp[3] : 1.0);

    if (s->is_rgb) {
        memcpy(comp, rgb, sizeof(rgb));
    } else {
        const AVLumaCoefficients *luma = av_csp_luma_coeffs_from_avcsp(spc);
        double rgb2yuv[3][3];

        /* Constant luminance is not a linear matrix of R'G'B'. */
        if (spc == AVCOL_SPC_BT2020_CL) {
            av_log(ctx, AV_LOG_ERROR,
                   "Padding BT.2020 constant-luminance input is not supported\n");
            return AVERROR(ENOSYS);
        }
        if (!luma) {
            av_log(ctx, AV_LOG_ERROR, "No pad color conversion for color space %d of format %s\n",
                   spc, desc->name);
            return AVERROR(ENOSYS);
        }
        ff_fill_rgb2yuv_table(luma, rgb2yuv);
        ff_matrix_mul_3x3_vec(comp, rgb, rgb2yuv);
    }

    memset(s->clear_color, 0, sizeof(s->clear_color));
    for (int i = 0; i < desc->nb_components; i++) {
        const AVComponentDescriptor *c = &desc->comp[i];
        /* RTV clear values are in R, G, B, A order whatever the memory
         * order; a chroma plane view has U in R and V in G. */
        int channel = s->is_rgb ? i : c->offset / ((c->depth + 7) / 8);
        double v    = comp[i];

        /* Float samples skip the limited-range integer offset/scale. */
        if (!is_float) {
            int chroma  = !s->is_rgb && i > 0;
            int limited = range == AVCOL_RANGE_MPEG && i < 3;
            int unit    = 1 << (c->depth - 8);
            int offset  = chroma ? 128 * unit : limited ? 16 * unit : 0;
            int span    = limited ? (chroma ? 224 : 219) * unit : (1 << c->depth) - 1;
            int shift   = s->is_rgb ? 0 : c->shift;
            /* Round once at the component depth; P010/P012 keep their
             * low bits zero. */
            unsigned code = av_clip_uintp2((int)floor(v * span + offset + 0.5), c->depth);

            v = (code << shift) / (double)((1 << (c->depth + shift)) - 1);
        }
        s->clear_color[c->plane][channel] = v;
    }

    return 0;
}

/* Wait for the GPU to finish all pad_d3d12 work, then release every D3D12
 * object owned directly by this filter and by the shared helper contexts.
 * The output frame pool must only be unreferenced once this succeeds. */
static int pad_d3d12_release_resources(PadD3D12Context *s, AVFilterContext *ctx)
{
    int ret;

    ret = ff_d3d12_cmd_uninit(ctx, &s->direct);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR,
               "Could not confirm the GPU finished all pad_d3d12 direct-queue "
               "work during teardown\n");
        return ret;
    }

    ret = ff_d3d12_vpp_uninit(ctx, &s->vpp);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR,
               "Could not confirm the GPU finished all pad_d3d12 video "
               "processor work during teardown\n");
        return ret;
    }

    if (s->rtv_heap) {
        ID3D12DescriptorHeap_Release(s->rtv_heap);
        s->rtv_heap = NULL;
    }

    s->configured = 0;

    return 0;
}

static int pad_d3d12_configure_direct(PadD3D12Context *s, AVFilterContext *ctx)
{
    HRESULT hr;
    D3D12_FEATURE_DATA_FORMAT_SUPPORT format_support = { .Format = s->format };
    int ret;

    hr = ID3D12Device_CheckFeatureSupport(s->device, D3D12_FEATURE_FORMAT_SUPPORT,
                                          &format_support, sizeof(format_support));
    if (FAILED(hr) || !(format_support.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET)) {
        av_log(ctx, AV_LOG_ERROR,
               "DXGI format %d cannot be a render target on this device "
               "(Support1 0x%X)\n", s->format, format_support.Support1);
        return AVERROR(ENOSYS);
    }

    switch (s->format) {
    case DXGI_FORMAT_NV12:
        s->rtv_format[0] = DXGI_FORMAT_R8_UNORM;
        s->rtv_format[1] = DXGI_FORMAT_R8G8_UNORM;
        break;
    case DXGI_FORMAT_P010:
    case DXGI_FORMAT_P016:
        s->rtv_format[0] = DXGI_FORMAT_R16_UNORM;
        s->rtv_format[1] = DXGI_FORMAT_R16G16_UNORM;
        break;
    default:
        s->rtv_format[0] = s->format;
        s->rtv_format[1] = DXGI_FORMAT_UNKNOWN;
        break;
    }

    ret = ff_d3d12_cmd_init(ctx, &s->direct, s->device, D3D12_COMMAND_LIST_TYPE_DIRECT);
    if (ret < 0)
        return ret;

    D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {
        .Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
        .NumDescriptors = FF_ARRAY_ELEMS(s->rtv_format),
        .Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
        .NodeMask       = 0
    };

    hr = ID3D12Device_CreateDescriptorHeap(s->device, &heap_desc, &IID_ID3D12DescriptorHeap,
                                           (void **)&s->rtv_heap);
    if (FAILED(hr)) {
        av_log(ctx, AV_LOG_ERROR, "Failed to create RTV descriptor heap: HRESULT 0x%lX\n", hr);
        return AVERROR_EXTERNAL;
    }

    /* Called through the vtable: the C macro differs between the MinGW and
     * Windows SDK headers, the vtable entry (with an out parameter) does not. */
    s->rtv_heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(s->rtv_heap, &s->rtv_start);
    s->rtv_increment = ID3D12Device_GetDescriptorHandleIncrementSize(s->device,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    av_log(ctx, AV_LOG_VERBOSE, "Picture copy and pad area clear run on a direct queue\n");
    return 0;
}

static int pad_d3d12_configure_vp(PadD3D12Context *s, AVFilterContext *ctx)
{
    DXGI_COLOR_SPACE_TYPE colorspace;
    HRESULT hr;
    int ret;
    enum AVColorSpace spc              = s->cs_spc;
    enum AVColorRange range            = s->cs_range;
    enum AVColorPrimaries primaries    = s->cs_primaries;
    enum AVColorTransferCharacteristic trc = s->cs_trc;

    /* An unsupported color combination only fails here, once a crop
     * actually needs the video processor, not up front for every input
     * in pad_d3d12_filter_frame(). */
    ret = ff_d3d12_filter_get_colorspace(ctx, s->is_rgb, 0, &spc, &range,
                                         &primaries, &trc, s->cs_chroma_loc,
                                         AVCOL_PRI_UNSPECIFIED, &colorspace);
    if (ret < 0)
        return ret;

    /* Tags mapping to the same DXGI color space keep the processor. */
    if (s->vpp.configured && colorspace == s->colorspace)
        return 0;
    s->colorspace = colorspace;

    ret = ff_d3d12_vpp_init(ctx, &s->vpp, s->device);
    if (ret < 0)
        return ret;

    s->process_support.NodeIndex = 0;

    s->process_support.InputSample.Format.Format     = s->format;
    s->process_support.InputSample.Format.ColorSpace = s->colorspace;
    s->process_support.InputSample.Width             = s->in_w;
    s->process_support.InputSample.Height            = s->in_h;
    s->process_support.InputFrameRate.Numerator      = s->framerate.num;
    s->process_support.InputFrameRate.Denominator    = s->framerate.den;
    s->process_support.InputFieldType                = D3D12_VIDEO_FIELD_TYPE_NONE;
    s->process_support.InputStereoFormat             = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;

    s->process_support.OutputFormat.Format           = s->format;
    s->process_support.OutputFormat.ColorSpace       = s->colorspace;
    s->process_support.OutputFrameRate.Numerator     = s->framerate.num;
    s->process_support.OutputFrameRate.Denominator   = s->framerate.den;
    s->process_support.OutputStereoFormat            = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;

    hr = ID3D12VideoDevice_CheckFeatureSupport(
        s->vpp.video_device,
        D3D12_FEATURE_VIDEO_PROCESS_SUPPORT,
        &s->process_support,
        sizeof(s->process_support)
    );

    if (FAILED(hr)) {
        av_log(ctx, AV_LOG_ERROR, "Video process feature not supported: HRESULT 0x%lX\n", hr);
        ff_d3d12_vpp_uninit(ctx, &s->vpp);
        return AVERROR_EXTERNAL;
    }

    if (!(s->process_support.SupportFlags & D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED)) {
        av_log(ctx, AV_LOG_ERROR,
               "D3D12 video processor does not support DXGI format %d with colorspace %d "
               "on this device\n", s->format, s->colorspace);
        ff_d3d12_vpp_report_output_support(ctx, &s->vpp, &s->process_support);
        ff_d3d12_vpp_uninit(ctx, &s->vpp);
        return AVERROR(ENOSYS);
    }

    av_log(ctx, AV_LOG_VERBOSE,
           "Scale support: output size range %ux%u..%ux%u, flags 0x%X; feature support 0x%X\n",
           s->process_support.ScaleSupport.OutputSizeRange.MinWidth,
           s->process_support.ScaleSupport.OutputSizeRange.MinHeight,
           s->process_support.ScaleSupport.OutputSizeRange.MaxWidth,
           s->process_support.ScaleSupport.OutputSizeRange.MaxHeight,
           s->process_support.ScaleSupport.Flags,
           s->process_support.FeatureSupport);

    int want_alpha_passthrough = s->has_alpha;
    if (want_alpha_passthrough &&
        !(s->process_support.FeatureSupport & D3D12_VIDEO_PROCESS_FEATURE_FLAG_ALPHA_FILL)) {
        av_log(ctx, AV_LOG_WARNING,
               "Device lacks ALPHA_FILL support; output alpha will be "
               "forced opaque instead of preserved\n");
        want_alpha_passthrough = 0;
    }
    s->alpha_passthrough = want_alpha_passthrough;

    D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC processor_output_desc = {
        .Format                         = s->format,
        .ColorSpace                     = s->colorspace,
        .AlphaFillMode                  = want_alpha_passthrough ? D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_SOURCE_STREAM
                                                                 : D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_OPAQUE,
        .AlphaFillModeSourceStreamIndex = 0,
        /* The direct queue always clears the pad area afterwards (see
         * pad_d3d12_record_direct()), so the video processor's own
         * background fill never reaches the output; any value works. */
        .BackgroundColor                = { 0.0f, 0.0f, 0.0f, 0.0f },
        .FrameRate                      = { s->framerate.num, s->framerate.den },
        .EnableStereo                   = FALSE,
    };

    /* The (possibly cropped) input is fitted into an input-sized
     * destination rectangle inside the padded output. */
    D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC processor_input_desc = {
        .Format                 = s->format,
        .ColorSpace             = s->colorspace,
        .SourceAspectRatio      = { 1, 1 },
        .DestinationAspectRatio = { 1, 1 },
        .FrameRate              = { s->framerate.num, s->framerate.den },
        .StereoFormat           = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE,
        .FieldType              = D3D12_VIDEO_FIELD_TYPE_NONE,
        .DeinterlaceMode        = D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_NONE,
        .EnableOrientation      = FALSE,
        .FilterFlags            = D3D12_VIDEO_PROCESS_FILTER_FLAG_NONE,
        .SourceSizeRange        = {
            .MaxWidth  = s->in_w,
            .MaxHeight = s->in_h,
            .MinWidth  = 1,
            .MinHeight = 1
        },
        .DestinationSizeRange  = {
            .MaxWidth  = s->in_w,
            .MaxHeight = s->in_h,
            .MinWidth  = s->in_w,
            .MinHeight = s->in_h
        },
        .EnableAlphaBlending   = FALSE,
        .LumaKey               = { .Enable = FALSE, .Lower = 0.0f, .Upper = 1.0f },
        .NumPastFrames         = 0,
        .NumFutureFrames       = 0,
        .EnableAutoProcessing  = FALSE,
    };

    ret = ff_d3d12_vpp_create_processor(ctx, &s->vpp, &processor_output_desc, &processor_input_desc);
    if (ret < 0)
        return ret;

    av_log(ctx, AV_LOG_VERBOSE, "D3D12 video processor configured\n");
    return 0;
}

static int pad_d3d12_configure(PadD3D12Context *s, AVFilterContext *ctx)
{
    int ret;

    ret = pad_d3d12_release_resources(s, ctx);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR, "Cannot configure new D3D12 pad resources\n");
        return ret;
    }

    AVHWDeviceContext *hwctx = (AVHWDeviceContext *)s->hw_device_ctx->data;
    AVD3D12VADeviceContext *d3d12_hwctx = (AVD3D12VADeviceContext *)hwctx->hwctx;
    s->device = d3d12_hwctx->device;

    av_log(ctx, AV_LOG_VERBOSE, "Configuring D3D12 pad: %dx%d -> %dx%d at %d,%d\n",
           s->in_w, s->in_h, s->w, s->h, s->x, s->y);

    ret = pad_d3d12_configure_direct(s, ctx);
    if (ret < 0)
        goto fail;

    /* The video processor, needed only for cropped input, is created on
     * demand in pad_d3d12_filter_frame(). */

    s->configured = 1;

    av_log(ctx, AV_LOG_VERBOSE, "D3D12 pad successfully configured\n");
    return 0;

fail:
    pad_d3d12_release_resources(s, ctx);
    return ret;
}

/* Scale the (possibly cropped) input into the padded canvas on the video
 * process queue. The direct queue clears the pad area afterwards. */
static void pad_d3d12_record_vp(PadD3D12Context *s, const AVD3D12VAFrame *input_frame,
                                const AVD3D12VAFrame *output_frame, const D3D12_RECT *src_rect)
{
    D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS  input_args  = { 0 };
    D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS output_args = { 0 };
    D3D12_RESOURCE_BARRIER barriers[4];
    int nb_barriers = 0;
    ID3D12VideoProcessCommandList *list = s->vpp.cmd.list.video_process;

    ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, input_frame, s->nb_planes,
                                       D3D12_RESOURCE_STATE_COMMON,
                                       D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ);
    ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, output_frame, s->nb_planes,
                                       D3D12_RESOURCE_STATE_COMMON,
                                       D3D12_RESOURCE_STATE_VIDEO_PROCESS_WRITE);
    ID3D12VideoProcessCommandList_ResourceBarrier(list, nb_barriers, barriers);

    input_args.InputStream[0].pTexture2D      = input_frame->texture;
    input_args.InputStream[0].Subresource     = input_frame->subresource_index;
    input_args.Transform.SourceRectangle      = *src_rect;
    input_args.Transform.DestinationRectangle = (D3D12_RECT){ s->x, s->y,
                                                              s->x + s->in_w, s->y + s->in_h };
    input_args.Transform.Orientation          = D3D12_VIDEO_PROCESS_ORIENTATION_DEFAULT;
    input_args.Flags                          = D3D12_VIDEO_PROCESS_INPUT_STREAM_FLAG_NONE;
    input_args.RateInfo.OutputIndex           = 0;
    input_args.RateInfo.InputFrameOrField     = 0;
    input_args.AlphaBlending.Enable           = FALSE;
    input_args.AlphaBlending.Alpha            = 1.0f;

    output_args.OutputStream[0].pTexture2D  = output_frame->texture;
    output_args.OutputStream[0].Subresource = output_frame->subresource_index;
    /* Not every driver handles a target rectangle that does not start at
     * the origin properly, so the whole surface is the target. */
    output_args.TargetRectangle = (D3D12_RECT){ 0, 0, s->w, s->h };

    ID3D12VideoProcessCommandList_ProcessFrames(list, s->vpp.video_processor,
                                                &output_args, 1, &input_args);

    for (int i = 0; i < nb_barriers; i++)
        FFSWAP(D3D12_RESOURCE_STATES, barriers[i].Transition.StateBefore,
               barriers[i].Transition.StateAfter);
    ID3D12VideoProcessCommandList_ResourceBarrier(list, nb_barriers, barriers);
}

/* Record the direct queue work for one output surface: copy the picture
 * (unless input_frame is NULL because the video processor placed it), then
 * clear the pad area. The clear comes last and skips chroma samples shared
 * with the picture. */
static void pad_d3d12_record_direct(PadD3D12Context *s, const AVD3D12VAFrame *input_frame,
                                    const AVD3D12VAFrame *output_frame)
{
    D3D12_RESOURCE_BARRIER barriers[4];
    D3D12_RECT rects[2][4];
    int nb_rects[2] = { 0 };
    int nb_barriers = 0;
    ID3D12GraphicsCommandList *list = s->direct.list.graphics;
    ID3D12Resource *out_res = output_frame->texture;
    UINT out_sub = output_frame->subresource_index;
    D3D12_RESOURCE_DESC out_desc;
    UINT out_array;

    out_res->lpVtbl->GetDesc(out_res, &out_desc);
    out_array = out_desc.DepthOrArraySize;

    if (input_frame) {
        ID3D12Resource *in_res = input_frame->texture;
        UINT in_sub = input_frame->subresource_index;
        D3D12_RESOURCE_DESC in_desc;
        UINT in_array;
        /* Whole chroma samples are copied; an odd last luma column or row
         * lands in the pad area and is cleared afterwards. */
        int copy_w = FFALIGN(s->in_w, 1 << s->log2_chroma_w);
        int copy_h = FFALIGN(s->in_h, 1 << s->log2_chroma_h);

        in_res->lpVtbl->GetDesc(in_res, &in_desc);
        in_array = in_desc.DepthOrArraySize;

        if ((UINT64)copy_w > in_desc.Width)
            copy_w = in_desc.Width;
        if ((UINT)copy_h > in_desc.Height)
            copy_h = in_desc.Height;

        ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, input_frame, s->nb_planes,
                                           D3D12_RESOURCE_STATE_COMMON,
                                           D3D12_RESOURCE_STATE_COPY_SOURCE);
        ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, output_frame, s->nb_planes,
                                           D3D12_RESOURCE_STATE_COMMON,
                                           D3D12_RESOURCE_STATE_COPY_DEST);
        ID3D12GraphicsCommandList_ResourceBarrier(list, nb_barriers, barriers);

        /* Each plane is its own subresource, addressed in its own texels. */
        for (int p = 0; p < s->nb_planes; p++) {
            int hsub = p ? s->log2_chroma_w : 0;
            int vsub = p ? s->log2_chroma_h : 0;
            D3D12_TEXTURE_COPY_LOCATION dst = {
                .pResource        = out_res,
                .Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
                .SubresourceIndex = out_sub + p * out_array,
            };
            D3D12_TEXTURE_COPY_LOCATION src = {
                .pResource        = in_res,
                .Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX,
                .SubresourceIndex = in_sub + p * in_array,
            };
            D3D12_BOX box = {
                .left  = 0,
                .top   = 0,
                .front = 0,
                .right  = AV_CEIL_RSHIFT(copy_w, hsub),
                .bottom = AV_CEIL_RSHIFT(copy_h, vsub),
                .back   = 1,
            };

            ID3D12GraphicsCommandList_CopyTextureRegion(list, &dst, s->x >> hsub, s->y >> vsub,
                                                        0, &src, &box);
        }

        nb_barriers = 0;
        ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, input_frame, s->nb_planes,
                                           D3D12_RESOURCE_STATE_COPY_SOURCE,
                                           D3D12_RESOURCE_STATE_COMMON);
        ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, output_frame, s->nb_planes,
                                           D3D12_RESOURCE_STATE_COPY_DEST,
                                           D3D12_RESOURCE_STATE_RENDER_TARGET);
    } else {
        ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, output_frame, s->nb_planes,
                                           D3D12_RESOURCE_STATE_COMMON,
                                           D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    ID3D12GraphicsCommandList_ResourceBarrier(list, nb_barriers, barriers);

    for (int p = 0; p < s->nb_planes; p++) {
        int hsub = p ? s->log2_chroma_w : 0;
        int vsub = p ? s->log2_chroma_h : 0;
        /* The backing texture, not s->w/h, which may be smaller. */
        LONG pw  = AV_CEIL_RSHIFT((LONG)out_desc.Width, hsub);
        LONG ph  = AV_CEIL_RSHIFT((LONG)out_desc.Height, vsub);
        LONG hx0 = s->x >> hsub;
        LONG hy0 = s->y >> vsub;
        LONG hx1 = AV_CEIL_RSHIFT(s->x + s->in_w, hsub);
        LONG hy1 = AV_CEIL_RSHIFT(s->y + s->in_h, vsub);
        D3D12_RECT *r = rects[p];
        int n = 0;

        if (hy0 > 0)
            r[n++] = (D3D12_RECT){ 0,   0,   pw,  hy0 };
        if (hy1 < ph)
            r[n++] = (D3D12_RECT){ 0,   hy1, pw,  ph  };
        if (hx0 > 0)
            r[n++] = (D3D12_RECT){ 0,   hy0, hx0, hy1 };
        if (hx1 < pw)
            r[n++] = (D3D12_RECT){ hx1, hy0, pw,  hy1 };
        nb_rects[p] = n;
    }

    for (int p = 0; p < s->nb_planes; p++) {
        D3D12_RENDER_TARGET_VIEW_DESC rtv_desc = { .Format = s->rtv_format[p] };
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = { .ptr = s->rtv_start.ptr + p * s->rtv_increment };

        /* No rectangles would mean clearing the whole view. */
        if (!nb_rects[p])
            continue;

        if (out_array > 1) {
            rtv_desc.ViewDimension                  = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
            rtv_desc.Texture2DArray.FirstArraySlice = out_sub;
            rtv_desc.Texture2DArray.ArraySize       = 1;
            rtv_desc.Texture2DArray.PlaneSlice      = p;
        } else {
            rtv_desc.ViewDimension        = D3D12_RTV_DIMENSION_TEXTURE2D;
            rtv_desc.Texture2D.PlaneSlice = p;
        }

        /* RTV descriptors are consumed at record time, so the two heap
         * slots can be rewritten for every frame. */
        ID3D12Device_CreateRenderTargetView(s->device, out_res, &rtv_desc, rtv);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, rtv, s->clear_color[p],
                                                        nb_rects[p], rects[p]);
    }

    nb_barriers = 0;
    ff_d3d12_filter_add_frame_barriers(barriers, &nb_barriers, output_frame, s->nb_planes,
                                       D3D12_RESOURCE_STATE_RENDER_TARGET,
                                       D3D12_RESOURCE_STATE_COMMON);
    ID3D12GraphicsCommandList_ResourceBarrier(list, nb_barriers, barriers);
}

static int pad_d3d12_filter_frame(AVFilterLink *inlink, AVFrame *in)
{
    AVFilterContext *ctx  = inlink->dst;
    PadD3D12Context *s    = ctx->priv;
    AVFilterLink *outlink = ctx->outputs[0];
    AVHWFramesContext *frames_ctx;
    AVFrame          *out = NULL;
    int ret = 0;
    int use_vp;
    int frames_in_use;
    D3D12_RECT src_rect;

    if (s->failed_out) {
        av_frame_free(&in);

        return AVERROR_EXTERNAL;
    }

    if (!in->hw_frames_ctx) {
        av_log(ctx, AV_LOG_ERROR, "No hardware frames context in input frame\n");
        av_frame_free(&in);

        return AVERROR(EINVAL);
    }

    frames_ctx = (AVHWFramesContext *)in->hw_frames_ctx->data;

    /* s->sw_format is set in pad_d3d12_config_props(); reject a later
     * frame in a different format, including on the pass-through path. */
    if (frames_ctx->sw_format != s->sw_format) {
        av_log(ctx, AV_LOG_ERROR,
               "Input frame format %s differs from the configured %s; pad_d3d12 "
               "does not support a format change mid-stream\n",
               av_get_pix_fmt_name(frames_ctx->sw_format), av_get_pix_fmt_name(s->sw_format));
        av_frame_free(&in);

        return AVERROR(EINVAL);
    }

    if (in->width != s->in_w || in->height != s->in_h) {
        av_log(ctx, AV_LOG_ERROR, "Input frame size %dx%d differs from the configured %dx%d\n",
               in->width, in->height, s->in_w, s->in_h);
        av_frame_free(&in);

        return AVERROR(EINVAL);
    }

    /* Hardware frames are cropped through the crop_* fields only (vf_crop
     * keeps the link size). As in vaapi_vpp, the cropped area is the source
     * and is fitted into the input-sized destination rectangle. */
    if (in->crop_left >= in->width  || in->crop_right  >= in->width  - in->crop_left ||
        in->crop_top  >= in->height || in->crop_bottom >= in->height - in->crop_top) {
        av_log(ctx, AV_LOG_ERROR, "Invalid cropping l=%zu r=%zu t=%zu b=%zu for a %dx%d frame\n",
               in->crop_left, in->crop_right, in->crop_top, in->crop_bottom,
               in->width, in->height);
        av_frame_free(&in);

        return AVERROR(EINVAL);
    }
    src_rect = (D3D12_RECT){
        .left   = (LONG)in->crop_left,
        .top    = (LONG)in->crop_top,
        .right  = in->width  - (LONG)in->crop_right,
        .bottom = in->height - (LONG)in->crop_bottom,
    };

    if (s->w == s->in_w && s->h == s->in_h) {
        /* outlink's pool (config_props()) may differ from this frame's
         * pool even with the same sw_format (e.g. concat); hwdownload
         * relies on the advertised pool matching. */
        FilterLink *outl = ff_filter_link(outlink);

        if (in->hw_frames_ctx->data != outl->hw_frames_ctx->data) {
            av_log(ctx, AV_LOG_ERROR,
                   "Input frame's hw_frames_ctx does not match the pool advertised "
                   "on the output link\n");
            av_frame_free(&in);

            return AVERROR(EINVAL);
        }

        return ff_filter_frame(outlink, in);
    }

    AVHWDeviceContext *input_device_ctx  = (AVHWDeviceContext *)frames_ctx->device_ref->data;
    AVHWDeviceContext *filter_device_ctx = (AVHWDeviceContext *)s->hw_device_ctx->data;

    if (input_device_ctx->type != filter_device_ctx->type ||
        ((AVD3D12VADeviceContext *)input_device_ctx->hwctx)->device !=
        ((AVD3D12VADeviceContext *)filter_device_ctx->hwctx)->device) {
        av_log(ctx, AV_LOG_ERROR,
               "Input frame's hw_frames_ctx belongs to a different "
               "ID3D12Device than this filter's own device\n");
        av_frame_free(&in);

        return AVERROR(EINVAL);
    }

    out = av_frame_alloc();
    if (!out) {
        av_log(ctx, AV_LOG_ERROR, "Failed to allocate output frame\n");
        av_frame_free(&in);

        return AVERROR(ENOMEM);
    }

    ret = av_hwframe_get_buffer(s->hw_frames_ctx_out, out, 0);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR, "Failed to get output frame from pool\n");
        goto fail;
    }

    /* !s->direct.ready covers a direct-queue command list error having
     * torn the command context down (and cleared the flag) during a
     * previous call; everything is reconfigured from scratch in that case. */
    int need_configure = !s->configured || !s->direct.ready;

    if (need_configure) {
        AVD3D12VAFramesContext *input_hwctx = (AVD3D12VAFramesContext *)frames_ctx->hwctx;
        const D3D12FilterFormat *map;

        s->format = input_hwctx->format;
        if (s->format == DXGI_FORMAT_UNKNOWN) {
            map = ff_d3d12_filter_format_from_pix_fmt(frames_ctx->sw_format);
            if (map)
                s->format = map->dxgi_format;
        }

        map = ff_d3d12_filter_format_from_dxgi(s->format);
        if (!map) {
            av_log(ctx, AV_LOG_ERROR, "Unsupported input format: %s\n",
                   av_get_pix_fmt_name(frames_ctx->sw_format));
            ret = AVERROR(EINVAL);
            goto fail;
        }

        s->is_rgb    = map->is_rgb;
        s->fmt_desc  = av_pix_fmt_desc_get(map->pix_fmt);
        if (!s->fmt_desc) {
            ret = AVERROR_BUG;
            goto fail;
        }
        s->has_alpha     = !!(s->fmt_desc->flags & AV_PIX_FMT_FLAG_ALPHA);
        s->nb_planes     = s->is_rgb ? 1 : 2;
        s->log2_chroma_w = s->fmt_desc->log2_chroma_w;
        s->log2_chroma_h = s->fmt_desc->log2_chroma_h;
        s->fill_valid    = 0;

        s->framerate = ff_d3d12_filter_get_input_framerate(ctx, inlink, in);

        av_log(ctx, AV_LOG_VERBOSE,
               "Input format: %dx%d (texture %dx%d), DXGI format: %d, framerate: %d/%d\n",
               s->in_w, s->in_h, frames_ctx->width, frames_ctx->height,
               s->format, s->framerate.num, s->framerate.den);
    }

    enum AVColorSpace spc                   = in->colorspace;
    enum AVColorPrimaries primaries         = in->color_primaries;
    enum AVColorTransferCharacteristic trc  = in->color_trc;
    enum AVChromaLocation chroma_loc        = in->chroma_location;
    enum AVColorRange range = in->color_range != AVCOL_RANGE_UNSPECIFIED ? in->color_range
                              : (s->is_rgb ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG);
    int premultiplied = s->has_alpha && in->alpha_mode == AVALPHA_MODE_PREMULTIPLIED;

    if (!s->is_rgb && spc == AVCOL_SPC_UNSPECIFIED)
        spc = pad_d3d12_default_matrix(primaries);

    /* Border fill and VP colorspace depend on these; refresh every
     * frame, and have the frame that needs the VP revalidate it. */
    if (!s->fill_valid || spc != s->cs_spc || range != s->cs_range ||
        primaries != s->cs_primaries || trc != s->cs_trc ||
        chroma_loc != s->cs_chroma_loc || premultiplied != s->fill_premultiplied) {

        ret = pad_d3d12_compute_fill(ctx, spc, range, trc, premultiplied);
        if (ret < 0)
            goto fail;

        s->cs_spc             = spc;
        s->cs_range           = range;
        s->cs_primaries       = primaries;
        s->cs_trc             = trc;
        s->cs_chroma_loc      = chroma_loc;
        s->fill_premultiplied = premultiplied;
        s->fill_valid         = 1;
        s->vp_color_dirty     = 1;
    }

    if (need_configure) {
        ret = pad_d3d12_configure(s, ctx);
        if (ret < 0) {
            av_log(ctx, AV_LOG_ERROR, "Failed to configure D3D12 pad\n");
            goto fail;
        }
    }

    AVD3D12VAFrame *input_frame  = (AVD3D12VAFrame *)in->data[0];
    AVD3D12VAFrame *output_frame = (AVD3D12VAFrame *)out->data[0];

    if (!input_frame || !output_frame) {
        av_log(ctx, AV_LOG_ERROR, "Invalid frame pointers\n");
        ret = AVERROR(EINVAL);
        goto fail;
    }

    if (!input_frame->texture || !output_frame->texture) {
        av_log(ctx, AV_LOG_ERROR, "Invalid D3D12 resources in frames\n");
        ret = AVERROR(EINVAL);
        goto fail;
    }

    /* Only the video processor can scale a cropped input. */
    use_vp = src_rect.right - src_rect.left != s->in_w ||
             src_rect.bottom - src_rect.top != s->in_h;

    /* The video processor here is always progressive; reject interlaced
     * input instead of mishandling it. */
    if (use_vp && (in->flags & AV_FRAME_FLAG_INTERLACED)) {
        av_log(ctx, AV_LOG_ERROR,
               "Interlaced input requires cropping/scaling, which pad_d3d12 "
               "does not support\n");
        ret = AVERROR(ENOSYS);
        goto fail;
    }

    /* Each chroma line blends both fields, so y must stay field-aligned. */
    if ((in->flags & AV_FRAME_FLAG_INTERLACED) && s->log2_chroma_h &&
        ((s->y >> s->log2_chroma_h) & 1)) {
        av_log(ctx, AV_LOG_ERROR,
               "The vertical offset must preserve chroma field alignment for interlaced input\n");
        ret = AVERROR(ENOSYS);
        goto fail;
    }

    if (use_vp && (!s->vpp.configured || s->vp_color_dirty)) {
        ret = pad_d3d12_configure_vp(s, ctx);
        if (ret < 0)
            goto fail;
        s->vp_color_dirty = 0;
    }

    if (use_vp) {
        ret = ff_d3d12_vpp_begin(ctx, &s->vpp);
        if (ret < 0)
            goto fail;

        pad_d3d12_record_vp(s, input_frame, output_frame, &src_rect);

        ret = ff_d3d12_vpp_submit(ctx, &s->vpp, &in, 1, out, &frames_in_use);
        if (ret < 0) {
            if (frames_in_use) {
                s->failed_in  = in;
                s->failed_out = out;
                return ret;
            }
            goto fail;
        }
    }

    ret = ff_d3d12_cmd_begin(ctx, &s->direct);
    if (ret < 0)
        goto fail;

    pad_d3d12_record_direct(s, use_vp ? NULL : input_frame, output_frame);

    /* Both submissions target the same out frame; ff_d3d12_cmd_submit()
     * waits for out's fence before running and then bumps it, so this
     * direct-queue work is ordered after the video processor's write
     * above without an explicit cross-queue wait. */
    ret = ff_d3d12_cmd_submit(ctx, &s->direct, use_vp ? NULL : &in, use_vp ? 0 : 1, out,
                              &frames_in_use);
    if (ret < 0) {
        if (frames_in_use) {
            /* in was already handed to the VP submit above if use_vp. */
            s->failed_in  = use_vp ? NULL : in;
            s->failed_out = out;
            if (use_vp)
                av_frame_free(&in);
            return ret;
        }
        goto fail;
    }

    ret = av_frame_copy_props(out, in);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR, "Failed to copy frame properties\n");
        goto fail;
    }

    /* An odd s->y swaps top/bottom field rows in the direct copy. */
    if (!use_vp && (out->flags & AV_FRAME_FLAG_INTERLACED) && (s->y & 1))
        out->flags ^= AV_FRAME_FLAG_TOP_FIELD_FIRST;

    out->width  = s->w;
    out->height = s->h;
    out->format = AV_PIX_FMT_D3D12;
    out->crop_left = out->crop_right = out->crop_top = out->crop_bottom = 0;

    /* ROI etc. side data is picture-relative and now stale. */
    av_frame_side_data_remove_by_props(&out->side_data, &out->nb_side_data,
                                       AV_SIDE_DATA_PROP_SIZE_DEPENDENT);

    av_frame_free(&in);

    return ff_filter_frame(outlink, out);

fail:
    av_frame_free(&in);
    av_frame_free(&out);
    return ret;
}

/* av_expr_parse_and_eval() rejects NaN but not infinity/out-of-int-range. */
static int pad_d3d12_check_result(AVFilterContext *ctx, double res, const char *expr)
{
    if (!isfinite(res) || res < INT_MIN || res > INT_MAX) {
        av_log(ctx, AV_LOG_ERROR,
               "Value %g for expression '%s' does not fit in int\n", res, expr);
        return AVERROR(EINVAL);
    }
    return 0;
}

static int pad_d3d12_eval_geometry(AVFilterContext *ctx, AVFilterLink *inlink,
                                   const AVPixFmtDescriptor *desc)
{
    PadD3D12Context *s = ctx->priv;
    AVRational adjusted_aspect = s->aspect;
    AVRational sar = inlink->sample_aspect_ratio.num ? inlink->sample_aspect_ratio
                                                     : (AVRational){ 1, 1 };
    int hmask = (1 << desc->log2_chroma_w) - 1;
    int vmask = (1 << desc->log2_chroma_h) - 1;
    double var_values[VARS_NB], res;
    char *expr;
    int ret;

    var_values[VAR_IN_W]  = var_values[VAR_IW] = inlink->w;
    var_values[VAR_IN_H]  = var_values[VAR_IH] = inlink->h;
    var_values[VAR_OUT_W] = var_values[VAR_OW] = NAN;
    var_values[VAR_OUT_H] = var_values[VAR_OH] = NAN;
    var_values[VAR_X]     = NAN;
    var_values[VAR_Y]     = NAN;
    var_values[VAR_A]     = (double) inlink->w / inlink->h;
    var_values[VAR_SAR]   = (double) sar.num / sar.den;
    var_values[VAR_DAR]   = var_values[VAR_A] * var_values[VAR_SAR];
    var_values[VAR_HSUB]  = 1 << desc->log2_chroma_w;
    var_values[VAR_VSUB]  = 1 << desc->log2_chroma_h;

    /* evaluate width and height, same as vf_pad.c */
    av_expr_parse_and_eval(&res, (expr = s->w_expr),
                           var_names, var_values,
                           NULL, NULL, NULL, NULL, NULL, 0, ctx);
    var_values[VAR_OUT_W] = var_values[VAR_OW] = res;
    if ((ret = av_expr_parse_and_eval(&res, (expr = s->h_expr),
                                      var_names, var_values,
                                      NULL, NULL, NULL, NULL, NULL, 0, ctx)) < 0)
        goto eval_fail;
    if ((ret = pad_d3d12_check_result(ctx, res, expr)) < 0)
        goto eval_fail;
    s->h = var_values[VAR_OUT_H] = var_values[VAR_OH] = res;
    if (!s->h)
        var_values[VAR_OUT_H] = var_values[VAR_OH] = s->h = inlink->h;

    /* evaluate the width again, as it may depend on the evaluated output height */
    if ((ret = av_expr_parse_and_eval(&res, (expr = s->w_expr),
                                      var_names, var_values,
                                      NULL, NULL, NULL, NULL, NULL, 0, ctx)) < 0)
        goto eval_fail;
    if ((ret = pad_d3d12_check_result(ctx, res, expr)) < 0)
        goto eval_fail;
    s->w = var_values[VAR_OUT_W] = var_values[VAR_OW] = res;
    if (!s->w)
        var_values[VAR_OUT_W] = var_values[VAR_OW] = s->w = inlink->w;

    if (adjusted_aspect.num && adjusted_aspect.den) {
        /* av_rescale() can exceed INT_MAX; range-check before narrowing. */
        int64_t aspect_h, aspect_w;

        adjusted_aspect = av_div_q(adjusted_aspect, sar);
        if (adjusted_aspect.num <= 0 || adjusted_aspect.den <= 0) {
            av_log(ctx, AV_LOG_ERROR, "Invalid aspect ratio after SAR adjustment\n");
            ret = AVERROR(EINVAL);
            goto eval_fail;
        }
        aspect_h = av_rescale(s->w, adjusted_aspect.den, adjusted_aspect.num);
        if (s->h < aspect_h) {
            if ((ret = pad_d3d12_check_result(ctx, aspect_h, "aspect")) < 0)
                goto eval_fail;
            s->h = var_values[VAR_OUT_H] = var_values[VAR_OH] = aspect_h;
        } else {
            aspect_w = av_rescale(s->h, adjusted_aspect.num, adjusted_aspect.den);
            if ((ret = pad_d3d12_check_result(ctx, aspect_w, "aspect")) < 0)
                goto eval_fail;
            /* Grow for the aspect, never shrink below w_expr's request. */
            s->w = var_values[VAR_OUT_W] = var_values[VAR_OW] = FFMAX(s->w, aspect_w);
        }
    }

    /* Align to the chroma grid before evaluating x/y, so they see the
     * final ow/oh. Skip a dimension unchanged from the input: its own
     * texture may already be aligned (e.g. odd width). */
    if (s->w != inlink->w)
        s->w &= ~hmask;
    if (s->h != inlink->h)
        s->h &= ~vmask;
    if (s->w < inlink->w || s->h < inlink->h) {
        av_log(ctx, AV_LOG_ERROR, "Padded dimensions cannot be smaller than input dimensions.\n");
        return AVERROR(EINVAL);
    }
    var_values[VAR_OUT_W] = var_values[VAR_OW] = s->w;
    var_values[VAR_OUT_H] = var_values[VAR_OH] = s->h;

    av_expr_parse_and_eval(&res, (expr = s->x_expr),
                           var_names, var_values,
                           NULL, NULL, NULL, NULL, NULL, 0, ctx);
    var_values[VAR_X] = res;
    if ((ret = av_expr_parse_and_eval(&res, (expr = s->y_expr),
                                      var_names, var_values,
                                      NULL, NULL, NULL, NULL, NULL, 0, ctx)) < 0)
        goto eval_fail;
    if ((ret = pad_d3d12_check_result(ctx, res, expr)) < 0)
        goto eval_fail;
    s->y = var_values[VAR_Y] = res;
    /* evaluate x again, as it may depend on the evaluated y value */
    if ((ret = av_expr_parse_and_eval(&res, (expr = s->x_expr),
                                      var_names, var_values,
                                      NULL, NULL, NULL, NULL, NULL, 0, ctx)) < 0)
        goto eval_fail;
    if ((ret = pad_d3d12_check_result(ctx, res, expr)) < 0)
        goto eval_fail;
    s->x = var_values[VAR_X] = res;

    if (s->x < 0 || (int64_t)s->x + inlink->w > s->w)
        s->x = var_values[VAR_X] = ((int64_t)s->w - inlink->w) / 2;
    if (s->y < 0 || (int64_t)s->y + inlink->h > s->h)
        s->y = var_values[VAR_Y] = ((int64_t)s->h - inlink->h) / 2;

    /* chroma-subsampled surfaces also need subsampling-aligned offsets */
    s->x &= ~hmask;
    s->y &= ~vmask;

    if (s->x <  0 || s->y <  0                      ||
        s->w <= 0 || s->h <= 0                      ||
        (unsigned)s->x + (unsigned)inlink->w > s->w ||
        (unsigned)s->y + (unsigned)inlink->h > s->h) {
        av_log(ctx, AV_LOG_ERROR,
               "Input area %d:%d:%d:%d not within the padded area 0:0:%d:%d or zero-sized\n",
               s->x, s->y, s->x + inlink->w, s->y + inlink->h, s->w, s->h);
        return AVERROR(EINVAL);
    }

    return 0;

eval_fail:
    av_log(ctx, AV_LOG_ERROR,
           "Error when evaluating the expression '%s'\n", expr);
    return ret;
}

static int pad_d3d12_config_props(AVFilterLink *outlink)
{
    AVFilterContext *ctx = outlink->src;
    PadD3D12Context *s   = ctx->priv;
    AVFilterLink *inlink = ctx->inputs[0];
    FilterLink      *inl = ff_filter_link(inlink);
    FilterLink     *outl = ff_filter_link(outlink);
    AVHWFramesContext *in_frames_ctx;
    const D3D12FilterFormat *map;
    const AVPixFmtDescriptor *desc;
    int ret;

    ret = pad_d3d12_release_resources(s, ctx);
    if (ret < 0) {
        av_log(ctx, AV_LOG_ERROR,
               "Cannot (re)configure pad_d3d12: a prior configuration's "
               "D3D12 resources could not be confirmed released\n");

        return ret;
    }
    av_buffer_unref(&s->hw_frames_ctx_out);
    av_buffer_unref(&s->hw_device_ctx);

    if (!inl->hw_frames_ctx) {
        av_log(ctx, AV_LOG_ERROR, "No hw_frames_ctx available on input link\n");
        return AVERROR(EINVAL);
    }
    in_frames_ctx = (AVHWFramesContext *)inl->hw_frames_ctx->data;

    map = ff_d3d12_filter_format_from_pix_fmt(in_frames_ctx->sw_format);
    if (!map) {
        av_log(ctx, AV_LOG_ERROR, "Unsupported input format: %s\n",
               av_get_pix_fmt_name(in_frames_ctx->sw_format));
        return AVERROR(EINVAL);
    }

    /* Cached so pad_d3d12_filter_frame() can reject a later frame in a
     * different format, including on the pass-through path. */
    s->sw_format = in_frames_ctx->sw_format;
    desc = av_pix_fmt_desc_get(in_frames_ctx->sw_format);

    ret = pad_d3d12_eval_geometry(ctx, inlink, desc);
    if (ret < 0)
        return ret;

    s->in_w = inlink->w;
    s->in_h = inlink->h;

    outlink->w = s->w;
    outlink->h = s->h;

    av_log(ctx, AV_LOG_VERBOSE, "w:%d h:%d -> w:%d h:%d x:%d y:%d color:0x%02X%02X%02X%02X\n",
           inlink->w, inlink->h, s->w, s->h, s->x, s->y,
           s->rgba_color[0], s->rgba_color[1], s->rgba_color[2], s->rgba_color[3]);

    s->hw_device_ctx = av_buffer_ref(in_frames_ctx->device_ref);
    if (!s->hw_device_ctx)
        return AVERROR(ENOMEM);

    if (s->w == s->in_w && s->h == s->in_h) {
        av_log(ctx, AV_LOG_VERBOSE, "No padding needed, passing frames through\n");
        outl->hw_frames_ctx = av_buffer_ref(inl->hw_frames_ctx);
        if (!outl->hw_frames_ctx)
            return AVERROR(ENOMEM);
        return 0;
    }

    /* DXGI 4:2:0 textures need even dimensions. */
    int64_t tex_w = FFALIGN((int64_t)s->w, 1 << desc->log2_chroma_w);
    int64_t tex_h = FFALIGN((int64_t)s->h, 1 << desc->log2_chroma_h);
    if (tex_w > INT_MAX || tex_h > INT_MAX)
        return AVERROR(EINVAL);

    ret = ff_d3d12_filter_init_output_frames(ctx, s->hw_device_ctx, in_frames_ctx->sw_format,
                                             tex_w, tex_h, 4, &s->hw_frames_ctx_out);
    if (ret < 0)
        return ret;

    outl->hw_frames_ctx = av_buffer_ref(s->hw_frames_ctx_out);
    if (!outl->hw_frames_ctx)
        return AVERROR(ENOMEM);

    /* outlink's side data was already cloned from inlink and is now stale. */
    av_frame_side_data_remove_by_props(&outlink->side_data, &outlink->nb_side_data,
                                       AV_SIDE_DATA_PROP_SIZE_DEPENDENT);

    return 0;
}

static av_cold void pad_d3d12_uninit(AVFilterContext *ctx)
{
    PadD3D12Context *s = ctx->priv;
    int ret = pad_d3d12_release_resources(s, ctx);

    /* Only free these once release_resources confirms the GPU is done. */
    if (ret >= 0 || !s->failed_out) {
        av_frame_free(&s->failed_in);
        av_frame_free(&s->failed_out);
    }

    if (ret >= 0) {
        av_buffer_unref(&s->hw_frames_ctx_out);
        av_buffer_unref(&s->hw_device_ctx);
    }
}

static const AVFilterPad pad_d3d12_inputs[] = {
    {
        .name         = "default",
        .type         = AVMEDIA_TYPE_VIDEO,
        .filter_frame = pad_d3d12_filter_frame,
    },
};

static const AVFilterPad pad_d3d12_outputs[] = {
    {
        .name         = "default",
        .type         = AVMEDIA_TYPE_VIDEO,
        .config_props = pad_d3d12_config_props,
    },
};

#define OFFSET(x) offsetof(PadD3D12Context, x)
#define FLAGS (AV_OPT_FLAG_FILTERING_PARAM | AV_OPT_FLAG_VIDEO_PARAM)

static const AVOption pad_d3d12_options[] = {
    { "width",  "set the pad area width expression",  OFFSET(w_expr), AV_OPT_TYPE_STRING, { .str = "iw" }, 0, 0, FLAGS },
    { "w",      "set the pad area width expression",  OFFSET(w_expr), AV_OPT_TYPE_STRING, { .str = "iw" }, 0, 0, FLAGS },
    { "height", "set the pad area height expression", OFFSET(h_expr), AV_OPT_TYPE_STRING, { .str = "ih" }, 0, 0, FLAGS },
    { "h",      "set the pad area height expression", OFFSET(h_expr), AV_OPT_TYPE_STRING, { .str = "ih" }, 0, 0, FLAGS },
    { "x",      "set the x offset expression for the input image position", OFFSET(x_expr), AV_OPT_TYPE_STRING, { .str = "0" }, 0, 0, FLAGS },
    { "y",      "set the y offset expression for the input image position", OFFSET(y_expr), AV_OPT_TYPE_STRING, { .str = "0" }, 0, 0, FLAGS },
    { "color",  "set the color of the padded area border", OFFSET(rgba_color), AV_OPT_TYPE_COLOR, { .str = "black" }, .flags = FLAGS },
    { "aspect", "pad to fit an aspect instead of a resolution", OFFSET(aspect), AV_OPT_TYPE_RATIONAL, { .dbl = 0 }, 0, DBL_MAX, FLAGS },
    { NULL }
};

AVFILTER_DEFINE_CLASS(pad_d3d12);

const FFFilter ff_vf_pad_d3d12 = {
    .p.name           = "pad_d3d12",
    .p.description    = NULL_IF_CONFIG_SMALL("Pad the input video using Direct3D12"),
    .priv_size        = sizeof(PadD3D12Context),
    .p.priv_class     = &pad_d3d12_class,
    .uninit           = pad_d3d12_uninit,
    FILTER_INPUTS(pad_d3d12_inputs),
    FILTER_OUTPUTS(pad_d3d12_outputs),
    FILTER_SINGLE_PIXFMT(AV_PIX_FMT_D3D12),
    .p.flags          = AVFILTER_FLAG_HWDEVICE,
    .flags_internal   = FF_FILTER_FLAG_HWFRAME_AWARE,
};
