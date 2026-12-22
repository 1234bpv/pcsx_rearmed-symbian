/*
 * inflate_fast() of zlib 1.3.1 for ARMv6.
 *
 * inffast.c is built beside it with -Dinflate_fast=inflate_fast_c and does the last bytes of the input;
 * inflate() itself copies the matches that begin in its window.
 *
 * This work is licensed under the terms of GNU GPL version 2 or later.
 * See the COPYING file in the top-level directory.
 */

#include "arm_features.h"

/* z_stream */
#define Z_NEXT_IN    0
#define Z_AVAIL_IN   4
#define Z_NEXT_OUT   12
#define Z_AVAIL_OUT  16
#define Z_MSG        24
#define Z_STATE      28
/* struct inflate_state */
#define S_MODE       4
#define S_HOLD       60               /* hold, bits */
#define S_LENGTH     68               /* length, offset */
#define S_LENCODE    80               /* lencode, distcode, lenbits, distbits */
/* inflate_mode */
#define M_TYPE       16191
#define M_MATCH      16204
#define M_BAD        16209

.syntax unified
.text
.align 2

@ r0: hold, r1: bits in it, r2: in, r3: out, r4: lencode, r5: its mask, r6: code (op, bits, val.16),
@ r8: distcode, r9: its mask, r10: last in, r11: end of out; sp -> start of out, state, strm

@ at least 16 bits after it
.macro refill
    cmp      r1, #15
    ldrhls   r7, [r2], #2
    orrls    r0, r0, r7, lsl r1
    addls    r1, r1, #16
.endm

.macro low_bits to n
    mvn      \to, #0
    bic      \to, r0, \to, lsl \n
.endm

@ the bits of the code are used up
.macro drop
    uxtb     r7, r6, ror #8
    lsr      r0, r0, r7
    sub      r1, r1, r7
.endm

@ A pass takes 48 bits at most and begins with 16 or more, so it loads 6 bytes at most.
.macro next_code
    and      r6, r5, r0
    ldr      r6, [r4, r6, lsl #2]
    cmp      r3, r11
    cmpcc    r2, r10
    bcc      0b
    b        9f
.endm

FUNCTION(inflate_fast):               @ r0=strm, r1=start
    ldr      r2, [r0, #Z_AVAIL_IN]
    cmp      r2, #9
    blo      inflate_fast_c
    push     {r0,r4-r11,lr}
    ldr      r3, [r0, #Z_NEXT_OUT]
    ldr      r5, [r0, #Z_AVAIL_OUT]
    ldr      r6, [r0, #Z_STATE]
    ldr      r4, [r0, #Z_NEXT_IN]
    add      r11,r3, r5
    sub      r5, r11,r1
    push     {r5,r6}
    add      r10,r4, r2
    mov      r2, r4
    sub      r10,r10,#5
    sub      r11,r11,#256
    sub      r11,r11,#1
    ldr      r0, [r6, #S_HOLD]        @ less than 8 bits
    ldr      r1, [r6, #S_HOLD+4]
    add      r6, r6, #S_LENCODE
    ldmia    r6, {r4,r8,r9,r12}
    mvn      r7, #0
    mvn      r5, r7, lsl r9
    mvn      r9, r7, lsl r12
    tst      r2, #1
    ldrbne   r7, [r2], #1
    orrne    r0, r0, r7, lsl r1
    addne    r1, r1, #8
    refill
    and      r6, r5, r0
    ldr      r6, [r4, r6, lsl #2]

0:
    drop
    tst      r6, #0xff
    bne      1f
    cmp      r1, #15                  @ a literal, stored within the refill
    ldrhls   r7, [r2], #2
    lsr      r12,r6, #16
    strb     r12,[r3], #1
    orrls    r0, r0, r7, lsl r1
    addls    r1, r1, #16
    next_code

1:
    tst      r6, #16
    beq      5f
    refill
    and      r7, r6, #15
    low_bits r12,r7
    lsr      r0, r0, r7
    sub      r1, r1, r7
    add      r12,r12,r6, lsr #16      @ length
    and      r6, r9, r0
    ldr      r6, [r8, r6, lsl #2]
2:
    drop
    tst      r6, #16
    beq      6f
    refill
    and      r7, r6, #15
    low_bits lr, r7
    lsr      r0, r0, r7
    sub      r1, r1, r7
    ldr      r7, [sp]
    add      r6, lr, r6, lsr #16      @ distance
    sub      lr, r3, r6
    cmp      lr, r7
    blo      7f
    cmp      r6, #1
    beq      4f

    subs     r12,r12,#2
3:                                    @ the source is 2 or more bytes behind
    ldrb     r7, [lr], #1
    ldrb     r6, [lr], #1
    subs     r12,r12,#2
    strb     r7, [r3], #1
    strb     r6, [r3], #1
    bhs      3b
    tst      r12,#1
    ldrbne   r7, [lr]
    strbne   r7, [r3], #1
    refill
    next_code

4:                                    @ a run of 3 or more equal bytes
    ldrb     r7, [lr]
    orr      r7, r7, r7, lsl #8
    orr      r7, r7, r7, lsl #16
    tst      r3, #1
    strbne   r7, [r3], #1
    subne    r12,r12,#1
    tst      r3, #2
    strhne   r7, [r3], #2
    subne    r12,r12,#2
    subs     r12,r12,#4
    blo      42f
41:
    subs     r12,r12,#4
    str      r7, [r3], #4
    bhs      41b
42:
    tst      r12,#2
    strhne   r7, [r3], #2
    tst      r12,#1
    strbne   r7, [r3], #1
    refill
    next_code

5:                                    @ second table of the lengths, 6 bits at most
    tst      r6, #0x60
    bne      8f
    and      r7, r6, #15
    low_bits r12,r7
    add      r12,r12,r6, lsr #16
    ldr      r6, [r4, r12,lsl #2]
    b        0b

6:                                    @ second table of the distances
    tst      r6, #0x40
    ldrne    r12,=msg_distance
    bne      81f
    refill
    and      r7, r6, #15
    low_bits lr, r7
    add      lr, lr, r6, lsr #16
    ldr      r6, [r8, lr, lsl #2]
    b        2b

7:                                    @ it begins in the window
    ldr      lr, [sp, #4]
    str      r12,[lr, #S_LENGTH]
    str      r6, [lr, #S_LENGTH+4]
    ldr      r7, =M_MATCH
    b        82f

8:
    tst      r6, #0x20
    ldrne    r7, =M_TYPE
    bne      82f
    ldr      r12,=msg_length
81:
    ldr      lr, [sp, #8]
    str      r12,[lr, #Z_MSG]
    ldr      r7, =M_BAD
82:
    ldr      lr, [sp, #4]
    str      r7, [lr, #S_MODE]

9:                                    @ the unused bytes go back
    pop      {r5,r6,r12}
    sub      r2, r2, r1, lsr #3
    and      r1, r1, #7
    low_bits r7, r1
    str      r7, [r6, #S_HOLD]
    str      r1, [r6, #S_HOLD+4]
    add      r10,r10,#5
    add      r11,r11,#256
    add      r11,r11,#1
    sub      r10,r10,r2
    sub      r11,r11,r3
    str      r2, [r12,#Z_NEXT_IN]
    str      r10,[r12,#Z_AVAIL_IN]
    str      r3, [r12,#Z_NEXT_OUT]
    str      r11,[r12,#Z_AVAIL_OUT]
    pop      {r4-r11,pc}
    .size    inflate_fast, .-inflate_fast
    .ltorg

msg_distance:
    .asciz   "invalid distance code"
msg_length:
    .asciz   "invalid literal/length code"
    .align   2
