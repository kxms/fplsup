#define FEATURE_ID "GRAN"
#define FEATURE_NAME "Film Grain"
#include "standalone.S"

/* c042ea00(jpeg, target size, x): encodes one developed image. The kernel
 * keeps d0-d15 across task switches, and nothing here uses others. */
.global fpl_grain_hook
.type fpl_grain_hook, %function
fpl_grain_hook:
    push {r0-r5, r12, lr}
    mov r1, lr
    mov r4, sp
    vmrs r5, fpscr
    bic sp, sp, #7
    vpush {d0-d7}
    bl fpl_grain
    vpop {d0-d7}
    vmsr fpscr, r5
    mov sp, r4
    pop {r0-r5, r12, lr}
    push {r4-r8, lr}
    sub sp, sp, #60
    ldr pc, 1f
1:  .word 0xc042ea08

/* void grain_row(int8_t *out, uint32_t blocks, uint32_t seed[4], int8_t *lines[3], bool wide)
 * One row of smoothed noise, 16 values per block. White noise (xorshift32 in
 * four lanes) is averaged with its neighbours: 1 2 1 in both directions, wide
 * also with the value two further on. lines[] keep earlier rows; lines[2] is
 * the one two rows back. Nothing repeats, so there are no tiles or seams. */
.global grain_row
.type grain_row, %function
grain_row:
    push {r4-r7, lr}
    ldr r7, [sp, #20]
    vpush {d8-d15}
    ldm r3, {r4, r5, r6}
    vld1.32 {d0, d1}, [r2]
    vmov.i32 q1, #0
    vmov.i32 q2, #0
    vmov.i32 q3, #0
    cmp r7, #0
1:  vshl.i32 q4, q0, #13
    veor q0, q0, q4
    vshr.u32 q4, q0, #17
    veor q0, q0, q4
    vshl.i32 q4, q0, #5
    veor q0, q0, q4
    vext.8 q4, q1, q0, #15
    vmov q1, q0
    vrhadd.s8 q4, q4, q0
    vext.8 q5, q2, q4, #15
    vmov q2, q4
    vrhadd.s8 q5, q5, q4
    beq 2f
    vext.8 q6, q3, q5, #14
    vmov q3, q5
    vhadd.s8 q5, q5, q6
2:  vld1.8 {d12, d13}, [r4]
    vst1.8 {d10, d11}, [r4]!
    vhadd.s8 q5, q5, q6
    vld1.8 {d12, d13}, [r5]
    vst1.8 {d10, d11}, [r5]!
    vrhadd.s8 q5, q5, q6
    beq 3f
    vld1.8 {d12, d13}, [r6]
    vst1.8 {d10, d11}, [r6]!
    vrhadd.s8 q5, q5, q6
3:  vst1.8 {d10, d11}, [r0]!
    sub r1, r1, #1
    teq r1, #0
    beq 4f
    cmp r7, #0
    b 1b
4:  vst1.32 {d0, d1}, [r2]
    vpop {d8-d15}
    pop {r4-r7, pc}

/* void grain_double(int8_t *out, const int8_t *a, const int8_t *b, uint32_t blocks)
 * Twice as wide: the mean of rows a and b, and the means between neighbours. */
.global grain_double
.type grain_double, %function
grain_double:
    vmov.i32 q2, #0
1:  vld1.8 {d0, d1}, [r1]!
    vld1.8 {d2, d3}, [r2]!
    vhadd.s8 q1, q0, q1
    vext.8 q0, q2, q1, #15
    vmov q2, q1
    vrhadd.s8 q0, q0, q1
    vst2.8 {d0, d1, d2, d3}, [r0]!
    subs r3, r3, #1
    bne 1b
    bx lr

/* void grain_add(uint8_t *yuyv, const int8_t *grain, uint32_t blocks, uint32_t strength)
 * Y += grain * strength * Y(255 - Y), so black and white stay clean. */
.global grain_add
.type grain_add, %function
grain_add:
    vpush {d8-d15}
    vdup.16 q6, r3
1:  vld2.8 {d0, d1, d2, d3}, [r0]
    vld1.8 {d14, d15}, [r1]!
    vmvn q2, q0
    vmull.u8 q3, d0, d4
    vmull.u8 q4, d1, d5
    vshrn.i16 d6, q3, #8
    vshrn.i16 d7, q4, #8
    vmull.s8 q4, d6, d14
    vmull.s8 q5, d7, d15
    vqrdmulh.s16 q4, q4, q6
    vqrdmulh.s16 q5, q5, q6
    vqmovn.s16 d8, q4
    vqmovn.s16 d9, q5
    vmov.i8 q2, #0x80
    veor q0, q0, q2
    vqadd.s8 q0, q0, q4
    veor q0, q0, q2
    subs r2, r2, #1
    vst2.8 {d0, d1, d2, d3}, [r0]!
    bne 1b
    vpop {d8-d15}
    bx lr
