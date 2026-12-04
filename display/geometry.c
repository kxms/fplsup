#include "geometry.h"

#include <float.h>

static bool finite_value(double value)
{
    return value >= -DBL_MAX && value <= DBL_MAX;
}

static bool valid_rect(struct fpl_rect r)
{
    return finite_value(r.x) && finite_value(r.y) && r.width > 0 && r.height > 0 &&
           finite_value(r.x + r.width) && r.x + r.width > r.x &&
           finite_value(r.y + r.height) && r.y + r.height > r.y;
}

static double crop_origin(double position, double origin, double span, double width)
{
    const double centered = position - width / 2;
    const double limit = origin + (span - width);
    if (centered < origin)
        return origin;
    return centered < limit ? centered : limit;
}

static bool zoom_crop(struct fpl_rect *out, struct fpl_rect source,
                      unsigned zoom, struct fpl_point focus)
{
    if (zoom != 1 && zoom != 2 && zoom != 4 && zoom != 8)
        return false;
    struct fpl_rect crop = source;
    if (zoom != 1) {
        if (!finite_value(focus.x) || !finite_value(focus.y))
            return false;
        crop.width /= zoom;
        crop.height /= zoom;
        crop.x = crop_origin(focus.x, source.x, source.width, crop.width);
        crop.y = crop_origin(focus.y, source.y, source.height, crop.height);
    }
    if (!valid_rect(crop))
        return false;
    *out = crop;
    return true;
}

bool fpl_view_make(struct fpl_view *out, struct fpl_rect source,
                   struct fpl_rect screen, double squeeze, unsigned zoom,
                   struct fpl_point focus, bool mirror, bool rotate180)
{
    if (!out || !valid_rect(source) || !valid_rect(screen) ||
        !finite_value(squeeze) || squeeze <= 0)
        return false;

    const double display_width = source.width * squeeze;
    if (!finite_value(display_width) || display_width <= 0)
        return false;

    const double scale_x = screen.width / display_width;
    const double scale_y = screen.height / source.height;
    const double fitted_scale = scale_x < scale_y ? scale_x : scale_y;
    const double fitted_width = display_width * fitted_scale;
    const double fitted_height = source.height * fitted_scale;
    const struct fpl_rect fitted = {
        screen.x + (screen.width - fitted_width) / 2,
        screen.y + (screen.height - fitted_height) / 2,
        fitted_width, fitted_height,
    };
    if (!valid_rect(fitted))
        return false;

    struct fpl_rect crop;
    if (!zoom_crop(&crop, source, zoom, focus))
        return false;
    *out = (struct fpl_view){crop, fitted, mirror != rotate180, rotate180};
    return true;
}

bool fpl_view_tap_zoom(const struct fpl_view *current, struct fpl_rect full_source,
                       struct fpl_point tap, unsigned zoom, struct fpl_view *out)
{
    struct fpl_point focus;
    if (!out || !valid_rect(full_source) || !fpl_view_touch(current, tap, &focus))
        return false;
    struct fpl_view next = *current;
    if (!zoom_crop(&next.source, full_source, zoom, focus))
        return false;
    *out = next;
    return true;
}

bool fpl_view_touch(const struct fpl_view *view, struct fpl_point screen,
                    struct fpl_point *source)
{
    if (!view || !source || !valid_rect(view->screen) || !valid_rect(view->source))
        return false;

    const struct fpl_rect r = view->screen;
    double u = (screen.x - r.x) / r.width;
    double v = (screen.y - r.y) / r.height;
    if (!(u >= 0 && u < 1 && v >= 0 && v < 1))
        return false;
    if (view->reverse_x)
        u = 1 - u;
    if (view->reverse_y)
        v = 1 - v;
    *source = (struct fpl_point){
        view->source.x + u * view->source.width,
        view->source.y + v * view->source.height,
    };
    return true;
}

bool fpl_panel_touch_to_screen(int x, int y, bool rotated,
                               struct fpl_rect lcd, struct fpl_point *out)
{
    enum { TOUCH_COLUMNS = 1024, TOUCH_ROWS = 682 };
    if (!out || !valid_rect(lcd) || x < 0 || x >= TOUCH_COLUMNS || y < 0 || y >= TOUCH_ROWS)
        return false;
    if (rotated) {
        x = TOUCH_COLUMNS - 1 - x;
        y = TOUCH_ROWS - 1 - y;
    }
    *out = (struct fpl_point){
        lcd.x + (x + 0.5) * (lcd.width / TOUCH_COLUMNS),
        lcd.y + (y + 0.5) * (lcd.height / TOUCH_ROWS),
    };
    return true;
}

bool fpl_layer_orientation(uint32_t current, unsigned layer,
                            bool horizontal, bool vertical, uint32_t *out)
{
    if (!out || layer >= 6)
        return false;
    unsigned shift = 4 * layer;
    uint32_t bits = (horizontal ? 1u : 0u) | (vertical ? 2u : 0u);
    *out = (current & ~(UINT32_C(3) << shift)) | (bits << shift);
    return true;
}

bool fpl_decode_layer_route(uint16_t outputs, uint32_t mode_register,
                            const uint8_t remap[4], struct fpl_layer_route *out)
{
    static const uint8_t mode_by_field[8] = {0, 3, 3, 1, 4, 3, 3, 3};
    if (!remap || !out)
        return false;

    unsigned mode = mode_by_field[(mode_register >> 12) & 7u];
    if (mode == 1 && (mode_register & (1u << 21)))
        mode = 2;
    *out = (struct fpl_layer_route){
        .outputs = outputs,
        .driver_mode = (uint8_t)mode,
        .remap_state = remap[0],
        .remap_sources = {remap[1], remap[2], remap[3]},
    };
    return true;
}

bool fpl_layer_output(const struct fpl_layer_route *route, unsigned logical,
                      uint8_t *output)
{
    if (!route || !output || logical >= 6)
        return false;
    const uint8_t secondary = route->outputs >> 8;
    if (secondary && logical >= 3 && !(logical == 4 && route->driver_mode == 1))
        *output = secondary;
    else
        *output = (uint8_t)route->outputs;
    return true;
}

static bool is_panel_output(uint8_t output)
{
    return output == 1 || output == 57;
}

bool fpl_panel_output(const struct fpl_layer_route *route, uint8_t *output)
{
    if (!route || !output)
        return false;
    const uint8_t primary = (uint8_t)route->outputs;
    const uint8_t secondary = route->outputs >> 8;
    const bool primary_panel = is_panel_output(primary);
    if (primary_panel == is_panel_output(secondary))
        return false;
    *output = primary_panel ? primary : secondary;
    return true;
}

bool fpl_resolve_layer(const struct fpl_layer_route *route, unsigned logical,
                       unsigned *hardware)
{
    uint8_t output;
    if (!hardware || !fpl_layer_output(route, logical, &output))
        return false;

    *hardware = logical;
    if (route->remap_state == 1 && ((output >= 30 && output <= 34) || output == 43)) {
        for (unsigned i = 0; i < 3; ++i) {
            if (route->remap_sources[i] == logical) {
                *hardware = 2 - i;
                break;
            }
        }
    }
    return true;
}

uint8_t fpl_enabled_hardware_layers(const uint32_t controls[6])
{
    uint8_t enabled = 0;
    for (unsigned i = 0; i < 6; ++i)
        if (controls[i] & 3u)
            enabled |= 1u << i;
    return enabled;
}

uint8_t fpl_display_layer_gates(uint32_t global_control)
{
    return (uint8_t)((global_control & 7u) | ((global_control >> 1) & 0x38u));
}

bool fpl_plan_lcd_orientation(const struct fpl_layer_route *route,
                              struct fpl_lcd_layers roles, uint32_t native_layers,
                              bool native_touch_rotated, bool mirror, bool rotate180,
                              struct fpl_orientation_plan *out)
{
    if (!out || !route || roles.picture >= 6 || (roles.active_mask & ~0x3fu))
        return false;
    unsigned picture = 1u << roles.picture;
    unsigned lcd = picture | roles.overlay_mask;
    if ((lcd & ~roles.active_mask) || (picture & roles.overlay_mask))
        return false;

    struct fpl_orientation_plan plan = {0, 0, native_touch_rotated != rotate180};
    unsigned used_lcd = 0, used_other = 0;
    for (unsigned i = 0; i < 6; ++i) {
        unsigned logical = 1u << i;
        if (!(roles.active_mask & logical))
            continue;
        unsigned layer;
        if (!fpl_resolve_layer(route, i, &layer))
            return false;
        unsigned hardware = 1u << layer;
        if (!(lcd & logical)) {
            used_other |= hardware;
            continue;
        }
        if (used_lcd & hardware)
            return false;
        used_lcd |= hardware;

        unsigned shift = 4 * layer;
        uint32_t toggle = rotate180 ? 3u : 0u;
        if (mirror && logical == picture)
            toggle ^= 1u;
        uint32_t mask = UINT32_C(3) << shift;
        plan.layer_mask |= mask;
        plan.layer_bits |= (native_layers ^ (toggle << shift)) & mask;
    }
    if (used_lcd & used_other)
        return false;
    *out = plan;
    return true;
}
