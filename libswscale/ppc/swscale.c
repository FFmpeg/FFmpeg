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

#include "libavutil/attributes.h"
#include "libavutil/cpu.h"
#include "libavutil/ppc/cpu.h"

#include "libswscale/swscale_internal.h"

av_cold void ff_sws_hscale_dsp_init_ppc(SwsHScaleDSP *dsp, int src_bits, int dst_bits,
                                        const int32_t *filter_pos, int filter_size,
                                        int dst_w, int cpu_flags)
{
    if (PPC_ALTIVEC(cpu_flags))
        ff_sws_hscale_dsp_init_altivec(dsp, src_bits, dst_bits, filter_pos, filter_size,
                                       dst_w, cpu_flags);
    if (PPC_VSX(cpu_flags))
        ff_sws_hscale_dsp_init_vsx(dsp, src_bits, dst_bits, filter_pos, filter_size,
                                   dst_w, cpu_flags);
}

av_cold void ff_sws_init_swscale_ppc(SwsInternal *c)
{
    int cpu_flags = av_get_cpu_flags();

    if (PPC_ALTIVEC(cpu_flags))
        ff_sws_init_swscale_altivec(c);
    if (PPC_VSX(cpu_flags))
        ff_sws_init_swscale_vsx(c);
}
