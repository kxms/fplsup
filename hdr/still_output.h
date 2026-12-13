#ifndef FPL_HDR_STILL_OUTPUT_H
#define FPL_HDR_STILL_OUTPUT_H

#include <stdbool.h>
#include <stdint.h>
#include "strength.h"

static inline bool fpl_hdr_still_size(uint32_t w, uint32_t h)
{
    return (w == 9520u && h == 6328u) || (w == 6240u && h == 4144u) ||
           (w == 4768u && h == 3168u) || (w == 3840u && h == 2552u) ||
           (w == 1920u && h == 1280u);
}

static inline void fpl_hdr_still_map_size(uint32_t w, uint32_t h, uint32_t *map_w, uint32_t *map_h)
{
    /* Preserve PR #2's quarter/half-size rule. */
    const uint32_t shift = w >= 4800u ? 2u : 1u;
    *map_w = ((w >> shift) + 8u) & ~15u;
    *map_h = ((h >> shift) + 4u) & ~7u;
}

/* fp L 3.02 JPEG budget divisors in the native quality selector. */
static inline unsigned fpl_hdr_jpeg_divisor(enum fpl_hdr_jpeg_quality quality)
{
    switch (quality) {
    case FPL_HDR_JPEG_FINE: return 26u;
    case FPL_HDR_JPEG_NORMAL: return 50u;
    case FPL_HDR_JPEG_BASIC: return 60u;
    default: return 0u;
    }
}

#endif
