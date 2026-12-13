#ifndef FPL_HDR_CAPTURE_GEOMETRY_H
#define FPL_HDR_CAPTURE_GEOMETRY_H

#include <stdbool.h>
#include <stdint.h>

/* All dimensions/rectangles are from one exposure. Source coordinates refer
 * to the uncropped RAW buffer; encoder coordinates to the produced YUV image.
 * Do not feed the optical lens ratio into this API: it consumes the crop
 * already selected by the native Bayer job. */
struct fpl_hdr_capture_geometry {
    uint32_t raw_width, raw_height;
    uint32_t source_x, source_y, source_width, source_height;
    uint32_t yuv_width, yuv_height;
    uint32_t jpeg_x, jpeg_y, jpeg_width, jpeg_height;
    uint32_t crop_percent;
};

bool fpl_hdr_capture_geometry_valid(const struct fpl_hdr_capture_geometry *geometry);

/* Publish a source window only after the native Bayer configuration has
 * resolved border trims and its input-to-output scale. Raw dimensions alone
 * cannot distinguish sensor crop, binning and output resampling. */
bool fpl_hdr_capture_geometry_bind(struct fpl_hdr_capture_geometry *geometry,
                                  uint32_t raw_width, uint32_t raw_height,
                                  uint32_t source_x, uint32_t source_y,
                                  uint32_t source_width, uint32_t source_height,
                                  uint32_t yuv_width, uint32_t yuv_height,
                                  uint32_t crop_percent);

bool fpl_hdr_capture_geometry_encoder(struct fpl_hdr_capture_geometry *geometry,
                                     uint32_t yuv_width, uint32_t yuv_height,
                                     uint32_t jpeg_x, uint32_t jpeg_y,
                                     uint32_t jpeg_width, uint32_t jpeg_height);

/* fp L 3.02 private Bayer request after the original 0xc01a7690 helper has
 * resolved margins and its percentage crop. This is consumed data, rather
 * than a guessed source rectangle based on the output dimensions. */
bool fpl_hdr_capture_geometry_native(struct fpl_hdr_capture_geometry *geometry,
                                     const uint8_t *request, uint32_t bytes);

/* The special still engine resolves the window in its own state, not in
 * request+a8. Snapshot after its original calculator returns for strip 0.
 * state[0..4] are full width/height, crop width/height, crop x; state[5] is y.
 * The engine copy must still match this exact request. No ratio-based crop
 * approximation and no second crop are performed here. */
bool fpl_hdr_capture_geometry_special(struct fpl_hdr_capture_geometry *geometry,
                                      const uint8_t *request, uint32_t request_bytes,
                                      const uint8_t *engine, uint32_t engine_bytes,
                                      const uint32_t state[6], uint32_t strip);

/* Map an encoder pixel center into the corrected source domain before the
 * inverse lens transform. Returned coordinates are Q16 RAW pixel centers.
 * This pure helper makes the one-crop rule testable without executing ARM. */
#ifndef __arm__
bool fpl_hdr_capture_geometry_pixel_q16(const struct fpl_hdr_capture_geometry *geometry,
                                       uint32_t x, uint32_t y,
                                       uint32_t *raw_x_q16, uint32_t *raw_y_q16);
#endif

#endif
