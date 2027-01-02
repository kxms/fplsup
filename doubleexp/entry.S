#define FEATURE_ID "DBLX"
#define FEATURE_NAME "Double Exposure"
#include "standalone.S"

/* In c037db08, which encodes the pictures of one shot (r4). The two replaced
 * instructions pass them on. The kernel keeps d0-d15 across task switches,
 * and nothing here uses others. */
.global fpl_shot_hook
.type fpl_shot_hook, %function
fpl_shot_hook:
    push {r0-r3, r5, r6, r12, lr}   /* lr itself is free here */
    mov r5, sp
    vmrs r6, fpscr
    bic sp, sp, #7
    vpush {d0-d7}
    mov r0, r4
    bl fpl_double
    vpop {d0-d7}
    vmsr fpscr, r6
    mov sp, r5
    pop {r0-r3, r5, r6, r12, lr}
    ldr r1, [r4, #0x138]
    mov r0, r2
    ldr pc, 1f
1:  .word 0xc037dc64

/* The stock functions behind the two replaced entries. */
.global fpl_alloc_stock
.type fpl_alloc_stock, %function
fpl_alloc_stock:
    push {r4, r5, r6, r7, r10, r11, lr}
    sub sp, sp, #24
    ldr pc, 1f
1:  .word 0xc001d040
.global fpl_mode_stock
.type fpl_mode_stock, %function
fpl_mode_stock:
    push {r4, r5, lr}
    sub sp, sp, #8
    ldr pc, 1f
1:  .word 0xc001ce90

/* void double_copy(void *to, const void *from, uint32_t blocks): 64 bytes each */
.global double_copy
.type double_copy, %function
double_copy:
1:  vld1.8 {d0-d3}, [r1]!
    pld [r1, #192]
    vld1.8 {d4-d7}, [r1]!
    subs r2, r2, #1
    vst1.8 {d0-d3}, [r0]!
    vst1.8 {d4-d7}, [r0]!
    bne 1b
    bx lr

/* void double_light(uint8_t *yuyv, const uint8_t *first, uint32_t blocks, float k)
 * 8 pixels per block. JPEG values are close to the square root of light, so
 *   Y = k sqrt((Ya^2 + Yb^2) / 2),   C = k (Ya Ca + Yb Cb) / 2 / sqrt((ya^2 + yb^2) / 2)
 * with k = 1 for the mean and sqrt(2) for the sum of the two exposures. Where
 * the sum passes white the colour fades with it, as in a clipped photo. */
.global double_light
.type double_light, %function
double_light:
    vpush {d8-d15}
    vmov.i8 d14, #0x80
    vmov d15, r3, r3
1:  vld2.8 {d0, d1}, [r0]           /* Ya, Ca */
    vld2.8 {d2, d3}, [r1]!          /* Yb, Cb */
    pld [r0, #128]
    pld [r1, #128]
    vmull.u8 q2, d0, d0
    vmull.u8 q3, d2, d2
    vrhadd.u16 q2, q2, q3
    vmovl.u16 q3, d4
    vmovl.u16 q2, d5
    vcvt.f32.u32 q3, q3
    vcvt.f32.u32 q2, q2
    vrsqrte.f32 q4, q3              /* 0 gives 0 * infinity, which converts to 0 */
    vmul.f32 q5, q3, q4
    vrsqrts.f32 q5, q5, q4
    vmul.f32 q4, q4, q5
    vmul.f32 q3, q3, q4
    vrsqrte.f32 q4, q2
    vmul.f32 q5, q2, q4
    vrsqrts.f32 q5, q5, q4
    vmul.f32 q4, q4, q5
    vmul.f32 q2, q2, q4
    vmul.f32 q3, q3, d15[0]
    vmul.f32 q2, q2, d15[0]
    vcvt.u32.f32 q3, q3, #8
    vcvt.u32.f32 q2, q2, #8
    vqrshrn.u32 d6, q3, #8
    vqrshrn.u32 d7, q2, #8          /* q3: Y, up to 361 */

    vrev16.8 d4, d0                 /* the brightness of each pair of pixels */
    vrhadd.u8 d0, d0, d4
    vrev16.8 d4, d2
    vrhadd.u8 d2, d2, d4
    veor d1, d1, d14
    veor d3, d3, d14
    vmovl.u8 q4, d0
    vmovl.s8 q5, d1
    vmul.i16 q4, q4, q5
    vmovl.u8 q5, d2
    vmovl.s8 q6, d3
    vmul.i16 q5, q5, q6
    vhadd.s16 q4, q4, q5
    vmull.u8 q5, d0, d0
    vmull.u8 q6, d2, d2
    vrhadd.u16 q5, q5, q6
    vshr.u32 q5, q5, #16
    vcvt.f32.u32 q5, q5
    vrsqrte.f32 q6, q5
    vmul.f32 q5, q5, q6
    vrsqrts.f32 q5, q5, q6
    vmul.f32 q6, q6, q5
    vmul.f32 q6, q6, d15[0]
    vshl.i32 q5, q4, #16
    vshr.s32 q4, q4, #16
    vcvt.f32.s32 q5, q5, #16
    vcvt.f32.s32 q4, q4
    vmul.f32 q5, q5, q6
    vmul.f32 q4, q4, q6
    vcvt.s32.f32 q5, q5, #8
    vcvt.s32.f32 q4, q4, #8
    vqrshrn.s32 d10, q5, #8
    vqrshrn.s32 d11, q4, #8
    vzip.16 d10, d11
    vqmovn.s16 d10, q5              /* C, signed */

    vmov.i16 q6, #0xff
    vqsub.u16 q6, q3, q6
    vqmovn.u16 d12, q6              /* light above white */
    vrev16.8 d13, d12
    vrhadd.u8 d12, d12, d13
    vshr.u8 d13, d12, #2
    vsub.i8 d12, d12, d13
    vabs.s8 d13, d10
    vqsub.u8 d13, d13, d12
    vshr.s8 d10, d10, #7
    veor d13, d13, d10
    vsub.i8 d13, d13, d10
    vqmovn.u16 d0, q3
    veor d1, d13, d14
    subs r2, r2, #1
    vst2.8 {d0, d1}, [r0]!
    bne 1b
    vpop {d8-d15}
    bx lr

/* void double_lighten(uint8_t *yuyv, const uint8_t *first, uint32_t blocks)
 * The brighter pixel; the color, shared by two pixels, from the brighter pair. */
.global double_lighten
.type double_lighten, %function
double_lighten:
1:  vld2.8 {d0, d1}, [r0]
    vld2.8 {d2, d3}, [r1]!
    pld [r0, #128]
    pld [r1, #128]
    vrev16.8 d4, d0
    vrhadd.u8 d4, d4, d0
    vrev16.8 d5, d2
    vrhadd.u8 d5, d5, d2
    vcgt.u8 d4, d5, d4
    vbit d1, d3, d4
    vmax.u8 d0, d0, d2
    subs r2, r2, #1
    vst2.8 {d0, d1}, [r0]!
    bne 1b
    bx lr
