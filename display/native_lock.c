#include "native_lock.h"

bool fpl_display_native_lock_release(struct fpl_display_native_lock *lock)
{
    if (!lock || !lock->signal)
        return false;
    while (lock->count) {
        if (lock->signal(lock->held[lock->count - 1]) != 0)
            return false;
        --lock->count;
    }
    return true;
}

bool fpl_display_native_lock_acquire(struct fpl_display_native_lock *lock)
{
    if (!lock || !lock->reader.read || !lock->wait || !lock->signal || lock->count)
        return false;
    const uint32_t addresses[2] = {UINT32_C(0xc34277c8), UINT32_C(0xc301fef0)};
    uint32_t semaphores[2];
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t bytes[4];
        if (!lock->reader.read(lock->reader.context, addresses[i], bytes, sizeof bytes))
            return false;
        semaphores[i] = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
                        (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
        if (!semaphores[i])
            return false;
    }
    if (semaphores[0] == semaphores[1])
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        if (lock->wait(semaphores[i], 0) != 0) {
            fpl_display_native_lock_release(lock);
            return false;
        }
        lock->held[lock->count++] = semaphores[i];
    }
    return true;
}
