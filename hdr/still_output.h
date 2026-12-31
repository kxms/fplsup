#ifndef FPL_HDR_STILL_OUTPUT_H
#define FPL_HDR_STILL_OUTPUT_H

#include <stdbool.h>
#include <stdint.h>
#include "strength.h"
#include "output_window.h"

/* Padded sensor/readout profiles. Do not derive RAW dimensions from a crop. */
static inline bool fpl_hdr_sensor_size(uint32_t w, uint32_t h)
{
    return (w == 9536u && h == 6344u) || (w == 6256u && h == 4160u) ||
           (w == 4784u && h == 3184u) || (w == 3856u && h == 2568u) ||
           (w == 1936u && h == 1296u);
}

/* Internal adapter for encoder callbacks with split arguments. */
static inline bool fpl_hdr_plan_output(struct fpl_hdr_output *out, uint32_t yw, uint32_t yh,
                                       uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const struct fpl_hdr_window window = {yw, yh, x, y, w, h};
    return fpl_hdr_plan_window(&window, out);
}

/* Both buffers hold grid_w * grid_h pixels. Only the first map_w * map_h
 * pixels are consumed afterwards. No third buffer, no device calls. */
bool fpl_hdr_crop_grids(const struct fpl_hdr_output *out, uint16_t *linear,
                        uint8_t *yuyv, uint32_t capacity_pixels);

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
