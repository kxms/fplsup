/* Film grain for fp L 3.02 JPEGs, with its own strength and size for every
 * colour mode or LUT. DNG files stay as they are. */
#include "menu.h"

enum { STILL_WIDTH = 2400, WIDTH_MAX = 9536, HEIGHT_MAX = 7168,
       CFG_MAGIC = 0x314e5247, REMEMBERED = 48, STRENGTHS = 5, SIZES = 3,
       WORK_LOAD = 1, WORK_SAVE = 2, NATIVE = 16 };
#define CFG_PATH "\\fpSup\\GRAIN.CFG"

/* Kept per colour: which one, strength | size << 8. */
struct settings { uint32_t magic, count; struct { uint32_t colour, value; } entry[REMEMBERED]; uint32_t check; };
_Static_assert(!(sizeof(struct settings) & 3), "settings are words");

struct state {
    struct worker worker;
    const struct service *svc;
    struct settings settings, card;
    struct menu menu;
    struct row rows[3];
    const char *sizes[SIZES], *names[1];
    struct menu_window strengths;
    uint32_t colour;                /* the one the menu shows */
    uint32_t touched, seed;
    char name[32];
    int8_t noise[4 * WIDTH_MAX + 64] __attribute__((aligned(16)));
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = 0;      /* nearly 40 KB: in the camera's own memory instead */

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
extern void fpl_grain_hook(void);
extern void grain_row(int8_t *, uint32_t, uint32_t *, int8_t *const *, uint32_t);
extern void grain_double(int8_t *, const int8_t *, const int8_t *, uint32_t);
extern void grain_add(uint8_t *, const int8_t *, uint32_t, uint32_t);

/* ---- which colour is selected ---- */
#define COLOUR_SETTING 0xc31ab9a8u
enum { COLS_ID = 0x534c4f43, COLS_MAGIC = 0x31414c43, CLIENT_MAGIC = 0x31434c43, LUT_ID = 0x3454554c, LUT_MAGIC = 0x3143434c };
/* fpSup/colshare/colshare.h, the first words of struct cols_api */
struct colours { uint32_t magic, version, add, changed, set_record; int (*shown)(const struct colours *, uint32_t *, uint32_t *); };

static bool readable(uint32_t a) { return !(a & 3) && a >= 0x40000000u; }
static void copy_text(char *to, const char *from, unsigned room)
{
    unsigned n = 0;
    for (; n + 1 < room && from[n] >= 32 && from[n] < 127; n++) to[n] = from[n];
    to[n] = 0;
}
/* The LUT module lists the names of its rows next to its COL-Share client
 * (fpSup/lut/native/cols.h). Both magics have to match. */
static const char *lut_name(const struct colours *api, uint32_t key)
{
    const uint32_t *w = (const uint32_t *)(const void *)api;
    for (unsigned i = 12; i < 160; i++) {
        /* memory only, directly or through its cached view */
        if (!readable(w[i]) || (w[i] & 0x7fffffffu) < 0x40001000u || (w[i] & 0x7fffffffu) >= 0x7fff0000u) continue;
        const uint32_t *client = (const uint32_t *)(uintptr_t)w[i], *lut = client - 30;
        if (client[0] != CLIENT_MAGIC || client[2] != LUT_ID || lut[0] != LUT_MAGIC || lut[2] > 12) continue;
        for (unsigned j = 0; j < lut[2]; j++)
            if (lut[3 + j] == key) return (const char *)(client + 14) + 32 * j;
    }
    return 0;
}
/* Returns an identity that survives a restart and fills in the name. */
static uint32_t selected(const struct state *s, char *name)
{
    static const char names[NATIVE][16] = {"Standard", "Vivid", "Neutral", "Portrait", "Landscape", "Cinematic",
        "Teal and Orange", "Sunset Red", "Forest Green", "FOV Class. Blue", "FOV Class. Yel.", "Monochrome", "Off",
        "Powder Blue", "Duotone", "Warm Gold"};
    const struct colours *api = s->svc->find(s->svc, COLS_ID);
    uint32_t owner = 0, key = 0;
    if (api && api->magic == COLS_MAGIC && api->shown(api, &owner, &key)) {
        const char *lut = owner == LUT_ID ? lut_name(api, key) : 0;
        if (!lut) {                 /* another module's colour, or an unknown LUT version */
            copy_text(name, "LUT  ", 32);
            name[4] = (char)('A' + (key & 15));
            return (owner ^ key * 16777619u) | 1u << 31;
        }
        copy_text(name, lut, 32);
        uint32_t h = 2166136261u;
        for (const char *c = name; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
        return h | 1u << 31;
    }
    /* The camera's own way to read a setting (c0059fc8). */
    const uint32_t count = CALL(uint32_t (*)(uint32_t), WORD(WORD(COLOUR_SETTING + 12) + 28))(COLOUR_SETTING);
    const uint32_t at = CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t), 0xc008d608u)(COLOUR_SETTING, 0xffff, count, 0x80000001u);
    const uint32_t v = CALL(uint32_t (*)(uint32_t, uint32_t), 0xc0068620u)(COLOUR_SETTING, at);
    if (v >= NATIVE) { copy_text(name, "Other", 32); return NATIVE; }
    copy_text(name, names[v], 32);
    return v;
}

/* ---- settings ---- */
enum { SIZE_DEFAULT = 1 };
static uint32_t recall(const struct state *s, uint32_t colour)
{
    for (unsigned i = 0; i < s->settings.count; i++)
        if (s->settings.entry[i].colour == colour) return s->settings.entry[i].value;
    return SIZE_DEFAULT << 8;
}
static void remember(struct state *s, uint32_t colour, uint32_t value)
{
    struct settings *t = &s->settings;
    unsigned i = 0;
    while (i < t->count && t->entry[i].colour != colour) i++;
    if (i == REMEMBERED) {          /* full: forget the oldest */
        for (i = 1; i < REMEMBERED; i++) t->entry[i - 1] = t->entry[i];
        i--;
    }
    t->entry[i].value = value;
    t->entry[i].colour = colour;
    if (i == t->count) t->count = i + 1;
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    request(&s->worker, WORK_SAVE);
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card;
    const unsigned words = sizeof *c / 4 - 1;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->count <= REMEMBERED && c->check == checksum((const uint32_t *)(const void *)c, words)) {
        bool good = true;
        for (unsigned i = 0; i < c->count; i++) good &= (c->entry[i].value & 255) < STRENGTHS && c->entry[i].value >> 8 < SIZES;
        if (good && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) s->settings = *c;
    }
    if (jobs & WORK_SAVE) {
        *c = s->settings;
        c->check = checksum((const uint32_t *)(const void *)c, words);
        card_file(&s->worker, CFG_PATH, c, sizeof *c, true);
    }
}

/* ---- menu ---- */
enum { ROW_COLOUR, ROW_SIZE, ROW_STRENGTH };
/* True when another colour is selected now; then the other two rows are drawn
 * again. The caller's own row is being drawn anyway. */
static bool update(struct state *s, uint32_t row)
{
    const uint32_t colour = selected(s, s->name);
    if (colour == s->colour) return false;
    s->colour = colour;
    for (uint32_t i = 0; i < 3; i++) if (i != row) menu_refresh(&s->menu, i);
    return true;
}
static int colour_get(void *arg) { update(arg, ROW_COLOUR); return 0; }
static int colour_set(void *arg, int v) { update(arg, ROW_COLOUR); return v ? -1 : 0; }
static int size_get(void *arg)
{
    struct state *s = arg;
    update(s, ROW_SIZE);
    return (int)(recall(s, s->colour) >> 8);
}
/* A press meant for the colour shown before only brings the page up to date. */
static int size_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v >= SIZES) return -1;
    if (update(s, ROW_SIZE)) return -1;
    remember(s, s->colour, (recall(s, s->colour) & 255) | (uint32_t)v << 8);
    return 0;
}
static int strength_get(void *arg)
{
    static const char words[STRENGTHS][8] = {"Off", "Light", "Medium", "Strong", "Extra"};
    struct state *s = arg;
    update(s, ROW_STRENGTH);
    return menu_window(&s->strengths, words[0], sizeof words[0], STRENGTHS, recall(s, s->colour) & 255);
}
static int strength_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 2) return -1;
    if (update(s, ROW_STRENGTH)) return -1;
    remember(s, s->colour, (recall(s, s->colour) & ~255u) | (s->strengths.first + (uint32_t)v));
    return 0;
}

/* ---- photos ---- */
/* Q15 factors for a grain of 5, 9, 14 and 21 levels (standard deviation) in
 * middle grey, for fine, medium and coarse grain; test_grain.py measures them. */
static const uint16_t factor[SIZES][STRENGTHS - 1] = {{94, 169, 263, 394}, {103, 185, 288, 432}, {168, 303, 471, 706}};

void fpl_grain(const uint32_t *jpeg, uint32_t caller);
void fpl_grain(const uint32_t *jpeg, uint32_t caller)
{
    struct state *s = fpl_state();
    if (caller != 0xc0424af8u || !readable((uint32_t)(uintptr_t)jpeg) || !readable(jpeg[0])) return;
    const uint32_t *image = (const uint32_t *)(uintptr_t)jpeg[0];
    const uint32_t width = image[0], height = image[1];
    if (width < STILL_WIDTH || width > WIDTH_MAX || (width & 1) || !height || height > HEIGHT_MAX) return;
    char name[32];
    const uint32_t value = recall(s, selected(s, name)), strength = value & 255, size = value >> 8;
    if (!strength || strength >= STRENGTHS || size >= SIZES) return;
    const uint32_t at = CALL(uint32_t (*)(uint32_t), 0xc042b240u)(image[7]);
    if (at < 0x40000000u || (at & 3) || at > 0x80000000u - 2 * width * height) return;

    /* Seeded by the clock: every photo gets its own grain. */
    uint32_t seed[4], x = microseconds() ^ s->seed;
    for (unsigned i = 0; i < 4; i++) { x = (x ^ x >> 15) * 0x2c1b3c6du + 0x9e3779b9u; seed[i] = x ? x : 1; }
    s->seed = x;
    const bool fine = size == 0, wide = size == 2;
    const uint32_t step = fine ? WIDTH_MAX : WIDTH_MAX / 2, blocks = ((fine ? width : width / 2) + 15) / 16;
    int8_t *lines[4], *row[2], *full = s->noise + (fine ? 2 : 3) * WIDTH_MAX;
    for (unsigned i = 0; i < 4; i++) lines[i] = s->noise + (fine ? i & 1 : i) * step;
    row[0] = s->noise + 2 * WIDTH_MAX; row[1] = row[0] + WIDTH_MAX / 2;
    const uint32_t scale = factor[size][strength - 1];

    CALL(void (*)(void), 0xc000e91cu)();                /* the image came past the cache */
    uint8_t *y = (uint8_t *)(uintptr_t)(at + 0x80000000u);  /* cached view of the same memory */
    for (unsigned i = 0; i < 6; i++) {                  /* fill the earlier rows */
        grain_row(row[i & 1], blocks, seed, lines, wide);
        int8_t *t = lines[2]; lines[2] = lines[3]; lines[3] = t;
    }
    for (uint32_t line = 0; line < height; line++, y += 2 * width) {
        if (fine) grain_row(full, blocks, seed, lines, 0);
        else {
            if (line & 1) {                             /* between two rows of grain */
                int8_t *t = row[0]; row[0] = row[1]; row[1] = t;
                grain_row(row[1], blocks, seed, lines, wide);
                t = lines[2]; lines[2] = lines[3]; lines[3] = t;
            }
            grain_double(full, line & 1 ? row[0] : row[1], row[1], blocks);
        }
        grain_add(y, full, width / 16, scale);
        for (uint32_t i = width & ~15u; i < width; i++) {
            const int32_t v = y[2 * i], add = (full[i] * (v * (255 - v) >> 8) * (int32_t)scale + 16384) >> 15;
            y[2 * i] = (uint8_t)(v + add < 0 ? 0 : v + add > 255 ? 255 : v + add);
        }
    }
    CALL(void (*)(void), 0xc000e91cu)();                /* hand it to the encoder */
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t encoder[2] = {0xe92d41f0u, 0xe24dd03cu};
    const uint32_t whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = spare(sizeof *s);
    if (!s) return 0;
    s->svc = svc; s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    s->colour = ~0u;
    copy_text(s->name, "Other", sizeof s->name);
    fpl_set_state(s);
    svc->borrow(svc, block, block + whole);             /* menu texts */
    svc->borrow(svc, s, s + 1);
    flush();
    if (!jump(svc, 0xc042ea00u, encoder, (void *)(uintptr_t)fpl_grain_hook)) return 0;
    s->names[0] = s->name;
    s->sizes[0] = "Fine"; s->sizes[1] = "Medium"; s->sizes[2] = "Coarse";
    s->rows[ROW_COLOUR] = (struct row){.kind = ROW_LIST, .n_choices = 1, .title = "Grain Color", .get = colour_get, .set = colour_set,
        .choices = s->names, .arg = s};
    s->rows[ROW_SIZE] = (struct row){.kind = ROW_LIST, .n_choices = SIZES, .title = "Grain Size", .get = size_get, .set = size_set,
        .choices = s->sizes, .arg = s};
    s->rows[ROW_STRENGTH] = (struct row){.kind = ROW_LIST, .n_choices = 3, .title = "Grain Strength", .get = strength_get, .set = strength_set,
        .choices = s->strengths.choices, .arg = s};
    menu_scroll(&s->menu, ROW_STRENGTH, &s->strengths);
    menu_start(&s->menu, svc, "Film Grain", s->rows, 3);
    request(&s->worker, WORK_LOAD);
    return 0;
}
