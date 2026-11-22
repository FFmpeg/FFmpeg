/*
 * Constants for DV codec
 * Copyright (c) 2002 Fabrice Bellard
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
 * Constants for DV codec.
 */

#ifndef AVCODEC_DV_H
#define AVCODEC_DV_H

#include <stdint.h>

enum DVSectionType {
    DV_SECT_HEADER  = 0x1f,
    DV_SECT_SUBCODE = 0x3f,
    DV_SECT_VAUX    = 0x56,
    DV_SECT_AUDIO   = 0x76,
    DV_SECT_VIDEO   = 0x96,
};

enum DVPackType {
    DV_HEADER525     = 0x3f,  /* see dv_write_pack for important details on */
    DV_HEADER625     = 0xbf,  /* these two packs */
    DV_TIMECODE      = 0x13,
    DV_BINARY_GROUP  = 0x14,
    DV_AUDIO_SOURCE  = 0x50,
    DV_AUDIO_CONTROL = 0x51,
    DV_AUDIO_RECDATE = 0x52,
    DV_AUDIO_RECTIME = 0x53,
    DV_VIDEO_SOURCE  = 0x60,
    DV_VIDEO_CONTROL = 0x61,
    DV_VIDEO_RECDATE = 0x62,
    DV_VIDEO_RECTIME = 0x63,
    DV_UNKNOWN_PACK  = 0xff,
};

static inline void ff_dv_write_ssyb_id(uint8_t *buf, int number, int first_half,
                                       int apt, int ap3)
{
    /* AP3 in SSYBs 0 and 6, APT in 11, reserved elsewhere. */
    int id = number == 0 || number == 6 ? ap3 : number == 11 ? apt : 7;

    buf[0] = (first_half << 7) | (id << 4) | 0x0f;
    buf[1] = 0xf0 | number;
    buf[2] = 0xff;
}

/**
 * Check the display select mode of a VAUX source control pack for 16:9.
 *
 * @param apt track application ID from the DIF header, 0 for IEC 61834
 * @param vsc VAUX source control pack
 */
static inline int ff_dv_is_16_9(int apt, const uint8_t *vsc)
{
    int disp  = vsc[2] & 0x07;
    int bcsys = vsc[3] & 0x03;

    /* IEC 61834-4 9.2: DISP 010 is 16:9 squeeze with BCSYS 0 and
     * 14:9 letterbox with BCSYS 1; DISP 111 with BCSYS 1 is 16:9
     * anamorphic. Keep the IEC DISP 111 fallback for older streams.
     * SMPTE 314M and 370M only define 16:9 squeeze. */
    if (disp == 2)
        return apt || bcsys != 1;
    return !apt && disp == 7;
}

#define DV_PROFILE_IS_HD(p) ((p)->video_stype & 0x10)
#define DV_PROFILE_IS_1080i50(p) (((p)->video_stype == 0x14) && ((p)->dsf == 1))
#define DV_PROFILE_IS_1080i60(p) (((p)->video_stype == 0x14) && ((p)->dsf == 0))
#define DV_PROFILE_IS_720p50(p)  (((p)->video_stype == 0x18) && ((p)->dsf == 1))

/**
 * largest possible DV frame, in bytes (1080i50)
 */
#define DV_MAX_FRAME_SIZE 576000

// LCM of video framerate numerators
#define DV_TIMESCALE_VIDEO 60000

// LCM of audio sample rates
#define DV_TIMESCALE_AUDIO 14112000

/**
 * maximum number of blocks per macroblock in any DV format
 */
#define DV_MAX_BPM 8

#endif /* AVCODEC_DV_H */
