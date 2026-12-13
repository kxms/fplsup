.syntax unified
.text
.thumb

/* Both the entry and the stock continuation live in the resident image.
 * The C dispatch returns here before releasing the module reference. */
.macro observer_entry name, callback, producer=0
.balign 4
.global \name
.thumb_func
\name:
 push.w {r0-r12,lr}
 mrs r12,APSR
 push.w {r12,lr}
 mov r4,sp
 bic r5,r4,#7
 mov sp,r5
 .if \producer
 mov r3,lr
 .endif
 ldr r12,=\callback
 blx r12
 mov sp,r4
 pop.w {r12,lr}
 msr APSR_nzcvq,r12
 pop.w {r0-r12,lr}
.endm

observer_entry fpl_resident_producer_entry,fpl_resident_producer_callback,1
.byte 0x2d,0xe9,0xf0,0x4d,0x81,0xb0,0x04,0x46
ldr.w pc,1f
.balign 4
1: .word 0xc0148809

observer_entry fpl_resident_consumer_entry,fpl_resident_consumer_callback
.byte 0x2d,0xe9,0xf0,0x4d,0x81,0xb0,0x04,0x46
ldr.w pc,1f
.balign 4
1: .word 0xc013edf1

observer_entry fpl_resident_stage2_entry,fpl_resident_stage2_callback
.byte 0x2d,0xe9,0xf0,0x4f,0x86,0xb0,0x48,0xf2,0x04,0x54
.balign 4
ldr.w pc,1f
.balign 4
1: .word 0xc0164e03
.ltorg

.arm
.balign 4
.global fpl_resident_wait_entry
fpl_resident_wait_entry:
 ldr ip,.Lproducer_timed
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lproducer_blocking
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lsecondary_wait
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lsmall_wait_bank1
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lsmall_wait_bank0
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lsmall_poll_bank1
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lsmall_poll_bank0
 cmp lr,ip
 beq .Lwait_admit
 ldr ip,.Lextension_wait
 cmp lr,ip
 bne .Lwait_original
.Lwait_admit:
 push {r0-r4,lr}
 mov r4,sp
 bic sp,sp,#7
 ldr ip,.Lwait_admission
 blx ip
 cmp r0,#0
 mov sp,r4
 pop {r0-r4,lr}
 beq .Lwait_original
.Lwait_observed:
 push {r4,lr}
 mov r4,sp
 bic sp,sp,#7
 bl .Lwait_original
 mov sp,r4
 push {r0-r3,r12,lr}
 mov r4,sp
 bic sp,sp,#7
 mov r1,r0
 ldr r0,[r4,#28]
 ldr ip,.Lwait_callback
 blx ip
 mov sp,r4
 pop {r0-r3,r12,lr}
 pop {r4,pc}
.Lwait_original:
 push {r4}
 add r4,sp,#4
 ldr pc,.Lwait_resume
.Lproducer_timed: .word 0xc016567b
.Lproducer_blocking: .word 0xc0165695
.Lsecondary_wait: .word 0xc01656d3
.Lsmall_wait_bank1: .word 0xc015abb3
.Lsmall_wait_bank0: .word 0xc015abc9
.Lsmall_poll_bank1: .word 0xc015abe5
.Lsmall_poll_bank0: .word 0xc015abff
.Lextension_wait: .word 0xc013c6cb
.Lwait_admission: .word fpl_resident_wait_admit
.Lwait_callback: .word fpl_resident_wait_observe
.Lwait_resume: .word 0xc01f5714

.arm

.global fpl_resident_resize_entry
.type fpl_resident_resize_entry, %function
fpl_resident_resize_entry:
    push {r0-r5,r12,lr}
    mrs r4, apsr
    mov r5, sp
    bic sp, sp, #7
    mov r2, lr
    bl fpl_resident_resize_callback
    mov sp, r5
    msr APSR_nzcvqg, r4
    pop {r0-r5,r12,lr}

    /* Replay the full ten-byte Thumb prologue, including the split MOVW. */
    push {r4-r7,r10,r11,lr}
    mov r4, r0
    movw r10, #0x1d80
    ldr pc, .Lresize_resume
.Lresize_resume: .word 0xc0144c43
.size fpl_resident_resize_entry, .-fpl_resident_resize_entry

.global fpl_resident_transfer_entry
.type fpl_resident_transfer_entry, %function
fpl_resident_transfer_entry:
    push {r0-r5,r12,lr}
    mrs r5, apsr
    mov r1, lr
    mov r2, #0
    ldr r3, =0xc0424334
    cmp lr, r3
    ldreq r2, [sp,#36]
    mov r4, sp
    bic sp, sp, #7
    bl fpl_resident_transfer_callback
    mov sp, r4
    msr APSR_nzcvq, r5
    pop {r0-r5,r12,lr}
    push {r4,r5,lr}
    sub sp, sp, #0x2bc
    ldr pc, =0xc0427760
.size fpl_resident_transfer_entry, .-fpl_resident_transfer_entry

.global fpl_resident_encoder_entry
.type fpl_resident_encoder_entry, %function
fpl_resident_encoder_entry:
    push {r0-r5,r12,lr}
    mrs r5, apsr
    mov r1, r0
    mov r0, r4
    add r2, sp, #32    @ Native encoder stack before saving the observer registers.
    mov r4,sp
    bic sp,sp,#7
    bl fpl_resident_encoder_callback
    mov sp,r4
    msr APSR_nzcvq, r5
    pop {r0-r5,r12,lr}
    mov r3, r0
    mov r5, r3
    ldr pc, =0xc042ea80
.size fpl_resident_encoder_entry, .-fpl_resident_encoder_entry

.ltorg

.syntax unified
.cpu cortex-a9
.arm
.global fpl_resident_index_entry
.type fpl_resident_index_entry,%function
/* ImageSave notification tail: r7 retains native path lookup index, fp type.
 * Native SP has 0x58 local bytes and eight saved registers. */
fpl_resident_index_entry:
    push {r0-r5,r12,lr}
    mrs r4,apsr
    mov r5,sp
    ldr r0,[sp,#0x38]
    mov r1,r7
    mov r2,r11
    ldr r3,[sp,#0x94]
    bic sp,sp,#7
    bl fpl_resident_index_callback
    mov sp,r5
    msr APSR_nzcvq,r4
    pop {r0-r5,r12,lr}
    add sp,sp,#0x58
    .word 0xe8bd8bf0
.size fpl_resident_index_entry,.-fpl_resident_index_entry

.syntax unified
.cpu cortex-a9
.arm
.macro scope name, mask, resume
.global \name
.type \name,%function
\name:
    push {r0-r5,r12,lr}
    mrs r4,apsr
    mov r5,sp
    mov r0,r1
    mov r1,r2
    mov r2,lr
    add r3,sp,#32
    bic sp,sp,#7
    bl fpl_resident_scope_callback
    mov sp,r5
    msr APSR_nzcvq,r4
    pop {r0-r5,r12,lr}
    .word \mask
    sub sp,sp,#4
    ldr pc,1f
1: .word \resume
.size \name,.-\name
.endm
scope fpl_resident_scope_plain_entry,0xe92d44f0,0xc0424770
scope fpl_resident_scope_output_entry,0xe92d4cf0,0xc04247d0

.arm
.macro still_entry name, callback
.global \name
\name:
 push {r0-r5,r12,lr}
 mrs r5,apsr
 mov r3,r4
 mov r2,lr
 add r1,sp,#32
 mov r4,sp
 bic sp,sp,#7
 bl \callback
 mov sp,r4
 msr APSR_nzcvq,r5
 pop {r0-r5,r12,lr}
.endm
still_entry fpl_resident_still_entry,fpl_resident_still_callback
push {r4-r6,lr}
sub sp,sp,#316
ldr pc,=0xc04276b8

.global fpl_resident_bayer_submit_entry
.type fpl_resident_bayer_submit_entry,%function
fpl_resident_bayer_submit_entry:
    push {r0-r5,r12,lr}
    mrs r5,apsr
    add r0,sp,#32
    mov r4,sp
    bic sp,sp,#7
    bl fpl_resident_bayer_submit_callback
    mov sp,r4
    msr APSR_nzcvq,r5
    pop {r0-r5,r12,lr}
    mov r0,sp
    ldr lr,=0xc04276f4
    ldr pc,=0xc01a7771
.size fpl_resident_bayer_submit_entry,.-fpl_resident_bayer_submit_entry

.global fpl_resident_still_result_entry
fpl_resident_still_result_entry:
 push {r0-r5,r12,lr}
 mov r3,r5
 mrs r5,apsr
 add r1,sp,#32
 mov r4,sp
 bic sp,sp,#7
 bl fpl_resident_still_result_callback
 mov sp,r4
 msr APSR_nzcvq,r5
 pop {r0-r5,r12,lr}
 mov r2,r0
 mov r4,r2
 ldr pc,=0xc04276fc

.global fpl_resident_writer_entry
fpl_resident_writer_entry:
 push {r2-r4,lr}
 mov r2,lr
 bl fpl_resident_writer_callback
 pop {r2-r4,pc}

.global fpl_resident_writer_original
fpl_resident_writer_original:
 push {r4-r9,r11,lr}
 sub sp,sp,#0x68
 ldr pc,=0xc0698a70
.ltorg

#ifdef FPL_RESIDENT_HDR_GEOMETRY
.arm
.macro geometry_save
    push {r0-r5,r12,lr}
    mrs r5,apsr
    mov r4,sp
    bic sp,sp,#7
.endm
.macro geometry_restore
    mov sp,r4
    msr APSR_nzcvq,r5
    pop {r0-r5,r12,lr}
.endm

.global fpl_resident_geometry_begin_entry
.type fpl_resident_geometry_begin_entry,%function
fpl_resident_geometry_begin_entry:
    /* Only event 1/type 3 belongs to the tap below. */
    push {r12}
    mrs r12,apsr
    cmp r1,#1
    cmpeq r2,#3
    bne 1f
    msr APSR_nzcvq,r12
    pop {r12}
    geometry_save
    ldr r0,[r4,#16]
    ldr r1,[r4,#12]
    mov r2,lr
    bl fpl_resident_geometry_begin_callback
    geometry_restore
    b 2f
1:  msr APSR_nzcvq,r12
    pop {r12}
2:  push {r4-r7,r10,lr}
    mov r7,r0
    ldr pc,=0xc039b178
.size fpl_resident_geometry_begin_entry,.-fpl_resident_geometry_begin_entry

.global fpl_resident_geometry_a_entry
.type fpl_resident_geometry_a_entry,%function
fpl_resident_geometry_a_entry:
    add ip,r5,#4
    add r0,ip,r3,lsl #4
    geometry_save
    ldr r2,[r4,#16]
    bl fpl_resident_geometry_a_callback
    geometry_restore
    ldr pc,=0xc068fc8c
.size fpl_resident_geometry_a_entry,.-fpl_resident_geometry_a_entry

.global fpl_resident_geometry_b_entry
.type fpl_resident_geometry_b_entry,%function
fpl_resident_geometry_b_entry:
    add r3,ip,r3,lsl #4
    add r0,r3,#0x2c
    geometry_save
    ldr r2,[r4,#16]
    bl fpl_resident_geometry_b_callback
    geometry_restore
    ldr pc,=0xc068fd38
.size fpl_resident_geometry_b_entry,.-fpl_resident_geometry_b_entry

.global fpl_resident_jpeg_quality_entry
.type fpl_resident_jpeg_quality_entry,%function
fpl_resident_jpeg_quality_entry:
    push {r0-r5,r12,lr}
    mrs r5, apsr
    mov r0, r4
    add r1, sp, #32
    mov r4, sp
    bic sp, sp, #7
    bl fpl_resident_jpeg_quality_callback
    mov sp, r4
    msr APSR_nzcvq, r5
    pop {r0-r5,r12,lr}
    add r1, sp, #8
    mov r0, r4
    ldr pc, =0xc042ea54
.size fpl_resident_jpeg_quality_entry,.-fpl_resident_jpeg_quality_entry

.global fpl_resident_bayer_window_entry
.type fpl_resident_bayer_window_entry,%function
fpl_resident_bayer_window_entry:
    push {r0-r5,r12,lr}
    mrs r5, apsr
    mov r0, r4
    mov r4, sp
    bic sp, sp, #7
    bl fpl_resident_bayer_window_callback
    mov sp, r4
    msr APSR_nzcvq, r5
    pop {r0-r5,r12,lr}
    ldr pc, =fpl_resident_bayer_window_original
.size fpl_resident_bayer_window_entry,.-fpl_resident_bayer_window_entry

.thumb
.balign 4
.global fpl_resident_bayer_window_original
.type fpl_resident_bayer_window_original,%function
.thumb_func
fpl_resident_bayer_window_original:
    ldrb.w r1, [sp, #3]
    strb.w r1, [r4, #0x128]
    ldr.w pc, .Lbayer_window_continue
    .balign 4
.Lbayer_window_continue:
    .word 0xc01a7769
.size fpl_resident_bayer_window_original,.-fpl_resident_bayer_window_original
.arm
#ifdef FPL_RESIDENT_PHOTO_ZOOM
.global fpl_resident_bayer_special_entry
.type fpl_resident_bayer_special_entry,%function
fpl_resident_bayer_special_entry:
    push {r0-r5,r12,lr}
    mrs r5, apsr
    /* The original r5 (engine) was saved at sp+20. r7 is its private request. */
    mov r0, r7
    ldr r1, [sp, #20]
    mov r2, r6
    mov r4, sp
    bic sp, sp, #7
    bl fpl_resident_bayer_special_callback
    mov sp, r4
    msr APSR_nzcvq, r5
    pop {r0-r5,r12,lr}
    ldr pc, =fpl_resident_bayer_special_original
.size fpl_resident_bayer_special_entry,.-fpl_resident_bayer_special_entry
.thumb
.balign 4
.global fpl_resident_bayer_special_original
.type fpl_resident_bayer_special_original,%function
.thumb_func
fpl_resident_bayer_special_original:
    ldr.w r1, [r5, #0xf0]
    ldrh r2, [r5, #2]
    lsls r0, r6, #2
    ldr.w pc, .Lbayer_special_continue
    .balign 4
.Lbayer_special_continue:
    .word 0xc01b55c1
.size fpl_resident_bayer_special_original,.-fpl_resident_bayer_special_original
.arm
#endif
#endif
