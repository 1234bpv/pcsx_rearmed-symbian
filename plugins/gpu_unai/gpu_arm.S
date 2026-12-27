/*
 * (C) Gražvydas "notaz" Ignotas, 2011,2024
 *
 * This work is licensed under the terms of  GNU GPL, version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "arm_features.h"

.syntax unified
.text
.align 2

.macro pld_ reg offs=#0
#ifdef HAVE_ARMV6
    pld      [\reg, \offs]
#endif
.endm

#ifdef HAVE_ARMV6

@ mode 0: sprite, legacy scaled RGB5 multipliers
@ modes 1/2: polygon, independent unsigned RGB8 multipliers in halfwords
@ mode 2 adds the signed dither row saved by the entry push at [sp, #8]
@ retain flags from tst \rp, \rp for the mask bit and semitransparency
.macro modulate mode rp mbr mg t0 t1 t2
    and     \t0, \rp, #0x001f
    and     \t1, \rp, #0x03e0
    and     \t2, \rp, #0x7c00
    smulbb  \t0, \t0, \mbr
    smulbt  \t1, \t1, \mg
    smulbt  \t2, \t2, \mbr
.if \mode == 2
    and     \rp, r0, #6          @ x modulo 4, in bytes
    add     \rp, sp, \rp, lsr #1
    ldrsb   \rp, [\rp, #8]       @ signed dither * 16, little endian
    add     \t0, \t0, \rp
    add     \t1, \t1, \rp, lsl #5
    add     \t2, \t2, \rp, lsl #10
.endif
.if \mode
    usat    \rp, #5, \t0, asr #7
    usat    \t1, #5, \t1, asr #12
    usat    \t2, #5, \t2, asr #17
.else
    usat    \rp, #5, \t0, asr #14
    usat    \t1, #5, \t1, asr #19
    usat    \t2, #5, \t2, asr #24
.endif
    orrmi   \rp, \rp, #0x8000
    orr     \rp, \rp, \t1, lsl #5
    orr     \rp, \rp, \t2, lsl #10
.endm

@ http://www.slack.net/~ant/info/rgb_mixing.html
@ p0 = (p0 + p1) / 2; p1 |= 0x8000
@ msb of input p0 is assumed to be set
.macro semitrans0 p0 p1 t
    eor     \t,  \p0, \p1
    and     \t,  \t,  #0x0420
    sub     \p0, \p0, \t
    orr     \p1, \p1, #0x8000
    uhadd16 \p0, \p0, \p1
.endm

.macro semitrans0p p0 p1 m421 t
    eor     \t,  \p0, \p1
    and     \t,  \t,  \m421
    add     \p0, \p0, \p1
    uhsub16 \p0, \p0, \t           @ sub because of borrow into hi16
.endm

@ p0 - {p1|r,g,b}   // p1* - premasked rgb
.macro semitrans2p p0 p1r p1g p1b m1f t0 t1
    and     \t0, \p0, \m1f
    and     \t1, \p0, \m1f, lsl #5
    and     \p0, \p0, \m1f, lsl #10
    uqsub16 \t0, \t0, \p1r
    uqsub16 \t1, \t1, \p1g
    uqsub16 \p0, \p0, \p1b
    orr     \t0, \t0, \t1
    orr     \p0, \p0, \t0
.endm

#else

@ msb of input p0 is assumed to be set
.macro semitrans0 p0 p1 t
    eor     \t,  \p0, \p1
    and     \t,  \t,  #0x0420
    orr     \p1, \p1, #0x8000
    sub     \p0, \p0, \t
    add     \p0, \p0, \p1
    orr     \p0, \p0, #0x10000
    mov     \p0, \p0, lsr #1
.endm

.macro semitrans0p p0 p1 m421 t
    eor     \t,  \p0, \p1
    and     \t,  \t,  \m421
    add     \p0, \p0, \p1
    sub     \p0, \p0, \t
    mov     \p0, \p0, lsr #1
.endm

#endif // HAVE_ARMV6

.macro semitrans13p p0 p1 m421 t0
    add     \t0, \p0, \p1
    eor     \p0, \p0, \p1
    and     \p0, \p0, \m421          @ low_bits
    sub     \p0, \t0, \p0
    and     \p0, \p0, \m421, lsl #5  @ carries
    sub     \t0, \t0, \p0            @ modulo
    sub     \p0, \p0, \p0, lsr #5    @ clamp
    orr     \p0, \t0, \p0
.endm

@ one pixel without a mask register; msb of input p0 is assumed to be set
.macro semitrans1 p0 p1 t
    bic     \p0, \p0, #0x8000
    bic     \p1, \p1, #0x8000
    add     \t,  \p0, \p1
    eor     \p0, \p0, \p1
    mov     \p1, #0x0420
    orr     \p1, \p1, #0x0001
    and     \p0, \p0, \p1           @ low_bits
    sub     \p0, \t,  \p0
    and     \p0, \p0, \p1, lsl #5   @ carries
    sub     \t,  \t,  \p0           @ modulo
    sub     \p0, \p0, \p0, lsr #5    @ clamp
    orr     \p0, \t,  \p0
    orr     \p0, \p0, #0x8000
.endm

@ p0 = p1 - p0, one pixel; msb of input p0 is assumed to be set
.macro semitrans2 p0 p1 t
    orr     \p1, \p1, #0x8000
    sub     \t,  \p1, \p0
    eor     \p0, \p0, \p1
    mov     \p1, #0x8400
    orr     \p1, \p1, #0x0020
    add     \t,  \t,  \p1
    and     \p0, \p0, \p1           @ low_bits
    sub     \p0, \t,  \p0
    and     \p0, \p0, \p1           @ no borrow
    sub     \t,  \t,  \p0           @ modulo
    sub     \p0, \p0, \p0, lsr #5    @ clamp
    and     \p0, \t,  \p0
    orr     \p0, \p0, #0x8000
.endm

.macro semitrans_ mode p0 p1 t
.if \mode == 0
    semitrans0 \p0, \p1, \t
.elseif \mode == 2
    semitrans2 \p0, \p1, \t
.else
.if \mode == 3
    mov     \p0, \p0, lsr #2
    bic     \p0, \p0, #0x6300
    bic     \p0, \p0, #0x0018
.endif
    semitrans1 \p0, \p1, \t
.endif
.endm


@ in: r0=dst, r2=pal, r12=0x1e
@ trashes r6-r8,lr,flags
.macro do_4x_4bpp rs ibase obase
.if \ibase - 1 < 0
    and     r6, r12, \rs, lsl #1
.else
    and     r6, r12, \rs, lsr #\ibase-1
.endif
    and     r7, r12, \rs, lsr #\ibase+3
    and     r8, r12, \rs, lsr #\ibase+7
    and     lr, r12, \rs, lsr #\ibase+11
    ldrh    r6, [r2, r6]
    ldrh    r7, [r2, r7]
    ldrh    r8, [r2, r8]
    ldrh    lr, [r2, lr]
    tst     r6, r6
    strhne  r6, [r0, #\obase+0]
    tst     r7, r7
    strhne  r7, [r0, #\obase+2]
    tst     r8, r8
    strhne  r8, [r0, #\obase+4]
    tst     lr, lr
    strhne  lr, [r0, #\obase+6]
.endm

@ in: r0=dst, r2=pal, r12=0x1fe
@ loads/stores \rs,r6-r8
.macro do_4x_8bpp rs obase
    and      r6, r12, \rs, lsl #1
    and      r7, r12, \rs, lsr #7
    and      r8, r12, \rs, lsr #15
    and      \rs,r12, \rs, lsr #23
    ldrh     r6, [r2, r6]
    ldrh     r7, [r2, r7]
    ldrh     r8, [r2, r8]
    ldrh     \rs,[r2, \rs]
    tst      r6, r6
    strhne   r6, [r0, #\obase+0]
    tst      r7, r7
    strhne   r7, [r0, #\obase+2]
    tst      r8, r8
    strhne   r8, [r0, #\obase+4]
    tst      \rs,\rs
    strhne   \rs,[r0, #\obase+6]
.endm


@ everything is aligned by at least 16,
@ gpu_unai doesn't do wrapping so it's missing here too
FUNCTION(gpu_fill_asm): @ (void *d, u32 rgbx2, u32 w, u32 h)
    .cfi_startproc
    push    {r4,r5,r10,r11}
    mov     r10,r1
    mov     r11,r1
    mov     r12,r1
    add     r4, r0, #2048
    mov     r5, r2
0:
    subs    r2, r2, #8
    stmia   r0!, {r1,r10,r11,r12}
    bgt     0b

    subs    r3, r3, #1
    mov     r0, r4
    add     r4, r4, #2048
    mov     r2, r5
    bgt     0b

    pop     {r4,r5,r10,r11}
    bx      lr
    .cfi_endproc


@ (void *d, u16 c, u32 cnt, const struct gpu_unai_inner_t *inn)
@ see also poly_untex_st_m
.macro tile_driver_st_m name semit
FUNCTION(\name):
    .cfi_startproc
    stmfd   sp!, {r4-r9,lr}
    .cfi_def_cfa_offset 4*7
    .cfi_rel_offset lr, 4*6
    ldr     r7, [r3, #0x18]        @ y0
    ldr     r8, [r3, #0x1c]        @ y1
.if \semit != 2
    mov     r4, #0x8000
    orr     r4, r4, r4, lsl #16    @ mask 8000
    mov     r6, #0x420
    orr     r6, r6, #1
    orr     r6, r6, r6, lsl #16    @ mask 0421
.endif
.if \semit == 2
    and     r4, r1, #0x03e0
    and     r5, r1, #0x7c00
    and     r1, r1, #0x001f
    orr     r4, r4, r4, lsl #16    @ premasked g
    orr     r5, r5, r5, lsl #16    @ premasked b
    mov     r6, #0x00001f
    orr     r6, #0x1f0000          @ mask
.elseif \semit == 3
    mov     r1, r1, lsr #2
    bic     r1, r1, #(0x0c60>>2)
.endif
    orr     r1, r1, r1, lsl #16
    sub     r3, r8, r7             @ h
    mov     r7, r2                 @ save w
0:
    ldrh    r8, [r0]
    pld_    r0, #2048
    tst     r0, #2
    beq     1f
    sub     r2, #1
.if \semit == 0
    bic     r8, r8, r4
    semitrans0p  r8, r1, r6, lr
.elseif \semit == 1 || \semit == 3
    bic     r8, r8, r4
    semitrans13p r8, r1, r6, lr
.elseif \semit == 2
    semitrans2p  r8, r1, r4, r5, r6, r9, lr
.endif
    strh    r8, [r0], #2
1:
    ldr     r8, [r0]
    pld_    r0, #32
    subs    r2, r2, #2
.if \semit == 0
    bic     r8, r8, r4
    semitrans0p  r8, r1, r6, lr
.elseif \semit == 1 || \semit == 3
    bic     r8, r8, r4
    semitrans13p r8, r1, r6, lr
.elseif \semit == 2
    semitrans2p  r8, r1, r4, r5, r6, r9, lr
.endif
    strpl   r8, [r0], #4
    bpl     1b
2:
    tst     r2, #1
    strhne  r8, [r0], #2
    subs    r3, r3, #1
    mov     r2, r7                 @ w
    add     r0, r0, #2048
    sub     r0, r0, r7, lsl #1
    bgt     0b

    ldmfd   sp!, {r4-r9,pc}
    .cfi_endproc
.endm


tile_driver_st_m tile_driver_st0_asm, 0
tile_driver_st_m tile_driver_st1_asm, 1
tile_driver_st_m tile_driver_st3_asm, 3
#ifdef HAVE_ARMV6
tile_driver_st_m tile_driver_st2_asm, 2
#endif

@ (u16 *d, void *s, u16 *pal, int lines)
sprite_4bpp_x16_asm_:
    ldr     r12,[r3, #0x18]        @ y0
    ldr     r2, [r3, #0x04]        @ pal
    ldr     r3, [r3, #0x1c]        @ y1
    sub     r3, r3, r12
FUNCTION(sprite_4bpp_x16_asm):
    .cfi_startproc
    stmfd   sp!, {r4-r8,lr}
    .cfi_def_cfa_offset 4*6
    .cfi_rel_offset lr, 4*5
    mov     r12, #0x1e

0:
    ldmia   r1, {r4,r5}
    pld_    r1, #2048
    do_4x_4bpp r4, 0,  0
    do_4x_4bpp r4, 16, 8
    do_4x_4bpp r5, 0,  16
    do_4x_4bpp r5, 16, 24
    subs    r3, r3, #1
    add     r0, r0, #2048
    add     r1, r1, #2048
    bgt     0b

    ldmfd   sp!, {r4-r8,pc}
    .cfi_endproc


@
.macro sprite_driver_part1 is8bpp
    stmfd   sp!, {r4-r11,lr}
    .cfi_def_cfa_offset 4*9
    .cfi_rel_offset lr, 4*8
    mov     r12, #0x01e
.if \is8bpp
    orr     r12, r12, #0x1f0   @ mask=0x01fe
.endif
    ldr     r4, [r3, #0x08]    @ u
    ldr     r5, [r3, #0x1c]    @ v1
    ldr     r6, [r3, #0x18]    @ v0
    and     r4, r4, #((8 >> \is8bpp) - 1)
    sub     r5, r5, r6
    sub     r5, r5, #1
    orr     r5, r4, r5, lsl #8 @ ((h-1) << 8) | u0_fraction
    mov     r9, r2             @ saved_w
    mov     r10, r0            @ saved_dst
    mov     r11, r1            @ saved_src
    ldr     r2, [r3, #0x04]    @ pal
11: @ line_loop:
    pld_    r11, #2048
    ands    r6, r5, #(7 >> \is8bpp)
    mov     r0, r10
    mov     r1, r11
    mov     r3, r9
    bne     15f @ fractional_u
12:
    subs    r3, r3, #(8 >> \is8bpp) @ w
    bmi     14f @ fractional_w
.endm
.macro sprite_driver_part2 is8bpp
    cmn     r3, #(8 >> \is8bpp)
    bne     14f @ fractional_w
13: @ eol:
    subs    r5, r5, #0x100
    add     r10, r10, #2048
    add     r11, r11, #2048
    bpl     11b @ line_loop
    ldmfd   sp!, {r4-r11,pc}
14: @ fractional_w:
    ldr     r4, [r1], #4    
    add     r8, r3, #(8 >> \is8bpp)
    mov     r3, #0
    mov     r4, r4, lsl #1
    b       16f @ fractional_loop
15: @ fractional_u:
    bic     r1, r1, #3
    rsb     r8, r6, #(8 >> \is8bpp)
    ldr     r4, [r1], #4    
    cmp     r8, r3
    movgt   r8, r3
    mov     r7, r6, lsl #(2 + \is8bpp)
    sub     r3, r3, r8
    sub     r7, r7, #1
    mov     r4, r4, lsr r7
16: @ fractional_loop:
.endm
.macro sprite_driver_part3
    tst     r3, r3
    beq     13b @ sprd4_eol
    b       12b @ return from fractional_u
.endm

@ (u16 *d, const void *s, int width, const gpu_unai_inner_t *)
FUNCTION(sprite_driver_4bpp_asm):
    .cfi_startproc
    ldr     r12, [r3, #8]      @ u
    mov     r12, r12, lsl #29
    orr     r12, r12, r2       @ w
    cmp     r12, #16
    beq     sprite_4bpp_x16_asm_ @ use specialized aligned x16 version
    sprite_driver_part1 0
0:
    ldr     r4, [r1], #4
    pld_    r1, #28
    do_4x_4bpp r4, 0,  0
    do_4x_4bpp r4, 16, 8
    subs    r3, r3, #8
    add     r0, r0, #16
    bpl     0b
    sprite_driver_part2 0
0:
    and     r7, r12, r4
    mov     r4, r4, lsr #4
    ldrh    r7, [r2, r7]
    add     r0, r0, #2
    tst     r7, r7
    strhne  r7, [r0, #-2]
    subs    r8, r8, #1
    bgt     0b
    sprite_driver_part3
    .cfi_endproc


@ (u16 *d, const void *s, int width, const gpu_unai_inner_t *)
FUNCTION(sprite_driver_8bpp_asm):
    .cfi_startproc
    sprite_driver_part1 1
    subs    r3, r3, #4
    bmi     1f
0:
    ldmia   r1!, {r4,lr}
    pld_    r1, #24
    do_4x_8bpp r4, 0
    do_4x_8bpp lr, 8
    subs    r3, r3, #8
    add     r0, r0, #16
    bpl     0b
1:
    adds    r3, r3, #4
    bmi     2f
    ldr     r4, [r1], #4
    do_4x_8bpp r4, 0
    subs    r3, r3, #4
    add     r0, r0, #8
2:
    sprite_driver_part2 1
0:
    and     r7, r12, r4
    mov     r4, r4, lsr #8
    ldrh    r7, [r2, r7]
    add     r0, r0, #2
    tst     r7, r7
    strhne  r7, [r0, #-2]
    subs    r8, r8, #1
    bgt     0b
    sprite_driver_part3
    .cfi_endproc


@ (u16 *d, const void *s, int width, const gpu_unai_inner_t *)
.macro sprite_driver_l_st name bpp light semit
FUNCTION(\name):
    .cfi_startproc
    stmfd   sp!, {r4-r11,lr}
    .cfi_def_cfa_offset 4*4
    .cfi_rel_offset lr, 4*3
    ldr     r5, [r3, #0x18]    @ y0
    ldr     r7, [r3, #0x1c]    @ y1
.if \light
    ldr     r8, [r3, #0x24]    @ bgr888
.endif
    mov     r6, r2             @ saved_w
    ldr     r2, [r3, #0x04]    @ pal
    ldr     r10,[r3, #0x08]    @ u
    ldr     r11,[r3, #0x10]    @ mask_v00u
    sub     r5, r7, r5         @ h
.if \light
    uxtb16  r7, r8
    and     r8, r8, #0xff00
    mov     r7, r7, lsl #7     @ 0bbb bbbb b000 0000 0rrr rrrr r000 0000
    mov     r8, r8, lsl #15    @ 0ggg gggg g000 ...
.endif
    and     r3, r11,#0xff
    orr     r6, r3, r6, lsl #16 @ (w << 16) | u_mask
    mov     r3, r6
    and     r10,r10,r6

3: @ line_loop:
.if \bpp == 4
    add     r9, r1, r10, lsr #1
.elseif \bpp == 8
    add     r9, r1, r10
    pld_    r9, #2048
.endif
0:
.if \bpp == 4
    ldrb    r4, [r1, r10, lsr #1]
.elseif \bpp == 8
    ldrb    r4, [r1, r10]
.endif
    subs    r3, r3, #1<<16
    bmi     1f
.if \bpp == 4
    tst     r10, #1
    movne   r4, r4, lsr #3
    addeq   r4, r4, r4
    and     r4, r4, #0x1e
.elseif \bpp == 8
    add     r4, r4, r4         @ <<= 1
.endif
    ldrsh   r12,[r2, r4]
    add     r10,r10,#1
    and     r10,r10,r6
    add     r0, r0, #2
    tst     r12,r12
    beq     0b
.if \light && \semit != 1
    modulate 0, r12, r7, r8, r4, r9, lr
.endif
.if \semit >= 0 && (\semit != 1 || !\light)
    ldrhmi  lr, [r0, #-2]
    strhpl  r12,[r0, #-2]
    bpl     0b
    semitrans_ \semit, r12, lr, r9
.elseif \semit == 1
    and     r4,  r12, #0x001f
    and     r9,  r12, #0x03e0
    and     r12, r12, #0x7c00
    ldrhmi  r11, [r0, #-2]
    smulbb  r4,  r4,  r7       @ -> 0000 0000 0000 orrr  rrxx xxxx xxxx xxxx
    smulbt  r9,  r9,  r8       @ -> 0000 000o gggg gxxx  xxxx xxxx xxx0 0000
    smulbt  r12, r12, r7       @ -> 00ob bbbb xxxx xxxx  xxxx xx00 0000 0000
    and     lr,  r11, #0x001f
    addmi   r4,  r4,  lr,  lsl #14
    and     lr,  r11, #0x03e0
    addmi   r9,  r9,  lr,  lsl #14
    and     lr,  r11, #0x7c00
    addmi   r12, r12, lr,  lsl #14
    usat    r4,  #5,  r4,  asr #14
    usat    r9,  #5,  r9,  asr #19
    usat    r12, #5,  r12, asr #24
    orrmi   r4,  r4,  #0x8000
    orr     r4,  r4,  r9,  lsl #5
    orr     r12, r4,  r12, lsl #10
.endif
    strh    r12,[r0, #-2]
    b       0b
1:
    add     r0, r0, #2048
    add     r1, r1, #2048
    sub     r0, r0, r6, lsr #15    @ dst
    sub     r10,r10,r6, lsr #16    @ u
    mov     r3, r6                 @ (w << 16) | u_mask
    and     r10,r6, r10
    subs    r5, r5, #1
    and     r10,r10,#0xff
    bgt     3b @ line_loop

    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc
.endm

sprite_driver_l_st sprite_driver_4bpp_l0_std_asm, 4, 0, -1
sprite_driver_l_st sprite_driver_4bpp_l0_st0_asm, 4, 0,  0
sprite_driver_l_st sprite_driver_8bpp_l0_std_asm, 8, 0, -1
sprite_driver_l_st sprite_driver_8bpp_l0_st0_asm, 8, 0,  0
sprite_driver_l_st sprite_driver_4bpp_l0_st1_asm, 4, 0,  1
sprite_driver_l_st sprite_driver_4bpp_l0_st2_asm, 4, 0,  2
sprite_driver_l_st sprite_driver_4bpp_l0_st3_asm, 4, 0,  3
sprite_driver_l_st sprite_driver_8bpp_l0_st1_asm, 8, 0,  1
sprite_driver_l_st sprite_driver_8bpp_l0_st2_asm, 8, 0,  2
sprite_driver_l_st sprite_driver_8bpp_l0_st3_asm, 8, 0,  3

#ifdef HAVE_ARMV6

sprite_driver_l_st sprite_driver_4bpp_l1_std_asm, 4, 1, -1
sprite_driver_l_st sprite_driver_4bpp_l1_st0_asm, 4, 1,  0
sprite_driver_l_st sprite_driver_4bpp_l1_st1_asm, 4, 1,  1
sprite_driver_l_st sprite_driver_8bpp_l1_std_asm, 8, 1, -1
sprite_driver_l_st sprite_driver_8bpp_l1_st0_asm, 8, 1,  0
sprite_driver_l_st sprite_driver_8bpp_l1_st1_asm, 8, 1,  1
sprite_driver_l_st sprite_driver_4bpp_l1_st2_asm, 4, 1,  2
sprite_driver_l_st sprite_driver_4bpp_l1_st3_asm, 4, 1,  3
sprite_driver_l_st sprite_driver_8bpp_l1_st2_asm, 8, 1,  2
sprite_driver_l_st sprite_driver_8bpp_l1_st3_asm, 8, 1,  3

#endif // HAVE_ARMV6


@ (u16 *d, const void *s, int width, const gpu_unai_inner_t *)
FUNCTION(sprite_driver_16bpp_asm):
    .cfi_startproc
    stmfd   sp!, {r4-r6,lr}
    .cfi_def_cfa_offset 4*4
    .cfi_rel_offset lr, 4*3
    ldr     r4, [r3, #0x1c]    @ v1
    ldr     r5, [r3, #0x18]    @ v0
    mov     r12,      #0x00ff
    orr     r12, r12, #0xff00  @ mask
    mov     r6, r2             @ saved_w
    sub     r5, r4, r5
    sub     r5, r5, #1         @ h-1
3: @ line_loop:
    tst     r1, #2
    pld_    r1, #2048
    mov     r2, r6             @ w
    beq     0f
2: @ 1pix:
    ldrh    lr, [r1], #2
    add     r0, r0, #2
    sub     r2, r2, #1
    tst     lr, lr
    strhne  lr, [r0, #-2]
0:
    subs    r2, r2, #4
    bmi     1f
0:
    ldmia   r1!, {r3,r4}
    add     r0, r0, #2*4
    pld_    r1, #24
    tst     r3, r12
    strhne  r3, [r0, #-8]
    movs    lr, r3, lsr #16
    strhne  lr, [r0, #-6]
    tst     r4, r12
    strhne  r4, [r0, #-4]
    movs    lr, r4, lsr #16
    strhne  lr, [r0, #-2]
    subs    r2, r2, #4
    bpl     0b
1:
    adds    r2, r2, #4
    bne     2b @ 1pix
    add     r0, r0, #2048
    add     r1, r1, #2048
    subs    r5, r5, #1
    sub     r0, r0, r6, lsl #1 @ dst
    sub     r1, r1, r6, lsl #1
    bpl     3b @ line_loop

    ldmfd   sp!, {r4-r6,pc}
    .cfi_endproc

@ -----------------------------------------------------------

@ (void *d, const gpu_unai_inner_t *inn, int count)
@ see also tile_driver_st_m
.macro poly_untex_st_m name semit
FUNCTION(\name):
    .cfi_startproc
    ldrh    r1, [r1, #0x38]        @ rgb
    stmfd   sp!, {r4-r7,lr}
    .cfi_def_cfa_offset 4*5
    .cfi_rel_offset lr, 4*4
.if \semit != 2
    mov     r4, #0x8000
    orr     r4, r4, r4, lsl #16    @ mask 8000
    mov     r6, #0x420
    orr     r6, r6, #1
    orr     r6, r6, r6, lsl #16    @ mask 0421
.endif
.if \semit == 2
    and     r4, r1, #0x03e0
    and     r5, r1, #0x7c00
    and     r1, r1, #0x001f
    orr     r4, r4, r4, lsl #16    @ premasked g
    orr     r5, r5, r5, lsl #16    @ premasked b
    mov     r6, #0x00001f
    orr     r6, #0x1f0000          @ mask
.elseif \semit == 3
    mov     r1, r1, lsr #2
    bic     r1, r1, #(0x0c60>>2)
.endif
    orr     r1, r1, r1, lsl #16
0:
    ldrh    r3, [r0]
    tst     r0, #2
    pld_    r0, #2048
    beq     1f
    sub     r2, #1
.if \semit == 0
    bic     r3, r3, r4
    semitrans0p  r3, r1, r6, lr
.elseif \semit == 1 || \semit == 3
    bic     r3, r3, r4
    semitrans13p r3, r1, r6, lr
.elseif \semit == 2
    semitrans2p  r3, r1, r4, r5, r6, r7, lr
.endif
    strh    r3, [r0], #2
1:
    ldr     r3, [r0]
    pld_    r0, #32
    subs    r2, r2, #2
.if \semit == 0
    bic     r3, r3, r4
    semitrans0p  r3, r1, r6, lr
.elseif \semit == 1 || \semit == 3
    bic     r3, r3, r4
    semitrans13p r3, r1, r6, lr
.elseif \semit == 2
    semitrans2p  r3, r1, r4, r5, r6, r7, lr
.endif
    strpl   r3, [r0], #4
    bpl     1b
2:
    tst     r2, #1
    strhne  r3, [r0], #2

    ldmfd   sp!, {r4-r7,pc}
    .cfi_endproc
.endm

poly_untex_st_m poly_utx_l0d0m0st0_asm, 0
poly_untex_st_m poly_utx_l0d0m0st1_asm, 1
poly_untex_st_m poly_utx_l0d0m0st3_asm, 3
#ifdef HAVE_ARMV6
poly_untex_st_m poly_utx_l0d0m0st2_asm, 2


@ r0: dst          r7 : b16_inc
@ r1: r16          r8 : 0x001f001f
@ r2: count        r9 : scratch
@ r3: g16
@ r4: b16
@ r5: r16_inc      r12: scratch
@ r6: g16_inc      lr : scratch
FUNCTION(poly_utx_g1d0m0std_asm): @ (void *d, const gpu_unai_inner_t *inn, int count)
    .cfi_startproc
    stmfd   sp!, {r4-r9,lr}
    .cfi_def_cfa_offset 4*7
    .cfi_rel_offset lr, 4*6
    ldrh    r3, [r1, #0x2a]       @ g16
    ldrh    r4, [r1, #0x2c]       @ b16
    ldrh    r5, [r1, #0x30]       @ r16_inc
    ldrh    r6, [r1, #0x32]       @ g16_inc
    ldrh    r7, [r1, #0x34]       @ b16_inc
    ldrh    r1, [r1, #0x28]       @ r16
    tst     r0, #2
    mov     r8, #0x1f
    pkhbt   r8, r8, r8, lsl #16   @ 0x001f001f
    beq     0f @ pairs
@ do_one:
    and     r9, r8, r1, lsr #11   @ r
    and     r12,r8, r3, lsr #11   @ g
    and     lr, r8, r4, lsr #11   @ b
    uadd16  r1, r1, r5            @ r += r_inc
    uadd16  r3, r3, r6            @ g += g_inc
    uadd16  r4, r4, r7            @ b += b_inc
    orr     r12,r9, r12,lsl #5
    orr     r12,r12,lr ,lsl #10
    subs    r2, r2, #1
    strh    r12,[r0], #2
    ble     1f @ return
0: @ pairs:
    add     r9, r1, r5            @ r += r_inc
    add     r12,r3, r6
    add     lr, r4, r7
    pkhbt   r1, r1, r9, lsl #16   @ r_next | r
    pkhbt   r3, r3, r12,lsl #16   @ g_next | g
    pkhbt   r4, r4, lr, lsl #16   @ b_next | b
    pkhbt   r5, r5, r5, lsl #16   @ r_inc
    pkhbt   r6, r6, r6, lsl #16
    pkhbt   r7, r7, r7, lsl #16
    uadd16  r5, r5, r5            @ r_inc *= 2
    uadd16  r6, r6, r6
    uadd16  r7, r7, r7
0: @ pairs_loop
    and     r9, r8, r1, lsr #11   @ r
    and     r12,r8, r3, lsr #11   @ g
    and     lr, r8, r4, lsr #11   @ b
    uadd16  r1, r1, r5            @ r += r_inc
    uadd16  r3, r3, r6            @ g += g_inc
    uadd16  r4, r4, r7            @ b += b_inc
    orr     r12,r9, r12,lsl #5
    orr     r12,r12,lr ,lsl #10
    subs    r2, r2, #2
    strpl   r12,[r0], #4
    bgt     0b

    nop
    strhmi  r12,[r0], #2
1: @ return
    ldmfd   sp!, {r4-r9,pc}
    .cfi_endproc


@ r0: dst          r7 : b16_inc
@ r1: r16          r8 : 0x001f001f
@ r2: count        r9 : scratch
@ r3: g16          r10: dither_val0
@ r4: b16          r11: dither_val_current | 0x42104210
@ r5: r16_inc      r12: scratch
@ r6: g16_inc      lr : scratch
@ stack: dither_val_prep0, dither_val_prep1
@ maskmode: same as e6: b0=set, b1=check
.macro poly_utx_g_asm_m name maskmode
FUNCTION(\name): @ (void *d, const gpu_unai_inner_t *inn, int count, u32 dv)
    .cfi_startproc
    stmfd   sp!, {r4-r11,lr}
    .cfi_def_cfa_offset 4*9
    .cfi_rel_offset lr, 4*8
    ldrh    r4, [r1, #0x2c]       @ b16
    ldrh    r5, [r1, #0x30]       @ r16_inc
    ldrh    r6, [r1, #0x32]       @ g16_inc
    ldrh    r7, [r1, #0x34]       @ b16_inc
    mov     r10,r3
    ldrh    r3, [r1, #0x2a]       @ g16
    ldrh    r1, [r1, #0x28]       @ r16
    mov     r8, #0x1f
    movs    r9, r0, lsl #30
    movcs   r11,r10,ror #16       @ setup dither_val
    movcc   r11,r10
    pkhbt   r8, r8, r8, lsl #16   @ 0x001f001f
    movmi   r11,r11,ror #8
    tst     r0, #2
    sub     r2, r2, #1            @ adjust for the short loop
    beq     1f @ maybe_pairs
0: @ do_one:
    sxtb    lr, r11
    mov     r11,r11,ror #8
    add     r9, r1, lr, lsl #4    @ r + dither
    add     r12,r3, lr, lsl #4    @ g + dither
    add     lr, r4, lr, lsl #4    @ b + dither
    usat    r9, #5, r9, asr #11   @ r
    usat    r12,#5, r12,asr #11   @ g
    usat    lr, #5, lr, asr #11   @ b
    uadd16  r1, r1, r5            @ r += r_inc
    uadd16  r3, r3, r6            @ g += g_inc
    uadd16  r4, r4, r7            @ b += b_inc
    orr     r12,r9, r12,lsl #5
    orr     r12,r12,lr ,lsl #10
.if \maskmode & 1
    orr     r12,r12,#0x8000
.endif
    sub     r2, r2, #1
    strh    r12,[r0], #2
1: @ maybe_pairs:
    cmp     r2, #4
    bcc     0b                    @ (16) pair setup is expensive, just do it normally
    adds    r2, r2, #1
    beq     2f @ return
@ pairs:
    sxtb    r9, r10
    sxtb    r12,r10,ror #8
    sxtb    lr, r10,ror #16
    sxtb    r11,r10,ror #24
    mov     r9, r9, lsl #4
    mov     r12,r12,lsl #20
    mov     lr, lr, lsl #4
    mov     r11,r11,lsl #20
    pkhbt   r10,r9, r12           @ dither_val1 | dither_val0
    pkhbt   r11,lr, r11           @ dither_val3 | dither_val2
    eor     r1, r1, #0x8000       @ r convert to signed
    eor     r3, r3, #0x8000
    eor     r4, r4, #0x8000
    add     r9, r1, r5            @ r += r_inc
    add     r12,r3, r6
    add     lr, r4, r7
    pkhbt   r1, r1, r9, lsl #16   @ r_next | r
    pkhbt   r3, r3, r12,lsl #16   @ g_next | g
    pkhbt   r4, r4, lr, lsl #16   @ b_next | b
    pkhbt   r5, r5, r5, lsl #16   @ r_inc
    pkhbt   r6, r6, r6, lsl #16
    pkhbt   r7, r7, r7, lsl #16
    uadd16  r5, r5, r5            @ r_inc *= 2
    uadd16  r6, r6, r6
    uadd16  r7, r7, r7
    push    {r10,r11}
    mov     r9,     0x0010
    orr     r9, r9, 0x4200
    tst     r0, #4
    movne   r10,r11
    pkhbt   r11,r9, r9, lsl #16
0: @ pairs_loop
    qadd16  r9, r1, r10           @ r
    qadd16  r12,r3, r10           @ g
    qadd16  lr, r4, r10           @ b
    tst     r0, #4
    ldreq   r10,[sp, #4]          @ load the next dither values
    ldrne   r10,[sp]
    and     r9, r8, r9, lsr #11   @ r
    and     r12,r8, r12,lsr #11   @ g
    and     lr, r8, lr, lsr #11   @ b
    qadd16  r1, r1, r5            @ r += r_inc
    qadd16  r3, r3, r6            @ g += g_inc
    qadd16  r4, r4, r7            @ b += b_inc
    orr     r12,r9, r12,lsl #5
    orr     r12,r12,lr ,lsl #10
    subs    r2, r2, #2
    eor     r12,r12,r11           @ back to unsigned
.if \maskmode & 1
    orr     r12,r12,#0x80000000
    orr     r12,r12,#0x00008000
.endif
    strpl   r12,[r0], #4
    bgt     0b                    @ (17)

    add     sp, sp, #4*2
    strhmi  r12,[r0], #2
2: @ return
    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc
.endm

poly_utx_g_asm_m poly_utx_g1d1m0std_asm, 0
poly_utx_g_asm_m poly_utx_g1d1m1std_asm, 1

#endif // HAVE_ARMV6

@ stack: u_inc, mask_v00u, dither_val/unused
@ light:  0 off, 1 on, 2 dither
@ semit: -1 off, 0-3 - modes
.macro poly_4_8bpp_asm_m name bpp light semit
FUNCTION(\name): @ (void *d, const gpu_unai_inner_t *inn, int count[, u32 dv])
    .cfi_startproc
    stmfd   sp!, {r3-r11,lr}
    sub     sp, sp, #4*2
    .cfi_def_cfa_offset 4*12
    .cfi_rel_offset lr, 4*11
    add     r12, r1, #4
    ldmia   r12, {r3, r4, r7, r12} @ clut, u, v, mask_v00u
    ldr     r5, [r1, #0x18]    @ u_inc
.if \light
    ldr     r10,[r1, #0x24]    @ rbg
.endif
    mov     r6, r12            @ mask_v00u
    ldr     r12,[r1, #0x1c]    @ v_inc
    pld_    r3                 @ clut
.if \light
    uxtb16  r11, r10, ror #24  @ green in top halfword
    uxtb16  r10, r10           @ blue | red, no bits from adjacent channels
.endif
    tst     r12,r12
    ldr     r1, [r1]           @ src
    sub     r0, r0, #2         @ adjust for loop
    bne     10f @ use_vinc

    @ no_vinc:
    and     lr, r7, r6, lsr #(24-10)
    and     r7, r4, r6, lsl #10
    add     r1, r1, lr, lsl #1
    mov     r7, r7, lsr #(13 - (\bpp / 8 * 3))
    mov     r6, r6, lsl #10
#ifdef HAVE_ARMV6
    add     r12,r1, r7, lsl #(2 - (\bpp / 8 * 2))
    pld_    r12,#2048          @ next line
#endif
0:
.if \light || \semit >= 0  @ else this is done before branching
    subs    r2, r2, #1
    and     r7, r4, r6
    mov     r7, r7, lsr #(13 - (\bpp / 8 * 3))
    bmi     1f
.endif
.if \bpp == 4
    ldr     lr, [r1, r7, lsl #2]
    lsr     r12,r4, #8
    and     r12,r12,#0x1c
    sub     r12,r12,#1
    mov     r12,lr, ror r12
    add     r4, r4, r5
    and     r12,r12,#0x1e
.else
    ldrb    r12,[r1, r7]
    add     r4, r4, r5
    add     r12,r12,r12
.endif
    ldrsh   r12,[r3, r12]
    add     r0, r0, #2
.if !\light && \semit < 0
    and     r7, r4, r6
    mov     r7, r7, lsr #(13 - (\bpp / 8 * 3))
    tst     r12,r12
    strhne  r12,[r0]
    subs    r2, r2, #1
    bgt     0b
    @ end
.else
    tst     r12,r12
    beq     0b
.if \light && \semit != 1
    modulate \light, r12, r10, r11, r7, r8, lr
.endif
.if \semit == 0
    ldrhmi  r7, [r0]
    strhpl  r12,[r0]
    bpl     0b
    pld_    r0, #32
    semitrans0 r12, r7, lr
.endif
    strh    r12,[r0]
    b       0b
.endif                         @ \light || \semit >= 0
1:
    add     sp, sp, #4*3
    ldmfd   sp!, {r4-r11,pc}

@ r0: dst          r7 : v
@ r1: src_texels   r8 : v_inc
@ r2: count        r9 : next_texel_ptr
@ r3: clut         r10: rbg
@ r4: u            r11: g
@ r5: u_inc        r12: scratch
@ r6: mask_v00u    lr : texels | scratch
@ stack: u_inc, mask_v00u, dither_val/unused
10: @ use_vinc:
.if \light || \semit >= 0
    stmia   sp, {r5,r6}     @ save {u_inc, mask} for reload when we are out of regs
.endif
    mov     r8, r12               @ v_inc
    @ load the first texel:
    and     lr, r7, r6, lsr #(24-10) @ l_v & (l_v_msk=mask_v00u>>14)
    and     r12,r4, r6, lsl #10
    add     lr, r1, lr, lsl #1
    mov     r12,r12,lsr #(13 - (\bpp / 8 * 3))
.if \bpp == 4
    ldr     r9, [lr, r12, lsl #2]
.else
    ldrb    r9, [lr, r12]
.endif
    add     r4, r4, r5            @ u_next
    add     r7, r7, r8            @ v_next
0:
.if \light || \semit >= 0
    subs    r2, r2, #1
    bmi     1f
.endif
    @ calculate the next load
    and     lr, r7, r6, lsr #(24-10) @ l_v & (l_v_msk=mask_v00u>>14)
    and     r12,r4, r6, lsl #10
    add     lr, r1, lr, lsl #1
.if \bpp == 4
    mov     r12,r12,lsr #13
    add     lr, lr, r12, lsl #2
.else
    add     lr, lr, r12, lsr #10
.endif
    @pld     [lr]                  @ doesn't help?
.if \bpp == 4
    sub     r12,r4, r5            @ undo u_next
    lsr     r12,r12,#8
    and     r12,r12,#0x1c
    sub     r12,r12,#1
    add     r4, r4, r5            @ u_next_next
    mov     r12,r9, ror r12
    and     r12,r12,#0x1e
.else
    add     r4, r4, r5            @ u_next_next
    add     r12,r9, r9
.endif
    @ load the pixel
    ldrsh   r12,[r3, r12]
    @ the slow next texel load:
.if \bpp == 4
    ldr     r9, [lr]
.else
    ldrb    r9, [lr]
.endif
    add     r0, r0, #2
    add     r7, r7, r8            @ v_next_next
.if !\light && \semit < 0
    tst     r12,r12
    strhne  r12,[r0]
    subs    r2, r2, #1
    bgt     0b
    @ end
.else
    tst     r12,r12
    beq     0b
.if \light && \semit != 1
    modulate \light, r12, r10, r11, r5, r6, lr
.endif
.if \semit == 0
    ldrhmi  r6, [r0]
    strhpl  r12,[r0]
    ldmiapl sp, {r5,r6}
    bpl     0b
    pld_    r0, #32
    semitrans0 r12, r6, lr
.endif
    strh    r12,[r0]
    ldmia   sp, {r5,r6}
    b       0b
.endif                         @ \light || \semit >= 0
1:
    add     sp, sp, #4*3
    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc
.endm

poly_4_8bpp_asm_m poly_4bp_l0d0m0std_asm, 4, 0, -1
poly_4_8bpp_asm_m poly_4bp_l0d0m0st0_asm, 4, 0,  0
poly_4_8bpp_asm_m poly_8bp_l0d0m0std_asm, 8, 0, -1
poly_4_8bpp_asm_m poly_8bp_l0d0m0st0_asm, 8, 0,  0

#ifdef HAVE_ARMV6

poly_4_8bpp_asm_m poly_4bp_l1d0m0st0_asm, 4, 1,  0
poly_4_8bpp_asm_m poly_4bp_l1d1m0std_asm, 4, 2, -1
poly_4_8bpp_asm_m poly_4bp_l1d1m0st0_asm, 4, 2,  0
poly_4_8bpp_asm_m poly_8bp_l1d0m0std_asm, 8, 1, -1
poly_4_8bpp_asm_m poly_8bp_l1d0m0st0_asm, 8, 1,  0
poly_4_8bpp_asm_m poly_8bp_l1d1m0std_asm, 8, 2, -1
poly_4_8bpp_asm_m poly_8bp_l1d1m0st0_asm, 8, 2,  0

@ -----------------------------------------------------------
@ gouraud stuff

@ r0: dst          r7 : next_texel_ptr
@ r1: src_texels   r8 : texels | scratch
@ r2: count|b16    r9 : mask_v00u | scratch
@ r3: clut         r10: u_inc | scratch
@ r4: u            r11: v_inc | scratch
@ r5: v            r12: scratch
@ r6: g16|r16      lr : scratch
@ stack: gr16_inc, b16_inc, mask_v00u, dither_val, u_inc, v_inc, sp_offset, lr
@ semit: -1 off, 0-3 - modes
.macro poly_4bpp_g_asm_m name is_dither semit
FUNCTION(\name): @ (void *d, const gpu_unai_inner_t *inn, int count, u32 dv)
    .cfi_startproc
    mov     r12,sp
    bic     sp, #31               @ align stack
    sub     r12, r12, sp
    stmfd   sp!,{r4-r11}
    sub     sp, #32
.if \is_dither
    str     r3, [sp, #0x0c]       @ save dither_val
.endif
    str     r12,[sp, #0x18]       @ save sp_offset
    str     lr, [sp, #0x1c]
    .cfi_rel_offset lr, 0x1c
    ldr     r3, [r1, 0x04]        @ clut
    ldrd    r4, r5, [r1, 0x08]    @ u, v
    ldrd    r10,r11,[r1, 0x18]    @ u_inc, v_inc
    ldrh    r12,[r1, #0x2c]       @ b16
    ldr     r6, [r1, #0x28]       @ g16|r16
    ldr     r9, [r1, #0x10]       @ mask_v00u
    pkhbt   r2, r12, r2, lsl #16  @ count|b16
    ldr     r7, [r1, #0x30]       @ gr16_inc
    ldr     r8, [r1, #0x34]       @ 0b16_inc
    ldr     r1, [r1]              @ src_texels
    pld_    r3                    @ clut
    usub16  r6, r6, r7            @ g16|r16  adjust for loop
    usub16  r2, r2, r8            @ b16
    stmia   sp, {r7-r9}           @ save gr16_inc, b16_inc, mask_v00u
    @ load the first texel:
    and     lr, r5, r9, lsr #(24-10) @ l_v & (l_v_msk=mask_v00u>>14)
    and     r12,r4, r9, lsl #10
    add     lr, r1, lr, lsl #1
    mov     r12,r12,lsr #13
    add     r4, r4, r10           @ u_next
    add     r5, r5, r11           @ v_next
    ldr     r7, [lr, r12, lsl #2]
.if \is_dither || \semit >= 0
    strd    r10, r11, [sp, #0x10] @ save u_inc, v_inc
.endif
    sub     r0, r0, #2            @ adjust for the loop
0: @ loop:
    ldr     r9, [sp, #0x08]       @ mask_v00u
    subs    r2, r2, #1<<16
    bmi     1f @ done
    @ prepare for the next texel load/preload:
    and     lr, r5, r9, lsr #(24-10) @ l_v & (l_v_msk=mask_v00u>>14)
    and     r12,r4, r9, lsl #10
    add     lr, r1, lr, lsl #1
    mov     r12,r12,lsr #13
    add     r8, lr, r12, lsl #2
    @pld     [r8]                  @ doesn't help?
    @ process texels
    sub     r12,r4, r10           @ undo u_next
    lsr     r12,r12,#8
    and     r12,r12,#0x1c
    sub     r12,r12,#1
    mov     r12,r7, ror r12
    add     r4, r4, r10           @ u_next_next
    and     r12,r12,#0x1e
    add     r5, r5, r11           @ v_next_next
    @ load the pixel
    ldrsh   r12,[r3, r12]
    ldmia   sp, {r9, lr}          @ gr16_inc, b16_inc
    @ the slow next texel load:
    ldr     r7, [r8]
    uadd16  r6, r6, r9            @ g16|r16 current
    uadd16  r2, r2, lr            @ b16 current
    tst     r12,r12
    add     r0, r0, #2
    uxtb16  lr, r6, ror #8        @ g16|r16 >> 8 & 0xff00ff
    beq     0b
    @ modulate/light
.if \semit >= 0
    ldrhmi  r11,[r0]
    movpl   r11,#0
.endif
.if \is_dither
    movs    r10,r0, lsl #30
    ldr     r10, [sp, #0x0c]      @ dither_val
.endif
    and     r9, r12, #0x001f      @ r
    and     r8, r12, #0x03e0      @ g
    smulbb  r9, r9, lr
    smulbt  r8, r8, lr
    uxtb    lr, r2, ror #8
.if \is_dither
    movcs   r10, r10, lsr #16
    sxtbmi  r10, r10, ror #8
    sxtbpl  r10, r10
    tst     r12,r12
.endif
    and     r12,r12, #0x7c00      @ b
    smulbb  lr, lr, r12
.if \is_dither
    add     r9,  r9, r10
    add     r8,  r8, r10, lsl #5
    add     lr,  lr, r10, lsl #10
.endif
.if \is_dither && \semit == 1    @ the light is limited before the background is added
    usat    r9,  #13, r9
    usat    r8,  #18, r8
    usat    lr,  #23, lr
.endif
.if \semit == 1
    and     r10, r11, #0x001f
    and     r12, r11, #0x03e0
    and     r11, r11, #0x7c00
    add     r9,  r9, r10, lsl #7
    add     r8,  r8, r12, lsl #7
    add     lr,  lr, r11, lsl #7
.endif
.if \semit >= 0
    ldrd    r10, r11, [sp, #0x10] @ restore u_inc, v_inc
.elseif \is_dither
    ldr     r10, [sp, #0x10]      @ restore u_inc
.endif
    usat    r12, #5, r9, asr #7
    usat    r8,  #5, r8, asr #12
    usat    lr,  #5, lr, asr #17
    orrmi   r12, #0x8000
    orr     r12, r12, r8, lsl #5
    orr     r12, r12, lr, lsl #10
    strh    r12, [r0]
    b       0b
1: @ done
    @pld     [sp, #64]
    ldr     r0, [sp, #0x18]       @ sp_offset
    ldr     lr, [sp, #0x1c]
    add     sp, sp, #32
    ldmfd   sp!,{r4-r11}
    add     sp, sp, r0
    bx      lr
    .cfi_endproc
.endm

poly_4bpp_g_asm_m poly_4bp_lgd0m0st1_asm, 0,  1
poly_4bpp_g_asm_m poly_4bp_lgd1m0std_asm, 1, -1
poly_4bpp_g_asm_m poly_4bp_lgd1m0st1_asm, 1,  1

@ r0: dst          r7 : texel word of the current pixel
@ r1: src_texels   r8 : next texel word address | scratch
@ r2: count|b16    r9 : mask | scratch
@ r3: clut         r10: u_inc
@ r4: u            r11: v_inc
@ r5: v            r12: scratch
@ r6: g16|r16      lr : scratch
@ stack: gr16_inc, b16_inc, mask' (bits 0..2 clear), -, pf_delta, -, sp_offset, lr
FUNCTION(poly_4bp_lgd0m0std_asm): @ (void *d, const gpu_unai_inner_t *inn, int count)
    .cfi_startproc
    mov     r12,sp
    bic     sp, #31               @ align stack
    sub     r12, r12, sp
    stmfd   sp!,{r4-r11}
    sub     sp, #32
    str     r12,[sp, #0x18]       @ save sp_offset
    str     lr, [sp, #0x1c]
    .cfi_rel_offset lr, 0x1c
    ldr     r3, [r1, 0x04]        @ clut
    ldrd    r4, r5, [r1, 0x08]    @ u, v
    ldrd    r10,r11,[r1, 0x18]    @ u_inc, v_inc
    ldrh    r12,[r1, #0x2c]       @ b16
    ldr     r6, [r1, #0x28]       @ g16|r16
    ldr     r9, [r1, #0x10]       @ mask_v00u
    pkhbt   r2, r12, r2, lsl #16  @ count|b16
    ldr     r7, [r1, #0x30]       @ gr16_inc
    ldr     r8, [r1, #0x34]       @ 0b16_inc
    ldr     r1, [r1]              @ src_texels
    pld_    r3                    @ clut
    usub16  r6, r6, r7            @ g16|r16  adjust for loop
    usub16  r2, r2, r8            @ b16
    bic     r9, r9, #7            @ bits 0..2 never reach the address
    stmia   sp, {r7-r9}           @ save gr16_inc, b16_inc, mask'
#ifdef A3_PLD
    @ byte delta of the texel word 2 pixels ahead: rows*2048 + words*4
    mov     r12,r11, lsl #1
    mov     r12,r12, asr #10
    mov     r12,r12, lsl #11
    mov     r7, r10, lsl #1
    mov     r7, r7,  asr #13
    add     r12,r12, r7, lsl #2
    str     r12,[sp, #0x10]
#endif
    @ load the first texel:
    and     lr, r5, r9, lsr #(24-10) @ l_v & (l_v_msk=mask_v00u>>14)
    and     r12,r4, r9, lsl #10
    add     lr, r1, lr, lsl #1
    mov     r12,r12,lsr #13
    add     r4, r4, r10           @ u_next
    add     r5, r5, r11           @ v_next
    ldr     r7, [lr, r12, lsl #2]
    sub     r0, r0, #2            @ adjust for the loop
0: @ loop:
    ldr     r9, [sp, #0x08]       @ mask'
    subs    r2, r2, #1<<16
    sub     r12,r4, r10           @ undo u_next
    bmi     1f @ done
    @ next texel word address
    and     lr, r5, r9, lsr #(24-10)
    and     r8, r4, r9, lsl #10
    lsr     r12,r12,#8
    add     lr, r1, lr, lsl #1
    and     r12,r12,#0x1c
    add     r8, lr, r8, lsr #11
#ifdef A3_PLD
    ldr     r9, [sp, #0x10]
#endif
    sub     r12,r12,#1
    add     r4, r4, r10           @ u_next_next
    mov     r12,r7, ror r12       @ current texel word rotated to its nibble
    add     r5, r5, r11           @ v_next_next
#ifdef A3_PLD
    add     r9, r9, r8
    pld     [r9]
#endif
    and     r12,r12,#0x1e
    add     r0, r0, #2
    ldrsh   r12,[r3, r12]         @ the pixel
    ldmia   sp, {r9, lr}          @ gr16_inc, b16_inc
    ldr     r7, [r8]              @ next texel word (after the last use of r7)
    uadd16  r6, r6, r9            @ g16|r16 current
    uadd16  r2, r2, lr            @ b16 current
    tst     r12,r12
    uxtb16  lr, r6, ror #8        @ g16|r16 >> 8 & 0xff00ff
    beq     0b
    @ modulate/light, the multiplies and saturates interleaved
    and     r9, r12, #0x001f      @ r
    and     r8, r12, #0x03e0      @ g
    smulbb  r9, r9, lr
    and     r12,r12, #0x7c00      @ b
    smulbt  r8, r8, lr
    uxtb    lr, r2, ror #8
    usat    r9, #5, r9, asr #7
    smulbb  lr, lr, r12
    usat    r8, #5, r8, asr #12
    orrmi   r9, #0x8000
    usat    lr, #5, lr, asr #17
    orr     r9, r9, r8, lsl #5
    orr     r9, r9, lr, lsl #10
    strh    r9, [r0]
    b       0b
1: @ done
    ldr     r0, [sp, #0x18]       @ sp_offset
    ldr     lr, [sp, #0x1c]
    add     sp, sp, #32
    ldmfd   sp!,{r4-r11}
    add     sp, sp, r0
    bx      lr
    .cfi_endproc

FUNCTION(poly_4bp_l1d0m0std_asm): @ (void *d, const gpu_unai_inner_t *inn, int count)
    .cfi_startproc
    stmfd   sp!, {r3-r11,lr}
    sub     sp, sp, #4*2
    .cfi_def_cfa_offset 4*12
    .cfi_rel_offset lr, 4*11
    add     r12, r1, #4
    ldmia   r12, {r3, r4, r7, r12} @ clut, u, v, mask_v00u
    ldr     r5, [r1, #0x18]    @ u_inc
    ldr     r10,[r1, #0x24]    @ rbg
    mov     r6, r12            @ mask_v00u
    ldr     r12,[r1, #0x1c]    @ v_inc
    pld_    r3                 @ clut
    uxtb16  r11, r10, ror #24  @ green in top halfword
    uxtb16  r10, r10           @ blue | red, no bits from adjacent channels
    tst     r12,r12
    ldr     r1, [r1]           @ src
    sub     r0, r0, #2         @ adjust for loop
    bne     10f @ use_vinc

    @ no_vinc:
    and     lr, r7, r6, lsr #(24-10)
    bic     r6, r6, #7         @ bits 0..2 never reach the address
    add     r1, r1, lr, lsl #1
    mov     r6, r6, lsl #10
    and     r9, r4, r6         @ masked u of the current pixel
    add     r12,r1, r9, lsr #11 @ prefetch address (as the original)
    pld_    r12,#2048          @ next line
0:
    subs    r2, r2, #1
    lsr     r12,r4, #8
    and     r12,r12,#0x1c
    bmi     1f
    ldr     lr, [r1, r9, lsr #11]
    sub     r12,r12,#1
    add     r4, r4, r5
    mov     r12,lr, ror r12
    and     r9, r4, r6         @ next pixel, while the CLUT load is in flight
    and     r12,r12,#0x1e
    ldrsh   r12,[r3, r12]
    add     r0, r0, #2
    tst     r12,r12
    beq     0b
    modulate 1, r12, r10, r11, r7, r8, lr
    strh    r12,[r0]
    b       0b
1:
    add     sp, sp, #4*3
    ldmfd   sp!, {r4-r11,pc}

10: @ use_vinc:
    bic     r6, r6, #7         @ bits 0..2 never reach the address
    stmia   sp, {r5,r6}        @ save {u_inc, mask'} for reload when we are out of regs
    mov     r8, r12            @ v_inc
    @ load the first texel:
    and     lr, r7, r6, lsr #(24-10)
    and     r12,r4, r6, lsl #10
    add     lr, r1, lr, lsl #1
    mov     r12,r12,lsr #13
    ldr     r9, [lr, r12, lsl #2]
    add     r4, r4, r5            @ u_next
    add     r7, r7, r8            @ v_next
0:
    subs    r2, r2, #1
    and     lr, r7, r6, lsr #(24-10)
    and     r12,r4, r6, lsl #10
    bmi     1f
    add     lr, r1, lr, lsl #1
    add     lr, lr, r12, lsr #11  @ next texel word
    sub     r12,r4, r5            @ undo u_next
    add     r4, r4, r5            @ u_next_next
    lsr     r12,r12,#8
    add     r7, r7, r8            @ v_next_next
    and     r12,r12,#0x1c
    sub     r12,r12,#1
    add     r0, r0, #2
    mov     r12,r9, ror r12
    and     r12,r12,#0x1e
    ldr     r9, [lr]              @ the slow next texel load
    ldrsh   r12,[r3, r12]         @ the pixel
    tst     r12,r12
    beq     0b
    modulate 1, r12, r10, r11, r5, r6, lr
    ldmia   sp, {r5,r6}
    strh    r12,[r0]
    b       0b
1:
    add     sp, sp, #4*3
    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc

@ Flat light is constant over a polygon, so the 16 CLUT entries are lit once.
@ entry: 0 if the texel is 0, else colour | 0x10000 | mask bit << 31
@ (a visible texel may light to 0, and the sign keeps the blend test cheap)
FUNCTION(clut16_light_asm): @ (u32 *entries, const u16 *clut, u32 bgr0888)
    .cfi_startproc
    stmfd   sp!, {r4-r7,lr}
    .cfi_def_cfa_offset 4*5
    .cfi_rel_offset lr, 4*4
    uxtb16  r3, r2, ror #24    @ green in top halfword
    uxtb16  r2, r2             @ blue | red
    mov     r7, #16
0:
    ldrsh   r12,[r1], #2
    sub     r7, r7, #1
    and     r4, r12, #0x001f
    and     r5, r12, #0x03e0
    and     r6, r12, #0x7c00
    smulbb  r4, r4, r2
    smulbt  r5, r5, r3
    smulbt  r6, r6, r2
    tst     r12,r12
    usat    r4, #5, r4, asr #7
    usat    r5, #5, r5, asr #12
    usat    r6, #5, r6, asr #17
    orrne   r4, r4, #0x10000
    orrmi   r4, r4, #0x8000
    orrmi   r4, r4, #0x80000000
    orr     r4, r4, r5, lsl #5
    orr     r4, r4, r6, lsl #10
    str     r4, [r0], #4
    cmp     r7, #0
    bne     0b
    ldmfd   sp!, {r4-r7,pc}
    .cfi_endproc

@ Whole triangle halves for flat light: the row loop and the span in one piece, so that
@ short spans pay for neither a call nor the reloading of the parameters.
@ The CLUT is lit ahead (4bpp) or on the first use of an entry (8bpp).
@ struct: 00 u, x3, x4, v    advanced here; x3, x4 have 0x3ff added, u, v have 0x200 added
@         10 du3, dx3, dx4, dv3
@         20 src, entries, u_inc, mask, v_inc, dst-2, xmin, xmax
@         40 stride, rows, clut, light

@ Values at the first pixel centre are the edge value + (step * distance >> 10) with the
@ distance ((xa + 1) << 18) + ~x3, >> 8. The product may overflow: its low 28 bits are enough.
@ in: r12: struct
@ out: r0: minus the pixel count * 2, r2: end of the span, r1: src, r3: entries,
@ r4: u, r5: u_inc, r6: mask, r7: v, r8: v_inc
.macro poly_row_begin_m
    ldmia   r12,{r4-r11}       @ u, x3, x4, v, du3, dx3, dx4, dv3
    add     r8, r8, r4
    add     r9, r9, r5
    add     r10,r10,r6
    add     r11,r11,r7
    stmia   r12,{r8-r11}
    mov     r0, r5, asr #18    @ xa
    cmp     r0, r6, asr #18
    bge     90f
    mvn     lr, r5
    add     r12,r12,#0x20
    mov     r2, r6, asr #18    @ xb
    ldmia   r12,{r1,r3,r5,r6,r8-r11}
    add     lr, lr, #1<<18
    cmp     r0, r10
    movlt   r0, r10
    cmp     r2, r11
    movgt   r2, r11
    add     lr, lr, r0, lsl #18
    subs    r0, r0, r2
    bge     90f
    mov     lr, lr, lsr #8
    mul     r12,r5, lr
    mul     lr, r8, lr
    add     r2, r9, r2, lsl #1
    mov     r0, r0, lsl #1
    add     r4, r4, r12,lsr #10
    add     r2, r2, #2
    add     r7, r7, lr, lsr #10
.endm

@ out: r12: struct
.macro poly_row_end_m
90:
    ldr     r12,[sp]
    ldr     r9, [r12,#0x34]    @ dst
    ldr     r10,[r12,#0x40]    @ stride
    ldr     r11,[r12,#0x44]    @ rows
    add     r9, r9, r10
    str     r9, [r12,#0x34]
    subs    r11,r11,#1
    str     r11,[r12,#0x44]
    bne     1b
    ldmfd   sp!, {r0,r4-r11,pc}
.endm

@ semit: -1 off, else the blending mode
.macro poly_4bpp_rows_asm_m name semit
FUNCTION(\name): @ (struct *rows)
    .cfi_startproc
    stmfd   sp!, {r0,r4-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    mov     r12,r0
1:
    poly_row_begin_m
    tst     r8, r8
    mov     r10,#0x1c
    mov     r11,#0x0f
    and     lr, r7, r6, lsr #(24-10)
    bne     10f @ use_vinc

    @ no_vinc:
    add     r1, r1, lr, lsl #1
    mov     r6, r6, lsr #3     @ now selects a word of the texture row
    and     r7, r6, r4, lsr #13
    and     r9, r10,r4, lsr #8
    ldr     lr, [r1, r7, lsl #2]
    add     r4, r4, r5
0:
    and     r12,r11,lr, lsr r9
    and     r7, r6, r4, lsr #13   @ the next pixel
    and     r9, r10,r4, lsr #8
    ldr     r12,[r3, r12, lsl #2]
    ldr     lr, [r1, r7, lsl #2]
    add     r4, r4, r5
    tst     r12,r12
.if \semit < 0
    strhne  r12,[r2, r0]
.else
    beq     3f
    ldrhmi  r7, [r2, r0]
    bpl     2f
    semitrans_ \semit, r12, r7, r8
2:
    strh    r12,[r2, r0]
3:
.endif
    adds    r0, r0, #2
    bne     0b
    b       90f

10: @ use_vinc:
    add     r12,r6, #1<<24
    cmp     r12,#0xf8
    and     r9, r4, r6, lsl #10
    bne     0f @ texture window

    @ Without the mask there is a register to load the next texel into ahead of its use.
    add     lr, lr, r9, lsr #12
    ldr     r6, [r1, lr, lsl #1]
5:
    and     r9, r10,r4, lsr #8
    add     r4, r4, r5
    add     r7, r7, r8
    and     r12,r11,r6, lsr r9
    and     lr, r7, #0xff<<10
    and     r9, r4, #0xf8<<10
    add     lr, r1, lr, lsl #1
    ldr     r12,[r3, r12, lsl #2]
    ldr     r6, [lr, r9, lsr #11]
    tst     r12,r12
.if \semit < 0
    strhne  r12,[r2, r0]
.else
    beq     3f
    ldrhmi  lr, [r2, r0]
    bpl     2f
    semitrans_ \semit, r12, lr, r9
2:
    strh    r12,[r2, r0]
3:
.endif
    adds    r0, r0, #2
    bne     5b
    b       90f

0:
    add     lr, lr, r9, lsr #12
    ldr     lr, [r1, lr, lsl #1]
    and     r9, r10,r4, lsr #8
    add     r4, r4, r5
    add     r7, r7, r8
    and     r12,r11,lr, lsr r9
    ldr     r12,[r3, r12, lsl #2]
    and     lr, r7, r6, lsr #(24-10)
    and     r9, r4, r6, lsl #10
    tst     r12,r12
.if \semit < 0
    strhne  r12,[r2, r0]
.else
    beq     3f
    bpl     2f
    ldrh    lr, [r2, r0]
    semitrans_ \semit, r12, lr, r9
    and     lr, r7, r6, lsr #(24-10)
    and     r9, r4, r6, lsl #10
2:
    strh    r12,[r2, r0]
3:
.endif
    adds    r0, r0, #2
    bne     0b
    poly_row_end_m
    .cfi_endproc
.endm

poly_4bpp_rows_asm_m poly_4bp_rows_std_asm, -1
poly_4bpp_rows_asm_m poly_4bp_rows_st0_asm,  0
poly_4bpp_rows_asm_m poly_4bp_rows_st1_asm,  1
poly_4bpp_rows_asm_m poly_4bp_rows_st2_asm,  2
poly_4bpp_rows_asm_m poly_4bp_rows_st3_asm,  3

@ entry: 0 not lit yet, 1 transparent, else colour | 0x10000
FUNCTION(poly_8bp_rows_std_asm): @ (struct *rows)
    .cfi_startproc
    stmfd   sp!, {r0,r4-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    mov     r12,r0
1:
    poly_row_begin_m
    tst     r8, r8
    and     r12,r7, r6, lsr #(24-10)
    and     r9, r6, r4, lsr #10
    add     r11,r1, r12,lsl #1
    bne     10f @ use_vinc

    @ no_vinc:
    ldrb    r12,[r11,r9]
    add     r4, r4, r5
0:
    ldr     lr, [r3, r12, lsl #2]
    and     r9, r6, r4, lsr #10
    mov     r10,r12
    ldrb    r12,[r11,r9]       @ the next pixel
    cmp     lr, #1
    blo     20f
2:
    strhhi  lr, [r2, r0]
    add     r4, r4, r5
    adds    r0, r0, #2
    bne     0b
    b       90f

10: @ use_vinc:
    ldrb    r10,[r11,r9]
    add     r7, r7, r8
    add     r4, r4, r5
    and     r12,r7, r6, lsr #(24-10)
    ldr     lr, [r3, r10, lsl #2]
    and     r9, r6, r4, lsr #10
    add     r11,r1, r12,lsl #1
    cmp     lr, #1
    blo     20f
3:
    strhhi  lr, [r2, r0]
    adds    r0, r0, #2
    bne     10b
    b       90f

20: @ light the entry of texel r10
    ldr     lr, [sp]
    stmfd   sp!, {r0-r2,r4,r5,r11}
    ldr     r11,[lr, #0x4c]    @ light
    ldr     lr, [lr, #0x48]    @ clut
    add     lr, lr, r10,lsl #1
    ldrsh   lr, [lr]
    uxtb16  r4, r11            @ blue | red
    uxtb16  r5, r11,ror #24    @ green in top halfword
    and     r0, lr, #0x001f
    and     r1, lr, #0x03e0
    and     r2, lr, #0x7c00
    smulbb  r0, r0, r4
    smulbt  r1, r1, r5
    smulbt  r2, r2, r4
    tst     lr, lr
    usat    r0, #5, r0, asr #7
    usat    r1, #5, r1, asr #12
    usat    r2, #5, r2, asr #17
    orrne   r0, r0, #0x10000
    orreq   r0, r0, #1
    orrmi   r0, r0, #0x8000
    orr     r0, r0, r1, lsl #5
    orr     lr, r0, r2, lsl #10
    ldmfd   sp!, {r0-r2,r4,r5,r11}
    str     lr, [r3, r10, lsl #2]
    tst     r8, r8
    bne     21f
    cmp     lr, #1
    b       2b
21:
    cmp     lr, #1
    b       3b
    poly_row_end_m
    .cfi_endproc

@ Unlit 8bpp reads the CLUT itself: in r3 instead of the entries.
FUNCTION(poly_8bp_l0_rows_std_asm): @ (struct *rows)
    .cfi_startproc
    stmfd   sp!, {r0,r4-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    mov     r12,r0
1:
    poly_row_begin_m
    and     r10,r7, r6, lsr #(24-10)
    and     r9, r6, r4, lsr #10
    add     r11,r1, r10,lsl #1
    tst     r8, r8
    ldrb    r12,[r11,r9]
    add     r4, r4, r5
    add     r7, r7, r8
    add     r12,r12,r12
    bne     10f @ use_vinc
0:
    ldrh    lr, [r3, r12]
    and     r9, r6, r4, lsr #10
    add     r4, r4, r5
    ldrb    r12,[r11,r9]       @ the next pixel
    tst     lr, lr
    strhne  lr, [r2, r0]
    add     r12,r12,r12
    adds    r0, r0, #2
    bne     0b
    b       90f

10: @ use_vinc:
    ldrh    lr, [r3, r12]
    and     r10,r7, r6, lsr #(24-10)
    and     r9, r6, r4, lsr #10
    add     r11,r1, r10,lsl #1
    tst     lr, lr
    ldrb    r12,[r11,r9]       @ the next pixel
    strhne  lr, [r2, r0]
    add     r4, r4, r5
    add     r7, r7, r8
    add     r12,r12,r12
    adds    r0, r0, #2
    bne     10b
    poly_row_end_m
    .cfi_endproc

@ The same for Gouraud light. More fields of the struct:
@         50 r, g, b    advanced here, 0x200 added
@         5c dr3, dg3, db3, dr4, dg4, db4, -, gr16_inc, b16_inc | 0xffff0000
@ The pixel count sits above b16, so the colour step counts down as well.
@ 4bpp reads the CLUT split ahead into pairs of g << 16 | r, mask << 31 | visible << 16 | b.
@ r0: dst          r6 : mask_v00u (u mask << 10 when v is constant)
@ r1: src_texels   r7 : v         | gr16_inc
@ r2: count|b16    r8 : v_inc     | b16_inc
@ r3: clut         r9 : g16|r16
@ r4: u            r10-r12, lr: scratch
@ r5: u_inc        stack: gr16_inc, b16_inc, struct

@ out: r0: dst-2, r2: count|b16, r3: xa, r6: count, r9: g16|r16, r12: struct
@ textured as well: r4: u, r5: u_inc, r7: v, r8: v_inc
.macro poly_g_row_begin_m tex
    ldmia   r12,{r4-r11}       @ u, x3, x4, v, du3, dx3, dx4, dv3
    add     r8, r8, r4
    add     r9, r9, r5
    add     r10,r10,r6
    add     r11,r11,r7
    stmia   r12,{r8-r11}
    add     lr, r12,#0x50
    mov     r3, r5, asr #18    @ xa
    ldmia   lr, {r0-r2,r8-r10} @ r, g, b, dr3, dg3, db3
    cmp     r3, r6, asr #18
    mvn     r11,r5
    add     r8, r8, r0
    add     r9, r9, r1
    add     r10,r10,r2
    stmia   lr, {r8-r10}
    bge     90f
    ldrd    r8, r9, [r12,#0x38]
    mov     r6, r6, asr #18    @ xb
    add     r11,r11,#1<<18
    cmp     r3, r8
    movlt   r3, r8
    cmp     r6, r9
    movgt   r6, r9
    subs    r6, r6, r3         @ count
    ble     90f
    ldrd    r8, r9, [r12,#0x68]   @ dr4, dg4
    add     r11,r11,r3, lsl #18
    ldr     lr, [r12,#0x70]    @ db4
    mov     r11,r11,lsr #8
    mul     r8, r11,r8
    mul     r9, r11,r9
    mul     lr, r11,lr
.if \tex
    ldr     r5, [r12,#0x28]    @ u_inc
.endif
    add     r0, r0, r8, lsr #10
.if \tex
    ldr     r8, [r12,#0x30]    @ v_inc
.endif
    add     r1, r1, r9, lsr #10
    add     r2, r2, lr, lsr #10
.if \tex
    mul     lr, r5, r11
.endif
    mov     r0, r0, lsr #2
.if \tex
    mul     r11,r8, r11
.endif
    pkhbt   r9, r0, r1, lsl #14
    ldr     r0, [r12,#0x34]    @ dst
    mov     r2, r2, lsr #2
.if \tex
    add     r4, r4, lr, lsr #10
    add     r7, r7, r11,lsr #10
.endif
    pkhbt   r2, r2, r6, lsl #16
    add     r0, r0, r3, lsl #1
.endm

.macro poly_g_row_end_m
90:
    ldr     r12,[sp, #8]
    ldr     r9, [r12,#0x34]    @ dst
    ldr     r10,[r12,#0x40]    @ stride
    ldr     r11,[r12,#0x44]    @ rows
    add     r9, r9, r10
    str     r9, [r12,#0x34]
    subs    r11,r11,#1
    str     r11,[r12,#0x44]
    bne     1b
    add     sp, sp, #12
    ldmfd   sp!, {r4-r11,pc}
.endm

@ in: r4 - u of the texel byte in \rs; out: lr - offset of its CLUT entry
.macro poly_g_index_m bpp rs
.if \bpp == 4
    tst     r4, #1<<10
    moveq   lr, \rs, lsl #3
    movne   lr, \rs, lsr #1
.else
    add     lr, \rs, \rs
.endif
.endm

@ in: lr, r11 - the CLUT entry loaded 3 cycles ago, r10 - b8, r12 - g8|r8
@ transparent texels go to 4f
.macro poly_g_light_m bpp
.if \bpp == 4
    tst     lr, lr
    beq     4f
    smulbb  r10,lr, r10        @ b
    smulbb  lr, r11,r12        @ r
    smultt  r11,r11,r12        @ g
.else
    and     r11,lr, #0x7c00
    tst     lr, lr
    beq     4f
    smulbb  r10,r11,r10        @ b
    and     r11,lr, #0x03e0
    and     lr, lr, #0x001f
    smulbt  r11,r11,r12        @ g
    smulbb  lr, lr, r12        @ r
.endif
.endm

@ one instruction has to separate this from the multiplications
.macro poly_g_store_m bpp semit
.if \bpp == 4
    usat    r10,#5, r10,asr #7
    usat    lr, #5, lr, asr #7
    usat    r11,#5, r11,asr #7
    orrmi   lr, lr, #0x8000
    orr     lr, lr, r10,lsl #10
.else
    usat    r10,#5, r10,asr #17
    usat    r11,#5, r11,asr #12
    usat    lr, #5, lr, asr #7
    orr     r11,r11,r10,lsl #5
    orrmi   lr, lr, #0x8000
.endif
    orr     lr, lr, r11,lsl #5
.if \semit >= 0
    bpl     2f
    ldrh    r11,[r0, #2]
    semitrans_ \semit, lr, r11, r10
2:
.endif
    strh    lr, [r0, #2]!
.endm

.macro poly_g_rows_asm_m name bpp semit
FUNCTION(\name): @ (struct *rows)
    .cfi_startproc
    mov     r2, r0
    ldrd    r0, r1, [r2, #0x78]
    stmfd   sp!, {r0-r2,r4-r11,lr}
    .cfi_def_cfa_offset 4*12
    .cfi_rel_offset lr, 4*11
    mov     r12,r2
1:
    poly_g_row_begin_m 1
    ldr     r1, [r12,#0x20]    @ src
    ldr     r6, [r12,#0x2c]    @ mask
    ldr     r3, [r12,#0x24]    @ clut
    tst     r8, r8
    bne     10f @ use_vinc

    @ no_vinc:
    and     lr, r7, r6, lsr #(24-10)
    ldmia   sp, {r7, r8}       @ gr16_inc, b16_inc
    add     r1, r1, lr, lsl #1
.if \bpp == 4
    mov     r6, r6, lsr #1     @ now selects a byte of the texture row
.endif
    and     r12,r6, r4, lsr #(12-\bpp/4)
0:
    ldrb    lr, [r1, r12]
    uxtb16  r12,r9, ror #8     @ g8|r8
.if \bpp == 4
    tst     r4, #1<<10
    moveq   lr, lr, lsl #3
    uadd16  r9, r9, r7
    movne   lr, lr, lsr #1
    and     lr, lr, #0x78
    add     lr, r3, lr
    add     r4, r4, r5
    ldmia   lr, {r11,lr}
    uxtb    r10,r2, ror #8     @ b8
.else
    uadd16  r9, r9, r7
    add     lr, lr, lr
    uxtb    r10,r2, ror #8     @ b8
    ldrsh   lr, [r3, lr]
    add     r4, r4, r5
.endif
    uadd16  r2, r2, r8
    poly_g_light_m \bpp
    and     r12,r6, r4, lsr #(12-\bpp/4)
    poly_g_store_m \bpp, \semit
3:
    cmp     r2, #1<<16
    bhs     0b
    b       90f
4:
    and     r12,r6, r4, lsr #(12-\bpp/4)
    add     r0, r0, #2
    b       3b

10: @ use_vinc:
    add     lr, r6, #1<<24
    cmp     lr, #0xff
    ldrd    r10,r11,[sp]       @ gr16_inc, b16_inc
    bne     0f @ texture window

    @ Without the mask there is a register to load the next texel into. v is one step
    @ ahead as well, and b with the count one step behind.
    and     lr, r7, #0xff<<10
    and     r12,r4, #0xff<<10
    add     lr, r1, lr, lsl #1
    ldrb    r6, [lr, r12, lsr #(12-\bpp/4)]
    usub16  r2, r2, r11
    add     r7, r7, r8
5:
    poly_g_index_m \bpp, r6
    ldrd    r10,r11,[sp]       @ gr16_inc, b16_inc
    add     r4, r4, r5
    and     r6, r7, #0xff<<10
.if \bpp == 4
    and     lr, lr, #0x78
.endif
    and     r12,r4, #0xff<<10
    add     r6, r1, r6, lsl #1
    add     r6, r6, r12,lsr #(12-\bpp/4)
    uxtb16  r12,r9, ror #8     @ g8|r8
    uadd16  r9, r9, r10
.if \bpp == 4
    add     lr, r3, lr
    uadd16  r2, r2, r11
    ldmia   lr, {r11,lr}
.else
    uadd16  r2, r2, r11
    ldrsh   lr, [r3, lr]
.endif
    ldrb    r6, [r6]           @ the next texel
    uxtb    r10,r2, ror #8     @ b8
    poly_g_light_m \bpp
    add     r7, r7, r8
    poly_g_store_m \bpp, \semit
3:
    cmp     r2, #2<<16
    bhs     5b
    b       90f
4:
    add     r7, r7, r8
    add     r0, r0, #2
    b       3b

0:
    and     lr, r7, r6, lsr #(24-10)
    and     r12,r4, r6, lsl #10
    add     lr, r1, lr, lsl #1
    add     r7, r7, r8
    ldrb    lr, [lr, r12, lsr #(12-\bpp/4)]
    uxtb16  r12,r9, ror #8     @ g8|r8
    uadd16  r9, r9, r10
    uxtb    r10,r2, ror #8     @ b8
    poly_g_index_m \bpp, lr
    uadd16  r2, r2, r11
.if \bpp == 4
    and     lr, lr, #0x78
    add     lr, r3, lr
    add     r4, r4, r5
    ldmia   lr, {r11,lr}
.else
    ldrsh   lr, [r3, lr]
    add     r4, r4, r5
.endif
    poly_g_light_m \bpp
    poly_g_store_m \bpp, \semit
3:
    cmp     r2, #1<<16
    ldrd    r10,r11,[sp]       @ gr16_inc, b16_inc
    bhs     0b
    b       90f
4:
    add     r0, r0, #2
    b       3b
    poly_g_row_end_m
    .cfi_endproc
.endm

poly_g_rows_asm_m poly_4bp_g_rows_std_asm, 4, -1
poly_g_rows_asm_m poly_4bp_g_rows_st0_asm, 4,  0
poly_g_rows_asm_m poly_4bp_g_rows_st1_asm, 4,  1
poly_g_rows_asm_m poly_4bp_g_rows_st2_asm, 4,  2
poly_g_rows_asm_m poly_4bp_g_rows_st3_asm, 4,  3
poly_g_rows_asm_m poly_8bp_g_rows_std_asm, 8, -1

@ Untextured. Short spans are common, and the pairs take long to set up.
FUNCTION(poly_utx_g_rows_std_asm): @ (struct *rows)
    .cfi_startproc
    mov     r2, r0
    ldrd    r0, r1, [r2, #0x78]
    stmfd   sp!, {r0-r2,r4-r11,lr}
    .cfi_def_cfa_offset 4*12
    .cfi_rel_offset lr, 4*11
    mov     r12,r2
1:
    poly_g_row_begin_m 0
    ldmia   sp, {r7, r8}       @ gr16_inc, b16_inc
    cmp     r6, #6
    movhs   r10,r0, lsl #30    @ dst-2: a pair starts here if bit 1 is set
    blo     0f
    cmp     r10,#0
    bmi     3f @ pairs
0: @ one:
    uxth    r12,r9
    mov     lr, r9, lsr #27    @ g
    mov     r12,r12,lsr #11    @ r
    uxth    r10,r2
    orr     r12,r12,lr, lsl #5
    mov     r10,r10,lsr #11    @ b
    uadd16  r9, r9, r7
    orr     r12,r12,r10,lsl #10
    uadd16  r2, r2, r8
    strh    r12,[r0, #2]!
    cmp     r2, #1<<16
    blo     90f
    cmp     r6, #6
    blo     0b
3: @ pairs, once: the rest of the row
    add     r0, r0, #2
    uxth    r1, r9             @ r
    mov     r3, r9, lsr #16    @ g
    uxth    r4, r2             @ b
    mov     r2, r2, lsr #16    @ count
    uxth    r5, r7
    mov     r6, r7, lsr #16
    uxth    r7, r8
    add     r9, r1, r5
    add     r12,r3, r6
    add     lr, r4, r7
    pkhbt   r1, r1, r9, lsl #16   @ r_next | r
    pkhbt   r3, r3, r12,lsl #16
    pkhbt   r4, r4, lr, lsl #16
    mov     r8, #0x1f
    pkhbt   r5, r5, r5, lsl #16
    pkhbt   r6, r6, r6, lsl #16
    pkhbt   r7, r7, r7, lsl #16
    pkhbt   r8, r8, r8, lsl #16   @ 0x001f001f
    uadd16  r5, r5, r5
    uadd16  r6, r6, r6
    uadd16  r7, r7, r7
4:
    and     r9, r8, r1, lsr #11
    and     r12,r8, r3, lsr #11
    and     lr, r8, r4, lsr #11
    uadd16  r1, r1, r5
    uadd16  r3, r3, r6
    uadd16  r4, r4, r7
    orr     r12,r9, r12,lsl #5
    orr     r12,r12,lr ,lsl #10
    subs    r2, r2, #2
    strpl   r12,[r0], #4
    bgt     4b
    strhmi  r12,[r0]
    poly_g_row_end_m
    .cfi_endproc

@ One colour: the whole state of the row loop fits into registers. The colour is in light.
FUNCTION(poly_utx_rows_std_asm): @ (struct *rows)
    .cfi_startproc
    stmfd   sp!, {r0,r4-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    ldmib   r0, {r4, r5}       @ x3, x4
    ldr     r6, [r0, #0x14]    @ dx3
    ldr     r7, [r0, #0x18]    @ dx4
    add     r12,r0, #0x34
    ldmia   r12,{r8-r12}       @ dst, xmin, xmax, stride, rows
    ldr     r2, [r0, #0x4c]
    add     r8, r8, #2
    orr     r2, r2, r2, lsl #16
    mov     r3, r2
1:
    mov     r0, r4, asr #18    @ xa
    mov     r1, r5, asr #18    @ xb
    cmp     r0, r9
    movlt   r0, r9
    cmp     r1, r10
    movgt   r1, r10
    add     r4, r4, r6
    add     r5, r5, r7
    subs    r1, r1, r0
    ble     9f
    add     r0, r8, r0, lsl #1
    tst     r0, #2
    subne   r1, r1, #1
    strhne  r2, [r0], #2
    subs    r1, r1, #8
    blo     3f
2:
    stmia   r0!,{r2, r3}
    subs    r1, r1, #8
    stmia   r0!,{r2, r3}
    bhs     2b
3:
    tst     r1, #4
    stmiane r0!,{r2, r3}
    tst     r1, #2
    strne   r2, [r0], #4
    tst     r1, #1
    strhne  r2, [r0]
9:
    add     r8, r8, r11
    subs    r12,r12,#1
    bne     1b
    ldr     r0, [sp], #4
    sub     r8, r8, #2
    stmib   r0, {r4, r5}
    str     r8, [r0, #0x34]
    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc


@ Untextured with blending, every pixel of it, one or two at a time. msb of p0 (behind) and p1 is 0.
.macro utx_mask_m semit rd
.if \semit == 2
    mov     \rd, #0x8400
    orr     \rd, \rd, #0x0020
.else
    mov     \rd, #0x0420
    orr     \rd, \rd, #0x0001
.endif
.endm

@ mode 3 adds a quarter of the colour
.macro utx_colour_m semit rd
.if \semit == 3
    mov     \rd, \rd, lsr #2
    bic     \rd, \rd, #0x6300
    bic     \rd, \rd, #0x0018
.endif
.endm

.macro utx_blend_m semit p0 p1 m t
.if \semit == 0
    semitrans0p \p0, \p1, \m, \t
.elseif \semit == 2
    usub16  \t,  \p0, \p1
    eor     \p0, \p0, \p1
    uadd16  \t,  \t,  \m
    and     \p0, \p0, \m           @ low_bits
    usub16  \p0, \t,  \p0
    and     \p0, \p0, \m           @ no borrow
    usub16  \t,  \t,  \p0           @ modulo
    sub     \p0, \p0, \p0, lsr #5  @ clamp
    and     \p0, \p0, \t
.else
    semitrans13p \p0, \p1, \m, \t
.endif
.endm

.macro poly_utx_g_rows_asm_m name semit
FUNCTION(\name): @ (struct *rows)
    .cfi_startproc
    mov     r2, r0
    ldrd    r0, r1, [r2, #0x78]
    stmfd   sp!, {r0-r2,r4-r11,lr}
    .cfi_def_cfa_offset 4*12
    .cfi_rel_offset lr, 4*11
    mov     r12,r2
1:
    poly_g_row_begin_m 0
    ldmia   sp, {r7, r8}       @ gr16_inc, b16_inc
    utx_mask_m \semit, r3
0:
    uxth    r12,r9
    mov     lr, r9, lsr #27    @ g
    ldrh    r4, [r0, #2]
    mov     r12,r12,lsr #11    @ r
    uxth    r10,r2
    orr     r12,r12,lr, lsl #5
    mov     r10,r10,lsr #11    @ b
    uadd16  r9, r9, r7
    orr     r12,r12,r10,lsl #10
    bic     r4, r4, #0x8000
    utx_colour_m \semit, r12
    uadd16  r2, r2, r8
    utx_blend_m \semit, r4, r12, r3, lr
    cmp     r2, #1<<16
    strh    r4, [r0, #2]!
    bhs     0b
    poly_g_row_end_m
    .cfi_endproc
.endm

poly_utx_g_rows_asm_m poly_utx_g_rows_st0_asm, 0
poly_utx_g_rows_asm_m poly_utx_g_rows_st1_asm, 1
poly_utx_g_rows_asm_m poly_utx_g_rows_st2_asm, 2
poly_utx_g_rows_asm_m poly_utx_g_rows_st3_asm, 3

.macro poly_utx_rows_asm_m name semit
FUNCTION(\name): @ (struct *rows)
    .cfi_startproc
    stmfd   sp!, {r0,r4-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    ldmib   r0, {r4, r5}       @ x3, x4
    ldr     r6, [r0, #0x14]    @ dx3
    ldr     r7, [r0, #0x18]    @ dx4
    ldr     r2, [r0, #0x4c]
    add     r12,r0, #0x34
    ldmia   r12,{r8-r12}       @ dst, xmin, xmax, stride, rows
    add     r8, r8, #2
    utx_colour_m \semit, r2
    utx_mask_m \semit, r3
    orr     r2, r2, r2, lsl #16
    orr     r3, r3, r3, lsl #16
    str     r12,[sp, #-8]!
    .cfi_adjust_cfa_offset 8
1:
    mov     r0, r4, asr #18    @ xa
    mov     r1, r5, asr #18    @ xb
    cmp     r0, r9
    movlt   r0, r9
    cmp     r1, r10
    movgt   r1, r10
    add     r4, r4, r6
    add     r5, r5, r7
    subs    r1, r1, r0
    ble     9f
    add     r0, r8, r0, lsl #1
    tst     r0, #2
    bne     5f
2:
    subs    r1, r1, #2
    blo     4f
3:
    ldr     lr, [r0]
    subs    r1, r1, #2
    bic     lr, lr, #0x8000
    bic     lr, lr, #0x80000000
    utx_blend_m \semit, lr, r2, r3, r12
    str     lr, [r0], #4
    bhs     3b
4:
    tst     r1, #1
    beq     9f
    mov     r1, #1
5:  @ one, the first or the last
    ldrh    lr, [r0]
    subs    r1, r1, #1
    bic     lr, lr, #0x8000
    utx_blend_m \semit, lr, r2, r3, r12
    strh    lr, [r0], #2
    bne     2b
9:
    ldr     r12,[sp]
    add     r8, r8, r11
    subs    r12,r12,#1
    str     r12,[sp]
    bne     1b
    add     sp, sp, #8
    .cfi_adjust_cfa_offset -8
    ldr     r0, [sp], #4
    sub     r8, r8, #2
    stmib   r0, {r4, r5}
    str     r8, [r0, #0x34]
    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc
.endm

poly_utx_rows_asm_m poly_utx_rows_st0_asm, 0
poly_utx_rows_asm_m poly_utx_rows_st1_asm, 1
poly_utx_rows_asm_m poly_utx_rows_st2_asm, 2
poly_utx_rows_asm_m poly_utx_rows_st3_asm, 3


@ The rows of a triangle's half without those that are not on show ("Pixel skip"): the row loop draws the
@ rows between them, and a skipped row only moves the edges on.
@ struct: 8c vram-2, 94 row loop, 98 runs
FUNCTION(poly_rows_skip_asm): @ (struct *rows)
    .cfi_startproc
    ldr     r1, [r0, #0x34]    @ dst
    ldr     r2, [r0, #0x8c]
    ldr     r3, [r0, #0x98]
    ldr     r12,[r0, #0x44]    @ rows
    sub     r1, r1, r2
    ldrb    r1, [r3, r1, lsr #11]
    cmp     r1, r12
    ldrhs   pc, [r0, #0x94]    @ most halves are too short to have a hidden row
    stmfd   sp!, {r4-r11,lr}
    .cfi_def_cfa_offset 4*9
    .cfi_rel_offset lr, 4*8
    sub     sp, sp, #4
    .cfi_adjust_cfa_offset 4
    mov     r4, r0
    ldr     r5, [r0, #0x44]    @ rows
0:
    ldr     r0, [r4, #0x34]    @ dst
    ldr     r1, [r4, #0x8c]
    ldr     r2, [r4, #0x98]
    sub     r0, r0, r1
    ldrb    r3, [r2, r0, lsr #11]
    cmp     r3, r5
    movhi   r3, r5
    cmp     r3, #0
    beq     1f
    ldr     r12,[r4, #0x94]
    sub     r5, r5, r3
    str     r3, [r4, #0x44]
    mov     r0, r4
    blx     r12
    cmp     r5, #0
    bne     0b
    b       2f
1:
    ldmia   r4, {r0-r3,r6-r9}  @ u, x3, x4, v, du3, dx3, dx4, dv3
    add     r0, r0, r6
    add     r1, r1, r7
    add     r2, r2, r8
    add     r3, r3, r9
    add     r12,r4, #0x50
    stmia   r4, {r0-r3}
    ldmia   r12,{r0-r2,r6-r8}  @ r, g, b, dr3, dg3, db3
    ldr     r9, [r4, #0x34]
    ldr     r10,[r4, #0x40]    @ stride
    add     r0, r0, r6
    add     r1, r1, r7
    add     r2, r2, r8
    add     r9, r9, r10
    stmia   r12,{r0-r2}
    str     r9, [r4, #0x34]
    subs    r5, r5, #1
    bne     0b
2:
    add     sp, sp, #4
    .cfi_adjust_cfa_offset -4
    ldmfd   sp!, {r4-r11,pc}
    .cfi_endproc

@ The next packet of a display list if it is for the renderer as well, the same steps as in
@ gpu_next_packet(), or NULL. Every entry costs 10 cycles, a packet 5 and its length more.
@ chain: rambase, list, len, addr, ld_addr, count, ld_count, cycles
.align 5
FUNCTION(gpu_next_packet_asm): @ (chain *)
    .cfi_startproc
    stmfd   sp!, {r4-r9,lr}
    .cfi_def_cfa_offset 4*7
    .cfi_rel_offset lr, 4*6
    bl      gpu_next_packet
    ldmfd   sp!, {r4-r9,pc}
    .cfi_endproc

@ in: r0: chain; out: r0: the packet or 0, r3: its length in words; changes r1-r9, r12
gpu_next_packet:
    ldmia   r0, {r1-r8}
    sub     r8, r8, r6, lsl #3
    sub     r8, r8, r6, lsl #1
0:
    sub     r3, r1, #32        @ one line ahead: the entries lie at descending addresses
    cmp     r4, r5
    beq     8f
    cmp     r6, r7
    moveq   r5, r4
    moveq   r7, r7, lsl #1
    tst     r4, #0x800000
    bne     8f
    add     r6, r6, #1
    bic     r9, r4, #0x600000
    bic     r9, r9, #3
    ldr     r4, [r1, r9]
    sub     r12,r7, r6
    subs    r12,r12,#2
    blt     2f
1:  @ empty entries, as in skip_empty_entries()
    cmp     r4, r5
    cmpne   r4, #0x200000
    bhs     2f
    bic     r9, r4, #3
    ldr     r4, [r1, r9]
    pld     [r3, r9]
    cmp     r4, r5
    cmpne   r4, #0x200000
    subhs   r12,r12,#1
    bhs     2f
    bic     r9, r4, #3
    ldr     r4, [r1, r9]
    subs    r12,r12,#2
    bge     1b
2:
    add     r12,r12,#2
    movs    r3, r4, lsr #24    @ len
    sub     r6, r7, r12
    bic     r4, r4, #0xff000000
    beq     0b
    add     r2, r1, r9
    ldr     r12,[r2, #4]
    add     r8, r8, r3
    add     r8, r8, #5
    add     r8, r8, r6, lsl #3
    add     r8, r8, r6, lsl #1
    mov     r12,r12,lsr #24
    sub     r1, r12,#0x20
    cmp     r1, #0x60
    bhs     7f
6:
    stmib   r0, {r2-r8}
    add     r0, r2, #4
    bx      lr
7:  @ changes of the drawing area need check_draw_to_display()
    cmp     r12,#0xe1
    cmpne   r12,#0xe2
    cmpne   r12,#0xe6
    beq     6b
8:
    mov     r0, #0
    bx      lr

@ Polygons of kinds drawn lately, also in the packets that follow: only the colours, the CLUT and the
@ corners are new. Returns the first command that renderer_do_cmd_list() has to look at, or the end.
@ polyHot: 0c clutAge, 10 area, 14 settings, 18 page, 1c current, 20 nextKey, 24 next
@ polyAgain: 00 key, 10 triangle, 14 source, 16 cycles
@ run: 00 end of the packet, 04 chain or 0, 08 cycles so far, 0c cycles of the last polygon, 10 its command
FUNCTION(poly_run_asm): @ (run *, const u32 *packet)
    .cfi_startproc
    stmfd   sp!, {r3-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    mov     r10,r0
    ldr     r11,[r0]           @ end
    mov     r4, r1
    ldr     r8, [r1]           @ colour
    ldr     r6, =ESYM(polyHot)
10:
    mov     r5, r8, lsr #24
    and     r7, r5, #4
    mov     r7, r7, lsr #2     @ words from one corner to the next
    bic     r2, r5, #8
    movs    r1, r5, lsl #28    @ carry: Gouraud, negative: a quad
    adc     r7, r7, #1
    add     r1, r7, r7, lsl #1
    addmi   r1, r1, r7
    addcc   r1, r1, #1
    add     r1, r4, r1, lsl #2
    cmp     r1, r11
    bhi     9f
    str     r1, [sp]           @ the command after this one
    tst     r5, #0x10
    beq     1f

    @ Gouraud: are all the colours the same?
    ldr     r1, [r4, r7, lsl #2]
    ldr     r3, =0xf8f8f8
    eor     r1, r1, r8
    tst     r1, r3
    bne     1f
    ldr     r1, [r4, r7, lsl #3]
    eor     r1, r1, r8
    tst     r1, r3
    bne     1f
    tst     r5, #8
    beq     0f
    add     r1, r7, r7, lsl #1
    ldr     r1, [r4, r1, lsl #2]
    eor     r1, r1, r8
    tst     r1, r3
    bne     1f
0:
    orr     r2, r2, #8
    and     r1, r8, r3
    ldr     r3, =0x808080
    teq     r1, r3
    orreq   r2, r2, #0x80      @ unlit: no such key
1:
    tst     r5, #4
    ldreq   r3, [r6, #0x18]
    addne   r3, r4, r7, lsl #2
    ldrneh  r3, [r3, #2*4+2]   @ the texture page is next to the coordinates of the second corner
    movne   r3, r3, lsl #23
    ldr     r12,[r6, #0x14]
    orr     r2, r2, r3
    ldr     r9, =ESYM(polyAgain)
    eor     r3, r2, r2, lsr #1
    eor     r3, r3, r2, lsr #23
    eor     r3, r3, r2, lsr #27
    and     r3, r3, #15
    add     r9, r9, r3, lsl #5
    ldr     r3, [r9]
    ldrb    lr, [r6, #0x10]    @ area
    orr     r2, r2, r12
    cmp     r3, r2
    bne     8f
    cmp     lr, #0
    beq     8f
    and     r3, r5, #0x0c
    cmp     r3, #0x0c
    bne     2f

    @ a textured rectangle in scale becomes a sprite
    add     r1, r4, #4
    ldr     r12,[r1, r7, lsl #2]!   @ x, y of corner 1
    ldr     lr, [r1, r7, lsl #2]    @ 2
    ldr     r3, [r4, #4]            @ 0
    eor     r0, r12,r3
    movs    r0, r0, lsr #16
    eoreq   r0, lr, r3
    moveqs  r0, r0, lsl #16
    bne     2f
    ldrb    r0, [r1, #4]       @ u
    ldrb    r1, [r4, #8]
    sxth    r12,r12
    sxth    r3, r3
    sub     r0, r0, r1
    sub     r12,r12,r3
    sub     r0, r12,r0
    add     r0, r0, #1
    cmp     r0, #2
    bls     8f
2:
    ldr     r12,[r6, #0x1c]
    cmp     r12,r9
    beq     0f
    mov     r0, r9
    bl      ESYM(polyAgainUse)
0:
    ldrb    r12,[r9, #0x14]    @ source
    ldr     r3, =ESYM(polyRows)
    ldr     r1, [r4, #2*4]
    cmp     r12,#4
    mov     r1, r1, lsl #1
    mov     r1, r1, lsr #17    @ place of the CLUT
    bhs     4f
    cmp     r12,#2
    blo     3f

    @ 4bpp, one light
    bic     r2, r8, #0xff000000
    ldrne   r2, =0x808080
    eor     r12,r1, r1, lsr #6
    eor     r12,r12,r2, lsr #3
    eor     r12,r12,r2, lsr #14
    ldr     r0, =ESYM(polyCluts)
    and     r12,r12,#31
    ldr     lr, [r6, #0x0c]
    add     r0, r0, r12,lsl #7
    ldr     r12,[r0, #0x60]
    str     r0, [r3, #0x24]    @ entries
    ldr     r3, [r0, #0x64]
    orr     lr, lr, r1
    cmp     r12,lr
    cmpeq   r3, r2
    beq     6f
    bl      ESYM(polyClutLight)
    b       6f

3:  @ no texture
    and     r0, r8, #0xf8
    and     r1, r8, #0xf800
    and     r2, r8, #0xf80000
    mov     r0, r0, lsr #3
    orr     r0, r0, r1, lsr #6
    orr     r0, r0, r2, lsr #9
    str     r0, [r3, #0x4c]
    b       6f

4:
    bhi     5f
    @ 4bpp, Gouraud
    eor     r12,r1, r1, lsr #6
    ldr     r0, =ESYM(polySplits)
    and     r12,r12,#15
    add     r12,r12,r12,lsl #1
    ldr     lr, [r6, #0x0c]
    add     r0, r0, r12,lsl #6
    str     r0, [r3, #0x24]
    ldr     r12,[r0, #0xa0]
    orr     lr, lr, r1
    cmp     r12,lr
    beq     6f
    bl      ESYM(polyClutSplit)
    b       6f

5:
    cmp     r12,#6
    beq     5f
    @ 8bpp, one light
    mov     r0, r1
    bic     r1, r8, #0xff000000
    bl      ESYM(polyClut8)
    tst     r0, #0xff
    beq     7f
    b       6f
5:  @ 8bpp, the colours of the CLUT itself
    ldr     r2, [r3, #0x8c]    @ vram-2
    add     r2, r2, #2
    add     r1, r2, r1, lsl #5
    str     r1, [r3, #0x24]
6:
    ldr     r8, =ESYM(polyRows)
    ldr     r12,[r9, #0x10]
    mov     r0, r8
    add     r1, r4, #4
    mov     r2, r7
    blx     r12
    tst     r5, #8
    beq     6f
    ldr     r12,[r9, #0x10]
    mov     r0, r8
    add     r1, r4, r7, lsl #2
    add     r1, r1, #4
    mov     r2, r7
    blx     r12
6:
    ldrh    r0, [r9, #0x16]
    ldr     r1, [r10,#8]
    ldr     r4, [sp]
    str     r0, [r10,#0x0c]
    add     r1, r1, r0
    str     r1, [r10,#8]
    cmp     r4, r11
    bne     6f
    str     r5, [r10,#0x10]
    ldr     r0, [r10,#4]
    cmp     r0, #0
    beq     9f
    bl      gpu_next_packet
    cmp     r0, #0
    moveq   r4, r11
    beq     9f
    ldr     r6, =ESYM(polyHot)
    mov     r4, r0
    add     r11,r0, r3, lsl #2
6:
    ldr     r8, [r4]
    mov     r1, r8, lsr #29
    cmp     r1, #1
    beq     10b
    b       9f

7:
    ldr     r2, [r9]
8:
    tst     r2, #0x80
    movne   r9, #0
    mov     r0, #0
    str     r2, [r6, #0x20]
    str     r9, [r6, #0x24]
    str     r0, [r6, #0x1c]
9:
    str     r11,[r10]
    mov     r0, r4
    ldmfd   sp!, {r3-r11,pc}
    .cfi_endproc
    .ltorg

@ One corner of a polygon for the GL rasteriser as six words, at \dst and for a quad's middle corners also
@ at \dst2. r4: the last corner's coordinates in the packet, r5: flat colour | mask of U (Gouraud: 0x808080
@ for the colour), r7: words from one corner to the next, r8: vertices,
@ r9: mask of U << 24, r10: colours so far, r2, r3, lr: page, CLUT and mode
.macro glr_corner_m n tex gouraud dst dst2
    ldr     r0, [sp, #4+4*\n]
.if \n == 0
    add     r4, r4, #4
.else
    add     r4, r4, r7, lsl #2
.endif
.if \gouraud
    ldr     r12,[r4, #-4]
    bic     r12,r12,#0xff000000
    orr     r12,r12,r9
    eor     r1, r12,r5
    orr     r10,r10,r1
.endif
.if \tex
    ldr     r1, [r4, #4]
    pkhbt   r1, r1, r1, lsl #8
    uxtb16  r1, r1
.else
    mov     r1, #0
.endif
.ifc \dst2,no
    add     r11,r8, #24*\dst
    stmia   r11,{r0-r3,r12,lr}
.else
    add     r11,r8, #24*\dst2
    stmia   r11,{r0-r3,r12,lr}
    add     r11,r8, #24*\dst
    stmia   r11,{r0-r3,r12,lr}
.endif
.endm

.macro glr_corners_m tex gouraud
.if \gouraud
    ldr     r5, =0x808080
    orr     r5, r5, r9
.else
    mov     r12,r5
.endif
    glr_corner_m 0, \tex, \gouraud, 0, no
    bmi     1f
    glr_corner_m 1, \tex, \gouraud, 1, no
    glr_corner_m 2, \tex, \gouraud, 2, no
    b       7f
1:
    glr_corner_m 1, \tex, \gouraud, 1, 3
    glr_corner_m 2, \tex, \gouraud, 2, 4
    glr_corner_m 3, \tex, \gouraud, 5, no
    b       7f
.endm

@ Polygons for the GL rasteriser that go on the run of triangles it has open: into its vertices, with no
@ call for each. The rest of it is in glrender.cpp, glrFastOpen() and glrFastSync(). Same arguments,
@ result and run as poly_run_asm().
@ glrFast: 00 next vertex, 04 last place for six, 08 coordinate mask, 0c sign, 10 offset - 0x400, 14 box min,
@ 18 box max, 1c page, 20 CLUT, 24 its width or 0, 28 CLUTs min, 2c max, 30 opaque area left, 34 untextured
@ area left, 38 what it starts from, 3c colours other than 0x808080, 40 four kinds: page, CLUT, mode, flags,
@ 80 for each of 32 pages: its bits, 24, two words of nothing and the kinds
@ run, after what poly_run_asm() has: 14 what goes besides polygons: 1 lines and tiles, 2 sprites, 18 drawing area
FUNCTION(glr_run_asm): @ (run *, const u32 *packet)
    .cfi_startproc
    stmfd   sp!, {r3-r11,lr}
    .cfi_def_cfa_offset 4*10
    .cfi_rel_offset lr, 4*9
    sub     sp, sp, #32
    .cfi_adjust_cfa_offset 32
    str     r0, [sp, #20]
    mov     r4, r1
    ldr     r11,[r0]
    ldr     r6, =ESYM(glrFast)
    str     r11,[sp, #24]
    ldr     r5, [r4]
    mov     r1, r5, lsr #29
    cmp     r1, #1
    bne     80f
10:
    mov     r0, r5, lsr #24
    and     r7, r0, #4
    movs    r1, r0, lsl #28    @ carry: Gouraud, negative: a quad
    mov     r7, r7, lsr #2
    adc     r7, r7, #1         @ words from one corner to the next
    add     r1, r7, r7, lsl #1
    addmi   r1, r1, r7
    addcc   r1, r1, #1
    add     r1, r4, r1, lsl #2
    cmp     r1, r11
    bhi     9f
    str     r1, [sp]           @ the command after this one
    and     r2, r0, #6
    add     r8, r6, r2, lsl #3
    ldr     r9, [r8, #0x4c]    @ flags: 1 allowed, 2 opaque area, 4 untextured area; mask of U
    ldmia   r6, {r2, r3}
    tst     r9, #1
    beq     9f
    cmp     r2, r3
    bhi     9f

    add     r1, r4, #4
    ldr     r2, [r1]           @ corner 0
    ldr     r3, [r1, r7, lsl #2]!
    ldr     r12,[r1, r7, lsl #2]
    tst     r0, #4
    beq     1f
    ldrh    r11,[r1, #6]       @ page
    ldr     lr, [r6, #0x1c]
    eor     r11,r11,lr
    movs    r11,r11,lsl #23
    bne     70f
    tst     r0, #8
    beq     1f
    @ a textured rectangle in scale becomes a sprite
    eor     r10,r2, r3
    movs    r10,r10,lsr #16
    eoreq   r10,r2, r12
    moveqs  r10,r10,lsl #16
    bne     1f
    ldrb    r10,[r1, #4]       @ u
    ldrb    r11,[r4, #8]
    sxth    lr, r3
    sub     r10,r10,r11
    sxth    r11,r2
    sub     lr, lr, r11
    sub     r10,lr, r10
    add     r10,r10,#1
    cmp     r10,#2
    bls     9f
1:
    add     lr, r6, #8
    ldmia   lr, {r10,r11,lr}   @ coordinate mask, sign, offset - 0x400
    str     r0, [sp, #28]
    and     r2, r2, r10
    and     r3, r3, r10
    and     r12,r12,r10
    eor     r2, r2, r11
    eor     r3, r3, r11
    eor     r12,r12,r11
    uadd16  r2, r2, lr
    uadd16  r3, r3, lr
    uadd16  r12,r12,lr
    add     r0, sp, #4
    stmia   r0, {r2, r3, r12}
    tst     r5, #8<<24
    beq     2f
    ldr     r1, [r1, r7, lsl #3]
    and     r1, r1, r10
    eor     r1, r1, r11
    uadd16  r1, r1, lr
    str     r1, [sp, #16]
2:
    ssub16  r0, r2, r3
    sel     r10,r3, r2         @ min
    sel     r11,r2, r3         @ max
    ssub16  r0, r12,r10
    sel     r10,r10,r12
    ssub16  r0, r12,r11
    sel     r11,r12,r11
    beq     2f
    ssub16  r0, r1, r10
    sel     r10,r10,r1
    ssub16  r0, r1, r11
    sel     r11,r1, r11
2:
    usub16  r0, r11,r10
    tst     r0, #0xfe000000    @ 512 lines or 1024 columns: not drawn
    tsteq   r0, #0xfc00
    bne     8f
    tst     r9, #6
    beq     3f

    @ twice the area
    usub16  r2, r2, r12        @ 0 - 2
    usub16  r3, r3, r12        @ 1 - 2
    smulbt  r0, r2, r3
    smulbt  lr, r3, r2
    subs    r0, r0, lr
    rsbmi   r0, r0, #0
    tst     r5, #8<<24
    beq     2f
    usub16  r1, r1, r12        @ 3 - 2
    smulbt  r2, r1, r3
    smulbt  lr, r3, r1
    subs    r2, r2, lr
    rsbmi   r2, r2, #0
    add     r0, r0, r2
2:
    add     lr, r6, #0x30
    ldmia   lr, {r2, r3}
    tst     r9, #2
    subne   r2, r2, r0
    tst     r9, #4
    subne   r3, r3, r0
    orrs    r12,r2, r3
    bmi     8f
    stmia   lr, {r2, r3}
3:
    add     r0, r6, #0x14
    ldmia   r0, {r1, r2}
    ssub16  r3, r10,r1
    sel     r1, r1, r10
    ssub16  r3, r11,r2
    sel     r2, r11,r2
    stmia   r0, {r1, r2}

    ldr     r10,[r6, #0x3c]
    and     r9, r9, #0xff000000
    bic     r5, r5, #0xff000000
    ldr     r0, [sp, #28]
    ldr     r12,=0x808080
    tst     r0, #4
    beq     5f
    ldr     r1, [r6, #0x38]
    str     r1, [r6, #0x34]
    ldrh    r1, [r4, #10]      @ CLUT
    ldr     r2, [r6, #0x20]
    cmp     r1, r2
    beq     4f
    ldr     r3, [r6, #0x24]
    str     r1, [r6, #0x20]
    mov     r2, r1, lsl #17
    mov     r2, r2, lsr #23    @ y
    and     r1, r1, #0x3f
    mov     r1, r1, lsl #4
    orr     r1, r1, r2, lsl #16
    str     r1, [r6, #0x64]
    str     r1, [r6, #0x74]
    cmp     r3, #0
    beq     4f
    add     r3, r3, r1
    add     r11,r6, #0x28
    ldmia   r11,{r2, lr}
    ssub16  r0, r1, r2
    sel     r2, r2, r1
    ssub16  r0, r3, lr
    sel     lr, r3, lr
    stmia   r11,{r2, lr}
    ldr     r0, [sp, #28]
4:
    tst     r0, #1             @ the texels as they are
    movne   r5, r12
    bicne   r0, r0, #0x10
5:
    eor     r1, r5, r12
    orr     r5, r5, r9
    tst     r0, #0x10
    orreq   r10,r10,r1
    add     lr, r8, #0x40
    ldmia   lr, {r2, r3, lr}
    ldr     r8, [r6]
    ands    r1, r0, #0x14
    beq     60f
    cmp     r1, #0x10
    blo     61f
    beq     62f
    movs    r1, r0, lsl #28
    glr_corners_m 1, 1
70: @ another texture page, one this run has met or a new one
    ldrh    r0, [r1, #6]
    mov     r0, r0, lsl #23
    mov     r0, r0, lsr #23
    and     r2, r0, #31
    add     r2, r2, r2, lsl #2
    add     lr, r6, #0x80
    add     lr, lr, r2, lsl #4
    ldmia   lr!,{r2, r3, r9, r10}
    cmp     r2, r0
    bne     71f
    str     r0, [r6, #0x1c]
    mvn     r2, #0
    str     r2, [r6, #0x20]
    str     r3, [r6, #0x24]
    add     r11,r6, #0x40
    ldmia   lr!,{r0, r2, r3, r5, r7-r10}
    stmia   r11!,{r0, r2, r3, r5, r7-r10}
    ldmia   lr, {r0, r2, r3, r5, r7-r10}
    stmia   r11,{r0, r2, r3, r5, r7-r10}
    ldr     r5, [r4]
    ldr     r11,[sp, #24]
    b       10b
71:
    bl      glr_page
    cmp     r0, #0
    beq     9f
    ldr     r5, [r4]
    ldr     r11,[sp, #24]
    ldr     r6, =ESYM(glrFast)
    b       10b

80: @ a rectangle or a line of the page that the open run has; the rare kinds are left to the caller
    sub     r1, r1, #2
    cmp     r1, #1
    bhi     9f
    ldr     r10,[sp, #20]
    mov     r0, r5, lsr #24
    ldr     r12,[r10,#0x14]
    bne     90f
    tst     r0, #4
    moveq   r3, #1
    movne   r3, #2
    tst     r12,r3
    beq     9f
    and     r2, r0, #6
    add     r9, r6, r2, lsl #3
    ldr     r3, [r9, #0x4c]    @ flags
    add     r8, r4, #8
    tst     r0, #4
    addne   r8, r8, #4
    ands    r7, r0, #0x18
    addeq   r8, r8, #4
    cmp     r8, r11
    bhi     9f
    tst     r3, #1
    beq     9f
    str     r8, [sp]
    movs    r7, r7, lsr #3
    bne     1f
    ldr     r12,[r8, #-4]
    ldr     r2, =0x01ff03ff
    and     r12,r12,r2
    movs    r1, r12,lsl #16
    movnes  r1, r12,lsr #16
    beq     9f
    b       2f
1:
    cmp     r7, #2
    movlo   r12,#1
    moveq   r12,#8
    movhi   r12,#16
    orr     r12,r12,r12,lsl #16
2:
    ldmia   r6, {r7, r8, lr}   @ next, last, coordinate mask
    cmp     r7, r8
    bhi     9f
    ldr     r2, [r6, #0x10]
    ldr     r1, [r4, #4]
    uadd16  r1, r1, r2         @ the sum wraps, unlike a polygon's corner
    ldr     r2, [r6, #0x0c]
    and     r1, r1, lr
    usub16  r1, r1, r2         @ left | top
    uadd16  r2, r1, r12        @ right | bottom
    tst     r0, #4
    bne     3f
    tst     r3, #4
    beq     1f
    smulbt  lr, r12,r12
    ldr     r10,[r6, #0x34]
    subs    r10,r10,lr, lsl #1
    bmi     9f
    str     r10,[r6, #0x34]
1:
    ldr     lr, =0x808080
    mov     r8, #0
    mov     r10,#0
    b       5f
3:
    ldrh    lr, [r4, #8]
    and     r8, lr, #255
    mov     r10,lr, lsr #8
    tst     lr, #1             @ glrender.cpp cuts it into columns
    bne     9f
    orr     r8, r8, r10,lsl #16
    uadd16  r10,r8, r12
    sub     lr, r10,#1
    sub     lr, lr, #0x10000
    tst     lr, #0xff00        @ past the end of the page
    tsteq   lr, #0xff000000
    bne     9f
    ldr     lr, [r6, #0x38]
    str     lr, [r6, #0x34]
    ldrh    lr, [r4, #10]      @ CLUT
    ldr     r11,[r6, #0x20]
    cmp     lr, r11
    beq     4f
    str     lr, [r6, #0x20]
    mov     r4, lr, lsl #17
    mov     r4, r4, lsr #23
    and     lr, lr, #0x3f
    mov     lr, lr, lsl #4
    orr     r4, lr, r4, lsl #16
    ldr     lr, [r6, #0x24]
    str     r4, [r6, #0x64]
    str     r4, [r6, #0x74]
    cmp     lr, #0
    beq     4f
    add     lr, lr, r4
    ldr     r11,[r6, #0x28]
    ssub16  r12,r4, r11
    sel     r11,r11,r4
    str     r11,[r6, #0x28]
    ldr     r11,[r6, #0x2c]
    ssub16  r12,lr, r11
    sel     r11,lr, r11
    str     r11,[r6, #0x2c]
4:
    ldr     lr, =0x808080
    tst     r0, #1
    movne   r5, lr
5:
    bic     r5, r5, #0xff000000
    ldr     r12,[r6, #0x3c]
    eor     r11,r5, lr
    orr     r12,r12,r11
    str     r12,[r6, #0x3c]
    and     r3, r3, #0xff000000
    orr     r12,r5, r3
    str     r0, [sp, #28]
    ldr     r11,[r6, #0x14]
    ssub16  lr, r1, r11
    sel     r11,r11,r1
    str     r11,[r6, #0x14]
    ldr     r11,[r6, #0x18]
    ssub16  lr, r2, r11
    sel     r11,r2, r11
    str     r11,[r6, #0x18]
    @ cycles: 8 and half the pixels inside the drawing area
    ldr     r4, [sp, #20]
    mov     r0, #8
    ldr     r3, [r4, #0x18]
    ldr     r11,[r4, #0x1c]
    ssub16  lr, r1, r3
    sel     r3, r1, r3
    ssub16  lr, r2, r11
    sel     r11,r11,r2
    ssub16  r11,r11,r3
    sxth    r3, r11
    cmp     r3, #0
    ble     1f
    movs    r11,r11,asr #16
    movgt   r3, r3, lsr #1
    smlabbgt r0, r3, r11, r0
1:
    str     r0, [sp, #4]
    ldr     r11,[r9, #0x44]
    ldr     lr, [r9, #0x48]
    ldr     r9, [r9, #0x40]
    mov     r3, r1
    mov     r4, r8
    stmia   r7!,{r3, r4, r9, r11, r12, lr}
    pkhbt   r3, r2, r1
    pkhbt   r4, r10,r8
    pkhbt   r5, r1, r2
    pkhbt   r6, r8, r10
    stmia   r7!,{r3, r4, r9, r11, r12, lr}
    stmia   r7!,{r5, r6, r9, r11, r12, lr}
    stmia   r7!,{r3, r4, r9, r11, r12, lr}
    stmia   r7!,{r5, r6, r9, r11, r12, lr}
    ldr     r6, =ESYM(glrFast)
    mov     r3, r2
    mov     r4, r10
    stmia   r7!,{r3, r4, r9, r11, r12, lr}
    str     r7, [r6]
    ldr     r5, [sp, #28]
    ldr     r2, [sp, #4]
    b       75f

90: @ a line: the quad of glrLineQuad() in glrline.h
    tst     r12,#1
    beq     9f
    tst     r0, #8             @ a strip
    bne     9f
    and     r2, r0, #2
    add     r9, r6, r2, lsl #3
    ldr     r3, [r9, #0x4c]
    add     r8, r4, #12
    tst     r0, #0x10
    addne   r8, r8, #4
    cmp     r8, r11
    bhi     9f
    tst     r3, #1
    beq     9f
    str     r8, [sp]
    ldmia   r6, {r7, r10}
    cmp     r7, r10
    bhi     9f
    ldr     r1, [r4, #4]
    ldr     r2, [r8, #-4]
    tst     r0, #0x10
    moveq   r7, r5
    ldrne   r7, [r4, #8]
    add     lr, r6, #8
    ldmia   lr, {r10,r11,lr}
    and     r1, r1, r10
    and     r2, r2, r10
    eor     r1, r1, r11
    eor     r2, r2, r11
    uadd16  r1, r1, lr
    uadd16  r2, r2, lr
    ssub16  r8, r2, r1
    movs    r10,r8, asr #16    @ dy
    mov     lr, r10
    rsbmi   lr, r10,#0
    sxth    r11,r8             @ dx
    movs    r12,r11
    rsbmi   r12,r11,#0
    cmp     r12,#1024
    bhs     9f
    cmp     lr, #512
    bhs     9f
    cmp     r12,lr
    movge   r8, r11
    movge   lr, #1             @ along x
    movlt   r8, r10
    movlt   r12,lr
    movlt   lr, #0
    tst     r3, #4
    beq     1f
    ldr     r10,[r6, #0x34]
    sub     r10,r10,r12,lsl #1
    subs    r10,r10,#2
    bmi     9f
    str     r10,[r6, #0x34]
1:
    cmp     r8, #0
    bge     1f
    mov     r10,r1
    mov     r1, r2
    mov     r2, r10
    mov     r10,r5
    mov     r5, r7
    mov     r7, r10
1:
    str     r0, [sp, #28]
    mov     r10,#1
    str     r10,[r6, #0x3c]
    and     r3, r3, #0xff000000
    bic     r5, r5, #0xff000000
    bic     r7, r7, #0xff000000
    orr     r5, r5, r3
    orr     r7, r7, r3
    orr     r10,r10,r10,lsl #16
    ssub16  r8, r1, r2
    sel     r11,r2, r1
    sel     r12,r1, r2
    uadd16  r12,r12,r10
    ldr     r10,[r6, #0x14]
    ssub16  r8, r11,r10
    sel     r10,r10,r11
    str     r10,[r6, #0x14]
    ldr     r10,[r6, #0x18]
    ssub16  r8, r12,r10
    sel     r10,r12,r10
    str     r10,[r6, #0x18]
    ldr     r10,[r6]
    cmp     lr, #0
    movne   r0, r2
    movne   r3, r1
    movne   r8, r7
    movne   r6, r5
    moveq   r0, r1
    moveq   r3, r2
    moveq   r8, r5
    moveq   r6, r7
    mov     r4, #1
    uadd16  r0, r0, r4
    uadd16  r2, r2, r4
    mov     r4, #0x10000
    uadd16  r3, r3, r4
    uadd16  r2, r2, r4
    mov     r4, #0
    ldr     r11,[r9, #0x44]
    ldr     lr, [r9, #0x48]
    ldr     r9, [r9, #0x40]
    orr     lr, lr, #0x100
    mov     r12,r5
    stmia   r10!,{r1, r4, r9, r11, r12, lr}
    mov     r12,r8
    stmia   r10!,{r0, r4, r9, r11, r12, lr}
    mov     r12,r6
    stmia   r10!,{r3, r4, r9, r11, r12, lr}
    mov     r12,r8
    stmia   r10!,{r0, r4, r9, r11, r12, lr}
    mov     r12,r6
    ldr     r6, =ESYM(glrFast)
    stmia   r10!,{r3, r4, r9, r11, r12, lr}
    mov     r12,r7
    stmia   r10!,{r2, r4, r9, r11, r12, lr}
    str     r10,[r6]
    ldr     r5, [sp, #28]
    mov     r2, #8
    b       75f
    .ltorg

60:
    movs    r1, r0, lsl #28
    glr_corners_m 0, 0
61:
    movs    r1, r0, lsl #28
    glr_corners_m 1, 0
62:
    movs    r1, r0, lsl #28
    glr_corners_m 0, 1
7:
    addpl   r8, r8, #24*3
    addmi   r8, r8, #24*6
    ldr     r5, [sp, #28]
    str     r8, [r6]
    str     r10,[r6, #0x3c]
    and     r0, r5, #0x14
    adr     r1, glr_cycles
    ldr     r2, [r1, r0]
75: @ r2: cycles, r5: the command
    ldr     r10,[sp, #20]
    ldr     r11,[sp, #24]
    ldr     r1, [r10,#8]
    ldr     r4, [sp]
    str     r2, [r10,#0x0c]
    add     r1, r1, r2
    str     r1, [r10,#8]
    cmp     r4, r11
    bne     7f
    str     r5, [r10,#0x10]
    ldr     r0, [r10,#4]
    cmp     r0, #0
    beq     9f
    bl      gpu_next_packet
    cmp     r0, #0
    moveq   r4, r11
    beq     9f
    ldr     r6, =ESYM(glrFast)
    mov     r4, r0
    add     r11,r0, r3, lsl #2
    str     r11,[sp, #24]
7:
    ldr     r5, [r4]
    mov     r1, r5, lsr #29
    cmp     r1, #1
    beq     10b
    bhi     80b
8:
9:
    ldr     r10,[sp, #20]
    ldr     r11,[sp, #24]
    mov     r0, r4
    str     r11,[r10]
    add     sp, sp, #32
    .cfi_adjust_cfa_offset -32
    ldmfd   sp!, {r3-r11,pc}
    .cfi_endproc
    .align 2
glr_cycles:
    .word   23, 113, 0, 0, 167, 248
    .ltorg

@ The first half of a triangle's work for the row loops above: the same numbers as polyRowsTriangle() in
@ gpu_raster_polygon.h, which also takes the triangles cut by the upper or the lower edge of the drawing
@ area. Two coordinates or two vertices share a register, so most steps do the work of two.
@ struct from 0x80: offset, area_max, area_min (y in the top halfword), vram-2, row loop

@ An edge value one row on, times 8: \diff is in halfword \h (b or t) of \pair, r6 - 2^29 / height.
@ A quotient rounds towards 0, so 1 is added below 0. r12: the last constant above
.macro poly_slope_m rd pair h
.ifc \h,t
    and     \rd, r12,\pair, lsr #28
.else
    and     \rd, r12,\pair, lsr #12
.endif
    smlaw\h \rd, r6, \pair, \rd
.endm

@ edgeStep(): the step of an edge in 14.18
.macro poly_edge_m rd pair
    mov     \rd, \pair, lsl #21
    smmul   \rd, \rd, r6
.endm

@ in: r0: struct, r1: x, y word of the first vertex, r2: words from one vertex to the next
@ out: r4, r5: vertices 0 and 1, r7: vertex 2 - 0, r8: vertex 2 - 1 as y << 16 | x, 0 is the upper one;
@ textured: r0, r2, r3: v << 8 | u of the vertices; Gouraud: struct from 0xa0: colours of the vertices
@ 0 | 1 and their differences 2 - 0 | 2 - 1 for r, g and b
.macro poly_vertices_m tex gouraud
    ldr     r4, [r1]
    ldr     r5, [r1, r2, lsl #2]
    add     r3, r2, r2
    ldr     r6, [r1, r3, lsl #2]
    mov     r4, r4, lsl #5         @ y | x | words to the vertex
.if !\gouraud
    adr     r12,poly_consts
    ldrd    r8, r9, [r12]
.endif
    add     r5, r2, r5, lsl #5
    add     r6, r3, r6, lsl #5
    cmp     r4, r5
    movgt   lr, r4
    movgt   r4, r5
    movgt   r5, lr
    cmp     r5, r6
    movgt   lr, r5
    movgt   r5, r6
    movgt   r6, lr
    cmp     r4, r5
    movgt   lr, r4
    movgt   r4, r5
    movgt   r5, lr
    and     r0, r4, #31
    and     r2, r5, #31
    and     r3, r6, #31
.if \gouraud
    sub     r1, r1, #4
    ldr     r7, [r1, r0, lsl #2]
    ldr     r10,[r1, r2, lsl #2]
    ldr     r11,[r1, r3, lsl #2]
    add     r1, r1, #4
.endif
.if \tex
    add     r1, r1, #4
    ldr     r0, [r1, r0, lsl #2]
    ldr     r2, [r1, r2, lsl #2]
    ldr     r3, [r1, r3, lsl #2]
.endif
.if \gouraud
    pkhbt   r1, r10,r7, lsl #16    @ g0, r0 | g1, r1
    pkhtb   r7, r7, r10,asr #16    @ b0 | b1
    pkhbt   r9, r11,r11,lsl #16
    pkhtb   r12,r11,r11,asr #16
    uxtb16  r8, r1                 @ r0 | r1
    uxtb16  r10,r1, ror #8         @ g0 | g1
    uxtb16  r11,r9, ror #8
    uxtb16  r9, r9
    uxtb16  lr, r12
    uxtb16  r12,r7
    ldr     r7, [sp]
    usub16  r9, r9, r8             @ r2 - r0 | r2 - r1
    usub16  r11,r11,r10
    usub16  lr, lr, r12
    add     r7, r7, #0xa0
    stmia   r7, {r8-r12,lr}
    adrl    r12,poly_consts
    ldrd    r8, r9, [r12]
.endif
    and     r4, r8, r4, lsr #5
    and     r5, r8, r5, lsr #5
    and     r6, r8, r6, lsr #5
    eor     r4, r4, r9
    eor     r5, r5, r9
    eor     r6, r6, r9
    usub16  r4, r4, r9
    usub16  r5, r5, r9
    usub16  r6, r6, r9
    ssub16  r1, r5, r4
    sel     lr, r5, r4
    sel     r1, r4, r5
    ssub16  r7, r6, lr
    sel     lr, r6, lr
    ssub16  r7, r6, r1
    sel     r1, r1, r6             @ top | left
    ldr     r12,[sp]
    usub16  lr, lr, r1             @ height | width
    tst     lr, #0xfe000000
    tsteq   lr, #0xfc00
    bne     9f
    movs    r7, lr, lsl #16
    cmpne   lr, #1<<16
    bls     9f
    add     r7, r12,#0x80
    ldmia   r7, {r7, r10, r11}     @ offset, area_max, area_min
    uadd16  r7, r7, r1
    and     r7, r7, r8
    eor     r7, r7, r9
    usub16  r7, r7, r9
    usub16  r1, r7, r1
    uadd16  lr, lr, r7             @ bottom | right
    uadd16  r4, r4, r1
    uadd16  r5, r5, r1
    uadd16  r6, r6, r1
    usub16  r8, r7, r11
    usub16  r9, r10,lr
    usub16  r10,r10,r7
    usub16  r11,lr, r11
    orrs    r8, r8, r9
    bmi     7f @ cut by the upper or the lower edge
    orr     r10,r10,r11
    tst     r10,#0x8000
    bne     9f
    usub16  r7, r6, r4
    usub16  r8, r6, r5
.endm

@ in: lr: twice the area, not 0
@ out: r11: 2^60 / (area << r9) as in polyRecipArea(); r12 is lost, r9 keeps the sign bit
.macro poly_recip_m
    clz     r9, lr
    adrl    r12,poly_seeds-32
    mov     lr, lr, lsl r9
    rsb     r9, r9, #32
    ldrb    r11,[r12,lr, lsr #26]
    orrmi   r9, r9, #1<<31
    mov     lr, lr, lsr #1
    mov     r11,r11,lsl #21
    add     r11,r11,#1<<29
    smmul   r12,lr, r11
    cmp     lr, #1<<30
    mov     r12,r12,lsl #4
    smmls   r11,r11,r12,r11
    smmul   r12,lr, r11
    mov     r12,r12,lsl #4
    smmls   r11,r11,r12,r11
    smull   r12,lr, r11,lr
    mov     r12,r12,lsr #28
    orr     r12,r12,lr, lsl #4
    smmls   r11,r11,r12,r11
    addeq   r11,r11,#1
    add     r11,r11,#1
.endm

@ Colours along the left edge between two vertices: 02, 01 or 12
@ in: r6, r12 as above, r11: struct; r0-r3, r9, r10, lr are lost
.macro poly_colours_m edge
    add     lr, r11,#0xa0
    ldmia   lr, {r0-r3,r9,lr}
.ifc \edge,01
    rsb     r1, r1, r1, asr #16
    rsb     r3, r3, r3, asr #16
    rsb     lr, lr, lr, asr #16
.endif
.ifc \edge,02
    poly_slope_m r10,r1, t
    poly_slope_m r1, r3, t
    poly_slope_m r3, lr, t
.else
    poly_slope_m r10,r1, b
    poly_slope_m r1, r3, b
    poly_slope_m r3, lr, b
.endif
    mov     lr, #1<<9
.ifc \edge,12
    smlabt  r0, r0, r12,lr
    smlabt  r2, r2, r12,lr
    smlabt  r9, r9, r12,lr
.else
    smlatt  r0, r0, r12,lr
    smlatt  r2, r2, r12,lr
    smlatt  r9, r9, r12,lr
.endif
    mov     r10,r10,asr #3
    mov     lr, r3, asr #3
    mov     r3, r9
    mov     r9, r10
    mov     r10,r1, asr #3
    add     r1, r11,#0x50
    stmia   r1, {r0,r2,r3,r9,r10,lr}
.endm

@ Rows of one half, r11: struct
.macro poly_half_m
    ldr     r12,[r11,#0x90]
    mov     r0, r11
    blx     r12
.endm

.macro poly_triangle_m name tex gouraud clipped
FUNCTION(\name): @ (struct *rows, const u32 *v0, u32 stride)
    .cfi_startproc
    stmfd   sp!, {r0-r2,r4-r11,lr}
    .cfi_def_cfa_offset 4*12
    .cfi_rel_offset lr, 4*11
    poly_vertices_m \tex, \gouraud
    smusdx  lr, r8, r7             @ twice the area, negative if the long edge is on the left
.if \tex
    pkhbt   r1, r2, r0, lsl #16
    pkhbt   r3, r3, r3, lsl #16
    uxtb16  r0, r1                 @ u0 | u1
    uxtb16  r1, r1, ror #8         @ v0 | v1
    uxtb16  r2, r3
    uxtb16  r3, r3, ror #8
    cmp     lr, #0
    pkhtb   r10,r8, r7, asr #16    @ heights: 2 - 1 | 2 - 0
    usub16  r2, r2, r0             @ u2 - u0 | u2 - u1
    usub16  r3, r3, r1
    rsbmi   lr, lr, #0
    movmi   r12,#0
    usub16mi r10,r12,r10
    smusd   r6, r2, r10
    smusd   r10,r3, r10
.elseif \gouraud
    cmp     lr, #0
    rsbmi   lr, lr, #0
.endif
.if \tex || \gouraud
    moveq   r9, #0
    moveq   r11,#0
    beq     8f
    poly_recip_m
8:
.else
    mov     r9, lr
    mov     r11,r12
.endif
.if \tex
    mov     r6, r6, lsl #13
    mov     r10,r10,lsl #13
    smmul   r12,r6, r11
    smmul   lr, r10,r11
    mov     r12,r12,asr r9
    mov     lr, lr, asr r9
    add     r6, r12,r6, lsr #31
    ldr     r12,[sp]
    add     lr, lr, r10,lsr #31
    str     r6, [r12,#0x28]        @ du4
    str     lr, [r12,#0x30]        @ dv4
.endif
.if \gouraud
.if \tex
    add     r6, r12,#0xb8
    stmia   r6, {r0-r3}
.else
    ldr     r12,[sp]
.endif
    ldr     r0, [r12,#0xa4]
    pkhtb   r10,r8, r7, asr #16
    ldr     r1, [r12,#0xac]
    tst     r9, r9
    movmi   r6, #0
    ldr     r2, [r12,#0xb4]
    usub16mi r10,r6, r10
    smusd   r0, r0, r10
    smusd   r1, r1, r10
    smusd   r2, r2, r10
    mov     r0, r0, lsl #13
    mov     r1, r1, lsl #13
    mov     r2, r2, lsl #13
    smmul   r3, r0, r11
    smmul   r6, r1, r11
    smmul   r10,r2, r11
    mov     r3, r3, asr r9
    mov     r6, r6, asr r9
    mov     r10,r10,asr r9
    add     r3, r3, r0, lsr #31    @ dr4
    add     r6, r6, r1, lsr #31    @ dg4
    add     r10,r10,r2, lsr #31    @ db4
    mov     r0, r3, asr #2
    mov     r1, r6, asr #2
    mov     r2, r10,asr #2
    str     r3, [r12,#0x68]
    add     r0, r0, r3, lsr #31
    add     r1, r1, r6, lsr #31
    str     r6, [r12,#0x6c]
    add     r2, r2, r10,lsr #31
    pkhbt   r0, r0, r1, lsl #16
    str     r10,[r12,#0x70]
    mvn     r1, #0                 @ counts the pixels down
    pkhbt   r1, r2, r1, lsl #16
    strd    r0, r1, [r12,#0x78]
.if \tex
    add     r6, r12,#0xb8
    ldmia   r6, {r0-r3}
.endif
.endif
.if \tex || \gouraud
    mov     r11,r12
    adrl    r12,poly_consts+8
.else
    adr     r12,poly_consts+8
.endif
    ldmia   r12,{r10,r12}
    mov     lr, r7, asr #16
    ldr     r6, [r10,lr, lsl #2]
    ldr     lr, [r11,#0x8c]        @ vram
    cmp     r9, #0
    mov     r9, r4, asr #16
    add     lr, lr, r9, lsl #11
    str     lr, [r11,#0x34]        @ dst
    bpl     5f

    @ The long edge is on the left.
.if \tex
    poly_slope_m r9, r2, t
    poly_slope_m lr, r3, t
    poly_edge_m r3, r7
    mov     r2, #1<<9
    smlatt  r0, r0, r12,r2         @ u
.if \gouraud
    smlatt  r10,r1, r12,r2         @ v
.else
    smlatt  r6, r1, r12,r2
.endif
    mov     r2, #1<<18
    sub     r2, r2, #256
    add     r1, r2, r4, lsl #18     @ x3
    mov     r2, r9, asr #3
    mov     lr, lr, asr #3
    strd    r0, r1, [r11]
    strd    r2, r3, [r11,#0x10]
.if \gouraud
    str     r10,[r11,#0x0c]
.else
    str     r6, [r11,#0x0c]
.endif
    str     lr, [r11,#0x1c]
.else
    poly_edge_m r3, r7
    mov     r2, #1<<18
    sub     r2, r2, #256
    add     r1, r2, r4, lsl #18
    str     r1, [r11,#0x04]
    str     r3, [r11,#0x14]
.endif
    usub16  r7, r7, r8
.if \gouraud
    poly_colours_m 02
    adrl    r10,poly_consts
    ldr     r10,[r10,#8]
    mov     r2, #1<<18
    sub     r2, r2, #256
    add     r1, r2, r4, lsl #18
.endif
    movs    r9, r7, asr #16
    beq     3f
    ldr     r6, [r10,r9, lsl #2]
    str     r9, [r11,#0x44]        @ rows
    poly_edge_m lr, r7
    str     r1, [r11,#0x08]        @ x4
    str     lr, [r11,#0x18]
    poly_half_m
3:
    movs    r9, r8, asr #16
    beq     9f
    ldr     r6, [r10,r9, lsl #2]
    mov     r2, #1<<18
    poly_edge_m lr, r8
    sub     r2, r2, #256
    str     r9, [r11,#0x44]
    add     r1, r2, r5, lsl #18
    str     lr, [r11,#0x18]
    str     r1, [r11,#0x08]
    b       6f

5:  @ The long edge is on the right.
    poly_edge_m lr, r7
    mov     r9, #1<<18
    sub     r9, r9, #256
    add     r9, r9, r4, lsl #18     @ x4, x3
    str     lr, [r11,#0x18]
    str     r9, [r11,#0x08]
    usub16  r7, r7, r8
.if \tex
    pkhbt   r4, r0, r1, lsl #16    @ v1 | u1
.endif
    movs    lr, r7, asr #16
    beq     4f
    ldr     r6, [r10,lr, lsl #2]
    str     r9, [r11,#0x04]
    str     lr, [r11,#0x44]
    poly_edge_m r9, r7
.if \tex
    mov     r7, #1<<9
    smlatt  r0, r0, r12,r7
    smlatt  r1, r1, r12,r7
    rsb     r7, r2, r2, asr #16    @ u1 - u0
    str     r0, [r11]
    str     r1, [r11,#0x0c]
    rsb     r1, r3, r3, asr #16
    poly_slope_m r0, r7, b
    poly_slope_m lr, r1, b
    pkhbt   r7, r2, r3, lsl #16    @ v2 - v1 | u2 - u1
    mov     r0, r0, asr #3
    mov     lr, lr, asr #3
    str     r0, [r11,#0x10]
    str     lr, [r11,#0x1c]
.endif
    str     r9, [r11,#0x14]
.if \gouraud
    poly_colours_m 01
    adrl    r10,poly_consts
    ldr     r10,[r10,#8]
.endif
    poly_half_m
    movs    r9, r8, asr #16
    beq     9f
.if \tex || \gouraud
    mov     r12,#1<<26
    orr     r12,r12,#8
.endif
    b       2f
4:
.if \tex
    pkhbt   r7, r2, r3, lsl #16
.endif
    mov     r9, r8, asr #16
2:
    ldr     r6, [r10,r9, lsl #2]
    str     r9, [r11,#0x44]
    poly_edge_m r3, r8
.if \tex
    poly_slope_m r2, r7, b
    poly_slope_m lr, r7, t
    mov     r8, #1<<9
    smlabt  r0, r4, r12,r8
    smlatt  r4, r4, r12,r8
    mov     r8, #1<<18
    sub     r8, r8, #256
    add     r1, r8, r5, lsl #18
    mov     r2, r2, asr #3
    mov     lr, lr, asr #3
    strd    r0, r1, [r11]
    strd    r2, r3, [r11,#0x10]
    str     r4, [r11,#0x0c]
    str     lr, [r11,#0x1c]
.else
    mov     r2, #1<<18
    sub     r2, r2, #256
    add     r1, r2, r5, lsl #18
    str     r1, [r11,#0x04]
    str     r3, [r11,#0x14]
.endif
.if \gouraud
    poly_colours_m 12
.endif
6:
    ldr     r12,[r11,#0x90]
    ldmfd   sp!, {r0-r2,r4-r11,lr}
    bx      r12
7:
    ldmfd   sp!, {r0-r2,r4-r11,lr}
    b       ESYM(\clipped)
9:
    ldmfd   sp!, {r0-r2,r4-r11,pc}
    .cfi_endproc
.endm

poly_triangle_m poly_triangle_g_asm, 0, 1, polyRowsCutG
poly_triangle_m poly_triangle_asm, 0, 0, polyRowsCut

.align 5
poly_consts:
    .word   0x07ff07ff, 0x04000400     @ sign extension of two 11-bit coordinates
    .word   ESYM(s_yRecip)
    .word   0x04000008                 @ top: fixed_ONE, bottom: what rounds a negative slope up
poly_seeds:
    .byte   248,233,219,206,193,181,170,159,149,139,130,121,112,104,96,89
    .byte   82,75,68,62,56,50,45,39,34,29,24,19,15,10,6,2

poly_triangle_m poly_triangle_t_asm, 1, 0, polyRowsCutT
poly_triangle_m poly_triangle_gt_asm, 1, 1, polyRowsCutGT

@ Moves the core within its page: 0xC00 lower, booting NFS on the E7 took 9 % longer.
.space 0xC00

#endif // HAVE_ARMV6

#ifdef __ELF__
.section .note.GNU-stack,"",%progbits
#endif
@ vim:filetype=armasm
