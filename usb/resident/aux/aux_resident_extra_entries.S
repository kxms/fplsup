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
    ldr r2, =aux_resident_list_fallback
    ldr ip, =\dispatch
    blx ip
    mov sp, r4
    pop {r4, pc}
.endm
ENTRY aux_resident_list_entry, aux_resident_list_gate, aux_resident_gate_call
ENTRY aux_resident_converter_entry, aux_resident_converter_gate, aux_resident_converter_call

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
FALLBACK aux_resident_list_fallback, aux_resident_list_original
FALLBACK aux_resident_converter_fallback, aux_resident_converter_original

.arm
.p2align 2
.global aux_resident_list_original
.type aux_resident_list_original, %function
aux_resident_list_original:
    add ip, pc, #1
    bx ip
.thumb
    push.w {r4-r9, r11, lr}
    sub sp, #0x144
    str r0, [sp, #0xf4]
    ldr.w pc, .Llist_resume
.p2align 2
.Llist_resume: .word 0xc0189729
.arm
.p2align 2
.global aux_resident_converter_original
.type aux_resident_converter_original, %function
aux_resident_converter_original:
    add ip, pc, #1
    bx ip
.thumb
    push.w {r4-r8, sl, lr}
    mov r5, r0
    mov r4, r1
    ldr.w pc, .Lconverter_resume
.p2align 2
.Lconverter_resume: .word 0xc0149559
.ltorg
