#include "hybrid_zoom.h"
#include "../usb/resident/fpl-device-hdr/fixed_math.h"

bool fpl_hybrid_zoom_configured_ratio(uint32_t focal, uint32_t wide, uint32_t tele,
                                     uint32_t settings, uint16_t *ratio)
{
    if (!ratio || !fpl_zoom_settings_valid(settings))
        return false;
    *ratio = FPL_HYBRID_ZOOM_ONE;
    if (!(settings & FPL_ZOOM_ENABLED) || !wide || wide >= tele || tele > UINT16_MAX ||
        focal < wide || focal > tele)
        return true;
    const uint32_t range = tele - wide;
    const uint32_t position = focal - wide;
    uint32_t progress;
    if (settings & FPL_ZOOM_KEEP_WIDE) {
        if (2u * position <= range)
            return true;
        /* Q12 smoothstep on the second half: zero slope at crop entry and
         * tele, no time-based interpolation and no additional refreshes. */
        const uint32_t t = fpl_udiv32((2u * position - range) * FPL_HYBRID_ZOOM_ONE + range / 2u, range);
        const uint64_t curve = (uint64_t)t * t * (3u * FPL_HYBRID_ZOOM_ONE - 2u * t);
        progress = (uint32_t)((curve + (UINT64_C(1) << 23)) >> 24);
    } else {
        progress = fpl_udiv32(position * FPL_HYBRID_ZOOM_ONE + range / 2u, range);
    }
    const uint32_t extra = settings & FPL_ZOOM_LIMIT_3X ? 2u : 1u;
    *ratio = (uint16_t)(FPL_HYBRID_ZOOM_ONE + extra * progress);
    return true;
}

bool fpl_hybrid_zoom_ratio(uint16_t focal, uint16_t wide, uint16_t tele,
                           uint16_t limit, uint16_t *ratio)
{
    if (!ratio || !wide || wide >= tele || focal < wide || focal > tele ||
        limit < FPL_HYBRID_ZOOM_ONE || limit > FPL_HYBRID_ZOOM_MAX)
        return false;

    const uint32_t range = tele - wide;
    const uint32_t increase = (uint32_t)(limit - FPL_HYBRID_ZOOM_ONE) * (focal - wide);
    const uint32_t q = fpl_udiv32(increase + range / 2u, range);
    *ratio = (uint16_t)(FPL_HYBRID_ZOOM_ONE + q);
    return true;
}

static uint16_t inset(uint16_t size, uint16_t ratio, uint16_t align)
{
    const uint32_t removed = (uint32_t)size * (ratio - FPL_HYBRID_ZOOM_ONE);
    const uint32_t trim = fpl_udiv32(removed, 2u * ratio);
    return (uint16_t)(trim & ~(uint32_t)(align - 1u));
}

bool fpl_hybrid_zoom_window(uint16_t width, uint16_t height, uint16_t ratio,
                            uint16_t x_align, uint16_t y_align,
                            struct fpl_hybrid_zoom_window *out)
{
    if (!out || !x_align || !y_align || !width || !height ||
        (x_align & (x_align - 1u)) || (y_align & (y_align - 1u)) ||
        (width & (x_align - 1u)) || (height & (y_align - 1u)) ||
        ratio < FPL_HYBRID_ZOOM_ONE || ratio > FPL_HYBRID_ZOOM_MAX)
        return false;

    const uint16_t x = inset(width, ratio, x_align);
    const uint16_t y = inset(height, ratio, y_align);
    *out = (struct fpl_hybrid_zoom_window){x, y, width - 2u * x, height - 2u * y};
    return true;
}

static uint16_t rounded_isp_extent(uint16_t extent, uint16_t ratio)
{
    const uint32_t numerator = (uint32_t)extent * FPL_HYBRID_ZOOM_ONE + ratio / 2u;
    return (uint16_t)fpl_udiv32(numerator, ratio);
}

bool fpl_hybrid_zoom_isp_geometry(uint16_t input_width, uint16_t input_height,
                                  uint16_t output_width, uint16_t output_height,
                                  uint16_t ratio, struct fpl_hybrid_zoom_isp_geometry *out)
{
    enum { Q13 = 8192u, STEP_LIMIT = 1u << 19 };
    if (!out || input_width < 2u || (input_width & 1u) || input_height < 2u ||
        output_width < 2u || output_height < 2u ||
        ratio < FPL_HYBRID_ZOOM_ONE || ratio > FPL_HYBRID_ZOOM_MAX)
        return false;

    const uint16_t width = rounded_isp_extent(input_width, ratio) & ~1u;
    const uint16_t height = rounded_isp_extent(input_height, ratio);
    if (width < 2u || height < 2u)
        return false;

    const uint32_t span_x = (width - 1u) * Q13, span_y = (height - 1u) * Q13;
    const uint32_t output_span_x = output_width - 1u, output_span_y = output_height - 1u;
    const uint32_t horizontal = fpl_udiv32(span_x, output_span_x);
    const uint32_t vertical = fpl_udiv32(span_y, output_span_y);
    if (!horizontal || !vertical || horizontal >= STEP_LIMIT || vertical >= STEP_LIMIT)
        return false;

    *out = (struct fpl_hybrid_zoom_isp_geometry){
        .input = {(input_width - width) / 4u * 2u, (input_height - height) / 2u, width, height},
        .horizontal_step = horizontal,
        .vertical_step = vertical,
        .horizontal_center_phase = (span_x - horizontal * output_span_x) / 2u,
        .vertical_center_phase = (span_y - vertical * output_span_y) / 2u,
    };
    return true;
}

bool fpl_hybrid_zoom_refresh_due(struct fpl_hybrid_zoom_refresh *refresh, uint32_t now_us,
                                 uint16_t target_ratio, uint16_t submitted_ratio,
                                 uint16_t submission)
{
    if (!target_ratio || target_ratio == submitted_ratio)
        return false;
    /* A fresh picture can already carry a newer ratio than the request. */
    const uint32_t interval_us = refresh->submission_at_request != submission ? 33000u : 120000u;
    if (refresh->requested && now_us - refresh->requested_at_us < interval_us)
        return false;
    refresh->requested_at_us = now_us;
    refresh->submission_at_request = submission;
    refresh->requested = true;
    return true;
}
