/* Bands finer than about 64 rows: fast LED light. Included by band.c's users
 * after band.c, whose small helpers it shares. */

#define JUDGE_MOST 1.5f
#ifndef TRACE
#define TRACE(...) ((void)0)
#endif

/* Deviation of each row pair from its surroundings, per strip. site < 4 reads
 * one CFA site, site 4 all of them. Part 0: strips over the whole width,
 * 1 to 4: every fourth of four times as many columns. */
static unsigned fine_sample(const struct band_image *im, unsigned site, unsigned part, struct fine_work *w)
{
    enum { RING = 64, FULL = 2 * FINE_REACH + 1 };
    const unsigned stride = band_stride(im), pairs = im->height / 2, step = site < 4 ? 2 : 1;
    const int black = limits(im->format).black, high = im->format ? 15900 : 3975;
    /* Short runs spread over the whole strip: scene detail averages out. */
    const unsigned pitch = im->width / FINE_STRIPS & ~7u, apart = (part ? pitch / 4 : pitch) / (FINE_STRIP_PX / 8) & ~7u,
        first = part ? (part - 1) * (pitch / 4) & ~7u : 0;
    uint16_t (*ring)[RING] = w->ring;
    uint32_t sum[FINE_STRIPS], good[FINE_STRIPS], size[FINE_STRIPS], used[FINE_STRIPS];
    for (unsigned k = 0; k < FINE_STRIPS; k++) {
        sum[k] = good[k] = size[k] = used[k] = 0;
        for (unsigned i = 0; i < RING; i++) ring[k][i] = 0;
        for (unsigned b = 0; b < pairs; b++) w->strip[k][b] = -128;
    }
    for (unsigned b = 0; b < pairs; b++)
        for (unsigned k = 0; k < FINE_STRIPS; k++) {
            int total = 0, clipped = 0, count = 0;
            for (unsigned r = 0; r < 2; r++) {
                if (site < 4 && site >> 1 != r) continue;
                const uint8_t *row = im->data + (2 * b + r) * stride;
                for (unsigned g = 0; g < FINE_STRIP_PX / 8; g++) {
                    const unsigned x0 = first + k * pitch + g * apart;
                    for (unsigned x = x0 + (site < 4 ? site & 1 : 0); x < x0 + 8; x += step) {
                        const int v = (int)pixel(row, x, im->format);
                        clipped += v >= high;
                        total += v - black;
                        count++;
                    }
                }
            }
            /* 1/2 to 4 counts of resolution are plenty: the noise is larger. */
            const int mean = im->format ? total * 4 / count : total * 16 / count;
            const uint16_t now = clipped * 16 > count || mean < 24 ? 0 : (uint16_t)(mean > 65535 ? 65535 : mean);
            const uint16_t old = b >= FULL ? ring[k][(b - FULL) % RING] : 0;
            sum[k] += now; sum[k] -= old;
            good[k] += now != 0; good[k] -= old != 0;
            ring[k][b % RING] = now;
            if (b + 1 < FULL || good[k] * 4 < FULL * 3) continue;
            const uint16_t mid = ring[k][(b - FINE_REACH) % RING];
            if (!mid) continue;
            const float d = ((float)mid * (float)good[k] / (float)sum[k] - 1) * 1000;
            const int v = d > 127 ? 127 : d < -127 ? -127 : (int)(d + (d < 0 ? -0.5f : 0.5f));
            w->strip[k][b - FINE_REACH] = (int8_t)v;
            size[k] += (uint32_t)(v < 0 ? -v : v); used[k]++;
        }
    /* Scene edges count no more than ordinary rows. */
    for (unsigned k = 0; k < FINE_STRIPS; k++) {
        const int most = used[k] ? (int)(4 * size[k] / used[k]) + 1 : 0;
        for (unsigned b = 0; b < pairs; b++) {
            const int v = w->strip[k][b];
            if (v != -128) w->strip[k][b] = (int8_t)(v > most ? most : v < -most ? -most : v);
        }
    }
    return pairs;
}

static float angle(float y, float x)            /* turns */
{
    const float a = absf(x), b = absf(y), t = a > b ? b / a : b > 0 ? a / b : 0, q = t * t;
    float r = t * (0.15915494f + q * (-0.0529f + q * (0.0303f + q * (-0.0151f + q * 0.0036f))));
    if (b > a) r = 0.25f - r;
    if (x < 0) r = 0.5f - r;
    return y < 0 ? -r : r;
}

/* Strength and phase of one rate at each node: hat-shaped weights, so that
 * joining the nodes with straight lines rebuilds the wave. */
static void fine_nodes(const int8_t *v, unsigned pairs, float turns, struct fine_wave *z, float *weight)
{
    const float rc = cosine(turns), rs = sine(turns), scale = (float)(FINE_NODES - 1) / (float)pairs;
    float c = 0, s = 0;
    for (unsigned j = 0; j < FINE_NODES; j++) z[j].re = z[j].im = weight[j] = 0;
    for (unsigned b = 0; b < pairs; b++) {
        if (!(b & 63u)) { const float t = turns * ((float)b + 0.25f); c = cosine(t); s = sine(t); }
        if (v[b] != -128) {
            const float at = (float)b * scale, d = (float)v[b];
            const unsigned j = (unsigned)at;
            const float up = at - (float)j, down = 1 - up, x = d * c, y = d * s;
            z[j].re += down * x; z[j].im -= down * y; weight[j] += down;
            z[j + 1].re += up * x; z[j + 1].im -= up * y; weight[j + 1] += up;
        }
        const float t = c * rc - s * rs;
        s = s * rc + c * rs; c = t;
    }
    for (unsigned j = 0; j < FINE_NODES; j++) {
        const float k = weight[j] > 24 ? 0.002f / weight[j] : 0;
        z[j].re *= k; z[j].im *= k;
        weight[j] = k > 0;
    }
}

/* Light reaches the whole width with one phase: compare the strips. */
static bool fine_accept(const struct fine_work *w, unsigned pairs, float cycles, struct fine_model *out)
{
    struct fine_wave z[FINE_STRIPS][FINE_NODES], node[FINE_NODES];
    float weight[FINE_NODES];
    for (unsigned pass = 0; ; pass++) {
        float count[FINE_NODES], re = 0, im = 0, size = 0;
        for (unsigned j = 0; j < FINE_NODES; j++) count[j] = node[j].re = node[j].im = 0;
        for (unsigned k = 0; k < FINE_STRIPS; k++) {
            fine_nodes(w->strip[k], pairs, cycles / (float)pairs, z[k], weight);
            for (unsigned j = 0; j < FINE_NODES; j++) { node[j].re += z[k][j].re; node[j].im += z[k][j].im; count[j] += weight[j]; }
        }
        for (unsigned j = 0; j < FINE_NODES; j++) {
            if (count[j] > 0) { node[j].re /= count[j]; node[j].im /= count[j]; }
            if (!j) continue;
            const struct fine_wave a = node[j - 1], b = node[j];
            re += b.re * a.re + b.im * a.im; im += b.im * a.re - b.re * a.im;
            size += rootf((a.re * a.re + a.im * a.im) * (b.re * b.re + b.im * b.im));
        }
        if (!(size > 0)) return false;
        if (pass == 3) {
            if (!(rootf(re * re + im * im) > 0.6f * size && re > 0)) return false;
            break;
        }
        cycles += angle(im, re) * (FINE_NODES - 1);
        if (!(cycles > FINE_FIRST / 3 && cycles < (float)pairs * 0.4f)) return false;
    }
    float shared = 0, own = 0, power = 0;
    unsigned along = 0;
    for (unsigned k = 0; k < FINE_STRIPS; k++) {
        float with = 0;
        for (unsigned j = 0; j < FINE_NODES; j++) {
            const struct fine_wave a = z[k][j], rest = {FINE_STRIPS * node[j].re - a.re, FINE_STRIPS * node[j].im - a.im};
            with += a.re * rest.re + a.im * rest.im;
            own += a.re * a.re + a.im * a.im;
        }
        along += with > 0;
        shared += with;
    }
    for (unsigned j = 0; j < FINE_NODES; j++) power += node[j].re * node[j].re + node[j].im * node[j].im;
    out->cycles = cycles;
    out->strength = rootf(power / FINE_NODES);
    out->score = own > 0 ? shared / ((FINE_STRIPS - 1) * own) : 0;
    /* A lamp over a third of the frame: neighbours must agree almost perfectly. */
    for (unsigned k = 1; k < FINE_STRIPS; k++) {
        float ab = 0, aa = 0, bb = 0;
        for (unsigned j = 0; j < FINE_NODES; j++) {
            const struct fine_wave a = z[k - 1][j], b = z[k][j];
            ab += a.re * b.re + a.im * b.im; aa += a.re * a.re + a.im * a.im; bb += b.re * b.re + b.im * b.im;
        }
        if (ab > 0.9f * rootf(aa * bb) && ab > FINE_NODES * 0.01f * 0.01f) return true;
    }
    return along >= 4 && out->score > FINE_SCORE && out->strength > FINE_LEAST;
}

/* What the surroundings took from a wave of t periods per row. */
static float fine_kept(float t)
{
    const float full = 2 * FINE_REACH + 1; return 1 - sine(t * full) / (full * sine(t));
}

static float square(struct fine_wave a) { return a.re * a.re + a.im * a.im; }

/* The value that this share of the usable cells stays below. */
static float fine_typical(const float *v, unsigned n, float share)
{
    float low = 0, high = 1;
    for (unsigned i = 0; i < 18; i++) {
        const float mid = (low + high) * 0.5f;
        unsigned below = 0, all = 0;
        for (unsigned k = 0; k < n; k++) if (v[k] >= 0) { all++; below += v[k] < mid; }
        if ((float)below > share * (float)all) high = mid; else low = mid;
    }
    return low;
}

/* One rate in every cell of the frame. noise: what scene and grain show at two
 * rates close by, -1 where nothing could be measured. */
static void fine_look(const struct fine_work *w, unsigned pairs, float cycles, unsigned column, unsigned step, fine_map map, float noise[FINE_COLUMNS][FINE_NODES])
{
    const float aside = 24;       /* periods over the frame, three per node */
    for (unsigned k = 0; k < FINE_STRIPS; k++) {
        struct fine_wave a[FINE_NODES], b[FINE_NODES];
        float weight[FINE_NODES];
        fine_nodes(w->strip[k], pairs, (cycles - aside) / (float)pairs, a, weight);
        fine_nodes(w->strip[k], pairs, (cycles + aside) / (float)pairs, b, weight);
        fine_nodes(w->strip[k], pairs, cycles / (float)pairs, map[column + k * step], weight);
        for (unsigned j = 0; j < FINE_NODES; j++)
            noise[column + k * step][j] = weight[j] > 0 ? (square(a[j]) + square(b[j])) * 0.5f : -1;
    }
}

/* Light touches everything: the share of all cells that clearly show the rate
 * at about the usual strength. Scene detail fills only some, chance one in six.
 * Lamps may differ in phase from strip to strip, so only steps down a strip
 * refine the rate. */
static float fine_even(struct fine_work *w, unsigned pairs, float *cycles)
{
    for (unsigned pass = 0; ; pass++) {
        fine_look(w, pairs, *cycles, 0, 1, w->next, w->noise[0]);
        if (pass == 3) break;
        float re = 0, im = 0;
        for (unsigned k = 0; k < FINE_STRIPS; k++) for (unsigned j = 1; j < FINE_NODES; j++) {
            const struct fine_wave a = w->next[k][j - 1], b = w->next[k][j];
            if (w->noise[0][k][j] < 0 || w->noise[0][k][j - 1] < 0) continue;
            const float g = 1 / (1e-6f + w->noise[0][k][j] + w->noise[0][k][j - 1]);
            re += g * (b.re * a.re + b.im * a.im); im += g * (b.im * a.re - b.re * a.im);
        }
        *cycles += angle(im, re) * (FINE_NODES - 1);
        if (!(*cycles > FINE_FIRST / 3 && *cycles < (float)pairs * 0.4f)) return 0;
    }
    float v[FINE_STRIPS * FINE_NODES];
    const struct fine_wave *z = &w->next[0][0];
    const float *noise = &w->noise[0][0][0];
    const unsigned cells = FINE_STRIPS * FINE_NODES;
    unsigned usable = 0, clear = 0;
    for (unsigned i = 0; i < cells; i++) v[i] = noise[i] < 0 ? -1 : square(z[i]) * 1000;
    const float size = fine_typical(v, cells, 0.5f);
    for (unsigned i = 0; i < cells; i++) if (v[i] >= 0) {
        usable++;
        clear += v[i] > 3000 * noise[i] && v[i] > 0.1f * size && v[i] < 10 * size;
    }
    TRACE("  even %.1f: %.2f of %u, %.2f%%\n", *cycles, usable ? (float)clear / (float)usable : 0, usable, 100 * rootf(size * 0.001f));
    if (size < 1000 * FINE_FAINT * FINE_FAINT) return 0;
    return usable * 3 > cells ? (float)clear / (float)usable : 0;
}

/* Joins the cells: noisy ones follow their neighbours, clear ones stay as they
 * are. Returns the strength of the typical cell, above: over its noise. */
static float fine_join(struct fine_work *w, unsigned h, float *above)
{
    float v[FINE_COLUMNS * FINE_NODES];
    const float *noise = &w->noise[h][0][0];
    const unsigned cells = FINE_COLUMNS * FINE_NODES;
    struct fine_wave (*map)[FINE_NODES] = w->map[h], *z = &map[0][0], *to = &w->next[0][0];
    float size = 0;
    /* A lamp may light a small part of the frame: then the brightest fifth decides. */
    for (float share = 0.5f; share < 0.9f; share += 0.3f) {
        for (unsigned i = 0; i < cells; i++) v[i] = noise[i] < 0 ? -1 : square(z[i]) * 1000;
        size = fine_typical(v, cells, share) * 0.001f;
        for (unsigned i = 0; i < cells; i++) v[i] = noise[i] < 0 ? -1 : noise[i] * 1000;
        *above = size / (fine_typical(v, cells, share) * 0.001f + 1e-9f);
        if (h || *above >= 3) break;
    }
    for (unsigned i = 0; i < cells; i++) {
        const float s = square(z[i]), most = 6 * size;
        v[i] = noise[i] < 0 ? 0 : size / (size + 3 * noise[i] + 1e-12f);
        if (s > most) { const float g = rootf(most / s); z[i].re *= g; z[i].im *= g; v[i] *= g * g; }
    }
    struct fine_wave mean = {0, 0};
    float total = 0;
    for (unsigned i = 0; i < cells; i++) { mean.re += v[i] * z[i].re; mean.im += v[i] * z[i].im; total += v[i]; }
    if (!(total > 0)) return 0;
    mean.re /= total; mean.im /= total;
    for (int c = 0; c < FINE_COLUMNS; c++) for (int j = 0; j < FINE_NODES; j++) {
        struct fine_wave sum = {0.02f * mean.re, 0.02f * mean.im};
        float all = 0.02f;
        for (int a = c - 1; a <= c + 1; a++) for (int b = j - 1; b <= j + 1; b++) {
            if (a < 0 || b < 0 || a >= FINE_COLUMNS || b >= FINE_NODES) continue;
            const float k = v[a * FINE_NODES + b] * (a == c && b == j ? 1 : a == c || b == j ? 0.12f : 0.04f);
            const struct fine_wave n = map[a][b];
            sum.re += k * n.re; sum.im += k * n.im; all += k;
        }
        to[c * FINE_NODES + j] = (struct fine_wave){sum.re / all, sum.im / all};
    }
    for (unsigned i = 0; i < cells; i++) z[i] = to[i];
    return rootf(size);
}

/* Do no harm: the map is coarse, and next to an edge a lamp's share can change
 * at once. Tile by tile, how much of the planned wave is really there? */
static void fine_judge(const struct band_image *im, struct fine_work *w, const struct fine_model *m)
{
    const unsigned pairs = im->height / 2, tall = pairs / FINE_TILES + 1;
    const float span = (float)(FINE_NODES - 1) / (float)pairs, turns = m->cycles / (float)pairs;
    for (unsigned quarter = 0; quarter < 4; quarter++) {
        fine_sample(im, 4, 1 + quarter, w);
        for (unsigned k = 0; k < FINE_STRIPS; k++) for (unsigned t = 0; t < FINE_TILES; t++) {
            const unsigned column = quarter + 4 * k;
            float dd = 0, dp = 0, pp = 0, n = 0;
            for (unsigned b = t * tall; b < (t + 1) * tall && b < pairs; b++) {
                if (w->strip[k][b] == -128) continue;
                const float at = (float)b * span;
                const unsigned j = (unsigned)at;
                const float up = at - (float)j, d = (float)w->strip[k][b] * 0.001f;
                float wave = 0;
                for (unsigned h = 0; h < FINE_HARMONICS; h++) {
                    if (!(m->over[h] > 0)) continue;
                    const struct fine_wave a = w->map[h][column][j], e = w->map[h][column][j + 1];
                    const float q = turns * (float)(h + 1) * ((float)b + 0.25f);
                    wave += (a.re + (e.re - a.re) * up) * cosine(q) - (a.im + (e.im - a.im) * up) * sine(q);
                }
                dd += d * d; dp += d * wave; pp += wave * wave; n++;
            }
            float take = 1;
            if (n > 24 && pp > 0) {
                const float g = dp / pp, rest = dd - g * dp, doubt = rest / (n * pp);
                const float off = (g - 1) * (g - 1);
                /* Only a clear difference counts; its size is scene and grain. */
                take = off > 2 * doubt ? 1 + (g - 1) * (1 - 2 * doubt / off) : 1;
                take = take < 0 ? 0 : take > JUDGE_MOST ? JUDGE_MOST : take;
            }
            w->take[column][t] = take;
        }
    }
}

/* From the raw maps to what fine_correct needs. */
static bool fine_finish(const struct band_image *im, struct fine_work *w, struct fine_model *out)
{
    const unsigned pairs = im->height / 2;
    const float row = out->cycles / (float)im->height;
    for (unsigned h = 0; h < FINE_HARMONICS; h++) {
        const float t = row * (float)(h + 1);
        float above = 0;
        out->over[h] = t < 0.23f ? fine_join(w, h, &above) : 0;
        TRACE("  over %u: %.2f%% above %.1f\n", h + 1, 100 * out->over[h], above);
        if (above < 2) out->over[h] = 0;
    }
    if (!(out->over[0] > 0)) return false;
    out->strength = out->over[0];
    for (unsigned site = 0; site < BAND_SITES; site++) {
        fine_sample(im, site, 1, w);
        for (unsigned h = 0; h < FINE_HARMONICS; h++) {
            struct fine_wave *share = &out->site[site][h];
            share->re = share->im = 0;
            if (!(out->over[h] > 0)) continue;
            const float t = row * (float)(h + 1), size = out->over[h] * out->over[h];
            float re = 0, im_ = 0, own = 0, map = 0;
            for (unsigned k = 0; k < FINE_STRIPS; k++) {
                struct fine_wave z[FINE_NODES];
                float weight[FINE_NODES];
                fine_nodes(w->strip[k], pairs, t * 2, z, weight);
                for (unsigned j = 0; j < FINE_NODES; j++) {
                    const float noise = w->noise[h][4 * k][j];
                    if (noise < 0 || !(weight[j] > 0)) continue;
                    const float trust = size / (size + 3 * noise);
                    const struct fine_wave m = w->map[h][4 * k][j];
                    re += trust * (z[j].re * m.re + z[j].im * m.im);
                    im_ += trust * (z[j].im * m.re - z[j].re * m.im);
                    own += trust * square(z[j]); map += trust * square(m);
                }
            }
            const float like = own > 0 && map > 0 ? (re * re + im_ * im_) / (own * map) : 0;
            const float d = t * ((float)(site >> 1) - 0.5f), c = cosine(d), s = sine(d);
            TRACE("  site %u over %u: %.2f %.2f like %.2f\n", site, h + 1, map > 0 ? re / map : 0, map > 0 ? im_ / map : 0, like);
            if (map > 0 && like > 0.2f) {
                const float kept = 1 / (map * fine_kept(t));
                re *= kept; im_ *= kept;
                *share = (struct fine_wave){re * c + im_ * s, im_ * c - re * s};
            }
            /* Light changes green too; the sensor's own row noise shows in dim red and blue only. */
            else if (!h && (site == 1 || site == 2)) return false;
            else share->re = h ? 0 : 1;     /* too dim to measure alone: the common wave */
        }
    }
    fine_judge(im, w, out);
    return true;
}

bool fine_find(const struct band_image *im, struct fine_work *w, struct fine_model *out)
{
    if (!band_supported(im)) return false;
    const unsigned pairs = fine_sample(im, 4, 0, w), part = pairs / 8;
    unsigned rates = ((unsigned)((float)pairs * 0.4f) - FINE_FIRST) / FINE_STEP;
    if (rates > FINE_RATES) rates = FINE_RATES;
    for (unsigned b = 0; b < pairs; b++) {
        int sum = 0, n = 0;
        for (unsigned k = 0; k < FINE_STRIPS; k++) if (w->strip[k][b] != -128) { sum += w->strip[k][b]; n++; }
        w->all[b] = (int16_t)(n * 2 >= FINE_STRIPS ? sum * 16 / n : 0);
    }
    for (unsigned i = 0; i < rates; i++) {
        const float k = 2 * cosine((float)(FINE_FIRST + i * FINE_STEP) / (float)pairs);
        float power = 0;
        for (unsigned g = 0; g < 8; g++) {
            const int16_t *v = w->all + g * part;
            float a = 0, b = 0;
            for (unsigned j = 0; j < part; j++) { const float t = (float)v[j] + k * a - b; b = a; a = t; }
            power += a * a + b * b - k * a * b;
        }
        w->power[i] = power;
    }
    /* Peaks over their neighbourhood. */
    unsigned peak[4] = {0}, seen[16], peaks = 0;
    float high[16];
    float best[4] = {0};
    for (unsigned i = 2; i + 2 < rates; i++) {
        const float p = w->power[i];
        if (p < w->power[i - 1] || p < w->power[i + 1]) continue;
        float sum = 0; unsigned n = 0;
        for (unsigned j = i > 24 ? i - 24 : 0; j < rates && j <= i + 24; j++)
            if (j + 3 < i || j > i + 3) { sum += w->power[j]; n++; }
        const float ratio = p * (float)n / (sum + 1);
        if (ratio < 2.5f) continue;
        if (peaks < 16) { high[peaks] = ratio; seen[peaks++] = i; }
        for (unsigned a = 0; a < 4; a++) if (ratio > best[a]) {
            for (unsigned b = 3; b > a; b--) { best[b] = best[b - 1]; peak[b] = peak[b - 1]; }
            best[a] = ratio; peak[a] = i;
            break;
        }
    }
    bool found = false;
    for (unsigned a = 0; a < 4 && !found && best[a] > 0; a++) {
        const float f = (float)(FINE_FIRST + peak[a] * FINE_STEP);
        float rate = f;
        found = fine_accept(w, pairs, f, out);
        const bool even = fine_even(w, pairs, &rate) > FINE_EVEN;
        TRACE("peak %.0f ratio %.1f: %d %.1f %.2f%% score %.2f\n", f, best[a], found, out->cycles, 100 * out->strength, out->score);
        if (even) { found = true; out->cycles = rate; }
        /* An overtone can be the strongest: look for the pulse rate itself. */
        for (unsigned d = 3; d > 1 && found; d--) {
            if (out->cycles < (float)(d * FINE_FIRST)) continue;
            struct fine_model lower;
            rate = out->cycles / (float)d;
            if (fine_even(w, pairs, &rate) > FINE_EVEN && absf(rate * (float)d - out->cycles) < 3 * (float)d) { out->cycles = rate; break; }
            if (even || !fine_accept(w, pairs, out->cycles / (float)d, &lower) ||
                lower.score < 0.6f * out->score || lower.strength < 0.3f * out->strength) continue;
            out->cycles = lower.cycles; out->score = lower.score;
            break;
        }
        /* The overtone of a broader band belongs to band_find, with its base. */
        for (unsigned d = 2; d < 4 && found && out->cycles < (float)(d * FINE_FIRST); d++) {
            struct fine_model lower;
            rate = out->cycles / (float)d;
            if (fine_even(w, pairs, &rate) > FINE_EVEN && absf(rate * (float)d - out->cycles) < 3 * (float)d) return false;
            if (fine_accept(w, pairs, out->cycles / (float)d, &lower) && lower.strength > 0.5f * out->strength) return false;
        }
        /* Level lines in the scene (bricks, slats) make a whole comb of peaks. */
        if (found && !even) {
            unsigned others = 0;
            for (unsigned i = 0; i < peaks; i++) {
                const float m = (float)(FINE_FIRST + seen[i] * FINE_STEP) / out->cycles;
                others += high[i] > 0.2f * best[a] && absf(m - (float)(int)(m + 0.5f)) * out->cycles > 10;
            }
            if (others > 4) return false;
        }
    }
    if (!found) return false;
    TRACE("found %.1f\n", out->cycles);
    for (unsigned quarter = 0; quarter < 4; quarter++) {
        fine_sample(im, 4, 1 + quarter, w);
        for (unsigned h = 0; h < FINE_HARMONICS; h++)
            fine_look(w, pairs, out->cycles * (float)(h + 1), quarter, 4, w->map[h], w->noise[h]);
    }
    return fine_finish(im, w, out);
}

void fine_correct(const struct band_image *im, const struct fine_work *w, const struct fine_model *m)
{
    const uint32_t stride = band_stride(im), blocks = im->width / FINE_BLOCK, bytes = stride / (im->width / 8) * (FINE_BLOCK / 8);
    const float span = (float)(FINE_NODES - 1) / (float)(im->height / 2), row = m->cycles / (float)im->height;
    const float pitch = (float)FINE_COLUMNS / (float)im->width;
    for (uint32_t y = 0; y < im->height; y++) {
        const float at = (float)(y >> 1) * span;
        const unsigned j = at < FINE_NODES - 1 ? (unsigned)at : FINE_NODES - 2;
        const float up = at - (float)j, down = 1 - up;
        float level[FINE_COLUMNS][2];
        for (unsigned k = 0; k < FINE_COLUMNS; k++) level[k][0] = level[k][1] = 0;
        const float tile = (float)(y >> 1) / (float)(im->height / 2 / FINE_TILES + 1) - 0.5f;
        const unsigned upper = tile < 0 ? 0 : tile < FINE_TILES - 2 ? (unsigned)tile : FINE_TILES - 2;
        const float lower = tile < 0 ? 0 : tile > FINE_TILES - 1 ? 1 : tile - (float)upper;
        for (unsigned h = 0; h < FINE_HARMONICS; h++) {
            if (!(m->over[h] > 0)) continue;
            const float t = row * (float)(h + 1) * (float)y, c = cosine(t), s = sine(t);
            struct fine_wave turn[2];
            for (unsigned x = 0; x < 2; x++) {
                const struct fine_wave a = m->site[(y & 1) * 2 + x][h];
                turn[x] = (struct fine_wave){a.re * c - a.im * s, a.im * c + a.re * s};
            }
            for (unsigned k = 0; k < FINE_COLUMNS; k++) {
                const struct fine_wave a = w->map[h][k][j], b = w->map[h][k][j + 1];
                const float re = a.re * down + b.re * up, im_ = a.im * down + b.im * up;
                level[k][0] += re * turn[0].re - im_ * turn[0].im;
                level[k][1] += re * turn[1].re - im_ * turn[1].im;
            }
        }
        for (unsigned k = 0; k < FINE_COLUMNS; k++) {
            const float take = w->take[k][upper] + (w->take[k][upper + 1] - w->take[k][upper]) * lower;
            level[k][0] *= take; level[k][1] *= take;
        }
        uint8_t *to = im->data + y * stride;
        for (unsigned b = 0; b < blocks; b++, to += bytes) {
            const float x = ((float)b + 0.5f) * FINE_BLOCK * pitch - 0.5f;
            const unsigned k = x < 0 ? 0 : x > FINE_COLUMNS - 2 ? FINE_COLUMNS - 2 : (unsigned)x;
            const float right = x < 0 ? 0 : x > FINE_COLUMNS - 1 ? 1 : x - (float)k;
            int gain[2];
            for (unsigned c = 0; c < 2; c++) {
                const float v = 1 + level[k][c] + (level[k + 1][c] - level[k][c]) * right;
                gain[c] = (int)(16384 / (v < 0.6f ? 0.6f : v > 1.6f ? 1.6f : v) + 0.5f);
            }
            band_row(to, b + 1 < blocks ? FINE_BLOCK : im->width - b * FINE_BLOCK, im->format, gain[0], gain[1]);
        }
    }
}
