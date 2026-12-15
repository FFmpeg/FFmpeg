;*****************************************************************************
;* x86-optimized functions for fspp filter
;*
;* Copyright (c) 2003 Michael Niedermayer <michaelni@gmx.at>
;* Copyright (C) 2005 Nikolaj Poroshin <porosh3@psu.ru>
;*
;* This file is part of FFmpeg.
;*
;* FFmpeg is free software; you can redistribute it and/or modify
;* it under the terms of the GNU General Public License as published by
;* the Free Software Foundation; either version 2 of the License, or
;* (at your option) any later version.
;*
;* FFmpeg is distributed in the hope that it will be useful,
;* but WITHOUT ANY WARRANTY; without even the implied warranty of
;* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
;* GNU General Public License for more details.
;*
;* You should have received a copy of the GNU General Public License along
;* with FFmpeg; if not, write to the Free Software Foundation, Inc.,
;* 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
;******************************************************************************

%include "libavutil/x86/x86util.asm"

SECTION_RODATA

cextern fspp_dither
pw_4546: times 8 dw 0x4546 ; FIX(1.082392200, 13)*2
pw_61F8: times 8 dw 0x61F8 ; FIX(0.382683433, 14)*4
pw_539F: times 8 dw 0x539F ; FIX(1.306562965, 14)
pw_5A82: times 8 dw 0x5A82 ; FIX(1.414213562, 14)
pw_7642: times 8 dw 0x7642 ; FIX(1.847759065, 13)*2
pw_AC62: times 8 dw 0xAC62 ; FIX(-2.613125930, 13)
pw_2:    times 8 dw 2
pw_187E: times 8 dw 0x187E ; FIX64(0.382683433, 14)
pw_22A3: times 8 dw 0x22A3 ; FIX64(1.082392200, 13)
pw_2D41: times 8 dw 0x2D41 ; FIX64(1.414213562, 13)
pw_3B21: times 8 dw 0x3B21 ; FIX64(1.847759065, 13)
pw_4:    times 8 dw 4

SECTION .text

%define DCTSIZE 8

INIT_XMM sse2

;void ff_store_slice_sse2(uint8_t *dst, int16_t *src,
;                         ptrdiff_t dst_stride, ptrdiff_t src_stride,
;                         ptrdiff_t width, ptrdiff_t height, ptrdiff_t log2_scale)
%if ARCH_X86_64
cglobal store_slice, 7, 9, 5, dst, src, dst_stride, src_stride, width, dither_height, dither, tmp, tmp2
%else
cglobal store_slice, 2, 7, 5, dst, src, width, dither_height, dither, tmp, tmp2
%define dst_strideq r2m
%define src_strideq r3m
    mov       widthq, r4m
    mov       dither_heightq, r5m
    mov       ditherq, r6m ; log2_scale
%endif
    add       widthq, 7
    mov       tmpq, src_strideq
    and       widthq, ~7
    sub       dst_strideq, widthq
    movd      m4, ditherd ; log2_scale
    xor       ditherq, -1 ; log2_scale
    mov       tmp2q, tmpq
    add       ditherq, 7 ; log2_scale
    neg       tmpq
    sub       tmp2q, widthq
    movd      m2, ditherd ; log2_scale
    add       tmp2q, tmp2q
    lea       ditherq, [fspp_dither]
    mov       src_strideq, tmp2q
    shl       tmpq, 4
    lea       dither_heightq, [ditherq+dither_heightq*8]
    pxor      m1, m1

.loop_height:
    movq      m3, [ditherq]
    punpcklbw m3, m1
    mov       tmp2q, widthq
    psraw     m3, m4

.loop_width:
    mova      m0, [srcq]
    mova      [srcq+tmpq], m1
    paddw     m0, m3
    mova      [srcq], m1
    psraw     m0, m2
    packuswb  m0, m0
    add       srcq, 16
    movq      [dstq], m0
    add       dstq, 8
    sub       tmp2q, 8
    jg .loop_width

    add       srcq, src_strideq
    add       ditherq, 8
    add       dstq, dst_strideq
    cmp       ditherq, dither_heightq
    jl .loop_height
    RET

;void ff_store_slice2_sse2(uint8_t *dst, int16_t *src,
;                          ptrdiff_t dst_stride, ptrdiff_t src_stride,
;                          ptrdiff_t width, ptrdiff_t height, ptrdiff_t log2_scale)
%if ARCH_X86_64
cglobal store_slice2, 7, 9, 5, dst, src, dst_stride, src_stride, width, dither_height, dither, tmp, tmp2
%else
cglobal store_slice2, 0, 7, 5, dst, src, width, dither_height, dither, tmp, tmp2
%define dst_strideq r2m
%define src_strideq r3m
    mov       dstq, dstm
    mov       srcq, srcm
    mov       widthq, r4m
    mov       dither_heightq, r5m
    mov       ditherq, r6m ; log2_scale
%endif
    add       widthq, 7
    mov       tmpq, src_strideq
    and       widthq, ~7
    sub       dst_strideq, widthq
    movd      m4, ditherd ; log2_scale
    xor       ditherq, -1 ; log2_scale
    mov       tmp2q, tmpq
    add       ditherq, 7 ; log2_scale
    sub       tmp2q, widthq
    movd      m2, ditherd ; log2_scale
    add       tmp2q, tmp2q
    lea       ditherq, [fspp_dither]
    mov       src_strideq, tmp2q
    shl       tmpq, 5
    lea       dither_heightq, [ditherq+dither_heightq*8]
    pxor      m1, m1

.loop_height:
    movq      m3, [ditherq]
    punpcklbw m3, m1
    mov       tmp2q,widthq
    psraw     m3, m4

.loop_width:
    mova      m0, [srcq]
    paddw     m0, m3
    paddw     m0, [srcq+tmpq]
    mova      [srcq+tmpq], m1
    psraw     m0, m2
    packuswb  m0, m0
    movq      [dstq], m0
    add       srcq, 16
    add       dstq, 8
    sub       tmp2q, 8
    jg .loop_width

    add       srcq, src_strideq
    add       ditherq, 8
    add       dstq, dst_strideq
    cmp       ditherq, dither_heightq
    jl .loop_height
    RET

;void ff_mul_thrmat_sse2(int16_t *thr_adr_noq, int16_t *thr_adr, int q);
cglobal mul_thrmat, 3, 3, 5, thrn, thr, q
    movd      m4, qd
    mova      m0, [thrnq]
    punpcklwd m4, m4
    mova      m1, [thrnq+16]
    pshufd    m4, m4, 0
    pmullw    m0, m4
    mova      m2, [thrnq+16*2]
    pmullw    m1, m4
    mova      m3, [thrnq+16*3]
    pmullw    m2, m4
    mova      [thrq], m0
    mova      m0, [thrnq+16*4]
    pmullw    m3, m4
    mova      [thrq+16], m1
    mova      m1, [thrnq+16*5]
    pmullw    m0, m4
    mova      [thrq+16*2], m2
    mova      m2, [thrnq+16*6]
    pmullw    m1, m4
    mova      [thrq+16*3], m3
    mova      m3, [thrnq+16*7]
    pmullw    m2, m4
    mova      [thrq+16*4], m0
    pmullw    m3, m4
    mova      [thrq+16*5], m1
    mova      [thrq+16*6], m2
    mova      [thrq+16*7], m3
    RET

%macro COLUMN_FDCT 1
    mova      m1, [srcq+DCTSIZE*0*2]
    mova      m7, [srcq+DCTSIZE*3*2]
    mova      m0, m1
    paddw     m1, [srcq+DCTSIZE*7*2]
    mova      m3, m7
    paddw     m7, [srcq+DCTSIZE*4*2]
    mova      m5, m1
    mova      m6, [srcq+DCTSIZE*1*2]
    psubw     m1, m7
    mova      m2, [srcq+DCTSIZE*2*2]
    mova      m4, m6
    paddw     m6, [srcq+DCTSIZE*6*2]
    paddw     m5, m7
    paddw     m2, [srcq+DCTSIZE*5*2]
    mova      m7, m6
    paddw     m6, m2
    psubw     m7, m2
    mova      m2, m5
%if ARCH_X86_64
    mova      m8, [thrq]
%define THRQ m8
%else
%define THRQ [thrq]
%endif
    paddw     m5, m6
    psubw     m2, m6
    paddw     m7, m1
    mova      m6, [thrq+4*16]
    psllw     m7, 1
    psubw     m5, THRQ
    psubw     m2, m6
    paddusw   m5, THRQ
    paddusw   m2, m6
    pmulhw    m7, SQRT2
    paddw     m5, THRQ
    paddw     m2, m6
    psubusw   m5, THRQ
    psubusw   m2, m6
    paddw     m5, [pw_2]
    mova      m6, m2
    paddw     m2, m5
%if ARCH_X86_64
    mova      m8, [thrq+2*16]
%define THRQ m8
%else
%define THRQ [thrq+2*16]
%endif
    psubw     m5, m6
    mova      m6, m1
    paddw     m1, m7
    psubw     m1, THRQ
    psubw     m6, m7
    mova      m7, [thrq+6*16]
    psraw     m5, 2
    paddusw   m1, THRQ
    psubw     m6, m7
    paddw     m1, THRQ
    paddusw   m6, m7
    psubusw   m1, THRQ
    paddw     m6, m7
    psubw     m3, [srcq+DCTSIZE*4*2]
    psubusw   m6, m7
    mova      m7, m1
    psraw     m2, 2
    psubw     m4, [srcq+DCTSIZE*6*2]
    psubw     m1, m6
    psubw     m0, [srcq+DCTSIZE*7*2]
    paddw     m6, m7
    psraw     m6, 2
    mova      m7, m2
    pmulhw    m1, SQRT2
    paddw     m2, m6
    mova    tmp0, m2
    psubw     m7, m6
    mova      m2, [srcq+DCTSIZE*2*2]
    psubw     m1, m6
    psubw     m2, [srcq+DCTSIZE*5*2]
    mova      m6, m5
    mova    tmp3, m7
    paddw     m3, m2
    paddw     m2, m4
    paddw     m4, m0
    mova      m7, m3
    psubw     m3, m4
    psllw     m7, 1
    pmulhw    m3, [pw_61F8]
    psllw     m4, 2
    add     srcq, 32
    pmulhw    m7, [pw_4546]
    psllw     m2, 1
    pmulhw    m4, [pw_539F]
    paddw     m5, m1
    pmulhw    m2, SQRT2
    psubw     m6, m1
    paddw     m7, m3
    mova    tmp1, m5
    paddw     m4, m3
    mova      m3, [thrq+3*16]
    mova      m1, m0
    mova    tmp2, m6
    psubw     m1, m2
    paddw     m0, m2
    mova      m5, m1
    mova      m2, [thrq+5*16]
    psubw     m1, m7
    paddw     m5, m7
    psubw     m1, m3
    mova      m7, [thrq+16]
    psubw     m5, m2
    mova      m6, m0
    paddw     m0, m4
    paddusw   m1, m3
    psubw     m6, m4
    mova      m4, [thrq+7*16]
    psubw     m0, m7
    psubw     m6, m4
    paddusw   m5, m2
    paddusw   m6, m4
    paddw     m1, m3
    paddw     m5, m2
    paddw     m6, m4
    psubusw   m1, m3
    psubusw   m5, m2
    psubusw   m6, m4
    mova      m4, m1
    por       m4, m5
    paddusw   m0, m7
    por       m4, m6
    paddw     m0, m7
    packssdw  m4, m4
    psubusw   m0, m7
%if ARCH_X86_64
    movq    tmpq, m4
%else
    packssdw  m4, m4
    movd    tmpd, m4
%endif
    or      tmpq, tmpq
    jnz %1
    mova      m4, tmp0
    psraw     m3, m0, 2
    mova      m5, [outq+DCTSIZE*0*2]
    pmulhw    m1, m0, [pw_7642]
    pmulhw    m2, m0, [pw_4546]
    pmulhw    m0, SQRT2
    paddw     m5, m4
    mova      m6, tmp1
    psubw     m2, m1
    psubw     m4, m3
    mova      m7, [outq+DCTSIZE*1*2]
    paddw     m5, m3
    psubw     m1, m3
    mova      [outq+DCTSIZE*7*2], m4
    psubw     m0, m1
    paddw     m2, m0
    mova      [outq+DCTSIZE*0*2], m5
    paddw     m7, m6
    mova      m3, tmp2
    psubw     m6, m1
    mova      m4, [outq+DCTSIZE*2*2]
    paddw     m7, m1
    mova  [outq], m5
    paddw     m4, m3
    mova      [outq+DCTSIZE*6*2], m6
    psubw     m3, m0
    mova      m5, [outq+DCTSIZE*5*2]
    paddw     m4, m0
    mova      m6, [outq+DCTSIZE*3*2]
    paddw     m5, m3
    mova      m0, tmp3
    mova      [outq+DCTSIZE*1*2], m7
    paddw     m6, m0
    mova      [outq+DCTSIZE*2*2], m4
    paddw     m0, m2
    mova      m7, [outq+DCTSIZE*4*2]
    psubw     m6, m2
    mova      [outq+DCTSIZE*5*2], m5
    paddw     m7, m0
    mova      [outq+DCTSIZE*3*2], m6
    mova      [outq+DCTSIZE*4*2], m7
    add     outq, 32
%endmacro

%macro COLUMN_IDCT 0
    mova      m3, m5
    psubw     m5, m1
    paddw     m3, m1
    mova      m2, m0
    psubw     m0, m6
    psllw     m1, m5, 1
    pmulhw    m1, [pw_AC62]
    paddw     m5, m0
    pmulhw    m5, [pw_7642]
    paddw     m2, m6
    pmulhw    m0, [pw_4546]
    mova      m7, m2
    mova      m4, tmp0
    psubw     m2, m3
    paddw     m7, m3
    pmulhw    m2, SQRT2
    mova      m6, m4
    psraw     m7, 2
    paddw     m4, [outq]
    psubw     m6, m7
    mova      m3, tmp1
    paddw     m4, m7
    mova      [outq+DCTSIZE*7*2], m6
    paddw     m1, m5
    mova  [outq], m4
    psubw     m1, m7
    mova      m7, tmp2
    psubw     m0, m5
    mova      m6, tmp3
    mova      m5, m3
    paddw     m3, [outq+DCTSIZE*1*2]
    psubw     m5, m1
    psubw     m2, m1
    paddw     m3, m1
    mova      [outq+DCTSIZE*6*2], m5
    mova      m4, m7
    paddw     m7, [outq+DCTSIZE*2*2]
    psubw     m4, m2
    paddw     m4, [outq+DCTSIZE*5*2]
    paddw     m7, m2
    mova      [outq+DCTSIZE*1*2], m3
    paddw     m0, m2
    mova      [outq+DCTSIZE*2*2], m7
    mova      m1, m6
    paddw     m6, [outq+DCTSIZE*4*2]
    psubw     m1, m0
    paddw     m1, [outq+DCTSIZE*3*2]
    paddw     m6, m0
    mova      [outq+DCTSIZE*5*2], m4
    mova      [outq+DCTSIZE*4*2], m6
    mova      [outq+DCTSIZE*3*2], m1
    add     outq, 32
%endmacro

;void ff_column_fidct_sse2(int16_t *thr_adr, int16_t *data, int16_t *output, int cnt);
cglobal column_fidct, 4, 5, 8+5*ARCH_X86_64, 64*!ARCH_X86_64, thr, src, out, cnt, tmp
%if ARCH_X86_64
    %define tmp0 m8
    %define tmp1 m9
    %define tmp2 m10
    %define tmp3 m11
    %define SQRT2 m12
    mova     m12, [pw_5A82]
%else
    %define tmp0 [rsp]
    %define tmp1 [rsp+16]
    %define tmp2 [rsp+2*16]
    %define tmp3 [rsp+3*16]
    %define SQRT2 [pw_5A82]
%endif
.fdct:
    COLUMN_FDCT .idct
    sub    cntd, 2
    jg .fdct
    RET

.idct:
    COLUMN_IDCT
    sub    cntd, 2
    jg .fdct
    RET

;void ff_fsppdsp_row_idct_sse2(int16_t *workspace, int16_t *output_adr, ptrdiff_t output_stride, int cnt);
cglobal fsppdsp_row_idct, 4, 6, 9, ARCH_X86_32*mmsize, src, dst, stride, cnt, stride3, dst4
    add        strideq, strideq
    lea          dst4q, [dstq+4*strideq]
    lea       stride3q, [strideq+2*strideq]

.loop:
    mova            m0, [srcq+DCTSIZE*0*2]
    mova            m1, [srcq+DCTSIZE*1*2]
    mova            m2, [srcq+DCTSIZE*2*2]
    mova            m3, [srcq+DCTSIZE*3*2]
    SBUTTERFLY      wd, 0, 1, 7
    mova            m4, [srcq+DCTSIZE*4*2]
    mova            m5, [srcq+DCTSIZE*5*2]
    SBUTTERFLY      wd, 2, 3, 7
    mova            m6, [srcq+DCTSIZE*6*2]
    SBUTTERFLY      wd, 4, 5, 7
%if ARCH_X86_64
    SWAP             8, 2, 7
%else
    mova         [esp], m2
%endif
    mova            m2, [srcq+DCTSIZE*7*2]
    SBUTTERFLY      wd, 6, 2, 7
    SBUTTERFLY      dq, 1, 3, 7
    SBUTTERFLY      dq, 5, 2, 7
    SBUTTERFLY     qdq, 1, 5, 7  ; m1: wsptr[4], m5: wsptr[5]
    SUMSUB_BA        w, 5, 1, 7  ; m5: z13, m1: z10
    SBUTTERFLY     qdq, 3, 2, 7  ; m3: wsptr[6], m2: wsptr[7]
    SUMSUB_BA        w, 2, 3, 7  ; m2: z11, m3: z12
    SBUTTERFLY      dq, 4, 6, 7
    paddw           m7, m1, m3   ; z10+z12, part of z5
    add           srcq, 8*2*DCTSIZE
    pmulhw          m1, [pw_AC62] ; part of tmp12
    pmulhw          m7, [pw_3B21] ; z5
    pmulhw          m3, [pw_22A3] ; part of tmp10
    paddw           m1, m7        ; tmp12
    psubw           m3, m7        ; tmp10
%if ARCH_X86_64
    SBUTTERFLY      dq, 0, 8, 7
%else
    punpckhdq       m7, m0, [esp]
    punpckldq       m0, [esp]
    mova         [esp], m6
    SWAP             6, 7
%endif
    psllw           m1, 3
    SUMSUB_BA        w, 5, 2, 7   ; m5: tmp7, m2: z11 - z13
    pmulhw          m2, [pw_2D41] ; tmp11
    psubw           m1, m5        ; tmp6
    SBUTTERFLY     qdq, 0, 4, 7   ; m0: wsptr[0], m4: wsptr[1]
    psllw           m2, 3
    SUMSUB_BA        w, 4, 0, 7   ; m4: tmp13, m0: wsptr[0] - wsptr[1]
    psubw           m2, m1        ; tmp5
    pmulhw          m0, [pw_5A82]
    psllw           m3, 3
%if ARCH_X86_64
    SBUTTERFLY     qdq, 8, 6, 7   ; m8: wsptr[2], m6: wsptr[3]
    paddw           m3, m2        ; tmp4
    SWAP             3, 8         ; m3: wsptr[2], m8: tmp4
%else
    punpcklqdq      m7, m6, [esp] ; wsptr[2]
    punpckhqdq      m6, [esp]     ; wsptr[3]
    paddw           m3, m2        ; tmp4
    mova         [esp], m3
    SWAP             3, 7         ; m3: wsptr[2]
%endif
    paddw           m3, [pw_4]
    psllw           m0, 2
    SUMSUB_BA        w, 6, 3, 7   ; m3: tmp10 + 4, m6: tmp11 + 4
    SWAP 3,6
    psubw           m0, m4        ; tmp12
    SUMSUB_BA        w, 4, 3, 7   ; m4: tmp0 + 4, m3: tmp3 + 4
    SUMSUB_BA        w, 5, 4, 7   ; m5: tmp0 + tmp7 + 4, m4: tmp0 - tmp7 + 4
    movu            m7, [dstq]
    psraw           m5, 3
    paddw           m5, m7
    SUMSUB_BA        w, 0, 6, 7   ; m0: tmp1 + 4, m6: tmp2 + 4
    movu        [dstq], m5
    movu            m5, [dstq+strideq]
    SUMSUB_BA        w, 1, 0, 7   ; m1: tmp1 + tmp6 + 4, m0: tmp1 - tmp6 + 4
    psraw           m1, 3
    paddw           m1, m5
    movu            m5, [dstq+2*strideq]
    SUMSUB_BA        w, 2, 6, 7   ; m2: tmp2 + tmp5 + 4, m6: tmp2 - tmp5 + 4
    movu [dstq+strideq], m1
    psraw           m2, 3
    movu            m7, [dstq+stride3q]
%if ARCH_X86_64
    SWAP             1, 8         ; m1: tmp4
%else
    mova            m1, [esp]     ; tmp4
%endif
    paddw           m2, m5
    SUMSUB_BA        w, 1, 3, 5   ; m1: tmp3 + tmp4 + 4, m3: tmp3 - tmp4 + 4
    movu [dstq+2*strideq], m2
    movu            m5, [dst4q]
    psraw           m3, 3
    paddw           m3, m7
    movu [dstq+stride3q], m3
    movu            m7, [dst4q+strideq]
    psraw           m1, 3
    add           dstq, 16
    paddw           m1, m5
    movu       [dst4q], m1
    movu            m5, [dst4q+2*strideq]
    psraw           m6, 3
    paddw           m6, m7
    movu [dst4q+strideq], m6
    movu            m7, [dst4q+stride3q]
    psraw           m0, 3
    paddw           m0, m5
    movu [dst4q+2*strideq], m0
    psraw           m4, 3
    paddw           m4, m7
    movu [dst4q+stride3q], m4
    add          dst4q, 16
    sub           cntd, 2
    jg           .loop
    RET

;void ff_fsppdsp_row_fdct_sse2(int16_t *data, const uint8_t *pixels, ptrdiff_t line_size, int cnt);
cglobal fsppdsp_row_fdct, 4, 6, 9, mmsize*ARCH_X86_32, data, pix, stride, cnt, stride3, pix4
    lea          pix4q, [pixq+4*strideq]
    lea       stride3q, [strideq+strideq*2]

.loop:
    movq            m0, [pixq]
    movq            m1, [pix4q+stride3q]
    movq            m2, [pixq+stride3q]
    pxor            m7, m7
    punpcklbw       m0, m7
    movq            m3, [pix4q]
    punpcklbw       m1, m7
    movq            m4, [pixq+strideq]
    punpcklbw       m2, m7
    movq            m5, [pix4q+2*strideq]
    SUMSUB_BA        w, 1, 0, 6  ; m1: tmp0, m0: tmp7
%if ARCH_X86_32
    mova         [esp], m0
%else
    SWAP             0, 8        ; m8: tmp7
%endif
    punpcklbw       m3, m7
    movq            m0, [pixq+2*strideq]
    SUMSUB_BA        w, 3, 2, 6   ; m3: tmp3, m2: tmp4
    punpcklbw       m4, m7
    SUMSUB_BA        w, 3, 1, 6   ; m3: tmp10, m1: tmp13
    movq            m6, [pix4q+strideq]
    punpcklbw       m5, m7
    punpcklbw       m0, m7
    punpcklbw       m6, m7
    SUMSUB_BA        w, 5, 4, 7   ; m5: tmp1,  m4: tmp6
    SUMSUB_BA        w, 6, 0, 7   ; m6: tmp2,  m0: tmp5
    SUMSUB_BA        w, 6, 5, 7   ; m6: tmp11, m5: tmp12
    paddw           m5, m1
    paddw           m2, m0        ; tmp10 odd
    psllw           m5, 2
    SUMSUB_BA        w, 6, 3, 7   ; m6: dataptr[2], m3: dataptr[3]
    pmulhw          m5, [pw_2D41] ; z1
    paddw           m0, m4        ; tmp11 odd
    add           pixq, 8
    psllw           m0, 2         ; z3
%if ARCH_X86_32
    paddw           m4, [esp]     ; tmp12 odd
%else
    paddw           m4, m8        ; tmp12 odd
%endif
    psllw           m2, 2
    pmulhw          m0, [pw_2D41]
    SBUTTERFLY      wd, 6, 3, 7
    psllw           m4, 2
    SUMSUB_BA        w, 5, 1, 7   ; m5: dataptr[0], m1: dataptr[1]
    SBUTTERFLY      wd, 5, 1, 7
    psubw           m7, m2, m4
    pmulhw          m2, [pw_22A3] ; part of z2
    pmulhw          m7, [pw_187E] ; z5
    pmulhw          m4, [pw_539F] ; part of z4
    add          pix4q, 8
    paddw           m2, m7        ; z2
    paddw           m4, m7        ; z4
    SBUTTERFLY      dq, 5, 6, 7
%if ARCH_X86_32
    movlps     [dataq], m5
    movhps  [dataq+16], m5
    mova            m5, [esp]     ; m5: tmp7
%else
    SWAP             5, 8         ; m5: tmp7, m8: dataptr[0..3], dataptr[0..3]
%endif
    SUMSUB_BA        w, 0, 5, 7   ; m0: z11, m5: z13
    SBUTTERFLY      dq, 1, 3, 7
    SUMSUB_BA        w, 4, 0, 7   ; m4: dataptr[6], m0: dataptr[7]
    SUMSUB_BA        w, 2, 5, 7   ; m2: dataptr[4], m5: dataptr[5]
    SBUTTERFLY      wd, 4, 0, 7
    SBUTTERFLY      wd, 2, 5, 7
    SBUTTERFLY      dq, 2, 4, 7
%if ARCH_X86_64
    SBUTTERFLY     qdq, 8, 2, 7
    mova       [dataq], m8
    mova    [dataq+16], m2
%else
    movlps   [dataq+8], m2
    movhps  [dataq+24], m2
%endif
    SBUTTERFLY     qdq, 6, 4, 7
    mova    [dataq+32], m6
    SBUTTERFLY      dq, 5, 0, 7
    mova    [dataq+48], m4
    SBUTTERFLY     qdq, 1, 5, 7
    mova    [dataq+64], m1
    mova    [dataq+80], m5
    SBUTTERFLY     qdq, 3, 0, 7
    mova    [dataq+96], m3
    mova   [dataq+112], m0
    add          dataq, 8*8*2
    sub           cntd, 2
    jg           .loop
    RET

INIT_MMX mmx
;void ff_row_idct_mmx(int16_t *workspace, int16_t *output_adr, ptrdiff_t output_stride, int cnt);
cglobal row_idct, 4, 5, 0, 16, src, dst, stride, cnt, stride3
    add       strideq, strideq
    lea       stride3q, [strideq+strideq*2]
.loop:
    movq      m0, [srcq+DCTSIZE*0*2]
    movq      m1, [srcq+DCTSIZE*1*2]
    movq      m4, m0
    movq      m2, [srcq+DCTSIZE*2*2]
    punpcklwd m0, m1
    movq      m3, [srcq+DCTSIZE*3*2]
    punpckhwd m4, m1
    movq      m7, m2
    punpcklwd m2, m3
    movq      m6, m0
    punpckldq m0, m2
    punpckhdq m6, m2
    movq      m5, m0
    punpckhwd m7, m3
    psubw     m0, m6
    pmulhw    m0, [pw_5A82]
    movq      m2, m4
    punpckldq m4, m7
    paddw     m5, m6
    punpckhdq m2, m7
    movq      m1, m4
    psllw     m0, 2
    paddw     m4, m2
    movq      m3, [srcq+DCTSIZE*0*2+8]
    psubw     m1, m2
    movq      m2, [srcq+DCTSIZE*1*2+8]
    psubw     m0, m5
    movq      m6, m4
    paddw     m4, m5
    psubw     m6, m5
    movq      m7, m1
    movq      m5, [srcq+DCTSIZE*2*2+8]
    paddw     m1, m0
    movq      [rsp], m4
    movq      m4, m3
    movq      [rsp+8], m6
    punpcklwd m3, m2
    movq      m6, [srcq+DCTSIZE*3*2+8]
    punpckhwd m4, m2
    movq      m2, m5
    punpcklwd m5, m6
    psubw     m7, m0
    punpckhwd m2, m6
    movq      m0, m3
    punpckldq m3, m5
    punpckhdq m0, m5
    movq      m5, m4
    movq      m6, m3
    punpckldq m4, m2
    psubw     m3, m0
    punpckhdq m5, m2
    paddw     m6, m0
    movq      m2, m4
    movq      m0, m3
    psubw     m4, m5
    pmulhw    m0, [pw_AC62]
    paddw     m3, m4
    pmulhw    m3, [pw_3B21]
    paddw     m2, m5
    pmulhw    m4, [pw_22A3]
    movq      m5, m2
    psubw     m2, m6
    paddw     m5, m6
    pmulhw    m2, [pw_2D41]
    paddw     m0, m3
    psllw     m0, 3
    psubw     m4, m3
    movq      m6, [rsp]
    movq      m3, m1
    psllw     m4, 3
    psubw     m0, m5
    psllw     m2, 3
    paddw     m1, m0
    psubw     m2, m0
    psubw     m3, m0
    paddw     m4, m2
    movq      m0, m7
    paddw     m7, m2
    psubw     m0, m2
    movq      m2, [pw_4]
    psubw     m6, m5
    paddw     m5, [rsp]
    paddw     m1, m2
    paddw     m5, m2
    psraw     m1, 3
    paddw     m7, m2
    psraw     m5, 3
    paddw     m5, [dstq]
    psraw     m7, 3
    paddw     m1, [dstq+strideq*1]
    paddw     m0, m2
    paddw     m7, [dstq+strideq*2]
    paddw     m3, m2
    movq      [dstq], m5
    paddw     m6, m2
    movq      [dstq+strideq*1], m1
    psraw     m0, 3
    movq      [dstq+strideq*2], m7
    add       dstq, stride3q
    movq      m5, [rsp+8]
    psraw     m3, 3
    paddw     m0, [dstq+strideq*2]
    psubw     m5, m4
    paddw     m3, [dstq+stride3q*1]
    psraw     m6, 3
    paddw     m4, [rsp+8]
    paddw     m5, m2
    paddw     m6, [dstq+strideq*4]
    paddw     m4, m2
    movq      [dstq+strideq*2], m0
    psraw     m5, 3
    paddw     m5, [dstq]
    psraw     m4, 3
    paddw     m4, [dstq+strideq*1]
    add       srcq, DCTSIZE*2*4
    movq      [dstq+stride3q*1], m3
    movq      [dstq+strideq*4], m6
    movq      [dstq], m5
    movq      [dstq+strideq*1], m4
    sub       dstq, stride3q
    add       dstq, 8
    dec       r3d
    jnz .loop
    RET

;void ff_row_fdct_mmx(int16_t *data, const uint8_t *pixels, ptrdiff_t line_size, int cnt);
cglobal row_fdct, 4, 5, 0, 16, src, pix, stride, cnt, stride3
    lea       stride3q, [strideq+strideq*2]
.loop:
    movd      m0, [pixq]
    pxor      m7, m7
    movd      m1, [pixq+strideq*1]
    punpcklbw m0, m7
    movd      m2, [pixq+strideq*2]
    punpcklbw m1, m7
    punpcklbw m2, m7
    add       pixq,stride3q
    movq      m5, m0
    movd      m3, [pixq+strideq*4]
    movq      m6, m1
    movd      m4, [pixq+stride3q*1]
    punpcklbw m3, m7
    psubw     m5, m3
    punpcklbw m4, m7
    paddw     m0, m3
    psubw     m6, m4
    movd      m3, [pixq+strideq*2]
    paddw     m1, m4
    movq      [rsp], m5
    punpcklbw m3, m7
    movq      [rsp+8], m6
    movq      m4, m2
    movd      m5, [pixq]
    paddw     m2, m3
    movd      m6, [pixq+strideq*1]
    punpcklbw m5, m7
    psubw     m4, m3
    punpcklbw m6, m7
    movq      m3, m5
    paddw     m5, m6
    psubw     m3, m6
    movq      m6, m0
    movq      m7, m1
    psubw     m0, m5
    psubw     m1, m2
    paddw     m7, m2
    paddw     m1, m0
    movq      m2, m7
    psllw     m1, 2
    paddw     m6, m5
    pmulhw    m1, [pw_2D41]
    paddw     m7, m6
    psubw     m6, m2
    movq      m5, m0
    movq      m2, m7
    punpcklwd m7, m6
    paddw     m0, m1
    punpckhwd m2, m6
    psubw     m5, m1
    movq      m6, m0
    movq      m1, [rsp+8]
    punpcklwd m0, m5
    punpckhwd m6, m5
    movq      m5, m0
    punpckldq m0, m7
    paddw     m3, m4
    punpckhdq m5, m7
    movq      m7, m6
    movq      [srcq+DCTSIZE*0*2], m0
    punpckldq m6, m2
    movq      [srcq+DCTSIZE*1*2], m5
    punpckhdq m7, m2
    movq      [srcq+DCTSIZE*2*2], m6
    paddw     m4, m1
    movq      [srcq+DCTSIZE*3*2], m7
    psllw     m3, 2
    movq      m2, [rsp]
    psllw     m4, 2
    pmulhw    m4, [pw_2D41]
    paddw     m1, m2
    psllw     m1, 2
    movq      m0, m3
    pmulhw    m0, [pw_22A3]
    psubw     m3, m1
    pmulhw    m3, [pw_187E]
    movq      m5, m2
    pmulhw    m1, [pw_539F]
    psubw     m2, m4
    paddw     m5, m4
    movq      m6, m2
    paddw     m0, m3
    movq      m7, m5
    paddw     m2, m0
    psubw     m6, m0
    movq      m4, m2
    paddw     m1, m3
    punpcklwd m2, m6
    paddw     m5, m1
    punpckhwd m4, m6
    psubw     m7, m1
    movq      m6, m5
    punpcklwd m5, m7
    punpckhwd m6, m7
    movq      m7, m2
    punpckldq m2, m5
    sub       pixq, stride3q
    punpckhdq m7, m5
    movq      m5, m4
    movq      [srcq+DCTSIZE*0*2+8], m2
    punpckldq m4, m6
    movq      [srcq+DCTSIZE*1*2+8], m7
    punpckhdq m5, m6
    movq      [srcq+DCTSIZE*2*2+8], m4
    add       pixq, 4
    movq      [srcq+DCTSIZE*3*2+8], m5
    add       srcq, DCTSIZE*4*2
    dec       cntd
    jnz .loop
    RET
