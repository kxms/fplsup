#include "plugin.h"
#include "dng_slot_retirement.c"

/* Resident-side adapter prototype. Caller serializes loader operations and
 * retains an independent proof record until the release has finished. */
bool dng_retire_loader_top(struct fpl_plugin_manager *manager,
                           uint32_t expected_base, uint32_t expected_generation, uint32_t task,
                           struct dng_retirement *retirement,
                           const struct dng_retirement_ops *ops,
                           void *context)
{
    if (!manager || !manager->used || manager->used > FPL_PLUGIN_SLOTS ||
        !retirement || retirement->state == DNG_RELEASED ||
        (retirement->slot_base && (retirement->slot_base != expected_base ||
                                   retirement->slot_generation != expected_generation)))
        return false;
    struct fpl_plugin_slot *slot = &manager->slots[manager->used - 1];
    uint32_t expected_state = retirement->state == DNG_TASK_DELETED ?
                              FPL_PLUGIN_RETIRING : 4;
    if (!expected_base || slot->base != expected_base || slot->state != expected_state ||
        !expected_generation || slot->load_generation != expected_generation ||
        !task || task == UINT32_MAX || slot->retirement_task != task ||
        slot->error || !slot->image)
        return false;

    retirement->slot_base = expected_base;
    retirement->slot_generation = expected_generation;
    if (!dng_retire_slot(retirement, task, ops, context)) {
        if (retirement->state == DNG_QUARANTINED) {
            slot->api = (FplLoaderApi){0};
            slot->restart = 0;
            slot->state = FPL_PLUGIN_QUARANTINED;
        } else if (retirement->state == DNG_TASK_DELETED) {
            slot->state = FPL_PLUGIN_RETIRING;
        }
        return false;
    }

    *slot = (struct fpl_plugin_slot){0};
    manager->used--;
    return true;
}
