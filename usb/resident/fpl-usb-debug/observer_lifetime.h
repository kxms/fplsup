#ifndef FPL_OBSERVER_LIFETIME_H
#define FPL_OBSERVER_LIFETIME_H
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/* State belongs to resident storage. A permanent entry calls enter before
 * reading the module entry pointer. A permanent exit calls leave only after
 * its last instruction or data reference to the module. */
struct fpl_observer_lifetime {
    _Atomic uint32_t state;
};

#define FPL_OBSERVER_CLOSED UINT32_C(0x80000000)

#ifdef FPL_OBSERVER_LOCAL_CORE
extern uint32_t fpl_observer_owner_core;
static inline uint32_t fpl_observer_core(void)
{
    uint32_t id;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(id));
    return id & UINT32_C(0x00ffffff);
}

static inline uint32_t fpl_observer_mask(void)
{
    return ((uint32_t(*)(void))0xc000ec14u)();
}

static inline void fpl_observer_unmask(uint32_t mask)
{
    ((void(*)(uint32_t))0xc000ec24u)(mask);
}

static inline bool fpl_observer_enter(struct fpl_observer_lifetime *lifetime)
{
    if (fpl_observer_core() != fpl_observer_owner_core)
        return false;
    uint32_t mask = fpl_observer_mask();
    uint32_t state = atomic_load_explicit(&lifetime->state, memory_order_relaxed);
    bool admitted = state < FPL_OBSERVER_CLOSED - 1u;
    if (admitted)
        atomic_store_explicit(&lifetime->state, state + 1u, memory_order_release);
    fpl_observer_unmask(mask);
    return admitted;
}

static inline void fpl_observer_leave(struct fpl_observer_lifetime *lifetime)
{
    /* A migrated caller leaves its original reference pinned. */
    if (fpl_observer_core() != fpl_observer_owner_core)
        return;
    uint32_t mask = fpl_observer_mask();
    uint32_t state = atomic_load_explicit(&lifetime->state, memory_order_relaxed);
    if (state & ~FPL_OBSERVER_CLOSED)
        atomic_store_explicit(&lifetime->state, state - 1u, memory_order_release);
    fpl_observer_unmask(mask);
}

static inline void fpl_observer_close(struct fpl_observer_lifetime *lifetime)
{
    if (fpl_observer_core() != fpl_observer_owner_core)
        return;
    uint32_t mask = fpl_observer_mask();
    uint32_t state = atomic_load_explicit(&lifetime->state, memory_order_relaxed);
    atomic_store_explicit(&lifetime->state, state | FPL_OBSERVER_CLOSED, memory_order_release);
    fpl_observer_unmask(mask);
}
#else
static inline bool fpl_observer_enter(struct fpl_observer_lifetime *lifetime)
{
    uint32_t state = atomic_load_explicit(&lifetime->state, memory_order_acquire);
    /* Observation must not stall an original camera task if the exclusive
     * monitor repeatedly fails. An unadmitted observation uses stock code. */
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (state >= FPL_OBSERVER_CLOSED - 1u)
            return false;
        if (atomic_compare_exchange_weak_explicit(&lifetime->state, &state, state + 1u,
                                                  memory_order_acq_rel, memory_order_acquire))
            return true;
    }
    return false;
}

static inline void fpl_observer_leave(struct fpl_observer_lifetime *lifetime)
{
    uint32_t state = atomic_load_explicit(&lifetime->state, memory_order_acquire);
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (!(state & ~FPL_OBSERVER_CLOSED))
            return;
        if (atomic_compare_exchange_weak_explicit(&lifetime->state, &state, state - 1u,
                                                  memory_order_acq_rel, memory_order_acquire))
            return;
    }
    /* A failed decrement leaves the slot pinned and returns to stock. */
}

static inline void fpl_observer_close(struct fpl_observer_lifetime *lifetime)
{
    uint32_t state = atomic_load_explicit(&lifetime->state, memory_order_acquire);
    for (unsigned attempt = 0; attempt < 4 && !(state & FPL_OBSERVER_CLOSED); ++attempt)
        if (atomic_compare_exchange_weak_explicit(&lifetime->state, &state,
                                                  state | FPL_OBSERVER_CLOSED,
                                                  memory_order_acq_rel, memory_order_acquire))
            return;
}

#endif

static inline bool fpl_observer_drained(const struct fpl_observer_lifetime *lifetime)
{
    return atomic_load_explicit(&lifetime->state, memory_order_acquire) == FPL_OBSERVER_CLOSED;
}
typedef void (*fpl_observer_callback)(uint32_t, uint32_t, uint32_t);

struct fpl_resident_observer {
    struct fpl_observer_lifetime lifetime;
    fpl_observer_callback callback;
};

/* Registration is serialized by the loader. Open only before publishing the
 * permanent firmware hook, with no previous registration still reachable. */
void fpl_resident_observer_open(struct fpl_resident_observer *, fpl_observer_callback);
void fpl_resident_observer_dispatch(struct fpl_resident_observer *,
                                    uint32_t, uint32_t, uint32_t);
bool fpl_resident_observer_detach(struct fpl_resident_observer *);
#endif
