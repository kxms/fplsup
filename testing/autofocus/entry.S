#define FEATURE_ID "AFCF"
#define FEATURE_NAME "AF-C Focus"
#include "standalone.S"

.global fpl_face_original
.type fpl_face_original, %function
fpl_face_original:
    push {r4-r8, lr}
    sub sp, sp, #8
    ldr pc, 1f
1:  .word 0xc02732b0

.global fpl_eye_original
.type fpl_eye_original, %function
fpl_eye_original:
    push {r4-r8, r10, r11, lr}
    sub sp, sp, #12
    ldr pc, 1f
1:  .word 0xc0273338

/* Half-pressed AF-C: every frame, scene check, start of a run, end of a run. */
.global fpl_frame_original
.type fpl_frame_original, %function
fpl_frame_original:
    push {r4-r11, lr}
    sub sp, sp, #4
    ldr pc, 1f
1:  .word 0xc02a4850
.global fpl_scene_original
.type fpl_scene_original, %function
fpl_scene_original:
    push {r4-r8, r10, r11, lr}
    sub sp, sp, #16
    ldr pc, 1f
1:  .word 0xc0287620
.global fpl_focus_original
.type fpl_focus_original, %function
fpl_focus_original:
    push {r4-r11, lr}
    sub sp, sp, #4
    ldr pc, 1f
1:  .word 0xc028a6a8
.global fpl_finish_original
.type fpl_finish_original, %function
fpl_finish_original:
    push {r4, r5, lr}
    sub sp, sp, #28
    ldr pc, 1f
1:  .word 0xc024ec38

/* Focus frame: draw (c02f3760), erase (c02fdc30), layer teardown (c02fdf08). */
.global fpl_draw_original
.type fpl_draw_original, %function
fpl_draw_original:
    push {r4-r11, lr}
    sub sp, sp, #32
    ldr pc, 1f
1:  .word 0xc02f3768
.global fpl_erase_hook
.type fpl_erase_hook, %function
fpl_erase_hook:
    push {r0, r1, r2, lr}
    sub r0, r0, #0x3c
    bl fpl_eye_hide
    pop {r0, r1, r2, lr}
    push {r4, r5, lr}
    sub sp, sp, #8
    ldr pc, 1f
1:  .word 0xc02fdc38
.global fpl_layer_hook
.type fpl_layer_hook, %function
fpl_layer_hook:
    push {r0, r1, r2, lr}
    bl fpl_eye_hide
    pop {r0, r1, r2, lr}
    push {r4, r5, r6, lr}
    sub sp, sp, #8
    ldr pc, 1f
1:  .word 0xc02fdf10
.balign 4
