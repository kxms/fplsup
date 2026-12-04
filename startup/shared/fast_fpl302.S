/* fp L adaptations of fpSup's store_boot_slim.S and abort.S.
 * The settings cache is used only when its identity and entire body match
 * the build on the card. A miss resumes the ordinary card loader. */
.syntax unified
.arm
.text
.macro addr reg,value
    movw \reg, #:lower16:\value
    movt \reg, #:upper16:\value
.endm
.global start
start:
    push {r4,r5,r6,r7,r8,lr}
    mov r8,sp
    bic sp,sp,#7
    addr r0,FPL_ECHO_STOCK
    addr r1,FPL_ECHO_SLOT
    str r0,[r1]

#ifdef FPL_FAST_FINISH
    addr r5,FPL_AUTORUN_TABLE
    ldr r0,[r5,#0x21c]
    sub r1,r0,#1
    cmp r1,#14
    bhi done
    add r1,r5,r0,lsl #5
    add r1,r1,r0,lsl #2
    ldr r2,[r1,#4]
    addr r3,FPL_AUTORUN_LINE
    cmp r2,r3
    bne done
    ldr r5,[r1,#12]
    cmp r5,#0
    beq done
    ldrb r0,[r5,#0x90]
    cmp r0,#0
    beq done
    ldr r0,[r5,#0x94]
    cmp r0,#0
    beq 1f
    addr r3,0xc0366238
    blx r3
    mov r0,#0
    str r0,[r5,#0x94]
1:
    addr r3,FPL_AUTORUN_POP
    blx r3
    mov r0,#0
    strb r0,[r5,#0x90]
#else
    addr r4,FPL_SETTINGS_STORE
    ldr r0,[r4]
    addr r1,FPL_STORE_MAGIC
    cmp r0,r1
    bne done
    add r5,r4,#4
    mov r2,r5
    movw r3,#FPL_STORE_LEN
    addr r0,0x811c9dc5
    addr r1,0x01000193
1:
    ldr ip,[r2],#4
    eor r0,r0,ip
    mul r0,r1,r0
    subs r3,r3,#4
    bne 1b
    addr r1,FPL_STORE_CHECK
    cmp r0,r1
    bne done
#ifdef FPL_FAST_CLEAR
    mov r0,#0
    movw r3,#(FPL_STORE_LEN + 4)
2:
    str r0,[r4],#4
    subs r3,r3,#4
    bne 2b
    dmb sy
#else
    addr r6,FPL_PARKED_LOADER
    mov r4,r6
    movw r3,#FPL_STORE_LEN
2:
    ldr ip,[r5],#4
    str ip,[r4],#4
    subs r3,r3,#4
    bne 2b
    addr r4,FPL_BOOT_SOURCE
    mov r0,#3
    str r0,[r4]
    addr r3,0xc000e91c
    blx r3
    addr r3,0xc000eabc
    blx r3
    blx r6
#endif
#endif
done:
    mov r0,#0
    mov sp,r8
    pop {r4,r5,r6,r7,r8,pc}
