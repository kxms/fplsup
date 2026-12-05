#include "runtime.h"
#include "native_backend.h"

#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
static bool status_rotation_profile(struct fpl_preview_options options)
{
    return options.rotate180 && options.squeeze == 1;
}
#endif

static bool held_begin(void *context)
{
    (void)context;
    return true;
}

static void held_end(void *context)
{
    (void)context;
}

static bool geometry_only(const struct fpl_display_runtime *runtime)
{
    const struct fpl_preview_options options = runtime->controller.options;
    return !runtime->stopping && !runtime->restore_pending &&
           (options.squeeze != 1 || runtime->controller.tap_zoom_enabled) &&
           !options.mirror && !options.rotate180;
}

static bool restore_lcd_orientation(struct fpl_display_runtime *runtime)
{
    const uint32_t address = FPL_DISPLAY_LAYER_DIRECTIONS;
    const struct fpl_preview_reader reader = runtime->controller.reader;
    const uint32_t mask = runtime->lcd_orientation_mask;
    const uint32_t rotation = runtime->baseline_touch_rotated;
    uint32_t touch[2];
    if (runtime->lcd_touch_owned &&
        (!reader.read(reader.context, FPL_DISPLAY_TOUCH_ROTATION, touch, sizeof touch) ||
         touch[0] > 1 || touch[1] != FPL_DISPLAY_TOUCH_CLASS))
        return false;
    uint32_t layers;
    if (!reader.read(reader.context, address, &layers, sizeof layers))
        return false;
    const uint32_t baseline = runtime->baseline_layers & mask;
    if ((layers & mask) != baseline) {
        layers = (layers & ~mask) | baseline;
        if (!runtime->write(runtime->io_context, address, &layers, sizeof layers) ||
            !reader.read(reader.context, address, &layers, sizeof layers) || (layers & mask) != baseline)
            return false;
    }
    if (runtime->lcd_touch_owned && touch[0] != rotation &&
        (!runtime->write(runtime->io_context, FPL_DISPLAY_TOUCH_ROTATION, &rotation, sizeof rotation) ||
         !reader.read(reader.context, FPL_DISPLAY_TOUCH_ROTATION, touch, sizeof touch[0]) ||
         touch[0] != rotation))
        return false;
    runtime->lcd_orientation_mask = 0;
    runtime->lcd_touch_owned = false;
    runtime->restore_pending = false;
    runtime->baseline_valid = false;
    runtime->controller.active.zoom = 0;
    runtime->controller.touch_pending = false;
    return true;
}

static bool update_geometry(struct fpl_display_controller *controller, struct fpl_display_frame *frame,
                            const struct fpl_preview_input *input, uint8_t panel)
{
    if (!controller->tap_zoom_enabled) {
        if (!fpl_preview_desqueeze_frame(frame->descriptor, frame->size, input->roles.picture,
                                           controller->options.squeeze))
            return false;
        frame->geometry_action = FPL_DISPLAY_GEOMETRY_DESQUEEZE;
        return true;
    }

    struct fpl_preview *current = &controller->active;
    const struct fpl_preview_options options = controller->options;
    struct fpl_orientation_plan native;
    if (!fpl_plan_lcd_orientation(&input->route, input->roles, input->native_layers,
                                  input->native_touch_rotated, false, false, &native))
        return false;
    bool same_view = current->zoom && current->generation == input->generation &&
        current->picture_layer == input->roles.picture && current->options.squeeze == options.squeeze &&
        current->orientation.layer_mask == native.layer_mask &&
        current->orientation.layer_bits == native.layer_bits &&
        current->orientation.touch_rotated == native.touch_rotated;
    if (same_view && controller->touch_pending) {
        struct fpl_preview next;
        const unsigned zoom = current->zoom > 1 ? 1 : 2;
        if (fpl_preview_stage_tap(frame->descriptor, frame->size, current,
                                  controller->pending_touch, zoom, &next)) {
            *current = next;
            controller->touch_pending = false;
            frame->geometry_action = FPL_DISPLAY_GEOMETRY_TAP;
            return true;
        }
    }
    if (same_view && fpl_preview_refresh_frame(frame->descriptor, frame->size, input->generation, current)) {
        controller->touch_pending = false;
        frame->geometry_action = FPL_DISPLAY_GEOMETRY_REFRESH;
        return true;
    }

    struct fpl_preview next;
    if (!fpl_preview_prepare_frame(frame->descriptor, frame->size, input, panel, options, &next))
        return false;
    next.view_revision = current->view_revision + 1u;
    *current = next;
    controller->touch_pending = false;
    frame->geometry_action = FPL_DISPLAY_GEOMETRY_BASELINE;
    return true;
}

static uint32_t dispatch_locked(struct fpl_display_runtime *runtime, unsigned event, void *data)
{
    if (event == FPL_DISPLAY_STOP) {
        runtime->stopping = true;
        runtime->controller.touch_pending = false;
#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
        if (runtime->lcd_orientation_mask == 0x303000u &&
            status_rotation_profile(runtime->controller.options))
            return 1;
#endif
        if (runtime->lcd_orientation_mask)
            (void)restore_lcd_orientation(runtime);
        runtime->restored = !runtime->restore_pending;
        return 1;
    }
    if (runtime->stopping && (event != FPL_DISPLAY_FRAME || runtime->restored))
        return 0;
    if (runtime->stopping) {
        if (runtime->lcd_orientation_mask) {
            runtime->restored = restore_lcd_orientation(runtime);
            return 0; /* The original picture follows the restored register. */
        }
        runtime->controller.options = (struct fpl_preview_options){1, false, false};
        runtime->controller.tap_zoom_enabled = false;
    }
    struct fpl_preview_native_snapshot snapshot;
    uint32_t lcd_mask = 0;
    struct fpl_display_native_backend native = {
        .context = runtime->io_context,
        .begin = held_begin, .end = held_end,
        .read = runtime->controller.reader.read, .write = runtime->write,
    };
    /* Reader and writer use the same bounded I/O context. */
    if (event == FPL_DISPLAY_FRAME) {
        struct fpl_display_frame *frame = data;
        struct fpl_layer_route route;
        frame->stage = FPL_DISPLAY_FRAME_SNAPSHOT;
        if (!fpl_preview_read_fp_l_frame_display(&runtime->controller.reader, frame->dispatch,
                                                 runtime->controller.cache,
                                                 sizeof runtime->controller.cache, &snapshot))
            return 0;
        frame->stage = FPL_DISPLAY_FRAME_ROUTE;
        const unsigned picture = fpl_native_picture_layer(snapshot.output_selector, snapshot.output_format);
        if (!fpl_decode_layer_route(snapshot.outputs, snapshot.mode_register, snapshot.remap, &route) ||
            !fpl_resolve_layer(&route, picture, &native.hardware_layer))
            return 0;
        frame->generation = snapshot.generation;
        if (geometry_only(runtime)) {
            uint8_t panel, output;
            frame->stage = FPL_DISPLAY_FRAME_UPDATE;
            if (!fpl_panel_output(&route, &panel) || !fpl_layer_output(&route, picture, &output) ||
                output != panel || !(fpl_display_layer_gates(snapshot.global_control) & (1u << picture)))
                return 0;
            const struct fpl_preview_input input = {
                .route = route, .roles = {.picture = picture, .active_mask = 1u << picture},
                .native_layers = snapshot.native_layers, .generation = snapshot.generation,
                .native_touch_rotated = snapshot.native_touch_rotated,
            };
            if (!update_geometry(&runtime->controller, frame, &input, panel))
                return 0;
            struct fpl_picture_geometry previous;
            if (fpl_preview_read_cached_picture(&snapshot, picture, &previous)) {
                const struct fpl_picture_rect crop = previous.rectangles[0];
                frame->cached_crop = crop.width | (uint32_t)crop.height << 16;
            }
            frame->output_selector = snapshot.output_selector;
            frame->output_format = snapshot.output_format;
            frame->result = FPL_PREVIEW_COMMITTED;
            return 1;
        }
        native.descriptor = frame->descriptor;
        native.descriptor_size = frame->size;
        native.generation = snapshot.generation;
        const struct fpl_preview_options options = runtime->controller.options;
        uint8_t panel;
        const bool lcd_only = fpl_panel_output(&route, &panel) && route.outputs == panel;
        if (lcd_only && (options.mirror || options.rotate180) &&
            (!runtime->restore_pending || runtime->lcd_orientation_mask)) {
            snapshot.lcd_handoff_layers = fpl_preview_lcd_handoff_layers(&snapshot, picture,
                                                                         options.rotate180);
#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
            if (picture == 3 && (snapshot.lcd_handoff_layers & 0x28u) == 0x28u &&
                status_rotation_profile(options) && fpl_display_status_origin_ready())
                snapshot.lcd_handoff_layers &= 0x28u;
#endif
            for (unsigned layer = 0; layer < 6; ++layer) {
                if (snapshot.lcd_handoff_layers & (1u << layer))
                    lcd_mask |= (options.rotate180 ? 3u : 1u) << (4 * layer);
            }
        }
        if (runtime->lcd_orientation_mask &&
            (lcd_mask != runtime->lcd_orientation_mask ||
             snapshot.generation != runtime->baseline_generation)) {
            if (restore_lcd_orientation(runtime))
                frame->result = FPL_PREVIEW_RESTORED;
            return 0; /* Let the original picture use the restored registers. */
        }
        if (!runtime->baseline_valid || runtime->baseline_generation != snapshot.generation) {
            runtime->baseline_layers = snapshot.native_layers;
            runtime->baseline_touch_rotated = snapshot.native_touch_rotated;
            runtime->baseline_generation = snapshot.generation;
            runtime->baseline_valid = true;
        }
        if (lcd_mask) {
            snapshot.native_layers = (snapshot.native_layers & ~lcd_mask) |
                                     (runtime->baseline_layers & lcd_mask);
            if (options.rotate180)
                snapshot.native_touch_rotated = runtime->baseline_touch_rotated;
        } else {
            snapshot.native_layers = runtime->baseline_layers;
            snapshot.native_touch_rotated = runtime->baseline_touch_rotated;
        }
        frame->stage = FPL_DISPLAY_FRAME_UPDATE;
    }
    fpl_display_native_backend_bind(&native, &runtime->controller.backend);
    uint32_t result;
    if (event == FPL_DISPLAY_SETTINGS) {
        const struct fpl_display_settings *settings = data;
        result = fpl_display_controller_configure(&runtime->controller, settings->options,
                                                  settings->tap_zoom_enabled);
    } else if (event == FPL_DISPLAY_FRAME) {
        struct fpl_display_frame *frame = data;
        result = fpl_display_controller_apply_frame(&runtime->controller, frame, &snapshot);
        if (frame->result == FPL_PREVIEW_UNAVAILABLE) {
            struct fpl_preview_layer_snapshot layers = {
                .output_selector = snapshot.output_selector,
                .output_format = snapshot.output_format,
            };
            const bool cache_valid = fpl_preview_read_layer_cache(snapshot.layer_cache,
                                                     snapshot.layer_cache_size, &layers);
            frame->output_selector = snapshot.output_selector;
            frame->output_format = snapshot.output_format;
            frame->layer_masks = layers.submitted_mask |
                (uint32_t)layers.overlay_requests << 6 |
                (uint32_t)fpl_enabled_hardware_layers(snapshot.controls) << 8 |
                (uint32_t)fpl_display_layer_gates(snapshot.global_control) << 16 |
                (uint32_t)cache_valid << 24;
        }
    } else {
        result = fpl_display_controller_dispatch(&runtime->controller, event, data);
    }
    runtime->controller.backend = (struct fpl_preview_backend){0};
    if (event == FPL_DISPLAY_FRAME) {
        enum fpl_preview_commit_result frame_result = ((struct fpl_display_frame *)data)->result;
        if (runtime->stopping && frame_result == FPL_PREVIEW_COMMITTED) {
            runtime->restore_pending = false;
            runtime->restored = true;
        } else if (frame_result == FPL_PREVIEW_COMMITTED || frame_result == FPL_PREVIEW_UNKNOWN) {
            const struct fpl_preview_options options = runtime->controller.options;
            runtime->restore_pending = frame_result == FPL_PREVIEW_UNKNOWN ||
                options.squeeze != 1 || options.mirror || options.rotate180 ||
                runtime->controller.tap_zoom_enabled;
            if (lcd_mask) {
                runtime->lcd_orientation_mask = lcd_mask;
                runtime->lcd_touch_owned = runtime->controller.options.rotate180;
            }
        }
    }
    return result;
}

uint32_t fpl_display_runtime_dispatch(void *context, unsigned event, void *data)
{
    struct fpl_display_runtime *runtime = context;
    if (!runtime || !data || !runtime->write || runtime->failed_release.count ||
        runtime->controller.reader.context != runtime->io_context ||
        (event != FPL_DISPLAY_FRAME && event != FPL_DISPLAY_TOUCH &&
         event != FPL_DISPLAY_SETTINGS && event != FPL_DISPLAY_STOP))
        return 0;
    if (event == FPL_DISPLAY_FRAME) {
        struct fpl_display_frame *frame = data;
        frame->result = FPL_PREVIEW_UNAVAILABLE;
        frame->stage = FPL_DISPLAY_FRAME_LOCK;
    }

    struct fpl_display_native_lock lock = {
        .reader = runtime->controller.reader, .wait = runtime->wait, .signal = runtime->signal,
    };
    if (!fpl_display_native_lock_acquire(&lock)) {
        if (lock.count)
            runtime->failed_release = lock;
        return 0;
    }
    const uint32_t result = dispatch_locked(runtime, event, data);
    if (!fpl_display_native_lock_release(&lock))
        runtime->failed_release = lock;
    return result;
}

bool fpl_display_runtime_open(struct fpl_display_observer *observer,
                              struct fpl_display_runtime *runtime)
{
    return runtime && !runtime->stopping && !runtime->failed_release.count &&
           fpl_display_observer_open(observer, runtime, fpl_display_runtime_dispatch, runtime);
}

bool fpl_display_runtime_stop(struct fpl_display_observer *observer,
                              struct fpl_display_runtime *runtime)
{
    if (!observer || !runtime || runtime->failed_release.count)
        return false;
    if (!observer->owner)
        return runtime->restored;
    if (observer->owner != runtime)
        return false;
    if (!runtime->stopping &&
        !fpl_display_runtime_dispatch(runtime, FPL_DISPLAY_STOP, runtime))
        return false;
    return runtime->restored && fpl_display_observer_close(observer, runtime);
}
