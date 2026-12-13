#ifndef FPL_DISPLAY_SLOTS_PLATFORM_H
#define FPL_DISPLAY_SLOTS_PLATFORM_H

#include "display_slots.h"
#include "menu_bridge.h"
#include "menu_native.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

enum { FPL_EDITING_CUSTOM_UNSET = 0xFFFFu };

static inline uint32_t fpl_display_editing_custom(uint32_t editing, uint32_t live)
{
    if (editing == FPL_EDITING_CUSTOM_UNSET || (editing == 0u && live < FPL_DISPLAY_SLOT_CUSTOMS))
        return live < FPL_DISPLAY_SLOT_CUSTOMS ? live : FPL_DISPLAY_SLOT_NONE;
    return editing < FPL_DISPLAY_SLOT_CUSTOMS ? editing : FPL_DISPLAY_SLOT_NONE;
}

struct fpl_display_slots_platform {
    struct fpl_display_slots slots;
    struct fpl_display_menu_bridge *bridge;
    struct fpl_display_menu_native *native_menu;
    const _Atomic bool *stopping;
    _Atomic bool task_active;
    _Atomic bool task_exited;
    bool task_started;
#ifdef FPL_DISPLAY_HDR_QUALITY
    atomic_uint hdr_preference;
    unsigned hdr_saved, hdr_last_attempted, hdr_save_failures;
    const atomic_uint *hdr_strength;
    const atomic_uint *hdr_jpeg_quality;
    unsigned hdr_settings_saved, hdr_settings_last_attempted, hdr_settings_save_failures;
#endif
};

bool fpl_display_slots_firmware_ok(void);
void fpl_display_slots_platform_init(struct fpl_display_slots_platform *platform,
                                     struct fpl_display_menu_bridge *bridge,
                                     struct fpl_display_menu_native *native_menu,
                                     const _Atomic bool *stopping,
                                     uint32_t feature_mask);
void fpl_display_slots_task_entry(void *context);

#endif
