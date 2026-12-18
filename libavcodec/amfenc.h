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

#ifndef AVCODEC_AMFENC_H
#define AVCODEC_AMFENC_H

#include <AMF/core/Factory.h>

#include <AMF/components/ColorSpace.h>
#include <AMF/components/VideoEncoderVCE.h>
#include <AMF/components/VideoEncoderHEVC.h>
#include <AMF/components/VideoEncoderAV1.h>

#include "libavutil/fifo.h"

#include "avcodec.h"
#include "hwconfig.h"

#define AMF_VERSION_ATLEAST(major, minor, release) \
    (AMF_VERSION_MAJOR > (major) || (AMF_VERSION_MAJOR == (major) && AMF_VERSION_MINOR > (minor)) || (AMF_VERSION_MAJOR == (major) && AMF_VERSION_MINOR == (minor) && AMF_VERSION_RELEASE >= (release)))

#define MAX_LOOKAHEAD_DEPTH 41

/**
* AMF encoder context
*/

typedef struct AMFEncoderContext {
    AVClass            *avclass;
    // access to AMF runtime
    AVBufferRef        *device_ctx_ref;

    //encoder
    AMFComponent       *encoder; ///< AMF encoder object
    amf_bool            eof;     ///< flag indicating EOF happened
    AMF_SURFACE_FORMAT  format;  ///< AMF surface format
    wchar_t             *pts_property_name;
    wchar_t             *av_frame_property_name;

    AVFrame           **attached_frames;
    unsigned int        attached_frames_size;
    int                 nb_attached_frames;
    int                 hwsurfaces_in_queue_max;
    int                 pa_enabled;
    int                 query_timeout_supported;

    // helpers to handle async calls
    int                 delayed_drain;

    // shift dts back by max_b_frames in timing
    AVFifo             *timestamp_list;
    int64_t             dts_delay;
    int64_t             submitted_frame;
    int64_t             encoded_frame;
    AMFBuffer          *retry_output;
    AMFSurface         *pending_input;
    AVFrame            *pending_input_frame;
    int64_t             pending_input_pts;
    enum AVPictureType  pending_input_pict_type;
    int                 pending_input_crop_width;
    int                 pending_input_crop_height;

    // common encoder options

    // Static options, have to be set before Init() call
    int                 usage;
    int                 profile;
    int                 level;
    int                 latency;
    int                 preencode;
    int                 quality;
    int                 b_frame_delta_qp;
    int                 ref_b_frame_delta_qp;
    int                 bit_depth;
    int                 smart_access_video;

    // Dynamic options, can be set after Init() call

    int                 rate_control_mode;
    int                 enforce_hrd;
    int                 filler_data;
    int                 enable_vbaq;
    int                 skip_frame;
    int                 qp_i;
    int                 qp_p;
    int                 qp_b;
    int                 max_au_size;
    int                 header_spacing;
    int                 b_frame_ref;
    int                 intra_refresh_mb;
    int                 coding_mode;
    int                 me_half_pel;
    int                 me_quarter_pel;
    int                 aud;
    int                 max_consecutive_b_frames;
    int                 max_b_frames;
    int                 qvbr_quality_level;
    int                 hw_high_motion_quality_boost;
    int                 forced_idr;
    int                 qp_stats;

    // HEVC - specific options

    int                 gops_per_idr;
    int                 header_insertion_mode;
    int                 min_qp_i;
    int                 max_qp_i;
    int                 min_qp_p;
    int                 max_qp_p;
    int                 min_qp_b;
    int                 max_qp_b;
    int                 tier;

    // AV1 - specific options

    /* enum AMF_VIDEO_ENCODER_AV1_ALIGNMENT_MODE_ENUM, use int for AVOption */
    int                 align;
    /* enum AMF_VIDEO_ENCODER_AV1_AQ_MODE_ENUM */
    int                 aq_mode;

    // Preanalysis - specific options

    int                 preanalysis;
    int                 pa_activity_type;
    int                 pa_scene_change_detection;
    int                 pa_scene_change_detection_sensitivity;
    int                 pa_static_scene_detection;
    int                 pa_static_scene_detection_sensitivity;
    int                 pa_initial_qp;
    int                 pa_max_qp;
    int                 pa_caq_strength;
    int                 pa_frame_sad;
    int                 pa_ltr;
    int                 pa_lookahead_buffer_depth;
    int                 pa_paq_mode;
    int                 pa_taq_mode;
    int                 pa_high_motion_quality_boost_mode;
    int                 pa_adaptive_mini_gop;


} AMFEncoderContext;

extern const AVCodecHWConfigInternal *const ff_amfenc_hw_configs[];

/**
* Common encoder initization function
*/
int ff_amf_encode_init(AVCodecContext *avctx);
/**
* Common encoder termination function
*/
int ff_amf_encode_close(AVCodecContext *avctx);

/**
* Initialize the encoder component. If Init() fails while the preanalysis
* option is unset and the usage enabled pre-analysis, retry without it. If
* set_b_frames is not NULL, the retry also disables adaptive_minigop and calls
* set_b_frames to apply the fixed B-picture settings, with adaptive_disabled
* set if adaptive mini-GOP was enabled.
*/
int ff_amf_init_encoder_component(AVCodecContext *avctx, const wchar_t *pa_enable,
                                  const wchar_t *adaptive_minigop,
                                  void (*set_b_frames)(AVCodecContext *avctx,
                                                       int adaptive_disabled));

/**
* Ecoding one frame - common function for all AMF encoders
*/
int ff_amf_receive_packet(AVCodecContext *avctx, AVPacket *avpkt);

/**
* Query the maximum PA lookahead buffer depth (AMF_PA_LOOKAHEAD_BUFFER_DEPTH).
* Falls back to MAX_LOOKAHEAD_DEPTH for older headers/runtimes or query failure.
* @return 0 and sets *out_max on success; a negative AVERROR on failure.
*/
int ff_amf_get_lookahead_depth_max(AVCodecContext *avctx, AMFComponent *encoder, amf_uint64 runtime_version, amf_int64 *out_max);

/**
* Clamp pa_lookahead_buffer_depth to the AMF-reported maximum and assign it to
* the encoder. Call from within the preanalysis configuration block, before
* encoder Init().
*/
void ff_amf_clamp_lookahead_depth(AVCodecContext *avctx, AMFEncoderContext *ctx);

/**
* Size async_depth (hwsurfaces_in_queue_max) around the lookahead window: widen
* it to hold the lookahead depth read back from the encoder, then cap it at the
* AMF-reported lookahead maximum + 1. Call before encoder Init(), after all
* lookahead/B-frame properties have been set.
*/
void ff_amf_fit_async_depth(AVCodecContext *avctx, AMFEncoderContext *ctx);

/**
* Supported formats
*/
extern const enum AVPixelFormat ff_amf_pix_fmts[];

/**
* Error handling helper
*/
#define AMF_RETURN_IF_FALSE(avctx, exp, ret_value, /*message,*/ ...) \
    if (!(exp)) { \
        av_log(avctx, AV_LOG_ERROR, __VA_ARGS__); \
        return ret_value; \
    }

#endif //AVCODEC_AMFENC_H
