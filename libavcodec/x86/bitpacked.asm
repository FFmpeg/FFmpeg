;******************************************************************************
;* Bitpacked 10-bit YUV 4:2:2 unpacking
;* Copyright (c) 2026 Devin Heitmueller <dheitmueller@ltnglobal.com>
;*
;* This file is part of FFmpeg.
;*
;* FFmpeg is free software; you can redistribute it and/or
;* modify it under the terms of the GNU Lesser General Public
;* License as published by the Free Software Foundation; either
;* version 2.1 of the License, or (at your option) any later version.
;*
;* FFmpeg is distributed in the hope that it will be useful,
;* but WITHOUT ANY WARRANTY; without even the implied warranty of
;* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
;* Lesser General Public License for more details.
;*
;* You should have received a copy of the GNU Lesser General Public
;* License along with FFmpeg; if not, write to the Free Software
;* Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
;******************************************************************************

%include "libavutil/x86/x86util.asm"

SECTION_RODATA 64

unpack_shuf_avx512icl:
    db  2, 1,  4, 3,  7, 6,  9, 8, 12,11, 14,13, 17,16, 19,18
    db 22,21, 24,23, 27,26, 29,28, 32,31, 34,33, 37,36, 39,38
    db  1, 0,  6, 5, 11,10, 16,15, 21,20, 26,25, 31,30, 36,35
    db  3, 2,  8, 7, 13,12, 18,17, 23,22, 28,27, 33,32, 38,37
unpack_mult_avx512icl:
    times 8 dw 4,64
    times 8 dw 1
    times 8 dw 16
input_mask_avx512icl: dq 0x000000ffffffffff
tail_mask_avx512icl:  dq 0x00000000000fffff

unpack_mult: dw 4,64,4,64, 1,1, 16,16
ALIGN 32
unpack_shuf:
    db 2,1, 4,3,  7, 6,  9, 8, 1,0,  6,5, 3,2,  8,7
    db 6,5, 8,7, 11,10, 13,12, 5,4, 10,9, 7,6, 12,11
unpack_shuf_avx2:
    db 4,3, 6,5,  9, 8, 11,10, 3,2,  8,7, 5,4, 10,9
    db 8,7,10,9, 13,12, 15,14, 7,6, 12,11, 9,8, 14,13

SECTION .text

; ff_bitpacked_unpack_yuv422p10(const uint8_t *src,
;                               uint16_t *y, uint16_t *u, uint16_t *v,
;                               int width)
; Form four big-endian 16-bit windows per five input bytes. Multiplication by
; 1, 4, 16 and 64 aligns all four samples for a common six-bit right shift.
INIT_XMM ssse3
cglobal bitpacked_unpack_yuv422p10, 5, 5, 5, src, y, u, v, w
    movsxdifnidn wq, wd
    lea            yq, [yq+2*wq]
    add            uq, wq
    add            vq, wq
    neg            wq

    mova           m4, [unpack_shuf]
    mova           m3, [unpack_mult]

.loop:
    movu           m0, [srcq]
    movq           m1, [srcq+10]
    pinsrw         m1, [srcq+18], 4

    pshufb         m0, m4
    pshufb         m1, m4
    pmullw         m0, m3
    pmullw         m1, m3
    psrlw          m0, 6
    psrlw          m1, 6

    punpcklqdq     m2, m0, m1
    movu           [yq+2*wq], m2

    punpckhdq      m0, m1
    movq      [uq+wq], m0
    movhps    [vq+wq], m0

    add            srcq, 20
    add            wq, 8
    jl             .loop

    RET

%if HAVE_AVX2_EXTERNAL
%macro unpack_16 0
    ; m0 contains the first and third 10-byte groups; m1 the second and fourth.
    movu           m0, [srcq]
    movu           m1, [srcq+8]

    pshufb         m0, m4
    pshufb         m1, m5
    pmullw         m0, m3
    pmullw         m1, m3
    psrlw          m0, 6
    psrlw          m1, 6

    punpcklqdq     m2, m0, m1
    movu           [yq], m2

    punpckhdq      m0, m1
    vpermq         m0, m0, q3120
    movu         [uq], xm0
    vextracti128 [vq], m0, 1

    add            srcq, 40
    add            yq, 32
    add            uq, 16
    add            vq, 16
%endmacro

INIT_YMM avx2
cglobal bitpacked_unpack_yuv422p10, 5, 5, 6, src, y, u, v, w
    mova           m4, [unpack_shuf]
    mova           m5, [unpack_shuf_avx2]
    VBROADCASTI128 m3, [unpack_mult]

    sub            wd, 16
    jl             .tail
.loop:
    unpack_16
    sub            wd, 16
    jge            .loop

.tail:
    add            wd, 16
    jz             .ret
    movu          xm0, [srcq]
    movd          xm1, [srcq+16]
    palignr       xm1, xm0, 10

    pshufb        xm0, xm4
    pshufb        xm1, xm4
    pmullw        xm0, xm3
    pmullw        xm1, xm3
    psrlw         xm0, 6
    psrlw         xm1, 6

    punpcklqdq    xm2, xm0, xm1
    movu         [yq], xm2

    punpckhdq     xm0, xm1
    movq         [uq], xm0
    movhps       [vq], xm0
.ret:
    RET
%endif

%if HAVE_AVX512ICL_EXTERNAL
INIT_ZMM avx512icl
cglobal bitpacked_unpack_yuv422p10, 5, 5, 4, src, y, u, v, w
    mova           m2, [unpack_shuf_avx512icl]
    mova           m3, [unpack_mult_avx512icl]
    kmovq          k1, [input_mask_avx512icl]
    kmovq          k2, [tail_mask_avx512icl]

    test           wd, 8
    jz             .setup
    vmovdqu8       m0{k2}{z}, [srcq]
    vpermb         m0, m2, m0
    pmullw         m0, m3
    psrlw          m0, 6

    movu         [yq], xm0
    vextracti64x2 xm1, m0, 2
    vextracti64x2 xm0, m0, 3
    movq         [uq], xm1
    movq         [vq], xm0

    add            srcq, 20
    add            yq, 16
    add            uq, 8
    add            vq, 8
    sub            wd, 8
    jz             .ret

.setup:
    movsxdifnidn   wq, wd
    lea            yq, [yq+2*wq]
    add            uq, wq
    add            vq, wq
    neg            wq

.loop:
    vmovdqu8       m0{k1}{z}, [srcq]
    vpermb         m0, m2, m0
    pmullw         m0, m3
    psrlw          m0, 6

    movu    [yq+2*wq], ym0
    vextracti64x2 [uq+wq], m0, 2
    vextracti64x2 [vq+wq], m0, 3

    add            srcq, 40
    add            wq, 16
    jl             .loop

.ret:
    RET
%endif
