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

/**
 * @file
 * Null bitstream filter -- pass the input through unchanged.
 */

#include "libavcodec/bsf_internal.h"

static const AVBitStreamFilterPad null_filterpad[1] = {
    {
        .name = "default",
    }
};

const FFBitStreamFilter ff_null_bsf = {
    .p.name         = "null",
    .filter         = ff_bsf_get_packet_ref,
    BSFILTER_INPUTS(null_filterpad),
    BSFILTER_OUTPUTS(null_filterpad),
};
