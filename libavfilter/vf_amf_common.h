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

#ifndef AVFILTER_AMF_COMMON_H
#define AVFILTER_AMF_COMMON_H

#include "avfilter.h"
#include "libavutil/fifo.h"

#include "AMF/core/Surface.h"
#include "AMF/components/Component.h"
#include "libavutil/hwcontext_amf.h"
#include "libavutil/mastering_display_metadata.h"

typedef struct AMFFilterContext {
    const AVClass *class;

    int width, height;
    enum AVPixelFormat format;
    enum AVPixelFormat format_opt;
    int                eof;
    int                drained;
    int                status;
    int64_t            status_pts;
    AVFifo            *pending;
    int                outputs_per_input;
    int scale_type;
    int in_color_range;
    int in_primaries;
    int in_trc;
    int color_profile;
    int out_color_range;
    int out_primaries;
    int out_trc;
    int tonemapping;
    int fill;
    int fill_color;
    int keep_ratio;
    int acceleration;

    AVMasteringDisplayMetadata *master_display;
    AVContentLightMetadata     *light_meta;

    // HQScaler properties
    int algorithm;
    float sharpness;

    char *w_expr;
    char *h_expr;
    char *format_str;
    int force_original_aspect_ratio;
    int force_divisible_by;
    int reset_sar;
    int transpose;

    AMFComponent        *component;
    AMFComponent        *pre_converter;
    AVBufferRef         *amf_device_ref;

    AVBufferRef         *hwframes_in_ref;
    AVBufferRef         *hwframes_out_ref;
    AVBufferRef         *hwdevice_ref;

    AVAMFDeviceContext  *amf_device_ctx;
    int                  local_context;
    int                  shader_input;
    int                  apply_crop;
} AMFFilterContext;

int amf_filter_init(AVFilterContext *avctx);
void amf_filter_uninit(AVFilterContext *avctx);
enum AVPixelFormat amf_inlink_sw_format(AVFilterLink *inlink);
int amf_init_filter_config(AVFilterLink *outlink, enum AVPixelFormat *in_format);
int amf_check_input_size(AVFilterContext *avctx, enum AVPixelFormat format, int width, int height);
int amf_copy_surface(AVFilterContext *avctx, const AVFrame *frame, AMFSurface* surface);
void amf_free_amfsurface(void *opaque, uint8_t *data);
AVFrame *amf_amfsurface_to_avframe(AVFilterContext *avctx, AMFSurface* pSurface);
int amf_avframe_to_amfsurface(AVFilterContext *avctx, const AVFrame *frame, AMFSurface** ppSurface);
int amf_setup_input_output_formats(AVFilterContext *avctx, const enum AVPixelFormat *input_pix_fmts);
int amf_filter_filter_frame(AVFilterLink *inlink, AVFrame *in);
int amf_filter_activate(AVFilterContext *avctx);

#endif /* AVFILTER_AMF_COMMON_H */
