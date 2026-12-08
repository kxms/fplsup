#include "menu_bridge.h"

void fpl_display_menu_bridge_init(struct fpl_display_menu_bridge *bridge,
                                  const struct fpl_display_menu_settings *settings)
{
    if (!bridge || !fpl_display_menu_valid(settings))
        return;
    atomic_init(&bridge->sequence, 2u);
    atomic_init(&bridge->squeeze_milli, settings->squeeze_milli);
    atomic_init(&bridge->flags, settings->flags);
}

bool fpl_display_menu_bridge_select(struct fpl_display_menu_bridge *bridge,
                                    enum fpl_display_menu_control control,
                                    uint32_t selection)
{
    if (!bridge)
        return false;
    struct fpl_display_menu_settings settings = {
        .squeeze_milli = atomic_load_explicit(&bridge->squeeze_milli, memory_order_relaxed),
        .flags = atomic_load_explicit(&bridge->flags, memory_order_relaxed),
    };
    if (!fpl_display_menu_select(&settings, control, selection))
        return false;

    /* Native GUI callbacks are serialized on the DrawMgr thread, so there is
     * one writer. */
    return fpl_display_menu_bridge_publish(bridge, &settings);
}

bool fpl_display_menu_bridge_publish(struct fpl_display_menu_bridge *bridge,
                                     const struct fpl_display_menu_settings *settings)
{
    if (!bridge || !fpl_display_menu_valid(settings))
        return false;
    uint32_t sequence = atomic_load_explicit(&bridge->sequence, memory_order_seq_cst);
    if (sequence & 1u)
        return false;

    atomic_store_explicit(&bridge->sequence, sequence + 1u, memory_order_seq_cst);
    atomic_store_explicit(&bridge->squeeze_milli, settings->squeeze_milli, memory_order_seq_cst);
    atomic_store_explicit(&bridge->flags, settings->flags, memory_order_seq_cst);
    atomic_store_explicit(&bridge->sequence, sequence + 2u, memory_order_seq_cst);
    return true;
}

bool fpl_display_menu_bridge_read(const struct fpl_display_menu_bridge *bridge,
                                  uint32_t applied_sequence,
                                  uint32_t *snapshot_sequence,
                                  struct fpl_display_menu_settings *settings)
{
    if (!bridge || !snapshot_sequence || !settings)
        return false;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        const uint32_t before = atomic_load_explicit(&bridge->sequence, memory_order_seq_cst);
        if (before & 1u)
            continue;
        const struct fpl_display_menu_settings snapshot = {
            .squeeze_milli = atomic_load_explicit(&bridge->squeeze_milli, memory_order_seq_cst),
            .flags = atomic_load_explicit(&bridge->flags, memory_order_seq_cst),
        };
        const uint32_t after = atomic_load_explicit(&bridge->sequence, memory_order_seq_cst);
        if (before == after && fpl_display_menu_valid(&snapshot)) {
            *settings = snapshot;
            if (after == applied_sequence)
                return false;
            *snapshot_sequence = after;
            return true;
        }
    }
    return false;
}

bool fpl_display_menu_bridge_applied(const struct fpl_display_menu_bridge *bridge,
                                     uint32_t sequence)
{
    return bridge && !(sequence & 1u) &&
           atomic_load_explicit(&bridge->sequence, memory_order_seq_cst) == sequence;
}
