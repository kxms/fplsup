#define FEATURE_ID "HALO"
#define FEATURE_NAME "Halation"
#include "standalone.S"

/* c0424af0: add r0, sp, #8 ; bl c042ea00(jpeg, target size, x). Runs just
 * before the encoder, so grain, which sits in the encoder, is added on top.
 * The kernel keeps d0-d15 across task switches, and nothing here uses others. */
.global fpl_halo_hook
.type fpl_halo_hook, %function
fpl_halo_hook:
    add r0, sp, #8
    push {r0-r5, r12, lr}
    mov r4, sp
    vmrs r5, fpscr
    bic sp, sp, #7
    vpush {d0-d7}
    bl fpl_halo
    vpop {d0-d7}
    vmsr fpscr, r5
    mov sp, r4
    pop {r0-r5, r12, lr}
    ldr lr, 1f
    ldr pc, 2f
1:  .word 0xc0424af8
2:  .word 0xc042ea00

/* void halo_gather(uint32_t *cells, const uint8_t *yuyv, uint32_t units, uint32_t per_cell)
 * Adds up one line: the square of what is above 223 in the red channel, for
 * cells of per_cell units. A unit is 8 pixels; the last cell may be shorter. */
.global halo_gather
.type halo_gather, %function
halo_gather:
    push {r4, lr}
    vpush {d8-d9}
    vmov.i8 d7, #90             /* 1.402 * 64 */
    vmov.i8 d8, #223
    vmov.i8 d9, #0x80
1:  vmov.i32 q2, #0
    mov r4, r3
    cmp r2, r4
    movlo r4, r2
    sub r2, r2, r4
2:  vld2.8 {d0, d1}, [r1]!
    vmov d2, d1
    vtrn.8 d2, d1               /* d1: Cr of each pixel */
    veor d1, d1, d9
    vmull.s8 q1, d1, d7
    vshr.s16 q1, q1, #6
    vaddw.u8 q1, q1, d0
    vqmovun.s16 d2, q1
    vqsub.u8 d2, d2, d8
    vmlal.u8 q2, d2, d2
    subs r4, r4, #1
    bne 2b
    vpaddl.u16 q2, q2
    vpadd.i32 d4, d4, d5
    vpadd.i32 d4, d4, d4
    vld1.32 {d5[0]}, [r0]
    vadd.i32 d4, d4, d5
    vst1.32 {d4[0]}, [r0]!
    cmp r2, #0
    bne 1b
    vpop {d8-d9}
    pop {r4, pc}

/* void halo_apply(uint8_t *yuyv, int32_t from, int32_t to, uint32_t units,
 *                 const int16_t *weights, const struct tint *tint)
 * Red light that runs from one node to the next, in 1/128 levels. Each pixel
 * takes it in proportion to the room its own red channel has left. */
.global halo_apply
.type halo_apply, %function
halo_apply:
    ldr r12, [sp]
    push {r4, lr}
    ldr r4, [sp, #12]
    vpush {d8-d15}
    sub r2, r2, r1
    vdup.16 q4, r1
    vdup.16 q5, r2
    vld1.16 {d12, d13}, [r4]!   /* rounding, spread over the pixels */
    vld1.16 {d6, d7}, [r4]      /* d6: Y, d7: Cb and Cr in turn */
    vmov.i8 d14, #0x80
    vmov.i8 d15, #90
1:  vld1.16 {d2, d3}, [r12]!
    vqrdmulh.s16 q1, q5, q1
    vadd.i16 q1, q1, q4
    vld2.8 {d0, d1}, [r0]
    vmov d4, d1
    vmov d5, d1
    vtrn.8 d4, d5
    veor d5, d5, d14
    vmull.s8 q2, d5, d15
    vshr.s16 q2, q2, #6
    vaddw.u8 q2, q2, d0
    vqmovun.s16 d4, q2
    vmvn d4, d4
    vshll.u8 q2, d4, #7
    vqdmulh.s16 q1, q1, q2
    vqdmulh.s16 q2, q1, d6[0]
    vadd.i16 q2, q2, q6
    vshr.s16 q2, q2, #7
    vaddw.u8 q2, q2, d0
    vqmovun.s16 d0, q2
    vshr.s16 q1, q1, #1
    vpadd.i16 d2, d2, d3
    vmov d3, d2
    vzip.16 d2, d3
    vqdmulh.s16 d2, d2, d7
    vqdmulh.s16 d3, d3, d7
    vadd.i16 q1, q1, q6
    vshr.s16 q1, q1, #7
    vaddw.u8 q1, q1, d1
    vqmovun.s16 d1, q1
    vst2.8 {d0, d1}, [r0]!
    subs r3, r3, #1
    bne 1b
    vpop {d8-d15}
    pop {r4, pc}
