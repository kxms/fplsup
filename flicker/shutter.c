#include "shutter.h"

enum { PULSES = 40, CLOSE = 170 /* a sixth of a stop */ };

/* 1024 * log2(1..40) */
static const uint16_t octave[PULSES] = {
    0, 1024, 1623, 2048, 2378, 2647, 2875, 3072, 3246, 3402, 3542, 3671, 3789, 3899, 4001, 4096, 4186, 4270, 4350, 4426,
    4498, 4566, 4632, 4695, 4755, 4813, 4869, 4923, 4975, 5025, 5073, 5120, 5165, 5210, 5252, 5294, 5334, 5374, 5412, 5450,
};

void shutter_match(struct exposure *e, const struct exposure_range *r, int32_t rate)
{
    /* A constant shutter is the photographer's own (S and M). */
    if (r->tv_low >= r->tv_high || e->tv < rate - octave[PULSES - 1]) return;
    int32_t best = INT32_MAX, step = 0;
    for (int pass = 0; pass < 2 && best == INT32_MAX; pass++)
        for (unsigned k = 0; k < PULSES; k++) {
            const int32_t tv = rate - octave[k], d = tv - e->tv, size = d < 0 ? -d : d;
            if (tv > r->tv_high || size >= best) continue;
            /* Never slower than the minimum shutter speed, except to reach one
             * whole pulse: anything faster would show bands. */
            if (tv < r->tv_low && !(k == 0 && d < 0)) continue;
            /* Same exposure inside the ISO limits first, then a small change. */
            if (pass ? size > CLOSE : e->sv + d < r->sv_low || e->sv + d > r->sv_high) continue;
            best = size; step = d;
        }
    if (best == INT32_MAX || !best) return;
    const int32_t sv = e->sv + step;
    const int32_t kept = sv < r->sv_low ? r->sv_low : sv > r->sv_high ? r->sv_high : sv;
    e->tv += step;
    e->ev += step - (kept - e->sv);
    e->sv = kept;
}

bool shutter_flickers(int32_t tv, int32_t rate)
{
    /* Over n pulses, sin(pi n) / (pi n) of the light's wave is left. Next to a whole
     * number that is just the relative distance from it: 5 percent for lamps on
     * mains, which dim by half or less, 2 for LED drivers, which switch off. More
     * than 6 or 16 pulses leave less than that in any case. */
    const bool mains = rate == RATE_100 || rate == RATE_120;
    const int32_t near = mains ? 74 : 30;
    const unsigned most = mains ? 6 : 16;
    for (unsigned k = 0; k < most; k++) {
        const int32_t d = rate - octave[k] - tv;
        if (d >= -near && d <= near) return false;
    }
    return tv > rate - octave[most - 1];
}

uint32_t shutter_row_clocks(uint32_t width, uint32_t height, uint32_t format)
{
    /* Row lengths from the sensor mode table at c0b90ff8. */
    if (format > 1) return 0;
    if ((width >= 9520 && width <= 9568 && height >= 6328 && height <= 6380) ||
        (width >= 6240 && width <= 6288 && height >= 4144 && height <= 4192)) return format ? 1122 : 624;
    return 0;
}

float shutter_rate(float cycles, uint32_t height, uint32_t clocks)
{
    const float hz = cycles * 72.0e6f / ((float)height * (float)clocks);
    return hz > 98.5f && hz < 101.5f ? 100.0f : hz > 118.2f && hz < 121.8f ? 120.0f : hz;
}
