#ifndef FPL_DISPLAY_MENU_SETTINGS_H
#define FPL_DISPLAY_MENU_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

enum fpl_display_menu_control {
    FPL_DISPLAY_MENU_FLIP,
    FPL_DISPLAY_MENU_DESQUEEZE,
    FPL_DISPLAY_MENU_TAP_ZOOM,
};

/* Stable eight-byte wire format shared by USB configuration and the future
 * native menu adapter. flags: bit 0 mirror, bit 1 rotate 180, bit 2 tap zoom. */
struct fpl_display_menu_settings {
    uint32_t squeeze_milli;
    uint32_t flags;
};

void fpl_display_menu_defaults(struct fpl_display_menu_settings *settings);
bool fpl_display_menu_valid(const struct fpl_display_menu_settings *settings);
bool fpl_display_menu_select(struct fpl_display_menu_settings *settings,
                             enum fpl_display_menu_control control,
                             uint32_t selection);
bool fpl_display_menu_selection_get(const struct fpl_display_menu_settings *settings,
                                    enum fpl_display_menu_control control,
                                    uint32_t *selection);
struct fpl_display_menu_settings fpl_display_menu_mask_features(
    const struct fpl_display_menu_settings *settings, uint32_t feature_mask);
bool fpl_display_menu_decode(struct fpl_display_menu_settings *settings,
                             const uint8_t *bytes, uint32_t size);
void fpl_display_menu_encode(const struct fpl_display_menu_settings *settings,
                             uint8_t bytes[8]);

#endif
