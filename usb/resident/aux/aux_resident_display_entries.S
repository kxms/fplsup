.syntax unified
.arch armv7-a
.text
.arm
.macro DISPLAY_ENTRY name, gate, dispatch
.p2align 2
.global \name
\name:
    push {r4, lr}
    mov r4, sp
    bic ip, r4, #7
    mov sp, ip
    sub sp, #24
    stmia sp, {r0-r3}
    str lr, [sp, #16]
    mov r0, #0
    str r0, [sp, #20]
    ldr r0, =\gate
    mov r1, sp
    ldr ip, =\dispatch
    blx ip
    mov sp, r4
    pop {r4, pc}
.endm
DISPLAY_ENTRY aux_resident_picture_entry, aux_resident_picture_gate, aux_resident_picture_call
DISPLAY_ENTRY aux_resident_touch_entry, aux_resident_touch_gate, aux_resident_touch_call

.arm
.p2align 2
.global aux_resident_gui_entry
.type aux_resident_gui_entry, %function
aux_resident_gui_entry:
    push {r0-r12, lr}
    mrs r4, apsr
    push {r4, r5}
    mov r5, sp
    bic sp, sp, #7
    sub sp, sp, #24
    mov r0, #0
    str r0, [sp, #0]
    mov r0, #0
    str r0, [sp, #4]
    str r0, [sp, #8]
    str r0, [sp, #12]
    ldr r0, =0xc05255f0
    str r0, [sp, #16]
    str r0, [sp, #20]
    ldr r0, =aux_resident_gui_gate
    mov r1, sp
    bl aux_resident_gui_call
    mov sp, r5
    pop {r4, r5}
    msr APSR_nzcvqg, r4
    pop {r0-r12, lr}
    mov r1, #0                /* original instruction before DrawMgr wait */
    ldr pc, .Lgui_continue
.size aux_resident_gui_entry, .-aux_resident_gui_entry

.align 2
.Lgui_continue:
    .word 0xc05255f4

.arm
.macro FALLBACK name, original
.arm
.p2align 2
.global \name
.type \name, %function
\name:
    mov ip, r0
    ldmia ip, {r0-r3}
    ldr pc, =\original
.size \name, .-\name
.endm
FALLBACK aux_resident_picture_fallback, aux_resident_picture_original
FALLBACK aux_resident_touch_fallback, aux_resident_touch_original

.arm
.p2align 2
.global aux_resident_picture_original
.type aux_resident_picture_original, %function
aux_resident_picture_original:
    .word 0xe92d48f0, 0xe24dd014
    ldr pc, [pc, #-4]
    .word 0xc02ed148

.p2align 2
.global aux_resident_touch_original
.type aux_resident_touch_original, %function
aux_resident_touch_original:
    .word 0xe92d4030, 0xe1a04000
    ldr pc, [pc, #-4]
    .word 0xc050f410
.ltorg

#ifdef FPL_RESIDENT_NATIVE_ZOOM_LCD
.arm
DISPLAY_ENTRY aux_resident_lcd_entry, aux_resident_picture_gate, aux_resident_lcd_call
FALLBACK aux_resident_lcd_fallback, aux_resident_lcd_original
.thumb
.p2align 2
.global aux_resident_lcd_original
.type aux_resident_lcd_original, %function
.thumb_func
aux_resident_lcd_original:
    push.w {r4-r9, r11, lr}
    sub sp, #0x168
    mov r4, r0
    ldr.w pc, [pc, #0]
    .word 0xc00dbce1
.size aux_resident_lcd_original, .-aux_resident_lcd_original
.arm
#endif
