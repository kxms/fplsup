#define FEATURE_ID "HGRD"
#define FEATURE_NAME "Highlight Guard"
#include "standalone.S"

/* The camera's own functions behind the three hooks: the two instructions the
 * jump replaced, then the rest. Integer code, all registers as called. */
.global fpl_measure_original
.type fpl_measure_original, %function
fpl_measure_original:
    push {r4, lr}
    sub sp, sp, #8
    ldr pc, 1f
1:  .word 0xc0216e60

.global fpl_preview_original
.type fpl_preview_original, %function
fpl_preview_original:
    push {r4, r5, lr}
    sub sp, sp, #4
    ldr pc, 1f
1:  .word 0xc0216eb0

.global fpl_target_original
.type fpl_target_original, %function
fpl_target_original:
    push {r4-r8, r10, r11, lr}
    sub sp, sp, #16
    ldr pc, 1f
1:  .word 0xc02241d8
