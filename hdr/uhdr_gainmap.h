#ifndef UHDR_GAINMAP_H
#define UHDR_GAINMAP_H

#include <stddef.h>
#include <stdint.h>
#include "strength.h"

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

/* Set SDR image from a hardware-resized YUV422 buffer (e.g. 640x480 with active crop 640x424).
 * Samples the active [crop_x..crop_x+crop_w) x [crop_y..crop_y+crop_h) region directly onto
 * the ctx->gm_w x ctx->gm_h gain-map grid. */
void uhdr_gm_set_sdr_yuv422_cropped_scaled(uhdr_gm_ctx_t *ctx, const uint8_t *yuv,
                                           uint32_t stride_bytes,
                                           uint32_t crop_x, uint32_t crop_y,
                                           uint32_t crop_w, uint32_t crop_h,
                                           int uyvy);

/* Set SDR image from semi-planar Y + interleaved UV (4:2:0 if vsub==2, 4:2:2 if vsub==1). */
void uhdr_gm_set_sdr_nv(uhdr_gm_ctx_t *ctx, const uint8_t *y_plane, uint32_t y_stride,
                        const uint8_t *uv_plane, uint32_t uv_stride,
                        uint32_t width, uint32_t height, uint32_t vsub);

/* Compute smooth log-gain map, anchor midtones, filter, and quantize to ctx->gm_u8. */
void uhdr_gm_finalize(uhdr_gm_ctx_t *ctx, uhdr_metadata_t *out_meta);

/* Integer helper for soft-float callers to read gain_map_max in milli-EV. */
uint32_t uhdr_gm_meta_max_milli_ev(const uhdr_metadata_t *meta);

/* Extract linear 14-bit-normalized Bayer 2x2 RGGB quad averages into uint16_t[gm_w * gm_h]
 * (scaled 0..16383 above black_level). Uses fast 32-bit BE word unpack for raw_fmt==1. */
void uhdr_hires_read_bayer_u16(uint16_t *hdr_u16, uint32_t gm_w, uint32_t gm_h,
                               const uint8_t *raw, uint32_t raw_w, uint32_t raw_h,
                               uint32_t out_w, uint32_t out_h, uint32_t ox, uint32_t oy,
                               uint32_t raw_fmt, uint32_t black_level);

/* Compute BF-APL-capped high-res gain map from hdr_u16 + hardware-resized YUYV422 sdr_yuv,
 * overwriting yuv_inout in-place with neutral-chroma YUYV422 [gm_u8, 128, gm_u8, 128] ready
 * for hardware JPEG encoding. Also reuses hdr_u16 (2*gm_w*gm_h bytes) as temporary scratch. */
void uhdr_hires_build_yuyv_inplace(uint16_t *hdr_u16, uint8_t *yuv_inout,
                                   uint32_t gm_w, uint32_t gm_h,
                                   uint32_t white_minus_black,
                                   uhdr_metadata_t *out_meta);
void uhdr_hires_build_yuyv_with_strength(uint16_t *hdr_u16, uint8_t *yuv_inout,
                                        uint32_t gm_w, uint32_t gm_h,
                                        uint32_t white_minus_black, enum fpl_hdr_strength strength,
                                        uhdr_metadata_t *out_meta);

#ifdef __cplusplus
}
#endif

#endif
