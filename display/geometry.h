#ifndef FPL_DISPLAY_GEOMETRY_H
#define FPL_DISPLAY_GEOMETRY_H

#include <stdbool.h>
#include <stdint.h>

struct fpl_point {
    double x, y;
};

struct fpl_rect {
    double x, y, width, height;
};

struct fpl_view {
    struct fpl_rect source;
    struct fpl_rect screen;
    bool reverse_x, reverse_y;
};

/* Source and screen coordinates use continuous pixel boundaries. For example,
 * the center of pixel (0, 0) is (0.5, 0.5). At zoom 1 the focus is ignored.
 * At greater zoom, focus is in the unreflected source coordinate system. */
bool fpl_view_make(struct fpl_view *out, struct fpl_rect source,
                   struct fpl_rect screen, double squeeze, unsigned zoom,
                   struct fpl_point focus, bool mirror, bool rotate180);

/* Points in letterbox bars or outside the output return false. */
bool fpl_view_touch(const struct fpl_view *view, struct fpl_point screen,
                    struct fpl_point *source);

/* Center an absolute zoom level on the tapped point in the current crop.
 * Pass the full source used to build current. Taps outside the image are ignored.
 * out may be the same view as current. */
bool fpl_view_tap_zoom(const struct fpl_view *current, struct fpl_rect full_source,
                       struct fpl_point tap, unsigned zoom, struct fpl_view *out);

/* Map one valid fp L panel sample to the current full LCD viewport.
 * rotated is the native touch rotation state when the sample was taken.
 * Pass the full LCD viewport, including any bars, before fpl_view_touch. */
bool fpl_panel_touch_to_screen(int x, int y, bool rotated,
                               struct fpl_rect lcd, struct fpl_point *out);

/* Compute the orientation bits for one display layer from a fresh snapshot. */
bool fpl_layer_orientation(uint32_t current, unsigned layer,
                            bool horizontal, bool vertical, uint32_t *out);

/* Routing values captured together from the fp L 3.02 display driver.
 * remap_sources are the logical layers routed to hardware layers 2, 1, 0. */
struct fpl_layer_route {
    uint16_t outputs;
    uint8_t driver_mode;
    uint8_t remap_state;
    uint8_t remap_sources[3];
};

/* Decode copied fp L 3.02 output-selector and remap values from the same
 * driver snapshot. mode_register is the native display-mode register. */
bool fpl_decode_layer_route(uint16_t outputs, uint32_t mode_register,
                            const uint8_t remap[4], struct fpl_layer_route *out);

/* Return the firmware-selected output ID before physical layer remapping. */
bool fpl_layer_output(const struct fpl_layer_route *route, unsigned logical,
                      uint8_t *output);

/* Select the fp L panel output when exactly one configured port drives it. */
bool fpl_panel_output(const struct fpl_layer_route *route, uint8_t *output);

bool fpl_resolve_layer(const struct fpl_layer_route *route, unsigned logical,
                       unsigned *hardware);

/* Six physical control words in hardware-layer order, from one snapshot. */
uint8_t fpl_enabled_hardware_layers(const uint32_t controls[6]);

/* Decode the six layer gates in the original display-global control word. */
uint8_t fpl_display_layer_gates(uint32_t global_control);

struct fpl_lcd_layers {
    unsigned picture;
    uint8_t overlay_mask;
    uint8_t active_mask;
};

struct fpl_orientation_plan {
    uint32_t layer_mask;
    uint32_t layer_bits;
    bool touch_rotated;
};

/* Compute a masked update relative to native orientation. Layer masks are in
 * logical index order and include all active outputs when checking aliases.
 * Keep the same native baseline through mode changes of the added feature. */
bool fpl_plan_lcd_orientation(const struct fpl_layer_route *route,
                              struct fpl_lcd_layers roles, uint32_t native_layers,
                              bool native_touch_rotated, bool mirror, bool rotate180,
                              struct fpl_orientation_plan *out);

#endif
