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
        (scale != 2u && scale != 4u && scale != 8u && scale != 16u && scale != 32u))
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
    return (uint32_t)(v0 & ~(v0 >> 31)) + (uint32_t)(v1 & ~(v1 >> 31)) +
           (uint32_t)(v2 & ~(v2 >> 31)) + (uint32_t)(v3 & ~(v3 >> 31)) +
           (uint32_t)(v4 & ~(v4 >> 31)) + (uint32_t)(v5 & ~(v5 >> 31)) +
           (uint32_t)(v6 & ~(v6 >> 31)) + (uint32_t)(v7 & ~(v7 >> 31));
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
    const uint32_t fast_dx = (s == 32u) ? 12u : ((s == 16u) ? 4u : 0u);
    const int fast_bayer_ok = ((s == 8u || s == 16u || s == 32u) && raw_fmt == 1u);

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
                if (bx + 2u < gm_w) {
                    __builtin_prefetch(r0 + byte_off + 112u, 0, 0);
                    __builtin_prefetch(r1 + byte_off + 112u, 0, 0);
                }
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

void uhdr_gm_set_sdr_yuv422_cropped_scaled(uhdr_gm_ctx_t *ctx, const uint8_t *yuv,
                                           uint32_t stride_bytes,
                                           uint32_t crop_x, uint32_t crop_y,
                                           uint32_t crop_w, uint32_t crop_h,
                                           int uyvy)
{
    if (!ctx || !yuv || crop_w < 2u || crop_h < 2u || ctx->full_w == 0u || ctx->full_h == 0u)
        return;

    const uint32_t s = ctx->scale;
    const uint32_t gm_w = ctx->gm_w;
    const uint32_t gm_h = ctx->gm_h;

    const int y0_off = uyvy ? 1 : 0;
    const int u_off  = uyvy ? 0 : 1;
    const int y1_off = uyvy ? 3 : 2;
    const int v_off  = uyvy ? 2 : 3;

    float eotf[256];
    for (unsigned i = 0u; i < 256u; ++i)
        eotf[i] = UHDR_SRGB_EOTF_LUT[i];

    const float scale_x = (float)crop_w / (float)ctx->full_w;
    const float scale_y = (float)crop_h / (float)ctx->full_h;
    const uint32_t x_step_16 = (uint32_t)((float)s * scale_x * 65536.0f + 0.5f);
    const uint32_t y_step_16 = (uint32_t)((float)s * scale_y * 65536.0f + 0.5f);
    const uint32_t x_init_16 = (uint32_t)((float)(s >> 1) * scale_x * 65536.0f);
    const uint32_t y_init_16 = (uint32_t)((float)(s >> 1) * scale_y * 65536.0f);
    const uint32_t max_sx = (crop_x + crop_w - 2u) & ~1u;
    const uint32_t max_sy = crop_y + crop_h - 2u;

    uint32_t y_pos_16 = y_init_16;
    for (uint32_t by = 0u; by < gm_h; ++by) {
        uint32_t sy = crop_y + (y_pos_16 >> 16);
        if (sy > max_sy) sy = max_sy;
        y_pos_16 += y_step_16;

        const uint8_t *row0 = yuv + (size_t)sy * stride_bytes;
        const uint8_t *row1 = row0 + stride_bytes;
        float *dst_row = ctx->sdr_lin + (size_t)by * gm_w;

        uint32_t x_pos_16 = x_init_16;
        for (uint32_t bx = 0u; bx < gm_w; ++bx) {
            uint32_t sx = (crop_x + (x_pos_16 >> 16)) & ~1u;
            if (sx > max_sx) sx = max_sx;
            x_pos_16 += x_step_16;

            const uint8_t *p0 = row0 + (size_t)sx * 2u;
            const uint8_t *p1 = row1 + (size_t)sx * 2u;
            int32_t avg_y = (int32_t)(((uint32_t)p0[y0_off] + (uint32_t)p0[y1_off] +
                                       (uint32_t)p1[y0_off] + (uint32_t)p1[y1_off] + 2u) >> 2);
            int32_t avg_cb = (int32_t)(((uint32_t)p0[u_off] + (uint32_t)p1[u_off] + 1u) >> 1);
            int32_t avg_cr = (int32_t)(((uint32_t)p0[v_off] + (uint32_t)p1[v_off] + 1u) >> 1);
            dst_row[bx] = ycbcr_bt601_to_hluma_lut(eotf, avg_y, avg_cb, avg_cr);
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

/* 5-tap separable binomial smoothing [1, 4, 6, 4, 1] / 16 with optional fused histogram */
static void binomial_smooth_5x5(float *buf, float *tmp, uint32_t w, uint32_t h,
                                uint32_t *hist, float bin_scale)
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

    /* Vertical pass: tmp -> buf (and accumulate 256-bin histogram in L1 if hist != NULL) */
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
        float32x4_t vbin = vdupq_n_f32(bin_scale);
        float32x4_t vhalf_b = vdupq_n_f32(0.5f);
        float32x4_t vzero_b = vdupq_n_f32(0.0f);
        float32x4_t v255_b = vdupq_n_f32(255.0f);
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
            if (hist) {
                float32x4_t vs = vaddq_f32(vmaxq_f32(vmulq_f32(acc, vbin), vzero_b), vhalf_b);
                uint32x4_t b4 = vcvtq_u32_f32(vminq_f32(vs, v255_b));
                hist[vgetq_lane_u32(b4, 0)]++;
                hist[vgetq_lane_u32(b4, 1)]++;
                hist[vgetq_lane_u32(b4, 2)]++;
                hist[vgetq_lane_u32(b4, 3)]++;
            }
        }
#endif
        for (; x < w; ++x) {
            float v = (r0[x] + r4[x]) * w0 + (r1[x] + r3[x]) * w1 + r2[x] * w2;
            dst[x] = v;
            if (hist) {
                if (v <= 0.0f) {
                    hist[0]++;
                } else {
                    int32_t b = (int32_t)(v * bin_scale + 0.5f);
                    if (b > 255) b = 255;
                    hist[b]++;
                }
            }
        }
    }
}

static float estimate_midtone_anchor(const float *hdr, const float *sdr, size_t n,
                                     float lo_sdr, float hi_sdr, uint32_t *out_count)
{
    uint32_t hist[64];
    uhdr_memset(hist, 0, sizeof(hist));
    uint32_t total = 0;
    size_t step = n > 8192u ? (n >> 12) : 1u;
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

    const size_t step = n > 16384u ? (n >> 13) : 1u;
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

    /* 4+5. Smooth log2 gain map and populate 256-bin [0..4.5 EV] histogram in one fused pass. */
    const float hist_top = 4.5f;
    uint32_t hist[256];
    uhdr_memset(hist, 0, sizeof(hist));
    const float bin_scale = 255.0f / hist_top;
    if (gm_w >= 5u && gm_h >= 5u) {
        binomial_smooth_5x5(ctx->hdr_lin, ctx->sdr_lin, gm_w, gm_h, hist, bin_scale);
    } else {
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

/* 256-entry Q8 log2(1 + (i + 0.5) / 256) table (max error ~0.0044 EV). */
static const uint8_t UHDR_LOG2_FRAC_Q8[256] = {
      1,   2,   4,   5,   6,   8,   9,  11,  12,  13,  15,  16,  18,  19,  20,  22,
     23,  24,  26,  27,  28,  30,  31,  32,  34,  35,  36,  38,  39,  40,  42,  43,
     44,  45,  47,  48,  49,  50,  52,  53,  54,  55,  57,  58,  59,  60,  62,  63,
     64,  65,  66,  68,  69,  70,  71,  72,  74,  75,  76,  77,  78,  80,  81,  82,
     83,  84,  85,  86,  88,  89,  90,  91,  92,  93,  94,  95,  97,  98,  99, 100,
    101, 102, 103, 104, 105, 106, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117,
    118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 131, 132, 133, 134,
    135, 136, 137, 138, 139, 140, 140, 141, 142, 143, 144, 145, 146, 147, 148, 149,
    150, 151, 152, 153, 154, 155, 156, 157, 158, 159, 160, 161, 162, 163, 163, 164,
    165, 166, 167, 168, 169, 170, 171, 172, 173, 173, 174, 175, 176, 177, 178, 179,
    180, 181, 182, 182, 183, 184, 185, 186, 187, 188, 189, 189, 190, 191, 192, 193,
    194, 195, 195, 196, 197, 198, 199, 200, 200, 201, 202, 203, 204, 205, 205, 206,
    207, 208, 209, 210, 210, 211, 212, 213, 214, 214, 215, 216, 217, 218, 218, 219,
    220, 221, 222, 222, 223, 224, 225, 226, 226, 227, 228, 229, 229, 230, 231, 232,
    233, 233, 234, 235, 236, 236, 237, 238, 239, 239, 240, 241, 242, 242, 243, 244,
    245, 245, 246, 247, 248, 248, 249, 250, 251, 251, 252, 253, 253, 254, 255, 255
};

static inline int32_t fast_log2_q8(const uint8_t l2_lut[256], uint32_t x)
{
    /* Both gain inputs include the 256 bias, so normalization only shifts right. */
    unsigned shift = 23u - (unsigned)__builtin_clz(x);
    return (int32_t)(((shift + 8u) << 8) | l2_lut[(x >> shift) & 255u]);
}

struct hires_row_cfg {
    uint32_t ox;
    uint32_t x_init;
    uint32_t x_step;
    uint32_t max_rx;
    uint32_t stride_bytes;
    int32_t blk;
};

static inline void load_be32_pair_aligned_stride(const uint8_t *r0, const uint8_t *r1,
                                                 size_t byte_off,
                                                 uint32_t *w0_out, uint32_t *w1_out)
{
    uintptr_t a0 = (uintptr_t)(r0 + byte_off);
    uintptr_t a1 = (uintptr_t)(r1 + byte_off);
    uint32_t sh_b = (uint32_t)(a0 & 3u) << 3;
    const uint32_t *wp0 = (const uint32_t *)(a0 & ~(uintptr_t)3u);
    const uint32_t *wp1 = (const uint32_t *)(a1 & ~(uintptr_t)3u);
    uint32_t lo0 = wp0[0];
    uint32_t lo1 = wp1[0];
    if (sh_b != 0u) {
        uint32_t rsh = 32u - sh_b;
        lo0 = (lo0 >> sh_b) | (wp0[1] << rsh);
        lo1 = (lo1 >> sh_b) | (wp1[1] << rsh);
    }
    *w0_out = __builtin_bswap32(lo0);
    *w1_out = __builtin_bswap32(lo1);
}

static inline uint16_t unpack_2x2_14be(const uint8_t *r0, const uint8_t *r1,
                                       uint32_t rx0, int32_t blk)
{
    size_t byte_off = (size_t)(rx0 >> 2) * 7u + ((rx0 & 2u) ? 3u : 0u);
    uint32_t w0, w1;
    load_be32_pair_aligned_stride(r0, r1, byte_off, &w0, &w1);
    uint32_t ph = ((rx0 & 2u) ^ 2u) << 1;
    w0 >>= ph;
    w1 >>= ph;
    int32_t a0 = (int32_t)((w0 >> 14) & 0x3fffu) - blk;
    int32_t a1 = (int32_t)(w0 & 0x3fffu) - blk;
    int32_t a2 = (int32_t)((w1 >> 14) & 0x3fffu) - blk;
    int32_t a3 = (int32_t)(w1 & 0x3fffu) - blk;
    uint32_t sum = (uint32_t)(a0 & ~(a0 >> 31)) + (uint32_t)(a1 & ~(a1 >> 31)) +
                   (uint32_t)(a2 & ~(a2 >> 31)) + (uint32_t)(a3 & ~(a3 >> 31));
    return (uint16_t)((sum + 2u) >> 2);
}

static __attribute__((noinline)) void hires_bayer_row_14be(uint16_t *dst_row,
                                                         const uint8_t *r0,
                                                         const uint8_t *r1,
                                                         uint32_t safe_w,
                                                         uint32_t gm_w,
                                                         const struct hires_row_cfg *cfg)
{
    const uint32_t ox = cfg->ox;
    const uint32_t x_step = cfg->x_step;
    const uint32_t max_rx = cfg->max_rx;
    const uint32_t stride_bytes = cfg->stride_bytes;
    const int32_t blk = cfg->blk;
    uint32_t x_pos = cfg->x_init;
    uint32_t bx = 0u;

    for (; bx + 8u <= safe_w; bx += 8u) {
        uint32_t rx0 = (ox + (x_pos >> 16)) & ~1u;
        size_t pf_off = (size_t)(rx0 >> 2) * 7u + 128u;
        if (pf_off < stride_bytes) {
            __builtin_prefetch(r0 + pf_off, 0, 0);
            __builtin_prefetch(r1 + pf_off, 0, 0);
        }
        dst_row[bx + 0u] = unpack_2x2_14be(r0, r1, rx0, blk);
        x_pos += x_step;
        dst_row[bx + 1u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
        dst_row[bx + 2u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
        dst_row[bx + 3u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
        dst_row[bx + 4u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
        dst_row[bx + 5u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
        dst_row[bx + 6u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
        dst_row[bx + 7u] = unpack_2x2_14be(r0, r1, (ox + (x_pos >> 16)) & ~1u, blk);
        x_pos += x_step;
    }
    for (; bx < safe_w; ++bx) {
        uint32_t rx0 = (ox + (x_pos >> 16)) & ~1u;
        x_pos += x_step;
        dst_row[bx] = unpack_2x2_14be(r0, r1, rx0, blk);
    }
    for (; bx < gm_w; ++bx) {
        uint32_t rx0 = (ox + (x_pos >> 16)) & ~1u;
        if (rx0 > max_rx) rx0 = max_rx;
        x_pos += x_step;
        dst_row[bx] = unpack_2x2_14be(r0, r1, rx0, blk);
    }
}

void uhdr_hires_read_bayer_u16(uint16_t *hdr_u16, uint32_t gm_w, uint32_t gm_h,
                               const uint8_t *raw, uint32_t raw_w, uint32_t raw_h,
                               uint32_t out_w, uint32_t out_h, uint32_t ox, uint32_t oy,
                               uint32_t raw_fmt, uint32_t black_level)
{
    if (!hdr_u16 || !raw || !gm_w || !gm_h || raw_w < 8u || raw_h < 2u || raw_fmt > 2u)
        return;

    const int32_t blk = (int32_t)black_level;
    uint32_t stride_bytes;
    if (raw_fmt == 1u)
        stride_bytes = (raw_w * 7u) >> 2;
    else if (raw_fmt == 0u)
        stride_bytes = (raw_w * 3u) >> 1;
    else
        stride_bytes = raw_w << 1;

    const float sx_f = (float)out_w / (float)gm_w;
    const float sy_f = (float)out_h / (float)gm_h;
    const uint32_t x_step = (uint32_t)(sx_f * 65536.0f + 0.5f);
    const uint32_t y_step = (uint32_t)(sy_f * 65536.0f + 0.5f);
    const uint32_t x_init = (uint32_t)(sx_f * 32768.0f);
    const uint32_t y_init = (uint32_t)(sy_f * 32768.0f);
    const uint32_t max_rx = (raw_w - 2u) & ~1u;
    const uint32_t max_ry = (raw_h - 2u) & ~1u;

    const int fast_14be = (raw_fmt == 1u) &&
                          ((((uintptr_t)raw | stride_bytes | raw_w) & 3u) == 0u);
    uint32_t safe_w = gm_w;
    if (fast_14be) {
        while (safe_w > 0u) {
            uint32_t end_x = (ox + ((x_init + (safe_w - 1u) * x_step) >> 16)) & ~1u;
            if (end_x <= max_rx)
                break;
            safe_w--;
        }
    }
    const struct hires_row_cfg cfg = {ox, x_init, x_step, max_rx, stride_bytes, blk};

    uint32_t y_pos = y_init;
    for (uint32_t by = 0u; by < gm_h; ++by) {
        uint32_t ry0 = (oy + (y_pos >> 16)) & ~1u;
        if (ry0 > max_ry) ry0 = max_ry;
        y_pos += y_step;

        const uint8_t *r0 = raw + (size_t)ry0 * stride_bytes;
        const uint8_t *r1 = r0 + stride_bytes;
        uint16_t *dst_row = hdr_u16 + (size_t)by * gm_w;

        if (fast_14be) {
            hires_bayer_row_14be(dst_row, r0, r1, safe_w, gm_w, &cfg);
        } else if (raw_fmt == 1u) {
            uint32_t x_pos = x_init;
            for (uint32_t bx = 0u; bx < gm_w; ++bx) {
                uint32_t rx0 = (ox + (x_pos >> 16)) & ~1u;
                if (rx0 > max_rx) rx0 = max_rx;
                x_pos += x_step;

                size_t byte_off = (size_t)(rx0 >> 2) * 7u + ((rx0 & 2u) ? 3u : 0u);
                const uint8_t *p0 = r0 + byte_off;
                const uint8_t *p1 = r1 + byte_off;
                uint32_t w0 = ((uint32_t)p0[0] << 24) | ((uint32_t)p0[1] << 16) |
                              ((uint32_t)p0[2] << 8)  |  (uint32_t)p0[3];
                uint32_t w1 = ((uint32_t)p1[0] << 24) | ((uint32_t)p1[1] << 16) |
                              ((uint32_t)p1[2] << 8)  |  (uint32_t)p1[3];

                uint32_t ph = ((rx0 & 2u) ^ 2u) << 1;
                w0 >>= ph;
                w1 >>= ph;
                int32_t a0 = (int32_t)((w0 >> 14) & 0x3fffu) - blk;
                int32_t a1 = (int32_t)(w0 & 0x3fffu) - blk;
                int32_t a2 = (int32_t)((w1 >> 14) & 0x3fffu) - blk;
                int32_t a3 = (int32_t)(w1 & 0x3fffu) - blk;
                uint32_t sum = (uint32_t)(a0 & ~(a0 >> 31)) + (uint32_t)(a1 & ~(a1 >> 31)) +
                               (uint32_t)(a2 & ~(a2 >> 31)) + (uint32_t)(a3 & ~(a3 >> 31));
                dst_row[bx] = (uint16_t)((sum + 2u) >> 2);
            }
        } else {
            uint32_t x_pos = x_init;
            for (uint32_t bx = 0u; bx < gm_w; ++bx) {
                uint32_t rx0 = (ox + (x_pos >> 16)) & ~1u;
                if (rx0 > max_rx) rx0 = max_rx;
                x_pos += x_step;

                int32_t a0 = (int32_t)bayer_be_px(r0, rx0,      raw_fmt) - blk;
                int32_t a1 = (int32_t)bayer_be_px(r0, rx0 + 1u, raw_fmt) - blk;
                int32_t a2 = (int32_t)bayer_be_px(r1, rx0,      raw_fmt) - blk;
                int32_t a3 = (int32_t)bayer_be_px(r1, rx0 + 1u, raw_fmt) - blk;
                uint32_t sum = (uint32_t)(a0 & ~(a0 >> 31)) + (uint32_t)(a1 & ~(a1 >> 31)) +
                               (uint32_t)(a2 & ~(a2 >> 31)) + (uint32_t)(a3 & ~(a3 >> 31));
                dst_row[bx] = (uint16_t)((sum + 2u) >> 2);
            }
        }
    }
}

static inline uint32_t ycbcr_q14_hluma(const uint16_t eotf_q14[256], int32_t y,
                                         int32_t ro, int32_t go, int32_t bo)
{
    uint8_t r = clamp_u8_i(y + ro);
    uint8_t g = clamp_u8_i(y + go);
    uint8_t b = clamp_u8_i(y + bo);
    uint32_t rl = eotf_q14[r];
    uint32_t gl = eotf_q14[g];
    uint32_t bl = eotf_q14[b];
    uint32_t luma = (54u * rl + 183u * gl + 19u * bl) >> 8; /* BT.709 Q8 */
    uint32_t mx = rl > gl ? rl : gl;
    if (bl > mx) mx = bl;
    return (218u * luma + 38u * mx) >> 8; /* 0.85 * luma + 0.15 * max in Q14 */
}

static inline uint8_t gain_from_linear(uint32_t sq, const uint8_t *l2_lut, const uint16_t *smooth_q8,
                                       uint16_t h_raw, uint32_t scale_q16)
{
    if (sq <= 2949u)
        return 0u;
    uint32_t hq = (uint32_t)(((uint64_t)h_raw * (uint64_t)scale_q16) >> 16);
    int32_t ev_q8 = fast_log2_q8(l2_lut, hq + 256u) - fast_log2_q8(l2_lut, sq + 256u);
    if (ev_q8 <= 0)
        return 0u;
    uint32_t w_q8 = (sq >= 8192u) ? 256u : (uint32_t)smooth_q8[(sq - 2949u) >> 7];
    uint32_t w_ev_q8 = ((uint32_t)ev_q8 * w_q8) >> 8;
    uint32_t b = (w_ev_q8 + 2u) >> 2;
    return (b > 255u) ? 255u : (uint8_t)b;
}
static inline uint8_t hires_eval_bright_px(const uint16_t eotf_q14[256], const uint8_t l2_lut[256],
                                           const uint16_t smooth_q8[48], int32_t y, int32_t ro,
                                           int32_t go, int32_t bo, uint16_t h_raw, uint32_t scale_q16)
{
    uint32_t sq = ycbcr_q14_hluma(eotf_q14, y, ro, go, bo);
    return gain_from_linear(sq, l2_lut, smooth_q8, h_raw, scale_q16);
}

#ifdef __ARM_NEON
static inline void store_rgb_channel(uint8_t *dst, int16x8_t even, int16x8_t odd, int16x8_t offset)
{
    uint8x8x2_t pair;
    pair.val[0] = vqmovun_s16(vaddq_s16(even, offset));
    pair.val[1] = vqmovun_s16(vaddq_s16(odd, offset));
    vst2_u8(dst, pair);
}
static inline uint8x16_t neon_quant_u8(uint8x16_t v, uint8x16_t v_cap, uint16x8_t v_mul)
{
    v = vminq_u8(v, v_cap);
    uint8x8_t lo = vqrshrn_n_u16(vmulq_u16(vmovl_u8(vget_low_u8(v)), v_mul), 8);
    uint8x8_t hi = vqrshrn_n_u16(vmulq_u16(vmovl_u8(vget_high_u8(v)), v_mul), 8);
    return vcombine_u8(lo, hi);
}
#endif

static inline uint8_t scalar_quant_u8(uint8_t b, uint32_t m_cap, uint16_t q_mul_q8)
{
    if ((uint32_t)b > m_cap)
        b = (uint8_t)m_cap;
    return (uint8_t)(((uint32_t)b * (uint32_t)q_mul_q8 + 128u) >> 8);
}

static void hires_horiz_smooth_u8(const uint8_t *src, uint8_t *dst,
                                  uint32_t gm_w, uint32_t gm_h)
{
    for (uint32_t y = 0u; y < gm_h; ++y) {
        const uint8_t *srow = src + (size_t)y * gm_w;
        uint8_t *drow = dst + (size_t)y * gm_w;
        uint32_t x = 0u;
#ifdef __ARM_NEON
        if (gm_w >= 32u) {
            uint8x16_t cur = vld1q_u8(srow);
            uint8x16_t prev = vdupq_lane_u8(vget_low_u8(cur), 0);
            for (; x + 32u <= gm_w; x += 16u) {
                uint8x16_t next = vld1q_u8(srow + x + 16u);
                uint8x16_t left = vextq_u8(prev, cur, 15);
                uint8x16_t right = vextq_u8(cur, next, 1);
                vst1q_u8(drow + x, vrhaddq_u8(vrhaddq_u8(left, right), cur));
                prev = cur;
                cur = next;
            }
            if (x + 16u == gm_w) {
                uint8x16_t next = vdupq_lane_u8(vget_high_u8(cur), 7);
                uint8x16_t left = vextq_u8(prev, cur, 15);
                uint8x16_t right = vextq_u8(cur, next, 1);
                vst1q_u8(drow + x, vrhaddq_u8(vrhaddq_u8(left, right), cur));
                x += 16u;
            }
        }
#endif
        for (; x < gm_w; ++x) {
            uint32_t xm = (x > 0u) ? (x - 1u) : 0u;
            uint32_t xp = (x + 1u < gm_w) ? (x + 1u) : (gm_w - 1u);
            drow[x] = (uint8_t)(((uint32_t)srow[xm] + (uint32_t)srow[x] * 2u +
                                 (uint32_t)srow[xp] + 2u) >> 2);
        }
    }
}

static inline void vertical_row(const uint8_t *src, uint8_t *dst, uint32_t gm_w, uint32_t gm_h,
                                uint32_t y)
{
    {
        const uint8_t *r0 = src + (size_t)(y > 0u ? y - 1u : 0u) * gm_w;
        const uint8_t *r1 = src + (size_t)y * gm_w;
        const uint8_t *r2 = src + (size_t)(y + 1u < gm_h ? y + 1u : gm_h - 1u) * gm_w;
        uint8_t *drow = dst + (size_t)y * gm_w;
        uint32_t x = 0u;
#ifdef __ARM_NEON
        for (; x + 16u <= gm_w; x += 16u) {
            uint8x16_t a = vld1q_u8(r0 + x);
            uint8x16_t b = vld1q_u8(r1 + x);
            uint8x16_t c = vld1q_u8(r2 + x);
            vst1q_u8(drow + x, vrhaddq_u8(vrhaddq_u8(a, c), b));
        }
#endif
        for (; x < gm_w; ++x) {
            drow[x] = (uint8_t)(((uint32_t)r0[x] + (uint32_t)r1[x] * 2u + (uint32_t)r2[x] + 2u) >> 2);
        }
    }
}

void uhdr_hires_build_yuyv_with_strength(uint16_t *hdr_u16, uint8_t *yuv_inout,
                                        uint32_t gm_w, uint32_t gm_h,
                                        uint32_t white_minus_black, enum fpl_hdr_strength strength,
                                        uhdr_metadata_t *out_meta)
{
    if (!hdr_u16 || !yuv_inout || !out_meta || gm_w < 4u || gm_h < 4u || white_minus_black == 0u)
        return;

    static const struct {
        float k, scale, ceiling_ev;
    } strengths[FPL_HDR_STRENGTH_COUNT] = {
        [FPL_HDR_STRENGTH_MILD] = {0.80f, 1.00f, 2.60f},
        [FPL_HDR_STRENGTH_BRIGHT] = {1.20f, 1.50f, 3.30f},
        [FPL_HDR_STRENGTH_STRONG] = {1.50f, 2.00f, 4.00f},
    };
    if ((unsigned)strength >= FPL_HDR_STRENGTH_COUNT)
        strength = FPL_HDR_STRENGTH_MILD;
    const float ceiling_ev = strengths[strength].ceiling_ev;
    const size_t n = (size_t)gm_w * (size_t)gm_h;

    uint16_t eotf_q14[256];
    for (unsigned i = 0u; i < 256u; ++i)
        eotf_q14[i] = (uint16_t)(UHDR_SRGB_EOTF_LUT[i] * 16384.0f + 0.5f);

    uint8_t l2_lut[256];
    uhdr_memcpy(l2_lut, UHDR_LOG2_FRAC_Q8, sizeof(l2_lut));

    /* Smoothstep weight [0..256] across SDR linear [0.18..0.50] ([2949..8192] in Q14) */
    uint16_t smooth_q8[48];
    for (unsigned i = 0u; i < 48u; ++i) {
        float t = uhdr_clampf(((float)i + 0.5f) * 128.0f / 5243.0f, 0.0f, 1.0f);
        smooth_q8[i] = (uint16_t)(t * t * (3.0f - 2.0f * t) * 256.0f + 0.5f);
    }

    /* Pass 1: Subsampled midtone anchoring + BF APL cap (~8K-16K samples, < 1 ms). */
    size_t step = n > 16384u ? (n >> 13) : 2u;
    step &= ~(size_t)1u;
    if (step < 2u) step = 2u;

    uint32_t apl_total = 0u, apl_bright = 0u, apl_clip = 0u;
    uint32_t anc_hist[64];
    uhdr_memset(anc_hist, 0, sizeof(anc_hist));
    uint32_t anc_total = 0u;
    const float inv_wmb = 1.0f / (float)white_minus_black;
    const float eps = 1.0f / 64.0f;

    for (size_t i = 0u; i < n; i += step) {
        const uint8_t *p = yuv_inout + i * 2u;
        int32_t d = (int32_t)p[1] - 128;
        int32_t e = (int32_t)p[3] - 128;
        int32_t ro = (359 * e + 128) >> 8;
        int32_t go = -((88 * d + 183 * e + 128) >> 8);
        int32_t bo = (454 * d + 128) >> 8;
        uint32_t sq = ycbcr_q14_hluma(eotf_q14, (int32_t)p[0], ro, go, bo);
        apl_total++;
        if (sq > 2916u) {
            apl_bright++;
            if (sq > 13877u)
                apl_clip++;
        }
        if (sq >= 1966u && sq <= 8192u && hdr_u16[i] > 0u) {
            float h_lin = (float)hdr_u16[i] * inv_wmb;
            float s_lin = (float)sq * (1.0f / 16384.0f);
            float ev = uhdr_fast_log2f(h_lin / s_lin);
            int32_t bin = (int32_t)((ev + 8.0f) * 4.0f);
            if (bin < 0) bin = 0;
            if (bin > 63) bin = 63;
            anc_hist[bin]++;
            anc_total++;
        }
    }

    float apl_cap = ceiling_ev;
    if (apl_total > 0u && apl_bright > 0u) {
        float pf = (float)apl_bright / (float)apl_total;
        float qf = (float)apl_clip / (float)apl_bright;
        float omp1 = 2.0f - pf;
        apl_cap = uhdr_clampf(strengths[strength].k * (omp1 * omp1 - 2.0f * qf),
                             0.50f, ceiling_ev);
    }

    float anchor = 1.0f;
    if (anc_total < 64u) {
        uhdr_memset(anc_hist, 0, sizeof(anc_hist));
        anc_total = 0u;
        for (size_t i = 0u; i < n; i += step) {
            const uint8_t *p = yuv_inout + i * 2u;
            int32_t d = (int32_t)p[1] - 128;
            int32_t e = (int32_t)p[3] - 128;
            int32_t ro = (359 * e + 128) >> 8;
            int32_t go = -((88 * d + 183 * e + 128) >> 8);
            int32_t bo = (454 * d + 128) >> 8;
            uint32_t sq = ycbcr_q14_hluma(eotf_q14, (int32_t)p[0], ro, go, bo);
            if (sq >= 655u && sq <= 11796u && hdr_u16[i] > 0u) {
                float ev = uhdr_fast_log2f(((float)hdr_u16[i] * inv_wmb) /
                                           ((float)sq * (1.0f / 16384.0f)));
                int32_t bin = (int32_t)((ev + 8.0f) * 4.0f);
                if (bin < 0) bin = 0;
                if (bin > 63) bin = 63;
                anc_hist[bin]++;
                anc_total++;
            }
        }
    }
    if (anc_total >= 16u) {
        uint32_t half = anc_total >> 1;
        uint32_t acc = 0u;
        int32_t med_bin = 32;
        for (int32_t b = 0; b < 64; ++b) {
            acc += anc_hist[b];
            if (acc >= half) {
                med_bin = b;
                break;
            }
        }
        float med_ev = ((float)med_bin + 0.5f) * 0.25f - 8.0f;
        float sum_ev = 0.0f;
        uint32_t cnt = 0u;
        for (size_t i = 0u; i < n; i += step) {
            const uint8_t *p = yuv_inout + i * 2u;
            int32_t d = (int32_t)p[1] - 128;
            int32_t e = (int32_t)p[3] - 128;
            int32_t ro = (359 * e + 128) >> 8;
            int32_t go = -((88 * d + 183 * e + 128) >> 8);
            int32_t bo = (454 * d + 128) >> 8;
            uint32_t sq = ycbcr_q14_hluma(eotf_q14, (int32_t)p[0], ro, go, bo);
            if (sq >= 655u && sq <= 11796u && hdr_u16[i] > 0u) {
                float ev = uhdr_fast_log2f(((float)hdr_u16[i] * inv_wmb) /
                                           ((float)sq * (1.0f / 16384.0f)));
                float diff = ev - med_ev;
                if (diff >= -0.5f && diff <= 0.5f) {
                    sum_ev += ev;
                    cnt++;
                }
            }
        }
        anchor = uhdr_fast_exp2f(cnt >= 8u ? (sum_ev / (float)cnt) : med_ev);
        if (anchor < 1e-4f)
            anchor = 1.0f;
    }

    const float scale_f = (16384.0f * inv_wmb) / anchor;
    const uint32_t scale_q16 = (uint32_t)uhdr_clampf(scale_f * 65536.0f + 0.5f, 1.0f, 16777216.0f);

    /* Pass 2: Fused NEON shadow-skip + fixed-point log2 gain + 256-bin [0..4.0 EV] histogram.
     * Writes 6-bit-fractional EV bin (ev_q6 in 0..255) in-place into lower half of hdr_u16. */
    uint8_t *ev_u8 = (uint8_t *)hdr_u16;
    uint8_t *tmp_u8 = ev_u8 + n;
    uint32_t hist[256];
    uhdr_memset(hist, 0, sizeof(hist));

    size_t idx = 0u;
#ifdef __ARM_NEON
    const uint8x16_t v128 = vdupq_n_u8(128u);
    const uint8x16_t v116 = vdupq_n_u8(116u);
    const uint8x16_t vzero = vdupq_n_u8(0u);
    for (; idx + 16u <= n; idx += 16u) {
        uint8x16x2_t yuv = vld2q_u8(yuv_inout + idx * 2u);
        uint8x16_t uv_abs = vabdq_u8(yuv.val[1], v128);
        uint8x16_t uv_max = vmaxq_u8(uv_abs, vrev16q_u8(uv_abs));
        uint8x16_t bound = vqaddq_u8(yuv.val[0], vqaddq_u8(uv_max, uv_max));
        uint8x16_t dark = vcleq_u8(bound, v116);
        uint64x2_t d64 = vreinterpretq_u64_u8(dark);
        if ((vgetq_lane_u64(d64, 0) & vgetq_lane_u64(d64, 1)) == ~0ULL) {
            vst1q_u8(ev_u8 + idx, vzero);

            continue;
        }
        int16x8_t d = vreinterpretq_s16_u16(
            vsubl_u8(vget_low_u8(vuzpq_u8(yuv.val[1], yuv.val[1]).val[0]), vdup_n_u8(128)));
        int16x8_t e = vreinterpretq_s16_u16(
            vsubl_u8(vget_low_u8(vuzpq_u8(yuv.val[1], yuv.val[1]).val[1]), vdup_n_u8(128)));
        uint8_t red[16], green[16], blue[16];
        uint8x8x2_t yy = vuzp_u8(vget_low_u8(yuv.val[0]), vget_high_u8(yuv.val[0]));
        int16x8_t y0 = vreinterpretq_s16_u16(vmovl_u8(yy.val[0]));
        int16x8_t y1 = vreinterpretq_s16_u16(vmovl_u8(yy.val[1]));
        int16x4_t ul = vget_low_s16(d), uh = vget_high_s16(d);
        int16x4_t vl = vget_low_s16(e), vh = vget_high_s16(e);
        int16x8_t ro =
            vcombine_s16(vrshrn_n_s32(vmull_n_s16(vl, 359), 8), vrshrn_n_s32(vmull_n_s16(vh, 359), 8));
        int16x8_t go =
            vnegq_s16(vcombine_s16(vrshrn_n_s32(vmlal_n_s16(vmull_n_s16(ul, 88), vl, 183), 8),
                                   vrshrn_n_s32(vmlal_n_s16(vmull_n_s16(uh, 88), vh, 183), 8)));
        int16x8_t bo =
            vcombine_s16(vrshrn_n_s32(vmull_n_s16(ul, 454), 8), vrshrn_n_s32(vmull_n_s16(uh, 454), 8));
        store_rgb_channel(red, y0, y1, ro);
        store_rgb_channel(green, y0, y1, go);
        store_rgb_channel(blue, y0, y1, bo);
        for (unsigned k = 0; k < 16; k++) {
            unsigned r = red[k], g = green[k], b = blue[k];
            unsigned mx = r > g ? r : g;
            if (b > mx)
                mx = b;
            uint8_t bin = 0;
            if (mx > 116) {
                unsigned l = (54u * eotf_q14[r] + 183u * eotf_q14[g] + 19u * eotf_q14[b]) >> 8;
                unsigned sq = (218u * l + 38u * eotf_q14[mx]) >> 8;
                bin = gain_from_linear(sq, l2_lut, smooth_q8, hdr_u16[idx + k], scale_q16);
            }
            ev_u8[idx + k] = bin;
            if (bin)
                hist[bin]++;
        }
    }
#endif
    for (; idx + 1u < n; idx += 2u) {
        const uint8_t *p = yuv_inout + idx * 2u;
        int32_t y0 = (int32_t)p[0];
        int32_t y1 = (int32_t)p[2];
        int32_t d = (int32_t)p[1] - 128;
        int32_t e = (int32_t)p[3] - 128;
        int32_t ro = (359 * e + 128) >> 8;
        int32_t go = -((88 * d + 183 * e + 128) >> 8);
        int32_t bo = (454 * d + 128) >> 8;
        int32_t max_off = ro > go ? ro : go;
        if (bo > max_off) max_off = bo;
        if (0 > max_off) max_off = 0;

        if (y0 + max_off <= 116 && y1 + max_off <= 116) {
            ev_u8[idx] = 0u;
            ev_u8[idx + 1u] = 0u;

            continue;
        }

        uint8_t b0 = (y0 + max_off <= 116)
                     ? 0u
                     : hires_eval_bright_px(eotf_q14, l2_lut, smooth_q8,
                                            y0, ro, go, bo, hdr_u16[idx], scale_q16);
        ev_u8[idx] = b0;
        if(b0)hist[b0]++;

        uint8_t b1 = (y1 + max_off <= 116)
                     ? 0u
                     : hires_eval_bright_px(eotf_q14, l2_lut, smooth_q8,
                                            y1, ro, go, bo, hdr_u16[idx + 1u], scale_q16);
        ev_u8[idx + 1u] = b1;
        if(b1)hist[b1]++;
    }
    if (idx < n) {
        const uint8_t *p = yuv_inout + idx * 2u;
        int32_t d = (int32_t)p[1] - 128;
        int32_t e = (int32_t)p[3] - 128;
        int32_t ro = (359 * e + 128) >> 8;
        int32_t go = -((88 * d + 183 * e + 128) >> 8);
        int32_t bo = (454 * d + 128) >> 8;
        uint8_t b = hires_eval_bright_px(eotf_q14, l2_lut, smooth_q8,
                                         (int32_t)p[0], ro, go, bo, hdr_u16[idx], scale_q16);
        ev_u8[idx] = b;
        if(b)hist[b]++;
    }

    // Reconstruct the dominant zero bin without a serial read/modify/write.
    hist[0]=(uint32_t)n;
    for(unsigned b=1;b<256;b++)hist[0]-=hist[b];
    /* Pass 3: Adaptive 99.9th-percentile gain_max, fused NEON Q8 quantize,
     * 5x5 binomial smooth (two 3x3 separable passes), and neutral-chroma YUYV422 output. */
    uint32_t target_cnt = (uint32_t)(n - (n / 1000u));
    if (target_cnt >= n) target_cnt = (uint32_t)(n - 1u);
    uint32_t cum = 0u;
    int32_t p_bin = 255;
    for (int32_t b = 0; b < 256; ++b) {
        cum += hist[b];
        if (cum >= target_cnt) {
            p_bin = b;
            break;
        }
    }
    uint32_t m_cap = (p_bin < 32) ? 32u : ((p_bin > 255) ? 255u : (uint32_t)p_bin);
    uint16_t q_mul_q8 = (uint16_t)((255u * 256u + (m_cap >> 1)) / m_cap);
    float gain_max = (float)m_cap * (1.0f / 64.0f);

    /* Pass 3a: Fused Q8 quantize + horizontal [1, 2, 1]/4 smooth (ev_u8 -> tmp_u8) */
#ifdef __ARM_NEON
    const uint8x16_t v_cap = vdupq_n_u8((uint8_t)m_cap);
    const uint16x8_t v_mul = vdupq_n_u16(q_mul_q8);
#endif
    // Reuse a row only after its last consumer. Drain three delayed rows.
    for (uint32_t y = 0; y < gm_h + 3; y++) {
        if (y < gm_h) {
            const uint8_t *src = ev_u8 + (size_t)y * gm_w;
            uint8_t *dst = tmp_u8 + (size_t)y * gm_w;
            uint32_t x = 0u;
#ifdef __ARM_NEON
            if (gm_w >= 32u) {
                uint8x16_t cur_q = neon_quant_u8(vld1q_u8(src), v_cap, v_mul);
                uint8x16_t prev_q = vdupq_lane_u8(vget_low_u8(cur_q), 0);
                for (; x + 32u <= gm_w; x += 16u) {
                    uint8x16_t next_q = neon_quant_u8(vld1q_u8(src + x + 16u), v_cap, v_mul);
                    uint8x16_t left = vextq_u8(prev_q, cur_q, 15);
                    uint8x16_t right = vextq_u8(cur_q, next_q, 1);
                    vst1q_u8(dst + x, vrhaddq_u8(vrhaddq_u8(left, right), cur_q));
                    prev_q = cur_q;
                    cur_q = next_q;
                }
                if (x + 16u == gm_w) {
                    uint8x16_t next_q = vdupq_lane_u8(vget_high_u8(cur_q), 7);
                    uint8x16_t left = vextq_u8(prev_q, cur_q, 15);
                    uint8x16_t right = vextq_u8(cur_q, next_q, 1);
                    vst1q_u8(dst + x, vrhaddq_u8(vrhaddq_u8(left, right), cur_q));
                    x += 16u;
                }
            }
#endif
            for (; x < gm_w; ++x) {
                uint32_t xm = (x > 0u) ? (x - 1u) : 0u;
                uint32_t xp = (x + 1u < gm_w) ? (x + 1u) : (gm_w - 1u);
                uint32_t qm = scalar_quant_u8(src[xm], m_cap, q_mul_q8);
                uint32_t qc = scalar_quant_u8(src[x], m_cap, q_mul_q8);
                uint32_t qp = scalar_quant_u8(src[xp], m_cap, q_mul_q8);
                dst[x] = (uint8_t)((qm + qc * 2u + qp + 2u) >> 2);
            }
        }
        if (y >= 1 && y <= gm_h)
            vertical_row(tmp_u8, ev_u8, gm_w, gm_h, y - 1);
        if (y >= 2 && y <= gm_h + 1) {
            size_t off = (size_t)(y - 2) * gm_w;
            hires_horiz_smooth_u8(ev_u8 + off, tmp_u8 + off, gm_w, 1);
        }
        if (y >= 3)
            vertical_row(tmp_u8, ev_u8, gm_w, gm_h, y - 3);
    }
    size_t pixel = 0;
#ifdef __ARM_NEON
    for (; pixel + 16 <= n; pixel += 16) {
        uint8x16x2_t yuv;
        yuv.val[0] = vld1q_u8(ev_u8 + pixel);
        yuv.val[1] = vdupq_n_u8(128);
        vst2q_u8(yuv_inout + 2 * pixel, yuv);
    }
#endif
    for (; pixel < n; pixel++) {
        yuv_inout[2 * pixel] = ev_u8[pixel];
        yuv_inout[2 * pixel + 1] = 128;
    }
    const float scaled_gain = gain_max * strengths[strength].scale;
    float out_max = scaled_gain < apl_cap ? scaled_gain : apl_cap;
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

void uhdr_hires_build_yuyv_inplace(uint16_t *hdr_u16, uint8_t *yuv_inout,
                                   uint32_t gm_w, uint32_t gm_h, uint32_t white_minus_black,
                                   uhdr_metadata_t *out_meta)
{
    uhdr_hires_build_yuyv_with_strength(hdr_u16, yuv_inout, gm_w, gm_h, white_minus_black,
                                       FPL_HDR_STRENGTH_MILD, out_meta);
}
