#include "preview.h"
#include "../features/policy.h"
#ifndef FPL_EXTERNAL_FEATURES
#include "../features/Desqueeze.c"
#endif


#include <float.h>
#ifdef FPL_DISPLAY_HYBRID_ZOOM_PREVIEW
#include "../zoom/hybrid_zoom.h"
#endif

enum { INPUT_GEOMETRY = 0x60, OUTPUT_GEOMETRY = 0x78, GEOMETRY_SIZE = 12,
       PICTURE_GEOMETRY_END = OUTPUT_GEOMETRY + GEOMETRY_SIZE };
enum { LAYER_RECORD_SIZE = 200, RECORD_MESSAGE = 4, MESSAGE_KIND = 4,
       MESSAGE_DESCRIPTOR = 8, MESSAGE_ROLE = 0xa4 };

static bool uses_layer_four(uint32_t output_format)
{
    return (output_format - 19u <= 2u) || (output_format - 24u <= 2u) ||
           (output_format - 49u <= 2u) || (output_format - 54u <= 2u);
}

unsigned fpl_native_picture_layer(uint32_t output_selector, uint32_t output_format)
{
    if (output_selector != 1)
        return 0;
    return uses_layer_four(output_format) ? 4 : 3;
}

bool fpl_native_overlay_layer(uint32_t output_selector, uint32_t output_format,
                              bool alternate_request, unsigned *layer)
{
    const bool secondary = output_selector == 1;
    if (!layer || (secondary && alternate_request && uses_layer_four(output_format)))
        return false;
    *layer = (secondary ? 5u : 2u) - (unsigned)alternate_request;
    return true;
}

static uint16_t read_halfword(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[1] << 8 | bytes[0]);
}

static uint32_t read_word(const uint8_t *bytes)
{
    return read_halfword(bytes) | (uint32_t)read_halfword(bytes + 2) << 16;
}

static struct fpl_picture_rect picture_rect(const uint8_t *bytes)
{
    return (struct fpl_picture_rect){
        .frame_width = read_halfword(bytes),
        .frame_height = read_halfword(bytes + 2),
        .x = read_halfword(bytes + 8),
        .y = read_halfword(bytes + 10),
        .width = read_halfword(bytes + 4),
        .height = read_halfword(bytes + 6),
    };
}

bool fpl_preview_read_picture(const uint8_t *descriptor, size_t size,
                              struct fpl_picture_geometry *out)
{
    if (!descriptor || !out || size < PICTURE_GEOMETRY_END)
        return false;
    *out = (struct fpl_picture_geometry){
        .rectangles = {
            picture_rect(descriptor + INPUT_GEOMETRY),
            picture_rect(descriptor + OUTPUT_GEOMETRY),
        },
        .logical_layer = read_word(descriptor),
    };
    return true;
}

static bool round_rect(struct fpl_rect in, struct fpl_picture_rect frame,
                       struct fpl_rect *out)
{
    const double right = in.x + in.width;
    const double bottom = in.y + in.height;
    if (!(in.x >= 0 && in.y >= 0 && in.width > 0 && in.height > 0 &&
          right <= frame.frame_width && bottom <= frame.frame_height))
        return false;

    const unsigned x = (unsigned)(in.x + 0.5);
    const unsigned y = (unsigned)(in.y + 0.5);
    const unsigned width = (unsigned)(right + 0.5) - x;
    const unsigned height = (unsigned)(bottom + 0.5) - y;
    if (!width || !height)
        return false;
    *out = (struct fpl_rect){x, y, width, height};
    return true;
}

static void write_halfword(uint8_t *bytes, unsigned value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void write_picture_rect(uint8_t *bytes, struct fpl_rect rect)
{
    write_halfword(bytes + 4, (unsigned)rect.width);
    write_halfword(bytes + 6, (unsigned)rect.height);
    write_halfword(bytes + 8, (unsigned)rect.x);
    write_halfword(bytes + 10, (unsigned)rect.y);
}

bool fpl_preview_stage_picture(uint8_t *descriptor, size_t size,
                               uint32_t expected_layer, const struct fpl_view *view,
                               struct fpl_view *rounded)
{
    struct fpl_picture_geometry native;
    if (!view || !rounded || expected_layer >= 6 ||
        !fpl_preview_read_picture(descriptor, size, &native) ||
        native.logical_layer != expected_layer)
        return false;

    struct fpl_view next = *view;
    if (!round_rect(view->source, native.rectangles[0], &next.source) ||
        !round_rect(view->screen, native.rectangles[1], &next.screen))
        return false;

    write_picture_rect(descriptor + INPUT_GEOMETRY, next.source);
    write_picture_rect(descriptor + OUTPUT_GEOMETRY, next.screen);
    *rounded = next;
    return true;
}

bool fpl_preview_prepare(const struct fpl_preview_input *input,
                         struct fpl_preview_options options, struct fpl_preview *out)
{
    if (!input || !out)
        return false;

    struct fpl_preview next = {
        .full_source = input->source,
        .lcd = input->lcd,
        .options = options,
        .generation = input->generation,
        .zoom = 1,
        .picture_layer = input->roles.picture,
    };
    unsigned picture;
    if (!fpl_plan_lcd_orientation(&input->route, input->roles, input->native_layers,
                                  input->native_touch_rotated, options.mirror,
                                  options.rotate180, &next.orientation) ||
        !fpl_resolve_layer(&input->route, input->roles.picture, &picture))
        return false;

    /* The renderer and inverse touch mapping must use the same resulting
     * picture direction, including flips already present in the native mode. */
    const uint32_t direction = next.orientation.layer_bits >> (4 * picture);
    const bool reverse_x = (direction & 1u) != 0;
    const bool reverse_y = (direction & 2u) != 0;
    const struct fpl_point unused_focus = {0, 0};
    if (!fpl_view_make(&next.view, input->source, input->lcd, options.squeeze, 1,
                       unused_focus, reverse_x != reverse_y, reverse_y))
        return false;

    *out = next;
    return true;
}

bool fpl_preview_prepare_lcd(const struct fpl_preview_input *input, uint8_t lcd_output,
                             struct fpl_preview_options options, struct fpl_preview *out)
{
    if (!input || !lcd_output || input->roles.picture >= 6)
        return false;

    const unsigned lcd_layers = (1u << input->roles.picture) | input->roles.overlay_mask;
    unsigned routed = 0;
    for (unsigned logical = 0; logical < 6; ++logical) {
        const unsigned bit = 1u << logical;
        if (!(input->roles.active_mask & bit))
            continue;
        uint8_t output;
        if (!fpl_layer_output(&input->route, logical, &output) || !output)
            return false;
        if (output == lcd_output)
            routed |= bit;
    }
    if (routed != lcd_layers)
        return false;
    return fpl_preview_prepare(input, options, out);
}

static struct fpl_rect picture_area(struct fpl_picture_rect rect)
{
    return (struct fpl_rect){rect.x, rect.y, rect.width, rect.height};
}

static bool fit_native_window(struct fpl_picture_rect window, double squeeze, struct fpl_rect *out)
{
    if (!(squeeze > 0 && squeeze <= DBL_MAX) || !round_rect(picture_area(window), window, out))
        return false;
    if (fpl_display_policies.desqueeze)
        fpl_display_policies.desqueeze(out, squeeze);
    else
#ifdef FPL_EXTERNAL_FEATURES
        return squeeze == 1.0;
#else
        fpl_desqueeze(out, squeeze);
#endif
    return true;
}

bool fpl_preview_desqueeze_frame(uint8_t *descriptor, size_t size, unsigned picture, double squeeze)
{
    struct fpl_picture_geometry native;
    struct fpl_rect screen;
    if (!fpl_preview_read_picture(descriptor, size, &native) || native.logical_layer != picture ||
        !fit_native_window(native.rectangles[1], squeeze, &screen) ||
        !round_rect(screen, native.rectangles[1], &screen))
        return false;
    write_picture_rect(descriptor + OUTPUT_GEOMETRY, screen);
    return true;
}

bool fpl_preview_prepare_frame(uint8_t *descriptor, size_t size,
                               const struct fpl_preview_input *input, uint8_t lcd_output,
                               struct fpl_preview_options options, struct fpl_preview *out)
{
    struct fpl_picture_geometry native;
    if (!input || !out || !(options.squeeze > 0 && options.squeeze <= DBL_MAX) ||
        !fpl_preview_read_picture(descriptor, size, &native) ||
        native.logical_layer != input->roles.picture)
        return false;

    struct fpl_preview_input snapshot = *input;
    snapshot.source = picture_area(native.rectangles[0]);
    snapshot.lcd = (struct fpl_rect){0, 0, native.rectangles[1].frame_width,
                                   native.rectangles[1].frame_height};
    struct fpl_preview next;
    struct fpl_preview_options directions = options;
    directions.squeeze = 1;
    if (!fpl_preview_prepare_lcd(&snapshot, lcd_output, directions, &next))
        return false;

    /* Keep the native preview window and its sample aspect. Correct the
     * aspect by fitting the expanded picture within that same window. */
    if (!fit_native_window(native.rectangles[1], options.squeeze, &next.view.screen))
        return false;
    if (!fpl_preview_stage_picture(descriptor, size, next.picture_layer, &next.view, &next.view))
        return false;
    next.native_picture = native;
    next.options = options;
    *out = next;
    return true;
}

bool fpl_preview_prepare_panel_frame(uint8_t *descriptor, size_t size,
                                     const struct fpl_preview_input *input,
                                     struct fpl_preview_options options, struct fpl_preview *out)
{
    uint8_t panel;
    return input && fpl_panel_output(&input->route, &panel) &&
           fpl_preview_prepare_frame(descriptor, size, input, panel, options, out);
}

bool fpl_preview_read_layer_cache(const uint8_t *cache, size_t size,
                                  struct fpl_preview_layer_snapshot *layers)
{
    if (!cache || !layers || size < 6 * LAYER_RECORD_SIZE)
        return false;

    unsigned submitted = 0, overlays = 0;
    const unsigned picture = fpl_native_picture_layer(layers->output_selector,
                                                      layers->output_format);
    for (unsigned i = 0; i < 6; ++i) {
        const uint8_t *record = cache + i * LAYER_RECORD_SIZE;
        if (!record[0])
            continue;
        const uint8_t *message = record + RECORD_MESSAGE;
        if (record[0] != 1 || read_word(message + MESSAGE_KIND) != 2 ||
            read_word(message + MESSAGE_DESCRIPTOR) != i)
            return false;
        const uint32_t role = read_word(message + MESSAGE_ROLE);
        if (i == picture && role != 0)
            return false;
        submitted |= 1u << i;
        if (role == 1)
            overlays |= 1u << i;
    }

    unsigned requests = 0;
    for (unsigned alternate = 0; alternate < 2; ++alternate) {
        unsigned layer;
        if (fpl_native_overlay_layer(layers->output_selector, layers->output_format,
                                     alternate != 0, &layer) && (overlays & (1u << layer)))
            requests |= 1u << alternate;
    }
    layers->submitted_mask = (uint8_t)submitted;
    layers->overlay_requests = (uint8_t)requests;
    return true;
}

static bool prepare_observed_frame(uint8_t *descriptor, size_t size,
                                   const struct fpl_preview_input *input,
                                   const struct fpl_preview_layer_snapshot *layers,
                                   uint8_t gates, struct fpl_preview_options options,
                                   struct fpl_preview *out)
{
    if (!input || !layers || (layers->submitted_mask & ~0x3fu) ||
        (layers->overlay_requests & ~3u))
        return false;
    uint8_t panel;
    if (!fpl_panel_output(&input->route, &panel))
        return false;

    struct fpl_preview_input snapshot = *input;
    snapshot.roles = (struct fpl_lcd_layers){
        .picture = fpl_native_picture_layer(layers->output_selector, layers->output_format)
    };
    const uint8_t enabled = fpl_enabled_hardware_layers(layers->controls);
    unsigned accounted = 0;
    for (unsigned i = 0; i < 6; ++i) {
        if (!(layers->submitted_mask & (1u << i)))
            continue;
        unsigned hardware;
        if (!fpl_resolve_layer(&snapshot.route, i, &hardware))
            return false;
        const unsigned bit = 1u << hardware;
        if (!(enabled & bit))
            continue;
        if (accounted & bit)
            return false;
        accounted |= bit;
        uint8_t output;
        if (!fpl_layer_output(&snapshot.route, i, &output))
            return false;
        if (output != panel || (gates & (1u << i)))
            snapshot.roles.active_mask |= 1u << i;
    }
    if (accounted != enabled)
        return false;

    for (unsigned alternate = 0; alternate < 2; ++alternate) {
        if (!(layers->overlay_requests & (1u << alternate)))
            continue;
        unsigned logical;
        if (!fpl_native_overlay_layer(layers->output_selector, layers->output_format,
                                      alternate != 0, &logical))
            return false;
        snapshot.roles.overlay_mask |= snapshot.roles.active_mask & (1u << logical);
    }
    return fpl_preview_prepare_frame(descriptor, size, &snapshot, panel, options, out);
}

bool fpl_preview_prepare_observed_frame(uint8_t *descriptor, size_t size,
                                       const struct fpl_preview_input *input,
                                       const struct fpl_preview_layer_snapshot *layers,
                                       struct fpl_preview_options options, struct fpl_preview *out)
{
    return prepare_observed_frame(descriptor, size, input, layers, 0x3f, options, out);
}

bool fpl_preview_read_fp_l_display(const struct fpl_preview_reader *reader,
                                  uint32_t consumer, uint32_t selector, uint32_t generation,
                                  uint8_t *cache, size_t cache_size,
                                  struct fpl_preview_native_snapshot *out)
{
    if (!reader || !reader->read || !cache || cache_size < 6 * LAYER_RECORD_SIZE || !out ||
        !consumer || (consumer & 3u) || consumer > UINT32_MAX - 0x9c - 6 * LAYER_RECORD_SIZE ||
        !selector || (selector & 3u) || selector > UINT32_MAX - 8)
        return false;
    struct fpl_preview_native_snapshot next = {
        .layer_cache = cache, .layer_cache_size = 6 * LAYER_RECORD_SIZE, .generation = generation,
    };
    uint8_t fields[8];
    if (!reader->read(reader->context, selector, fields, sizeof fields))
        return false;
    const uint32_t format_address = read_word(fields);
    next.output_selector = read_word(fields + 4);
    if (!format_address || (format_address & 3u) ||
        !reader->read(reader->context, format_address, fields, 4))
        return false;
    next.output_format = read_word(fields);
    if (!reader->read(reader->context, UINT32_C(0xc31d0c6c), fields, 2))
        return false;
    next.outputs = read_halfword(fields);
    if (!reader->read(reader->context, UINT32_C(0xc31d2244), next.remap, sizeof next.remap) ||
        !reader->read(reader->context, UINT32_C(0x30190000), fields, sizeof fields))
        return false;
    next.global_control = read_word(fields);
    next.mode_register = read_word(fields + 4);
    if (!reader->read(reader->context, UINT32_C(0x30190044), fields, 4))
        return false;
    next.native_layers = read_word(fields);
    if (!reader->read(reader->context, UINT32_C(0xc376082c), fields, 4))
        return false;
    next.native_touch_rotated = read_word(fields) == 1;
    for (unsigned i = 0; i < 6; ++i) {
        if (!reader->read(reader->context, UINT32_C(0x301900c0) + 0x60 * i, fields, 4))
            return false;
        next.controls[i] = read_word(fields);
    }
    if (!reader->read(reader->context, consumer + 0x9c, cache, next.layer_cache_size))
        return false;
    *out = next;
    return true;
}

bool fpl_preview_read_fp_l_frame_display(const struct fpl_preview_reader *reader,
                                        uint32_t dispatch,
                                        uint8_t *cache, size_t cache_size,
                                        struct fpl_preview_native_snapshot *out)
{
    if (!reader || !reader->read || !dispatch || (dispatch & 3u) || dispatch > UINT32_MAX - 8)
        return false;
    uint8_t fields[8];
    if (!reader->read(reader->context, dispatch + 4, fields, 4))
        return false;
    const uint32_t state = read_word(fields);
    if (!state || (state & 3u) || state > UINT32_MAX - 0x78 ||
        !reader->read(reader->context, state + 0x70, fields, sizeof fields))
        return false;
    const uint32_t generation = read_word(fields);
    if (generation != read_word(fields + 4) ||
        !reader->read(reader->context, state, fields, 4))
        return false;
    return fpl_preview_read_fp_l_display(reader, UINT32_C(0xc342727c), read_word(fields),
                                        generation, cache, cache_size, out);
}

uint8_t fpl_preview_lcd_handoff_layers(const struct fpl_preview_native_snapshot *native,
                                      unsigned picture, bool rotate180)
{
    if (!native || picture >= 6)
        return 0;
    const uint8_t gates = fpl_display_layer_gates(native->global_control);
    const uint8_t picture_bit = 1u << picture;
    if (!(gates & picture_bit) || !rotate180)
        return gates & picture_bit;

    struct fpl_preview_layer_snapshot layers = {
        .output_selector = native->output_selector,
        .output_format = native->output_format,
    };
    if (!fpl_preview_read_layer_cache(native->layer_cache, native->layer_cache_size, &layers))
        return 0;
    uint8_t present = picture_bit;
    for (unsigned alternate = 0; alternate < 2; ++alternate) {
        unsigned overlay;
        if ((layers.overlay_requests & (1u << alternate)) &&
            fpl_native_overlay_layer(layers.output_selector, layers.output_format, alternate, &overlay))
            present |= gates & (1u << overlay);
    }
    if (present == picture_bit || ((layers.submitted_mask & gates) & ~present) ||
        (fpl_enabled_hardware_layers(native->controls) & ~present))
        return 0;
    return present;
}

bool fpl_preview_prepare_native_frame(uint8_t *descriptor, size_t size,
                                     const struct fpl_preview_native_snapshot *native,
                                     struct fpl_preview_options options, struct fpl_preview *out)
{
    if (!native)
        return false;
    struct fpl_preview_input input = {
        .native_layers = native->native_layers,
        .generation = native->generation,
        .native_touch_rotated = native->native_touch_rotated,
    };
    struct fpl_preview_layer_snapshot layers = {
        .output_selector = native->output_selector,
        .output_format = native->output_format,
    };
    for (unsigned i = 0; i < 6; ++i)
        layers.controls[i] = native->controls[i];
    if (!fpl_decode_layer_route(native->outputs, native->mode_register, native->remap, &input.route))
        return false;
    const uint8_t gates = fpl_display_layer_gates(native->global_control);
    if (native->lcd_handoff_layers) {
        uint8_t panel;
        if (!fpl_panel_output(&input.route, &panel) || input.route.outputs != panel)
            return false;
        const unsigned picture = fpl_native_picture_layer(layers.output_selector, layers.output_format);
        input.roles = (struct fpl_lcd_layers){
            .picture = picture, .active_mask = native->lcd_handoff_layers,
            .overlay_mask = native->lcd_handoff_layers & ~(1u << picture),
        };
        if (!fpl_preview_prepare_frame(descriptor, size, &input, panel, options, out))
            return false;
        if (!options.rotate180) {
            out->orientation.layer_mask = 1u << (4 * picture);
            out->orientation.layer_bits &= out->orientation.layer_mask;
        }
        return true;
    }
    return fpl_preview_read_layer_cache(native->layer_cache, native->layer_cache_size, &layers) &&
           prepare_observed_frame(descriptor, size, &input, &layers, gates, options, out);
}

static const uint8_t *cached_picture(const struct fpl_preview_native_snapshot *native, unsigned picture)
{
    if (!native || !native->layer_cache || picture >= 6 || native->layer_cache_size < 6 * LAYER_RECORD_SIZE)
        return NULL;
    const uint8_t *record = native->layer_cache + picture * LAYER_RECORD_SIZE;
    const uint8_t *message = record + RECORD_MESSAGE;
    if (record[0] != 1 || read_word(message + MESSAGE_KIND) != 2 ||
        read_word(message + MESSAGE_ROLE) != 0 || read_word(message + MESSAGE_DESCRIPTOR) != picture)
        return NULL;
    return message + MESSAGE_DESCRIPTOR;
}

bool fpl_preview_read_cached_picture(const struct fpl_preview_native_snapshot *native,
                                     unsigned picture, struct fpl_picture_geometry *out)
{
    return fpl_preview_read_picture(cached_picture(native, picture), PICTURE_GEOMETRY_END, out);
}

bool fpl_preview_prepare_cached_view(const struct fpl_preview_native_snapshot *native,
                                     struct fpl_preview_options options, struct fpl_preview *out)
{
    if (!native)
        return false;
    const unsigned picture = fpl_native_picture_layer(native->output_selector, native->output_format);
    const uint8_t *original = cached_picture(native, picture);
    if (!original)
        return false;

    uint8_t geometry[PICTURE_GEOMETRY_END] = {0};
    geometry[0] = (uint8_t)picture;
    for (size_t i = 0; i < GEOMETRY_SIZE; ++i) {
        geometry[INPUT_GEOMETRY + i] = original[INPUT_GEOMETRY + i];
        geometry[OUTPUT_GEOMETRY + i] = original[OUTPUT_GEOMETRY + i];
    }
    return fpl_preview_prepare_native_frame(geometry, sizeof geometry, native, options, out);
}

unsigned fpl_preview_touch_contacts(const uint8_t *event, size_t size)
{
    if (!event || size < 24 || read_word(event) >= 1024 || read_word(event + 4) >= 682)
        return 0;
    const uint32_t x = read_word(event + 8), y = read_word(event + 12);
    if (x == UINT32_MAX && y == UINT32_MAX)
        return 1;
    return x < 1024 && y < 682 ? 2 : 0;
}

bool fpl_preview_touch_ended(const uint8_t *event, size_t size)
{
    if (!event || size < 24)
        return false;
    const uint32_t phase = read_word(event + 0x14);
    return phase == 1 || (phase == 9 &&
           (read_word(event) == UINT32_MAX || read_word(event + 4) == UINT32_MAX));
}

bool fpl_preview_read_touch_start(const uint8_t *event, size_t size, bool touch_rotated,
                                  const struct fpl_preview *current, struct fpl_preview_sample *out)
{
    if (!current || !out || !current->zoom || touch_rotated != current->orientation.touch_rotated ||
        fpl_preview_touch_contacts(event, size) != 1 || read_word(event + 0x14) != 0)
        return false;
    const uint32_t x = read_word(event), y = read_word(event + 4);
    *out = (struct fpl_preview_sample){
        .x = (int)x, .y = (int)y,
        .generation = current->generation,
        .touch_rotated = touch_rotated,
        .view_revision = current->view_revision,
    };
    return true;
}

static bool live_view_page(const char *name, size_t size, bool still_only)
{
    static const char pages[][20] = {
        "LV_STILL_LARGE", "LV_STILL_MEDIUM", "LV_CINE_LARGE", "LV_CINE_MEDIUM",
        "LV_STILLlike_LARGE", "LV_STILLlike_MEDIUM",
    };
    if (!name)
        return false;

    const size_t page_count = still_only ? 2u : sizeof pages / sizeof pages[0];
    for (size_t page = 0; page < page_count; ++page) {
        size_t i = 0;
        while (i < size && i < sizeof pages[page] && name[i] == pages[page][i]) {
            if (!name[i])
                return true;
            ++i;
        }
    }
    return false;
}

bool fpl_preview_read_live_touch(const struct fpl_preview_touch_context *context,
                                 const uint8_t *event, size_t size, bool touch_rotated,
                                 const struct fpl_preview *current, struct fpl_preview_sample *out)
{
    return context && context->tap_zoom_enabled && !context->transitioning &&
           context->active_layout && context->active_layout == context->requested_layout &&
           live_view_page(context->page_name, context->page_name_size, false) &&
           fpl_preview_read_touch_start(event, size, touch_rotated, current, out);
}

enum { LIVE_PAGE_NAME_BYTES = 20 };

static enum fpl_touch_check read_active_page(const struct fpl_preview_reader *reader,
                                              char name[LIVE_PAGE_NAME_BYTES],
                                              bool allow_same_layout_transition,
                                              bool allow_requested_layout)
{
    enum { TRANSITION = 0x14, ACTIVE_LAYOUT = 0x84c, LAYOUT_OWNER = 4, LAYOUT_NAME = 8 };
    uint8_t fields[8];
    if (!reader->read(reader->context, UINT32_C(0xc37b6b10), fields, 4))
        return FPL_TOUCH_LAYOUT;
    const uint32_t app = read_word(fields);
    if (!app || (app & 3u) || app > UINT32_MAX - ACTIVE_LAYOUT - sizeof fields ||
        !reader->read(reader->context, app + TRANSITION, fields, 4) ||
        (read_word(fields) && !allow_same_layout_transition) ||
        !reader->read(reader->context, app + ACTIVE_LAYOUT, fields, sizeof fields))
        return FPL_TOUCH_LAYOUT;
    const uint32_t requested = read_word(fields + 4);
    const uint32_t layout = allow_requested_layout ? requested : read_word(fields);
    if (!layout || (layout & 3u) || layout != requested ||
        layout > UINT32_MAX - LAYOUT_NAME - 4 ||
        !reader->read(reader->context, layout + LAYOUT_OWNER, fields, sizeof fields) ||
        read_word(fields) != app)
        return FPL_TOUCH_LAYOUT;

    const uint32_t name_address = read_word(fields + 4);
    if (!name_address || name_address > UINT32_MAX - LIVE_PAGE_NAME_BYTES ||
        !reader->read(reader->context, name_address, name, LIVE_PAGE_NAME_BYTES))
        return FPL_TOUCH_PAGE;
    return FPL_TOUCH_READY;
}

enum fpl_touch_check fpl_preview_check_fp_l_ui_touch(const struct fpl_preview_reader *reader,
    const uint8_t *event, size_t size, bool touch_rotated, bool tap_zoom_enabled,
    const struct fpl_preview *current, struct fpl_preview_sample *out)
{
    struct fpl_preview_sample sample;
    if (!reader || !reader->read || !out)
        return FPL_TOUCH_LAYOUT;
    if (!tap_zoom_enabled || !current || !current->zoom ||
        touch_rotated != current->orientation.touch_rotated)
        return FPL_TOUCH_VIEW;
    if (!fpl_preview_read_touch_start(event, size, touch_rotated, current, &sample))
        return FPL_TOUCH_RECORD;

    char name[LIVE_PAGE_NAME_BYTES];
    const enum fpl_touch_check page = read_active_page(reader, name, false, false);
    if (page != FPL_TOUCH_READY)
        return page;
    if (!live_view_page(name, sizeof name, false))
        return FPL_TOUCH_PAGE;
    *out = sample;
    return FPL_TOUCH_READY;
}

#ifdef FPL_DISPLAY_HYBRID_ZOOM_PREVIEW
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
static bool hybrid_page_named(const char name[LIVE_PAGE_NAME_BYTES], const char *expected)
{
    for (size_t i = 0; i < LIVE_PAGE_NAME_BYTES; ++i) {
        if (name[i] != expected[i])
            return false;
        if (!name[i])
            return true;
    }
    return false;
}
#endif

enum fpl_zoom_page_kind fpl_preview_hybrid_zoom_page_kind(
    const struct fpl_preview_reader *reader, bool returning)
{
    char name[LIVE_PAGE_NAME_BYTES];
    if (!reader || !reader->read ||
        read_active_page(reader, name,
#ifdef FPL_DISPLAY_HYBRID_ZOOM_EVENT
                         true,
#else
                         false,
#endif
                         returning) != FPL_TOUCH_READY)
        return FPL_ZOOM_PAGE_OTHER;
    if (live_view_page(name, sizeof name, true))
        return FPL_ZOOM_PAGE_LIVE;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
    /* Native fp L 3.02 page names. Mode/size/quality admission remains a
     * separate GUI-owner check; these names alone never authorize crop. */
    if (hybrid_page_named(name, "QS_STILL") || hybrid_page_named(name, "QS_Common"))
        return FPL_ZOOM_PAGE_QS;
    if (hybrid_page_named(name, "LV_AFFrameDisp"))
        return FPL_ZOOM_PAGE_AF;
#endif
    return FPL_ZOOM_PAGE_OTHER;
}

bool fpl_preview_hybrid_zoom_page(const struct fpl_preview_reader *reader, bool returning)
{
    return fpl_preview_hybrid_zoom_page_kind(reader, returning) != FPL_ZOOM_PAGE_OTHER;
}

bool fpl_preview_hybrid_zoom_touch_boundary(const uint8_t *event, size_t size)
{
    if (!event || size < 24u)
        return false;
    const unsigned contacts = fpl_preview_touch_contacts(event, size);
    return contacts != 2u && ((contacts == 1u && read_word(event + 0x14) == 0u) ||
                             fpl_preview_touch_ended(event, size));
}

static bool hybrid_zoom_target(const struct fpl_preview_reader *reader, uint16_t *target,
                               bool configured, uint32_t settings)
{
    if (!target || !fpl_preview_hybrid_zoom_page(reader, false))
        return false;

    /* LensZoomOperationObserver publishes current/wide/tele together through
     * the live-status block. Reject a sample that changes during the read. */
    uint8_t sample[12], next[12];
    const uint32_t lens = FPL_HYBRID_ZOOM_LENS_STATUS;
    if (!reader->read(reader->context, lens, sample, sizeof sample) ||
        !reader->read(reader->context, lens, next, sizeof next))
        return false;
    for (unsigned i = 0; i < sizeof sample; ++i)
        if (sample[i] != next[i])
            return false;
    const uint32_t focal = read_word(sample);
    const uint32_t wide = read_word(sample + 4);
    const uint32_t tele = read_word(sample + 8);
    if (configured && fpl_display_policies.zoom)
        return fpl_display_policies.zoom(focal, wide, tele, settings, target);
    if (configured) {
#ifdef FPL_EXTERNAL_FEATURES
        *target = FPL_HYBRID_ZOOM_ONE;
        return true;
#else
        return fpl_hybrid_zoom_configured_ratio(focal, wide, tele, settings, target);
#endif
    }
    *target = fpl_hybrid_zoom_18_40(focal, wide, tele);
    return *target != 0;
}

bool fpl_preview_hybrid_zoom_target(const struct fpl_preview_reader *reader, uint16_t *target)
{
    return hybrid_zoom_target(reader, target, false, 0u);
}

bool fpl_preview_hybrid_zoom_configured_target(const struct fpl_preview_reader *reader,
                                               uint32_t settings, uint16_t *target)
{
    return hybrid_zoom_target(reader, target, true, settings);
}

bool fpl_preview_apply_hybrid_zoom(uint8_t *descriptor, size_t size, unsigned picture,
                                   uint16_t target, uint16_t *ratio)
{
    struct fpl_picture_geometry native;
    if (!ratio || picture >= 6 ||
        !fpl_preview_read_picture(descriptor, size, &native) || native.logical_layer != picture)
        return false;

    const struct fpl_picture_rect source = native.rectangles[0];
    const struct fpl_picture_rect output = native.rectangles[1];
    if (source.x || source.y || source.width != source.frame_width ||
        source.height != source.frame_height || source.width != 1620 || source.height != 1080 ||
        output.frame_width != 1024 || output.frame_height != 682)
        return false;
    *ratio = FPL_HYBRID_ZOOM_ONE;
    struct fpl_hybrid_zoom_window crop;
    if (!fpl_hybrid_zoom_window(source.width, source.height, target, 2, 2, &crop))
        return true;
    if (!crop.x && !crop.y)
        return true;
    const struct fpl_view view = {
        .source = {crop.x, crop.y, crop.width, crop.height},
        .screen = {output.x, output.y, output.width, output.height},
    };
    struct fpl_view rounded;
    if (fpl_preview_stage_picture(descriptor, size, picture, &view, &rounded))
        *ratio = target;
    return true;
}

#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
bool fpl_preview_crop_lcd_config(uint8_t *config, size_t size, uint16_t percent)
{
    if (!config || size < 0xacu || config[0x83] != 3u ||
        read_halfword(config + 0x64) != 1620u || read_halfword(config + 0x66) != 1080u ||
        read_halfword(config + 0x76) != 1024u || read_halfword(config + 0x78) != 682u ||
        config[0x84] != 12u || percent < 100u || percent > 300u)
        return false;
    const unsigned width = read_halfword(config + 0x68), height = read_halfword(config + 0x6a);
    const unsigned x = read_halfword(config + 0x6c), y = read_halfword(config + 0x6e);
    /* Only a centered normal live-view crop belongs to this feature. */
    if (!width || !height || x * 2u + width != 1620u || y * 2u + height != 1080u ||
        (x & 1u) || (y & 1u))
        return false;
    struct fpl_hybrid_zoom_window crop;
    if (!fpl_hybrid_zoom_window(1620, 1080, fpl_hybrid_zoom_from_percent(percent), 2, 2, &crop))
        return false;
    write_halfword(config + 0x68, crop.width);
    write_halfword(config + 0x6a, crop.height);
    write_halfword(config + 0x6c, crop.x);
    write_halfword(config + 0x6e, crop.y);
    return true;
}

bool fpl_preview_hybrid_zoom_restore_page(const struct fpl_preview_reader *reader)
{
    char name[LIVE_PAGE_NAME_BYTES];
    /* A trusted stock restore can arrive before the requested page exists.
     * An identifiable menu, playback or CINE page rules out this fallback. */
    return read_active_page(reader, name, true, true) != FPL_TOUCH_READY ||
           fpl_preview_hybrid_zoom_page(reader, true);
}

bool fpl_preview_restore_hybrid_zoom(uint8_t *descriptor, size_t size, uint16_t percent)
{
    struct fpl_picture_geometry native;
    if (percent < 100u || percent > 300u || !fpl_preview_read_picture(descriptor, size, &native) ||
        native.logical_layer != 3u)
        return false;

    const struct fpl_picture_rect source = native.rectangles[0];
    const struct fpl_picture_rect output = native.rectangles[1];
    if (source.frame_width != 1620u || source.frame_height != 1080u ||
        output.frame_width != 1024u || output.frame_height != 682u ||
        !output.width || !output.height || output.x + output.width > 1024u ||
        output.y + output.height > 682u)
        return false;

    struct fpl_hybrid_zoom_window crop;
    const uint16_t target = fpl_hybrid_zoom_from_percent(percent);
    if (!fpl_hybrid_zoom_window(source.frame_width, source.frame_height, target, 2, 2, &crop))
        return false;
    /* The queued restore can already contain our rectangle from the cached
     * handoff. Accept the identical rectangle and never crop it twice. */
    if (source.x == crop.x && source.y == crop.y && source.width == crop.width &&
        source.height == crop.height)
        return true;
    if (source.x || source.y || source.width != source.frame_width ||
        source.height != source.frame_height)
        return false;
    write_picture_rect(descriptor + INPUT_GEOMETRY,
                       (struct fpl_rect){crop.x, crop.y, crop.width, crop.height});
    return true;
}
#endif

bool fpl_preview_hybrid_zoom_frame(const struct fpl_preview_reader *reader,
                                   uint8_t *descriptor, size_t size, unsigned picture,
                                   bool stopping, uint16_t *ratio)
{
    if (!reader || !reader->read)
        return false;
    uint16_t target = FPL_HYBRID_ZOOM_ONE;
    if (!stopping)
        (void)fpl_preview_hybrid_zoom_target(reader, &target);
    return fpl_preview_apply_hybrid_zoom(descriptor, size, picture, target, ratio);
}
#endif

bool fpl_preview_read_fp_l_ui_touch(const struct fpl_preview_reader *reader,
    const uint8_t *event, size_t size, bool rotated, bool enabled,
    const struct fpl_preview *current, struct fpl_preview_sample *out)
{
    return fpl_preview_check_fp_l_ui_touch(reader, event, size, rotated, enabled, current, out)
        == FPL_TOUCH_READY;
}

bool fpl_preview_tap_zoom(const struct fpl_preview *current,
                          struct fpl_preview_sample sample,
                          unsigned zoom, struct fpl_preview *out)
{
    if (!current || !out || !current->zoom || sample.generation != current->generation ||
        sample.view_revision != current->view_revision ||
        sample.touch_rotated != current->orientation.touch_rotated)
        return false;

    struct fpl_point screen;
    if (!fpl_panel_touch_to_screen(sample.x, sample.y, sample.touch_rotated,
                                  current->lcd, &screen))
        return false;
    struct fpl_preview next = *current;
    if (!fpl_view_tap_zoom(&current->view, current->full_source, screen, zoom, &next.view))
        return false;
    next.zoom = zoom;
    ++next.view_revision;
    *out = next;
    return true;
}

static bool same_native_rect(struct fpl_picture_rect a, struct fpl_picture_rect b)
{
    return a.frame_width == b.frame_width && a.frame_height == b.frame_height &&
           a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

static bool matches_native_picture(const uint8_t *descriptor, size_t size,
                                   const struct fpl_preview *active)
{
    struct fpl_picture_geometry native;
    return fpl_preview_read_picture(descriptor, size, &native) &&
           native.logical_layer == active->picture_layer &&
           same_native_rect(native.rectangles[0], active->native_picture.rectangles[0]) &&
           same_native_rect(native.rectangles[1], active->native_picture.rectangles[1]);
}

bool fpl_preview_stage_tap(uint8_t *descriptor, size_t size,
                           const struct fpl_preview *current, struct fpl_preview_sample sample,
                           unsigned zoom, struct fpl_preview *out)
{
    struct fpl_preview next;
    if (!out || !fpl_preview_tap_zoom(current, sample, zoom, &next) ||
        !matches_native_picture(descriptor, size, &next) ||
        !fpl_preview_stage_picture(descriptor, size, next.picture_layer, &next.view, &next.view))
        return false;
    *out = next;
    return true;
}

bool fpl_preview_refresh_frame(uint8_t *descriptor, size_t size,
                               uint32_t generation, const struct fpl_preview *active)
{
    struct fpl_view rounded;
    if (!active || !active->zoom || active->generation != generation ||
        !matches_native_picture(descriptor, size, active))
        return false;
    return fpl_preview_stage_picture(descriptor, size, active->picture_layer,
                                     &active->view, &rounded);
}

bool fpl_preview_update_native_frame(uint8_t *descriptor, size_t size,
                                    const struct fpl_preview_native_snapshot *native,
                                    struct fpl_preview_options options,
                                    const struct fpl_preview *current,
                                    const struct fpl_preview_sample *tap, unsigned zoom,
                                    struct fpl_preview *out)
{
    if (!native || !out)
        return false;
    if (current && current->generation == native->generation &&
        current->options.squeeze == options.squeeze &&
        current->options.mirror == options.mirror &&
        current->options.rotate180 == options.rotate180) {
        if (tap && fpl_preview_stage_tap(descriptor, size, current, *tap, zoom, out))
            return true;
        if (fpl_preview_refresh_frame(descriptor, size, native->generation, current)) {
            *out = *current;
            return true;
        }
    }
    const uint32_t revision = current ? current->view_revision + 1u : 1u;
    if (!fpl_preview_prepare_native_frame(descriptor, size, native, options, out))
        return false;
    out->view_revision = revision;
    return true;
}

static bool same_rect(struct fpl_rect a, struct fpl_rect b)
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

static bool same_state(const struct fpl_preview_display_state *a,
                       const struct fpl_preview_display_state *b, uint32_t mask)
{
    return a->generation == b->generation &&
           ((a->layer_bits ^ b->layer_bits) & mask) == 0 &&
           a->touch_rotated == b->touch_rotated &&
           a->view.reverse_x == b->view.reverse_x &&
           a->view.reverse_y == b->view.reverse_y &&
           same_rect(a->view.source, b->view.source) &&
           same_rect(a->view.screen, b->view.screen);
}

static enum fpl_preview_commit_result commit_view(
    const struct fpl_preview_backend *backend, const struct fpl_preview *next,
    struct fpl_preview *active, uint8_t *descriptor, const uint8_t *staged)
{
    if (!backend || !next || !active || !next->zoom || !backend->begin || !backend->end ||
        !backend->read || !backend->write || !backend->begin(backend->context))
        return FPL_PREVIEW_UNAVAILABLE;

    struct fpl_preview_display_state original;
    if (!backend->read(backend->context, &original)) {
        backend->end(backend->context);
        return FPL_PREVIEW_UNAVAILABLE;
    }
    if (original.generation != next->generation) {
        backend->end(backend->context);
        return FPL_PREVIEW_STALE;
    }

    const uint32_t mask = next->orientation.layer_mask;
    const struct fpl_preview_display_state desired = {
        .view = next->view,
        .layer_bits = (original.layer_bits & ~mask) | (next->orientation.layer_bits & mask),
        .generation = original.generation,
        .touch_rotated = next->orientation.touch_rotated,
    };
    struct fpl_preview_display_state actual;
    enum fpl_preview_commit_result result = FPL_PREVIEW_COMMITTED;
    if (!same_state(&original, &desired, mask) &&
        (!backend->write(backend->context, mask, &desired) ||
         !backend->read(backend->context, &actual) || !same_state(&actual, &desired, mask))) {
        backend->write(backend->context, mask, &original);
        result = backend->read(backend->context, &actual) && same_state(&actual, &original, mask)
                 ? FPL_PREVIEW_RESTORED : FPL_PREVIEW_UNKNOWN;
    }
    if (result == FPL_PREVIEW_COMMITTED) {
        *active = *next;
        if (descriptor) {
            for (size_t i = 0; i < GEOMETRY_SIZE; ++i) {
                descriptor[INPUT_GEOMETRY + i] = staged[INPUT_GEOMETRY + i];
                descriptor[OUTPUT_GEOMETRY + i] = staged[OUTPUT_GEOMETRY + i];
            }
        }
    } else if (result == FPL_PREVIEW_UNKNOWN)
        active->zoom = 0;
    backend->end(backend->context);
    return result;
}

enum fpl_preview_commit_result fpl_preview_commit(
    const struct fpl_preview_backend *backend, const struct fpl_preview *next,
    struct fpl_preview *active)
{
    return commit_view(backend, next, active, NULL, NULL);
}

enum fpl_preview_commit_result fpl_preview_commit_native_frame(
    const struct fpl_preview_backend *backend, uint8_t *descriptor, size_t size,
    const struct fpl_preview_native_snapshot *native, struct fpl_preview_options options,
    const struct fpl_preview_sample *tap, unsigned zoom, struct fpl_preview *active)
{
    if (!descriptor || size < PICTURE_GEOMETRY_END || !active)
        return FPL_PREVIEW_UNAVAILABLE;
    uint8_t staged[PICTURE_GEOMETRY_END];
    for (size_t i = 0; i < sizeof staged; ++i)
        staged[i] = descriptor[i];
    struct fpl_preview next;
    if (!fpl_preview_update_native_frame(staged, sizeof staged, native, options,
                                         active, tap, zoom, &next))
        return FPL_PREVIEW_UNAVAILABLE;
    return commit_view(backend, &next, active, descriptor, staged);
}
