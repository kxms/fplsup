#include "geometry_alignment.h"
#include "geometry_control.h"

#include <stdbool.h>
#include <stddef.h>

enum { RADIUS_INTERVALS = 16, SQUARED_INTERVALS = 256 };
#define UNITY_GEOMETRY_CONTROL UINT32_C(0x1fff0800)

static unsigned inverse_code(const uint32_t table[13], unsigned node)
{
    /* The first halfword extrapolates the sample preceding radius zero. */
    unsigned entry = node + 1u;
    return (table[1u + entry / 2u] >> ((entry & 1u) * 16u)) & 0xffffu;
}

static float interpolate(float a, float b, float fraction)
{
    return a + (b - a) * fraction;
}

static uint16_t sample(const uint16_t *grid, uint32_t w, uint32_t h, float x, float y)
{
    if (x < 0.0f)
        x = 0.0f;
    if (x > (float)(w - 1u))
        x = (float)(w - 1u);
    if (y < 0.0f)
        y = 0.0f;
    if (y > (float)(h - 1u))
        y = (float)(h - 1u);
    uint32_t x0 = (uint32_t)x;
    uint32_t y0 = (uint32_t)y;
    uint32_t x1 = x0 + (x0 < w - 1u);
    uint32_t y1 = y0 + (y0 < h - 1u);
    float tx = x - (float)x0;
    float ty = y - (float)y0;
    const uint16_t *top = grid + (size_t)y0 * w;
    const uint16_t *bottom = grid + (size_t)y1 * w;
    return (uint16_t)(interpolate(interpolate(top[x0], top[x1], tx),
                                  interpolate(bottom[x0], bottom[x1], tx), ty) + 0.5f);
}

static enum fpl_hdr_alignment_status rejected(struct fpl_hdr_alignment_detail *detail,
                                               uint32_t reason, uint32_t node, uint32_t code)
{
    if (detail) *detail = (struct fpl_hdr_alignment_detail){reason, node, code};
    return FPL_HDR_ALIGNMENT_UNSUPPORTED;
}

static enum fpl_hdr_alignment_status align_window(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    uint32_t raw_width, uint32_t raw_height, uint32_t source_x, uint32_t source_y,
    uint32_t source_width, uint32_t source_height,
    const uint32_t forward[11], const uint32_t inverse[13], struct fpl_hdr_alignment_detail *detail)
{
    if (!input) return rejected(detail, FPL_ALIGN_REJECT_INPUT_NULL, UINT32_MAX, 0u);
    if (!output) return rejected(detail, FPL_ALIGN_REJECT_OUTPUT_NULL, UINT32_MAX, 0u);
    if (input == output) return rejected(detail, FPL_ALIGN_REJECT_ALIAS, UINT32_MAX, 0u);
    if (!forward) return rejected(detail, FPL_ALIGN_REJECT_FORWARD_NULL, UINT32_MAX, 0u);
    if (!inverse) return rejected(detail, FPL_ALIGN_REJECT_INVERSE_NULL, UINT32_MAX, 0u);
    if (width < 2u || height < 2u) return rejected(detail, FPL_ALIGN_REJECT_GRID, UINT32_MAX, 0u);
    if (!source_width || !source_height) return rejected(detail, FPL_ALIGN_REJECT_SOURCE_EMPTY, UINT32_MAX, 0u);
    if (raw_width < source_width || raw_height < source_height)
        return rejected(detail, FPL_ALIGN_REJECT_RAW_SIZE, UINT32_MAX, 0u);
    if (inverse[0] != UNITY_GEOMETRY_CONTROL)
        return rejected(detail, FPL_ALIGN_REJECT_INVERSE_CONTROL, UINT32_MAX, inverse[0]);

    /* Decode the original forward processing span separately from its step.
     * Never normalize or substitute the captured tables. The unchanged inverse
     * format check above and coefficient checks below define our radial map. */
    if (!fpl_hdr_decode_forward_control(forward[0], NULL))
        return rejected(detail, FPL_ALIGN_REJECT_FORWARD_CONTROL, UINT32_MAX, forward[0]);

    float native_nodes[RADIUS_INTERVALS + 1u];
    bool identity = true;
    for (unsigned i = 0; i <= RADIUS_INTERVALS; ++i) {
        unsigned code = inverse_code(inverse, i);
        if (code < 24576u || code > 40960u)
            return rejected(detail, FPL_ALIGN_REJECT_INVERSE_NODE, i, code);
        identity &= code == 32768u;
        native_nodes[i] = (float)code * (1.0f / 32768.0f);
    }
    if (identity)
        return FPL_HDR_ALIGNMENT_IDENTITY;

    /* The inverse table is Q15 source radius per destination radius. Its nodes
     * are spaced 1/16 apart. Expand once onto squared radius for the pixel loop. */
    float radius_lut[SQUARED_INTERVALS + 1u];
    for (unsigned i = 0; i < SQUARED_INTERVALS; ++i) {
        float node = __builtin_sqrtf((float)i);
        unsigned j = (unsigned)node;
        radius_lut[i] = interpolate(native_nodes[j], native_nodes[j + 1u], node - (float)j);
    }
    radius_lut[SQUARED_INTERVALS] = native_nodes[RADIUS_INTERVALS];

    float raw_x = (float)raw_width * 0.5f;
    float raw_y = (float)raw_height * 0.5f;
    float scale = (float)SQUARED_INTERVALS / (raw_x * raw_x + raw_y * raw_y);
    float x_step = (float)source_width / (float)width;
    float y_step = (float)source_height / (float)height;
    float x_factor = x_step * x_step * scale;
    float y_factor = y_step * y_step * scale;
    float cx = ((float)width - 1.0f) * 0.5f;
    float cy = ((float)height - 1.0f) * 0.5f;
    const float offset_x = (float)source_x + (float)source_width * 0.5f - raw_x;
    const float offset_y = (float)source_y + (float)source_height * 0.5f - raw_y;
    const bool centered = offset_x == 0.0f && offset_y == 0.0f;
    for (uint32_t y = 0; y < height; ++y) {
        float dy = (float)y - cy;
        const float raw_dy = dy * y_step + offset_y;
        float y_term = centered ? dy * dy * y_factor : raw_dy * raw_dy * scale;
        uint16_t *row = output + (size_t)y * width;
        for (uint32_t x = 0; x < width; ++x) {
            float dx = (float)x - cx;
            const float raw_dx = dx * x_step + offset_x;
            float radius = centered ? dx * dx * x_factor + y_term : raw_dx * raw_dx * scale + y_term;
            unsigned node = radius < (float)SQUARED_INTERVALS ?
                            (unsigned)radius : SQUARED_INTERVALS - 1u;
            float f = interpolate(radius_lut[node], radius_lut[node + 1u], radius - (float)node);
            const float sx = centered ? cx + dx * f : cx + (raw_dx * f - offset_x) / x_step;
            const float sy = centered ? cy + dy * f : cy + (raw_dy * f - offset_y) / y_step;
            row[x] = sample(input, width, height, sx, sy);
        }
    }
    return FPL_HDR_ALIGNMENT_APPLIED;
}

enum fpl_hdr_alignment_status fpl_hdr_align_luminance(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    uint32_t raw_width, uint32_t raw_height, uint32_t jpeg_width, uint32_t jpeg_height,
    const uint32_t forward[11], const uint32_t inverse[13])
{
    if (raw_width < jpeg_width || raw_height < jpeg_height)
        return FPL_HDR_ALIGNMENT_UNSUPPORTED;
    return align_window(input, output, width, height, raw_width, raw_height,
                         (raw_width - jpeg_width) / 2u, (raw_height - jpeg_height) / 2u,
                         jpeg_width, jpeg_height, forward, inverse, NULL);
}

enum fpl_hdr_alignment_status fpl_hdr_align_luminance_window(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    const struct fpl_hdr_capture_geometry *g,
    const uint32_t forward[11], const uint32_t inverse[13])
{
    return fpl_hdr_align_luminance_window_checked(input, output, width, height, g, forward, inverse, NULL);
}

enum fpl_hdr_alignment_status fpl_hdr_align_luminance_window_checked(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    const struct fpl_hdr_capture_geometry *g,
    const uint32_t forward[11], const uint32_t inverse[13], struct fpl_hdr_alignment_detail *detail)
{
    if (detail) *detail = (struct fpl_hdr_alignment_detail){FPL_ALIGN_REJECT_NONE, UINT32_MAX, 0u};
    if (!fpl_hdr_capture_geometry_valid(g))
        return rejected(detail, FPL_ALIGN_REJECT_GEOMETRY, UINT32_MAX, 0u);
    if (g->jpeg_x || g->jpeg_y ||
        g->jpeg_width != g->yuv_width || g->jpeg_height != g->yuv_height)
        return rejected(detail, FPL_ALIGN_REJECT_JPEG_CROP, UINT32_MAX, 0u);
    return align_window(input, output, width, height, g->raw_width, g->raw_height,
                         g->source_x, g->source_y, g->source_width, g->source_height,
                         forward, inverse, detail);
}
