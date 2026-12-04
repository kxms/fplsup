.syntax unified
.arm
.fpu vfpv3-d16
.text
.align 2
.macro VFP_CALLBACK name, wide=0
.global \name
.type \name, %function
\name:
    push {r4, r5, r6, lr}
    mov r4, sp
    bic sp, sp, #7
    vpush {d0-d15}
    .if \wide
        vpush {d16-d31}
    .endif
    vmrs r5, fpscr
    push {r5, r6}
    mov r6, r0
    mov r0, r1
    blx r6
    pop {r5, r6}
    vmsr fpscr, r5
    .if \wide
        vpop {d16-d31}
    .endif
    vpop {d0-d15}
    mov sp, r4
    pop {r4, r5, r6, pc}
.size \name, .-\name
.endm

VFP_CALLBACK fpl_preview_call_preserving_vfp

/* DrawMgr is intercepted inside a native function. Its calls may use the
 * upper VFP/NEON registers even though the plugin is built for D16. */
.fpu neon-vfpv4
VFP_CALLBACK fpl_gui_call_preserving_vfp, 1
.section .note.GNU-stack,"",%progbits
