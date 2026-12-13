#ifndef FPL_DISPLAY_CONTROLLER_H
#define FPL_DISPLAY_CONTROLLER_H

#include "preview.h"

struct fpl_display_controller {
    struct fpl_preview_reader reader;
    struct fpl_preview_backend backend;
    struct fpl_preview_options options;
    struct fpl_preview active;
    struct fpl_preview_sample pending_touch;
    uint8_t cache[1200];
    uint32_t last_contact_us;
    bool tap_zoom_enabled;
    bool touch_pending;
    bool touch_latched;
};

enum fpl_display_event {
    FPL_DISPLAY_FRAME = 1,
    FPL_DISPLAY_TOUCH = 2,
};

struct fpl_display_frame {
    uint32_t dispatch, generation;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
    uint32_t origin;
#endif
    uint8_t *descriptor;
    size_t size;
    enum fpl_preview_commit_result result;
    unsigned stage;
    uint32_t output_selector, output_format, layer_masks;
    uint32_t geometry_action, cached_crop;
};

struct fpl_display_touch {
    const uint8_t *record;
    size_t size;
    bool rotated;
    uint32_t timestamp_us;
    enum fpl_touch_check rejected;
};

/* Register this callback with the resident observer. Reader/backend storage
 * and the controller belong to the module until observer close drains.
 * backend.begin serializes frame, touch and settings access and holds the
 * native configuration stable. The resident owns VFP preservation. */
uint32_t fpl_display_controller_dispatch(void *context, unsigned event, void *data);

/* Apply a frame using the snapshot captured under the caller's display lock. */
uint32_t fpl_display_controller_apply_frame(struct fpl_display_controller *controller,
                                            struct fpl_display_frame *frame,
                                            const struct fpl_preview_native_snapshot *snapshot);

/* Serialize a settings update with touch and frame dispatch. A changed
 * setting discards pending input. The next accepted frame applies it. */
bool fpl_display_controller_configure(struct fpl_display_controller *controller,
                                      struct fpl_preview_options options, bool tap_zoom_enabled);

#endif
