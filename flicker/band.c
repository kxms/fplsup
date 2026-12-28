#include "band.h"


#define INVALID 1.0e9f
/* Black level: the camera's DNG writer (c02cd610) states 1024 >> (14 - bits) for this same frame. */
static inline float absf(float x) { return x < 0 ? -x : x; }
static inline float rootf(float x) { return x > 0 ? __builtin_sqrtf(x) : 0; }

/* sin and cos of an angle in turns. */
static float sine(float t)
{
    int n = (int)(t + (t < 0 ? -0.5f : 0.5f));
    t -= (float)n;
    if (t > 0.25f) t = 0.5f - t;
    if (t < -0.25f) t = -0.5f - t;
    const float x = t * 6.2831853f, y = x * x;
    return x * (1 + y * (-1.6666667e-1f + y * (8.3333310e-3f + y * (-1.9840874e-4f + y * 2.7525562e-6f))));
}
static inline float cosine(float t) { return sine(t + 0.25f); }

uint32_t band_stride(const struct band_image *im)
{
    return im->format == 0 ? im->width * 3u / 2u : im->format == 1 ? im->width / 4u * 7u : im->width * 2u;
}

bool band_supported(const struct band_image *im)
{
    return im->data && im->format < 3 && !(im->width & 7u) && !(im->height & 1u) &&
        im->width >= BAND_STRIPS * BAND_STRIP_PX * 5 / 4 && im->width <= 16384 &&
        im->height >= 1600 && im->height <= BAND_BINS * BAND_ROWS_PER_BIN;
}

static inline unsigned pixel(const uint8_t *row, unsigned x, unsigned format)
{
    if (format == 2)
        return row[2 * x] | (unsigned)row[2 * x + 1] << 8;
    const unsigned bits = format ? 14 : 12, bit = x * bits;
    const uint8_t *p = row + (bit >> 3);
    const unsigned v = (unsigned)p[0] << 16 | (unsigned)p[1] << 8 | ((bit & 7) + bits > 16 ? p[2] : 0u);
    return v >> (24 - bits - (bit & 7)) & ((1u << bits) - 1);
}

/* site < 4 samples one CFA site; site 4 averages all of them, `down` rows further on. */
static unsigned sample(const struct band_image *im, unsigned site, unsigned down, struct band_work *w)
{
    const unsigned stride = band_stride(im), bins = im->height / BAND_ROWS_PER_BIN;
    const int black = im->format ? 1024 : 256, scale = im->format ? 4 : 16;
    const int high = im->format ? 15900 : 3975;
    const unsigned gap = (im->width / BAND_STRIPS - BAND_STRIP_PX) & ~7u;
    for (unsigned b = 0; b < bins; b++) {
        const uint8_t *top = im->data + (b * BAND_ROWS_PER_BIN + down) * stride;
        for (unsigned k = 0; k < BAND_STRIPS; k++) {
            const unsigned x0 = gap / 2 / 8 * 8 + k * (BAND_STRIP_PX + gap);
            int sum = 0, clipped = 0, count = 0;
            for (unsigned r = 0; r < 2; r++) {
                if (site < 4 && site >> 1 != r) continue;
                const uint8_t *row = top + r * stride;
                const unsigned step = site < 4 ? 2 : 1;
                for (unsigned x = x0 + (site < 4 ? site & 1 : 0); x < x0 + BAND_STRIP_PX; x += step) {
                    const int v = (int)pixel(row, x, im->format);
                    clipped += v >= high;
                    sum += v - black;
                    count++;
                }
            }
            /* Clipped or black rows carry no usable modulation. */
            const float mean = (float)(sum * scale) / (float)count;
            w->strip[k][b] = clipped * 16 > count || mean < 24.0f ? 0 : (uint16_t)(mean > 65535 ? 65535 : mean);
        }
    }
    return bins;
}

/* Natural logarithm and exponential, about 1e-5 relative error. */
static float logf_(float x)
{
    union { float f; int32_t i; } u = {x};
    int e = (u.i >> 23) - 127;
    u.i = (u.i & 0x7fffff) | 0x3f800000;
    if (u.f > 1.4142135f) { u.f *= 0.5f; e++; }
    const float z = (u.f - 1) / (u.f + 1), y = z * z;
    return 0.69314718f * (float)e + 2 * z * (1 + y * (0.33333333f + y * (0.2f + y * 0.14285714f)));
}
static float expf_(float x)
{
    const float y = x * 0.25f;          /* |x| < 1.5 here */
    float r = 1 + y * (1 + y * (0.5f + y * (0.16666667f + y * (0.041666667f + y * 0.0083333333f))));
    r *= r;
    return r * r;
}

static void sort(float *v, unsigned n)
{
    static const uint8_t gaps[] = {132, 57, 23, 10, 4, 1};
    for (unsigned g = 0; g < sizeof gaps; g++)
        for (unsigned i = gaps[g]; i < n; i++) {
            const float x = v[i];
            unsigned j = i;
            for (; j >= gaps[g] && v[j - gaps[g]] > x; j -= gaps[g]) v[j] = v[j - gaps[g]];
            v[j] = x;
        }
}
static float middle(float *v, unsigned n)
{
    sort(v, n);
    return n & 1 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

/* Log light along the rows of one strip, or the median strip (which < 0),
 * rebuilt from bin-to-bin steps. A scene edge is one step: with `clip` it is
 * limited to the size of ordinary steps instead of ringing across the frame. */
static void profile(struct band_work *w, unsigned bins, int which, bool clip, float *to)
{
    float *step = w->sum;
    unsigned n = 0;
    for (unsigned b = 1; b < bins; b++) {
        float v[BAND_STRIPS];
        unsigned m = 0;
        for (unsigned k = 0; k < BAND_STRIPS; k++) {
            if (which >= 0 && (unsigned)which != k) continue;
            const uint16_t x = w->strip[k][b - 1], y = w->strip[k][b];
            if (x && y) v[m++] = logf_((float)y / (float)x);
        }
        step[b] = m && (which >= 0 || m >= BAND_STRIPS / 3) ? middle(v, m) : INVALID;
        if (step[b] < INVALID) to[n++] = absf(step[b]);
    }
    const float most = clip && n ? 4 * middle(to, n) + 1e-5f : INVALID;
    float level = 0;
    to[0] = 0;
    for (unsigned b = 1; b < bins; b++) {
        float s = step[b];
        if (s >= INVALID) { to[b] = INVALID; continue; }
        s = s > most ? most : s < -most ? -most : s;
        level += s;
        to[b] = level;
    }
}

/* Remove the mean over one window. A window of one light period removes the
 * scene trend and leaves the whole flicker waveform. */
static void detrend(struct band_work *w, unsigned bins, unsigned width, float *v)
{
    const unsigned half = width / 2, full = 2 * half + 1;
    float *sum = w->sum;
    unsigned bad = 0;
    sum[0] = 0;
    for (unsigned b = 0; b < bins; b++) {
        bad += v[b] >= INVALID;
        sum[b + 1] = sum[b] + (v[b] < INVALID ? v[b] : 0);
    }
    bad = 0;
    for (unsigned b = 0; b < full - 1 && b < bins; b++) bad += v[b] >= INVALID;
    /* `bad` counts the window; the far edge is still unmodified. */
    unsigned tail = 0;
    uint32_t gone[BAND_BINS / 32 + 1];
    for (unsigned i = 0; i < sizeof gone / sizeof gone[0]; i++) gone[i] = 0;
    for (unsigned b = 0; b < bins; b++) if (v[b] >= INVALID) gone[b >> 5] |= 1u << (b & 31);
    for (unsigned b = 0; b < bins; b++) {
        if (b < half || b + half >= bins) { v[b] = INVALID; continue; }
        bad += gone[(b + half) >> 5] >> ((b + half) & 31) & 1;
        if (v[b] < INVALID) {
            if (bad * 8 > full) v[b] = INVALID;
            else v[b] -= (sum[b + half + 1] - sum[b - half]) / (float)(full - bad);
        }
        bad -= gone[tail >> 5] >> (tail & 31) & 1;
        tail++;
    }
}

struct fit { float c, s, power, rest; unsigned n; };

/* Least squares cosine + sine + constant over [from, to). */
static struct fit fit(const float *v, unsigned from, unsigned to, float turns, float row0)
{
    struct fit f = {0, 0, 0, 0, 0};
    float x = 0, y = 0, z = 0, xx = 0, xy = 0, yy = 0, xz = 0, yz = 0, zz = 0;
    const float rc = cosine(turns), rs = sine(turns);
    float c = 0, s = 0;
    for (unsigned b = from; b < to; b++) {
        if (!((b - from) & 63u)) {
            const float t = turns * ((float)b + row0);
            c = cosine(t); s = sine(t);
        }
        const float d = v[b];
        if (d < INVALID) {
            f.n++;
            x += c; y += s; z += d;
            xx += c * c; xy += c * s; yy += s * s;
            xz += c * d; yz += s * d; zz += d * d;
        }
        const float t = c * rc - s * rs;
        s = s * rc + c * rs;
        c = t;
    }
    if (f.n < 16) { f.n = 0; return f; }
    const float n = 1.0f / (float)f.n;
    xx -= x * x * n; xy -= x * y * n; yy -= y * y * n;
    xz -= x * z * n; yz -= y * z * n; zz -= z * z * n;
    const float det = xx * yy - xy * xy;
    if (!(det > 0.05f * xx * yy)) { f.n = 0; return f; }
    f.c = (xz * yy - yz * xy) / det;
    f.s = (yz * xx - xz * xy) / det;
    f.power = f.c * xz + f.s * yz;
    f.rest = zz > f.power ? zz - f.power : 0;
    return f;
}

static bool agrees(struct fit part, float c, float s, float low, float high, float side)
{
    const float p = c * c + s * s;
    if (!part.n || !(p > 0)) return false;
    const float along = (part.c * c + part.s * s) / p, across = (part.s * c - part.c * s) / p;
    return along > low && along < high && absf(across) < side;
}

static unsigned period(unsigned bins, float cycles)
{
    const unsigned n = (unsigned)((float)bins / cycles + 0.5f);
    return n < 4 ? 4 : n;
}

static void subtract(float *v, unsigned bins, float turns, float row0, struct fit r)
{
    for (unsigned b = 0; b < bins; b++)
        if (v[b] < INVALID) {
            const float at = turns * ((float)b + row0);
            v[b] -= r.c * cosine(at) + r.s * sine(at);
        }
}

/* Light reaches every column with one phase, scene detail does not: compare the
 * common wave with its scatter over the strips. */
static float certainty(struct band_work *w, unsigned bins, float cycles, bool clip, struct fit whole)
{
    float x[BAND_STRIPS], y[BAND_STRIPS], mx = 0, my = 0, var = 0;
    unsigned n = 0;
    for (unsigned k = 0; k < BAND_STRIPS; k++) {
        profile(w, bins, (int)k, clip, w->one);
        detrend(w, bins, period(bins, cycles), w->one);
        const struct fit r = fit(w->one, 0, bins, cycles / (float)bins, 0);
        if (r.n * 3 < bins) continue;
        x[n] = r.c; y[n] = r.s; mx += r.c; my += r.s;
        n++;
    }
    if (n < BAND_STRIPS / 2) return 0;
    mx /= (float)n; my /= (float)n;
    unsigned along = 0;
    for (unsigned k = 0; k < n; k++) {
        var += (x[k] - mx) * (x[k] - mx) + (y[k] - my) * (y[k] - my);
        along += x[k] * whole.c + y[k] * whole.s > 0;
    }
    if (along * 6 < n * 5) return 0;
    const float all = mx * mx + my * my;
    return rootf(all) / (rootf(var / (float)(n * (n - 1))) + 1e-5f);
}

static bool accept(struct band_work *w, unsigned bins, bool strict, bool clip, float cycles, struct band_model *out)
{
    const float turns = cycles / (float)bins;
    const struct fit whole = fit(w->all, 0, bins, turns, 0);
    if (whole.n * 2 < bins) return false;
    const float strength = rootf(whole.c * whole.c + whole.s * whole.s);
    if (!(strength > (strict ? 0.010f : 0.006f) && strength < 0.45f)) return false;
    const unsigned edge = period(bins, cycles) / 2, span = bins - 2 * edge;
    for (unsigned i = 0; i < 4; i++)
        if (!agrees(fit(w->all, edge + span * i / 4, edge + span * (i + 1) / 4, turns, 0),
                    whole.c, whole.s, strict ? 0.5f : 0.35f, 1.8f, strict ? 0.35f : 0.5f)) return false;
    /* Power near half or a third of the frequency means a scene pattern whose
     * harmonic this is. The window has already reduced it to about an eighth.
     * Use a fresh profile: rejected patterns are already gone from `all`. */
    profile(w, bins, -1, clip, w->one);
    detrend(w, bins, period(bins, cycles), w->one);
    const float power = fit(w->one, 0, bins, turns, 0).power;
    for (unsigned d = 2; d < 4; d++)
        for (float o = -1; o <= 1; o += 0.25f) {
            const float t = (cycles / (float)d + o) / (float)bins;
            if (t * (float)bins < 2.5f) continue;
            const struct fit r = fit(w->one, 0, bins, t, 0);
            if (r.n && r.power > 0.12f * power) return false;
        }
    /* Fast light: its window hides slow patterns, whose overtones reach up
     * here. Look for them again with a window four times as wide. */
    if (cycles > BAND_MAINS) {
        profile(w, bins, -1, clip, w->one);
        detrend(w, bins, period(bins, cycles * 0.2f), w->one);
        const float top = fit(w->one, 0, bins, turns, 0).power;
        for (unsigned d = 2; d < 9; d++)
            for (float o = -0.75f; o <= 0.75f; o += 0.25f)
                for (unsigned a = 1; a < d; a += d == 3 || d == 5 ? 1 : d) {
                    const struct fit r = fit(w->one, 0, bins, (cycles * (float)a / (float)d + o) / (float)bins, 0);
                    if (r.n && r.power > 0.08f * top) return false;
                }
    }
    /* Regular lines (mortar, slats) have sharp edges, so strong harmonics.
     * Judge them before edge limiting, which would round them off. */
    profile(w, bins, -1, false, w->one);
    detrend(w, bins, period(bins, cycles), w->one);
    const struct fit base = fit(w->one, 0, bins, turns, 0);
    float sharp = 0;
    for (unsigned h = 2; h < 6; h++)
        if (turns * (float)h < 0.45f) sharp += fit(w->one, 0, bins, turns * (float)h, 0).power;
    if (!base.n || sharp > 0.2f * base.power) return false;
    const float score = certainty(w, bins, cycles, clip, whole);
    if (score < (strict ? 11.0f : 7.0f)) return false;
    out->cycles = cycles; out->strength = strength; out->score = score;
    return true;
}

/* Strongest wave first; one that fails is removed and the search goes on. */
static bool search(struct band_work *w, unsigned bins, bool strict, bool clip, float lowest, float highest,
                   struct band_model *out, float *tried, unsigned *rejected)
{
    for (unsigned round = 0; round < 5; round++) {
        float best = 0, cycles = 0, wave = 0;
        profile(w, bins, -1, clip, w->all);
        detrend(w, bins, bins / 6, w->all);
        for (unsigned i = 0; i < round; i++)
            for (unsigned h = 1; h < 4; h++) {
                const float t = tried[i] * (float)h / (float)bins;
                const struct fit r = fit(w->all, 0, bins, t, 0);
                if (r.n) subtract(w->all, bins, t, 0, r);
            }
        for (float f = lowest; f < highest; f += 0.25f) {
            const struct fit r = fit(w->all, 0, bins, f / (float)bins, 0);
            if (r.n * 2 < bins) continue;
            const float p = r.power / (float)r.n;
            if (p > best) { best = p; cycles = f; wave = r.c * r.c + r.s * r.s; }
        }
        /* Half the weakest accepted wave: nothing left worth refining. */
        const float least = strict ? 0.005f : 0.003f;
        if (!(best > 0) || wave < least * least) return false;
        float step = 0.125f;
        for (unsigned i = 0; i < 7; i++, step *= 0.5f) {
            const float at = fit(w->all, 0, bins, cycles / (float)bins, 0).power;
            const float up = fit(w->all, 0, bins, (cycles + step) / (float)bins, 0).power;
            const float down = fit(w->all, 0, bins, (cycles - step) / (float)bins, 0).power;
            if (up > at && up >= down) cycles += step;
            else if (down > at) cycles -= step;
        }
        tried[round] = cycles;
        profile(w, bins, -1, clip, w->all);
        detrend(w, bins, period(bins, cycles), w->all);
        for (unsigned i = 0; i < round; i++) {
            const struct fit r = fit(w->all, 0, bins, tried[i] / (float)bins, 0);
            if (r.n) subtract(w->all, bins, tried[i] / (float)bins, 0, r);
        }
        bool echo = false;              /* a harmonic of a rejected pattern */
        for (unsigned i = 0; i < round; i++)
            for (unsigned a = 1; a < 5; a++)
                for (unsigned b = 1; b < 4; b++)
                    echo |= absf(cycles * (float)b - tried[i] * (float)a) < 1.2f * (float)b;
        if (!echo && cycles >= lowest - 0.3f && accept(w, bins, strict, clip, cycles, out)) {
            *rejected = round;
            return true;
        }
    }
    return false;
}

/* Light faster than the sampled rows shows up at a wrong, slow rate. Rows a
 * little further down then disagree about the phase; two distances, as either
 * alone misses some rates. */
static bool steady(const struct band_image *im, unsigned bins, bool clip, struct band_work *w, const struct band_model *m)
{
    const float turns = m->cycles / (float)bins;
    struct fit r[3];
    for (unsigned i = 0; i < 3; i++) {
        const unsigned down = i ? i + 1 : 0;
        if (i) sample(im, 4, down, w);     /* the first is still there */
        profile(w, bins, -1, clip, w->all);
        detrend(w, bins, period(bins, m->cycles), w->all);
        r[i] = fit(w->all, 0, bins, turns, (float)down / BAND_ROWS_PER_BIN);
    }
    return r[0].n && agrees(r[1], r[0].c, r[0].s, 0.6f, 1.6f, 0.4f) && agrees(r[2], r[0].c, r[0].s, 0.6f, 1.6f, 0.4f);
}

bool band_find(const struct band_image *im, enum band_mode mode, struct band_work *w, struct band_model *out)
{
    if (mode == BAND_OFF || !band_supported(im)) return false;
    const bool strict = mode == BAND_ALWAYS;
    const unsigned bins = sample(im, 4, 0, w);
    float tried[5];
    unsigned rejected = 0;
    bool clip = false, found = false;
    /* Mains light first, then fast LED light, where fine scene texture is
     * common and the strict limits always apply. */
    for (unsigned fast = 0; fast < 2 && !found; fast++)
        for (unsigned c = 0; c < 2 && !found; c++) {
            clip = c;
            found = fast ? search(w, bins, true, clip, BAND_MAINS, BAND_FASTEST, out, tried, &rejected)
                         : search(w, bins, strict, clip, strict ? 6.0f : 5.0f, BAND_MAINS, out, tried, &rejected);
        }
    if (!found || !steady(im, bins, clip, w, out)) return false;
    /* Fluorescent and LED light flickers differently per colour. */
    const float turns = out->cycles / (float)bins;
    for (unsigned site = 0; site < BAND_SITES; site++) {
        struct band_wave *v = out->site + site;
        sample(im, site, 0, w);
        profile(w, bins, -1, clip, w->all);
        detrend(w, bins, period(bins, out->cycles), w->all);
        const float row0 = (float)(site >> 1) / BAND_ROWS_PER_BIN;
        for (unsigned h = 0; h < BAND_HARMONICS; h++) v->c[h] = v->s[h] = 0;
        /* Alternate between the light and any rejected scene pattern so that
         * neither fit absorbs the other. */
        const unsigned passes = rejected ? 4 : 1;
        for (unsigned pass = 0; pass < passes; pass++) {
            for (unsigned i = 0; i < rejected; i++)
                for (unsigned h = 1; h < 5; h++) {
                    const float t = tried[i] * (float)h / (float)bins;
                    if (t > 0.45f) continue;
                    const struct fit r = fit(w->all, 0, bins, t, row0);
                    if (r.n) subtract(w->all, bins, t, row0, r);
                }
            for (unsigned h = 0; h < BAND_HARMONICS; h++) {
                const float t = turns * (float)(h + 1);
                if (t > 0.45f) continue;
                const struct fit r = fit(w->all, 0, bins, t, row0);
                if (!r.n) return false;
                const float size = rootf((v->c[h] + r.c) * (v->c[h] + r.c) + (v->s[h] + r.s) * (v->s[h] + r.s));
                if (size < 5 * rootf(2 * r.rest) / (float)r.n) {
                    if (!h) return false;
                    continue;
                }
                v->c[h] += r.c; v->s[h] += r.s;
                subtract(w->all, bins, t, row0, r);
            }
        }
        /* The window is a whole number of bins, not exactly one period: undo
         * the small share of the wave that its mean removed or added. */
        const float full = (float)(period(bins, out->cycles) / 2 * 2 + 1);
        for (unsigned h = 0; h < BAND_HARMONICS; h++) {
            const float half = 0.5f * turns * (float)(h + 1);
            if (half > 0.225f) continue;
            const float keep = 1 - sine(half * full) / (full * sine(half));
            v->c[h] /= keep; v->s[h] /= keep;
        }
        if (!(rootf(v->c[0] * v->c[0] + v->s[0] * v->s[0]) < 0.5f)) return false;
    }
    return true;
}

float band_level(const struct band_model *m, unsigned site, uint32_t row, uint32_t height)
{
    const struct band_wave *v = m->site + site;
    const float bins = (float)(height / BAND_ROWS_PER_BIN);
    const float t = m->cycles * ((float)row * (1.0f / BAND_ROWS_PER_BIN)) / bins;
    float level = 0;
    for (unsigned h = 0; h < BAND_HARMONICS; h++) {
        const float at = t * (float)(h + 1);
        level += v->c[h] * cosine(at) + v->s[h] * sine(at);
    }
    return expf_(level < -0.6f ? -0.6f : level > 0.47f ? 0.47f : level);
}

struct limits { int black, white, knee; };
static inline struct limits limits(unsigned format)
{
    return format ? (struct limits){1024, 16383, 11} : (struct limits){256, 4095, 9};
}

/* The gain fades out in the top eighth so clipped highlights stay neutral. */
void band_row_reference(uint8_t *row, uint32_t width, uint32_t format, int even, int odd)
{
    const struct limits l = limits(format);
    const unsigned bits = format == 2 ? 16 : format ? 14 : 12;
    for (unsigned x = 0; x < width; x++) {
        const int v = (int)pixel(row, x, format), g = (x & 1 ? odd : even) - 16384;
        int room = l.white - v;
        room = room < 0 ? 0 : room > 1 << l.knee ? 1 << l.knee : room;
        int d = ((v - l.black) * g + 8192) >> 14;
        d = (d * room + (1 << (l.knee - 1))) >> l.knee;
        int o = v + d;
        const int top = v > l.white ? v : l.white;
        o = o < 0 ? 0 : o > top ? top : o;
        if (format == 2) {
            row[2 * x] = (uint8_t)o; row[2 * x + 1] = (uint8_t)(o >> 8);
            continue;
        }
        const unsigned at = x * bits, end = 24 - bits - (at & 7), mask = ((1u << bits) - 1) << end;
        uint8_t *p = row + (at >> 3);
        for (unsigned i = 0; i < 3; i++) {
            const unsigned m = mask >> (16 - 8 * i) & 255;
            if (m) p[i] = (uint8_t)((p[i] & ~m) | (((unsigned)o << end) >> (16 - 8 * i) & m));
        }
    }
}

#ifdef __arm__
/* entry.S: packed 12/14-bit rows in d0-d15, four pixels at a time. */
struct row_constants { int16_t gain[4], black[4], white[4], cap[4]; int32_t zero[2]; uint32_t table[4]; int32_t shift[4]; };
extern void band_row12(uint8_t *row, uint32_t width, const struct row_constants *);
extern void band_row14(uint8_t *row, uint32_t width, const struct row_constants *);
#endif

void band_row(uint8_t *row, uint32_t width, uint32_t format, int even, int odd)
{
#ifdef __arm__
    if (format < 2) {
        const struct limits l = limits(format);
        struct row_constants k = {
            .table = {0xff000102, format ? 0xff010203 : 0xff000102, 0xff030405, format ? 0xffff0506 : 0xff030405},
            .shift = {8, format ? 14 : 20, format ? 12 : 8, format ? 18 : 20},
        };
        for (unsigned i = 0; i < 4; i++) {
            k.gain[i] = (int16_t)((i & 1 ? odd : even) - 16384);
            k.black[i] = (int16_t)l.black; k.white[i] = (int16_t)l.white; k.cap[i] = (int16_t)(1 << l.knee);
        }
        (format ? band_row14 : band_row12)(row, width, &k);
        return;
    }
#endif
    band_row_reference(row, width, format, even, odd);
}

void band_correct(const struct band_image *im, const struct band_model *m)
{
    const uint32_t stride = band_stride(im);
    for (uint32_t y = 0; y < im->height; y++) {
        const unsigned site = (y & 1) * 2;
        const int a = (int)(16384.0f / band_level(m, site, y, im->height) + 0.5f);
        const int b = (int)(16384.0f / band_level(m, site + 1, y, im->height) + 0.5f);
        if (a > 16360 && a < 16408 && b > 16360 && b < 16408) continue;
        band_row(im->data + y * stride, im->width, im->format, a, b);
    }
}

#define FINE_SCORE 0.33f         /* 79 real photos without bands: see README */
#define FINE_LEAST 0.0030f       /* +-0.3 percent; fainter is row noise */
#define FINE_FAINT 0.0015f      /* nobody sees +-0.15 percent */
#define FINE_EVEN 0.45f          /* 8 real photos with lamp bands: 0.61 or more, 122 without: 0.33 at most */
#include "fine.c"
#include "rows.c"
