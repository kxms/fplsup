#ifndef FPL_PHOTO_CAPTURE_PLAN_H
#define FPL_PHOTO_CAPTURE_PLAN_H

#include "capture_geometry.h"
#include "capture_modes.h"
#include "strength.h"

/* Value-only contract shared by the zoom, HDR and encoder processing stages.
 * No device addresses, callbacks, storage operations or global settings. A
 * caller owns one plan per exposure and serializes changes to that plan. */
struct fpl_photo_selection {
    uint32_t width, height; /* Bayer output canvas, before the JPEG window */
    uint32_t zoom_percent;
    enum fpl_hdr_capture_mode mode;
    enum fpl_hdr_jpeg_quality hdr_quality;
    enum fpl_hdr_strength strength;
};

enum fpl_photo_plan_stage {
    FPL_PHOTO_PLAN_EMPTY,
    FPL_PHOTO_PLAN_SELECTED,
    FPL_PHOTO_PLAN_GEOMETRY,
    FPL_PHOTO_PLAN_ENCODED,
};

struct fpl_photo_capture_plan {
    uint64_t exposure;
    struct fpl_photo_selection selection;
    uint32_t factory_quality;
    enum fpl_hdr_jpeg_quality jpeg_quality;
    uint32_t jpeg_budget_divisor;
    uint32_t map_width, map_height; /* full grid until encode, then final map */
    bool write_jpeg, write_dng, build_gainmap;
    struct fpl_hdr_capture_geometry geometry;
    enum fpl_photo_plan_stage stage;
};

/* Zero-initialize a separate plan for each exposure. Start with actual
 * capture quality, not a later GUI selection. Identical repeated begin
 * events are idempotent at every stage; they cannot replace locked settings.
 * A nonempty plan cannot be reused for another exposure. Native
 * carrier values: DNG+JPEG=0, Fine=2, Normal=3, Basic=4. HDR JPEG quality is
 * independent of that carrier. A rejected event never modifies the plan. */
bool fpl_photo_capture_begin(struct fpl_photo_capture_plan *plan, uint64_t exposure,
                             const struct fpl_photo_selection *selection,
                             uint32_t actual_factory_quality);

/* Accept the already-resolved window from the same exposure. It is copied
 * unchanged: zoom_percent must never crop it for a second time. Repeated
 * identical events are idempotent; conflicting events are rejected. */
bool fpl_photo_capture_resolved(struct fpl_photo_capture_plan *plan, uint64_t exposure,
                                const struct fpl_hdr_capture_geometry *geometry);

/* Bind the encoder's actual size, preset and visible rectangle. This checks
 * the processing contract; it does not call or replace a JPEG encoder. */
bool fpl_photo_capture_encoded(struct fpl_photo_capture_plan *plan, uint64_t exposure,
                               uint32_t yuv_width, uint32_t yuv_height,
                               uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                               enum fpl_hdr_jpeg_quality actual_quality);

/* Pure state used by the real single capture owner. Selection dimensions are
 * zero until the original Bayer request supplies them. Native pointer/task
 * admission stays in the adapter; no addresses or device calls live here. */
struct fpl_photo_capture_flow {
    struct fpl_photo_capture_plan plan;
    struct fpl_photo_selection selection;
    uint64_t exposure;
    uint32_t ticket, factory_quality;
    enum fpl_hdr_jpeg_quality effective_quality;
    bool finished, processing, bayer, native_encoded, hdr_fallback;
    /* RAW and JPEG have separate native workers. The JPEG worker is bound
     * only after the exposure/registry/RAW/manager/output-size join succeeds. */
    uint32_t encoder_task, encoder_manager;
};

/* Opaque native-owner tokens are compared only, never dereferenced. The
 * original registry may acquire its JPEG manager after exposure selection. */
struct fpl_photo_owner_identity {
    uint32_t frame_token, registry_token, raw_token, factory_quality;
};
/* Native scope registration and processing may run on different tasks.
 * Preserve the exposure identity across that handoff; task affinity starts
 * at processing and is checked by subsequent Bayer/encoder adapters. */
bool fpl_photo_processing_identity_matches(const struct fpl_photo_owner_identity *expected,
                                            const struct fpl_photo_owner_identity *current,
                                            uint32_t processing_task);
bool fpl_photo_owner_matches(const struct fpl_photo_owner_identity *expected,
                             const struct fpl_photo_owner_identity *current,
                             uint32_t manager_token, uint32_t first_owner, uint32_t second_owner);

bool fpl_photo_flow_select(struct fpl_photo_capture_flow *, uint64_t exposure,
                           uint32_t ticket, const struct fpl_photo_selection *, uint32_t factory);
bool fpl_photo_flow_process(struct fpl_photo_capture_flow *, uint64_t exposure);
bool fpl_photo_flow_bayer(struct fpl_photo_capture_flow *, uint64_t exposure,
                          uint32_t width, uint32_t height);
bool fpl_photo_flow_bind_encoder(struct fpl_photo_capture_flow *, uint64_t exposure,
                                  const struct fpl_photo_owner_identity *expected,
                                  const struct fpl_photo_owner_identity *current,
                                  uint32_t manager, uint32_t first_owner, uint32_t second_owner,
                                  uint32_t task, uint32_t yuv_width, uint32_t yuv_height);
bool fpl_photo_flow_resolved(struct fpl_photo_capture_flow *, uint64_t exposure,
                             const struct fpl_hdr_capture_geometry *);
bool fpl_photo_flow_quality_verified(struct fpl_photo_capture_flow *, uint64_t exposure,
                                     enum fpl_hdr_jpeg_quality);
/* A matching native encoder completion is recorded even if HDR's geometry or
 * requested quality is unavailable. This allows an ordinary JPEG fallback to
 * finish its crop ticket instead of blocking the return to live view. */
bool fpl_photo_flow_encoded(struct fpl_photo_capture_flow *, uint64_t exposure,
                            uint32_t yw, uint32_t yh, uint32_t x, uint32_t y,
                            uint32_t width, uint32_t height);
bool fpl_photo_flow_finish(struct fpl_photo_capture_flow *, uint64_t exposure, bool hdr_muxed);

#endif
