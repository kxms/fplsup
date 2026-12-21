#ifndef FPL_CHAIN_HOST_H
#define FPL_CHAIN_HOST_H
#include "chain_service.h"
#include "plugin.h"
#include <stdbool.h>
#include <stdatomic.h>

/* Registration and retirement are serialized by the resident worker.
 * Only the generation is observable from other tasks. */
struct fpl_chain_host {
    const FplLoaderApi *owner;
    _Atomic uint32_t generation;
    bool attempted;
};

static inline bool fpl_chain_ready(struct fpl_chain_host *host, unsigned used,
                                   bool stopping, bool uploading)
{
    if (stopping || host->attempted)
        return false;
    if (used)
        host->attempted = true;
    return !used && !uploading;
}

static inline bool fpl_chain_gui_ready(const uint32_t gui[32], bool display_fallback)
{
    return !gui[2] && gui[21] &&
        (gui[9] || (display_fallback && !gui[10] && !gui[18]));
}

static inline void fpl_chain_commit(struct fpl_chain_host *host,
                                     const struct fpl_plugin_slot *slot)
{
    host->owner = &slot->api;
    atomic_store_explicit(&host->generation, slot->load_generation, memory_order_release);
}

extern _Atomic uint32_t fpl_resident_save_active;
extern int (*fpl_resident_wait_admission)(void);

/* Called only after all native gates for this owner have drained. */
static inline void fpl_chain_release(struct fpl_chain_host hosts[FPL_CHAIN_COUNT],
                                     const FplLoaderApi *owner)
{
    if (!owner)
        return;
    for (unsigned i = 0; i < FPL_CHAIN_COUNT; ++i) {
        if (hosts[i].owner != owner)
            continue;
        if (i == FPL_CAPTURE) {
            atomic_store_explicit(&fpl_resident_save_active, 0, memory_order_release);
            fpl_resident_wait_admission = 0;
        }
        hosts[i].owner = 0;
        atomic_store_explicit(&hosts[i].generation, 0, memory_order_release);
    }
}

static inline void fpl_observer_retirement_ready(struct fpl_plugin_slot *slot,
                                                  const FplLoaderApi *api)
{
    if (api == &slot->api && slot->state == 3 && !slot->retirement_task)
        slot->observer_retirement_ready = 1;
}

static inline bool fpl_retire_observer(struct fpl_plugin_manager *manager,
        uint32_t base, uint32_t generation, const FplLoaderApi *owner,
        bool (*quiet)(void *), enum dng_image_release_result (*release)(void *), void *ctx)
{
    if (!manager->used || manager->used > FPL_PLUGIN_SLOTS || owner || !generation)
        return false;
    struct fpl_plugin_slot *slot = &manager->slots[manager->used - 1];
    if (slot->base != base || slot->load_generation != generation ||
        !slot->observer_retirement_ready || slot->state != 4 ||
        slot->retirement_task || slot->api.restore_failed || !quiet(ctx))
        return false;
    enum dng_image_release_result result = release(ctx);
    if (result == DNG_IMAGE_UNKNOWN) {
        slot->api = (FplLoaderApi){0};
        slot->restart = 0;
        slot->state = FPL_PLUGIN_QUARANTINED;
    }
    if (result != DNG_IMAGE_FREED)
        return false;
    *slot = (struct fpl_plugin_slot){0};
    manager->used--;
    return true;
}

#ifdef FPL_RESIDENT_DISPLAY_HOOKS
#include "../aux/aux_resident_gate.h"

struct fpl_display_gates {
    struct aux_resident_gate *picture, *touch, *gui;
};

static inline bool fpl_display_open(struct fpl_chain_host *host,
                                    const struct fpl_plugin_slot *slot,
                                    const struct fpl_display_gates *gates,
                                    aux_resident_callback frame,
                                    aux_resident_callback touch,
                                    aux_resident_callback gui)
{
    if (host->owner || !aux_resident_gate_open(gates->picture, frame))
        return false;
    if (aux_resident_gate_open(gates->touch, touch)) {
        if (aux_resident_gate_open(gates->gui, gui)) {
            fpl_chain_commit(host, slot);
            return true;
        }
        (void)aux_resident_gate_close(gates->touch);
    }
    (void)aux_resident_gate_close(gates->picture);
    return false;
}

static inline bool fpl_display_close(struct fpl_chain_host hosts[FPL_CHAIN_COUNT],
                                     const FplLoaderApi *owner,
                                     const struct fpl_display_gates *gates)
{
    if (!owner || hosts[FPL_DISPLAY].owner != owner)
        return false;
    /* Fence all three producers even if the first one is still running. */
    bool a = aux_resident_gate_close(gates->picture);
    bool b = aux_resident_gate_close(gates->touch);
    bool c = aux_resident_gate_close(gates->gui);
    if (!(a && b && c))
        return false;
    fpl_chain_release(hosts, owner);
    return true;
}
#endif
#endif
