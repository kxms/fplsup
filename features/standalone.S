/* Include first in a module's entry.S, after defining FEATURE_ID and
 * FEATURE_NAME. build_standalone.py fills the sizes and appends the trailer. */
.syntax unified
.fpu neon-vfpv4
.ifndef TASK_STACK              /* of the background task; a module that calls deeper sets it before */
.equ TASK_STACK, 8192
.endif
.text
.global fpl_header
fpl_header:
    .ascii "FSB4"
    .word 48, 0, 0, 49
.Lid: .ascii FEATURE_ID
    .word 1, 7, 1, 0, 0, .Lname - fpl_header
.thumb
    bx pc
    nop
.arm
    b fpl_entry
.Lname: .asciz FEATURE_NAME
.balign 4

/* The module's one block of variables. */
.Lstate: .word 0
.global fpl_set_state
.type fpl_set_state, %function
fpl_set_state:
    str r0, .Lstate
    bx lr
.global fpl_state
.type fpl_state, %function
fpl_state:
    ldr r0, .Lstate
    bx lr

/* The compiler asks for these when it clears or copies larger objects. */
.global __aeabi_memclr4
.type __aeabi_memclr4, %function
__aeabi_memclr4:
    mov r2, #0
1:  subs r1, r1, #4
    strge r2, [r0], #4
    bgt 1b
    bxeq lr
    adds r1, r1, #4
2:  strbne r2, [r0], #1
    subsne r1, r1, #1
    bne 2b
    bx lr
.global __aeabi_memcpy4
.type __aeabi_memcpy4, %function
__aeabi_memcpy4:
1:  subs r2, r2, #4
    ldrge r3, [r1], #4
    strge r3, [r0], #4
    bgt 1b
    bxeq lr
    adds r2, r2, #4
2:  ldrbne r3, [r1], #1
    strbne r3, [r0], #1
    subsne r2, r2, #1
    bne 2b
    bx lr

/* int fpl_task_start(void (*)(void *), void *): same recipe as
 * usb/resident/fpl-device-hdr/loader_task.S. */
.global fpl_task_start
.type fpl_task_start, %function
fpl_task_start:
    push {r4, r5, r6, lr}
    mov r6, sp
    bic sp, sp, #7
    sub sp, sp, #32
    mov r4, r1
    mov r1, #0
    str r1, [sp, #0]
    mov r1, #0x41
    str r1, [sp, #4]
    str r0, [sp, #8]
    mov r1, #28
    str r1, [sp, #12]
    mov r1, #TASK_STACK
    str r1, [sp, #16]
    ldr r1, .Lid
    str r1, [sp, #20]
    mov r1, #0
    str r1, [sp, #24]
    str r1, [sp, #28]
    mov r0, sp
    ldr r12, =0xc0016a58
    blx r12
    cmp r0, #1
    blt 1f
    mov r5, r0
    mov r1, r4
    ldr r12, =0xc0016bc0
    blx r12
    cmp r0, #0
    moveq r0, r5
1:  mov sp, r6
    pop {r4, r5, r6, pc}
.ltorg
