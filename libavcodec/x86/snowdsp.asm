;*
;* ASM optimized Snow DSP functions
;* Copyright (c) 2005-2006 Robert Edele <yartrebo@earthlink.net>
;* Copyright (c) 2026 Andreas Rheinhardt <andreas.rheinhardt@outlook.com>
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

cextern snow_inner_add_yblock_c

SECTION .text

%macro CONST1 2
    pcmpeqw        m%1, m%1
    paddw          m%2, m%1, m%1
    paddw          m%2, m%1
    psllw          m%2, 13
%define PW_M1    m%1
%define PW_3_13  m%2
%endmacro

%macro CONST2 2-3
%if %0 == 2
    pcmpeqw        m%2, m%2
    pcmpeqw        m%1, m%1
    psllw          m%2, 15
    psrlw          m%1, 13
%else
    psllw          m%2, m%3, 15
    psrlw          m%1, m%3, 13
%endif
    paddw          m%1, m%2
%define PW_2_15   m%2
%define PW_7P2_15 m%1
%endmacro

INIT_XMM sse2
cglobal snow_vertical_compose97i, 7, 7, 12, b0, b1, b2, b3, b4, b5, width
%if ARCH_X86_64
    CONST1           8, 9
    CONST2          10, 11, 8
%endif
    sub         widthd, 4*mmsize/2
    js     .after_loop
.loop:
    mova            m1, [b3q]
    mova            m3, [b3q+1*mmsize]
    mova            m5, [b3q+2*mmsize]
    mova            m7, [b3q+3*mmsize]
    paddw           m1, [b5q]
    paddw           m3, [b5q+1*mmsize]
    paddw           m5, [b5q+2*mmsize]
    paddw           m7, [b5q+3*mmsize]
%if ARCH_X86_32
    CONST1           0, 2
%endif
    paddw           m1, PW_M1 ; -1
    paddw           m3, PW_M1 ; -1
    paddw           m5, PW_M1 ; -1
    add            b5q, 4*mmsize
    paddw           m7, PW_M1
    pmulhw          m1, PW_3_13
    pmulhw          m3, PW_3_13
    pmulhw          m5, PW_3_13
    pmulhw          m7, PW_3_13
    paddw           m1, [b4q]
    paddw           m3, [b4q+1*mmsize]
    paddw           m5, [b4q+2*mmsize]
    paddw           m7, [b4q+3*mmsize]
    mova         [b4q], m1
    mova [b4q+1*mmsize], m3
    mova [b4q+2*mmsize], m5
    mova [b4q+3*mmsize], m7
    mova            m0, [b3q]
    mova            m2, [b3q+1*mmsize]
    mova            m4, [b3q+2*mmsize]
    mova            m6, [b3q+3*mmsize]
    paddw           m1, [b2q]
    paddw           m3, [b2q+1*mmsize]
    paddw           m5, [b2q+2*mmsize]
    paddw           m7, [b2q+3*mmsize]
    psubw           m0, m1
    psubw           m2, m3
    add            b4q, 64
    psubw           m4, m5
    psubw           m6, m7
    mova         [b3q], m0
    mova [b3q+1*mmsize], m2
    mova [b3q+2*mmsize], m4
    mova [b3q+3*mmsize], m6
%if ARCH_X86_32
    CONST2           5, 7
%endif
    add            b3q, 4*mmsize
    paddw           m0, PW_7P2_15
    paddw           m2, PW_7P2_15
    paddw           m4, PW_7P2_15
    paddw           m6, PW_7P2_15
%if avx_enabled
    pxor            m1, PW_2_15, [b1q]
    pxor            m3, PW_2_15, [b1q+1*mmsize]
%else
    mova            m1, [b1q]
    mova            m3, [b1q+1*mmsize]
    pxor            m1, PW_2_15
    pxor            m3, PW_2_15
%endif
    pavgw           m0, m1
    pavgw           m2, m3
%if avx_enabled
    pxor            m1, PW_2_15, [b1q+2*mmsize]
    pxor            m3, PW_2_15, [b1q+3*mmsize]
%else
    mova            m1, [b1q+2*mmsize]
    mova            m3, [b1q+3*mmsize]
    pxor            m1, PW_2_15
    pxor            m3, PW_2_15
%endif
    pavgw           m4, m1
    pavgw           m6, m3
    pxor            m0, PW_2_15
    pxor            m2, PW_2_15
    pxor            m4, PW_2_15
    pxor            m6, PW_2_15
    psraw           m0, 1
    psraw           m2, 1
    psraw           m4, 1
    psraw           m6, 1
    paddw           m0, [b2q]
    paddw           m2, [b2q+1*mmsize]
    paddw           m4, [b2q+2*mmsize]
    paddw           m6, [b2q+3*mmsize]
    psraw           m0, 2
    psraw           m2, 2
    psraw           m4, 2
    psraw           m6, 2
    paddw           m0, [b2q]
    paddw           m2, [b2q+1*mmsize]
    paddw           m4, [b2q+2*mmsize]
    paddw           m6, [b2q+3*mmsize]
    mova         [b2q], m0
    mova [b2q+1*mmsize], m2
    mova [b2q+2*mmsize], m4
    mova [b2q+3*mmsize], m6
    paddw           m0, [b0q]
    paddw           m2, [b0q+1*mmsize]
    paddw           m4, [b0q+2*mmsize]
    paddw           m6, [b0q+3*mmsize]
    mova            m1, m0
    mova            m3, m2
    mova            m5, m4
    mova            m7, m6
    psraw           m0, 1
    add            b2q, 4*mmsize
    psraw           m2, 1
    psraw           m4, 1
    psraw           m6, 1
    paddw           m0, m1
    add            b0q, 4*mmsize
    paddw           m2, m3
    paddw           m4, m5
    paddw           m6, m7
    paddw           m0, [b1q]
    paddw           m2, [b1q+1*mmsize]
    paddw           m4, [b1q+2*mmsize]
    paddw           m6, [b1q+3*mmsize]
    mova         [b1q], m0
    mova [b1q+1*mmsize], m2
    mova [b1q+2*mmsize], m4
    mova [b1q+3*mmsize], m6
    add           b1q, 4*mmsize
    sub        widthd, 4*mmsize/2
    jns         .loop

.after_loop:
    add         widthd, 4*mmsize/2
    jz            .end

.loop2:
    mova            m1, [b3q]
    paddw           m1, [b5q]
%if ARCH_X86_32
    CONST1           0, 2
%endif
    paddw           m1, PW_M1
    add            b5q, mmsize
    pmulhw          m1, PW_3_13
    paddw           m1, [b4q]
    mova            m0, [b3q]
    paddw           m2, m1, [b2q]
    psubw           m0, m2
%if ARCH_X86_32
    CONST2           5, 7
    paddw           m5, m0
%else
    paddw           m5, m0, PW_7P2_15
%endif
    pxor            m2, PW_2_15, [b1q]
    pavgw           m5, m2
    pxor            m5, PW_2_15
    psraw           m5, 1
    paddw           m5, [b2q]
    psraw           m5, 2
    paddw           m5, [b2q]
    paddw           m6, m5, [b0q]
    psraw           m2, m6, 1
    paddw           m6, m2
    add            b0q, mmsize
    paddw           m6, [b1q]
    cmp         widthd, mmsize/2
    js  .partial_write

    mova         [b4q], m1
    add            b4q, mmsize
    mova         [b3q], m0
    add            b3q, mmsize
    mova         [b2q], m5
    add            b2q, mmsize
    mova         [b1q], m6
    add            b1q, mmsize
    sub         widthd, mmsize/2
    jnz         .loop2
.end:
    RET

.partial_write:
    xor            b0d, b0d
    test        widthd, 4
    jz    .after_qword
    movq         [b4q], m1
    movq         [b3q], m0
    movq         [b2q], m5
    movq         [b1q], m6
    punpckhqdq      m1, m1
    punpckhqdq      m0, m0
    punpckhqdq      m5, m5
    punpckhqdq      m6, m6
    mov            b0d, 8

.after_qword:
    test        widthd, 2
    jz    .after_dword
    movd     [b4q+b0q], m1
    movd     [b3q+b0q], m0
    movd     [b2q+b0q], m5
    movd     [b1q+b0q], m6
    psrldq          m1, 4
    psrldq          m0, 4
    psrldq          m5, 4
    psrldq          m6, 4
    add            b0d, 4

.after_dword:
    test        widthd, 1
    jz     .after_word
    movd           b5d, m1
    movd        widthd, m0
    mov      [b4q+b0q], b5w
    movd           b5d, m5
    mov      [b3q+b0q], widthw
    movd        widthd, m6
    mov      [b2q+b0q], b5w
    mov      [b1q+b0q], widthw

.after_word:
    RET

%assign FRAC_BITS     4
%assign LOG2_OBMC_MAX 6

%macro ADD_YBLOCK_PROLOGUE 1
%assign stack_offset 0
%if ARCH_X86_32
    PROLOGUE 1, 7, 7+(%1>>4), obmc, offset, dst8, lines, b_h, src_x, dst
    ; copy all four block pointers to the stack to be able to load
    ; them via esp
    mov             r2, r2m
    mov           b_hd, b_hm
    mov         src_xd, src_xm
    movups          m1, [r2]
    mov         linesq, r7m
    shl         src_xd, 1              ; convert src_x from IDWTELEM to bytes
    mov          dst8q, r9m
    mov         src_xm, src_xd
    ; Just reuse the space for the arguments to store the block pointers.
%if HAVE_ALIGNED_STACK
    movaps         r0m, m1
%else
    movups         r0m, m1
%endif
    %define src_strideq r6m
%else ; X64
    PROLOGUE 1, 12, 7+(%1>>4), obmc, offset, dst8, lines, b_h, src_x, src_stride, dst, block0, block1, block2, block3
    mov        block0q, [r2q]
    mov        block1q, [r2q +   gprsize]
    mov        block2q, [r2q + 2*gprsize]
    mov        block3q, [r2q + 3*gprsize]
    movifnidn     b_hd, b_hm
    movifnidn   src_xd, src_xm
    shl         src_xd, 1              ; convert src_x from IDWTELEM to bytes and zero-extend it
    movsxd src_strideq, src_stridem
    mov         linesq, r7mp
    mov          dst8q, r9mp
%endif
    xor        offsetd, offsetd
    psllw           m0, FRAC_BITS - 1  ; pw_m8
%endmacro

%macro LOAD_BLOCKPOINTER_FOR_X86_32 2
%if ARCH_X86_32
    ; we put block #i into the spot of register r#i
    mov             r5, r %+ %1 %+ m
    mov             r6, r %+ %2 %+ m
    %xdefine block%1q r5
    %xdefine block%2q r6
%endif
%endmacro

INIT_XMM ssse3
; void ff_snow_inner_add_yblock_ssse3(const uint8_t *obmc, const int obmc_stride,
;                                     uint8_t **block, int b_w, int b_h, int src_x,
;                                     int src_stride, IDWTELEM *const *lines,
;                                     int add, uint8_t *dst8);
; Don't use cglobal to load args, as we may want to perform
; a tail call to ff_snow_inner_add_yblock.
cglobal snow_inner_add_yblock
    pcmpeqw         m0, m0
%if ARCH_X86_32
    mov            r0d, r3m     ; block width
    cmp            r0d, 16
    je            .w16
    cmp            r0d, 8
    jne snow_inner_add_yblock_c
    cmp           r1mp, 16
    jne snow_inner_add_yblock_c
%else
    ; all arguments used to check for support are already in registers
    cmp            r3d, 16
    je            .w16
    cmp            r3d, 8
    jne snow_inner_add_yblock_c
    cmp            r1d, 16
    jne snow_inner_add_yblock_c
%endif
    ADD_YBLOCK_PROLOGUE 8
    .loop8:
        LOAD_BLOCKPOINTER_FOR_X86_32 1, 3
        movq            m3, [block3q+offsetq]
        movq            m4, [block1q+offsetq]
        mova            m1, [obmcq]
        mova            m2, [obmcq+16*8]
%if ARCH_X86_64
        mov           dstq, [linesq]
%endif
        LOAD_BLOCKPOINTER_FOR_X86_32 0, 2
        movq            m5, [block2q+offsetq]
        movq            m6, [block0q+offsetq]
        punpcklbw       m3, m4
%if ARCH_X86_32
        mov           dstq, [linesq]
        add           dstq, src_xm
%endif
        SBUTTERFLY      bw, 1, 2, 4
%if ARCH_X86_64
        movu            m4, [dstq+src_xq]
%else
        movu            m4, [dstq]
%endif
        pmaddubsw       m3, m1
        add          obmcq, 16
        punpcklbw       m5, m6
        pmaddubsw       m5, m2
        add         linesq, gprsize
        paddw           m3, m5
        psubw           m4, m0         ; + 1<<(FRAC_BITS-1)
        psrlw           m3, LOG2_OBMC_MAX - FRAC_BITS
        paddw           m3, m4
        psraw           m3, FRAC_BITS
        packuswb        m3, m3
        movq [dst8q+offsetq], m3
        add        offsetq, src_strideq
        dec           b_hd
        jnz         .loop8
    RET
    .w16:
    ADD_YBLOCK_PROLOGUE 16
    .loop16:
        LOAD_BLOCKPOINTER_FOR_X86_32 2, 3
        mova            m3, [block3q+offsetq]
        mova            m4, [block2q+offsetq]
        mova            m1, [obmcq]
        mova            m2, [obmcq+16]
        LOAD_BLOCKPOINTER_FOR_X86_32 0, 1
        SBUTTERFLY      bw, 3, 4, 7
        mova            m5, [block1q+offsetq]
        mova            m6, [block0q+offsetq]
        SBUTTERFLY      bw, 1, 2, 7
        mov           dstq, [linesq]
        pmaddubsw       m3, m1
        mova            m1, [obmcq+32*16]
        pmaddubsw       m4, m2
        mova            m2, [obmcq+32*16+16]
%if ARCH_X86_32
        add           dstq, src_xm
%endif
        SBUTTERFLY      bw, 5, 6, 7
        SBUTTERFLY      bw, 1, 2, 7
        pmaddubsw       m5, m1
        add         linesq, gprsize
        pmaddubsw       m6, m2
        paddw           m3, m5
        paddw           m4, m6
        psrlw           m3, LOG2_OBMC_MAX - FRAC_BITS
        psrlw           m4, LOG2_OBMC_MAX - FRAC_BITS
        add          obmcq, 32
%if ARCH_X86_32
        paddw           m3, [dstq]
        paddw           m4, [dstq+16]
%else
        paddw           m3, [dstq+src_xq]
        paddw           m4, [dstq+src_xq+16]
%endif
        psubw           m3, m0         ; + 1<<(FRAC_BITS-1)
        psubw           m4, m0         ; + 1<<(FRAC_BITS-1)
        psraw           m3, FRAC_BITS
        psraw           m4, FRAC_BITS
        packuswb        m3, m4
        movu [dst8q+offsetq], m3
        add        offsetq, src_strideq
        dec           b_hd
        jnz        .loop16
    RET
