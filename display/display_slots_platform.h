#ifndef FPL_DISPLAY_SLOTS_PLATFORM_H
#define FPL_DISPLAY_SLOTS_PLATFORM_H

#include "display_slots.h"
#include "menu_bridge.h"
#include "menu_native.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

struct fpl_display_slots_platform {
    struct fpl_display_slots slots;
    struct fpl_display_menu_bridge *bridge;
    struct fpl_display_menu_native *native_menu;
    const _Atomic bool *stopping;
    _Atomic bool task_active;
    _Atomic bool task_exited;
    bool task_started;
};

bool fpl_display_slots_firmware_ok(void);
void fpl_display_slots_platform_init(struct fpl_display_slots_platform *platform,
                                     struct fpl_display_menu_bridge *bridge,
                                     struct fpl_display_menu_native *native_menu,
                                     const _Atomic bool *stopping,
                                     uint32_t feature_mask);
void fpl_display_slots_task_entry(void *context);

#endif
