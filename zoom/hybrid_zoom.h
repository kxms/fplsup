#ifndef FPL_HYBRID_ZOOM_H
#define FPL_HYBRID_ZOOM_H

#include <stdbool.h>
#include <stdint.h>
#include "settings.h"

enum { FPL_HYBRID_ZOOM_ONE = 4096, FPL_HYBRID_ZOOM_MAX = 3 * FPL_HYBRID_ZOOM_ONE };
enum { FPL_HYBRID_ZOOM_LENS_STATUS = 0xc30339a4u };

static inline uint16_t fpl_hybrid_zoom_18_40(uint32_t focal, uint32_t wide, uint32_t tele)
{
    if (wide != 180u || tele != 400u || focal < wide || focal > tele)
        return 0;
    return (uint16_t)(FPL_HYBRID_ZOOM_ONE + ((focal - 180u) * FPL_HYBRID_ZOOM_ONE + 110u) / 220u);
}

static inline uint16_t fpl_hybrid_zoom_native_percent(uint16_t ratio)
{
    return (uint16_t)(((uint32_t)ratio * 100u + FPL_HYBRID_ZOOM_ONE / 2u) / FPL_HYBRID_ZOOM_ONE);
}

static inline uint16_t fpl_hybrid_zoom_from_percent(uint16_t percent)
{
    return (uint16_t)(((uint32_t)percent * FPL_HYBRID_ZOOM_ONE + 50u) / 100u);
}

/* An original UI event can replace the native picture without changing the
 * lens sample. Reapply once; an unchanged lens alone does not poll the GUI. */
static inline bool fpl_hybrid_zoom_submit_needed(uint16_t previous, uint16_t target,
                                                uint32_t presented, bool native_event)
{
    return target != previous || (target > FPL_HYBRID_ZOOM_ONE &&
        (native_event || presented != fpl_hybrid_zoom_native_percent(target)));
}

struct fpl_hybrid_zoom_window {
    uint16_t x, y, width, height;
};

/* Focal lengths are in tenths of a millimeter. Crop ramps from 1x at wide
 * to limit at tele. A zero or out-of-range lens sample is unavailable. */
bool fpl_hybrid_zoom_ratio(uint16_t focal, uint16_t wide, uint16_t tele,
                           uint16_t limit, uint16_t *ratio);

/* Any reporting zoom lens. KEEP_WIDE reserves the first half of its physical
 * range for optical zoom, then eases the crop in continuously. Invalid or
 * missing lens telemetry (including primes) gives an uncropped view. */
bool fpl_hybrid_zoom_configured_ratio(uint32_t focal, uint32_t wide, uint32_t tele,
                                     uint32_t settings, uint16_t *ratio);

/* Center the Q12 ratio in the specified uncropped image domain. Each edge's
 * inset is rounded down to the given power-of-two pixel alignment. */
bool fpl_hybrid_zoom_window(uint16_t width, uint16_t height, uint16_t ratio,
                            uint16_t x_align, uint16_t y_align,
                            struct fpl_hybrid_zoom_window *out);

struct fpl_hybrid_zoom_isp_geometry {
    struct fpl_hybrid_zoom_window input;
    uint32_t horizontal_step, vertical_step;
    uint16_t horizontal_center_phase, vertical_center_phase;
};

/* Project the same Q12 ratio into the ISP's input domain, with the stock
 * Bayer alignment and step rounding. The Q13 center phases account for
 * step truncation only. The integer origin and existing phase are separate. */
bool fpl_hybrid_zoom_isp_geometry(uint16_t input_width, uint16_t input_height,
                                  uint16_t output_width, uint16_t output_height,
                                  uint16_t ratio, struct fpl_hybrid_zoom_isp_geometry *out);

struct fpl_hybrid_zoom_refresh {
    uint32_t requested_at_us;
    uint16_t submission_at_request;
    bool requested;
};

/* Rate-limit native picture requests and coalesce lens samples while waiting
 * for a fresh picture to reach the display dispatcher. */
bool fpl_hybrid_zoom_refresh_due(struct fpl_hybrid_zoom_refresh *refresh, uint32_t now_us,
                                 uint16_t target_ratio, uint16_t submitted_ratio,
                                 uint16_t submission);

#endif
