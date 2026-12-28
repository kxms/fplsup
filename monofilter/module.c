/* Color filters for the Monochrome mode of the fp L 3.02: yellow, orange, red,
 * green and blue, like glass filters in front of black-and-white film.
 * Monochrome and its nine tonings have rows of their own in the two color
 * matrix tables. Stock, the rows are neutral and the picture turns grey later.
 * Here all three outputs get the same mix of red, green and blue instead, as
 * the camera's own Duotone rows do. */
#include "standalone.h"

enum { TABLES = 2, MODES = 10, ROW_WORDS = 6, WORDS = MODES * ROW_WORDS, ONE = 512,
       FILTERS = 6, STRENGTHS = 3, CFG_MAGIC = 0x4e4f4d31, WORK_LOAD = 1, WORK_SAVE = 2 };
#define CFG_PATH "\\fpSup\\MONO.CFG"

struct settings { uint32_t magic, filter, strength, check; };
struct state {
    struct worker worker;
    const struct service *svc;
    struct settings settings, card;
    struct row rows[2];
    const char *strengths[STRENGTHS];
    uint32_t touched;
    char filter[16];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

/* ---- color tables ---- */
/* A row is the key of the mode and nine signed 16-bit numbers, 512 = 1.0. */
static const uint32_t table[TABLES] = {0xc0b6fab0u, 0xc0b70140u};
static const uint8_t keys[MODES] = {0x01, 0x10, 0x16, 0x02, 0x11, 0x12, 0x13, 0x17, 0x14, 0x15};
#define PAIR(a, b) ((uint32_t)(uint16_t)(a) | (uint32_t)(uint16_t)(b) << 16)
static const uint32_t stock[TABLES][ROW_WORDS - 1] = {
    {PAIR(512, 0), PAIR(0, 512), PAIR(0, 0), PAIR(512, 0), PAIR(0, 0)},
    {PAIR(366, 146), PAIR(0, 512), PAIR(0, 0), PAIR(491, 0), PAIR(21, 0)},
};

/* Red, green, blue; each adds up to 512, so greys keep their brightness.
 * "plain" is ordinary brightness, where a filter of no strength would end. */
static const int16_t plain[3] = {153, 301, 58};
static const int16_t mix[FILTERS][3] = {
    {153, 301, 58}, {282, 282, -52}, {435, 128, -51}, {594, -41, -41}, {20, 492, 0}, {20, 150, 342}};
static const uint8_t twentieths[STRENGTHS] = {12, 20, 27};

static void apply(const struct state *s)
{
    uint32_t words[TABLES][ROW_WORDS - 1];
    if (!s->settings.filter) {
        for (unsigned t = 0; t < TABLES; t++)
            for (unsigned i = 0; i < ROW_WORDS - 1; i++) words[t][i] = stock[t][i];
    } else {
        const int16_t *m = mix[s->settings.filter];
        const int32_t k = twentieths[s->settings.strength];
        const int32_t r = plain[0] + (m[0] - plain[0]) * k / 20, b = plain[2] + (m[2] - plain[2]) * k / 20, g = ONE - r - b;
        /* each output lists its own color first, then the others in order */
        for (unsigned t = 0; t < TABLES; t++) {
            words[t][0] = PAIR(r, g); words[t][1] = PAIR(b, g); words[t][2] = PAIR(r, b);
            words[t][3] = PAIR(b, r); words[t][4] = PAIR(g, 0);
        }
    }
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    for (unsigned t = 0; t < TABLES; t++)
        for (unsigned m = 0; m < MODES; m++)
            for (unsigned i = 0; i < ROW_WORDS - 1; i++) WORD(table[t] + 4 * (m * ROW_WORDS + 1 + i)) = words[t][i];
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
}

/* ---- settings ---- */
static void show(struct state *s)
{
    static const char names[FILTERS][8] = {"Off", "Yellow", "Orange", "Red", "Green", "Blue"};
    for (unsigned i = 0; i < 8; i++) s->filter[i] = names[s->settings.filter][i];
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->filter < FILTERS && c->strength < STRENGTHS && c->check == checksum(&c->magic, 3) &&
        !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) {
        s->settings = *c;
        show(s);
        apply(s);
    }
    if (jobs & WORK_SAVE) {
        *c = s->settings;
        c->check = checksum(&c->magic, 3);
        card_file(&s->worker, CFG_PATH, c, sizeof *c, true);
    }
}
static void changed(struct state *s)
{
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    show(s);
    apply(s);
    request(&s->worker, WORK_SAVE);
}

/* ---- menu ---- */
static int next_filter(void *arg)
{
    struct state *s = arg;
    s->settings.filter = (s->settings.filter + 1) % FILTERS;
    changed(s);
    const uint32_t n = s->svc->page_count(s->svc);
    for (uint32_t i = 0; i < n; i++)
        if (s->svc->page_row(s->svc, i) == s->rows) s->svc->page_refresh(s->svc, (int)i);
    return 0;
}
static int strength_get(void *arg) { return (int)((struct state *)arg)->settings.strength; }
static int strength_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v >= STRENGTHS) return -1;
    s->settings.strength = (uint32_t)v;
    changed(s);
    return 0;
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->svc = svc; s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    s->settings.strength = 1;
    show(s);
    svc->borrow(svc, block, block + whole);             /* menu texts */
    flush();
    for (unsigned t = 0; t < TABLES; t++) {
        uint32_t rows[WORDS];
        for (unsigned i = 0; i < WORDS; i++) rows[i] = i % ROW_WORDS ? stock[t][i % ROW_WORDS - 1] : keys[i / ROW_WORDS];
        if (svc->claim(svc, table[t], sizeof rows, rows, EXCLUSIVE) != 0) return 0;
    }
    s->strengths[0] = "Soft"; s->strengths[1] = "Normal"; s->strengths[2] = "Strong";
    s->rows[0] = (struct row){.kind = ROW_ACTION, .title = "Mono Filter", .value = s->filter, .open = next_filter, .arg = s};
    s->rows[1] = (struct row){.kind = ROW_LIST, .n_choices = STRENGTHS, .title = "Filter Strength", .get = strength_get,
        .set = strength_set, .choices = s->strengths, .arg = s};
    svc->page_add(svc, s->rows);
    svc->page_add(svc, s->rows + 1);
    request(&s->worker, WORK_LOAD);
    return 0;
}
