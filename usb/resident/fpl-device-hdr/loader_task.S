.syntax unified
.arm
.text
.global fpl_loader_task_start
/* r0=owned entry, r1=owned context; no pointer may reference staging.
 * Returns task id, or the create/start error. A create success/start failure
 * leaves an unstarted OS task: retain owned storage until power reset. */
fpl_loader_task_start:
 push {r4,r5,r6,lr}
 mov r6,sp
 bic sp,sp,#7
 sub sp,sp,#32
 mov r4,r1
 mov r1,#0
 str r1,[sp,#0]
 mov r1,#0x41
 str r1,[sp,#4]
 str r0,[sp,#8]
 mov r1,#28
 str r1,[sp,#12]
 mov r1,#8192
 str r1,[sp,#16]
 movw r1,#0x4448
 movt r1,#0x4652
 str r1,[sp,#20]
 mov r1,#0
 str r1,[sp,#24]
 str r1,[sp,#28]
 mov r0,sp
 movw ip,#0x6a58
 movt ip,#0xc001
 blx ip
 cmp r0,#1
 blt 1f
 mov r5,r0
 mov r1,r4
 movw ip,#0x6bc0
 movt ip,#0xc001
 blx ip
 cmp r0,#0
 moveq r0,r5
1:
 mov sp,r6
 pop {r4,r5,r6,pc}
