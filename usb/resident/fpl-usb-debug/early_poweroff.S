/* Shared native PowerOffMgr display preparation, including its earlier GUI call.
 * The helper uses the existing soft-float integer lifecycle path. GPRs and
 * flags are restored before replaying the pinned ARM instructions. */
.syntax unified
.arch armv7-a
.arm
.text
.p2align 2
.global fpl_early_poweroff_entry
.type fpl_early_poweroff_entry,%function
fpl_early_poweroff_entry:
 push {r0-r12,lr}
 mrs r4,apsr
 push {r4,r5}
 mov r5,sp
 bic sp,sp,#7
 bl fpl_poweroff_prepare
 mov sp,r5
 pop {r4,r5}
 msr APSR_nzcvqg,r4
 pop {r0-r12,lr}
.global fpl_early_poweroff_original
fpl_early_poweroff_original:
 .word 0xe92d4030,0xe1a04000
 ldr pc,[pc,#-4]
 .word 0xc0023de0
.size fpl_early_poweroff_entry,.-fpl_early_poweroff_entry

/* Called only after the resident verifies the native GUI task identity.
 * Preserve the original GUI's complete VFP data/FPSCR around hard-float code.
 * The power-off manager's other task never executes this path. */
.fpu neon
.p2align 2
.global fpl_gui_stop_progress_call
.type fpl_gui_stop_progress_call,%function
fpl_gui_stop_progress_call:
 push {r4,r5,r6,lr}
 vmrs r4,fpscr
 vpush {d0-d15}
 vpush {d16-d31}
 mov ip,r0
 mov r0,r1
 blx ip
 vpop {d16-d31}
 vpop {d0-d15}
 vmsr fpscr,r4
 pop {r4,r5,r6,pc}
.size fpl_gui_stop_progress_call,.-fpl_gui_stop_progress_call
