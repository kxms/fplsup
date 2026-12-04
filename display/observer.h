#ifndef FPL_DISPLAY_OBSERVER_H
#define FPL_DISPLAY_OBSERVER_H

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t (*fpl_display_callback)(void *context, unsigned event, void *data);

/* Resident storage and lock operations outlive every registered module.
 * The lock protects this registry across both display and touch tasks.
 * A failed lock attempt returns promptly to the original camera path. */
struct fpl_display_observer {
    void *lock_context;
    bool (*begin)(void *context);
    void (*end)(void *context);
    const void *owner;
    fpl_display_callback callback;
    void *context;
    uint32_t references;
    bool closing;
};

bool fpl_display_observer_open(struct fpl_display_observer *observer,
                               const void *owner, fpl_display_callback callback, void *context);
uint32_t fpl_display_observer_dispatch(struct fpl_display_observer *observer,
                                      unsigned event, void *data);
/* Stop new callbacks immediately. True authorizes release of this owner.
 * False keeps the owner's code and context resident. Retry after callbacks
 * finish. Calling close while already detached is harmless. */
bool fpl_display_observer_close(struct fpl_display_observer *observer, const void *owner);

#endif
