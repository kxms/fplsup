#include "../zoom/hybrid_zoom.h"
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
