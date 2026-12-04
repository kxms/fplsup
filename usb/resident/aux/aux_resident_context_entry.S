.syntax unified
.arch armv7-a
.text
.thumb
.macro ENTRY name, gate, dispatch
.p2align 2
.global \name
.thumb_func
\name:
    push {r4, lr}
    mov r4, sp
    bic ip, r4, #7
    mov sp, ip
    sub sp, #24
    stmia sp, {r0-r3}
    str lr, [sp, #16]
    movs r0, #0
    str r0, [sp, #20]
    ldr r0, =\gate
    mov r1, sp
    ldr ip, =\dispatch
    blx ip
    mov sp, r4
    pop {r4, pc}
.endm
ENTRY aux_resident_context_entry, aux_resident_context_gate, aux_resident_context_call

.macro FALLBACK name, original
.p2align 2
.global \name
.thumb_func
\name:
    mov ip, r0
    ldmia ip, {r0-r3}
    ldr ip, =\original
    bx ip
.endm
FALLBACK aux_resident_context_fallback, aux_resident_context_original
.arm
.p2align 2
.global aux_resident_context_original
.type aux_resident_context_original, %function
aux_resident_context_original:
    add ip, pc, #1
    bx ip
.thumb
    push.w {r4-r11, lr}
    sub sp, #0xa0
    movw r4, #0xadf4
    ldr.w pc, .Lcontext_resume
.p2align 2
.Lcontext_resume: .word 0xc01b4f43
.ltorg
