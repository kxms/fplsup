#include "preview.h"

#include <float.h>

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
    if (squeeze >= 1) {
        const double height = out->height / squeeze;
        out->y += (out->height - height) / 2;
        out->height = height;
    } else {
        const double width = out->width * squeeze;
        out->x += (out->width - width) / 2;
        out->width = width;
    }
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

static bool live_view_page(const char *name, size_t size)
{
    static const char pages[][20] = {
        "LV_STILL_LARGE", "LV_STILL_MEDIUM", "LV_CINE_LARGE", "LV_CINE_MEDIUM",
        "LV_STILLlike_LARGE", "LV_STILLlike_MEDIUM",
    };
    if (!name)
        return false;

    for (size_t page = 0; page < sizeof pages / sizeof pages[0]; ++page) {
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
           live_view_page(context->page_name, context->page_name_size) &&
           fpl_preview_read_touch_start(event, size, touch_rotated, current, out);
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

    enum { TRANSITION = 0x14, ACTIVE_LAYOUT = 0x84c, LAYOUT_OWNER = 4, LAYOUT_NAME = 8 };
    uint8_t fields[8];
    if (!reader->read(reader->context, UINT32_C(0xc37b6b10), fields, 4))
        return FPL_TOUCH_LAYOUT;
    const uint32_t app = read_word(fields);
    if (!app || (app & 3u) || app > UINT32_MAX - ACTIVE_LAYOUT - sizeof fields ||
        !reader->read(reader->context, app + TRANSITION, fields, 4) || read_word(fields) ||
        !reader->read(reader->context, app + ACTIVE_LAYOUT, fields, sizeof fields))
        return FPL_TOUCH_LAYOUT;
    const uint32_t layout = read_word(fields);
    if (!layout || (layout & 3u) || layout != read_word(fields + 4) ||
        layout > UINT32_MAX - LAYOUT_NAME - 4 ||
        !reader->read(reader->context, layout + LAYOUT_OWNER, fields, sizeof fields) ||
        read_word(fields) != app)
        return FPL_TOUCH_LAYOUT;

    char name[20];
    const uint32_t name_address = read_word(fields + 4);
    if (!name_address || name_address > UINT32_MAX - sizeof name ||
        !reader->read(reader->context, name_address, name, sizeof name) ||
        !live_view_page(name, sizeof name))
        return FPL_TOUCH_PAGE;
    *out = sample;
    return FPL_TOUCH_READY;
}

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
