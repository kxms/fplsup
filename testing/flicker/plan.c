/* Carries out everything that was found, in one pass over the photo. Included
 * after fine.c. Until then band_find and rows_find divide their samples by the
 * light that is already known. */

/* The light at one row: fine bands at FINE_COLUMNS places, broad ones alike across the row. */
static void plan_levels(const struct band_image *im, const struct band_plan *p, uint32_t y, struct levels *l)
{
    const unsigned site = (y & 1) * 2;
    for (unsigned x = 0; x < 2; x++) l->broad[x] = p->broad ? band_level(p->broad, site + x, y, im->height) : 1;
    for (unsigned k = 0; k < FINE_COLUMNS; k++) l->fine[k][0] = l->fine[k][1] = 0;
    if (!p->fine) return;
    const struct fine_model *m = p->fine;
    const unsigned pairs = im->height / 2;
    const float at = (float)(y >> 1) * ((float)(FINE_NODES - 1) / (float)pairs), row = m->cycles / (float)im->height;
    const unsigned j = at < FINE_NODES - 1 ? (unsigned)at : FINE_NODES - 2;
    const float up = at - (float)j, down = 1 - up;
    const float tile = (float)(y >> 1) / (float)(pairs / FINE_TILES + 1) - 0.5f;
    const unsigned upper = tile < 0 ? 0 : tile < FINE_TILES - 2 ? (unsigned)tile : FINE_TILES - 2;
    const float lower = tile < 0 ? 0 : tile > FINE_TILES - 1 ? 1 : tile - (float)upper;
    for (unsigned h = 0; h < FINE_HARMONICS; h++) {
        if (!(m->over[h] > 0)) continue;
        const float t = row * (float)(h + 1) * (float)y, c = cosine(t), s = sine(t);
        struct fine_wave turn[2];
        for (unsigned x = 0; x < 2; x++) {
            const struct fine_wave a = m->site[site + x][h];
            turn[x] = (struct fine_wave){a.re * c - a.im * s, a.im * c + a.re * s};
        }
        for (unsigned k = 0; k < FINE_COLUMNS; k++) {
            const int16_t *a = p->light->map[h][k][j], *b = a + 2;
            const float re = ((float)a[0] * down + (float)b[0] * up) * (1.0f / 16384), im_ = ((float)a[1] * down + (float)b[1] * up) * (1.0f / 16384);
            l->fine[k][0] += re * turn[0].re - im_ * turn[0].im;
            l->fine[k][1] += re * turn[1].re - im_ * turn[1].im;
        }
    }
    for (unsigned k = 0; k < FINE_COLUMNS; k++) {
        const uint8_t *v = p->light->take[k];
        const float take = ((float)v[upper] + (float)(v[upper + 1] - v[upper]) * lower) * (1.0f / 128);
        l->fine[k][0] *= take; l->fine[k][1] *= take;
    }
}

static float plan_level(const struct levels *l, float x, unsigned odd)
{
    const unsigned k = x < 0 ? 0 : x > FINE_COLUMNS - 2 ? FINE_COLUMNS - 2 : (unsigned)x;
    const float right = x < 0 ? 0 : x > FINE_COLUMNS - 1 ? 1 : x - (float)k;
    const float v = 1 + l->fine[k][odd] + (l->fine[k + 1][odd] - l->fine[k][odd]) * right;
    return (v < 0.6f ? 0.6f : v > 1.6f ? 1.6f : v) * l->broad[odd];
}

static int plan_gain(const struct levels *l, unsigned k, unsigned odd)
{
    const float v = plan_level(l, (float)k, odd), g = (1 / (v < 0.55f ? 0.55f : v) - 1) * 32768;
    return (int)(g + (g < 0 ? -0.5f : 0.5f));
}

/* Only row noise in a 14-bit row: faster than band_line(), with the same result. */
static void shift(uint8_t *row, uint32_t width, const int16_t (*gains)[2], int offset)
{
#ifdef __arm__
    const int64_t all = offset * 0x0004001000400100;    /* the number at the place of each of 4 pixels */
    for (; width > 256; width -= 256, row += 448)
        if (band_add14(row, 32, all) & 0x8002000800200000) {
            band_add14(row, 32, -all);
            band_line(row, 256, 1, gains, 0, offset);
        }
#endif
    band_line(row, width, 1, gains, 0, offset);
}

/* A 12-bit row gets a part of a count: that part of its pixels one count, by chance. In
 * every 256 pixels their number is exact. Next to white or at a dead pixel a stretch is left as it was. */
#ifdef __arm__
extern uint32_t band_add12(uint8_t *row, uint32_t groups, const uint64_t *patterns, uint32_t less);
#else
static uint32_t band_add12(uint8_t *row, uint32_t groups, const uint64_t *patterns, uint32_t less)
{
    uint32_t high = 0;
    for (; groups; groups--, row += 6, patterns++) {
        uint64_t v = 0;
        for (unsigned i = 0; i < 8; i++) v = v << 8 | row[i];
        if (less) v -= *patterns;
        high |= (v & v << 1 & v << 2 & 0x8008008008000000u) != 0;       /* also what fell below 0 */
        if (!less) v += *patterns;
        for (unsigned i = 0; i < 8; i++) row[i] = (uint8_t)(v >> (56 - 8 * i));
    }
    return high;
}
#endif
enum { SPREAD = 256, SPREAD_GROUPS = SPREAD / 4 };
static void spread_order(uint8_t order[SPREAD])
{
    uint32_t r = 1;
    for (unsigned i = 0; i < SPREAD; i++) order[i] = (uint8_t)i;
    for (unsigned i = SPREAD - 1; i; i--) {
        r = r * 1664525u + 1013904223u;
        const unsigned j = (r >> 16) % (i + 1);
        const uint8_t v = order[i]; order[i] = order[j]; order[j] = v;
    }
}
static void spread(uint8_t *row, uint32_t width, uint32_t y, int offset, const uint8_t order[SPREAD])
{
    uint64_t patterns[SPREAD_GROUPS];
    const unsigned size = (unsigned)(offset < 0 ? -offset : offset), whole = size / ROWS_FINER, part = size % ROWS_FINER * (SPREAD / ROWS_FINER);
    unsigned at = y * 2654435761u >> 24;
    for (unsigned g = 0; g < SPREAD_GROUPS; g++) {
        uint32_t all[2];
        for (unsigned i = 0; i < 2; i++) {          /* two pixels: 24 bits */
            const uint32_t a = whole + (order[at++ & 255] < part), b = whole + (order[at++ & 255] < part);
            all[i] = a << 12 | b;
        }
        patterns[g] = (uint64_t)all[0] << 40 | (uint64_t)all[1] << 16;
    }
    for (; width; row += SPREAD / 2 * 3) {
        const uint32_t n = width < SPREAD ? width : SPREAD;
        if (band_add12(row, n / 4, patterns, offset < 0)) band_add12(row, n / 4, patterns, offset >= 0);
        width -= n;
    }
}

void plan_correct(const struct band_image *im, const struct band_plan *p)
{
    const uint32_t stride = band_stride(im), blocks = (im->width + FINE_BLOCK - 1) / FINE_BLOCK;
    int16_t gains[16384 / FINE_BLOCK][2];
    uint8_t left[16384 / FINE_BLOCK], part[16384 / FINE_BLOCK];     /* each block between two columns, in 1/128 */
    if (p->fine) for (unsigned b = 0; b < blocks; b++) {
        const float x = fine_column(im, ((float)b + 0.5f) * FINE_BLOCK);
        const unsigned k = x < 0 ? 0 : x > FINE_COLUMNS - 2 ? FINE_COLUMNS - 2 : (unsigned)x;
        left[b] = (uint8_t)k;
        part[b] = (uint8_t)(x < 0 ? 0 : x > FINE_COLUMNS - 1 ? 128 : (x - (float)k) * 128 + 0.5f);
    }
    const bool twelve = !im->format;
    uint8_t order[SPREAD];
    if (twelve && p->rows) spread_order(order);
    for (uint32_t y = 0; y < im->height; y++) {
        const int noise = p->rows ? p->rows->offset[y] : 0, offset = twelve ? 0 : noise;
        unsigned step = 0;
        gains[0][0] = gains[0][1] = 0;
        if (p->fine || p->broad) {
            struct levels l;
            plan_levels(im, p, y, &l);
            if (p->fine) {
                int at[FINE_COLUMNS][2];
                for (unsigned k = 0; k < FINE_COLUMNS; k++) { at[k][0] = plan_gain(&l, k, 0); at[k][1] = plan_gain(&l, k, 1); }
                for (unsigned b = 0; b < blocks; b++) {
                    const int *a = at[left[b]], *n = at[left[b] + 1], r = part[b];
                    gains[b][0] = (int16_t)(a[0] + (((n[0] - a[0]) * r + 64) >> 7));
                    gains[b][1] = (int16_t)(a[1] + (((n[1] - a[1]) * r + 64) >> 7));
                }
                step = sizeof gains[0];
            } else {
                gains[0][0] = (int16_t)plan_gain(&l, 0, 0); gains[0][1] = (int16_t)plan_gain(&l, 0, 1);
            }
        }
        uint8_t *const row = im->data + y * stride;
        if (twelve && noise) spread(row, im->width, y, noise, order);
        if (!offset && !step && !gains[0][0] && !gains[0][1]) continue;
        const int16_t (*const g)[2] = (const int16_t (*)[2])gains;
        /* From 32 on the numbers next to the top eighth would differ by one. */
        if (im->format == 1 && !step && !gains[0][0] && !gains[0][1] && (unsigned)(offset + 31) < 63) shift(row, im->width, g, offset);
        else band_line(row, im->width, im->format, g, step, offset);
    }
}
