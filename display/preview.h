#ifndef FPL_DISPLAY_PREVIEW_H
#define FPL_DISPLAY_PREVIEW_H

#include "geometry.h"

#include <stddef.h>

/* ARM callback boundary for the VFPv3-D16 core. The original context must
 * already permit VFP access and keep its VFP state across task switches. */
uint32_t fpl_preview_call_preserving_vfp(uint32_t (*callback)(void *), void *context);

struct fpl_picture_rect {
    uint16_t frame_width, frame_height;
    uint16_t x, y, width, height;
};

struct fpl_picture_geometry {
    struct fpl_picture_rect rectangles[2];
    uint32_t logical_layer;
};

/* Resolve the original picture layer from the picture-output selector.
 * The two values are sampled from the same native selector snapshot. */
unsigned fpl_native_picture_layer(uint32_t output_selector, uint32_t output_format);

/* Resolve a submitted native overlay. False means the original dispatcher
 * disables this overlay request in the given picture mode. */
bool fpl_native_overlay_layer(uint32_t output_selector, uint32_t output_format,
                              bool alternate_request, unsigned *layer);

/* Read the two native geometry fields from a copied fp L 3.02 picture
 * descriptor. Rectangles are ordered input then output. The mode adapter
 * determines whether this logical layer currently serves the LCD. */
bool fpl_preview_read_picture(const uint8_t *descriptor, size_t size,
                              struct fpl_picture_geometry *out);

/* Stage an input crop and output rectangle in a descriptor copy. Only the
 * two rectangles change. rounded receives the pixel geometry for touch. */
bool fpl_preview_stage_picture(uint8_t *descriptor, size_t size,
                               uint32_t expected_layer, const struct fpl_view *view,
                               struct fpl_view *rounded);

struct fpl_preview_input {
    struct fpl_rect source;
    struct fpl_rect lcd;
    struct fpl_layer_route route;
    struct fpl_lcd_layers roles;
    uint32_t native_layers;
    uint32_t generation;
    bool native_touch_rotated;
};

struct fpl_preview_options {
    double squeeze;
    bool mirror;
    bool rotate180;
};

struct fpl_preview {
    struct fpl_view view;
    struct fpl_orientation_plan orientation;
    struct fpl_rect full_source;
    struct fpl_rect lcd;
    struct fpl_picture_geometry native_picture;
    struct fpl_preview_options options;
    uint32_t generation;
    uint32_t view_revision;
    unsigned zoom;
    unsigned picture_layer;
};

struct fpl_preview_sample {
    int x, y;
    uint32_t generation;
    bool touch_rotated;
    uint32_t view_revision;
};

/* Decode a stock fp L 3.02 TouchOperationObserver contact-start record.
 * The caller selects the live-view consumer and reports the rotation used
 * to produce the event. Call while the committed view is still current. */
bool fpl_preview_read_touch_start(const uint8_t *event, size_t size, bool touch_rotated,
                                  const struct fpl_preview *current, struct fpl_preview_sample *out);

struct fpl_preview_touch_context {
    const char *page_name;
    size_t page_name_size;
    uint32_t active_layout, requested_layout;
    bool transitioning;
    bool tap_zoom_enabled;
};

/* Get a contact only on a stable stock live-view page. The context and the
 * event are captured during the same UI dispatch. False leaves the event
 * available to the original observer. */
bool fpl_preview_read_live_touch(const struct fpl_preview_touch_context *context,
                                 const uint8_t *event, size_t size, bool touch_rotated,
                                 const struct fpl_preview *current, struct fpl_preview_sample *out);

struct fpl_preview_reader {
    void *context;
    /* Return false if any byte is outside the readable firmware region. */
    bool (*read)(void *context, uint32_t address, void *data, size_t size);
};

#ifdef FPL_DISPLAY_HYBRID_ZOOM_PREVIEW
enum fpl_zoom_page_kind { FPL_ZOOM_PAGE_OTHER, FPL_ZOOM_PAGE_LIVE, FPL_ZOOM_PAGE_QS,
                          FPL_ZOOM_PAGE_AF };
enum fpl_zoom_page_kind fpl_preview_hybrid_zoom_page_kind(
    const struct fpl_preview_reader *reader, bool returning);
/* A native touch boundary requests a crop recheck without consuming AF input. */
bool fpl_preview_hybrid_zoom_touch_boundary(const uint8_t *event, size_t size);
/* Read the current target from a supported photo page and live lens status. */
bool fpl_preview_hybrid_zoom_page(const struct fpl_preview_reader *reader, bool returning);
bool fpl_preview_apply_hybrid_zoom(uint8_t *descriptor, size_t size, unsigned picture,
                                   uint16_t target, uint16_t *ratio);
#ifdef FPL_DISPLAY_HYBRID_ZOOM_62K
bool fpl_preview_crop_lcd_config(uint8_t *config, size_t size, uint16_t percent);
bool fpl_preview_hybrid_zoom_restore_page(const struct fpl_preview_reader *reader);
bool fpl_preview_restore_hybrid_zoom(uint8_t *descriptor, size_t size, uint16_t percent);
#endif
bool fpl_preview_hybrid_zoom_target(const struct fpl_preview_reader *reader, uint16_t *target);
bool fpl_preview_hybrid_zoom_configured_target(const struct fpl_preview_reader *reader,
                                               uint32_t settings, uint16_t *target);

/* Apply a centered crop to a fresh full-frame STILL preview descriptor.
 * A true result with ratio 1x leaves the stock descriptor intact. */
bool fpl_preview_hybrid_zoom_frame(const struct fpl_preview_reader *reader,
                                  uint8_t *descriptor, size_t size, unsigned picture,
                                  bool stopping, uint16_t *ratio);
#endif

enum fpl_touch_check {
    FPL_TOUCH_READY,
    FPL_TOUCH_RECORD,
    FPL_TOUCH_VIEW,
    FPL_TOUCH_LAYOUT,
    FPL_TOUCH_PAGE,
    FPL_TOUCH_HELD,
    FPL_TOUCH_PENDING,
    FPL_TOUCH_OUTSIDE,
};

enum fpl_touch_check fpl_preview_check_fp_l_ui_touch(const struct fpl_preview_reader *reader,
    const uint8_t *event, size_t size, bool rotated, bool enabled,
    const struct fpl_preview *current, struct fpl_preview_sample *out);

/* Capture and decode a 3.02 UI event while the stock GUI owns its layouts.
 * The reader must operate in the same serialized UI dispatch as the event. */
bool fpl_preview_read_fp_l_ui_touch(const struct fpl_preview_reader *reader,
                                    const uint8_t *event, size_t size, bool touch_rotated,
                                    bool tap_zoom_enabled, const struct fpl_preview *current,
                                    struct fpl_preview_sample *out);

/* Build a complete update from one native mode snapshot. Begin at 1x. The
 * caller commits the result before using it for touch. */
bool fpl_preview_prepare(const struct fpl_preview_input *input,
                         struct fpl_preview_options options, struct fpl_preview *out);

/* Prepare a view for an independently identified LCD output. Every active
 * layer on that output must be identified as picture or overlay. */
bool fpl_preview_prepare_lcd(const struct fpl_preview_input *input, uint8_t lcd_output,
                             struct fpl_preview_options options, struct fpl_preview *out);

/* Use the native descriptor's crop and output rectangle. The input supplies
 * routing, orientation and generation. Its source and LCD fields are ignored.
 * The supplied descriptor is the caller's copy for the current frame. */
bool fpl_preview_prepare_frame(uint8_t *descriptor, size_t size,
                               const struct fpl_preview_input *input, uint8_t lcd_output,
                               struct fpl_preview_options options, struct fpl_preview *out);

/* Prepare the frame for the single panel route in the stock snapshot. */
bool fpl_preview_prepare_panel_frame(uint8_t *descriptor, size_t size,
                                     const struct fpl_preview_input *input,
                                     struct fpl_preview_options options, struct fpl_preview *out);

struct fpl_preview_layer_snapshot {
    uint32_t controls[6];
    uint32_t output_selector, output_format;
    uint8_t submitted_mask;
    uint8_t overlay_requests;
};

/* Read the six consecutive 200-byte layer records from the original
 * display consumer. The caller supplies a synchronized copy and fills the
 * controls and selector in layers. Only the two submission masks are updated. */
bool fpl_preview_read_layer_cache(const uint8_t *cache, size_t size,
                                  struct fpl_preview_layer_snapshot *layers);

/* submitted_mask names logical owners observed on both outputs.
 * overlay_requests names observed normal (bit 0) and alternate (bit 1)
 * overlay submissions for the selector. All fields and the descriptor must
 * come from input's mode generation. input->roles is ignored. */
bool fpl_preview_prepare_observed_frame(uint8_t *descriptor, size_t size,
                                       const struct fpl_preview_input *input,
                                       const struct fpl_preview_layer_snapshot *layers,
                                       struct fpl_preview_options options, struct fpl_preview *out);

struct fpl_preview_native_snapshot {
    const uint8_t *layer_cache;
    size_t layer_cache_size;
    uint32_t generation;
    uint32_t mode_register;
    uint32_t global_control;
    uint32_t native_layers;
    uint32_t output_selector, output_format;
    uint32_t controls[6];
    uint16_t outputs;
    uint8_t remap[4];
    bool native_touch_rotated;
    uint8_t lcd_handoff_layers;
};

/* Identify the incoming picture and, for rotation, the LCD overlays
 * independently accepted by the stock consumer. Zero leaves stock in control. */
uint8_t fpl_preview_lcd_handoff_layers(const struct fpl_preview_native_snapshot *native,
                                      unsigned picture, bool rotate180);

/* Change only the incoming picture message's output rectangle. */
bool fpl_preview_desqueeze_frame(uint8_t *descriptor, size_t size, unsigned picture, double squeeze);

/* Classify the contact fields of a stock touch record without storing coordinates. */
unsigned fpl_preview_touch_contacts(const uint8_t *event, size_t size);
bool fpl_preview_touch_ended(const uint8_t *event, size_t size);

/* Capture using the known 3.02 driver fields and a live consumer/selector.
 * The caller holds the native display configuration while reading and owns
 * the cache buffer for the lifetime of the returned snapshot. A failed read
 * leaves out untouched and may partially fill cache. */
bool fpl_preview_read_fp_l_display(const struct fpl_preview_reader *reader,
                                  uint32_t consumer, uint32_t selector, uint32_t generation,
                                  uint8_t *cache, size_t cache_size,
                                  struct fpl_preview_native_snapshot *out);

/* Resolve the stock picture dispatch object's current selector and its
 * shared consumer. The caller holds the same configuration across this
 * lookup and snapshot capture. Mode counters must agree before capture. */
bool fpl_preview_read_fp_l_frame_display(const struct fpl_preview_reader *reader,
                                        uint32_t dispatch,
                                        uint8_t *cache, size_t cache_size,
                                        struct fpl_preview_native_snapshot *out);

/* Prepare from one copied native display configuration. The caller captures
 * the cache, registers, selectors and descriptor within the same generation. */
bool fpl_preview_prepare_native_frame(uint8_t *descriptor, size_t size,
                                     const struct fpl_preview_native_snapshot *native,
                                     struct fpl_preview_options options, struct fpl_preview *out);

/* Plan the initial view from an accepted, unmodified native picture in the
 * cache. Apply that plan only to a fresh descriptor from the same generation.
 * No cached buffer addresses or other frame-specific data are returned. */
bool fpl_preview_prepare_cached_view(const struct fpl_preview_native_snapshot *native,
                                     struct fpl_preview_options options, struct fpl_preview *out);
bool fpl_preview_read_cached_picture(const struct fpl_preview_native_snapshot *native,
                                     unsigned picture, struct fpl_picture_geometry *out);

/* The sample carries the mode generation, committed view revision and
 * native rotation at capture time.
 * The proposed result does not consume the previous state. out may alias it. */
bool fpl_preview_tap_zoom(const struct fpl_preview *current,
                          struct fpl_preview_sample sample,
                          unsigned zoom, struct fpl_preview *out);

/* Stage a tap-induced crop in a fresh stock descriptor from the same mode. */
bool fpl_preview_stage_tap(uint8_t *descriptor, size_t size,
                           const struct fpl_preview *current, struct fpl_preview_sample sample,
                           unsigned zoom, struct fpl_preview *out);

/* Apply the committed view to a fresh stock descriptor from the same
 * generation. The caller must re-prepare if native geometry changes. */
bool fpl_preview_refresh_frame(uint8_t *descriptor, size_t size,
                               uint32_t generation, const struct fpl_preview *active);

/* Stage the next frame using the last committed view, if still applicable.
 * A mode, geometry or settings change starts at 1x and drops any pending tap.
 * The native generation must cover changes to routing, layer enable and
 * native orientation, as well as changes to the stock display mode.
 * Pass NULL for a missing tap or committed view. The proposed view must be
 * committed before it becomes the basis for subsequent frames and touches. */
bool fpl_preview_update_native_frame(uint8_t *descriptor, size_t size,
                                    const struct fpl_preview_native_snapshot *native,
                                    struct fpl_preview_options options,
                                    const struct fpl_preview *current,
                                    const struct fpl_preview_sample *tap, unsigned zoom,
                                    struct fpl_preview *out);

struct fpl_preview_display_state {
    struct fpl_view view;
    uint32_t layer_bits;
    uint32_t generation;
    bool touch_rotated;
};

struct fpl_preview_backend {
    void *context;
    /* Hold display configuration and touch delivery across apply or restore. */
    bool (*begin)(void *context);
    void (*end)(void *context);
    /* Return canonical geometry, with generation advanced on native changes. */
    bool (*read)(void *context, struct fpl_preview_display_state *state);
    /* Apply only the selected layer bits, plus geometry and touch direction.
     * Returning false may mean only part of the update was applied. */
    bool (*write)(void *context, uint32_t layer_mask,
                  const struct fpl_preview_display_state *state);
};

enum fpl_preview_commit_result {
    FPL_PREVIEW_COMMITTED,
    FPL_PREVIEW_UNAVAILABLE,
    FPL_PREVIEW_STALE,
    FPL_PREVIEW_RESTORED,
    FPL_PREVIEW_UNKNOWN
};

/* Update active before the backend resumes touch delivery. An unknown result
 * invalidates active and requires resynchronizing with the native state. */
enum fpl_preview_commit_result fpl_preview_commit(
    const struct fpl_preview_backend *backend, const struct fpl_preview *next,
    struct fpl_preview *active);

/* Plan and commit a fresh native frame. The caller holds this frame until
 * return. Geometry is copied back only after the backend confirms commit.
 * On failure active follows fpl_preview_commit's restoration semantics. */
enum fpl_preview_commit_result fpl_preview_commit_native_frame(
    const struct fpl_preview_backend *backend, uint8_t *descriptor, size_t size,
    const struct fpl_preview_native_snapshot *native, struct fpl_preview_options options,
    const struct fpl_preview_sample *tap, unsigned zoom, struct fpl_preview *active);

#endif
