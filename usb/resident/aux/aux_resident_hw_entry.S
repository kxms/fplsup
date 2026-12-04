.syntax unified
.arch armv7-a
.thumb
.p2align 2
.global aux_resident_hw_entry
.thumb_func
aux_resident_hw_entry:
    push {r4, lr}
    mov r4, sp
    bic ip, r4, #7
    mov sp, ip
    sub sp, #24
    stmia sp, {r0-r3}
    str lr, [sp, #16]
    movs r0, #0
    str r0, [sp, #20]
    ldr r0, =aux_resident_hw_gate
    mov r1, sp
    ldr r2, =aux_resident_hw_fallback
    ldr ip, =aux_resident_gate_call
    blx ip
    mov sp, r4
    pop {r4, pc}

.p2align 2
.global aux_resident_hw_fallback
.thumb_func
aux_resident_hw_fallback:
    mov ip, r0
    ldmia ip, {r0-r3}
    ldr ip, =aux_resident_hw_original
    bx ip

.arm
.p2align 2
.global aux_resident_hw_original
.type aux_resident_hw_original, %function
aux_resident_hw_original:
    add ip, pc, #1
    bx ip
.thumb
    push.w {r4-r11, lr}
    sub sp, #0x148
    mov r4, r0
    ldr.w pc, .Lresume
.p2align 2
.Lresume:
    .word 0xc0194c81
.ltorg
