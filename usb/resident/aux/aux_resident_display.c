#include "aux_resident_gate.h"
#ifdef FPL_RESIDENT_LUT_BOOT
#include "lut_boot.h"
#endif

extern uint32_t aux_resident_picture_fallback(const struct aux_resident_call *);
extern uint32_t aux_resident_touch_fallback(const struct aux_resident_call *);
extern uint32_t fpl_preview_call_preserving_vfp(uint32_t (*)(void *), void *);
extern uint32_t fpl_gui_call_preserving_vfp(uint32_t (*)(void *), void *);

enum display_entry_state {
    DISPLAY_ENTERED = 1,
    DISPLAY_OTHER_CORE,
    DISPLAY_GATE_REJECTED,
    DISPLAY_ADMITTED,
    DISPLAY_INVALID_PICTURE = 6,
};

struct display_entry_report {
    _Atomic uint32_t core;
    _Atomic uint32_t state;
};

static struct display_entry_report picture_report, touch_report, gui_report;
_Atomic uint32_t aux_resident_gui_pending;

static void record_entry(struct display_entry_report *report)
{
#ifdef FPL_OBSERVER_LOCAL_CORE
    atomic_store_explicit(&report->core, fpl_observer_core(), memory_order_relaxed);
#endif
    atomic_store_explicit(&report->state, DISPLAY_ENTERED, memory_order_release);
}

static int enter_display(struct aux_resident_gate *gate, struct aux_resident_lease *lease,
                         struct display_entry_report *report)
{
    const int admitted = aux_resident_gate_begin(gate, lease);
    uint32_t state = admitted ? DISPLAY_ADMITTED : DISPLAY_GATE_REJECTED;
#ifdef FPL_OBSERVER_LOCAL_CORE
    if (!admitted && fpl_observer_core() != fpl_observer_owner_core)
        state = DISPLAY_OTHER_CORE;
#endif
    atomic_store_explicit(&report->state, state, memory_order_release);
    return admitted;
}

void aux_resident_display_report(uint32_t out[8])
{
    out[0] = 0x31505344u; /* DSP1 */
#ifdef FPL_OBSERVER_LOCAL_CORE
    out[1] = fpl_observer_owner_core;
#else
    out[1] = UINT32_MAX;
#endif
    out[2] = atomic_load_explicit(&picture_report.state, memory_order_acquire);
    out[3] = atomic_load_explicit(&picture_report.core, memory_order_relaxed);
    out[4] = atomic_load_explicit(&touch_report.state, memory_order_acquire);
    out[5] = atomic_load_explicit(&touch_report.core, memory_order_relaxed);
    out[6] = atomic_load_explicit(&gui_report.state, memory_order_acquire);
    out[7] = atomic_load_explicit(&gui_report.core, memory_order_relaxed);
}

static uint32_t invoke_vfp(const struct aux_resident_lease *lease,
                           const struct aux_resident_call *call)
{
    return fpl_preview_call_preserving_vfp((uint32_t (*)(void *))lease->callback,
                                           (void *)call);
}

static int picture_span(uint32_t address, uint32_t size)
{
    return !(address & 3u) &&
           ((address >= 0x40000000u && address <= 0x80000000u - size) ||
            (address >= 0xc3000000u && address <= 0xc8000000u - size));
}

uint32_t aux_resident_picture_call(struct aux_resident_gate *gate,
                                   const struct aux_resident_call *call)
{
    if (!call)
        return 0;
    /* The dispatcher reaches this call after either picture preparation
     * path. r0 is the dispatcher; r1 addresses its local message pointer. */
    if (call->origin == 0xc02ec378u && call->args[2] == 0) {
        record_entry(&picture_report);
        struct aux_resident_lease lease = {0};
        if (enter_display(gate, &lease, &picture_report)) {
            const uint32_t argument = call->args[1];
            const uint32_t message = picture_span(argument, 4)
                ? *(const uint32_t *)(uintptr_t)argument : 0;
            if (picture_span(message, 0xa4)) {
                struct aux_resident_call observed = *call;
                observed.args[1] = message + 8;
                observed.phase = 1;
                (void)invoke_vfp(&lease, &observed);
            } else {
                atomic_store_explicit(&picture_report.state, DISPLAY_INVALID_PICTURE,
                                      memory_order_release);
            }
            aux_resident_gate_end(&lease);
        }
    }
    return aux_resident_picture_fallback(call);
}

uint32_t aux_resident_touch_call(struct aux_resident_gate *gate,
                                 const struct aux_resident_call *call)
{
    if (!call)
        return 0;
    record_entry(&touch_report);
    struct aux_resident_lease lease = {0};
    if (enter_display(gate, &lease, &touch_report)) {
        (void)invoke_vfp(&lease, call);
        aux_resident_gate_end(&lease);
    }
    return ((uint32_t (*)(const struct aux_resident_call *))
            (uintptr_t)aux_resident_touch_fallback)(call);
}

uint32_t aux_resident_gui_call(struct aux_resident_gate *gate,
                               const struct aux_resident_call *call)
{
    if (!call || call->origin != FPL_DISPLAY_GUI_IDLE)
        return 0;
#ifdef FPL_RESIDENT_LUT_BOOT
    if (fpl_lut_boot_pending(fpl_observer_core()))
        (void)fpl_gui_call_preserving_vfp(fpl_lut_boot_gui, 0);
#endif
    if (!atomic_load_explicit(&aux_resident_gui_pending, memory_order_acquire))
        return 0;
    record_entry(&gui_report);
    struct aux_resident_lease lease = {0};
    if (enter_display(gate, &lease, &gui_report)) {
        atomic_store_explicit(&aux_resident_gui_pending, 0, memory_order_release);
        if (fpl_gui_call_preserving_vfp((uint32_t (*)(void *))lease.callback, (void *)call))
            atomic_store_explicit(&aux_resident_gui_pending, 1, memory_order_release);
        aux_resident_gate_end(&lease);
    }
    return 0;
}
