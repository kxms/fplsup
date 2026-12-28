/* build: -Os */
/* Halation for fp L 3.02 JPEGs: the red glow around bright lights on film
 * without a remjet layer. DNG files stay as they are. */
#include "standalone.h"

enum { STILL_WIDTH = 2400, WIDTH_MAX = 9600, HEIGHT_MAX = 7168, CELLS = 300, REACH = 10, ROWS = 2 * REACH,
       LINES = 8, STRENGTHS = 4, CFG_MAGIC = 0x4f4c4148, WORK_LOAD = 1, WORK_SAVE = 2 };
#define CFG_PATH "\\fpSup\\HALO.CFG"

struct settings { uint32_t magic, strength, check; };
struct tint { int16_t round[8], y, unused[3], chroma[4]; };
struct state {
    struct worker worker;
    const struct service *svc;
    struct settings settings, card;
    struct row row;
    uint32_t touched;
    char value[8];
    /* one photo at a time: the encoder task is the only user */
    struct tint tint __attribute__((aligned(16)));
    int16_t weights[32];
    uint32_t sum[CELLS];
    uint8_t light[ROWS][CELLS];     /* a ring of cell rows */
    uint16_t near[CELLS], far[CELLS];
    uint16_t node[2][CELLS + 1];    /* glow at the corners of the cells */
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
extern void fpl_halo_hook(void);
extern void halo_gather(uint32_t *, const uint8_t *, uint32_t, uint32_t);
extern void halo_apply(uint8_t *, int32_t, int32_t, uint32_t, const int16_t *, const struct tint *);

/* ---- photos ---- */
/* Most red added by a large light, in levels: close to it and further out. */
static const uint16_t close_by[STRENGTHS] = {0, 34, 64, 104}, around[STRENGTHS] = {0, 26, 50, 84};

/* One line of cells, taken before any pixel near it is changed. */
static void gather(struct state *s, const uint8_t *image, uint32_t width, uint32_t height, uint32_t cell, uint32_t row)
{
    uint8_t *out = s->light[row % ROWS];
    const uint32_t cells = (width + cell - 1) / cell, top = row * cell;
    for (uint32_t i = 0; i < CELLS; i++) { s->sum[i] = 0; out[i] = 0; }
    if (top >= height) return;
    uint32_t lines = 0;
    for (uint32_t y = top + cell / 16; y < top + cell && y < height; y += cell / LINES, lines++)
        halo_gather(s->sum, image + 2 * width * y, width / 8, cell / 8);
    if (!lines) return;
    for (uint32_t i = 0; i < cells; i++) {
        if (!s->sum[i]) continue;
        const uint32_t across = i + 1 < cells ? cell : width - i * cell;
        /* The square root keeps small lamps exact enough in 8 bits. */
        out[i] = (uint8_t)(__builtin_sqrtf((float)s->sum[i] / (float)(across * lines * 1024)) * 255.0f + 0.5f);
    }
}
static uint32_t square(uint32_t v) { return v * v; }
/* Light brighter than a photo can show still glows, so weak glow is lifted.
 * This comes after the blur: a lamp looks the same wherever it falls. */
static float lift(uint32_t v) { return (float)v * 1.08f / ((float)v + 0.08f * 65025.0f); }
/* Glow along the upper edge of a row of cells, as far as the corners. */
static bool blur(struct state *s, uint32_t row, uint32_t cells, uint32_t strength, uint16_t *out)
{
    static const uint8_t near[3] = {10, 5, 1};                          /* / 32 */
    static const uint8_t far[REACH] = {27, 26, 22, 18, 13, 9, 6, 4, 2, 1};  /* / 256 */
    uint32_t any = 0;
    for (uint32_t i = 0; i < cells; i++) {
        uint32_t a = 0, b = 0;
        for (uint32_t k = 0; k < REACH; k++) {
            const uint32_t two = (row > k ? square(s->light[(row - 1 - k) % ROWS][i]) : 0) + square(s->light[(row + k) % ROWS][i]);
            b += two * far[k];
            if (k < 3) a += two * near[k];
        }
        s->near[i] = (uint16_t)(a >> 5); s->far[i] = (uint16_t)(b >> 8);
        any |= b;
    }
    if (!any) { for (uint32_t i = 0; i <= cells; i++) out[i] = 0; return false; }
    for (uint32_t i = 0; i <= cells; i++) {
        uint32_t a = 0, b = 0;
        for (uint32_t k = 0; k < REACH; k++) {
            const uint32_t left = i > k ? i - 1 - k : cells, right = i + k;
            if (left < cells) { b += s->far[left] * far[k]; if (k < 3) a += s->near[left] * near[k]; }
            if (right < cells) { b += s->far[right] * far[k]; if (k < 3) a += s->near[right] * near[k]; }
        }
        out[i] = (uint16_t)(128.0f * (lift(a >> 5) * (float)close_by[strength] + lift(b >> 8) * (float)around[strength]));
    }
    return true;
}
/* A black and white photo gets a white glow. */
static bool colourless(const uint8_t *image, uint32_t width, uint32_t height)
{
    for (uint32_t j = 0; j < 48; j++)
        for (uint32_t i = 0; i < 64; i++) {
            const uint8_t *p = image + 2 * width * ((2 * j + 1) * height / 96) + 4 * ((2 * i + 1) * width / 256);
            if (p[1] - 127u > 2 || p[3] - 127u > 2) return false;
        }
    return true;
}
void fpl_halo(const uint32_t *jpeg);
void fpl_halo(const uint32_t *jpeg)
{
    static const uint8_t spread[8][8] = {   /* ordered, so soft glow has no steps */
        {1, 65, 17, 81, 5, 69, 21, 85}, {97, 33, 113, 49, 101, 37, 117, 53}, {25, 89, 9, 73, 29, 93, 13, 77},
        {121, 57, 105, 41, 125, 61, 109, 45}, {7, 71, 23, 87, 3, 67, 19, 83}, {103, 39, 119, 55, 99, 35, 115, 51},
        {31, 95, 15, 79, 27, 91, 11, 75}, {127, 63, 111, 47, 123, 59, 107, 43}};
    struct state *s = fpl_state();
    const uint32_t strength = s->settings.strength, p = (uint32_t)(uintptr_t)jpeg;
    if (!strength || strength >= STRENGTHS || (p & 3) || p < 0x40000000u || (jpeg[0] & 3) || jpeg[0] < 0x40000000u) return;
    const uint32_t *image = (const uint32_t *)(uintptr_t)jpeg[0];
    const uint32_t width = image[0], height = image[1];
    if (width < STILL_WIDTH || width > WIDTH_MAX || (width & 7) || !height || height > HEIGHT_MAX) return;
    const uint32_t at = CALL(uint32_t (*)(uint32_t), 0xc042b240u)(image[7]);
    if (at < 0x40000000u || (at & 3) || at > 0x80000000u - 2 * width * height) return;

    /* The glow is as wide in every image size: 1/300 of the longer side per cell. */
    const uint32_t longer = width > height ? width : height;
    const uint32_t cell = 8 * ((longer + 2399) / 2400), cells = (width + cell - 1) / cell, rows = (height + cell - 1) / cell;
    for (uint32_t i = 0; i < cell; i++) s->weights[i] = (int16_t)((2 * i + 1) * 16384 / cell);

    CALL(void (*)(void), 0xc000e91cu)();                    /* the image came past the cache */
    uint8_t *y = (uint8_t *)(uintptr_t)(at + 0x80000000u);  /* cached view of the same memory */
    const bool grey = colourless(y, width, height);
    /* Light of (1, 0.28, 0.06) in Y, Cb and Cr; Q15. */
    s->tint.y = grey ? 16384 : 15400;
    for (unsigned i = 0; i < 4; i += 2) { s->tint.chroma[i] = grey ? 0 : -7570; s->tint.chroma[i + 1] = grey ? 0 : 12390; }

    for (uint32_t row = 0; row < REACH; row++) gather(s, y, width, height, cell, row);
    uint16_t *upper = s->node[0], *lower = s->node[1];
    bool above = blur(s, 0, cells, strength, upper);
    for (uint32_t row = 0; row < rows; row++) {
        gather(s, y, width, height, cell, row + REACH);     /* replaces row - REACH */
        const bool below = blur(s, row + 1, cells, strength, lower);
        const uint32_t top = row * cell;
        for (uint32_t k = 0; (above || below) && k < cell && top + k < height; k++) {
            const int32_t w = 2 * (int32_t)k + 1, whole = 2 * (int32_t)cell;
            for (unsigned i = 0; i < 8; i++) s->tint.round[i] = spread[k & 7][i];
            int32_t from = (upper[0] * (whole - w) + lower[0] * w) / whole;
            uint8_t *line = y + 2 * width * (top + k);
            for (uint32_t i = 0; i < cells; i++) {
                const int32_t to = (upper[i + 1] * (whole - w) + lower[i + 1] * w) / whole;
                const uint32_t left = width - i * cell;
                if (from | to) halo_apply(line + 2 * i * cell, from, to, (left < cell ? left : cell) / 8, s->weights, &s->tint);
                from = to;
            }
        }
        uint16_t *t = upper; upper = lower; lower = t;
        above = below;
    }
    CALL(void (*)(void), 0xc000e91cu)();                    /* hand it to the encoder */
}

/* ---- settings and menu ---- */
static void show(struct state *s)
{
    static const char names[STRENGTHS][8] = {"Off", "Soft", "Normal", "Strong"};
    for (unsigned i = 0; i < 8; i++) s->value[i] = names[s->settings.strength][i];
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->strength < STRENGTHS && c->check == checksum(&c->magic, 2) && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) {
        s->settings = *c;
        show(s);
    }
    if (jobs & WORK_SAVE) {
        *c = s->settings;
        c->check = checksum(&c->magic, 2);
        card_file(&s->worker, CFG_PATH, c, sizeof *c, true);
    }
}
static int next(void *arg)
{
    struct state *s = arg;
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    s->settings.strength = (s->settings.strength + 1) % STRENGTHS;
    show(s);
    request(&s->worker, WORK_SAVE);
    const uint32_t n = s->svc->page_count(s->svc);
    for (uint32_t i = 0; i < n; i++)
        if (s->svc->page_row(s->svc, i) == &s->row) s->svc->page_refresh(s->svc, (int)i);
    return 0;
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t call[2] = {0xe28d0008u, 0xeb0027c1u};
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->svc = svc; s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    show(s);
    fpl_set_state(s);
    svc->borrow(svc, block, block + whole);                 /* menu texts */
    flush();
    if (!jump(svc, 0xc0424af0u, call, (void *)(uintptr_t)fpl_halo_hook)) return 0;
    s->row = (struct row){.kind = ROW_ACTION, .title = "Halation", .value = s->value, .open = next, .arg = s};
    svc->page_add(svc, &s->row);
    request(&s->worker, WORK_LOAD);
    return 0;
}
