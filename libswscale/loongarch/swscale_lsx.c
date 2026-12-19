/*
 * Loongson LSX optimized swscale
 *
 * Copyright (c) 2023 Loongson Technology Corporation Limited
 * Contributed by Lu Wang <wanglu@loongson.cn>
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

#include "swscale_loongarch.h"

void ff_hscale_16_to_15_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                            const uint8_t *_src, const int16_t *filter,
                            const int32_t *filterPos, int filterSize)
{
    int sh = ff_sws_hscale_src_bits(src_format) - 1;
    ff_hscale_16_to_15_sub_lsx(src_format, _dst, dstW, _src, filter, filterPos, filterSize, sh);
}

void ff_hscale_16_to_19_lsx(enum AVPixelFormat src_format, int16_t *_dst, int dstW,
                            const uint8_t *_src, const int16_t *filter,
                            const int32_t *filterPos, int filterSize)
{
    int sh = ff_sws_hscale_src_bits(src_format) - 5;
    ff_hscale_16_to_19_sub_lsx(src_format, _dst, dstW, _src, filter, filterPos, filterSize, sh);
}
