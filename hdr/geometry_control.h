#ifndef FPL_HDR_GEOMETRY_CONTROL_H
#define FPL_HDR_GEOMETRY_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

/* fp L 3.02 c014c384..c014c394 packs config+0xc[11:0] into
 * control[11:0], and config+0x14[17:5] into control[28:16].
 * c015d848..c015d856 and c0171ebc..c0171ec8 set the latter to
 * the processing span minus one. It is not a radial-table format tag.
 * All other bits are absent from the native pack operation.
 *
 * Only the observed 0x800 step is supported here. The CPU resampler
 * consumes the separately validated inverse Q15 table, not this forward
 * processing span. Inverse format and same-exposure admission stay strict.
 */
struct fpl_hdr_forward_control {
    uint32_t step_code;
    uint32_t processing_span;
};

static inline bool fpl_hdr_decode_forward_control(
    uint32_t control, struct fpl_hdr_forward_control *out)
{
    const uint32_t step = control & UINT32_C(0x00000fff);
    const uint32_t end = (control >> 16) & UINT32_C(0x1fff);
    if ((control & UINT32_C(0xe000f000)) || step != UINT32_C(0x800) || !end)
        return false;
    if (out)
        *out = (struct fpl_hdr_forward_control){step, end + 1u};
    return true;
}

#endif
