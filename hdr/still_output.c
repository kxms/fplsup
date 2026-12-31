#include "still_output.h"

static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t weight)
{
    return (a * (256u - weight) + b * weight + 128u) >> 8;
}

static inline uint32_t bilinear(uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                                uint32_t wx, uint32_t wy)
{
    return mix(mix(a, b, wx), mix(c, d, wx), wy);
}

static bool valid_axis(uint32_t grid, uint32_t count, uint32_t origin, uint32_t step)
{
    return count && count <= grid && step && origin >= step / 2u && origin < (grid << 16) &&
           (count == 1u || step <= ((grid << 16) - 1u - origin) / (count - 1u));
}

static inline uint32_t center(uint32_t edge)
{
    return edge > 32768u ? edge - 32768u : 0u;
}

bool fpl_hdr_crop_grids(const struct fpl_hdr_output *p, uint16_t *linear,
                        uint8_t *yuyv, uint32_t capacity)
{
    if (!p || !linear || !yuyv || (void *)linear == (void *)yuyv ||
        p->grid_w < 32u || p->grid_h < 32u || p->grid_w > 2384u || p->grid_h > 1584u ||
        (p->dx < 65536u && p->map_w != 16u) || (p->dy < 65536u && p->map_h != 8u) ||
        (p->grid_w | p->map_w) & 15u || (p->grid_h | p->map_h) & 7u ||
        p->grid_w * p->grid_h > capacity ||
        !valid_axis(p->grid_w, p->map_w, p->x0, p->dx) ||
        !valid_axis(p->grid_h, p->map_h, p->y0, p->dy))
        return false;
    if (p->map_w == p->grid_w && p->map_h == p->grid_h &&
        p->x0 == 32768u && p->y0 == 32768u && p->dx == 65536u && p->dy == 65536u)
        return true;

    /* Increasing indices, grid stride >= packed stride. Load a complete
     * pair before overwriting either sample, including the shared chroma. */
    const uint32_t stride = p->grid_w;
    /* Sub-MCU windows can expand. Stage a narrow row on the stack. For
     * the top eight rows, when the input lies in rows 0..16, write the
     * result in the last eight rows first. The grid has at least 32 rows. */
    const bool narrow = p->dx < 65536u;
    uint16_t row_light[16];
    uint8_t row_yuyv[32];
    const uint32_t tail = p->dy < 65536u && p->y0 < (9u << 16)
        ? (p->grid_h - 8u) * stride : 0u;
    for (uint32_t row = 0; row < p->map_h; ++row) {
        const uint32_t dst = tail + row * p->map_w;
        uint16_t *out_linear = narrow ? row_light : linear + dst;
        uint8_t *out_yuyv = narrow ? row_yuyv : yuyv + 2u * dst;
        const uint32_t v = center(p->y0 + row * p->dy);
        const uint32_t top = (v >> 16) * stride, wy = (v >> 8) & 255u;
        const uint32_t down = (v >> 16) + 1u < p->grid_h ? stride : 0u;
        for (uint32_t x = 0, u = p->x0; x < p->map_w; x += 2, u += 2u * p->dx) {
            uint16_t light[2];
            uint8_t luma[2], chroma[2];
            for (unsigned k = 0; k < 2u; ++k) {
                const uint32_t q = center(u + k * p->dx), sx = q >> 16, wx = (q >> 8) & 255u;
                const uint32_t a = top + sx, b = a + (sx + 1u < stride);
                light[k] = bilinear(linear[a], linear[b], linear[a+down], linear[b+down], wx, wy);
                luma[k] = bilinear(yuyv[2*a], yuyv[2*b], yuyv[2*(a+down)], yuyv[2*(b+down)], wx, wy);
            }
            /* The Cb/Cr sample lies midway between the two luma centers. */
            const uint32_t q = center((u + p->dx / 2u) / 2u);
            const uint32_t pair = q >> 16, wx = (q >> 8) & 255u;
            const uint32_t left = top * 2u + 4u * pair;
            const uint32_t right = left + (pair + 1u < stride / 2u ? 4u : 0u);
            for (unsigned k = 0; k < 2u; ++k) {
                const uint32_t a = left + 2*k + 1, b = right + 2*k + 1;
                chroma[k] = bilinear(yuyv[a], yuyv[b], yuyv[a+2*down], yuyv[b+2*down], wx, wy);
            }
            for (unsigned k = 0; k < 2u; ++k) {
                out_linear[x+k] = light[k];
                out_yuyv[2*(x+k)] = luma[k];
                out_yuyv[2*(x+k)+1] = chroma[k];
            }
        }
        if (narrow) {
            for (unsigned i = 0; i < 16; ++i) linear[dst+i] = row_light[i];
            for (unsigned i = 0; i < 32; ++i) yuyv[2*dst+i] = row_yuyv[i];
        }
    }
    if (tail) {
        const uint32_t n = p->map_w * p->map_h;
        for (uint32_t i = 0; i < n; ++i) linear[i] = linear[tail+i];
        for (uint32_t i = 0; i < 2*n; ++i) yuyv[i] = yuyv[2*tail+i];
    }
    return true;
}
