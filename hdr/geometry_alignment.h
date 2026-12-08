#ifndef FPL_HDR_GEOMETRY_ALIGNMENT_H
#define FPL_HDR_GEOMETRY_ALIGNMENT_H

#include <stdint.h>

enum fpl_hdr_alignment_status {
    FPL_HDR_ALIGNMENT_NO_TABLES,
    FPL_HDR_ALIGNMENT_APPLIED,
    FPL_HDR_ALIGNMENT_IDENTITY,
    FPL_HDR_ALIGNMENT_UNSUPPORTED,
};

/* Resample a centered JPEG-sized RAW grid to a separate equally sized buffer. */
enum fpl_hdr_alignment_status fpl_hdr_align_luminance(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    uint32_t raw_width, uint32_t raw_height, uint32_t jpeg_width, uint32_t jpeg_height,
    const uint32_t forward[11], const uint32_t inverse[13]);

#endif
