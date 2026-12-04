#include "observer.h"

static bool acquire(struct fpl_display_observer *observer)
{
    return observer && observer->begin && observer->end &&
           observer->begin(observer->lock_context);
}

bool fpl_display_observer_open(struct fpl_display_observer *observer,
                               const void *owner, fpl_display_callback callback, void *context)
{
    if (!owner || !callback || !acquire(observer))
        return false;
    const bool available = !observer->owner && !observer->references;
    if (available) {
        observer->owner = owner;
        observer->callback = callback;
        observer->context = context;
        observer->closing = false;
    }
    observer->end(observer->lock_context);
    return available;
}

uint32_t fpl_display_observer_dispatch(struct fpl_display_observer *observer,
                                      unsigned event, void *data)
{
    if (!acquire(observer))
        return 0;
    if (!observer->owner || observer->closing || observer->references == UINT32_MAX) {
        observer->end(observer->lock_context);
        return 0;
    }
    ++observer->references;
    const fpl_display_callback callback = observer->callback;
    void *context = observer->context;
    observer->end(observer->lock_context);

    const uint32_t result = callback(context, event, data);
    if (acquire(observer)) {
        --observer->references;
        observer->end(observer->lock_context);
    }
    /* Failed reacquisition retains the reference and pins the module. */
    return result;
}

bool fpl_display_observer_close(struct fpl_display_observer *observer, const void *owner)
{
    if (!owner || !acquire(observer))
        return false;
    bool drained = !observer->owner;
    if (observer->owner == owner) {
        observer->closing = true;
        drained = !observer->references;
        if (drained) {
            observer->owner = 0;
            observer->callback = 0;
            observer->context = 0;
        }
    }
    observer->end(observer->lock_context);
    return drained;
}
