#include "controller.h"
#include <float.h>

bool fpl_display_controller_configure(struct fpl_display_controller *controller,
                                      struct fpl_preview_options options, bool tap_zoom_enabled)
{
    if (!controller || !(options.squeeze > 0 && options.squeeze <= DBL_MAX) ||
        !controller->backend.begin || !controller->backend.end ||
        !controller->backend.begin(controller->backend.context))
        return false;
    if (controller->options.squeeze != options.squeeze ||
        controller->options.mirror != options.mirror ||
        controller->options.rotate180 != options.rotate180 ||
        controller->tap_zoom_enabled != tap_zoom_enabled) {
        controller->touch_pending = false;
        controller->touch_latched = false;
    }
    controller->options = options;
    controller->tap_zoom_enabled = tap_zoom_enabled;
    controller->backend.end(controller->backend.context);
    return true;
}

static bool already_locked(void *context)
{
    (void)context;
    return true;
}

static void keep_locked(void *context)
{
    (void)context;
}

uint32_t fpl_display_controller_apply_frame(struct fpl_display_controller *controller,
                                            struct fpl_display_frame *frame,
                                            const struct fpl_preview_native_snapshot *snapshot)
{
    frame->generation = snapshot->generation;
    struct fpl_preview_backend locked = controller->backend;
    locked.begin = already_locked;
    locked.end = keep_locked;
    struct fpl_preview proposed = controller->active;
    if (!controller->tap_zoom_enabled) {
        controller->touch_pending = false;
        if (proposed.zoom > 1)
            proposed.zoom = 0;
    }
    const unsigned zoom = controller->active.zoom > 1 ? 1 : 2;
    const struct fpl_preview_sample *tap = NULL;
    if (controller->tap_zoom_enabled && controller->touch_pending)
        tap = &controller->pending_touch;
    frame->result = fpl_preview_commit_native_frame(&locked, frame->descriptor, frame->size,
                                                    snapshot, controller->options, tap, zoom,
                                                    &proposed);
    if (frame->result == FPL_PREVIEW_COMMITTED || frame->result == FPL_PREVIEW_UNKNOWN) {
        controller->active = proposed;
        controller->touch_pending = false;
    }
    return frame->result == FPL_PREVIEW_COMMITTED;
}

static uint32_t update_frame(struct fpl_display_controller *controller,
                             struct fpl_display_frame *frame)
{
    frame->result = FPL_PREVIEW_UNAVAILABLE;
    struct fpl_preview_native_snapshot snapshot;
    if (!fpl_preview_read_fp_l_frame_display(&controller->reader, frame->dispatch,
                                              controller->cache,
                                              sizeof controller->cache, &snapshot))
        return 0;
    return fpl_display_controller_apply_frame(controller, frame, &snapshot);
}

static uint32_t update_touch(struct fpl_display_controller *controller,
                             struct fpl_display_touch *touch)
{
    touch->rejected = FPL_TOUCH_READY;
    if (fpl_preview_touch_ended(touch->record, touch->size)) {
        controller->touch_latched = false;
        return 0;
    }
    if (!fpl_preview_touch_contacts(touch->record, touch->size))
        return 0;
    /* Some UI paths omit the release record. A gap in contact records
     * re-arms the next tap, while continuous samples keep the latch set. */
    const uint32_t gap = touch->timestamp_us - controller->last_contact_us;
    controller->last_contact_us = touch->timestamp_us;
    if (controller->touch_latched && gap < 180000u) {
        touch->rejected = FPL_TOUCH_HELD;
        return 0;
    }
    controller->touch_latched = false;
    if (controller->touch_pending) {
        touch->rejected = FPL_TOUCH_PENDING;
        return 0;
    }
    struct fpl_preview_sample sample;
    touch->rejected = fpl_preview_check_fp_l_ui_touch(&controller->reader, touch->record, touch->size,
                             touch->rotated, controller->tap_zoom_enabled, &controller->active, &sample);
    if (touch->rejected != FPL_TOUCH_READY)
        return 0;
    struct fpl_preview proposed;
    const unsigned zoom = controller->active.zoom > 1 ? 1 : 2;
    if (!fpl_preview_tap_zoom(&controller->active, sample, zoom, &proposed)) {
        touch->rejected = FPL_TOUCH_OUTSIDE;
        return 0;
    }
    controller->pending_touch = sample;
    controller->touch_pending = true;
    controller->touch_latched = true;
    return 1;
}

uint32_t fpl_display_controller_dispatch(void *context, unsigned event, void *data)
{
    struct fpl_display_controller *controller = context;
    if (!controller || !data || !controller->backend.begin || !controller->backend.end ||
        !controller->backend.read || !controller->backend.write ||
        !controller->backend.begin(controller->backend.context))
        return 0;
    uint32_t handled = 0;
    switch (event) {
    case FPL_DISPLAY_FRAME:
        handled = update_frame(controller, data);
        break;
    case FPL_DISPLAY_TOUCH:
        handled = update_touch(controller, data);
        break;
    default:
        break;
    }
    controller->backend.end(controller->backend.context);
    return handled;
}
