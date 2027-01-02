/* Readout noise: a small offset shared by a whole sensor row. Included after
 * band.c. Looks at every pixel, so the inner loop is in entry.S. */
#ifdef __arm__
extern void band_bytes(const uint8_t *row, uint32_t groups, uint16_t out[16]);
extern void band_judge(const uint32_t *const rows[5], float size[ROWS_COLUMNS], float unit, float out[4]);
#else
static void band_judge(const uint32_t *const rows[5], float size[ROWS_COLUMNS], float unit, float out[4])
{
    for (unsigned h = 0; h < 4; h++) out[h] = 0;
    for (unsigned k = 0; k < ROWS_COLUMNS; k++) {
        float e = (float)(int32_t)(4 * rows[2][k] - rows[0][k] - rows[1][k] - rows[3][k] - rows[4][k]) * unit;
        const float most = 4 * size[k];
        e = e > most ? most : e < -most ? -most : e;
        const float g = 1 / (size[k] * size[k]);    /* detailed columns count little */
        out[k & 1] += e * g; out[2 + (k & 1)] += g;
        size[k] += (absf(e) - size[k]) * 0.03125f + 0.001f;
    }
}
static void band_bytes(const uint8_t *row, uint32_t groups, uint16_t out[16])
{
    static const uint8_t down[8] = {8, 2, 8, 4, 8, 6, 8, 8};
    for (unsigned i = 0; i < 16; i++) out[i] = 0;
    for (; groups; groups--, row += 7)
        for (unsigned i = 0; i < 7; i++) { out[i] = (uint16_t)(out[i] + row[i]); out[8 + i] = (uint16_t)(out[8 + i] + (row[i] >> down[i])); }
}
#endif

/* Sums of the even and odd columns of packed 14-bit pixels. */
static void row_sums(const uint8_t *row, unsigned width, uint32_t sum[2])
{
    sum[0] = sum[1] = 0;
    for (unsigned groups = width / 4; groups; ) {
        const unsigned part = groups < 256 ? groups : 256;
        uint16_t t[16];
        band_bytes(row, part, t);
        const uint16_t *u = t + 8;              /* upper parts: 6, 4 and 2 bits */
        sum[0] += ((uint32_t)t[0] << 6) + u[1] + ((uint32_t)(t[3] - 16u * u[3]) << 10) + ((uint32_t)t[4] << 2) + u[5];
        sum[1] += ((uint32_t)(t[1] - 4u * u[1]) << 12) + ((uint32_t)t[2] << 4) + u[3] + ((uint32_t)(t[5] - 64u * u[5]) << 8) + t[6];
        row += part * 7; groups -= part;
    }
}

/* The offsets of 14-bit photos are in counts. One count of 12 bits is more than the noise
 * of a row, so there they are in ROWS_FINER parts of a count: plan.c spreads them. */
enum { ROWS_FINER = 32 };
/* Each row is compared with the rows of the same colours 2 and 4 further up
 * and down, in 32 columns. Interleaved halves of the columns must agree: only
 * their common part is the row's own offset. Returns that part in counts of 14 bits. */
float rows_find(const struct band_image *im, struct rows_work *w, const struct band_plan *plan)
{
    const bool twelve = !im->format;
    const unsigned stride = band_stride(im), wide = im->width / ROWS_COLUMNS & ~7u, bytes = twelve ? wide / 2 * 3 : wide / 4 * 7;
    if (im->format > 1 || !band_supported(im)) return 0;
    const bool light = plan->fine || plan->broad;
    const float black = (float)(limits(im->format).black * (int)(wide / 2)), parts_of = twelve ? 64 : 16;
    float size[ROWS_COLUMNS], total = 0;
    const float unit = 0.25f / (float)wide;
    unsigned parts = 0;
    for (unsigned k = 0; k < ROWS_COLUMNS; k++) size[k] = 8;
    for (unsigned y = 0; y < im->height + 4; y++) {
        const bool inside = y < im->height;
        if (inside) {
            const uint8_t *row = im->data + y * stride;
            struct levels l;
            float gain[2] = {1, 1};
            if (light) {
                plan_levels(im, plan, y, &l);
                gain[0] = 1 / l.broad[0]; gain[1] = 1 / l.broad[1];
            }
            for (unsigned k = 0; k < ROWS_COLUMNS; k++, row += bytes) {
                uint32_t sum[2];
                if (twelve) { struct taken t; take(row, 0, wide / 8, 8, 0, &t); sum[0] = t.sum[0]; sum[1] = t.sum[1]; }
                else row_sums(row, wide, sum);
                if (light) {
                    if (plan->fine) for (unsigned c = 0; c < 2; c++)
                        gain[c] = 1 / plan_level(&l, fine_column(im, ((float)k + 0.5f) * (float)wide), c);
                    w->ring[y & 15][k] = (uint32_t)(int32_t)(((float)sum[0] - black) * gain[0] + ((float)sum[1] - black) * gain[1]);
                } else w->ring[y & 15][k] = sum[0] + sum[1];
            }
        }
        if (y < 4) continue;
        const unsigned at = (y - 4) % ROWS_PART;        /* the row that can now be judged */
        w->half[0][at] = w->half[1][at] = 0;
        if (inside && y >= 8) {
            const uint32_t *rows[5];
            float sum[4];                           /* of both halves of the columns, and their weights */
            for (unsigned i = 0; i < 5; i++) rows[i] = w->ring[(y - 8 + 2 * i) & 15];
            band_judge(rows, size, unit, sum);
            for (unsigned h = 0; h < 2; h++) {
                const float v = parts_of * sum[h] / sum[2 + h];
                w->half[h][at] = (int16_t)(v > 1600 ? 1600 : v < -1600 ? -1600 : v);
            }
        }
        if (at + 1 < ROWS_PART && y + 1 < im->height + 4) continue;
        const unsigned n = at + 1, from = y - 4 - at;
        float both = 0, all = 0;
        for (unsigned i = 0; i < n; i++) {
            const float a = w->half[0][i], b = w->half[1][i];
            both += a * b; all += (a + b) * (a + b) * 0.25f;
        }
        const float share = both > 0 && all > 0 ? both / all : 0;
        const float most = 3.5f * rootf(all / (float)n);    /* more is a line in the scene */
        for (unsigned i = 0; i < n; i++) {
            const float v = 0.5f * (float)(w->half[0][i] + w->half[1][i]);
            const int part = absf(v) > most ? 0 : (int)(v * share);
            const int up = twelve ? part / (64 / ROWS_FINER) : (part + 8) >> 4;
            w->offset[from + i] = (int8_t)-(up > 127 ? 127 : up < -127 ? -127 : up);
        }
        total += rootf(both / (float)n); parts++;
    }
    return total / (16 * (float)parts);                         /* 64 to a count of 12 bits is the same */
}
