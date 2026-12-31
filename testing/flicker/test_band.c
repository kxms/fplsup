/* Host test of the exact camera maths on synthetic frames.
 * usage: test_band exact | shutter | flicker FMT FROM TO | fast FMT FROM TO | alias FMT FROM TO | clean FMT FROM TO */
#include "band.h"
#include "shutter.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 3840 };
static struct band_work work;
static const struct band_plan none;
static uint64_t seed = 1;
static double uniform(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (double)(seed >> 33) / 2147483648.0; }
static float normal[1 << 16];
static double noise(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return normal[seed >> 48]; }

static void put(uint8_t *row, unsigned x, unsigned fmt, unsigned v)
{
    if (fmt == 2) { row[2*x] = (uint8_t)v; row[2*x+1] = (uint8_t)(v >> 8); return; }
    unsigned bits = fmt ? 14 : 12;
    for (unsigned i = 0; i < bits; i++) {
        unsigned at = x * bits + i, b = 7 - (at & 7);
        row[at >> 3] = (uint8_t)((row[at >> 3] & ~(1u << b)) | (v >> (bits - 1 - i) & 1) << b);
    }
}
static unsigned get(const uint8_t *row, unsigned x, unsigned fmt)
{
    if (fmt == 2) return row[2*x] | row[2*x+1] << 8;
    unsigned bits = fmt ? 14 : 12, v = 0;
    for (unsigned i = 0; i < bits; i++) { unsigned at = x * bits + i; v = v << 1 | (row[at >> 3] >> (7 - (at & 7)) & 1); }
    return v;
}

/* Smooth random field plus one structured scene. Returns 0..1 scene light. */
enum scene { FLAT, GRADIENT, HORIZON, TEXTURE, BLINDS, BRICKS, STAIRS, FOLIAGE, PORTRAIT, SCENES };
static const char *names[] = {"flat","gradient","horizon","texture","blinds","bricks","stairs","foliage","portrait"};
static float grid[70][70];
static void new_grid(void) { for (int i = 0; i < 70; i++) for (int j = 0; j < 70; j++) grid[i][j] = (float)uniform(); }
static double field(double x, double y)
{
    int i = (int)x, j = (int)y; double a = x - i, b = y - j;
    i %= 68; j %= 68;
    return (grid[i][j]*(1-a)+grid[i+1][j]*a)*(1-b)+(grid[i][j+1]*(1-a)+grid[i+1][j+1]*a)*b;
}
static double scene(enum scene k, double x, double y, double p)
{
    double v;
    switch (k) {
    case FLAT: return 0.3;
    case GRADIENT: return 0.1 + 0.5 * y + 0.1 * x;
    case HORIZON: return y < 0.4 + 0.02 * p ? 0.7 : 0.12 + 0.05 * field(x*30, y*30);
    case TEXTURE: return 0.05 + 0.6 * field(x*(8+20*p), y*(8+20*p));
    case BLINDS: v = sin(2*3.14159265*(9+8*p)*(y*(1+0.25*y)+0.06*x*y)); return v > 0 ? 0.6 : 0.2;
    case BRICKS: v = fmod(y*(12+20*p), 1); return (v < 0.12 ? 0.5 : 0.25) * (0.8 + 0.4*field(x*50, y*50)) ;
    case STAIRS: v = fmod(pow(y, 1.6)*(8+10*p), 1); return x > 0.15 && x < 0.8 ? 0.15 + 0.5*v : 0.3;
    case FOLIAGE: return 0.03 + 0.5 * field(x*60, y*60) * field(x*13, y*13);
    default: v = hypot((x-0.5)*1.4, y-0.45); return v < 0.25 ? 0.45 + 0.1*field(x*20,y*20) : 0.08 + 0.25*field(x*9,y*9);
    }
}
/* Lamp waveform averaged over a short exposure; mean 1. */
static double lamp(double turns, double depth, int led)
{
    double t = turns - floor(turns);
    if (led) return 1 + depth * (t < 0.55 ? 0.8 : -0.978);
    return 1 + depth * (cos(6.2831853*t) + 0.2 * cos(12.566371*t + 0.7));
}

struct setup { enum scene scene; double cycles, depth, p, iso, brightness; int led; };
static uint8_t *buf, *truth;
static struct band_image image(unsigned h, unsigned fmt) { return (struct band_image){buf, W, h, fmt}; }
static void render(struct setup s, unsigned h, unsigned fmt)
{
    struct band_image im = image(h, fmt);
    unsigned stride = band_stride(&im), black = fmt ? 1024 : 256, white = fmt ? 16383 : 4095;
    static const double tint[4] = {0.55, 1, 1, 0.7}, local[4] = {0.8, 1, 1, 1.25};
    new_grid();
    double phase = uniform();
    static double line[W / 2];
    for (unsigned y = 0; y < h; y++) if ((y & 7) < 5) {
      if (!(y & 1)) for (unsigned x = 0; x < W / 2; x++) line[x] = scene(s.scene, (double)x / (W / 2), (double)(y / 2) / (h / 2), s.p);
      double lit[2];
      for (unsigned c = 0; c < 2; c++) lit[c] = lamp(s.cycles * y / h + phase, s.depth * local[(y & 1) * 2 + c], s.led);
      for (unsigned x = 0; x < W; x++) {
        unsigned site = (y & 1) * 2 + (x & 1);
        double v = line[x / 2] * tint[site] * s.brightness;
        double full = white - black, light = v * lit[x & 1];
        double n = noise(), sigma = sqrt(light * full * s.iso + 9);
        double a = black + light * full + n * sigma, t = black + v * full + n * sqrt(v * full * s.iso + 9);
        put(buf + (size_t)y * stride, x, fmt, (unsigned)fmin(white, fmax(0, a + 0.5)));
        put(truth + (size_t)y * stride, x, fmt, (unsigned)fmin(white, fmax(0, t + 0.5)));
      }
    }
}
/* RMS over rows of (row mean / true row mean), common gain removed. */
static double error(unsigned h, unsigned fmt)
{
    struct band_image im = image(h, fmt); unsigned stride = band_stride(&im), black = fmt ? 1024 : 256;
    double worst = 0;
    for (unsigned site = 0; site < 4; site++) {
        double s = 0, ss = 0; int n = 0;
        for (unsigned y = site >> 1; y < h; y += 16) {
            double a = 0, t = 0;
            for (unsigned x = site & 1; x < W; x += 6) { a += get(buf+(size_t)y*stride, x, fmt) - (double)black; t += get(truth+(size_t)y*stride, x, fmt) - (double)black; }
            double r = a / t; s += r; ss += r * r; n++;
        }
        double e = sqrt(fmax(0, ss / n - s * s / n / n)) / (s / n);
        worst = fmax(worst, e);
    }
    return worst;
}

static void exact(void)
{
    static uint8_t a[W * 2 + 16], b[W * 2 + 16];
    for (unsigned fmt = 0; fmt < 3; fmt++) for (int t = 0; t < 400; t++) {
        for (unsigned i = 0; i < sizeof a; i++) a[i] = b[i] = (uint8_t)(uniform() * 256);
        if (fmt == 2) for (unsigned x = 0; x < W; x++) put(a, x, 2, (unsigned)(uniform() * 16384)), put(b, x, 2, get(a, x, 2));
        int e = (int)(uniform() * 39200) - 12288, o = (int)(uniform() * 39200) - 12288;
        if (!t) { band_row(b, W, fmt, 0, 0, 0); assert(!memcmp(a, b, sizeof a)); continue; }
        const int more = (int)(uniform() * 200) - 100;
        band_row(a, W, fmt, e, o, more); band_row_reference(b, W, fmt, e, o, more);
        assert(!memcmp(a, b, sizeof a));
    }
    for (unsigned fmt = 0; fmt < 3; fmt++) for (int g = -12288; g < 26000; g += 1954) {
        unsigned white = fmt ? 16383 : 4095, last = 0;
        for (unsigned v = 0; v <= white; v++) {
            uint8_t r[16] = {0}; for (int i = 0; i < 8; i++) put(r, i, fmt, v);
            band_row(r, 8, fmt, g, g, 0);
            unsigned o = get(r, 3, fmt);
            assert(o <= white && o + (g < 0) >= last); last = o;
        }
        assert(last == white);
    }
    puts("exact: gains monotone, white stays white (assembly is compared in test_flicker.py)");
}

static void shutter(void)
{
    const struct exposure_range free_iso = {-2000, 13277, 0, 6144}, fixed = {-2000, 13277, 1024, 1024}, manual = {8000, 8000, 0, 6144};
    static const double rates[] = {54, 100, 108.3, 120, 163, 250, 480, 500, 1000};
    unsigned hit = 0, all = 0;
    for (unsigned i = 0; i < sizeof rates / sizeof *rates; i++) {
        const int rate = (int)lrint(1024 * log2(rates[i]));
        for (int tv = -1500; tv < 13277; tv += 13) for (int sv = 0; sv <= 6144; sv += 512) {
            struct exposure a = {5000 + tv - sv, 5000, tv, sv, 0, 0, 0}, b = a, c = a, m = a;
            shutter_match(&b, &free_iso, rate);
            assert(b.ev == b.av + b.tv - b.sv && (b.ev == a.ev || (abs(b.tv - tv) <= 170 && abs(b.ev - a.ev) <= 170)) && b.av == a.av && b.sv >= 0 && b.sv <= 6144);
            const double pulses = rates[i] * exp2(-b.tv / 1024.0), was = rates[i] * exp2(-tv / 1024.0);
            if (b.tv != tv) assert(fabs(pulses - round(pulses)) < 0.0021 * pulses && round(pulses) >= 1);
            if (was >= 1 && was < 39 && sv <= 5120) { all++; hit += fabs(pulses - round(pulses)) < 0.0021 * pulses; }
            const int needed = tv - rate;           /* too fast for one pulse: only with ISO to spare */
            if (needed > 0) assert(needed > sv && needed > 170 ? b.tv == tv : needed <= 170 || b.tv == rate);
            c.sv = 1024; c.ev = 5000 + tv - 1024; const struct exposure c0 = c;
            shutter_match(&c, &fixed, rate);
            assert(c.sv == 1024 && abs(c.tv - tv) <= 170 && c.ev - c0.ev == c.tv - tv);
            shutter_match(&m, &manual, rate); assert(!memcmp(&m, &a, sizeof m));
        }
        /* A minimum shutter speed is only undercut to reach one whole pulse. */
        for (int low = 5000; low < 11000; low += 37) for (int sv = 0; sv < 6144; sv += 700) {
            const struct exposure_range r = {low, 13277, 0, 6144};
            struct exposure e = {low - sv, 0, low, sv, 0, 0, 0};
            shutter_match(&e, &r, rate); assert(e.tv >= low || e.tv == rate);
        }
    }
    assert(hit == all);
    assert(shutter_row_clocks(9536, 6344, 1) == 1122 && shutter_row_clocks(6256, 4160, 0) == 624);
    assert(!shutter_row_clocks(4784, 3190, 1) && !shutter_row_clocks(9536, 6344, 2) && !shutter_row_clocks(9536, 5382, 1));
    assert(shutter_rate(9.9f, 6344, 1122) == 100.0f && fabsf(shutter_rate(49.43f, 6344, 1122) - 500) < 0.2f);
    printf("shutter: %u exposures land on whole pulses with unchanged exposure; S, M and fixed ISO respected\n", hit);
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "shutter")) { shutter(); return 0; }
    if (argc > 1 && !strcmp(argv[1], "exact")) { exact(); return 0; }
    assert(argc > 4);
    int from = atoi(argv[3]), to = atoi(argv[4]);
    unsigned fmt = (unsigned)atoi(argv[2]); int fail = 0;
    seed = 77 + fmt + 1000 * (uint64_t)from; buf = malloc((size_t)W * 6400 * 2); truth = malloc((size_t)W * 6400 * 2);
    for (unsigned i = 0; i < 1 << 16; i++) normal[i] = (float)(sqrt(-2 * log(1 - uniform())) * cos(6.2831853 * uniform()));
    struct band_model m;
    const bool fast = !strcmp(argv[1], "fast");
    if (fast || !strcmp(argv[1], "flicker")) {
        int found = 0, total = 0, part = 0;
        for (int i = from; i < to; i++) {
            struct setup s = {(enum scene)(i % SCENES), fast ? 40 + uniform() * 58 : 5.5 + uniform() * 24, 0.02 + 0.28 * uniform() * uniform(), uniform(),
                              i % 3 == 0 ? 2.0 : 0.3, i % 4 == 3 ? 1.6 : 0.8, i % 5 == 4};
            unsigned h = i % 2 ? 4160 : 6344;
            render(s, h, fmt);
            struct band_image im = image(h, fmt);
            double before = error(h, fmt), after = before;
            bool ok = band_find(&im, BAND_AUTO, &work, &none, &m);
            if (ok) { const struct band_plan plan = {.broad = &m}; plan_correct(&im, &plan); after = error(h, fmt); }
            total++; found += ok;
            const bool bad = ok && after > before && after > 0.004, half = ok && !bad && after > before * 0.5 && after > 0.004;
            fail += bad; part += half;
            printf("%-9s cycles %5.2f depth %.3f led %d: %s %5.2f score %5.0f  rms %.4f -> %.4f%s\n", names[s.scene], s.cycles, s.depth, s.led,
                   ok ? "found" : "MISS ", ok ? m.cycles : 0, ok ? m.score : 0, before, after, bad ? "  BAD" : half ? "  partly" : "");
        }
        printf("format %u: corrected %d of %d, %d of them only partly, %d made worse\n", fmt, found, total, part, fail);
        /* A regular pattern that repeats at the light's own spacing cannot be told
         * apart in one photo; anything beyond that rare case is a failure. */
        return fail * 28 > total;
    }
    int hits[3] = {0};
    const bool alias = !strcmp(argv[1], "alias");
    for (int i = from; i < to; i++) {
        struct setup s = {(enum scene)(i % SCENES), alias ? 4160 / 8 * (1 + i % 3) + 8 + uniform() * 60 : 0, alias ? 0.3 : 0, uniform(), i % 3 == 0 ? 2.0 : 0.3, i % 4 == 3 ? 1.6 : 0.8, 0};
        render(s, 4160, fmt);
        struct band_image im = image(4160, fmt);
        for (int mode = 1; mode < 3; mode++)
            if (band_find(&im, (enum band_mode)mode, &work, &none, &m)) {
                hits[mode]++;
                printf("FALSE %-9s mode %d cycles %.2f strength %.3f score %.0f\n", names[s.scene], mode, m.cycles, m.strength, m.score);
            }
    }
    printf("format %u %s frames: %d auto, %d always false detections in %d\n", fmt, alias ? "aliased" : "clean", hits[1], hits[2], to - from);
    return hits[1] + hits[2] != 0;
}
