/* Position-independent boot-bin launcher. No absolute references into staging.
 * Header and image are appended by loader_owned.py. Only resident code gets
 * pointers to owned allocation; no late callbacks reach this launcher. */
.syntax unified
.arm
.text
.global fpl_owned_boot
#ifndef FPL_BOOT_RECORD
#define FPL_BOOT_RECORD 0xC03D9BD8
#endif
fpl_owned_boot:
 push {r4,r5,r6,r7,r8,r9,r10,lr}
 mov r10,sp
 bic sp,sp,#7
 sub sp,sp,#32
 mov r8,r1                         @ shared loader API in owned memory
 /* Cold-only echo shim returns at+28; +32..79 is journaled data, never code.
  * AutoRun exports these48 bytes after the loader echo returns, then restores
  * all80 bytes. No runtime callback retains this temporary address. */
 movw ip,#:lower16:FPL_BOOT_RECORD
 movt ip,#:upper16:FPL_BOOT_RECORD
 str ip,[sp,#16]
 movw r0,#0x4846
 movt r0,#0x3242
 str r0,[ip]
 mov r0,#1
 str r0,[ip,#4]
 /* +20 already holds the cold-loader entry timestamp. The loader API lives
  * in r8 and does not need a duplicate in this saved record. */
 adr r7,.Lowned_header
 ldr r0,[r7]                       @ header magic
 movw r1,#0x4844
 movt r1,#0x314c
 cmp r0,r1
 bne .Lheader_fail
 ldr r6,[r7,#8]                    @ image bytes
 cmp r6,#4
 blo .Lheader_fail
 tst r6,#3
 bne .Lheader_fail
 mov r0,#0x400000
 cmp r6,r0
 bhi .Lheader_fail
 ldr r0,[r7,#12]
 cmp r0,r6,lsr#2
 bhi .Lheader_fail
 ldr r0,[r7,#16]
 cmp r0,r6
 bhs .Lheader_fail
 tst r0,#3
 bne .Lheader_fail
 ldr r0,[r7,#20]
 cmp r0,#32
 bne .Lheader_fail
 ldr r0,[r7,#24]
 add r1,r6,#32
 cmp r0,r1
 bne .Lheader_fail
 ldr r0,[r7,#28]
 cmn r0,#1
 beq .Ldiag_offset_ok
 tst r0,#3
 bne .Lheader_fail
 sub r1,r6,#24
 cmp r0,r1
 bhi .Lheader_fail
.Ldiag_offset_ok:
 ldr ip,[sp,#16]
 str r6,[ip,#12]
 mov r0,#0
 str r0,[sp]
 str r0,[sp,#4]
 str r0,[sp,#8]
 str r0,[sp,#12]
 mov r0,sp
 mov r1,#0
 add r2,r6,#16
 mov r3,#0
 movw ip,#0xd740
 movt ip,#0xc001
 blx ip
 mov r0,sp
 movw ip,#0xd7f0
 movt ip,#0xc001
 blx ip
 cmp r0,#0
 beq .Lalloc_fail
 mov r4,r0
 ldm sp,{r0,r1,r2,r3}
 stm r4,{r0,r1,r2,r3}               @ durable allocator descriptor
 add r4,r4,#16                     @ image base, at least8-aligned
 ldr ip,[sp,#16]
 str r4,[ip,#8]
 ldr r0,[r7,#20]
 add r0,r7,r0
 mov r1,r4
 mov r2,r6
copy:
 ldr r3,[r0],#4
 str r3,[r1],#4
 subs r2,r2,#4
 bne copy
 ldr r0,[r7,#24]
 add r5,r7,r0                      @ fixup table
 ldr r9,[r7,#12]                   @ fixup count
 ldr r0,[r7,#4]                    @ old link base
 sub r6,r4,r0                      @ relocation delta
fix:
 cmp r9,#0
 beq ready
 ldm r5!,{r0,r1,r2,r3}             @ offset,type,complete value,movable
 sub r9,r9,#1
 ldr ip,[r7,#8]
 sub ip,ip,#4
 cmp r0,ip
 bhi .Lrebase_fail
 tst r0,#3
 bne .Lrebase_fail
 cmp r3,#1
 bhi .Lrebase_fail
 cmp r1,#2
 beq .Ltype_valid
 cmp r1,#43
 beq .Ltype_valid
 cmp r1,#44
 beq .Ltype_valid
 cmp r3,#1
 bne .Lrebase_fail
 cmp r1,#3
 beq fix
 cmp r1,#28
 beq fix
 cmp r1,#29
 beq fix
 b .Lrebase_fail
.Ltype_valid:
 cmp r3,#0
 beq fix
 cmp r1,#2
 beq absolute
 cmp r1,#43
 beq low
 cmp r1,#44
 bne fix                          @ relative expression remains unchanged
 add r2,r2,r6
 mov r2,r2,lsr#16
 b half
low:
 add r2,r2,r6
 uxth r2,r2
half:
 add r0,r4,r0
 ldr r3,[r0]
 movw ip,#0x0fff
 movt ip,#0x000f
 bic r3,r3,ip
 and ip,r2,#0xf000
 orr r3,r3,ip,lsl#4
 movw ip,#0x0fff
 and r2,r2,ip
 orr r3,r3,r2
 str r3,[r0]
 b fix
absolute:
 add r2,r2,r6
 str r2,[r4,r0]
 b fix
ready:
 movw ip,#0xe91c
 movt ip,#0xc000
 blx ip
 movw ip,#0xeabc
 movt ip,#0xc000
 blx ip
 ldr r0,[r7,#28]
 cmn r0,#1
 moveq r0,#0
 addne r0,r4,r0
 ldr ip,[sp,#16]
 str r0,[ip,#24]
 mov r0,#6
 str r0,[ip,#4]
 ldr r3,[r7,#16]                   @ module init export offset
 add ip,r4,r3
 mov r0,r8
 mov r1,r4
 ldr r2,[r7,#8]
 sub r3,r4,#16
 blx ip
 ldr ip,[sp,#16]
 str r0,[ip,#16]
 mov r0,#4
 str r0,[ip,#4]
 ldr r1,[ip,#24]
 cmp r1,#0
 beq fail
 add r1,r1,#4
 add r2,ip,#28
 mov r3,#5
.Ldiag_copy:
 ldr r0,[r1],#4
 str r0,[r2],#4
 subs r3,r3,#1
 bne .Ldiag_copy
 b fail
.Lheader_fail:
 mov r0,#5
 b .Ldiag_failed
.Lalloc_fail:
 mov r0,#2
 b .Ldiag_failed
.Lrebase_fail:
 mov r0,#3
.Ldiag_failed:
 ldr ip,[sp,#16]
 str r0,[ip,#4]
fail:
 mov sp,r10
 mov r0,#0
 pop {r4,r5,r6,r7,r8,r9,r10,pc}
.balign 4
.global fpl_owned_header
fpl_owned_header:
.Lowned_header:
