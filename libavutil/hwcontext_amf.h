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


#ifndef AVUTIL_HWCONTEXT_AMF_H
#define AVUTIL_HWCONTEXT_AMF_H

#include "pixfmt.h"
#include "hwcontext.h"
#include <AMF/core/Factory.h>
#include <AMF/core/Context.h>
#include <AMF/core/Trace.h>
#include <AMF/core/Debug.h>
#include <AMF/components/ColorSpace.h>
#include "libavutil/mastering_display_metadata.h"

/**
 * This struct is allocated as AVHWDeviceContext.hwctx
 *
 * A caller that allocates the device with av_hwdevice_ctx_alloc() must set
 * context before calling av_hwdevice_ctx_init(). Such a context is not
 * terminated when the device is freed, only the reference is released, so
 * the caller can keep using it through a reference of its own.
 *
 * Assigning context transfers one reference to the device, even if
 * av_hwdevice_ctx_init() is never called or fails. A caller that keeps using
 * the context must Acquire() a reference for itself before assigning it, and
 * must not call Terminate() while FFmpeg may still use the context, also
 * through a frames context that outlives the caller's device reference.
 *
 * A caller that leaves factory unset must leave library NULL, and the
 * context must come from the AMF runtime that FFmpeg loads. A non-NULL
 * library is closed when the device is freed, also after a failed
 * av_hwdevice_ctx_init(); supplying it transfers one loader reference to
 * the device. The runtime that created context must stay loaded for as
 * long as this device or AMF objects obtained through it are in use; a
 * caller that sets factory and version and leaves library NULL has to
 * ensure that itself. If the caller retains context or any other AMF
 * object after freeing the device, it must keep the originating runtime
 * loaded until those references are released.
 */
typedef struct AVAMFDeviceContext {
    void *              library;
    /**
     * The factory of the AMF runtime.
     *
     * A caller that sets context may leave this unset; av_hwdevice_ctx_init()
     * then loads the runtime and sets library, factory and version. A caller
     * that sets it must set version as well.
     */
    AMFFactory         *factory;
    void               *trace_writer;

    int64_t             version; ///< Packed AMF runtime version returned by AMFQueryVersion().
    /**
     * The AMF context.
     *
     * If av_hwdevice_ctx_init() detects a supported Direct3D or Vulkan
     * device on a context set by the caller, it skips device initialization.
     * Otherwise it attempts to initialize a default device on the context.
     * The reference is released when the device is freed.
     */
    AMFContext         *context;
    AMF_MEMORY_TYPE     memory_type;

    void (*lock)(void *lock_ctx);
    void (*unlock)(void *lock_ctx);
    void *lock_ctx;
} AVAMFDeviceContext;

enum AMF_MEMORY_TYPE av_amf_get_memory_type(AVAMFDeviceContext *amf_ctx);

enum AMF_SURFACE_FORMAT av_av_to_amf_format(enum AVPixelFormat fmt);
enum AVPixelFormat av_amf_to_av_format(enum AMF_SURFACE_FORMAT fmt);

enum AMF_VIDEO_CONVERTER_COLOR_PROFILE_ENUM av_amf_get_color_profile(enum AVColorRange color_range, enum AVColorSpace color_space);
int av_amf_display_mastering_meta_to_hdrmeta(const AVMasteringDisplayMetadata *display_meta, AMFHDRMetadata *hdrmeta);
int av_amf_light_metadata_to_hdrmeta(const AVContentLightMetadata *light_meta, AMFHDRMetadata *hdrmeta);
int av_amf_extract_hdr_metadata(const AVFrame *frame, AMFHDRMetadata *hdrmeta);
int av_amf_attach_hdr_metadata(AVFrame *frame, const AMFHDRMetadata *hdrmeta);

#endif /* AVUTIL_HWCONTEXT_AMF_H */
