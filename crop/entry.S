#define FEATURE_ID "CROP"
#define FEATURE_NAME "XPan Crop"
#include "standalone.S"

.Llines: .word 0
.global fpl_show_lines          /* void fpl_show_lines(uint32_t on) */
.type fpl_show_lines, %function
fpl_show_lines:
    str r0, .Llines
    bx lr

/* The live view frame of an aspect ratio is made of two lines (rectangles at
 * sp+16 and sp) and two black bars (sp+48 and sp+32). Both hooks run after the
 * lines and before the bars are placed. With crop lines on, each bar becomes a
 * thin dark edge along the outside of its line. */
.global fpl_wide_hook           /* bars above and below, from c02fc5a0 */
.type fpl_wide_hook, %function
fpl_wide_hook:
    ldr r12, .Llines
    cmp r12, #0
    beq 1f
    add r12, sp, #16
    ldm r12, {r0-r3}
    subs r1, r1, #2
    movlo r1, #0
    add r12, sp, #48
    stm r12, {r0-r3}
    mov r12, sp
    ldm r12, {r0-r3}
    add r1, r1, #2
    add r12, sp, #32
    stm r12, {r0-r3}
1:  ldr r0, [r4, #8]
    mov r2, #0
    ldr pc, 2f
2:  .word 0xc02fc5a8

.global fpl_tall_hook           /* bars left and right, from c02fc6f0 */
.type fpl_tall_hook, %function
fpl_tall_hook:
    ldr r12, .Llines
    cmp r12, #0
    beq 1f
    add r12, sp, #16
    ldm r12, {r0-r3}
    subs r0, r0, #2
    movlo r0, #0
    add r12, sp, #48
    stm r12, {r0-r3}
    mov r12, sp
    ldm r12, {r0-r3}
    add r0, r0, #2
    add r12, sp, #32
    stm r12, {r0-r3}
1:  ldr r0, [r4, #8]
    mov r2, #0
    ldr pc, 2f
2:  .word 0xc02fc6f8
