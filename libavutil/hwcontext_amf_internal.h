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


#ifndef AVUTIL_HWCONTEXT_AMF_INTERNAL_H
#define AVUTIL_HWCONTEXT_AMF_INTERNAL_H
#include <AMF/core/Factory.h>
#include <AMF/core/Context.h>
#include <AMF/core/Surface.h>

#include "buffer.h"

static inline void ff_amf_surface_buffer_free(void *opaque, uint8_t *data)
{
    AVBufferRef *device_ref = opaque;
    AMFSurface *surface = (AMFSurface *)data;

    if (surface && surface->pVtbl)
        surface->pVtbl->Release(surface);
    av_buffer_unref(&device_ref);
}

static inline AVBufferRef *ff_amf_surface_buffer_create(const AVBufferRef *device,
                                                       AMFSurface *surface, int flags)
{
    AVBufferRef *device_ref = av_buffer_ref(device);
    AVBufferRef *buf;

    if (!device_ref)
        return NULL;

    buf = av_buffer_create((uint8_t *)surface, sizeof(surface),
                           ff_amf_surface_buffer_free, device_ref, flags);
    if (!buf)
        av_buffer_unref(&device_ref);
    return buf;
}

/**
* Error handling helper
*/
#define AMF_RETURN_IF_FALSE(avctx, exp, ret_value, /*message,*/ ...) \
    if (!(exp)) { \
        av_log(avctx, AV_LOG_ERROR, __VA_ARGS__); \
        return ret_value; \
    }

#define AMF_GOTO_FAIL_IF_FALSE(avctx, exp, ret_value, /*message,*/ ...) \
    if (!(exp)) { \
        av_log(avctx, AV_LOG_ERROR, __VA_ARGS__); \
        ret = ret_value; \
        goto fail; \
    }

#define AMF_TIME_BASE_Q          (AVRational){1, AMF_SECOND}

#define AMF_IFACE_CALL(this, function, ...) ((this)->pVtbl->function((this), ##__VA_ARGS__))

#endif /* AVUTIL_HWCONTEXT_AMF_INTERNAL_H */
