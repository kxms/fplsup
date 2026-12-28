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
 * strip under its line, one pixel wider on both sides: white edged in black. */
.global fpl_wide_hook           /* bars above and below, from c02fc5a0 */
.type fpl_wide_hook, %function
fpl_wide_hook:
    ldr r12, .Llines
    cmp r12, #0
    beq 1f
    add r12, sp, #16
    ldm r12, {r0-r3}
    subs r1, r1, #1
    movlo r1, #0
    add r3, r3, #2
    add r12, sp, #48
    stm r12, {r0-r3}
    mov r12, sp
    ldm r12, {r0-r3}
    sub r1, r1, #1
    add r3, r3, #2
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
    subs r0, r0, #1
    movlo r0, #0
    add r2, r2, #2
    add r12, sp, #48
    stm r12, {r0-r3}
    mov r12, sp
    ldm r12, {r0-r3}
    sub r0, r0, #1
    add r2, r2, #2
    add r12, sp, #32
    stm r12, {r0-r3}
1:  ldr r0, [r4, #8]
    mov r2, #0
    ldr pc, 2f
2:  .word 0xc02fc6f8

/* c05e4f30 finds a page by its name (r1) before the camera reads it. */
.global fpl_page_hook
.type fpl_page_hook, %function
fpl_page_hook:
    push {r0-r3, r12, lr}
    mov r0, r1
    bl fpl_page
    pop {r0-r3, r12, lr}
    push {r4-r11, lr}
    sub sp, sp, #8
    mov r11, r1
    ldr pc, 2f
2:  .word 0xc05e4f39
