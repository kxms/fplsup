#include "observer_lifetime.h"


_Atomic uint32_t fpl_resident_save_active;

void fpl_resident_observer_open(struct fpl_resident_observer *observer,
                                fpl_observer_callback callback)
{
    observer->callback = callback;
    atomic_store_explicit(&observer->lifetime.state, 0, memory_order_release);
}

void fpl_resident_observer_dispatch(struct fpl_resident_observer *observer,
                                    uint32_t a, uint32_t b, uint32_t c)
{
    if (!fpl_observer_enter(&observer->lifetime))
        return;
    fpl_observer_callback callback = observer->callback;
    if (callback)
        callback(a, b, c);
    fpl_observer_leave(&observer->lifetime);
}

bool fpl_resident_observer_detach(struct fpl_resident_observer *observer)
{
    fpl_observer_close(&observer->lifetime);
    if (!fpl_observer_drained(&observer->lifetime))
        return false;
    observer->callback = 0;
    return true;
}

/* Initially closed. The loader may publish a module callback only through an
 * explicit registration, before any of these veneers is installed. */
struct fpl_resident_observer fpl_resident_producer = {{FPL_OBSERVER_CLOSED}, 0};
struct fpl_resident_observer fpl_resident_consumer = {{FPL_OBSERVER_CLOSED}, 0};
struct fpl_resident_observer fpl_resident_stage2 = {{FPL_OBSERVER_CLOSED}, 0};

uint32_t fpl_resident_observer_abi;

void fpl_resident_producer_callback(uint32_t a, uint32_t b, uint32_t c, uint32_t origin)
{
    if (atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire))
        fpl_resident_observer_dispatch(&fpl_resident_producer, a, b,
                                      fpl_resident_observer_abi >= 4u && c == 1u ? origin : c);
}

void fpl_resident_consumer_callback(uint32_t a, uint32_t b, uint32_t c)
{
    if (atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire))
        fpl_resident_observer_dispatch(&fpl_resident_consumer, a, b, c);
}

void fpl_resident_stage2_callback(uint32_t a, uint32_t b, uint32_t c)
{
    if (atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire))
        fpl_resident_observer_dispatch(&fpl_resident_stage2, a, b, c);
}

struct fpl_resident_observer fpl_resident_wait = {{FPL_OBSERVER_CLOSED}, 0};
int (*fpl_resident_wait_admission)(void);

int fpl_resident_wait_admit(void)
{
    if (!atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire) ||
        !fpl_observer_enter(&fpl_resident_wait.lifetime))
        return 0;
    if (fpl_resident_wait_admission && fpl_resident_wait_admission())
        return 1;
    fpl_observer_leave(&fpl_resident_wait.lifetime);
    return 0;
}

void fpl_resident_wait_observe(uint32_t origin, uint32_t status)
{
    fpl_resident_wait.callback(origin, status, 0);
    fpl_observer_leave(&fpl_resident_wait.lifetime);
}

struct fpl_resident_observer fpl_resident_resize = {{FPL_OBSERVER_CLOSED}, 0};

void fpl_resident_resize_callback(uint32_t a, uint32_t b, uint32_t c)
{
    if (atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire))
        fpl_resident_observer_dispatch(&fpl_resident_resize, a, b, c);
}

struct fpl_resident_observer fpl_resident_transfer = {{FPL_OBSERVER_CLOSED}, 0};

void fpl_resident_transfer_callback(uint32_t a, uint32_t b, uint32_t c)
{
    if (atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire))
        fpl_resident_observer_dispatch(&fpl_resident_transfer, a, b, c);
}

struct fpl_resident_observer fpl_resident_encoder = {{FPL_OBSERVER_CLOSED}, 0};

void fpl_resident_encoder_callback(uint32_t a, uint32_t b, uint32_t c)
{
    if (atomic_load_explicit(&fpl_resident_save_active, memory_order_acquire))
        fpl_resident_observer_dispatch(&fpl_resident_encoder, a, b, c);
}

struct fpl_resident_observer fpl_resident_index = {{FPL_OBSERVER_CLOSED}, 0};
struct fpl_resident_observer fpl_resident_scope = {{FPL_OBSERVER_CLOSED}, 0};

static void dispatch_four(struct fpl_resident_observer *observer,
                          uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (!fpl_observer_enter(&observer->lifetime)) {
        return;
    }
    void (*callback)(uint32_t,uint32_t,uint32_t,uint32_t) =
        (void (*)(uint32_t,uint32_t,uint32_t,uint32_t))observer->callback;
    if (callback)
        callback(a, b, c, d);
    fpl_observer_leave(&observer->lifetime);
}

void fpl_resident_index_callback(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    dispatch_four(&fpl_resident_index, a, b, c, d);
}

void fpl_resident_scope_callback(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    if (!fpl_observer_enter(&fpl_resident_scope.lifetime))
        return;
    int (*callback)(uint32_t,uint32_t,uint32_t,uint32_t) =
        (int (*)(uint32_t,uint32_t,uint32_t,uint32_t))fpl_resident_scope.callback;
    if (callback && callback(a, b, c, d))
        atomic_store_explicit(&fpl_resident_save_active, 1, memory_order_release);
    fpl_observer_leave(&fpl_resident_scope.lifetime);
}

struct fpl_resident_observer fpl_resident_still = {{FPL_OBSERVER_CLOSED}, 0};

struct fpl_resident_observer fpl_resident_still_result = {{FPL_OBSERVER_CLOSED}, 0};

struct fpl_resident_observer fpl_resident_writer = {{FPL_OBSERVER_CLOSED}, 0};
struct fpl_resident_observer fpl_resident_bayer_submit = {{FPL_OBSERVER_CLOSED}, 0};
void fpl_resident_bayer_submit_callback(uint32_t request)
{
    fpl_resident_observer_dispatch(&fpl_resident_bayer_submit, request, 0, 0);
}
void fpl_resident_still_callback(uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    dispatch_four(&fpl_resident_still,a,b,c,d);
}
void fpl_resident_still_result_callback(uint32_t a,uint32_t b,uint32_t c,uint32_t d)
{
    dispatch_four(&fpl_resident_still_result,a,b,c,d);
}

extern uint64_t fpl_resident_writer_original(uint32_t,uint32_t);
uint64_t fpl_resident_writer_callback(uint32_t a,uint32_t b,uint32_t caller)
{
    if (!fpl_observer_enter(&fpl_resident_writer.lifetime))
        return fpl_resident_writer_original(a,b);
    uint64_t (*callback)(uint32_t,uint32_t,uint32_t) =
        (uint64_t (*)(uint32_t,uint32_t,uint32_t))fpl_resident_writer.callback;
    uint64_t result = callback(a,b,caller);
    fpl_observer_leave(&fpl_resident_writer.lifetime);
    return result;
}

#ifdef FPL_RESIDENT_HDR_GEOMETRY
#include "hdr_geometry_report.h"
struct fpl_resident_observer fpl_resident_geometry[FPL_HDR_RESIDENT_OBSERVERS] = {
    {{FPL_OBSERVER_CLOSED}, 0},
    {{FPL_OBSERVER_CLOSED}, 0},
    {{FPL_OBSERVER_CLOSED}, 0},
    {{FPL_OBSERVER_CLOSED}, 0},
    {{FPL_OBSERVER_CLOSED}, 0},
#ifdef FPL_RESIDENT_PHOTO_ZOOM
    {{FPL_OBSERVER_CLOSED}, 0},
#endif
};

void fpl_resident_geometry_begin_callback(uint32_t frame, uint32_t context, uint32_t caller)
{
    fpl_resident_observer_dispatch(&fpl_resident_geometry[0], frame, context, caller);
}

void fpl_resident_geometry_a_callback(uint32_t data, uint32_t bank, uint32_t request)
{
    fpl_resident_observer_dispatch(&fpl_resident_geometry[1], data, bank, request);
}

void fpl_resident_geometry_b_callback(uint32_t data, uint32_t bank, uint32_t request)
{
    fpl_resident_observer_dispatch(&fpl_resident_geometry[2], data, bank, request);
}

void fpl_resident_jpeg_quality_callback(uint32_t object, uint32_t stack)
{
    fpl_resident_observer_dispatch(&fpl_resident_geometry[3], object, stack, 0u);
}

static void dispatch_window(unsigned index, uint32_t object, uint32_t engine, uint32_t strip)
{
    fpl_resident_observer_dispatch(&fpl_resident_geometry[index], object, engine, strip);
}
void fpl_resident_bayer_window_callback(uint32_t object)
{
    dispatch_window(4u, object, 0u, 0u);
}
#ifdef FPL_RESIDENT_PHOTO_ZOOM
void fpl_resident_bayer_special_callback(uint32_t object, uint32_t engine, uint32_t strip)
{
    dispatch_window(5u, object, engine, strip);
}
#endif

#endif
