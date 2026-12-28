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
 * lines and before the bars are placed. fpl_frame() may draw another frame, then
 * the camera's function ends here. With crop lines on, each bar becomes a
 * strip under its line, one pixel wider on both sides: white edged in black. */
.global fpl_wide_hook           /* bars above and below, from c02fc5a0 */
.type fpl_wide_hook, %function
fpl_wide_hook:
    mov r0, r6                  /* view, ratio, rectangles */
    mov r1, r5
    mov r2, r4
    mov r3, #0
    bl fpl_frame
    cmp r0, #0
    ldrne pc, 3f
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
3:  .word 0xc02fc5c0

.global fpl_tall_hook           /* bars left and right, from c02fc6f0 */
.type fpl_tall_hook, %function
fpl_tall_hook:
    mov r0, r6                  /* view, ratio, rectangles */
    mov r1, r5
    mov r2, r4
    mov r3, #1
    bl fpl_frame
    cmp r0, #0
    ldrne pc, 3f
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
3:  .word 0xc02fc710

/* c05e44d0 reads a page (r1) from the camera's page package when it is opened. */
.global fpl_page_hook
.type fpl_page_hook, %function
fpl_page_hook:
    push {r0-r3, r12, lr}
    mov r0, r1
    bl fpl_page
    pop {r0-r3, r12, lr}
    push {r4-r7, r11, lr}
    sub sp, sp, #24
    mov r2, r0
    ldr pc, 2f
2:  .word 0xc05e44d9

/* c02df1e8 names a picture's ratio by its shape. XPan may not be 21:9's now. */
.global fpl_coarse_hook
.type fpl_coarse_hook, %function
fpl_coarse_hook:
    push {r4, lr}
    mov r4, r0
    bl fpl_coarse
    cmp r0, #0
    popne {r4, pc}
    mov r12, r4
    ldr pc, 2f
2:  .word 0xc02df1f0

/* c0427bbc has chosen the part of the sensor for a photo; r4 is the request, the margins are in the job, r5. */
.global fpl_region_hook
.type fpl_region_hook, %function
fpl_region_hook:
    mov r0, r4
    add r1, r5, #112
    bl fpl_region
    mov r2, #100
    strh r2, [r4, #96]
    ldr pc, 2f
2:  .word 0xc0427bc4

/* c05fe28c is about to unpack the picture at r11, its size at sp+240. In a function's middle, after a call. */
.global fpl_picture_hook
.type fpl_picture_hook, %function
fpl_picture_hook:
    mov r0, r11
    bl fpl_picture
    cmp r0, #0
    movne r11, r0
    ldrne r0, [r0, #4]          /* size without the header */
    addne r0, r0, #32
    ldreq r0, [sp, #240]
    cmp r11, #0
    ldrne pc, 2f
    ldr pc, 3f
2:  .word 0xc05fe295
3:  .word 0xc05fe30f
