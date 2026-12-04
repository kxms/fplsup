.syntax unified
.arm
.text
.align 2
.global fpl_lut_color_commit_entry
.type fpl_lut_color_commit_entry, %function

/* Replace the original CMP and BEQ at fp L 3.02's effective-value comparison.
 * The caller saved seven words. Preserve its volatile registers and align
 * the stack before entering C. Take the stock notification path on a LUT transition. */
fpl_lut_color_commit_entry:
    push {r0-r3, r4, r5, r12, lr}
    mov r5, sp
    bic sp, sp, #7
    mov r0, r4
    mov r1, r6
    bl fpl_lut_color_effective
    cmp r0, #0
    cmpeq r10, r6
    mov sp, r5
    pop {r0-r3, r4, r5, r12, lr}
    ldreq pc, .Lunchanged
    ldr pc, .Lchanged
.size fpl_lut_color_commit_entry, .-fpl_lut_color_commit_entry

.align 2
.Lunchanged:
    .word 0xc0073368
.Lchanged:
    .word 0xc0073334

.macro converter name, resume
.global \name
.type \name, %function
\name:
    push {r4, r5, r6, lr}
    sub sp, sp, #4
    ldr pc, 1f
1:  .word \resume
.size \name, .-\name
.endm

converter fpl_lut_stock_from_gui, 0xc06be270
converter fpl_lut_stock_to_gui, 0xc06be2c0

.global fpl_lut_color_from_gui_entry
.type fpl_lut_color_from_gui_entry, %function
fpl_lut_color_from_gui_entry:
    mov r2, lr
    b .Lroute_aligned
.size fpl_lut_color_from_gui_entry, .-fpl_lut_color_from_gui_entry

.global fpl_lut_color_to_gui_entry
.type fpl_lut_color_to_gui_entry, %function
fpl_lut_color_to_gui_entry:
    ldr r12, .Lread_color
    cmp lr, r12
    beq .Lread_aligned
    ldr r12, .Lread_live_color
    cmp lr, r12
    beq .Lread_live
    b fpl_lut_stock_to_gui
.Lread_color: .word 0xc0591880
.Lread_live_color: .word 0xc0599b68
.Lread_live:
    /* fpSup COL-Share cs_stub_ml: LV_ColorMode reserves 16+ for tint icons. */
    push {r4, lr}
    bl fpl_lut_stock_to_gui
    cmp r0, #16
    movhs r0, #15
    pop {r4, pc}
.size fpl_lut_color_to_gui_entry, .-fpl_lut_color_to_gui_entry

/* The second native converter shares the fixed converter's implementation
 * and table. Scope the override to the stock COLAJ publication call. */
converter fpl_lut_stock_to_gui_adjustment, 0xc06be390
.global fpl_lut_color_to_gui_adjustment_entry
.type fpl_lut_color_to_gui_adjustment_entry, %function
fpl_lut_color_to_gui_adjustment_entry:
    ldr r12, .Lread_color_adjustment
    cmp lr, r12
    beq .Lread_aligned
    b fpl_lut_stock_to_gui_adjustment
.Lread_color_adjustment: .word 0xc05918b8
.size fpl_lut_color_to_gui_adjustment_entry, .-fpl_lut_color_to_gui_adjustment_entry


/* GUI firmware may enter with SP = 4 mod 8. Restore the exact caller stack
 * after invoking C with the AAPCS-required alignment. */
.macro aligned_call label, target
\label:
    push {r4, lr}
    mov r4, sp
    bic sp, sp, #7
    bl \target
    mov sp, r4
    pop {r4, pc}
.endm

aligned_call .Lroute_aligned, fpl_lut_color_route_from_gui
aligned_call .Lread_aligned, fpl_lut_color_to_gui

converter fpl_lut_stock_preview, 0xc06be340
.global fpl_lut_color_preview_entry
.type fpl_lut_color_preview_entry, %function
fpl_lut_color_preview_entry:
    mov r2, lr
    b .Lpreview_aligned
.size fpl_lut_color_preview_entry, .-fpl_lut_color_preview_entry
aligned_call .Lpreview_aligned, fpl_lut_color_route_preview
