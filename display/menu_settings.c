#include "menu_settings.h"

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void write_le32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

void fpl_display_menu_defaults(struct fpl_display_menu_settings *settings)
{
    if (settings)
        *settings = (struct fpl_display_menu_settings){1000u, 0u};
}

bool fpl_display_menu_valid(const struct fpl_display_menu_settings *settings)
{
    return settings &&
           (settings->squeeze_milli == 1000u || settings->squeeze_milli == 1333u ||
            settings->squeeze_milli == 1600u || settings->squeeze_milli == 2000u) &&
           !(settings->flags & ~7u);
}

bool fpl_display_menu_select(struct fpl_display_menu_settings *settings,
                             enum fpl_display_menu_control control,
                             uint32_t selection)
{
    if (!fpl_display_menu_valid(settings))
        return false;
    switch (control) {
    case FPL_DISPLAY_MENU_FLIP: {
        if (selection > 3u)
            return false;
        /* Menu order is Off, 180°, Mirror, 180° + Mirror. */
        const uint32_t orientation = selection == 1u ? 2u :
                                     selection == 2u ? 1u :
                                     selection == 3u ? 3u : 0u;
        settings->flags = (settings->flags & ~3u) | orientation;
        return true;
    }
    case FPL_DISPLAY_MENU_DESQUEEZE: {
        static const uint32_t ratios[] = {1000u, 1333u, 1600u, 2000u};
        if (selection >= sizeof ratios / sizeof ratios[0])
            return false;
        settings->squeeze_milli = ratios[selection];
        return true;
    }
    case FPL_DISPLAY_MENU_TAP_ZOOM:
        if (selection > 1u)
            return false;
        settings->flags = selection ? settings->flags | 4u : settings->flags & ~4u;
        return true;
    default:
        return false;
    }
}

bool fpl_display_menu_selection_get(const struct fpl_display_menu_settings *settings,
                                    enum fpl_display_menu_control control,
                                    uint32_t *selection)
{
    if (!selection || !fpl_display_menu_valid(settings))
        return false;
    switch (control) {
    case FPL_DISPLAY_MENU_FLIP: {
        const uint32_t orientation = settings->flags & 3u;
        *selection = orientation == 2u ? 1u :
                     orientation == 1u ? 2u :
                     orientation == 3u ? 3u : 0u;
        return true;
    }
    case FPL_DISPLAY_MENU_DESQUEEZE:
        switch (settings->squeeze_milli) {
        case 1000u: *selection = 0u; return true;
        case 1333u: *selection = 1u; return true;
        case 1600u: *selection = 2u; return true;
        case 2000u: *selection = 3u; return true;
        default: return false;
        }
    case FPL_DISPLAY_MENU_TAP_ZOOM:
        *selection = (settings->flags & 4u) ? 1u : 0u;
        return true;
    default:
        return false;
    }
}

struct fpl_display_menu_settings fpl_display_menu_mask_features(
    const struct fpl_display_menu_settings *settings, uint32_t feature_mask)
{
    struct fpl_display_menu_settings out;
    fpl_display_menu_defaults(&out);
    if (!fpl_display_menu_valid(settings))
        return out;
    if (feature_mask & (1u << FPL_DISPLAY_MENU_DESQUEEZE))
        out.squeeze_milli = settings->squeeze_milli;
    if (feature_mask & (1u << FPL_DISPLAY_MENU_FLIP))
        out.flags |= settings->flags & 3u;
    if (feature_mask & (1u << FPL_DISPLAY_MENU_TAP_ZOOM))
        out.flags |= settings->flags & 4u;
    return out;
}

bool fpl_display_menu_decode(struct fpl_display_menu_settings *settings,
                             const uint8_t *bytes, uint32_t size)
{
    if (!settings || !bytes || size != 8u)
        return false;
    const struct fpl_display_menu_settings decoded = {
        read_le32(bytes), read_le32(bytes + 4),
    };
    if (!fpl_display_menu_valid(&decoded))
        return false;
    *settings = decoded;
    return true;
}

void fpl_display_menu_encode(const struct fpl_display_menu_settings *settings,
                             uint8_t bytes[8])
{
    if (!settings || !bytes)
        return;
    write_le32(bytes, settings->squeeze_milli);
    write_le32(bytes + 4, settings->flags);
}
