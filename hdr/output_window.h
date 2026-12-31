#ifndef FPL_HDR_OUTPUT_WINDOW_H
#define FPL_HDR_OUTPUT_WINDOW_H

/* Header-only interface for still/crop modules. No loader service, storage
 * or firmware addresses. Pass dimensions of ONE frame after development.
 * See OUTPUT_WINDOW.md for coordinate conventions and examples. */
#include <stdint.h>
#include <stdbool.h>

#define FPL_HDR_OUTPUT_WINDOW_VERSION 1u

/* Coordinates start at the canvas top left. Width and height are counts,
 * not inclusive right/bottom coordinates. Odd JPEG edges are legal here. */
struct fpl_hdr_window {
    uint32_t canvas_width, canvas_height;
    uint32_t x, y, width, height;
};

struct fpl_hdr_output {
    uint32_t grid_w, grid_h;   /* aligned full-canvas sampling grid */
    uint32_t map_w, map_h;     /* packed gain map for the final JPEG */
    uint32_t x0, y0, dx, dy;   /* first center and increments, Q16 from grid edges */
};

static inline bool fpl_hdr_still_size(uint32_t w, uint32_t h)
{
    /* Only the YUYV canvas needs complete pairs. The JPEG can be smaller. */
    return w >= 160u && h >= 120u && w <= 9520u && h <= 6328u && !(w & 1u);
}

static inline void fpl_hdr_still_map_size(uint32_t w, uint32_t h, uint32_t *map_w, uint32_t *map_h)
{
    /* Preserve the two original map sizes. Limit the grid to 2384 x 1584. */
    const uint32_t shift = (w > 4768u || h > 3168u) ? 2u : 1u;
    *map_w = ((w >> shift) + 8u) & ~15u;
    *map_h = ((h >> shift) + 4u) & ~7u;
}

/* Q16(a * grid / extent) without a 64-bit runtime in freestanding modules. */
static inline uint32_t fpl_hdr_scaled_q16(uint32_t a, uint32_t grid, uint32_t extent)
{
    const uint32_t v = a * grid;
    return ((v / extent) << 16) + ((v % extent) << 16) / extent;
}

static inline void fpl_hdr_plan_axis(uint32_t origin, uint32_t length, uint32_t extent,
                                     uint32_t grid, uint32_t align, uint32_t *count,
                                     uint32_t *first, uint32_t *step)
{
    /* Align the map, never the requested area. Even subcell crops get one MCU. */
    const uint32_t span = fpl_hdr_scaled_q16(length, grid, extent);
    *count = (span >> 16) & ~(align - 1u);
    if (!*count) *count = align;
    *step = span / *count;
    *first = fpl_hdr_scaled_q16(origin, grid, extent) + *step / 2u;
}

/* False leaves the caller's output unchanged. The helper does not select a
 * camera mode, trigger capture, or publish a crop to any other exposure. */
static inline bool fpl_hdr_plan_window(const struct fpl_hdr_window *window,
                                       struct fpl_hdr_output *out)
{
    if (!window || !out) return false;
    const uint32_t w = window->canvas_width, h = window->canvas_height;
    if (!fpl_hdr_still_size(w, h) || window->x >= w || window->y >= h ||
        !window->width || !window->height ||
        window->width > w - window->x || window->height > h - window->y)
        return false;
    struct fpl_hdr_output p;
    fpl_hdr_still_map_size(w, h, &p.grid_w, &p.grid_h);
    fpl_hdr_plan_axis(window->x, window->width, w, p.grid_w, 16u, &p.map_w, &p.x0, &p.dx);
    fpl_hdr_plan_axis(window->y, window->height, h, p.grid_h, 8u, &p.map_h, &p.y0, &p.dy);
    *out = p;
    return true;
}
#endif
