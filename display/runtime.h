#ifndef FPL_DISPLAY_RUNTIME_H
#define FPL_DISPLAY_RUNTIME_H

#include "controller.h"
#include "native_lock.h"
#include "observer.h"
#include <stdatomic.h>

enum fpl_display_frame_stage {
    FPL_DISPLAY_FRAME_NONE,
    FPL_DISPLAY_FRAME_LOCK,
    FPL_DISPLAY_FRAME_SNAPSHOT,
    FPL_DISPLAY_FRAME_ROUTE,
    FPL_DISPLAY_FRAME_UPDATE,
};

enum fpl_display_geometry_action {
    FPL_DISPLAY_GEOMETRY_NONE,
    FPL_DISPLAY_GEOMETRY_BASELINE,
    FPL_DISPLAY_GEOMETRY_REFRESH,
    FPL_DISPLAY_GEOMETRY_TAP,
    FPL_DISPLAY_GEOMETRY_DESQUEEZE,
};

struct fpl_display_runtime {
    struct fpl_display_controller controller;
    void *io_context;
    bool (*write)(void *context, uint32_t address, const void *data, size_t size);
    int32_t (*wait)(uint32_t semaphore, int32_t timeout);
    int32_t (*signal)(uint32_t semaphore);
    /* A failed release pins this runtime and its owning module. */
    struct fpl_display_native_lock failed_release;
    uint32_t baseline_generation, baseline_layers, lcd_orientation_mask;
    bool baseline_valid, baseline_touch_rotated, restore_pending, lcd_touch_owned;
    _Atomic bool stopping, restored;
};

enum { FPL_DISPLAY_SETTINGS = 3, FPL_DISPLAY_STOP = 4 };
struct fpl_display_settings {
    struct fpl_preview_options options;
    bool tap_zoom_enabled;
};

/* Register with the resident observer and preserve VFP at its permanent
 * entry. The resident must check failed_release.count before reclamation.
 * Original frame callbacks provide the live frame dispatcher; the runtime
 * reads the matching mode generation from the native dispatch state. */
uint32_t fpl_display_runtime_dispatch(void *context, unsigned event, void *data);

/* Bind the fp L 3.02 native memory and semaphore operations. Call only for
 * the verified firmware with initialized display objects. */
void fpl_display_platform_bind(struct fpl_display_runtime *runtime);

#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
bool fpl_display_status_origin_ready(void);
#endif

/* Loader-serialized registration and stop. Stop returns false until a
 * subsequent frame has restored native geometry/direction and all callback
 * references have drained. The module stays resident during that interval. */
bool fpl_display_runtime_open(struct fpl_display_observer *observer,
                              struct fpl_display_runtime *runtime);
bool fpl_display_runtime_stop(struct fpl_display_observer *observer,
                              struct fpl_display_runtime *runtime);

#endif
