#define FEATURE_ID "CROP"
#define FEATURE_NAME "XPan Crop"
.equ TASK_STACK, 16384          /* it tells the camera of new settings, and that calls whoever listens */
#include "standalone.S"

/* c02fc3e8 places the live view frame of the aspect ratio at work: view, rectangles. True: there is one. */
.global fpl_frame_hook
.type fpl_frame_hook, %function
fpl_frame_hook:
    push {r0, r1, r4, lr}
    bl fpl_frame
    cmp r0, #0
    pop {r0, r1, r4, lr}
    movne r0, #1
    bxne lr
    push {r4-r7, lr}
    mov r6, r0
    ldr pc, 2f
2:  .word 0xc02fc3f0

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

/* c03094b0 says where in the view (r1) the grid goes, c0303270 how its diagonals run. Both
 * write the answer to r0. True: done. */
.global fpl_grid_hook
.type fpl_grid_hook, %function
fpl_grid_hook:
    push {r0-r2, lr}
    bl fpl_grid
    cmp r0, #0
    pop {r0-r2, lr}
    bxne lr
    push {r4-r6, lr}
    sub sp, sp, #40
    ldr pc, 2f
2:  .word 0xc03094b8
.global fpl_diagonals_hook
.type fpl_diagonals_hook, %function
fpl_diagonals_hook:
    push {r0-r2, lr}
    bl fpl_diagonals
    cmp r0, #0
    pop {r0-r2, lr}
    bxne lr
    push {r4-r7, r11, lr}
    sub sp, sp, #24
    ldr pc, 2f
2:  .word 0xc0303278

/* c008b190 makes a focus frame (r0) of a column and a row (r2, the caller's own copy). */
.global fpl_point_hook
.type fpl_point_hook, %function
fpl_point_hook:
    push {r0-r2, lr}
    mov r0, r1
    mov r1, r2
    mov r2, lr
    bl fpl_point
    pop {r0-r2, lr}
    push {r4-r6, lr}
    sub sp, sp, #24
    ldr pc, 2f
2:  .word 0xc008b198

/* c0228a70 copies settings (r5) for the autofocus; here the crop zoom, to r3 and r12. */
.global fpl_phase_hook
.type fpl_phase_hook, %function
fpl_phase_hook:
    push {r0-r2, r4}
    mov r0, r5
    bl fpl_phase
    mov r3, r0
    pop {r0-r2, r4}
    ldr r12, [r5, #0x598]
    ldr pc, 2f
2:  .word 0xc0228d30

/* c008abc8 makes the grid of places for focus points: mode, size and the ratio (r3). */
.global fpl_ratio_hook
.type fpl_ratio_hook, %function
fpl_ratio_hook:
    push {r0-r2, lr}
    mov r0, r3
    bl fpl_ratio
    mov r3, r0
    pop {r0-r2, lr}
    push {r4-r7, r10, lr}
    sub sp, sp, #16
    ldr pc, 2f
2:  .word 0xc008abd0

/* c055c980 is one turn of the screen task: new values, then all that is open is worked out and
 * drawn. Our changes to a page come after it, and if there are any it takes another turn. */
.global fpl_round_hook
.type fpl_round_hook, %function
fpl_round_hook:
    push {r0, r1, r4, lr}
    bl 1f
    bl fpl_round
    cmp r0, #0
    ldmne sp, {r0, r1}
    blne 1f
    add sp, sp, #8
    pop {r4, pc}
1:  push {r4-r7, r10, lr}
    mov r6, r0
    ldr pc, 2f
2:  .word 0xc055c988
