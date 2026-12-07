#ifndef UHDR_JPEG_ENC_H
#define UHDR_JPEG_ENC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Encode a single-channel 8-bit grayscale image into a baseline JPEG.
 * Returns 0 on success (writing exact byte length to *out_bytes), -1 on error/overflow. */
int uhdr_jpeg_encode_gray8(const uint8_t *gray, uint32_t width, uint32_t height,
                           uint32_t stride, int quality,
                           uint8_t *out_buf, size_t out_cap, size_t *out_bytes);

#ifdef __cplusplus
}
#endif

#endif
