;******************************************************************************
;* x86-SIMD-optimized IDCT for prores
;* this is identical to "simple" IDCT written by Michael Niedermayer
;* except for the clip range
;*
;* Copyright (c) 2011 Ronald S. Bultje <rsbultje@gmail.com>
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
;* 51, Inc., Foundation Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
;******************************************************************************

%include "libavutil/x86/x86util.asm"

%if ARCH_X86_64

SECTION_RODATA

; w1_12, w2_12 and w3_12 don't fit into a signed word
; and therefore need special handling in pmaddwd.
%assign w1_12 45451-65536
%assign w2_12 42813-65536
%assign w3_12 38531-65536
%assign w4_12 32767
%assign w5_12 25746
%assign w6_12 17734
%assign w7_12 9041

cextern pw_1
cextern pw_4
cextern pw_1019
cextern pd_8192
; Below are defined in simple_idct10.asm built from selecting idctdsp
cextern w4_plus_w2_hi
cextern w4_min_w2_hi
cextern w4_plus_w6_hi
cextern w4_min_w6_hi
cextern w1_plus_w3_hi
cextern w3_min_w1_hi
cextern w7_plus_w3_hi
cextern w3_min_w7_hi
cextern w1_plus_w5
cextern w5_min_w1
cextern w5_plus_w7
cextern w7_min_w5

%include "libavcodec/x86/simple_idct10_template.asm"

%if HAVE_AVX2_EXTERNAL
align 32
pw_16384_0:   times 8 dw 16384, 0    ; could also be used as pd_16384
pd_round_row12: times 8 dd 1<<(16-1)

w4_plus_w2_12:  times 8 dw w4_12,  w2_12
w4_minus_w2_12: times 8 dw w4_12, -w2_12
w4_plus_w6_12:  times 8 dw w4_12,  w6_12
w4_minus_w6_12: times 8 dw w4_12, -w6_12

w1_plus_w5_12:  times 8 dw w1_12,  w5_12
w3_minus_w1_12: times 8 dw w3_12, -w1_12
w5_plus_w7_12:  times 8 dw w5_12,  w7_12
w7_plus_w3_12:  times 8 dw w7_12,  w3_12

pd_col_round_12: times 8 dd (2*w4_12)

pw_4091:    times 8 dw 4091
%endif
pw_88:      times 8 dw 0x2008

SECTION .text

define_constants _hi

%macro idct_fn 0
cglobal prores_idct_put_10, 4, 4, 14, pixels, lsize, block, qmat
    IDCT_FN    pw_1, 15, pw_88, 18, "put", pw_4, pw_1019, r3
    RET
%endmacro

INIT_XMM sse2
idct_fn
%if HAVE_AVX_EXTERNAL
INIT_XMM avx
idct_fn
%endif

%if HAVE_AVX2_EXTERNAL
%macro AB_TERMS_12_AVX2 2
    mova        m9, [%1]
    pmaddwd     m4, m0, [w4_plus_w2_12]  ; a0 = w4*r0 + (w2-65536)*r2
    pmaddwd     m7, m0, [w4_minus_w2_12] ; a3 = w4*r0 - (w2-65536)*r2
    pmaddwd     m5, m0, [w4_plus_w6_12]  ; a1 = w4*r0 + w6*r2
    pmaddwd     m6, m0, [w4_minus_w6_12] ; a2 = w4*r0 - w6*r2
    pblendw     m0, m13, m0, 10101010b   ; r0 words zeroed, equals r2 << 16 as dword
    pmaddwd     m8, m2, [w4_plus_w2_12]
    paddd       m4, m9
    paddd       m7, m9
    paddd       m5, m9
    paddd       m6, m9
    pmaddwd     m9, m2, [w4_minus_w2_12]
    paddd       m4, m0
    psubd       m7, m0
    pmaddwd     m0, m2, [w4_plus_w6_12]
    psubd       m5, m8                   ; a1 -= w4*r4 + (w2-65536)*r6
    pmaddwd     m8, m2, [w4_minus_w6_12]
    psubd       m6, m9                   ; a2 -= w4*r4 - (w2-65536)*r6
    pmaddwd     m9, m1, [w1_plus_w5_12]  ; b0 = (w1-65536)*r1 + w5*r5
    pblendw     m2, m13, m2, 10101010b   ; r4 words zeroed, equals r6 << 16 as dword
    paddd       m4, m0                   ; a0 += w4*r4 + w6_r6
    pmaddwd     m0, m1, [w3_minus_w1_12] ; b1 = (w3-65536)*r1 - (w1-65536)*r5
    psubd       m5, m2                   ; a1 -= 65536*r6
    paddd       m7, m8                   ; a3 += w4*r4 - w6*r6
    pmaddwd     m8, m1, [w5_plus_w7_12]  ; b2 = w5*r1 + w7*r5
    paddd       m6, m2                   ; a2 += 65536*r6
    pmaddwd     m2, m1, [w7_plus_w3_12]  ; b3 = w7*r1 + (w3-65536)*r5
    pslld      m12, m1, 16               ; 65536*r1 as dword
    pblendw     m1, m13, m1, 10101010b   ; 65536*r5 as dword
    paddd       m9, m12
    paddd       m0, m12
    pmaddwd    m12, m3, [w3_minus_w1_12]
    psubd       m0, m1
    paddd       m2, m1
    pmaddwd     m1, m3, [w1_plus_w5_12]
    paddd       m8, m12                  ; b2 += -(w1-65536)*r3 + (w3-65536)*r7
    pmaddwd    m12, m3, [w7_plus_w3_12]
    psubd       m2, m1                   ; b3 -= w5*r3 + (w1-65536)*r7
    pmaddwd     m1, m3, [w5_plus_w7_12]
    paddd       m9, m12                  ; b0 += (w3-65536)*r3 + w7*r7
    pslld      m12, m3, 16               ; 65536*r7 as dword
    pblendw     m3, m13, m3, 10101010b   ; 65536*r3 as dword
    psubd       m2, m12                  ; final b3
    paddd       m9, m3                   ; final b0
    psubd       m0, m1                   ; b1 -= w7*r3 + w5*r7, final b1
    paddd       m8, m12
    psubd       m8, m3                   ; final b2
%endmacro

%macro COMBINE_PACK_ROW_REG_12 7
    %7          %1, %3, %4
    %7          %2, %5, %6
    psrad       %1, 16
    pblendw     %2, %1, 01010101b
%endmacro

%macro COMBINE_PACK_CLIP_PUT_12 5
    paddd        m1, %1, %2
    psubd        m10, %1, %2
    psrad        m1, %3
    psrad        m10, %3
    vextracti128 xm3, m1, 0
    vextracti128 xm11, m1, 1
    packssdw     xm3, xm11
    pmaxsw       xm3, [pw_4]
    pminsw       xm3, [pw_4091]
    imul         r4, lsizeq, %4
    mova         [pixelsq+r4], xm3
    vextracti128 xm3, m10, 0
    vextracti128 xm11, m10, 1
    packssdw     xm3, xm11
    pmaxsw       xm3, [pw_4]
    pminsw       xm3, [pw_4091]
    imul         r4, lsizeq, %5
    mova         [pixelsq+r4], xm3
%endmacro

INIT_YMM avx2
cglobal prores_idct_put_12, 4, 5, 14, pixels, lsize, block, qmat
    mova         m0, [blockq + 0*32]
    pmullw       m0, [qmatq  + 0*32]
    mova         m1, [blockq + 1*32]
    pmullw       m1, [qmatq  + 1*32]
    mova         m2, [blockq + 2*32]
    pmullw       m2, [qmatq  + 2*32]
    mova         m3, [blockq + 3*32]
    pmullw       m3, [qmatq  + 3*32]

    vpermq       m0, m0, q3120
    vpermq       m1, m1, q3120
    vpermq       m2, m2, q3120
    vpermq       m3, m3, q3120

    punpcklwd    m4, m0, m1    ; rows (0,2) interleaved
    punpcklwd    m5, m2, m3    ; rows 4,6 interleaved
    punpckhwd    m0, m2        ; rows 1,5 interleaved
    punpckhwd    m3, m1        ; rows 7,3 interleaved
    SWAP          0, 1
    SWAP          4, 0
    SWAP          5, 2

    pxor       xm13, xm13
    pblendw      m7, m13, m0, 10101010b ; even-numbered words contain DC coeffs
    por          m5, m2, m3
    por          m6, m1, m7
    por          m5, m6
    pcmpeqd     m10, m13, m5
    pmulhrsw    m11, m0, [pw_16384_0]

    AB_TERMS_12_AVX2 pd_round_row12, 1

    COMBINE_PACK_ROW_REG_12  m1, m3, m4, m9, m5, m0, paddd
    COMBINE_PACK_ROW_REG_12 m12, m1, m6, m8, m7, m2, paddd
    COMBINE_PACK_ROW_REG_12  m7, m2, m7, m2, m6, m8, psubd
    COMBINE_PACK_ROW_REG_12  m7, m0, m5, m0, m4, m9, psubd
    SWAP                      0,3

    pslldq       m5, m11, 2
    por          m5, m11
    pand         m5, m10
    pandn        m0, m10, m0
    pandn        m1, m10, m1
    por          m0, m5
    por          m1, m5
    pandn        m2, m10, m2
    pandn        m3, m10, m3
    por          m2, m5
    por          m3, m5
    SBUTTERFLY   dq, 0, 1, 4
    SBUTTERFLY   dq, 2, 3, 4
    vperm2i128   m4, m0, m2, 0x31
    vperm2i128   m5, m1, m3, 0x31
    vinserti128  m0, m0, xm2, 1
    vinserti128  m1, m1, xm3, 1
    punpcklwd    m6, m0, m1        ; 0,2 interleaved
    punpcklwd    m2, m4, m5        ; 4,6 interleaved
    punpckhwd    m3, m5, m1        ; 7,3 interleaved
    punpckhwd    m1, m0, m4        ; 1,5 interleaved
    SWAP          0, 6

    paddw        m0, [pd_8192]     ; bias 0 entries by 8192

    AB_TERMS_12_AVX2 pd_col_round_12, 0

    COMBINE_PACK_CLIP_PUT_12 m4, m9, 17, 0, 7
    COMBINE_PACK_CLIP_PUT_12 m5, m0, 17, 1, 6
    COMBINE_PACK_CLIP_PUT_12 m6, m8, 17, 2, 5
    COMBINE_PACK_CLIP_PUT_12 m7, m2, 17, 3, 4
    RET
%endif

%endif
