/* fp L 3.02 cold-only profile of shared loader. BOOT_BASE is a borrowed
 * handler, never an assumed free cave. The caller restores its borrowed words
 * after return; stage2 must journal their OFFICIAL originals before any hook.
 * The optional parked profile uses a separate timing record and can append
 * the warm AutoRun handoff. Neither profile publishes a payload pool.
 * Capacity and BIN path are packaging values, not feature version pairings.
 * NOT installable alone: caller/restore/journal adapter must pass acceptance. */
.syntax unified
.arm
.text
.global boot
.equ H_GET,0xC001D740
.equ H_ADDR,0xC001D7F0
.equ H_FREE,0xC001D7A0
.equ F_MGR,0xC04408B8
.equ F_VOL,0xC04408F8
.equ F_CTOR,0xC03660A8
.equ F_OPEN,0xC03661C8
.equ F_READ,0xC0366278
.equ F_CLOSE,0xC0366238
.equ F_DTOR,0xC03660E8
.equ DC,0xC000E91C
.equ IC,0xC000EABC
.equ F_TICK_US,0xC0029320
#ifndef FPL_BOOT_RECORD
#define FPL_BOOT_RECORD 0xC03D9BD8
#endif
.macro CALL target
9: .word 0xEB000000 + (((((\target)-(BOOT_BASE+(9b-boot))-8)>>2))&0xFFFFFF)
.endm
boot:
 push {r4,r5,r6,r7,r8,r9,r10,lr}
 /* Published by the script when it runs, or reused by the warm handoff. */
 movw r7,#:lower16:FPL_BOOT_RECORD
 movt r7,#:upper16:FPL_BOOT_RECORD
#ifdef FPL_FAST_GUARD
 /* A declined interpreter cleanup may let the fallback script continue
  * after the settings loader already succeeded in this boot. */
 ldr r0,[r7,#4]
 cmp r0,#4
 ldreq r0,[r7,#16]
 cmpeq r0,#1
 moveq r0,#0
 popeq {r4,r5,r6,r7,r8,r9,r10,pc}
#endif
 mov r0,#10
 str r0,[r7,#4]
 mov r10,sp
 bic sp,sp,#7
 /* HDRBOOT v2 +0x14 stores the loader-entry microsecond counter. */
 CALL F_TICK_US
 str r0,[r7,#20]
 sub sp,sp,#32
 mov r9,sp
 mov r0,#0
 str r0,[sp]
 str r0,[sp,#4]
 str r0,[sp,#8]
 str r0,[sp,#12]
 mov r0,r9
 mov r1,#0
 mov r2,#READ_CAP
 mov r3,#0
 CALL H_GET
 mov r0,r9
 CALL H_ADDR
 cmp r0,#0
 beq done
 mov r4,r0
 add r5,sp,#16
 CALL F_MGR
 mov r1,#0
 CALL F_VOL
 /* Match official mem save: constructor volume is resolver output. */
 mov r1,r0
 mov r0,r5
 CALL F_CTOR
 mov r0,r5
 adr r1,path
 mov r2,#1
 CALL F_OPEN
 cmp r0,#0
 beq destroy
 mov r0,#0
 str r0,[sp,#28]
 mov r0,r5
 mov r1,r4
 mov r2,#READ_CAP
 add r3,sp,#28
 CALL F_READ
 mov r8,r0
 mov r0,r5
 CALL F_CLOSE
 mov r0,r5
 mov r1,#2
 CALL F_DTOR
 cmp r8,#0
 beq free
 ldr r8,[sp,#28]
 cmp r8,#24
 blo free
 ldr r0,[r4]
 movw r1,#0x4256
 movt r1,#0x4e49
 cmp r0,r1
 bne free
 ldr r6,[r4,#4]
 cmp r6,#1
 blo free
 cmp r6,#1024
 bhi free
 add r6,r4,r6,lsl #3
 add r6,r6,#16
 sub r0,r6,r4
 cmp r0,r8
 bhi free
 ldr r1,[r4,#12]
 subs r8,r8,r0
 cmp r1,r8
 bhi free
 ldr r0,[r4,#16]
 cmp r0,#0
 bne free
 ldr r0,[r4,#20]
 cmp r0,#4
 blo free
 cmp r0,r1
 bhi free
 CALL DC
 CALL IC
 mov r0,r4
 ldr r1,[sp,#28]
 blx r6
 b free
destroy:
 mov r0,r5
 mov r1,#2
 CALL F_DTOR
free:
 mov r0,r9
 mov r1,#2
 CALL H_FREE
done:
 mov r0,#0
 mov sp,r10
 pop {r4,r5,r6,r7,r8,r9,r10,pc}
path:
 .asciz BIN_PATH
 .balign 4

#ifdef FPL_INSTANT_OFFSET
 .org FPL_INSTANT_OFFSET
#define FPL_WARM_STUB_AT (BOOT_BASE + FPL_INSTANT_OFFSET)
#include "instant_fpl302.S"
#endif
