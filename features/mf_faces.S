/* The firmware calls features/mf_faces.h comes in at. Include after standalone.S. */
.balign 4
.Lfaces: .word 0
.global fpl_faces_word
.type fpl_faces_word, %function
fpl_faces_word:
    adr r0, .Lfaces
    bx lr
/* c03a5f38, "there is no autofocus now": only where faces are started and stopped
 * is the answer no in manual focus. */
.global fpl_faces_gate
.type fpl_faces_gate, %function
fpl_faces_gate:
    movw r12, #0xfdd8
    movt r12, #0xc039
    cmp lr, r12
    movwne r12, #0xbbd0
    movtne r12, #0xc039
    cmpne lr, r12
    bne 1f
    push {r0, lr}
    bl fpl_faces_wanted
    cmp r0, #0
    pop {r0, lr}
    movne r0, #0
    bxne lr
1:  push {r4, lr}
    mov r4, r0
    ldr pc, 2f
2:  .word 0xc03a5f40
/* c03892a0, once for each message of the recording task. */
.global fpl_faces_turn
.type fpl_faces_turn, %function
fpl_faces_turn:
    push {r0, lr}
    bl fpl_faces_step
    pop {r0, lr}
    push {r4, r5, r6, r8, lr}
    sub sp, sp, #228
    ldr pc, 1f
1:  .word 0xc03892a8
/* c039b818, inside the handler of the focus ring: is AF+MF on? Not in manual focus. */
.global fpl_faces_ring
.type fpl_faces_ring, %function
fpl_faces_ring:
    ldrb r11, [r12, #0x1f4]
    bl fpl_faces_manual
    cmp r0, #0
    movne r11, #0
    mov r0, r4
    ldr pc, 1f
1:  .word 0xc039b820
