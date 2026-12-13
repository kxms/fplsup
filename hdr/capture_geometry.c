#include "capture_geometry.h"

#include <stddef.h>

static bool rectangle(uint32_t w, uint32_t h, uint32_t x, uint32_t y,
                       uint32_t cw, uint32_t ch)
{
    return w && h && cw && ch && x < w && y < h && cw <= w - x && ch <= h - y;
}

bool fpl_hdr_capture_geometry_valid(const struct fpl_hdr_capture_geometry *g)
{
    return g && g->raw_width <= 12000u && g->raw_height <= 9000u &&
           rectangle(g->raw_width, g->raw_height, g->source_x, g->source_y,
                       g->source_width, g->source_height) &&
           !(g->source_x & 1u) && !(g->source_y & 1u) &&
           g->yuv_width <= 12000u && g->yuv_height <= 9000u &&
           rectangle(g->yuv_width, g->yuv_height, g->jpeg_x, g->jpeg_y,
                       g->jpeg_width, g->jpeg_height) &&
           g->crop_percent >= 100u && g->crop_percent <= 300u;
}

static uint32_t half(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t word(const uint8_t *p)
{
    return half(p) | half(p + 2u) << 16;
}

static bool native_window(struct fpl_hdr_capture_geometry *g,
                          const uint8_t *r, uint32_t bytes,
                          uint32_t nx, uint32_t ny, uint32_t nw, uint32_t nh)
{
    if (!g || !r || bytes < 0xb8u)
        return false;
    const uint32_t rw = half(r + 0x30u), rh = half(r + 0x32u);
    const uint32_t yw = half(r + 0x2cu), yh = half(r + 0x2eu);
    /* The native helper resolves zero to 16/14 in r10/r11; it does not write
     * those defaults back into the private request. Match that exact branch. */
    const uint32_t mx = half(r + 0x3cu) ? half(r + 0x3cu) : 16u;
    const uint32_t my = half(r + 0x3eu) ? half(r + 0x3eu) : 14u;
    const uint32_t aw = half(r + 0x46u) ? half(r + 0x46u) : rw;
    const uint32_t ah = half(r + 0x48u) ? half(r + 0x48u) : rh;
    const uint32_t row_log = half(r + 0x7cu);
    if (!rw || !rh || rw > 12000u || rh > 9000u || row_log > 2u ||
        mx > 32u || my > 32u || aw > rw || ah > rh ||
        aw <= mx || (ah >> row_log) <= my)
        return false;
    const uint32_t full_w = aw - mx;
    const uint32_t full_h = ((ah >> row_log) - my) << row_log;
    const uint32_t bx = half(r + 0x4au), by = half(r + 0x4cu);
    if (nx < bx || ny < by || nw > full_w || nh > (full_h >> row_log) ||
        full_w > rw || full_h > rh)
        return false;
    const uint32_t x = ((rw - full_w) / 2u & ~1u) + nx - bx;
    const uint32_t y = ((rh - full_h) / 2u & ~1u) + ny - by;
    return fpl_hdr_capture_geometry_bind(g, rw, rh, x, y, nw, nh << row_log,
                                         yw, yh, half(r + 0x64u));
}

bool fpl_hdr_capture_geometry_native(struct fpl_hdr_capture_geometry *g,
                                     const uint8_t *r, uint32_t bytes)
{
    if (!r || bytes < 0xb8u)
        return false;
    return native_window(g, r, bytes, word(r + 0xa8u), word(r + 0xacu),
                          word(r + 0xb0u), word(r + 0xb4u));
}

bool fpl_hdr_capture_geometry_special(struct fpl_hdr_capture_geometry *g,
                                      const uint8_t *r, uint32_t bytes,
                                      const uint8_t *e, uint32_t engine_bytes,
                                      const uint32_t s[6], uint32_t strip)
{
    if (!g || !r || !e || !s || bytes < 0xb8u || engine_bytes < 0x1e0u || strip != 0u)
        return false;
    /* Exact supported still profiles: the smaller JPEG may be resampled
     * from full RAW in DNG+H. Output size never substitutes for RAW size. */
    const uint32_t rw = half(r + 0x30u), rh = half(r + 0x32u);
    const uint32_t yw = half(r + 0x2cu), yh = half(r + 0x2eu);
    const uint32_t aw = half(r + 0x46u), ah = half(r + 0x48u);
    const uint32_t bx = half(r + 0x4au), by = half(r + 0x4cu);
    const uint32_t percent = half(r + 0x64u), format = word(r + 0x8cu);
    const bool supported =
        (rw == 6256u && rh == 4160u && yw == 6240u && yh == 4144u) ||
        (rw == 9536u && rh == 6344u &&
         ((yw == 9520u && yh == 6328u) || (yw == 6240u && yh == 4144u)));
    const uint32_t mx = half(r + 0x3cu) ? half(r + 0x3cu) : 16u;
    const uint32_t my = half(r + 0x3eu) ? half(r + 0x3eu) : 14u;
    /* C04273e0 builds the active rectangle through C02dedc8 BEFORE adding
     * filter margins. Nominal 3:2 pixel profiles do not have identical exact
     * ratios: full RAW -> 6240x4144 trims 6328 valid rows to 6322, centered.
     * Derive that native aspect fit rather than assuming ah == rh - 2.
     * The exact supported profiles above keep their full valid width; the
     * native helper's early integer-equality returns must be preserved. */
    const uint32_t valid_w = rw >= 16u ? rw - 16u : 0u;
    const uint32_t valid_h = rh >= 16u ? rh - 16u : 0u;
    uint32_t fitted_h = valid_h;
    if (supported && yw && yh &&
        (uint64_t)valid_w * yh / yw != valid_h &&
        (uint64_t)valid_h * yw / yh != valid_w &&
        (uint64_t)valid_w * yh < (uint64_t)valid_h * yw)
        fitted_h = (uint32_t)((uint64_t)valid_w * yh / yw);
    const uint32_t expected_ah = fitted_h + 14u;
    if (!supported || percent < 100u || percent > 300u || format > 1u ||
        half(r + 0x7cu) != 0u || aw != rw || ah != expected_ah || bx > rw || by > rh ||
        !(word(r + 0x90u) & 0x10u) || (word(r + 0x90u) & 0x4000u) ||
        mx != 16u || my != 14u ||
        word(e + 0x194u) != 0x40000000u + ((word(r) & 0x3fffffffu) << 2) ||
        half(e + 0x18cu) != percent || word(e + 0x1dcu) != strip + 1u ||
        word(e + 0x1acu) != rw || word(e + 0x1b0u) != rh ||
        word(e + 0x1b4u) != aw || word(e + 0x1b8u) != ah ||
        word(e + 0x1bcu) != bx || word(e + 0x1c0u) != by ||
        word(e + 0x1c8u) != format ||
        e[0x1ccu] != half(r + 0x3cu) || e[0x1cdu] != half(r + 0x3eu) ||
        s[0] != rw - mx || s[1] != rh - my)
        return false;
    /* Audit 0xc0163baa..0xc0163c54: round extents, center from the unaligned
     * width, add native offsets, then align x to 4 and width to 2. This is
     * validation only. Publish the actual native s[] values, never replace
     * a mismatch with this expected rectangle or apply the zoom twice. */
    const uint32_t cw = ((aw - mx) * 100u + percent / 2u) / percent;
    const uint32_t ch = ((ah - my) * 100u + percent / 2u) / percent;
    const uint32_t nx = (((aw - mx - cw) / 4u * 2u + bx) + 3u) & ~3u;
    const uint32_t ny = (ah - my - ch) / 4u * 2u + by;
    if (s[2] != ((cw + 1u) & ~1u) || s[3] != ch || s[4] != nx || s[5] != ny)
        return false;
    return native_window(g, r, bytes, s[4], s[5], s[2], s[3]);
}

bool fpl_hdr_capture_geometry_bind(struct fpl_hdr_capture_geometry *g,
                                  uint32_t rw, uint32_t rh, uint32_t x, uint32_t y,
                                  uint32_t w, uint32_t h, uint32_t yw, uint32_t yh,
                                  uint32_t percent)
{
    struct fpl_hdr_capture_geometry candidate = {rw, rh, x, y, w, h, yw, yh, 0u, 0u, yw, yh, percent};
    if (!g || !fpl_hdr_capture_geometry_valid(&candidate))
        return false;
    *g = candidate;
    return true;
}

bool fpl_hdr_capture_geometry_encoder(struct fpl_hdr_capture_geometry *g,
                                     uint32_t yw, uint32_t yh, uint32_t x, uint32_t y,
                                     uint32_t w, uint32_t h)
{
    if (!g || g->yuv_width != yw || g->yuv_height != yh)
        return false;
    struct fpl_hdr_capture_geometry candidate = *g;
    candidate.jpeg_x = x;
    candidate.jpeg_y = y;
    candidate.jpeg_width = w;
    candidate.jpeg_height = h;
    if (!fpl_hdr_capture_geometry_valid(&candidate))
        return false;
    *g = candidate;
    return true;
}

#ifndef __arm__
bool fpl_hdr_capture_geometry_pixel_q16(const struct fpl_hdr_capture_geometry *g,
                                       uint32_t x, uint32_t y,
                                       uint32_t *raw_x, uint32_t *raw_y)
{
    if (!raw_x || !raw_y || !fpl_hdr_capture_geometry_valid(g) ||
        x >= g->jpeg_width || y >= g->jpeg_height)
        return false;
    /* crop_percent is diagnostic. The source window is already cropped by
     * the native calculation; multiplying or dividing by it again is wrong. */
    const uint64_t sx = ((uint64_t)(2u * (x + g->jpeg_x) + 1u) * g->source_width << 15) /
                        g->yuv_width;
    const uint64_t sy = ((uint64_t)(2u * (y + g->jpeg_y) + 1u) * g->source_height << 15) /
                        g->yuv_height;
    *raw_x = (g->source_x << 16) + (uint32_t)sx;
    *raw_y = (g->source_y << 16) + (uint32_t)sy;
    return true;
}
#endif
