#include "uhdr_gainmap.h"
#include "uhdr_math.h"

static inline float uhdr_clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Fast 2^x for x in [-16, +16], zero libm dependency. */
static inline float uhdr_fast_exp2f(float x)
{
    x = uhdr_clampf(x, -16.0f, 16.0f);
    int32_t i = (int32_t)x;
    if ((float)i > x)
        i -= 1;
    float f = x - (float)i; /* [0, 1) */
    /* 2^f minimax degree-4 polynomial on [0, 1) */
    float p = 0.0135557f;
    p = 0.0520323f + f * p;
    p = 0.2413797f + f * p;
    p = 0.6930321f + f * p;
    p = 1.0000000f + f * p;
    union { float f; uint32_t u; } scale;
    scale.u = (uint32_t)(i + 127) << 23;
    return p * scale.f;
}

static inline float sdr_rgb_to_hluma_lut(const float *eotf, uint8_t r, uint8_t g, uint8_t b)
{
    float rl = eotf[r];
    float gl = eotf[g];
    float bl = eotf[b];
    float y = 0.2126f * rl + 0.7152f * gl + 0.0722f * bl;
    float mx = rl > gl ? rl : gl;
    if (bl > mx) mx = bl;
    return 0.85f * y + 0.15f * mx;
}

static inline float sdr_rgb_to_hluma(uint8_t r, uint8_t g, uint8_t b)
{
    return sdr_rgb_to_hluma_lut(UHDR_SRGB_EOTF_LUT, r, g, b);
}

static inline uint8_t clamp_u8_i(int32_t v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static inline float ycbcr_bt601_to_hluma_lut(const float *eotf, int32_t y, int32_t cb, int32_t cr)
{
    int32_t c = y;
    int32_t d = cb - 128;
    int32_t e = cr - 128;
    int32_t r = c + ((359 * e + 128) >> 8);
    int32_t g = c - ((88 * d + 183 * e + 128) >> 8);
    int32_t b = c + ((454 * d + 128) >> 8);
    return sdr_rgb_to_hluma_lut(eotf, clamp_u8_i(r), clamp_u8_i(g), clamp_u8_i(b));
}

__attribute__((unused))
static inline float ycbcr_bt601_to_hluma(int32_t y, int32_t cb, int32_t cr)
{
    return ycbcr_bt601_to_hluma_lut(UHDR_SRGB_EOTF_LUT, y, cb, cr);
}

size_t uhdr_gm_workspace_bytes(uint32_t full_w, uint32_t full_h, uint32_t scale)
{
    if (!full_w || !full_h || !scale)
        return 0;
    uint32_t gm_w = (full_w + scale - 1u) / scale;
    uint32_t gm_h = (full_h + scale - 1u) / scale;
    size_t n = (size_t)gm_w * (size_t)gm_h;
    return 64u + n * (2u * sizeof(float) + sizeof(uint8_t));
}

int uhdr_gm_begin(uhdr_gm_ctx_t *ctx, uint32_t full_w, uint32_t full_h, uint32_t scale,
                  void *workspace, size_t workspace_bytes)
{
    if (!ctx || !workspace || !full_w || !full_h ||
        (scale != 2u && scale != 4u && scale != 8u && scale != 16u))
        return -1;
    size_t needed = uhdr_gm_workspace_bytes(full_w, full_h, scale);
    if (workspace_bytes < needed)
        return -1;

    uint32_t gm_w = (full_w + scale - 1u) / scale;
    uint32_t gm_h = (full_h + scale - 1u) / scale;
    size_t n = (size_t)gm_w * (size_t)gm_h;

    uintptr_t p = ((uintptr_t)workspace + 63u) & ~(uintptr_t)63u;
    ctx->full_w = full_w;
    ctx->full_h = full_h;
    ctx->scale = scale;
    ctx->gm_w = gm_w;
    ctx->gm_h = gm_h;
    ctx->hdr_lin = (float *)p;
    ctx->sdr_lin = (float *)(p + n * sizeof(float));
    ctx->gm_u8 = (uint8_t *)(p + 2u * n * sizeof(float));

    uhdr_memset(ctx->hdr_lin, 0, n * sizeof(float));
    uhdr_memset(ctx->sdr_lin, 0, n * sizeof(float));
    return 0;
}

void uhdr_gm_add_hdr_stripe_u16_rgb(uhdr_gm_ctx_t *ctx, uint32_t dst_x0, uint32_t dst_y0,
                                    uint32_t w, uint32_t h, const uint16_t *rgb,
                                    uint32_t stride_pixels, uint32_t black_level,
                                    uint32_t white_level)
{
    if (!ctx || !rgb || white_level <= black_level)
        return;
    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const float inv_range = 1.0f / (float)(white_level - black_level);
    const int32_t blk = (int32_t)black_level;

    if (dst_x0 >= ctx->full_w || dst_y0 >= ctx->full_h)
        return;
    if (dst_x0 + w > ctx->full_w) w = ctx->full_w - dst_x0;
    if (dst_y0 + h > ctx->full_h) h = ctx->full_h - dst_y0;

    for (uint32_t sy = 0; sy < h; ++sy) {
        uint32_t by = (dst_y0 + sy) / s;
        float *dst_row = ctx->hdr_lin + (size_t)by * gm_w;
        const uint16_t *src_row = rgb + (size_t)sy * stride_pixels * 3u;

        /* Fast aligned block path when dst_x0 is block-aligned and s == 8 */
        uint32_t sx = 0;
        if (s == 8u && (dst_x0 & 7u) == 0u) {
            uint32_t full_blocks = w >> 3;
            uint32_t bx0 = dst_x0 >> 3;
            for (uint32_t b = 0; b < full_blocks; ++b) {
                const uint16_t *p = src_row + b * 24u;
                uint32_t sum_r = 0, sum_g = 0, sum_b = 0;
                uint32_t sum_mx = 0;
                for (uint32_t k = 0; k < 8u; ++k) {
                    int32_t r = (int32_t)p[k * 3u + 0u] - blk; if (r < 0) r = 0;
                    int32_t g = (int32_t)p[k * 3u + 1u] - blk; if (g < 0) g = 0;
                    int32_t bl = (int32_t)p[k * 3u + 2u] - blk; if (bl < 0) bl = 0;
                    sum_r += (uint32_t)r;
                    sum_g += (uint32_t)g;
                    sum_b += (uint32_t)bl;
                    int32_t mx = r > g ? r : g;
                    if (bl > mx) mx = bl;
                    sum_mx += (uint32_t)mx;
                }
                float y = (0.2126f * (float)sum_r + 0.7152f * (float)sum_g +
                           0.0722f * (float)sum_b) * inv_range;
                float mxf = (float)sum_mx * inv_range;
                dst_row[bx0 + b] += 0.85f * y + 0.15f * mxf;
            }
            sx = full_blocks << 3;
        }
        for (; sx < w; ++sx) {
            int32_t r = (int32_t)src_row[sx * 3u + 0u] - blk; if (r < 0) r = 0;
            int32_t g = (int32_t)src_row[sx * 3u + 1u] - blk; if (g < 0) g = 0;
            int32_t bl = (int32_t)src_row[sx * 3u + 2u] - blk; if (bl < 0) bl = 0;
            int32_t mx = r > g ? r : g;
            if (bl > mx) mx = bl;
            float y = (0.2126f * (float)r + 0.7152f * (float)g + 0.0722f * (float)bl) * inv_range;
            float mxf = (float)mx * inv_range;
            dst_row[(dst_x0 + sx) / s] += 0.85f * y + 0.15f * mxf;
        }
    }
}

void uhdr_gm_add_hdr_stripe_u16_luma(uhdr_gm_ctx_t *ctx, uint32_t dst_x0, uint32_t dst_y0,
                                     uint32_t w, uint32_t h, const uint16_t *y16,
                                     uint32_t stride_pixels, uint32_t black_level,
                                     uint32_t white_level)
{
    if (!ctx || !y16 || white_level <= black_level)
        return;
    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const float inv_range = 1.0f / (float)(white_level - black_level);
    const int32_t blk = (int32_t)black_level;

    if (dst_x0 >= ctx->full_w || dst_y0 >= ctx->full_h)
        return;
    if (dst_x0 + w > ctx->full_w) w = ctx->full_w - dst_x0;
    if (dst_y0 + h > ctx->full_h) h = ctx->full_h - dst_y0;

    for (uint32_t sy = 0; sy < h; ++sy) {
        uint32_t by = (dst_y0 + sy) / s;
        float *dst_row = ctx->hdr_lin + (size_t)by * gm_w;
        const uint16_t *src_row = y16 + (size_t)sy * stride_pixels;
        uint32_t sx = 0;
        if (s == 8u && (dst_x0 & 7u) == 0u) {
            uint32_t full_blocks = w >> 3;
            uint32_t bx0 = dst_x0 >> 3;
            for (uint32_t b = 0; b < full_blocks; ++b) {
                const uint16_t *p = src_row + b * 8u;
#ifdef __ARM_NEON
                uint16x8_t v = vld1q_u16(p);
                uint16x8_t vblk = vdupq_n_u16((uint16_t)black_level);
                uint16x8_t diff = vqsubq_u16(v, vblk);
                uint32x4_t p0 = vaddl_u16(vget_low_u16(diff), vget_high_u16(diff));
                uint64x2_t p1 = vpaddlq_u32(p0);
                uint32_t sum = (uint32_t)(vgetq_lane_u64(p1, 0) + vgetq_lane_u64(p1, 1));
#else
                uint32_t sum = 0;
                for (uint32_t k = 0; k < 8u; ++k) {
                    int32_t v = (int32_t)p[k] - blk;
                    if (v > 0) sum += (uint32_t)v;
                }
#endif
                dst_row[bx0 + b] += (float)sum * inv_range;
            }
            sx = full_blocks << 3;
        }
        for (; sx < w; ++sx) {
            int32_t v = (int32_t)src_row[sx] - blk;
            if (v > 0)
                dst_row[(dst_x0 + sx) / s] += (float)v * inv_range;
        }
    }
}

void uhdr_gm_add_hdr_stripe_packed14_luma(uhdr_gm_ctx_t *ctx, uint32_t dst_x0, uint32_t dst_y0,
                                          uint32_t w, uint32_t h, const uint8_t *data,
                                          uint32_t stride_bytes, uint32_t black_level,
                                          uint32_t white_level)
{
    if (!ctx || !data || white_level <= black_level)
        return;
    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const float inv_range = 1.0f / (float)(white_level - black_level);
    const int32_t blk = (int32_t)black_level;

    if (dst_x0 >= ctx->full_w || dst_y0 >= ctx->full_h)
        return;
    if (dst_x0 + w > ctx->full_w) w = ctx->full_w - dst_x0;
    if (dst_y0 + h > ctx->full_h) h = ctx->full_h - dst_y0;

    for (uint32_t sy = 0; sy < h; ++sy) {
        uint32_t by = (dst_y0 + sy) / s;
        float *dst_row = ctx->hdr_lin + (size_t)by * gm_w;
        const uint8_t *row = data + (size_t)sy * stride_bytes;

        for (uint32_t sx = 0; sx < w; sx += 4u) {
            const uint8_t *g = row + (sx >> 2) * 7u;
            uint32_t p0 = (uint32_t)g[0] | (((uint32_t)g[1] & 0x3fu) << 8);
            uint32_t p1 = ((uint32_t)g[1] >> 6) | ((uint32_t)g[2] << 2) | (((uint32_t)g[3] & 0x0fu) << 10);
            uint32_t p2 = ((uint32_t)g[3] >> 4) | ((uint32_t)g[4] << 4) | (((uint32_t)g[5] & 0x03u) << 12);
            uint32_t p3 = ((uint32_t)g[5] >> 2) | ((uint32_t)g[6] << 6);
            uint32_t vals[4] = {p0, p1, p2, p3};
            uint32_t rem = w - sx;
            if (rem > 4u) rem = 4u;
            for (uint32_t k = 0; k < rem; ++k) {
                int32_t v = (int32_t)vals[k] - blk;
                if (v > 0)
                    dst_row[(dst_x0 + sx + k) / s] += (float)v * inv_range;
            }
        }
    }
}

static inline uint32_t bayer_be_px(const uint8_t *row, uint32_t col, uint32_t raw_fmt)
{
    if (raw_fmt == 1u) {
        const uint8_t *g = row + (col >> 2) * 7u;
        switch (col & 3u) {
        case 0u: return ((uint32_t)g[0] << 6) | ((uint32_t)g[1] >> 2);
        case 1u: return (((uint32_t)g[1] & 0x03u) << 12) | ((uint32_t)g[2] << 4) | ((uint32_t)g[3] >> 4);
        case 2u: return (((uint32_t)g[3] & 0x0fu) << 10) | ((uint32_t)g[4] << 2) | ((uint32_t)g[5] >> 6);
        default: return (((uint32_t)g[5] & 0x3fu) << 8) | (uint32_t)g[6];
        }
    }
    if (raw_fmt == 0u) {
        const uint8_t *g = row + (col >> 1) * 3u;
        if ((col & 1u) == 0u)
            return ((uint32_t)g[0] << 4) | ((uint32_t)g[1] >> 4);
        return (((uint32_t)g[1] & 0x0fu) << 8) | (uint32_t)g[2];
    }
    return (uint32_t)row[col * 2u] | ((uint32_t)row[col * 2u + 1u] << 8);
}

static inline uint32_t unpack_be14_8px_sub(const uint8_t *g, int32_t blk)
{
    int32_t v0 = (int32_t)(((uint32_t)g[0] << 6) | ((uint32_t)g[1] >> 2)) - blk;
    int32_t v1 = (int32_t)((((uint32_t)g[1] & 0x03u) << 12) | ((uint32_t)g[2] << 4) | ((uint32_t)g[3] >> 4)) - blk;
    int32_t v2 = (int32_t)((((uint32_t)g[3] & 0x0fu) << 10) | ((uint32_t)g[4] << 2) | ((uint32_t)g[5] >> 6)) - blk;
    int32_t v3 = (int32_t)((((uint32_t)g[5] & 0x3fu) << 8) | (uint32_t)g[6]) - blk;
    int32_t v4 = (int32_t)(((uint32_t)g[7] << 6) | ((uint32_t)g[8] >> 2)) - blk;
    int32_t v5 = (int32_t)((((uint32_t)g[8] & 0x03u) << 12) | ((uint32_t)g[9] << 4) | ((uint32_t)g[10] >> 4)) - blk;
    int32_t v6 = (int32_t)((((uint32_t)g[10] & 0x0fu) << 10) | ((uint32_t)g[11] << 2) | ((uint32_t)g[12] >> 6)) - blk;
    int32_t v7 = (int32_t)((((uint32_t)g[12] & 0x3fu) << 8) | (uint32_t)g[13]) - blk;
    uint32_t sum = 0u;
    if (v0 > 0) sum += (uint32_t)v0;
    if (v1 > 0) sum += (uint32_t)v1;
    if (v2 > 0) sum += (uint32_t)v2;
    if (v3 > 0) sum += (uint32_t)v3;
    if (v4 > 0) sum += (uint32_t)v4;
    if (v5 > 0) sum += (uint32_t)v5;
    if (v6 > 0) sum += (uint32_t)v6;
    if (v7 > 0) sum += (uint32_t)v7;
    return sum;
}

void uhdr_gm_set_hdr_bayer_be(uhdr_gm_ctx_t *ctx, const uint8_t *raw,
                              uint32_t raw_w, uint32_t raw_h,
                              uint32_t ox, uint32_t oy,
                              uint32_t raw_fmt,
                              uint32_t black_level, uint32_t white_level)
{
    if (!ctx || !raw || white_level <= black_level || raw_w < 8u || raw_h < 2u || raw_fmt > 2u)
        return;

    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const uint32_t gm_h = ctx->gm_h;
    const uint32_t full_w = ctx->full_w;
    const uint32_t full_h = ctx->full_h;
    const float inv_range = 1.0f / (float)(white_level - black_level);
    const int32_t blk = (int32_t)black_level;

    uint32_t stride_bytes;
    if (raw_fmt == 1u)
        stride_bytes = (raw_w * 7u) >> 2;
    else if (raw_fmt == 0u)
        stride_bytes = (raw_w * 3u) >> 1;
    else
        stride_bytes = raw_w << 1;

    const float fast_mul = ((float)(s * s) * (1.0f / 16.0f)) * inv_range;
    const uint32_t fast_dx = (s == 16u) ? 4u : 0u;
    const int fast_bayer_ok = ((s == 8u || s == 16u) && raw_fmt == 1u);

    for (uint32_t by = 0u; by < gm_h; ++by) {
        uint32_t y0 = by * s;
        if (y0 >= full_h) break;
        uint32_t bh = full_h - y0;
        if (bh > s) bh = s;

        uint32_t ry0 = (oy + y0 + (bh >= 4u ? (bh / 2u - 1u) : 0u)) & ~1u;
        if (ry0 + 1u >= raw_h)
            ry0 = (raw_h - 2u) & ~1u;
        const uint8_t *r0 = raw + (size_t)ry0 * stride_bytes;
        const uint8_t *r1 = r0 + stride_bytes;
        float *dst_row = ctx->hdr_lin + (size_t)by * gm_w;

        for (uint32_t bx = 0u; bx < gm_w; ++bx) {
            uint32_t fx0 = bx * s;
            if (fx0 >= full_w) break;
            uint32_t bw = full_w - fx0;
            if (bw > s) bw = s;
            uint32_t area = bw * bh;
            uint32_t x0 = ox + fx0;
            if (x0 >= raw_w)
                x0 = raw_w - 2u;

            if (fast_bayer_ok && bw == s && bh == s &&
                ((x0 + fast_dx) & 3u) == 0u && x0 + fast_dx + 8u <= raw_w) {
                size_t byte_off = (size_t)((x0 + fast_dx) >> 2) * 7u;
                uint32_t sum = unpack_be14_8px_sub(r0 + byte_off, blk) +
                               unpack_be14_8px_sub(r1 + byte_off, blk);
                dst_row[bx] = (float)sum * fast_mul;
            } else {
                uint32_t n_px = raw_w - x0;
                if (n_px > bw) n_px = bw;
                if (n_px < 2u && raw_w - x0 >= 2u) n_px = 2u;
                uint32_t sum = 0u;
                for (uint32_t dx = 0u; dx < n_px; ++dx) {
                    int32_t v0 = (int32_t)bayer_be_px(r0, x0 + dx, raw_fmt) - blk;
                    int32_t v1 = (int32_t)bayer_be_px(r1, x0 + dx, raw_fmt) - blk;
                    if (v0 > 0) sum += (uint32_t)v0;
                    if (v1 > 0) sum += (uint32_t)v1;
                }
                dst_row[bx] = (float)sum * ((float)area / (float)(2u * n_px)) * inv_range;
            }
        }
    }
}

void uhdr_gm_set_sdr_rgb8(uhdr_gm_ctx_t *ctx, const uint8_t *rgb, uint32_t width,
                          uint32_t height, uint32_t stride_bytes)
{
    if (!ctx || !rgb)
        return;
    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const uint32_t gm_h = ctx->gm_h;
    const uint32_t w = width < ctx->full_w ? width : ctx->full_w;
    const uint32_t h = height < ctx->full_h ? height : ctx->full_h;

    for (uint32_t by = 0; by < gm_h; ++by) {
        uint32_t y0 = by * s;
        if (y0 >= h) break;
        uint32_t bh = h - y0;
        if (bh > s) bh = s;

        for (uint32_t bx = 0; bx < gm_w; ++bx) {
            uint32_t x0 = bx * s;
            if (x0 >= w) break;
            uint32_t bw = w - x0;
            if (bw > s) bw = s;

            float sum = 0.0f;
            for (uint32_t dy = 0; dy < bh; ++dy) {
                const uint8_t *p = rgb + (size_t)(y0 + dy) * stride_bytes + (size_t)x0 * 3u;
                for (uint32_t dx = 0; dx < bw; ++dx)
                    sum += sdr_rgb_to_hluma(p[dx * 3u + 0u], p[dx * 3u + 1u], p[dx * 3u + 2u]);
            }
            ctx->sdr_lin[(size_t)by * gm_w + bx] = sum / (float)(bw * bh);
        }
    }
}

void uhdr_gm_set_sdr_yuv422(uhdr_gm_ctx_t *ctx, const uint8_t *yuv, uint32_t width,
                            uint32_t height, uint32_t stride_bytes, int uyvy)
{
    if (!ctx || !yuv)
        return;
    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const uint32_t gm_h = ctx->gm_h;
    const uint32_t w = width < ctx->full_w ? width : ctx->full_w;
    const uint32_t h = height < ctx->full_h ? height : ctx->full_h;

    const int y0_off = uyvy ? 1 : 0;
    const int u_off  = uyvy ? 0 : 1;
    const int y1_off = uyvy ? 3 : 2;
    const int v_off  = uyvy ? 2 : 3;

    /* Copy sRGB EOTF LUT to cached stack to avoid uncached RODATA hits in the inner loop */
    float eotf[256];
    for (unsigned i = 0u; i < 256u; ++i)
        eotf[i] = UHDR_SRGB_EOTF_LUT[i];

    for (uint32_t by = 0; by < gm_h; ++by) {
        uint32_t y0 = by * s;
        if (y0 >= h) break;
        uint32_t bh = h - y0;
        if (bh > s) bh = s;

        for (uint32_t bx = 0; bx < gm_w; ++bx) {
            uint32_t x0 = bx * s;
            if (x0 >= w) break;
            uint32_t bw = w - x0;
            if (bw > s) bw = s;

            if ((s == 8u || s == 16u) && bh == s && bw == s && (x0 & 1u) == 0u) {
                /* Fast 2-row centered subsampling spatially aligned with uhdr_gm_set_hdr_bayer_be */
                uint32_t dy = (s == 16u) ? 6u : 2u;
                uint32_t dx0 = (s == 16u) ? 4u : 0u;
                const uint8_t *p0 = yuv + (size_t)(y0 + dy) * stride_bytes + (size_t)(x0 + dx0) * 2u;
                const uint8_t *p1 = p0 + stride_bytes;
#ifdef __ARM_NEON
                uint8x8x2_t d0 = vld2_u8(p0);
                uint8x8x2_t d1 = vld2_u8(p1);
                uint8x8_t y0v = uyvy ? d0.val[1] : d0.val[0];
                uint8x8_t y1v = uyvy ? d1.val[1] : d1.val[0];
                uint8x8_t uv0 = uyvy ? d0.val[0] : d0.val[1];
                uint8x8_t uv1 = uyvy ? d1.val[0] : d1.val[1];
                uint32x2_t sy2 = vget_low_u32(vpaddlq_u16(vaddl_u8(y0v, y1v)));
                uint32x2_t sy1 = vpadd_u32(sy2, sy2);
                uint32_t sy = vget_lane_u32(sy1, 0) + vget_lane_u32(sy1, 1);
                uint16x8_t suv = vaddl_u8(uv0, uv1);
                uint16x4x2_t uz = vuzp_u16(vget_low_u16(suv), vget_high_u16(suv));
                uint32x2_t uc = vpaddl_u16(uz.val[0]);
                uint32x2_t vc = vpaddl_u16(uz.val[1]);
                uint32_t scb = vget_lane_u32(uc, 0) + vget_lane_u32(uc, 1);
                uint32_t scr = vget_lane_u32(vc, 0) + vget_lane_u32(vc, 1);
#else
                uint32_t sy = 0u, scb = 0u, scr = 0u;
                for (uint32_t dx = 0u; dx < 8u; dx += 2u) {
                    const uint8_t *q0 = p0 + (size_t)dx * 2u;
                    const uint8_t *q1 = p1 + (size_t)dx * 2u;
                    sy  += (uint32_t)q0[y0_off] + (uint32_t)q0[y1_off] +
                           (uint32_t)q1[y0_off] + (uint32_t)q1[y1_off];
                    scb += (uint32_t)q0[u_off] + (uint32_t)q1[u_off];
                    scr += (uint32_t)q0[v_off] + (uint32_t)q1[v_off];
                }
#endif
                int32_t avg_y  = (int32_t)((sy + 8u) >> 4);
                int32_t avg_cb = (int32_t)((scb + 4u) >> 3);
                int32_t avg_cr = (int32_t)((scr + 4u) >> 3);
                ctx->sdr_lin[(size_t)by * gm_w + bx] =
                    ycbcr_bt601_to_hluma_lut(eotf, avg_y, avg_cb, avg_cr);
                continue;
            }

            uint32_t sy = 0, scb = 0, scr = 0, ccount = 0;
            for (uint32_t dy = 0; dy < bh; ++dy) {
                const uint8_t *p = yuv + (size_t)(y0 + dy) * stride_bytes + (size_t)(x0 & ~1u) * 2u;
                for (uint32_t dx = 0; dx + 1u < bw; dx += 2u) {
                    const uint8_t *q = p + (size_t)dx * 2u;
                    sy += (uint32_t)q[y0_off] + (uint32_t)q[y1_off];
                    scb += q[u_off];
                    scr += q[v_off];
                    ccount++;
                }
                if (bw & 1u) {
                    const uint8_t *q = p + (size_t)(bw - 1u) * 2u;
                    sy += q[y0_off];
                    scb += q[u_off];
                    scr += q[v_off];
                    ccount++;
                }
            }
            uint32_t area = bw * bh;
            int32_t avg_y  = (int32_t)((sy + (area >> 1)) / area);
            int32_t avg_cb = ccount ? (int32_t)((scb + (ccount >> 1)) / ccount) : 128;
            int32_t avg_cr = ccount ? (int32_t)((scr + (ccount >> 1)) / ccount) : 128;
            ctx->sdr_lin[(size_t)by * gm_w + bx] =
                ycbcr_bt601_to_hluma_lut(eotf, avg_y, avg_cb, avg_cr);
        }
    }
}

void uhdr_gm_set_sdr_nv(uhdr_gm_ctx_t *ctx, const uint8_t *y_plane, uint32_t y_stride,
                        const uint8_t *uv_plane, uint32_t uv_stride,
                        uint32_t width, uint32_t height, uint32_t vsub)
{
    if (!ctx || !y_plane || !uv_plane || (vsub != 1u && vsub != 2u))
        return;
    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const uint32_t gm_h = ctx->gm_h;
    const uint32_t w = width < ctx->full_w ? width : ctx->full_w;
    const uint32_t h = height < ctx->full_h ? height : ctx->full_h;

    for (uint32_t by = 0; by < gm_h; ++by) {
        uint32_t y0 = by * s;
        if (y0 >= h) break;
        uint32_t bh = h - y0;
        if (bh > s) bh = s;

        for (uint32_t bx = 0; bx < gm_w; ++bx) {
            uint32_t x0 = bx * s;
            if (x0 >= w) break;
            uint32_t bw = w - x0;
            if (bw > s) bw = s;

            uint32_t sum_y = 0, sum_cb = 0, sum_cr = 0, ccount = 0;
            for (uint32_t dy = 0; dy < bh; ++dy) {
                const uint8_t *py = y_plane + (size_t)(y0 + dy) * y_stride + x0;
                for (uint32_t dx = 0; dx < bw; ++dx)
                    sum_y += py[dx];
            }
            for (uint32_t dy = 0; dy < bh; dy += vsub) {
                const uint8_t *puv = uv_plane + (size_t)((y0 + dy) / vsub) * uv_stride + (x0 & ~1u);
                for (uint32_t dx = 0; dx < bw; dx += 2u) {
                    sum_cb += puv[dx];
                    sum_cr += puv[dx + 1u];
                    ccount++;
                }
            }
            uint32_t area = bw * bh;
            int32_t avg_y  = (int32_t)((sum_y + (area >> 1)) / area);
            int32_t avg_cb = ccount ? (int32_t)((sum_cb + (ccount >> 1)) / ccount) : 128;
            int32_t avg_cr = ccount ? (int32_t)((sum_cr + (ccount >> 1)) / ccount) : 128;
            ctx->sdr_lin[(size_t)by * gm_w + bx] = ycbcr_bt601_to_hluma(avg_y, avg_cb, avg_cr);
        }
    }
}

/* 5-tap separable binomial smoothing [1, 4, 6, 4, 1] / 16 */
static void binomial_smooth_5x5(float *buf, float *tmp, uint32_t w, uint32_t h)
{
    if (w < 5u || h < 5u)
        return;

    const float w0 = 1.0f / 16.0f;
    const float w1 = 4.0f / 16.0f;
    const float w2 = 6.0f / 16.0f;

    /* Horizontal pass: buf -> tmp */
    for (uint32_t y = 0; y < h; ++y) {
        const float *src = buf + (size_t)y * w;
        float *dst = tmp + (size_t)y * w;
        dst[0] = (src[0] * 5.0f + src[1] * 4.0f + src[2] + src[0] * 6.0f) * w0;
        dst[1] = (src[0] * 5.0f + src[1] * 6.0f + src[2] * 4.0f + src[3]) * w0;

        uint32_t x = 2u;
#ifdef __ARM_NEON
        float32x4_t vw0 = vdupq_n_f32(w0);
        float32x4_t vw1 = vdupq_n_f32(w1);
        float32x4_t vw2 = vdupq_n_f32(w2);
        for (; x + 4u <= w - 2u; x += 4u) {
            float32x4_t a = vld1q_f32(src + x - 2u);
            float32x4_t b = vld1q_f32(src + x - 1u);
            float32x4_t c = vld1q_f32(src + x);
            float32x4_t d = vld1q_f32(src + x + 1u);
            float32x4_t e = vld1q_f32(src + x + 2u);
            float32x4_t acc = vmulq_f32(vaddq_f32(a, e), vw0);
            acc = vmlaq_f32(acc, vaddq_f32(b, d), vw1);
            acc = vmlaq_f32(acc, c, vw2);
            vst1q_f32(dst + x, acc);
        }
#endif
        for (; x < w - 2u; ++x)
            dst[x] = (src[x - 2u] + src[x + 2u]) * w0 +
                     (src[x - 1u] + src[x + 1u]) * w1 + src[x] * w2;

        dst[w - 2u] = (src[w - 4u] + src[w - 3u] * 4.0f + src[w - 2u] * 6.0f + src[w - 1u] * 5.0f) * w0;
        dst[w - 1u] = (src[w - 3u] + src[w - 2u] * 4.0f + src[w - 1u] * 11.0f) * w0;
    }

    /* Vertical pass: tmp -> buf */
    for (uint32_t y = 0; y < h; ++y) {
        uint32_t ym2 = y >= 2u ? y - 2u : 0u;
        uint32_t ym1 = y >= 1u ? y - 1u : 0u;
        uint32_t yp1 = y + 1u < h ? y + 1u : h - 1u;
        uint32_t yp2 = y + 2u < h ? y + 2u : h - 1u;

        const float *r0 = tmp + (size_t)ym2 * w;
        const float *r1 = tmp + (size_t)ym1 * w;
        const float *r2 = tmp + (size_t)y * w;
        const float *r3 = tmp + (size_t)yp1 * w;
        const float *r4 = tmp + (size_t)yp2 * w;
        float *dst = buf + (size_t)y * w;

        uint32_t x = 0;
#ifdef __ARM_NEON
        float32x4_t vw0 = vdupq_n_f32(w0);
        float32x4_t vw1 = vdupq_n_f32(w1);
        float32x4_t vw2 = vdupq_n_f32(w2);
        for (; x + 4u <= w; x += 4u) {
            float32x4_t a = vld1q_f32(r0 + x);
            float32x4_t b = vld1q_f32(r1 + x);
            float32x4_t c = vld1q_f32(r2 + x);
            float32x4_t d = vld1q_f32(r3 + x);
            float32x4_t e = vld1q_f32(r4 + x);
            float32x4_t acc = vmulq_f32(vaddq_f32(a, e), vw0);
            acc = vmlaq_f32(acc, vaddq_f32(b, d), vw1);
            acc = vmlaq_f32(acc, c, vw2);
            vst1q_f32(dst + x, acc);
        }
#endif
        for (; x < w; ++x)
            dst[x] = (r0[x] + r4[x]) * w0 + (r1[x] + r3[x]) * w1 + r2[x] * w2;
    }
}

static float estimate_midtone_anchor(const float *hdr, const float *sdr, size_t n,
                                     float lo_sdr, float hi_sdr, uint32_t *out_count)
{
    uint32_t hist[64];
    uhdr_memset(hist, 0, sizeof(hist));
    uint32_t total = 0;
    size_t step = n > 65536u ? (n >> 14) : 1u;
    if (!step) step = 1u;

    for (size_t i = 0; i < n; i += step) {
        float s = sdr[i];
        float h = hdr[i];
        if (s >= lo_sdr && s <= hi_sdr && h > 1e-5f) {
            float ev = uhdr_fast_log2f(h / s);
            int32_t bin = (int32_t)((ev + 8.0f) * 4.0f);
            if (bin < 0) bin = 0;
            if (bin > 63) bin = 63;
            hist[bin]++;
            total++;
        }
    }
    *out_count = total;
    if (total < 16u)
        return 1.0f;

    uint32_t half = total >> 1;
    uint32_t acc = 0;
    int32_t med_bin = 32;
    for (int32_t b = 0; b < 64; ++b) {
        acc += hist[b];
        if (acc >= half) {
            med_bin = b;
            break;
        }
    }
    float med_ev = ((float)med_bin + 0.5f) * 0.25f - 8.0f;

    /* Refine with trimmed mean within +-0.5 EV of median */
    float sum_ev = 0.0f;
    uint32_t cnt = 0;
    for (size_t i = 0; i < n; i += step) {
        float s = sdr[i];
        float h = hdr[i];
        if (s >= lo_sdr && s <= hi_sdr && h > 1e-5f) {
            float ev = uhdr_fast_log2f(h / s);
            float d = ev - med_ev;
            if (d >= -0.5f && d <= 0.5f) {
                sum_ev += ev;
                cnt++;
            }
        }
    }
    float final_ev = cnt >= 8u ? (sum_ev / (float)cnt) : med_ev;
    return uhdr_fast_exp2f(final_ev);
}

/* SIGMA BF V1.04 scene-adaptive highlight headroom limiter (0x4d3224b10):
 * estimates bright-area fraction p = P(Y > 117/255) and clipped fraction
 * q = P(Y > 236/255 | Y > 117/255) in linear sRGB, capping EV to
 * clamp(0.8 * ((2 - p)^2 - 2*q), 0.50, 2.60) so high-APL bright scenes
 * preserve headroom for SDR tones without blowing out the display. */
static float compute_apl_headroom_cap(const float *sdr_lin, size_t n)
{
    if (!sdr_lin || n == 0u)
        return 2.60f;

    const size_t step = n > 65536u ? (n >> 15) : 1u;
    uint32_t total = 0u;
    uint32_t bright = 0u;
    uint32_t clipped = 0u;

    for (size_t i = 0; i < n; i += step) {
        float s = sdr_lin[i];
        total++;
        if (s > 0.178f) {
            bright++;
            if (s > 0.847f)
                clipped++;
        }
    }
    if (total == 0u || bright == 0u)
        return 2.60f;

    float p = (float)bright / (float)total;
    float q = (float)clipped / (float)bright;
    float one_minus_p_plus1 = 2.0f - p;
    float ev = 0.8f * (one_minus_p_plus1 * one_minus_p_plus1 - 2.0f * q);
    return uhdr_clampf(ev, 0.50f, 2.60f);
}

void uhdr_gm_finalize(uhdr_gm_ctx_t *ctx, uhdr_metadata_t *out_meta)
{
    if (!ctx || !out_meta)
        return;

    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const uint32_t gm_h = ctx->gm_h;
    const size_t n = (size_t)gm_w * (size_t)gm_h;

    /* 1. Normalize HDR block sums by exact block pixel count. */
    for (uint32_t by = 0; by < gm_h; ++by) {
        uint32_t rem_h = ctx->full_h - by * s;
        uint32_t bh = rem_h < s ? rem_h : s;
        float *row = ctx->hdr_lin + (size_t)by * gm_w;

        if (bh == s) {
            float inv_area = 1.0f / (float)(s * s);
            uint32_t interior_w = ctx->full_w / s;
#ifdef __ARM_NEON
            float32x4_t vinv = vdupq_n_f32(inv_area);
            uint32_t bx = 0;
            for (; bx + 4u <= interior_w; bx += 4u) {
                float32x4_t v = vld1q_f32(row + bx);
                vst1q_f32(row + bx, vmulq_f32(v, vinv));
            }
            for (; bx < interior_w; ++bx)
                row[bx] *= inv_area;
#else
            for (uint32_t bx = 0; bx < interior_w; ++bx)
                row[bx] *= inv_area;
#endif
            for (uint32_t bx = interior_w; bx < gm_w; ++bx) {
                uint32_t bw = ctx->full_w - bx * s;
                if (bw > s) bw = s;
                row[bx] /= (float)(bw * bh);
            }
        } else {
            for (uint32_t bx = 0; bx < gm_w; ++bx) {
                uint32_t rem_w = ctx->full_w - bx * s;
                uint32_t bw = rem_w < s ? rem_w : s;
                row[bx] /= (float)(bw * bh);
            }
        }
    }

    /* 2. Midtone exposure anchoring. */
    uint32_t anchor_cnt = 0;
    float anchor = estimate_midtone_anchor(ctx->hdr_lin, ctx->sdr_lin, n, 0.12f, 0.50f, &anchor_cnt);
    if (anchor_cnt < 64u)
        anchor = estimate_midtone_anchor(ctx->hdr_lin, ctx->sdr_lin, n, 0.04f, 0.72f, &anchor_cnt);
    if (anchor < 1e-4f)
        anchor = 1.0f;
    const float inv_anchor = 1.0f / anchor;

    /* 3. Compute smoothstep-weighted log2 gain with ISO 21496-1 1/64 offset in-place into hdr_lin. */
    const float eps = 1.0f / 64.0f;
    const float s0 = 0.18f;
    const float s1 = 0.50f;
    const float inv_span = 1.0f / (s1 - s0);

    size_t i = 0;
#ifdef __ARM_NEON
    float32x4_t vinv_anchor = vdupq_n_f32(inv_anchor);
    float32x4_t veps = vdupq_n_f32(eps);
    float32x4_t vs0 = vdupq_n_f32(s0);
    float32x4_t vinv_span = vdupq_n_f32(inv_span);
    float32x4_t vzero = vdupq_n_f32(0.0f);
    float32x4_t vone = vdupq_n_f32(1.0f);
    float32x4_t vtwo = vdupq_n_f32(2.0f);
    float32x4_t vthree = vdupq_n_f32(3.0f);

    for (; i + 4u <= n; i += 4u) {
        float32x4_t h = vmulq_f32(vld1q_f32(ctx->hdr_lin + i), vinv_anchor);
        float32x4_t s_val = vld1q_f32(ctx->sdr_lin + i);

        float32x4_t t = vmulq_f32(vsubq_f32(s_val, vs0), vinv_span);
        t = vminq_f32(vmaxq_f32(t, vzero), vone);
        float32x4_t w = vmulq_f32(vmulq_f32(t, t), vsubq_f32(vthree, vmulq_f32(vtwo, t)));

        float32x4_t num = vaddq_f32(h, veps);
        float32x4_t den = vaddq_f32(s_val, veps);
        float32x4_t inv_den = vrecpeq_f32(den);
        inv_den = vmulq_f32(inv_den, vrecpsq_f32(den, inv_den));
        inv_den = vmulq_f32(inv_den, vrecpsq_f32(den, inv_den));
        float32x4_t ratio = vmulq_f32(num, inv_den);

        float32x4_t ev = uhdr_vfast_log2q_f32(ratio);
        ev = vmaxq_f32(ev, vzero);
        vst1q_f32(ctx->hdr_lin + i, vmulq_f32(w, ev));
    }
#endif
    for (; i < n; ++i) {
        float h = ctx->hdr_lin[i] * inv_anchor;
        float sv = ctx->sdr_lin[i];
        float t = uhdr_clampf((sv - s0) * inv_span, 0.0f, 1.0f);
        float w = t * t * (3.0f - 2.0f * t);
        float ev = uhdr_fast_log2f((h + eps) / (sv + eps));
        ctx->hdr_lin[i] = ev > 0.0f ? (w * ev) : 0.0f;
    }

    /* Compute scene-adaptive APL headroom cap before binomial_smooth_5x5 reuses ctx->sdr_lin. */
    const float apl_cap = compute_apl_headroom_cap(ctx->sdr_lin, n);

    /* 4. Smooth log2 gain map to suppress aliasing, micro-halos, and JPEG block artifacts. */
    binomial_smooth_5x5(ctx->hdr_lin, ctx->sdr_lin, gm_w, gm_h);

    /* 5. Determine adaptive 99.9th-percentile gain_map_max via single-pass 256-bin histogram [0..4.5 EV]. */
    const float hist_top = 4.5f;
    uint32_t hist[256];
    uhdr_memset(hist, 0, sizeof(hist));
    const float bin_scale = 255.0f / hist_top;
    for (size_t j = 0; j < n; ++j) {
        float v = ctx->hdr_lin[j];
        if (v <= 0.0f) {
            hist[0]++;
            continue;
        }
        int32_t b = (int32_t)(v * bin_scale + 0.5f);
        if (b > 255) b = 255;
        hist[b]++;
    }
    uint32_t target_cnt = (uint32_t)(n - (n / 1000u)); /* 99.9th percentile */
    if (target_cnt >= n) target_cnt = (uint32_t)(n - 1u);
    uint32_t cum = 0;
    int32_t p_bin = 255;
    for (int32_t b = 0; b < 256; ++b) {
        cum += hist[b];
        if (cum >= target_cnt) {
            p_bin = b;
            break;
        }
    }
    float gain_max = ((float)p_bin / 255.0f) * hist_top;
    if (gain_max < 0.5f)
        gain_max = 0.5f;
    if (gain_max > 4.0f)
        gain_max = 4.0f;

    /* 6. Quantize to uint8_t[gm_w * gm_h]. */
    const float q_scale = 255.0f / gain_max;
    size_t q = 0;
#ifdef __ARM_NEON
    float32x4_t vq = vdupq_n_f32(q_scale);
    float32x4_t vhalf = vdupq_n_f32(0.5f);
    float32x4_t vmax255 = vdupq_n_f32(255.0f);
    float32x4_t vzero_q = vdupq_n_f32(0.0f);
    for (; q + 8u <= n; q += 8u) {
        float32x4_t a = vmlaq_f32(vhalf, vld1q_f32(ctx->hdr_lin + q), vq);
        float32x4_t b = vmlaq_f32(vhalf, vld1q_f32(ctx->hdr_lin + q + 4u), vq);
        a = vminq_f32(vmaxq_f32(a, vzero_q), vmax255);
        b = vminq_f32(vmaxq_f32(b, vzero_q), vmax255);
        uint32x4_t ua = vcvtq_u32_f32(a);
        uint32x4_t ub = vcvtq_u32_f32(b);
        uint16x4_t ha = vqmovn_u32(ua);
        uint16x4_t hb = vqmovn_u32(ub);
        uint8x8_t bytes = vqmovn_u16(vcombine_u16(ha, hb));
        vst1_u8(ctx->gm_u8 + q, bytes);
    }
#endif
    for (; q < n; ++q) {
        int32_t v = (int32_t)(ctx->hdr_lin[q] * q_scale + 0.5f);
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        ctx->gm_u8[q] = (uint8_t)v;
    }

    float out_max = gain_max < apl_cap ? gain_max : apl_cap;
    if (out_max < 0.5f)
        out_max = 0.5f;

    out_meta->gain_map_min = 0.0f;
    out_meta->gain_map_max = out_max;
    out_meta->gamma = 1.0f;
    out_meta->offset_sdr = eps;
    out_meta->offset_hdr = eps;
    out_meta->hdr_capacity_min = 0.0f;
    out_meta->hdr_capacity_max = out_max;
}

uint32_t uhdr_gm_meta_max_milli_ev(const uhdr_metadata_t *meta)
{
    if (!meta || meta->gain_map_max <= 0.0f)
        return 0u;
    return (uint32_t)(meta->gain_map_max * 1000.0f + 0.5f);
}
