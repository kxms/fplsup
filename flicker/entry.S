#define FEATURE_ID "FLIK"
#define FEATURE_NAME "Flicker and Noise"
#include "standalone.S"

/* c037fd60(frame): runs once per still, before the first develop pass.
 * The kernel keeps d0-d15 across task switches, the C code uses no others. */
.global fpl_still_hook
.type fpl_still_hook, %function
fpl_still_hook:
    push {r0-r5, r12, lr}
    mov r4, sp
    vmrs r5, fpscr
    bic sp, sp, #7
    vpush {d0-d7}
    mov r1, #0
    vmsr fpscr, r1
    bl fpl_still
    vpop {d0-d7}
    vmsr fpscr, r5
    mov sp, r4
    pop {r0-r5, r12, lr}
    push {r4, r8, lr}
    sub sp, sp, #24
    ldr pc, 1f
1:  .word 0xc037fd68

.global fpl_exposure_original
.type fpl_exposure_original, %function
fpl_exposure_original:
    push {r4-r8, r10, r11, lr}
    sub sp, sp, #4
    ldr pc, 1f
1:  .word 0xc0223a70

/* Shutter speed on the display (gui, numerator, denominator, blink), and the
 * status that is shown over live view (display, what changed, status). */
.global fpl_speed_original
.type fpl_speed_original, %function
fpl_speed_original:
    push {r4-r7, r11, lr}
    mov r4, r0
    ldr pc, 1f
1:  .word 0xc05998b8
.global fpl_status_original
.type fpl_status_original, %function
fpl_status_original:
    push {r4-r9, r11, lr}
    sub sp, sp, #180
    ldr pc, 1f
1:  .word 0xc048fbf8

/* Packed pixels, 8 at a time in d0-d15 (the kernel does not save d16-d31).
 * unpack: q0 holds two groups of 4 pixels, first byte first; gives 8 values.
 * pack: the reverse. */
.macro unpack bits
    vrev64.8 q0, q0
    vshl.i64 q1, q0, #(2 * \bits)
    vsri.64 q1, q0, #32
    vshl.i32 q0, q1, #\bits
    vsri.32 q0, q1, #16
    vshr.u16 q0, q0, #(16 - \bits)
.endm
.macro pack bits
    vshr.u32 q1, q0, #16
    vsli.32 q1, q0, #\bits
    vshr.u64 q0, q1, #32
    vsli.64 q0, q1, #(2 * \bits)
    vshl.i64 q0, q0, #(64 - 4 * \bits)
    vrev64.8 q0, q0
.endm

/* void band_lineNN(row, units, gains, constants): v += (v - black) * gain +
 * offset, fading out near white; see band_row_reference. A unit is 8 pixels,
 * 8 units share one pair of gains (even, odd column). The next unit is read
 * before one is written, as whole registers reach one or two bytes too far. */
.macro line_work bits, knee
    unpack \bits
    vsub.i16 q1, q0, q4
    vsub.i16 q2, q5, q0
    vqrdmulh.s16 q1, q1, q3
    vqshl.s16 q2, q2, #(15 - \knee)
    vadd.i16 q1, q1, q7
    vqrdmulh.s16 q1, q1, q2
    vadd.i16 q0, q0, q1
    vmin.s16 q0, q0, q5
    vmax.s16 q0, q0, q6
    pack \bits
.endm
.macro band_line name, bits, knee
.global \name
.type \name, %function
\name:
    push {r4-r6, lr}
    vpush {d8-d15}
    vld1.16 {d8[], d9[]}, [r3]!
    vld1.16 {d10[], d11[]}, [r3]!
    vld1.16 {d14[], d15[]}, [r3]!
    ldrh r5, [r3]
    vmov.i16 q6, #0
    mov r3, #(\bits / 2)
    mov r4, r0
    vld1.8 {d0}, [r4], r3
    vld1.8 {d1}, [r4], r3
1:  vld1.32 {d6[]}, [r2], r5
    mov r6, #8
    vmov d7, d6
2:  pld [r4, #256]
    line_work \bits, \knee
    subs r1, r1, #1
    beq 3f
    vld1.8 {d4}, [r4], r3
    vld1.8 {d5}, [r4], r3
    vst1.8 {d0}, [r0], r3
    vst1.8 {d1}, [r0], r3
    subs r6, r6, #1
    vmov q0, q2
    bne 2b
    b 1b
3:  vst1.8 {d0}, [r0], r3
    vst1.32 {d1[0]}, [r0]!
    vst1.16 {d1[2]}, [r0]!
    .if \bits == 14
    vst1.8 {d1[6]}, [r0]
    .endif
    vpop {d8-d15}
    pop {r4-r6, pc}
.endm
    band_line band_line12, 12, 9
    band_line band_line14, 14, 11

/* uint64_t band_add14(row, units, shifted): adds one number to packed 14-bit
 * pixels, 4 at a time as one 64-bit sum, which is exact as long as every result
 * fits. Of the value returned bits 63, 49, 35 and 21 are set if a pixel is in
 * the top eighth (before adding, or after for a number below 0) or fell below 0.
 * Adding the opposite then restores the row. Eight bytes are written for seven;
 * the last is as it was. A unit is 8 pixels. */
.global band_add14
.type band_add14, %function
band_add14:
    vpush {d8-d11}
    vmov d6, r2, r3
    vmov d7, d6
    vshr.s64 q4, q3, #63
    vand q4, q4, q3                 @ what is below 0 first, what is above after the look
    vsub.i64 q3, q3, q4
    vmov.i32 q5, #0
    mov r2, r0
    mov r3, #7
1:  vld1.8 {d0}, [r0], r3
    vld1.8 {d1}, [r0], r3
    pld [r0, #256]
    vrev64.8 q0, q0
    vadd.i64 q0, q0, q4
    vshl.i64 q1, q0, #1
    vand q1, q1, q0
    vshl.i64 q2, q1, #1
    vand q1, q1, q2
    vadd.i64 q0, q0, q3
    vorr q5, q5, q1
    vrev64.8 q0, q0
    subs r1, r1, #1
    vst1.8 {d0}, [r2], r3
    vst1.8 {d1}, [r2], r3
    bne 1b
    vorr d10, d10, d11
    vmov r0, r1, d10
    vpop {d8-d11}
    bx lr

/* uint32_t band_add12(row, groups, patterns, less): adds a 64-bit pattern to each group
 * of 4 packed 12-bit pixels, or takes it away. Not 0 if a pixel was in the top eighth or fell below 0;
 * the opposite then restores the row. Eight bytes are written for six, the last two as
 * they were. An even number of groups. */
.global band_add12
.type band_add12, %function
band_add12:
    vpush {d8-d11}
    cmp r3, #0
    mvnne r3, #0
    vdup.32 q4, r3                  @ all ones to take away: before the look, so that what fell below 0 is seen
    vmov.i32 q3, #0
    mov r12, r0
    mov r3, #6
1:  vld1.8 {d0}, [r0], r3
    vld1.8 {d1}, [r0], r3
    pld [r0, #256]
    vld1.32 {d2, d3}, [r2]!
    vrev64.8 q0, q0
    veor q1, q1, q4
    vsub.i64 q1, q1, q4
    vand q5, q1, q4
    vbic q1, q1, q4
    vadd.i64 q0, q0, q5
    vshl.i64 q2, q0, #1
    vand q2, q2, q0
    vshl.i64 q5, q2, #1
    vadd.i64 q0, q0, q1
    vand q2, q2, q5
    vrev64.8 q0, q0
    vorr q3, q3, q2
    subs r1, r1, #2
    vst1.8 {d0}, [r12], r3
    vst1.8 {d1}, [r12], r3
    bne 1b
    vorr d6, d6, d7
    vmov r0, r1, d6
    and r0, r0, #0x08000000
    movw r2, #0x0080
    movt r2, #0x8008
    and r1, r1, r2
    orr r0, r0, r1
    vpop {d8-d11}
    bx lr

/* unsigned band_waves(v, end, waves): see band.c. d0-d11 are the waves: c, s,
 * rc, rs, x, y, xx, xy, yy, xz, yz, and z with zz. */
.global band_waves
.type band_waves, %function
band_waves:
    push {r4, lr}
    vpush {d8-d15}
    vldmia r2, {d0-d11}
    movw r12, #0x6b28               @ 1e9: this and more is no value
    movt r12, #0x4e6e
    vmov.f32 d12, #1.0
    mov r4, #0
1:  ldr r3, [r0], #4
    vmul.f32 d14, d0, d2
    cmp r3, r12
    vmul.f32 d15, d1, d2
    bge 2f
    vdup.32 d13, r3
    vmov.32 d12[1], r3
    vadd.f32 d4, d4, d0
    vadd.f32 d5, d5, d1
    vmla.f32 d6, d0, d0
    vmla.f32 d7, d0, d1
    vmla.f32 d8, d1, d1
    vmla.f32 d9, d0, d13
    vmla.f32 d10, d1, d13
    vmla.f32 d11, d12, d13
    add r4, r4, #1
2:  vmls.f32 d14, d1, d3
    cmp r0, r1
    vmla.f32 d15, d0, d3
    vmov d0, d14
    vmov d1, d15
    bne 1b
    vstmia r2, {d0-d11}
    mov r0, r4
    vpop {d8-d15}
    pop {r4, pc}

/* void band_judge(rows, size, unit, out): the sums over the even and the odd
 * columns in rows_find, side by side. rows: a, b, c, d and now. */
.global band_judge
.type band_judge, %function
band_judge:
    push {r4-r6, lr}
    vpush {d8}
    vdup.32 d6, r2
    vldr d7, 3f
    vdup.32 d8, d7[1]
    vmov.i32 q0, #0
    ldm r0, {r4, r5, r6, r12, lr}
    mov r0, #16
1:  vld1.32 {d2}, [r6]!
    vld1.32 {d4}, [r4]!
    vshl.i32 d2, d2, #2
    vld1.32 {d5}, [r5]!
    vsub.i32 d2, d2, d4
    vld1.32 {d4}, [r12]!
    vsub.i32 d2, d2, d5
    vld1.32 {d5}, [lr]!
    vsub.i32 d2, d2, d4
    vld1.32 {d3}, [r1]
    vsub.i32 d2, d2, d5
    vadd.f32 d4, d3, d3
    vcvt.f32.s32 d2, d2
    vadd.f32 d4, d4, d4
    vmul.f32 d2, d2, d6
    vneg.f32 d5, d4
    vmin.f32 d2, d2, d4
    vmul.f32 d4, d3, d3
    vmax.f32 d2, d2, d5
    vrecpe.f32 d5, d4
    vrecps.f32 d4, d4, d5
    vmul.f32 d5, d5, d4
    vmla.f32 d0, d2, d5
    vabs.f32 d2, d2
    vadd.f32 d1, d1, d5
    vsub.f32 d2, d2, d3
    vmla.f32 d3, d2, d7[0]
    vadd.f32 d3, d3, d8
    subs r0, r0, #1
    vst1.32 {d3}, [r1]!
    bne 1b
    vst1.32 {d0, d1}, [r3]
    vpop {d8}
    pop {r4-r6, pc}
.balign 8
3:  .float 0.03125, 0.001

/* void band_takeNN(from, units, apart, out): sums and numbers of clipped
 * pixels in even and odd columns, over units of 8 pixels `apart` bytes apart. */
.macro band_take name, bits, high
.global \name
.type \name, %function
\name:
    vpush {d8-d11}
    movw r12, #\high
    vdup.16 q5, r12
    vmov.i32 q3, #0
    vmov.i16 q4, #0
    mov r12, #(\bits / 2)
    sub r2, r2, r12
1:  vld1.8 {d0}, [r0], r12
    vld1.8 {d1}, [r0], r2
    unpack \bits
    vcge.u16 q1, q0, q5
    vaddw.u16 q3, q3, d0
    vsub.i16 q4, q4, q1
    vaddw.u16 q3, q3, d1
    subs r1, r1, #1
    bne 1b
    vadd.i32 d6, d6, d7
    vaddl.u16 q1, d8, d9
    vadd.i32 d7, d2, d3
    vst1.32 {d6, d7}, [r3]
    vpop {d8-d11}
    bx lr
.endm
    band_take band_take12, 12, 3975
    band_take band_take14, 14, 15900

/* void band_bytes(row, groups, out): 4 pixels of 14 bits are 7 bytes. Adds up
 * each of the 7, and the upper part of those that hold two pixels. An even
 * number of groups, no more than 256. */
.global band_bytes
.type band_bytes, %function
band_bytes:
    vpush {d8, d9}
    adr r3, 3f
    vld1.8 {d8}, [r3]
    vmov d9, d8
    vmov.i16 q1, #0
    vmov.i16 q2, #0
    mov r3, #7
    tst r1, #2                      @ in turns of 4 groups, the first may be half a turn
    addne r1, r1, #2
    bne 2f
1:    vld1.8 {d0}, [r0], r3
    vld1.8 {d1}, [r0], r3
    vaddw.u8 q1, q1, d0
    vshl.u8 q3, q0, q4
    vaddw.u8 q1, q1, d1
    vaddw.u8 q2, q2, d6
    vaddw.u8 q2, q2, d7
2:    vld1.8 {d0}, [r0], r3
    vld1.8 {d1}, [r0], r3
    vaddw.u8 q1, q1, d0
    vshl.u8 q3, q0, q4
    vaddw.u8 q1, q1, d1
    vaddw.u8 q2, q2, d6
    vaddw.u8 q2, q2, d7
    pld [r0, #192]
    subs r1, r1, #4
    bne 1b
    vst1.16 {d2, d3, d4, d5}, [r2]
    vpop {d8, d9}
    bx lr
.balign 8
3:  .byte -8, -2, -8, -4, -8, -6, -8, -8
.balign 4
