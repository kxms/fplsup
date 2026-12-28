/* Readout noise: a small offset shared by a whole sensor row. Included after
 * band.c. Works on every pixel, so the inner loops are in entry.S. */
#ifdef __arm__
extern uint32_t band_sum14(const uint8_t *row, uint32_t width);
extern void band_add14(uint8_t *row, uint32_t width, int offset);
#else
static uint32_t band_sum14(const uint8_t *row, uint32_t width)
{
    uint32_t sum = 0;
    for (unsigned x = 0; x < width; x++) sum += pixel(row, x, 1);
    return sum;
}
static void band_add14(uint8_t *row, uint32_t width, int offset)
{
    for (unsigned x = 0; x < width; x += 4) {
        uint64_t all = 0;
        for (unsigned i = 0; i < 4; i++) {
            int v = (int)pixel(row, x + i, 1);
            if (v < 16383) v = v + offset < 0 ? 0 : v + offset > 16383 ? 16383 : v + offset;
            all = all << 14 | (unsigned)v;
        }
        for (unsigned i = 0; i < 7; i++) row[x / 4 * 7 + i] = (uint8_t)(all >> (48 - 8 * i));
    }
}
#endif

/* Each row is compared with the rows of the same colours 2 and 4 further up
 * and down, in 32 columns. Interleaved halves of the columns must agree: only
 * their common part is the row's own offset. Returns that part in counts. */
float rows_find(const struct band_image *im, struct rows_work *w)
{
    const unsigned stride = band_stride(im), wide = im->width / ROWS_COLUMNS & ~7u, bytes = wide / 4 * 7;
    if (im->format != 1 || !band_supported(im)) return 0;
    uint32_t (*ring)[ROWS_COLUMNS] = w->ring;
    float size[ROWS_COLUMNS];
    const float unit = 0.25f / (float)wide;
    for (unsigned k = 0; k < ROWS_COLUMNS; k++) size[k] = 8;
    for (unsigned y = 0; y < im->height; y++) {
        const uint8_t *row = im->data + y * stride;
        uint32_t *now = ring[y & 15];
        for (unsigned k = 0; k < ROWS_COLUMNS; k++, row += bytes) now[k] = band_sum14(row, wide);
        w->half[0][y] = w->half[1][y] = 0;
        if (y < 8) continue;
        const uint32_t *a = ring[(y - 8) & 15], *b = ring[(y - 6) & 15], *c = ring[(y - 4) & 15], *d = ring[(y - 2) & 15];
        for (unsigned h = 0; h < 2; h++) {
            float sum = 0, weight = 0;
            for (unsigned k = h; k < ROWS_COLUMNS; k += 2) {
                float e = (float)(int32_t)(4 * c[k] - a[k] - b[k] - d[k] - now[k]) * unit;
                const float most = 4 * size[k];
                e = e > most ? most : e < -most ? -most : e;
                const float g = 1 / (size[k] * size[k]);    /* detailed columns count little */
                sum += e * g; weight += g;
                size[k] += (absf(e) - size[k]) * 0.03125f + 0.001f;
            }
            const float v = 16 * sum / weight;
            w->half[h][y - 4] = (int16_t)(v > 1600 ? 1600 : v < -1600 ? -1600 : v);
        }
    }
    float total = 0;
    unsigned parts = 0;
    for (unsigned from = 0; from < im->height; from += ROWS_PART) {
        const unsigned to = from + ROWS_PART < im->height ? from + ROWS_PART : im->height;
        float both = 0, all = 0;
        for (unsigned y = from; y < to; y++) {
            const float a = w->half[0][y], b = w->half[1][y];
            both += a * b; all += (a + b) * (a + b) * 0.25f;
        }
        const float share = both > 0 && all > 0 ? both / all : 0, n = (float)(to - from);
        const float most = 3.5f * rootf(all / n);           /* more is a line in the scene */
        for (unsigned y = from; y < to; y++) {
            const float v = 0.5f * (float)(w->half[0][y] + w->half[1][y]);
            w->half[0][y] = (int16_t)(absf(v) > most ? 0 : v * share);
        }
        total += rootf(both / n); parts++;
    }
    return total / (16 * (float)parts);
}

void rows_correct(const struct band_image *im, const struct rows_work *w)
{
    const unsigned stride = band_stride(im);
    for (unsigned y = 0; y < im->height; y++) {
        const int v = w->half[0][y], offset = -((v + 8) >> 4);
        if (offset) band_add14(im->data + y * stride, im->width, offset);
    }
}
