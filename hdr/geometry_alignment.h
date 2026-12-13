#ifndef FPL_HDR_GEOMETRY_ALIGNMENT_H
#define FPL_HDR_GEOMETRY_ALIGNMENT_H

#include <stdint.h>
#include "capture_geometry.h"

enum fpl_hdr_alignment_status {
    FPL_HDR_ALIGNMENT_NO_TABLES,
    FPL_HDR_ALIGNMENT_APPLIED,
    FPL_HDR_ALIGNMENT_IDENTITY,
    FPL_HDR_ALIGNMENT_UNSUPPORTED,
};

/* Rejection detail is observational. Forward control is decoded using the
 * native fields; inverse format, coefficient, geometry and buffer checks remain. */
enum fpl_hdr_alignment_reject {
    FPL_ALIGN_REJECT_NONE, FPL_ALIGN_REJECT_GEOMETRY, FPL_ALIGN_REJECT_JPEG_CROP,
    FPL_ALIGN_REJECT_INPUT_NULL, FPL_ALIGN_REJECT_OUTPUT_NULL, FPL_ALIGN_REJECT_ALIAS,
    FPL_ALIGN_REJECT_FORWARD_NULL, FPL_ALIGN_REJECT_INVERSE_NULL, FPL_ALIGN_REJECT_GRID,
    FPL_ALIGN_REJECT_SOURCE_EMPTY, FPL_ALIGN_REJECT_RAW_SIZE, FPL_ALIGN_REJECT_INVERSE_CONTROL,
    FPL_ALIGN_REJECT_FORWARD_CONTROL, FPL_ALIGN_REJECT_INVERSE_NODE,
};
struct fpl_hdr_alignment_detail {
    uint32_t reason, node, code;
};

/* Resample a centered JPEG-sized RAW grid to a separate equally sized buffer. */
enum fpl_hdr_alignment_status fpl_hdr_align_luminance(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    uint32_t raw_width, uint32_t raw_height, uint32_t jpeg_width, uint32_t jpeg_height,
    const uint32_t forward[11], const uint32_t inverse[13]);

/* Source grid already samples the native Bayer window exactly once. Lens
 * radii are measured in RAW coordinates, including at reduced JPEG sizes. */
enum fpl_hdr_alignment_status fpl_hdr_align_luminance_window(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    const struct fpl_hdr_capture_geometry *geometry,
    const uint32_t forward[11], const uint32_t inverse[13]);

enum fpl_hdr_alignment_status fpl_hdr_align_luminance_window_checked(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    const struct fpl_hdr_capture_geometry *geometry,
    const uint32_t forward[11], const uint32_t inverse[13],
    struct fpl_hdr_alignment_detail *detail);

#endif
