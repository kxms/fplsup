/* fpSup warm handoff adapted to the fp L loader and its completion record. */
.syntax unified
.arm
.text
.global fpl_instant_dispatch
fpl_instant_dispatch:
 push {r0,r1,r4,lr}
 mov r4,sp
 bic sp,sp,#7
 movw ip,#:lower16:FPL_BOOT_SOURCE
 movt ip,#:upper16:FPL_BOOT_SOURCE
 mov r2,#2
 str r2,[ip]
#ifdef FPL_WARM_FRESH_RESULT
 /* Invalidate the previous initialization result before the guarded loader
  * is called. 2 is not a successful boolean result, so neither its duplicate
  * guard nor this handoff can accept an old boot's success. The owned launcher
  * is the sole writer of a fresh result and publishes phase 4 immediately
  * after it, before returning. This saves one word compared with testing both
  * fields and fits the complete handoff inside the proven parked span. */
 str r2,[ip,#(FPL_BOOT_RECORD+16-FPL_BOOT_SOURCE)]
#endif
#ifdef FPL_RESET_BOOT_RECORD
 /* The cold loader suppresses duplicate calls during one AutoRun. A new
  * warm cycle must start with a fresh record even when RAM was retained. */
 movw ip,#:lower16:FPL_BOOT_RECORD
 movt ip,#:upper16:FPL_BOOT_RECORD
 mov r2,#0
 str r2,[ip,#4]
#endif
8: .word 0xEB000000 + ((((BOOT_BASE)-(FPL_WARM_STUB_AT+(8b-fpl_instant_dispatch))-8)>>2)&0xFFFFFF)
 mov sp,r4
 movw ip,#:lower16:FPL_BOOT_RECORD
 movt ip,#:upper16:FPL_BOOT_RECORD
#ifdef FPL_WARM_FRESH_RESULT
 ldr r2,[ip,#16]
 cmp r2,#1
#else
 ldr r2,[ip,#4]
 cmp r2,#4
 ldreq r2,[ip,#16]
 cmpeq r2,#1
#endif
 pop {r0,r1,r4,lr}
 moveq r0,#0
 bxeq lr
9: .word 0xEA000000 + ((((FPL_AUTORUN_ENTRY)-(FPL_WARM_STUB_AT+(9b-fpl_instant_dispatch))-8)>>2)&0xFFFFFF)
