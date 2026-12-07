#ifndef FPL_DISPLAY_MENU_BRIDGE_H
#define FPL_DISPLAY_MENU_BRIDGE_H

#include "menu_settings.h"

#include <stdatomic.h>

/* One GUI-thread writer publishes settings; the picture callback consumes a
 * stable snapshot and applies it through FPL_DISPLAY_SETTINGS. */
struct fpl_display_menu_bridge {
    atomic_uint sequence;
    atomic_uint squeeze_milli;
    atomic_uint flags;
};

void fpl_display_menu_bridge_init(struct fpl_display_menu_bridge *bridge,
                                  const struct fpl_display_menu_settings *settings);
bool fpl_display_menu_bridge_select(struct fpl_display_menu_bridge *bridge,
                                    enum fpl_display_menu_control control,
                                    uint32_t selection);
bool fpl_display_menu_bridge_publish(struct fpl_display_menu_bridge *bridge,
                                     const struct fpl_display_menu_settings *settings);
bool fpl_display_menu_bridge_read(const struct fpl_display_menu_bridge *bridge,
                                  uint32_t applied_sequence,
                                  uint32_t *snapshot_sequence,
                                  struct fpl_display_menu_settings *settings);
bool fpl_display_menu_bridge_applied(const struct fpl_display_menu_bridge *bridge,
                                     uint32_t sequence);

#endif
