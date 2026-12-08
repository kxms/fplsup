#include "geometry_alignment.h"

#include <stdbool.h>
#include <stddef.h>

enum { RADIUS_INTERVALS = 16, SQUARED_INTERVALS = 256 };
#define UNITY_GEOMETRY_CONTROL UINT32_C(0x1fff0800)
#define ALTERNATE_FORWARD_CONTROL UINT32_C(0x0c870800)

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

enum fpl_hdr_alignment_status fpl_hdr_align_luminance(
    const uint16_t *input, uint16_t *output, uint32_t width, uint32_t height,
    uint32_t raw_width, uint32_t raw_height, uint32_t jpeg_width, uint32_t jpeg_height,
    const uint32_t forward[11], const uint32_t inverse[13])
{
    if (!input || !output || input == output || !forward || !inverse || width < 2u || height < 2u ||
        !jpeg_width || !jpeg_height || raw_width < jpeg_width || raw_height < jpeg_height ||
        inverse[0] != UNITY_GEOMETRY_CONTROL)
        return FPL_HDR_ALIGNMENT_UNSUPPORTED;

    /* Both observed forward controls use the verified inverse table encoding.
     * The resampler uses the inverse coefficients only. */
    if (forward[0] != UNITY_GEOMETRY_CONTROL && forward[0] != ALTERNATE_FORWARD_CONTROL)
        return FPL_HDR_ALIGNMENT_UNSUPPORTED;

    float native_nodes[RADIUS_INTERVALS + 1u];
    bool identity = true;
    for (unsigned i = 0; i <= RADIUS_INTERVALS; ++i) {
        unsigned code = inverse_code(inverse, i);
        if (code < 24576u || code > 40960u)
            return FPL_HDR_ALIGNMENT_UNSUPPORTED;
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
    float x_step = (float)jpeg_width / (float)width;
    float y_step = (float)jpeg_height / (float)height;
    float x_factor = x_step * x_step * scale;
    float y_factor = y_step * y_step * scale;
    float cx = ((float)width - 1.0f) * 0.5f;
    float cy = ((float)height - 1.0f) * 0.5f;
    for (uint32_t y = 0; y < height; ++y) {
        float dy = (float)y - cy;
        float y_term = dy * dy * y_factor;
        uint16_t *row = output + (size_t)y * width;
        for (uint32_t x = 0; x < width; ++x) {
            float dx = (float)x - cx;
            float radius = dx * dx * x_factor + y_term;
            unsigned node = radius < (float)SQUARED_INTERVALS ?
                            (unsigned)radius : SQUARED_INTERVALS - 1u;
            float f = interpolate(radius_lut[node], radius_lut[node + 1u], radius - (float)node);
            row[x] = sample(input, width, height, cx + dx * f, cy + dy * f);
        }
    }
    return FPL_HDR_ALIGNMENT_APPLIED;
}
