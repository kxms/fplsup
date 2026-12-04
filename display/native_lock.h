#ifndef FPL_DISPLAY_NATIVE_LOCK_H
#define FPL_DISPLAY_NATIVE_LOCK_H

#include "preview.h"

/* Native wait and signal use the fp L 3.02 C0016B54/C0016BE4 signatures.
 * Each task owns its own acquisition record and must not share the record
 * with concurrent callers. The native semaphores provide synchronization
 * between those records. A zero wait timeout must return promptly.
 * The owner calls release only after a successful acquire on that thread. */
struct fpl_display_native_lock {
    struct fpl_preview_reader reader;
    int32_t (*wait)(uint32_t semaphore, int32_t timeout);
    int32_t (*signal)(uint32_t semaphore);
    uint32_t held[2];
    unsigned count;
};

bool fpl_display_native_lock_acquire(struct fpl_display_native_lock *lock);
/* A failed release retains the recorded semaphore and blocks reacquisition
 * until release succeeds. It also prevents safe module retirement. */
bool fpl_display_native_lock_release(struct fpl_display_native_lock *lock);

#endif
