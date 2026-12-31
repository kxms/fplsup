#define FEATURE_ID "CROP"
#define FEATURE_NAME "XPan Crop"
.equ TASK_STACK, 16384          /* it tells the camera of new settings, and that calls whoever listens */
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

/* c05dc068 finds a picture by its name (r1). */
.global fpl_number_hook
.type fpl_number_hook, %function
fpl_number_hook:
    push {r0, r2, r3, lr}
    mov r0, r1
    bl fpl_number
    mov r1, r0
    pop {r0, r2, r3, lr}
    push {r4-r8, r10, r11, lr}
    sub sp, sp, #4
    mov r11, r1
    ldr pc, 2f
2:  .word 0xc05dc071

/* c0436f4c copies the crop zoom, a ratio, for the choice of what the sensor reads: view (r7;
 * 0 live view for photos, 1 and 2 film, 3 on photos), settings (r5). With the frame view on,
 * live view is read as without zoom, and only that. What is wanted (r4) has the photo's size. */
.Lwhole: .word 0
.global fpl_whole_view          /* void fpl_whole_view(uint32_t on) */
.type fpl_whole_view, %function
fpl_whole_view:
    str r0, .Lwhole
    bx lr
.global fpl_plan_hook
.type fpl_plan_hook, %function
fpl_plan_hook:
    mov r0, r4
    bl fpl_plan_size
    ldr r12, [r5, #0x594]
    ldr r6, [r5, #0x598]
    cmp r7, #0
    bne 1f
    ldr lr, .Lwhole
    cmp lr, #0
    movne r12, #100
    movne r6, #100
1:  ldr pc, 2f
2:  .word 0xc0436f54
