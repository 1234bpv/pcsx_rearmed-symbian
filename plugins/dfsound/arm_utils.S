/*
 * (C) Gražvydas "notaz" Ignotas, 2011
 *
 * This work is licensed under the terms of any of these licenses
 * (at your option):
 *  - GNU GPL, version 2 or later.
 *  - GNU LGPL, version 2.1 or later.
 * See the COPYING file in the top-level directory.
 */

#include "arm_features.h"

#ifdef TEXRELS_FORBIDDEN
.data
.align 2
ptr_ChanBuf:   .word ESYM(ChanBuf)
#endif

.text
.align 2

.macro load_varadr reg var
#if defined(HAVE_ARMV7) && defined(TEXRELS_FORBIDDEN)
	movw	\reg, #:lower16:(ptr_\var-(1678f+8))
	movt	\reg, #:upper16:(ptr_\var-(1678f+8))
1678:
	ldr	\reg, [pc, \reg]
#elif defined(HAVE_ARMV7) && !defined(__PIC__)
	movw	\reg, #:lower16:ESYM(\var)
	movt	\reg, #:upper16:ESYM(\var)
#else
	ldr	\reg, =ESYM(\var)
#endif
.endm

#ifdef __ARM_NEON__

FUNCTION(mix_chan): @ (int *SSumLR, int count, int lv, int rv)
    vmov.32     d14[0], r2
    vmov.32     d14[1], r3             @ multipliers
    mov         r2, r0
    load_varadr r0, ChanBuf
0:
    vldmia      r0!, {d0-d1}
    vldmia      r2, {d2-d5}
    vmul.s32    d10, d14, d0[0]
    vmul.s32    d11, d14, d0[1]
    vmul.s32    d12, d14, d1[0]
    vmul.s32    d13, d14, d1[1]
    vsra.s32    q1, q5, #14
    vsra.s32    q2, q6, #14
    subs        r1, #4
    blt         mc_finish
    vstmia      r2!, {d2-d5}
    bgt         0b
    nop
    bxeq        lr

mc_finish:
    vstmia      r2!, {d2}
    cmp         r1, #-2
    vstmiage    r2!, {d3}
    cmp         r1, #-1
    vstmiage    r2!, {d4}
    bx          lr


FUNCTION(mix_chan_rvb): @ (int *SSumLR, int count, int lv, int rv, int *rvb)
    vmov.32     d14[0], r2
    vmov.32     d14[1], r3             @ multipliers
    mov         r2, r0
    load_varadr r0, ChanBuf
    ldr         r3, [sp]               @ rvb
0:
    vldmia      r0!, {d0-d1}
    vldmia      r2, {d2-d5}
    vldmia      r3, {d6-d9}
    vmul.s32    d10, d14, d0[0]
    vmul.s32    d11, d14, d0[1]
    vmul.s32    d12, d14, d1[0]
    vmul.s32    d13, d14, d1[1]
    vsra.s32    q1, q5, #14
    vsra.s32    q2, q6, #14
    vsra.s32    q3, q5, #14
    vsra.s32    q4, q6, #14
    subs        r1, #4
    blt         mcr_finish
    vstmia      r2!, {d2-d5}
    vstmia      r3!, {d6-d9}
    bgt         0b
    nop
    bxeq        lr

mcr_finish:
    vstmia      r2!, {d2}
    vstmia      r3!, {d6}
    cmp         r1, #-2
    vstmiage    r2!, {d3}
    vstmiage    r3!, {d7}
    cmp         r1, #-1
    vstmiage    r2!, {d4}
    vstmiage    r3!, {d8}
    bx          lr

#elif defined(HAVE_ARMV5)

FUNCTION(mix_chan): @ (int *SSumLR, int count, int lv, int rv)
    stmfd       sp!, {r4-r8,lr}
    orr         r3, r2, r3, lsl #16
    lsl         r3, #1                 @ packed multipliers << 1
    mov         r2, r0
    load_varadr r0, ChanBuf
0:
    ldmia       r0!, {r4,r5}
    ldmia       r2, {r6-r8,lr}
    lsl         r4, #1                 @ adjust for mul
    lsl         r5, #1
    smlawb      r6, r4, r3, r6
    smlawt      r7, r4, r3, r7
    smlawb      r8, r5, r3, r8
    smlawt      lr, r5, r3, lr
    subs        r1, #2
    blt         mc_finish
    stmia       r2!, {r6-r8,lr}
    bgt         0b
    ldmeqfd     sp!, {r4-r8,pc}

mc_finish:
    stmia       r2!, {r6,r7}
    ldmfd       sp!, {r4-r8,pc}


FUNCTION(mix_chan_rvb): @ (int *SSumLR, int count, int lv, int rv, int *rvb)
    stmfd       sp!, {r4-r8,lr}
    orr         lr, r2, r3, lsl #16
    lsl         lr, #1
    mov         r2, r0
    load_varadr r0, ChanBuf
    ldr         r3, [sp, #6*4]         @ rvb
0:
    ldr         r4, [r0], #4
    ldmia       r2, {r6,r7}
    ldmia       r3, {r8,r12}
    lsl         r4, #1
    smlawb      r6, r4, lr, r6         @ supposedly takes single cycle?
    smlawt      r7, r4, lr, r7
    smlawb      r8, r4, lr, r8
    smlawt      r12,r4, lr, r12
    subs        r1, #1
    stmia       r2!, {r6,r7}
    stmia       r3!, {r8,r12}
    bgt         0b
    ldmfd       sp!, {r4-r8,pc}

#endif

#ifdef HAVE_ARMV6

@ Mix the CD sound and keep a copy of it in the capture buffer, two samples at a time.
FUNCTION(mix_cd): @ (int *SSumLR, const int *src, short *cd_copy, int count, int l_gains, int r_gains)
    ldr         r12,[sp]
    stmfd       sp!, {r4-r11,lr}
    ldr         lr, [sp, #9*4+4]
0:
    ldmia       r1!, {r4,r5}
    ldmia       r0, {r6-r9}
    smuad       r10,r4, r12
    smuad       r11,r4, lr
    ssat        r10,#16,r10,asr #15
    ssat        r11,#16,r11,asr #15
    add         r6, r10
    add         r7, r11
    smuad       r10,r5, r12
    smuad       r11,r5, lr
    ssat        r10,#16,r10,asr #15
    ssat        r11,#16,r11,asr #15
    add         r8, r10
    add         r9, r11
    pkhbt       r10,r4, r5, lsl #16
    pkhtb       r11,r5, r4, asr #16
    str         r11,[r2, #0x400]
    str         r10,[r2], #4
    subs        r3, #2
    stmia       r0!, {r6-r9}
    bgt         0b
    ldmfd       sp!, {r4-r11,pc}


@ Decode the 28 samples of an ADPCM block, the last two of the block before are in place.
@ filter: the coefficients << 10, so that SMLAW multiplies, drops the 6 fraction bits and adds.
FUNCTION(decode_adpcm): @ (short *dest, const unsigned char *src, const int *filter, int shift)
    stmfd       sp!, {r4-r11,lr}
    ldmia       r2, {r4,r5}
    ldrsh       r2, [r0, #27*2]        @ s_1
    ldrsh       r12,[r0, #26*2]        @ s_2
    mov         r6, #0xf0000000
    mov         lr, #7
0:
    ldrh        r11,[r1], #2
    subs        lr, #1
    and         r7, r6, r11,lsl #28
    and         r8, r6, r11,lsl #24
    mov         r7, r7, asr r3
    mov         r8, r8, asr r3
    smlawb      r7, r5, r12,r7
    smlawb      r8, r5, r2, r8
    and         r9, r6, r11,lsl #20
    smlawb      r7, r4, r2, r7
    and         r10,r6, r11,lsl #16
    mov         r9, r9, asr r3
    mov         r10,r10,asr r3
    ssat        r7, #16,r7
    smlawb      r8, r4, r7, r8
    smlawb      r9, r5, r7, r9
    ssat        r8, #16,r8
    smlawb      r10,r5, r8, r10
    smlawb      r9, r4, r8, r9
    pkhbt       r7, r7, r8, lsl #16
    ssat        r12,#16,r9
    smlawb      r10,r4, r12,r10
    ssat        r2, #16,r10
    pkhbt       r11,r12,r2, lsl #16
    stmia       r0!, {r7,r11}
    bne         0b
    ldmfd       sp!, {r4-r11,pc}


@ Apply the main volume (15 bits and a sign, 14 of them fraction), take the mix away.
FUNCTION(finish_samples): @ (short *dst, int *SSumLR, int count, int lv, int rv)
    ldr         r12,[sp]
    stmfd       sp!, {r4-r10,lr}
    pkhbt       r3, r3, r12,lsl #16
    mov         r4, #0
    mov         r5, #0
    mov         r10,#0
    mov         r12,#0
    subs        r2, #2
    blt         1f
0:
    ldmia       r1, {r6-r9}
    subs        r2, #2
    lsl         r6, #2
    lsl         r7, #2
    lsl         r8, #2
    lsl         r9, #2
    smulwb      r6, r6, r3
    smulwt      r7, r7, r3
    smulwb      r8, r8, r3
    smulwt      r9, r9, r3
    stmia       r1!, {r4,r5,r10,r12}
    ssat        r6, #16,r6
    ssat        r7, #16,r7
    ssat        r8, #16,r8
    ssat        r9, #16,r9
    pkhbt       r6, r6, r7, lsl #16
    pkhbt       r8, r8, r9, lsl #16
    stmia       r0!, {r6,r8}
    bge         0b
1:
    tst         r2, #1
    ldmeqfd     sp!, {r4-r10,pc}
    ldmia       r1, {r6,r7}
    stmia       r1, {r4,r5}
    lsl         r6, #2
    lsl         r7, #2
    smulwb      r6, r6, r3
    smulwt      r7, r7, r3
    ssat        r6, #16,r6
    ssat        r7, #16,r7
    pkhbt       r6, r6, r7, lsl #16
    str         r6, [r0]
    ldmfd       sp!, {r4-r10,pc}


@ samples[i] = samples[i] * vol >> 15; the samples fit in 17 bits
FUNCTION(scale_samples): @ (int *samples, int count, int vol)
    subs        r1, #4
    blt         1f
    stmfd       sp!, {r4,r5}
0:
    ldmia       r0, {r3-r5,r12}
    subs        r1, #4
    lsl         r3, #1
    lsl         r4, #1
    lsl         r5, #1
    lsl         r12,#1
    smulwb      r3, r3, r2
    smulwb      r4, r4, r2
    smulwb      r5, r5, r2
    smulwb      r12,r12,r2
    stmia       r0!, {r3-r5,r12}
    bge         0b
    ldmfd       sp!, {r4,r5}
1:
    adds        r1, #4
    bxle        lr
2:
    ldr         r3, [r0]
    subs        r1, #1
    lsl         r3, #1
    smulwb      r3, r3, r2
    str         r3, [r0], #4
    bgt         2b
    bx          lr


@ Take samples at a fixed step while the position is inside the block of 28.
@ in: r3 -> position, 16.16, updated; out: r0: the end of what was written
FUNCTION(add_level): @ (int *SSumLR, int count, int l, int r)
    stmfd       sp!, {r4-r11}
    subs        r1, r1, #4
    blt         1f
0:
    ldmia       r0, {r4-r11}
    subs        r1, r1, #4
    add         r4, r4, r2
    add         r5, r5, r3
    add         r6, r6, r2
    add         r7, r7, r3
    add         r8, r8, r2
    add         r9, r9, r3
    add         r10,r10,r2
    add         r11,r11,r3
    stmia       r0!, {r4-r11}
    bge         0b
1:
    adds        r1, r1, #4
    beq         3f
2:
    ldmia       r0, {r4,r5}
    subs        r1, r1, #1
    add         r4, r4, r2
    add         r5, r5, r3
    stmia       r0!, {r4,r5}
    bgt         2b
3:
    ldmfd       sp!, {r4-r11}
    bx          lr


FUNCTION(fill_samples): @ (short *dst, int count, int value), count is above 0
    stmfd       sp!, {r4-r6,lr}
    pkhbt       r2, r2, r2, lsl #16
    tst         r0, #2
    strneh      r2, [r0], #2
    subne       r1, r1, #1
    mov         r3, r2
    mov         r4, r2
    mov         r5, r2
    subs        r1, r1, #8
0:
    stmgeia     r0!, {r2-r5}
    subges      r1, r1, #8
    bge         0b
    adds        r1, r1, #8
    ldmeqfd     sp!, {r4-r6,pc}
1:
    strh        r2, [r0], #2
    subs        r1, r1, #1
    bgt         1b
    ldmfd       sp!, {r4-r6,pc}


FUNCTION(pack_samples): @ (short *dst, const int *src, int count)
    stmfd       sp!, {r4-r8,lr}
    tst         r0, #2
    ldrne       r3, [r1], #4
    subne       r2, r2, #1
    strneh      r3, [r0], #2
    subs        r2, r2, #8
    blt         1f
0:
    ldmia       r1!, {r3-r8,r12,lr}
    subs        r2, r2, #8
    pkhbt       r3, r3, r4, lsl #16
    pkhbt       r4, r5, r6, lsl #16
    pkhbt       r5, r7, r8, lsl #16
    pkhbt       r6, r12,lr, lsl #16
    stmia       r0!, {r3-r6}
    bge         0b
1:
    adds        r2, r2, #8
    ldmeqfd     sp!, {r4-r8,pc}
2:
    ldr         r3, [r1], #4
    subs        r2, r2, #1
    strh        r3, [r0], #2
    bgt         2b
    ldmfd       sp!, {r4-r8,pc}


FUNCTION(hold_samples): @ (int *dst, int *end, const short *block, int *pos, int sinc)
    ldr         r12,[sp]
    stmfd       sp!, {r4-r9,lr}
    ldr         r4, [r3]
    mov         r5, #28<<16
    add         lr, r12,r12,lsl #1
    rsb         lr, lr, r5             @ below it four samples are left
    sub         r1, #3*4
    b           1f
0:
    mov         r6, r4, asr #16
    add         r4, r12
    mov         r7, r4, asr #16
    add         r4, r12
    mov         r8, r4, asr #16
    add         r4, r12
    mov         r9, r4, asr #16
    add         r4, r12
    add         r6, r2, r6, lsl #1
    add         r7, r2, r7, lsl #1
    add         r8, r2, r8, lsl #1
    add         r9, r2, r9, lsl #1
    ldrsh       r6, [r6]
    ldrsh       r7, [r7]
    ldrsh       r8, [r8]
    ldrsh       r9, [r9]
    stmia       r0!, {r6-r9}
1:
    cmp         r4, lr
    cmplt       r0, r1
    blt         0b
    add         r1, #3*4
    b           3f
2:
    mov         r6, r4, asr #16
    add         r6, r2, r6, lsl #1
    ldrsh       r6, [r6]
    add         r4, r12
    str         r6, [r0], #4
3:
    cmp         r4, r5
    cmplt       r0, r1
    blt         2b
    str         r4, [r3]
    ldmfd       sp!, {r4-r9,pc}

#endif

#ifdef __ELF__
.section .note.GNU-stack,"",%progbits
#endif
@ vim:filetype=armasm
