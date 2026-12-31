#define FEATURE_ID "EYEF"
#define FEATURE_NAME "Eye Focus"
#include "standalone.S"
#include "mf_faces.S"
/* Words the camera's own tasks find us by. */
.Llens: .word 0
.Lcross: .word 0
.Lchoice: .word 0
.macro getter name, at
.global \name
.type \name, %function
\name:
    adr r0, \at
    ldr r0, [r0]
    bx lr
.endm
.macro setter name, at
.global \name
.type \name, %function
\name:
    adr r1, \at
    str r0, [r1]
    bx lr
.endm
    getter fpl_cross, .Lcross
    setter fpl_set_cross, .Lcross
    getter fpl_choice, .Lchoice
    setter fpl_set_choice, .Lchoice
/* c04a2d80 puts the enlarged view where its object says: that object is kept. */
.global fpl_lens_word
.type fpl_lens_word, %function
fpl_lens_word:
    adr r0, .Llens
    bx lr
.global fpl_lens_hook
.type fpl_lens_hook, %function
fpl_lens_hook:
    adr r12, .Llens
    str r0, [r12]
    push {r4, r5, r8, lr}
    movw r5, #0x618
    ldr pc, 1f
1:  .word 0xc04a2d88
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
/* c05a6f48, the mark of a face: ours, or the camera's. */
.global fpl_rank_hook
.type fpl_rank_hook, %function
fpl_rank_hook:
    push {r0, r1, r2, lr}
    bl fpl_face_rank
    cmp r0, #0
    addne sp, sp, #12
    popne {pc}
    pop {r0, r1, r2, lr}
    push {r4, r5, r6, r7, r8, r10, r11, lr}
    sub sp, sp, #12
    ldr pc, 1f
1:  .word 0xc05a6f50
/* c0481d20, a direction button in live view: 1 when it was meant for us. */
.global fpl_button_hook
.type fpl_button_hook, %function
fpl_button_hook:
    push {r0, r1, r2, lr}
    bl fpl_button
    cmp r0, #0
    addne sp, sp, #12
    popne {pc}
    pop {r0, r1, r2, lr}
    push {r4, r5, r6, r7, lr}
    sub sp, sp, #8
    ldr pc, 1f
1:  .word 0xc0481d28
.balign 4
