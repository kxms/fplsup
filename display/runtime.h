#ifndef FPL_DISPLAY_RUNTIME_H
#define FPL_DISPLAY_RUNTIME_H

#include "controller.h"
#include "native_lock.h"
#include "observer.h"
#include <stdatomic.h>
#include "lcd_submit_status.h"
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
#include "../zoom/native_still.h"
#endif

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
    FPL_DISPLAY_GEOMETRY_HYBRID_ZOOM,
};

struct fpl_display_runtime {
    uint32_t (*flip_mask)(uint32_t layers, uint32_t rotate);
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
    uint32_t stop_geometry_reject; /* Stop-only observation; never admission. */
    struct fpl_lcd_submit_status lcd_submit;
#if defined(FPL_DISPLAY_HYBRID_ZOOM_REFRESH) || defined(FPL_DISPLAY_HYBRID_ZOOM_EVENT)
    /* Completed picture handoffs in the upper half, Q12 ratio below. */
    _Atomic uint32_t hybrid_submission;
#endif
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
    struct fpl_native_zoom_shared *shared_zoom;
    _Atomic bool zoom_profile_valid;
    _Atomic uint32_t zoom_lcd_dispatch;
    uint32_t zoom_frame_ticket;
    unsigned zoom_frames_waited;
    /* Geometry only, scoped to the last accepted live preview. */
    uint32_t crop_dispatch, crop_generation;
    uint16_t crop_ratio;
    struct fpl_picture_rect crop_output;
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
    _Atomic unsigned exit_stage, exit_reason;
    _Atomic uintptr_t exit_lcd_active;
    bool focal_owned, focal_busy, focal_native_valid, focal_reassert;
    _Atomic bool focal_closing;
    uint32_t focal_native_value,focal_native_type,focal_last_value,focal_last_type;
    uint32_t focal_observed_value,focal_observed_type,focal_overwrites,focal_confirmed,focal_lookup_failures;
    unsigned focal_wait_idle,focal_send_attempts,focal_misses;
    uint32_t focal_last_optical,focal_last_percent,focal_acquires,focal_restores,focal_blocked;
#endif
#endif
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

#ifdef FPL_DISPLAY_HYBRID_ZOOM_REFRESH
/* Request the same native picture refresh used by the display slots task. */
bool fpl_display_platform_refresh_picture(void);
#endif

#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
bool fpl_display_runtime_zoom_target(struct fpl_display_runtime *runtime, uint16_t *target);
bool fpl_display_platform_hybrid_62k_profile(void);
bool fpl_display_platform_hybrid_photo_profile(bool allow_hdr_dng);
#ifdef FPL_DISPLAY_HYBRID_ZOOM_SETTINGS
void fpl_display_platform_zoom_focal(struct fpl_display_runtime *runtime, uint16_t percent,
                                      bool restoring);
#endif
uint32_t fpl_display_runtime_lcd(struct fpl_display_runtime *runtime, uint8_t *config,
                               uint32_t origin, bool after, uint32_t status);
uint32_t fpl_display_runtime_restore_picture(struct fpl_display_runtime *runtime,
                                             const struct fpl_display_frame *frame);
#endif

#ifdef FPL_DISPLAY_HYBRID_ZOOM_EVENT
/* Queue only the current native picture, without the general refresh path. */
bool fpl_display_platform_submit_lcd_picture(struct fpl_display_runtime *runtime);
bool fpl_native_lens_observe(void (*notify)(void));
bool fpl_native_focus_observe(void (*notify)(void));
void fpl_native_lens_disarm(void);
bool fpl_native_lens_drained(void);
#endif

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
