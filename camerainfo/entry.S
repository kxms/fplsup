#define FEATURE_ID "INFO"
#define FEATURE_NAME "Camera Info"
#include "standalone.S"

/* c0427bc4: a photo's development is asked for; r4 is the finished request, r5 the job. Just
 * behind the place where the Crop module sets its part of the sensor, so that is in it. */
.global fpl_photo_hook
.type fpl_photo_hook, %function
fpl_photo_hook:
    mov r0, r4
    mov r1, r5
    bl fpl_photo
    mov r2, #1
    strh r2, [r4, #110]
    ldr pc, 1f
1:  .word 0xc0427bcc
