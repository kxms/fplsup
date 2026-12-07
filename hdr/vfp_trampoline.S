.syntax unified
.arm
.fpu neon-vfpv4
.text
.align 2

.global fpl_hdr_call_preserving_vfp
.type fpl_hdr_call_preserving_vfp, %function
/* uint32_t fpl_hdr_call_preserving_vfp(uint32_t (*fn)(void *), void *ctx) */
fpl_hdr_call_preserving_vfp:
    push {r4, r5, r6, lr}
    mov r4, sp
    bic sp, sp, #7
    vpush {d0-d15}
    vpush {d16-d31}
    vmrs r5, fpscr
    push {r5, r6}
    mov r6, r0
    mov r0, r1
    blx r6
    pop {r5, r6}
    vmsr fpscr, r5
    vpop {d16-d31}
    vpop {d0-d15}
    mov sp, r4
    pop {r4, r5, r6, pc}
.size fpl_hdr_call_preserving_vfp, .-fpl_hdr_call_preserving_vfp

.global fpl_hdr_writer_original
.type fpl_hdr_writer_original, %function
/* Stock continuation for writer hook at 0xc0698a68 */
fpl_hdr_writer_original:
    push {r4-r9, r11, lr}
    sub sp, sp, #0x68
    ldr pc, .Lwriter_resume
.Lwriter_resume:
    .word 0xc0698a70
.size fpl_hdr_writer_original, .-fpl_hdr_writer_original

.section .note.GNU-stack,"",%progbits
