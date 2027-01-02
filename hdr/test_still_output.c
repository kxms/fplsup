/* Host regression. Build commands and public header example in OUTPUT_WINDOW.md. */
#include "still_output.h"
#include "photo_capture_plan.h"
#include "native_bayer_outputs.h"
#include "uhdr_gainmap.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const unsigned sizes[5][9][2] = {{{9520, 4080},
                                         {9520, 5352},
                                         {9520, 6328},
                                         {8944, 6328},
                                         {8432, 6328},
                                         {7856, 6328},
                                         {6328, 6328},
                                         {9520, 3512},
                                         {8112, 5392}},
                                        {{6240, 2672},
                                         {6240, 3512},
                                         {6240, 4144},
                                         {5856, 4144},
                                         {5520, 4144},
                                         {5152, 4144},
                                         {4144, 4144},
                                         {6240, 2304},
                                         {5328, 3536}},
                                        {{4768, 2040},
                                         {4768, 2680},
                                         {4768, 3168},
                                         {4480, 3168},
                                         {4224, 3168},
                                         {3920, 3168},
                                         {3168, 3168},
                                         {4768, 1760},
                                         {4080, 2712}},
                                        {{3840, 1648},
                                         {3840, 2160},
                                         {3840, 2552},
                                         {3616, 2552},
                                         {3408, 2552},
                                         {3168, 2552},
                                         {2552, 2552},
                                         {3840, 1416},
                                         {3280, 2184}},
                                        {{1920, 824},
                                         {1920, 1080},
                                         {1920, 1280},
                                         {1808, 1280},
                                         {1696, 1280},
                                         {1584, 1280},
                                         {1280, 1280},
                                         {1920, 712},
                                         {1648, 1096}}};

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* Full RAW with a native pre-zoom crop, including a smaller DNG+H JPEG.
 * Keep request and engine storage distinct to exercise ownership checks. */
static void special(unsigned w, unsigned h, unsigned sw, unsigned sh, unsigned bx, unsigned by,
                    unsigned x, unsigned y)
{
    uint8_t r[0xb8] = {0}, e[0x1e0] = {0};
    uint32_t state[] = {9520, 6330, sw, sh, bx, by};
    struct fpl_hdr_capture_geometry g;
    put16(r + 0x2c, w);
    put16(r + 0x2e, h);
    put16(r + 0x30, 9536);
    put16(r + 0x32, 6344);
    put16(r + 0x46, sw + 16);
    put16(r + 0x48, sh + 14);
    put16(r + 0x4a, bx);
    put16(r + 0x4c, by);
    put16(r + 0x64, 100);
    put32(r + 0x90, 0x10);
    put32(e + 0x194, 0x40000000);
    put16(e + 0x18c, 100);
    put32(e + 0x1dc, 1);
    put32(e + 0x1ac, 9536);
    put32(e + 0x1b0, 6344);
    put32(e + 0x1b4, sw + 16);
    put32(e + 0x1b8, sh + 14);
    put32(e + 0x1bc, bx);
    put32(e + 0x1c0, by);
    assert(fpl_hdr_capture_geometry_special(&g, r, sizeof r, e, sizeof e, state, 0));
    assert(g.source_x == x && g.source_y == y && g.source_width == sw && g.source_height == sh);
    assert(g.yuv_width == w && g.yuv_height == h);
    assert(!fpl_hdr_capture_geometry_special(&g, r, sizeof r, e, sizeof e, state, 1));
    e[0x1bc] ^= 1;
    assert(!fpl_hdr_capture_geometry_special(&g, r, sizeof r, e, sizeof e, state, 0));
}

static void layouts(unsigned w, unsigned h)
{
    struct fpl_photo_bayer_output_layout layout;
    for (unsigned n = 1; n <= 2; ++n) {
        const unsigned origin = n == 1 ? 0xc0433900u : 0xc04339ccu;
        const unsigned secondary = n == 1 ? 0 : 9, flags = n == 1 ? 3 : 0;
        assert(fpl_photo_bayer_output_bind(&layout, 1, 2, 3, 4, origin, 18, 0xc0bf365cu, n, w, h));
        assert(fpl_photo_bayer_outputs_match(&layout, 1, 2, 3, 4, secondary, 8, flags, w, h, 0, 0));
        assert(!fpl_photo_bayer_outputs_match(&layout, 1, 2, 3, 5, secondary, 8, flags, w, h, 0, 0));
        assert(!fpl_photo_bayer_outputs_match(&layout, 1, 2, 3, 4, secondary, 8, flags, w, h + 1, 0, 0));
    }
}

static unsigned cases;
static void capture(struct fpl_hdr_window win, unsigned mode, unsigned quality, unsigned zoom)
{
    const unsigned W = win.canvas_width, H = win.canvas_height;
    const unsigned factory = mode == FPL_HDR_CAPTURE_WITH_DNG ? 0 : 2;
    struct fpl_photo_capture_flow f = {0};
    const struct fpl_photo_selection s = {0, 0, zoom, mode, quality, FPL_HDR_STRENGTH_BRIGHT};
    const struct fpl_photo_owner_identity id = {1, 2, 3, factory};
    struct fpl_hdr_capture_geometry g;
    assert(fpl_photo_flow_select(&f, 1, 0x10000 + zoom, &s, factory));
    assert(fpl_photo_flow_process(&f, 1));
    assert(fpl_photo_flow_bayer(&f, 1, W, H));
    const unsigned sw = W * 100 / zoom, sh = H * 100 / zoom;
    assert(fpl_hdr_capture_geometry_bind(&g, 9536, 6344, (9536 - sw) / 2 & ~1u, (6344 - sh) / 2 & ~1u,
                                         sw, sh, W, H, zoom));
    assert(fpl_photo_flow_resolved(&f, 1, &g));
    assert(!fpl_photo_flow_bind_encoder(&f, 1, &id, &id, 4, 4, 5, 7, 320, 240));
    assert(!fpl_photo_flow_bind_encoder(&f, 1, &id, &id, 6, 4, 5, 7, W, H));
    assert(fpl_photo_flow_bind_encoder(&f, 1, &id, &id, 4, 4, 5, 7, W, H));
    assert(fpl_photo_flow_quality_verified(&f, 1, quality));
    assert(!fpl_photo_flow_encoded(&f, 2, W, H, win.x, win.y, win.width, win.height));
    assert(fpl_photo_flow_encoded(&f, 1, W, H, win.x, win.y, win.width, win.height));
    assert(!fpl_photo_capture_encoded(&f.plan, 1, W, H, UINT32_MAX, 0, win.width, win.height, quality));
    assert(f.plan.build_gainmap && f.plan.write_dng == (mode == FPL_HDR_CAPTURE_WITH_DNG));
    struct fpl_hdr_output o;
    assert(fpl_hdr_plan_window(&win, &o) && o.map_w == f.plan.map_width && o.map_h == f.plan.map_height);
    assert(o.grid_w <= 2384 && o.grid_h <= 1584 && o.map_w % 16 == 0 && o.map_h % 8 == 0);
    assert(f.plan.geometry.source_width == sw && f.plan.geometry.source_height == sh);
    assert(fpl_photo_flow_finish(&f, 1, true) && !f.hdr_fallback);
    cases++;
}

/* Independent bilinear reference on an immutable image. All channels use
 * different gradients to detect wrong strides, overwritten rows or U/V swaps. */
static unsigned value(int ch, unsigned x, unsigned y)
{
    if (ch == 0)
        return 90 + 3 * x + 7 * y;
    if (ch == 1)
        return 24 + x / 24 + y / 20;
    if (ch == 2)
        return 50 + x / 15 + y / 16;
    return 215 - x / 16 - y / 20;
}
static double reference(int ch, double x, double y, unsigned w, unsigned h)
{
    x = fmin(fmax(x, 0), w - 1);
    y = fmin(fmax(y, 0), h - 1);
    unsigned a = x, b = y, c = a + (a + 1 < w), d = b + (b + 1 < h);
    double fx = x - a, fy = y - b;
    return (1 - fy) * ((1 - fx) * value(ch, a, b) + fx * value(ch, c, b)) +
           fy * ((1 - fx) * value(ch, a, d) + fx * value(ch, c, d));
}
static void pixels(struct fpl_hdr_window win, bool run_gain)
{
    struct fpl_hdr_output o;
    assert(fpl_hdr_plan_window(&win, &o));
    unsigned n = o.grid_w * o.grid_h;
    uint16_t *light = malloc(2 * n);
    uint8_t *yuv = malloc(2 * n);
    assert(light && yuv);
    for (unsigned i = 0; i < n; i++) {
        unsigned x = i % o.grid_w, y = i / o.grid_w;
        light[i] = value(0, x, y);
        yuv[2 * i] = value(1, x, y);
        yuv[2 * i + 1] = value(2 + i % 2, x / 2, y);
    }
    assert(!fpl_hdr_crop_grids(&o, light, yuv, n - 1));
    assert(fpl_hdr_crop_grids(&o, light, yuv, n));
    for (unsigned i = 0; i < o.map_w * o.map_h; i++) {
        unsigned x = i % o.map_w, y = i / o.map_w;
        double sx = (win.x + (x + .5) * win.width / o.map_w) * o.grid_w / win.canvas_width - .5;
        double sy = (win.y + (y + .5) * win.height / o.map_h) * o.grid_h / win.canvas_height - .5;
        double cx =
            (win.x + ((x & ~1u) + 1.) * win.width / o.map_w) * o.grid_w / win.canvas_width / 2. - .5;
        assert(fabs(light[i] - reference(0, sx, sy, o.grid_w, o.grid_h)) < 1.5);
        assert(fabs(yuv[2 * i] - reference(1, sx, sy, o.grid_w, o.grid_h)) < 1.2);
        assert(fabs(yuv[2 * i + 1] - reference(2 + i % 2, cx, sy, o.grid_w / 2, o.grid_h)) < 1.2);
    }
    if (run_gain) {
        uhdr_metadata_t meta = {0};
        uhdr_hires_build_yuyv_with_strength(light, yuv, o.map_w, o.map_h, 16383 - 512,
                                            FPL_HDR_STRENGTH_MILD, &meta);
        assert(meta.gain_map_max >= .5f && meta.gamma == 1.f);
        for (unsigned i = 0; i < o.map_w * o.map_h; i++)
            assert(yuv[2 * i + 1] == 128);
    }
    free(light);
    free(yuv);
}

int main(void)
{
    special(9520, 6328, 9520, 6328, 0, 1, 8, 8);
    special(6240, 4144, 9520, 6322, 0, 4, 8, 10);
    special(9520, 3512, 9520, 3512, 0, 1409, 8, 1416);
    special(8112, 5392, 8112, 5392, 704, 469, 712, 476);
    special(8128, 5400, 8128, 5400, 696, 465, 704, 472);
    struct fpl_hdr_output o = {0};
    assert(!fpl_hdr_plan_output(&o, 9520, 6328, 0, 0, 0, 1));
    assert(!fpl_hdr_plan_output(&o, 9520, 6328, 9519, 0, 2, 100));
    assert(!fpl_hdr_plan_output(&o, 9520, 6328, 0, 1, 10, UINT32_MAX));
    assert(!fpl_hdr_plan_output(&o, 9521, 6328, 0, 0, 10, 10));
    assert(!o.grid_w);
    assert(fpl_hdr_plan_output(&o, 9520, 6328, 0, 0, 9520, 6328) && o.map_w == 2384 && o.map_h == 1584);
    assert(fpl_hdr_plan_output(&o, 8112, 5392, 0, 0, 8112, 5392) && o.map_w == 2032 && o.map_h == 1352);
    assert(fpl_hdr_plan_output(&o, 6240, 4144, 0, 0, 6240, 4144) && o.map_w == 1568 && o.map_h == 1040);
    for (unsigned i = 0; i < 5; i++)
        for (unsigned j = 0; j < 9; j++) {
            unsigned W = sizes[i][2][0], H = sizes[i][2][1], w = sizes[i][j][0], h = sizes[i][j][1];
            layouts(w, h);
            for (unsigned m = 1; m <= 2; m++)
                for (unsigned q = 0; q < 3; q++)
                    for (unsigned z = 100; z <= 300; z += 100) {
                        capture((struct fpl_hdr_window){w, h, 0, 0, w, h}, m, q, z);
                        capture((struct fpl_hdr_window){W, H, (W - w) / 2, (H - h) / 2, w, h}, m, q, z);
                    }
        }
    printf("PASS %u direct and post-crop capture cases\n", cases);
    struct fpl_hdr_window examples[] = {
        {9520, 6328, 0, 0, 9520, 6328},     {9520, 6328, 0, 1408, 9520, 3512},
        {9520, 6328, 696, 464, 8128, 5400}, {4798, 3168, 123, 75, 4571, 2997},
        {9520, 6328, 9519, 6327, 1, 1},     {9520, 6328, 0, 0, 1, 6328},
        {9520, 6328, 0, 0, 9520, 1},        {160, 120, 0, 0, 1, 1},
        {160, 120, 0, 0, 159, 119},         {2140, 1931, 1, 3, 2139, 1927},
        {6328, 6328, 0, 0, 6328, 6328},
        {8112, 5392, 0, 0, 8112, 5392},     {9520, 6328, 704, 468, 8112, 5392},
    };
    for (unsigned i = 0; i < sizeof examples / sizeof *examples; i++)
        pixels(examples[i], true);
    srand(17);
    for (unsigned i = 0; i < 1000; i++) {
        unsigned w = 160 + (rand() % 220) * 2, h = 120 + rand() % 300, x = rand() % w, y = rand() % h;
        pixels((struct fpl_hdr_window){w, h, x, y, 1 + rand() % (w - x), 1 + rand() % (h - y)}, false);
    }
    puts("PASS 1013 pixel comparisons, gain maps, boundaries and capacity");
}
