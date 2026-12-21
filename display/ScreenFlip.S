/* FSB4 for fp L. Position-independent Thumb, no firmware addresses.
 * Provide a pure layer policy. LCD writes and restoration stay in the host. */
.syntax unified
.thumb
.text
.balign 4
start:
.ascii "FSB4"
.word 48, end-start, 256, entry-start+1
.ascii "FLIP"
.word 1, 7, 1, 0, 0, name-start
entry:
 push {r4,lr}
 mov r4,r1
 ldr r0,[r4]
 cmp r0,#7
 blo reject
 mov r0,r4
 ldr r1,chain_id
 ldr r3,[r4,#60] /* sl_svc.find */
 blx r3
 cbz r0,reject
 ldr r1,[r0]
 cmp r1,#1
 bne reject
 ldr r1,[r0,#4]
 cmp r1,#12
 blo reject
 mov r0,r4
 ldr r1,flip_id
 adr r2,policy
 adds r2,#1
 ldr r3,[r4,#56] /* sl_svc.provide */
 blx r3
 cbnz r0,reject
 pop {r4,pc}
reject:
 movs r0,#1
 pop {r4,pc}
.balign 4
chain_id: .ascii "FPLC"
flip_id: .ascii "FLIP"
policy:
 /* r0 = selected layers, r1 = 180 degrees (otherwise mirror) */
 movs r2,#1
 cmp r1,#0
 it ne
 movne r2,#3
 movs r3,#0
 movs r1,#6
loop:
 lsrs r0,#1
 it cs
 orrcs r3,r2
 lsls r2,#4
 subs r1,#1
 bne loop
 mov r0,r3
 bx lr
name: .asciz "ScreenFlip"
.balign 4
end:
