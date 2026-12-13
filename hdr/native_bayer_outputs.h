#ifndef FPL_HDR_NATIVE_BAYER_OUTPUTS_H
#define FPL_HDR_NATIVE_BAYER_OUTPUTS_H

#include <stdbool.h>
#include <stdint.h>

/* Original StillSigProcess builds primary at +0xc in either layout.
 * C0433F48 produces count=1, C0433FE0 count=2. C0427C30..4C only
 * constructs secondary +0x8 for count>1, also changing +0x66 from 3 to 0.
 * A missing secondary therefore requires the independently bound single
 * output constructor; it is never admitted just because primary != 0.
 */
struct fpl_photo_bayer_output_layout {
    uint32_t ticket, frame, raw, task, origin, count, width, height;
};

static inline bool fpl_photo_bayer_output_bind(
    struct fpl_photo_bayer_output_layout *out,
    uint32_t ticket, uint32_t frame, uint32_t raw, uint32_t task,
    uint32_t origin, uint32_t source, uint32_t vtable, uint32_t count,
    uint32_t width, uint32_t height)
{
    if (!out) return false;
    const bool known = origin == UINT32_C(0xc0433900) || origin == UINT32_C(0xc04339cc);
    *out = (struct fpl_photo_bayer_output_layout){
        known ? ticket : 0u, frame, raw, task, origin, 0u, width, height};
    if (!known || !ticket || !frame || frame > UINT32_MAX - 16u || !raw || !task ||
        source != frame + 16u || vtable != UINT32_C(0xc0bf365c) ||
        !((width == 9520u && height == 6328u) || (width == 6240u && height == 4144u)) ||
        (origin == UINT32_C(0xc0433900) ? count != 1u : count != 2u))
        return false;
    out->count = count;
    return true;
}

static inline bool fpl_photo_bayer_outputs_match(
    const struct fpl_photo_bayer_output_layout *layout,
    uint32_t ticket, uint32_t frame, uint32_t raw, uint32_t task,
    uint32_t secondary, uint32_t primary, uint32_t output_flags,
    uint32_t width, uint32_t height, uint32_t secondary_size, uint32_t secondary_stride)
{
    if (!primary) return false;
    /* Preserve the old two-buffer admission for other native callers. No
     * unrecognized caller may enter the newly supported single-output path. */
    if (!layout || !layout->ticket) return secondary != 0u;
    if (layout->ticket != ticket || layout->frame != frame || layout->raw != raw ||
        layout->task != task || layout->width != width || layout->height != height)
        return false;
    if (layout->count == 1u)
        return secondary == 0u && output_flags == 3u &&
               secondary_size == 0u && secondary_stride == 0u;
    return layout->count == 2u && secondary != 0u && output_flags == 0u;
}

#endif
