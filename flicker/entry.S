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

/* void band_rowNN(row, width, constants): v += (v - black) * gain, fading out
 * near white. d6 gain, d7 black, d8 white, d9 cap, d10 zero, d11/d12 byte
 * tables, q7 shifts; d0-d5 work. The kernel does not save d16-d31. */
.macro band_loop name, bits, bytes, knee
.global \name
.type \name, %function
\name:
    vpush {d8-d15}
    vldmia r2, {d6-d10}
    add r2, r2, #40
    vldmia r2!, {d11, d12}
    vldmia r2, {d14, d15}
1:  vld1.8 {d0}, [r0]
    vtbl.8 d2, {d0}, d11
    vtbl.8 d3, {d0}, d12
    vshl.u32 q1, q1, q7
    vshrn.i32 d0, q1, #16
    vshr.u16 d0, d0, #(16 - \bits)
    vsub.i16 d1, d0, d7
    vsub.i16 d2, d8, d0
    vmin.s16 d2, d2, d9
    vmull.s16 q2, d1, d6
    vrshrn.i32 d1, q2, #14
    vmull.s16 q2, d1, d2
    vrshrn.i32 d1, q2, #\knee
    vadd.i16 d0, d0, d1
    vmin.s16 d0, d0, d8
    vmax.s16 d0, d0, d10
    vmovl.u16 q1, d0
    vshr.u64 q2, q1, #32
    vsli.64 q2, q1, #\bits
    vsli.64 d5, d4, #(2 * \bits)
    vshl.i64 d5, d5, #(64 - 4 * \bits)
    vrev64.8 d5, d5
    vst1.32 {d5[0]}, [r0]!
    vst1.16 {d5[2]}, [r0]!
    .if \bytes == 7
    vst1.8 {d5[6]}, [r0]!
    .endif
    subs r1, r1, #4
    bne 1b
    vpop {d8-d15}
    bx lr
.endm
    band_loop band_row12, 12, 6, 9
    band_loop band_row14, 14, 7, 11

/* uint32_t band_sum14(row, width): sum of packed 14-bit pixels. */
.global band_sum14
.type band_sum14, %function
band_sum14:
    vpush {d8-d15}
    adr r2, 3f
    vldmia r2!, {d11, d12}
    vldmia r2, {d14, d15}
    vmov.i32 q3, #0
1:  vld1.8 {d0}, [r0]
    add r0, r0, #7
    vtbl.8 d2, {d0}, d11
    vtbl.8 d3, {d0}, d12
    vshl.u32 q1, q1, q7
    vshr.u32 q1, q1, #18
    vadd.i32 q3, q3, q1
    subs r1, r1, #4
    bne 1b
    vadd.i32 d6, d6, d7
    vpadd.i32 d6, d6, d6
    vmov.32 r0, d6[0]
    vpop {d8-d15}
    bx lr

/* void band_add14(row, width, offset): white stays white. */
.global band_add14
.type band_add14, %function
band_add14:
    vpush {d8-d15}
    adr r3, 3f
    vldmia r3!, {d11, d12}
    vldmia r3, {d14, d15}
    vdup.16 d7, r2
    movw r3, #16383
    vdup.16 d8, r3
    vmov.i16 d10, #0
1:  vld1.8 {d0}, [r0]
    vtbl.8 d2, {d0}, d11
    vtbl.8 d3, {d0}, d12
    vshl.u32 q1, q1, q7
    vshrn.i32 d0, q1, #16
    vshr.u16 d0, d0, #2
    vceq.i16 d1, d0, d8
    vadd.i16 d0, d0, d7
    vmin.s16 d0, d0, d8
    vmax.s16 d0, d0, d10
    vbit d0, d8, d1
    vmovl.u16 q1, d0
    vshr.u64 q2, q1, #32
    vsli.64 q2, q1, #14
    vsli.64 d5, d4, #28
    vshl.i64 d5, d5, #8
    vrev64.8 d5, d5
    vst1.32 {d5[0]}, [r0]!
    vst1.16 {d5[2]}, [r0]!
    vst1.8 {d5[6]}, [r0]!
    subs r1, r1, #4
    bne 1b
    vpop {d8-d15}
    bx lr
.balign 8
3:  .word 0xff000102, 0xff010203, 0xff030405, 0xffff0506, 8, 14, 12, 18
.balign 4
