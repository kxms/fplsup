#ifndef UHDR_GAINMAP_H
#define UHDR_GAINMAP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float gain_map_min;
    float gain_map_max;
    float gamma;
    float offset_sdr;
    float offset_hdr;
    float hdr_capacity_min;
    float hdr_capacity_max;
} uhdr_metadata_t;

typedef struct {
    uint32_t full_w;
    uint32_t full_h;
    uint32_t scale;
    uint32_t gm_w;
    uint32_t gm_h;
    float *hdr_lin;   /* gm_w * gm_h floats */
    float *sdr_lin;   /* gm_w * gm_h floats */
    uint8_t *gm_u8;   /* gm_w * gm_h bytes  */
} uhdr_gm_ctx_t;

/* Returns required workspace bytes (aligned for float* + uint8_t*). */
size_t uhdr_gm_workspace_bytes(uint32_t full_w, uint32_t full_h, uint32_t scale);

/* Initializes ctx using caller-provided workspace. Returns 0 on success, -1 on error. */
int uhdr_gm_begin(uhdr_gm_ctx_t *ctx, uint32_t full_w, uint32_t full_h, uint32_t scale,
                  void *workspace, size_t workspace_bytes);

/* Accumulate a 16-bit RGB HDR stripe (values 0..white_level). */
void uhdr_gm_add_hdr_stripe_u16_rgb(uhdr_gm_ctx_t *ctx, uint32_t dst_x0, uint32_t dst_y0,
                                    uint32_t w, uint32_t h, const uint16_t *rgb,
                                    uint32_t stride_pixels, uint32_t black_level,
                                    uint32_t white_level);

/* Accumulate a 16-bit single-channel (luma or raw) HDR stripe. */
void uhdr_gm_add_hdr_stripe_u16_luma(uhdr_gm_ctx_t *ctx, uint32_t dst_x0, uint32_t dst_y0,
                                     uint32_t w, uint32_t h, const uint16_t *y16,
                                     uint32_t stride_pixels, uint32_t black_level,
                                     uint32_t white_level);

/* Accumulate a packed 14-bit (4 pixels in 7 bytes, LE) single-channel HDR stripe. */
void uhdr_gm_add_hdr_stripe_packed14_luma(uhdr_gm_ctx_t *ctx, uint32_t dst_x0, uint32_t dst_y0,
                                          uint32_t w, uint32_t h, const uint8_t *data,
                                          uint32_t stride_bytes, uint32_t black_level,
                                          uint32_t white_level);

/* Set HDR linear map directly from full-frame Bayer RAW (raw_fmt: 1=14-bit BE packed,
 * 0=12-bit BE packed, 2=16-bit LE). (ox, oy) aligns raw to full_w x full_h (ox multiple of 4). */
void uhdr_gm_set_hdr_bayer_be(uhdr_gm_ctx_t *ctx, const uint8_t *raw,
                              uint32_t raw_w, uint32_t raw_h,
                              uint32_t ox, uint32_t oy,
                              uint32_t raw_fmt,
                              uint32_t black_level, uint32_t white_level);

/* Set SDR image from 8-bit interleaved RGB (3 bytes per pixel). */
void uhdr_gm_set_sdr_rgb8(uhdr_gm_ctx_t *ctx, const uint8_t *rgb, uint32_t width,
                          uint32_t height, uint32_t stride_bytes);

/* Set SDR image from interleaved YUV422 (YUYV if uyvy==0, UYVY if uyvy!=0). */
void uhdr_gm_set_sdr_yuv422(uhdr_gm_ctx_t *ctx, const uint8_t *yuv, uint32_t width,
                            uint32_t height, uint32_t stride_bytes, int uyvy);

/* Set SDR image from semi-planar Y + interleaved UV (4:2:0 if vsub==2, 4:2:2 if vsub==1). */
void uhdr_gm_set_sdr_nv(uhdr_gm_ctx_t *ctx, const uint8_t *y_plane, uint32_t y_stride,
                        const uint8_t *uv_plane, uint32_t uv_stride,
                        uint32_t width, uint32_t height, uint32_t vsub);

/* Compute smooth log-gain map, anchor midtones, filter, and quantize to ctx->gm_u8. */
void uhdr_gm_finalize(uhdr_gm_ctx_t *ctx, uhdr_metadata_t *out_meta);

/* Integer helper for soft-float callers to read gain_map_max in milli-EV. */
uint32_t uhdr_gm_meta_max_milli_ev(const uhdr_metadata_t *meta);

#ifdef __cplusplus
}
#endif

#endif
