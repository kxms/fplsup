#include "fused_bayer.h"
// Each lane holds one black-subtracted Bayer pixel.
static inline unsigned unpack(const uint8_t *p, unsigned shift, unsigned fmt)
{
    unsigned lanes;
    if (fmt == 2) {
        __builtin_memcpy(&lanes, p, 4);
    } else {
        unsigned q;
        if (fmt == 1) {
            __builtin_memcpy(&q, p, 4);
            q = __builtin_bswap32(q) >> shift;
            lanes = ((q & 0xfffc000u) << 2) | (q & 16383);
        } else {
            q = ((unsigned)p[0] << 16) | (p[1] << 8) | p[2];
            lanes = ((q & 0xfff000) << 4) | (q & 4095);
        }
    }
    unsigned black = fmt ? 512 : 128;
#ifdef __arm__
    unsigned result;
    __asm__("uqsub16 %0,%1,%2" : "=r"(result) : "r"(lanes), "r"(black * 65537u));
    return result;
#else
    unsigned hi = lanes >> 16, lo = lanes & 65535;
    return ((hi > black ? hi - black : 0) << 16) | (lo > black ? lo - black : 0);
#endif
}
static inline unsigned offset(unsigned x, unsigned fmt)
{
    return fmt == 1 ? (x * 7) >> 2 : fmt == 0 ? (x * 3) >> 1 : x * 2;
}
static inline unsigned quad(const uint8_t *p, unsigned stride, unsigned x, unsigned fmt)
{
    p += offset(x, fmt);
    unsigned shift = ((x & 2) ^ 2) << 1;
    unsigned a = unpack(p, shift, fmt), b = unpack(p + stride, shift, fmt);
    if (fmt == 2)
        return ((a >> 16) + (b >> 16) + (a & 65535) + (b & 65535) + 2) >> 2;
    unsigned ab = a + b;
    return ((ab >> 16) + (ab & 65535) + 2) >> 2;
}
static inline int bound(int q, int lo, int hi)
{
    int v = (q >> 16) & ~1;
    return v < lo ? lo : v > hi ? hi : v;
}
static inline __attribute__((always_inline)) void grid(const struct fused_args *a, const float *k,
                                                       unsigned fmt)
{
    unsigned w = a->w, h = a->h, rw = a->rw, rh = a->rh;
    unsigned stride = rw * (6 + fmt) / 4;
    int xl = (a->ox + 1) & ~1u, xh = (a->ox + a->sw - 2) & ~1u;
    int yl = (a->oy + 1) & ~1u, yh = (a->oy + a->sh - 2) & ~1u;
    float cx = rw * .5f, cy = rh * .5f, scale = 256.f / (cx * cx + cy * cy);
    float sx = (float)a->sw / w, sy = (float)a->sh / h;
    for (unsigned y = 0; y < h; y++) {
        float dy = a->oy + (y + .5f) * sy - cy;
        int px = 0, py = 0;
        uint16_t *out = a->dst + y * w;
        // Inverse radial map at block boundaries, Q16 coordinates inside.
        for (unsigned x = 0; x <= w; x += 8) {
            float dx = a->ox + (x + .5f) * sx - cx;
            float r = __builtin_sqrtf((dx * dx + dy * dy) * scale);
            if (r > 16)
                r = 16;
            unsigned i = r < 16 ? (unsigned)r : 15;
            float f = k[i] + (r - i) * (k[i + 1] - k[i]);
            int nx = (int)((cx + dx * f) * 65536.f), ny = (int)((cy + dy * f) * 65536.f);
            if (x) {
                int u = (nx - px) >> 3, v = (ny - py) >> 3;
                // Fetch the first quad of the following block while decoding this one.
                const uint8_t *next =
                    a->raw + bound(ny, yl, yh) * stride + offset(bound(nx, xl, xh), fmt);
                __builtin_prefetch(next, 0, 1);
                __builtin_prefetch(next + stride, 0, 1);
                for (unsigned j = 0; j < 8; j++, px += u, py += v) {
                    unsigned rx = bound(px, xl, xh), ry = bound(py, yl, yh);
                    const uint8_t *p = a->raw + ry * stride;
                    *out++ = quad(p, stride, rx, fmt);
                }
            }
            px = nx;
            py = ny;
        }
    }
}
uint32_t hdr_fused(void *ctx)
{
    const struct fused_args *a = ctx;
    if (!a || !a->raw || !a->dst || !a->table || a->fmt > 2)
        return 0;
    unsigned w = a->w, h = a->h, rw = a->rw, rh = a->rh;
    if (!w || !h || (w & 7) || rw > 9536 || rh > 6344 || (rw & 3) || a->sw < 4 || a->sh < 4 ||
        a->sw > rw || a->sh > rh || a->ox > rw - a->sw || a->oy > rh - a->sh || w > a->sw || h > a->sh)
        return 0;
    if (a->table[0] != 0x1fff0800)
        return 0;
    float k[17];
    for (unsigned i = 0; i < 24; i++) {
        unsigned v = (a->table[1 + i / 2] >> (16 * (i & 1))) & 65535;
        if (v < 24576 || v > 40960)
            return 0;
        if (i && i <= 17)
            k[i - 1] = v * (1.f / 32768);
    }
    // Specialize before entering the grid, not once per sample.
    if (a->fmt == 1)
        grid(a, k, 1);
    else if (!a->fmt)
        grid(a, k, 0);
    else
        grid(a, k, 2);
    return 1;
}
