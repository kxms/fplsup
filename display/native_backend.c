#include "native_backend.h"

static uint32_t decode_word(const uint8_t bytes[4])
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static bool write_word(struct fpl_display_native_backend *native, uint32_t address, uint32_t value)
{
    const uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8),
                              (uint8_t)(value >> 16), (uint8_t)(value >> 24)};
    return native->write(native->context, address, bytes, sizeof bytes);
}

static bool begin_native(void *context)
{
    struct fpl_display_native_backend *native = context;
    return native && native->begin && native->end && native->read && native->write &&
           native->hardware_layer < 6 && native->begin(native->context);
}

static void end_native(void *context)
{
    struct fpl_display_native_backend *native = context;
    native->end(native->context);
}

static bool read_native(void *context, struct fpl_preview_display_state *state)
{
    struct fpl_display_native_backend *native = context;
    uint8_t layers[4], touch[4];
    struct fpl_picture_geometry geometry;
    if (!fpl_preview_read_picture(native->descriptor, native->descriptor_size, &geometry) ||
        !native->read(native->context, FPL_DISPLAY_LAYER_DIRECTIONS, layers, sizeof layers) ||
        !native->read(native->context, FPL_DISPLAY_TOUCH_ROTATION, touch, sizeof touch) ||
        decode_word(touch) > 1)
        return false;
    const uint32_t bits = decode_word(layers);
    const unsigned direction = (bits >> (4 * native->hardware_layer)) & 3u;
    const struct fpl_picture_rect source = geometry.rectangles[0], screen = geometry.rectangles[1];
    *state = (struct fpl_preview_display_state){
        .view = {
            .source = {source.x, source.y, source.width, source.height},
            .screen = {screen.x, screen.y, screen.width, screen.height},
            .reverse_x = (direction & 1u) != 0,
            .reverse_y = (direction & 2u) != 0,
        },
        .generation = native->generation,
        .layer_bits = bits,
        .touch_rotated = decode_word(touch) == 1,
    };
    return true;
}

static bool write_native(void *context, uint32_t mask, const struct fpl_preview_display_state *state)
{
    struct fpl_display_native_backend *native = context;
    struct fpl_picture_geometry geometry;
    uint8_t layers[4], touch[8];
    if (state->generation != native->generation || (mask & ~UINT32_C(0x00333333)) ||
        !fpl_preview_read_picture(native->descriptor, native->descriptor_size, &geometry) ||
        !native->read(native->context, FPL_DISPLAY_LAYER_DIRECTIONS, layers, sizeof layers) ||
        !native->read(native->context, FPL_DISPLAY_TOUCH_ROTATION, touch, sizeof touch))
        return false;
    const uint32_t touch_rotated = decode_word(touch);
    const bool change_touch = touch_rotated != (uint32_t)state->touch_rotated;
    if (touch_rotated > 1 || (change_touch && decode_word(touch + 4) != FPL_DISPLAY_TOUCH_CLASS))
        return false;
    const uint32_t bits = (decode_word(layers) & ~mask) | (state->layer_bits & mask);
    /* Validate geometry in a copy before any hardware field is changed. */
    uint8_t staged[0x84];
    if (native->descriptor_size < sizeof staged)
        return false;
    for (size_t i = 0; i < sizeof staged; ++i)
        staged[i] = native->descriptor[i];
    struct fpl_view rounded;
    if (!fpl_preview_stage_picture(staged, sizeof staged, geometry.logical_layer,
                                    &state->view, &rounded) ||
        !write_word(native, FPL_DISPLAY_LAYER_DIRECTIONS, bits) ||
        (change_touch && !write_word(native, FPL_DISPLAY_TOUCH_ROTATION, state->touch_rotated)))
        return false;
    for (size_t i = 0; i < 12; ++i) {
        native->descriptor[0x60 + i] = staged[0x60 + i];
        native->descriptor[0x78 + i] = staged[0x78 + i];
    }
    return true;
}

void fpl_display_native_backend_bind(struct fpl_display_native_backend *native,
                                     struct fpl_preview_backend *backend)
{
    if (!backend)
        return;
    *backend = (struct fpl_preview_backend){
        native, begin_native, end_native, read_native, write_native,
    };
}
