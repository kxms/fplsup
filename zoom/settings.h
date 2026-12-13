#ifndef FPL_ZOOM_SETTINGS_H
#define FPL_ZOOM_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

enum {
    FPL_ZOOM_ENABLED = 1u,
    FPL_ZOOM_LIMIT_3X = 2u,
    FPL_ZOOM_KEEP_WIDE = 4u,
    FPL_ZOOM_SHOW_COMBINED = 8u,
    FPL_ZOOM_SETTINGS_MASK = 15u,
    FPL_ZOOM_DEFAULT = FPL_ZOOM_KEEP_WIDE | FPL_ZOOM_SHOW_COMBINED,
    FPL_ZOOM_CFG_WORDS = 5,
};
#define FPL_ZOOM_CFG_PATH "\\FPLZOOM.CFG"
#define FPL_ZOOM_CFG_MAGIC UINT32_C(0x31435a46) /* FZC1 */

static inline bool fpl_zoom_settings_valid(uint32_t settings)
{
    return !(settings & ~FPL_ZOOM_SETTINGS_MASK);
}

static inline bool fpl_zoom_display_focal(uint32_t optical_tenths, uint32_t percent,
                                          uint32_t settings, uint32_t *display_tenths)
{
    if (!display_tenths || !fpl_zoom_settings_valid(settings) ||
        !(settings & FPL_ZOOM_ENABLED) || !(settings & FPL_ZOOM_SHOW_COMBINED) ||
        !optical_tenths || optical_tenths > UINT16_MAX || percent < 100u || percent > 300u)
        return false;
    const uint32_t tenths = (optical_tenths * percent + 50u) / 100u;
    *display_tenths = ((tenths + 5u) / 10u) * 10u;
    return true;
}

static inline void fpl_zoom_settings_encode(uint32_t settings, uint32_t words[FPL_ZOOM_CFG_WORDS])
{
    words[0] = FPL_ZOOM_CFG_MAGIC;
    words[1] = 1u;
    words[2] = settings;
    words[3] = 0u;
    words[4] = words[0] ^ words[1] ^ words[2];
}

static inline bool fpl_zoom_settings_decode(const uint32_t words[FPL_ZOOM_CFG_WORDS], uint32_t *settings)
{
    if (!settings || words[0] != FPL_ZOOM_CFG_MAGIC || words[1] != 1u ||
        !fpl_zoom_settings_valid(words[2]) || words[3] ||
        words[4] != (words[0] ^ words[1] ^ words[2]))
        return false;
    *settings = words[2];
    return true;
}

/* Only called on the existing resident worker, never on a lens/frame/UI callback. */
bool fpl_zoom_settings_io(uint32_t words[FPL_ZOOM_CFG_WORDS], bool writing);

#endif
