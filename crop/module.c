/* XPan crop (65:24) and crop lines for the fp L 3.02.
 * XPan takes the place of the camera's 21:9 ratio while it is switched on, so
 * development, live view, focus areas and file data all follow through the
 * camera's own code. Crop lines keep the whole picture visible in live view,
 * for every aspect ratio. The histogram moves below a wide picture. */
#include "menu.h"
#include "histogram.h"

enum { SIZES = 5, WIDE = 5, STOCK_ROWS = 35, STOCK_RATIOS = 8, CFG_MAGIC = 0x504f5243, WORK_LOAD = 1, WORK_SAVE = 2 };
#define CFG_PATH "\\fpSup\\CROP.CFG"

struct settings { uint32_t magic, xpan, view, check; };
enum { VIEW_LINES = 1, VIEW_HIGH = 2 };           /* settings.view; HIGH: leave the histogram in the picture */
struct size { uint32_t width, height, step, ratio; };
struct state {
    struct worker worker;
    struct settings settings, card;
    struct menu menu;
    struct row rows[3];
    const char *views[2];
    uint32_t touched;
    uint32_t low[PAGES];                /* where each page has the histogram now */
    uint32_t work[PAGE_BYTES / 4];
    struct size sizes[STOCK_ROWS + SIZES];
    uint32_t ratios[STOCK_RATIOS + 1][2];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_show_lines(uint32_t);
extern void fpl_wide_hook(void);
extern void fpl_tall_hook(void);
extern void fpl_page_hook(void);
extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);

/* ---- what 21:9 means: changed with the switch ---- */
static const uint16_t width[SIZES] = {9520, 6240, 4768, 3840, 1920}, height[SIZES] = {3512, 2304, 1760, 1416, 712};
static const struct { uint32_t address; uint16_t stock, xpan; } words[] = {
    {0xc0b84708u, 21, 65}, {0xc0b8470cu, 9, 24},        /* the ratio itself, c02df048 */
    {0xc09a54b8u, 4080, 3512}, {0xc09a5608u, 2672, 2304}, {0xc09a55b4u, 2040, 1760}, {0xc09a5560u, 1648, 1416}, {0xc09a550cu, 824, 712}, /* development, c02c8650 */
    {0xc0b852bcu, 4080, 3512}, {0xc0b852f4u, 2672, 2304}, {0xc0b8532cu, 2040, 1760}, {0xc0b85364u, 1648, 1416}, {0xc0b8539cu, 824, 712}, /* place in the full picture, c02df7e0 */
    {0xc0737c28u, 4080, 3512}, {0xc0737c30u, 2672, 2304}, {0xc0737c38u, 2040, 1760}, {0xc0737c40u, 1648, 1416}, {0xc0737c48u, 824, 712}, /* image size setting, c0088ee0 */
    {0xc0bf5808u, 694, 598}, {0xc0cea2d4u, 80, 68},     /* playback */
};
enum { WORDS = sizeof words / sizeof *words };

/* Colours of the live view frame, c02fb898: "mov r0, #n" with n from the
 * palette at c0b89e1c (0 black, 2 thin black, 3 white, 5 thin white). */
static const struct { uint32_t address; uint8_t stock, lines; } colours[] = {
    {0xc02fb9c8u, 2, 0},                                /* bars, when not already black */
    {0xc02fb9e4u, 0, 3}, {0xc02fb9f8u, 5, 3},           /* lines */
};
enum { COLOURS = sizeof colours / sizeof *colours, MOV_R0 = 0xe3a00000 };

/* "21 : 9" in the camera's menus, texts 0292 and 0900 in each of the 17 languages:
 * eight bytes from the zero before it to the zero after it. */
static const uint32_t names[] = {
    0xc0d74620u, 0xc0d80408u, 0xc0d910b8u, 0xc0d9cda8u, 0xc0dad30cu, 0xc0db87a8u,
    0xc0dc9320u, 0xc0dd5198u, 0xc0de6458u, 0xc0df2928u, 0xc0e03a44u, 0xc0e0f818u,
    0xc0e207f4u, 0xc0e2c9c8u, 0xc0e3df48u, 0xc0e4a6c4u, 0xc0e5b840u, 0xc0e67650u,
    0xc0e781d4u, 0xc0e83b84u, 0xc0e94a68u, 0xc0ea0e64u, 0xc0eb2088u, 0xc0ebe2bcu,
    0xc0ed17e0u, 0xc0ee0f50u, 0xc0ef24dcu, 0xc0efd510u, 0xc0f0e0f0u, 0xc0f1a314u,
    0xc0f2af34u, 0xc0f36858u, 0xc0f46bbcu, 0xc0f51bfcu,
};
enum { NAMES = sizeof names / sizeof *names };
static const uint32_t ratio_name[2][2] = {{0x20313200u, 0x0039203au}, {0x61505800u, 0x0000006eu}};      /* 21 : 9, XPan */

static void apply(const struct state *s)
{
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    for (unsigned i = 0; i < WORDS; i++) WORD(words[i].address) = s->settings.xpan ? words[i].xpan : words[i].stock;
    for (unsigned i = 0; i < NAMES; i++) for (unsigned k = 0; k < 2; k++) WORD(names[i] + 4 * k) = ratio_name[s->settings.xpan][k];
    const bool lines = s->settings.view & VIEW_LINES;
    fpl_show_lines(lines);
    for (unsigned i = 0; i < COLOURS; i++) WORD(colours[i].address) = MOV_R0 | (lines ? colours[i].lines : colours[i].stock);
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
}

/* ---- known picture sizes: always the stock ones and XPan ---- */
enum { SIZE_TABLE = 0xc0b85048, RATIO_TABLE = 0xc0b85278 };
static const struct { uint32_t address, stock; } code[] = {
    {0xc02df5e8u, 0xe305c048u}, {0xc02df5ecu, 0xe34cc0b8u},     /* movw/movt r12, sizes */
    {0xc02df768u, 0xe305a278u}, {0xc02df76cu, 0xe34ca0b8u},     /* movw/movt r10, ratios */
    {0xc02df798u, 0xe305a278u}, {0xc02df79cu, 0xe34ca0b8u},
    {0xc02df5f4u, 0xe28cee23u},                                 /* add lr, r12, #35 * 16 */
    {0xc02df7c4u, 0xe3530008u},                                 /* cmp r3, #8 */
};
enum { CODE = sizeof code / sizeof *code };
static uint32_t half(uint32_t stock, uint32_t value)            /* another 16-bit number for movw or movt */
{
    return (stock & 0xfff0f000u) | (value & 0xf000u) << 4 | (value & 0xfffu);
}
static void extend(struct state *s)
{
    for (unsigned i = 0; i < STOCK_ROWS * 4; i++) ((uint32_t *)s->sizes)[i] = WORD(SIZE_TABLE + 4 * i);
    for (unsigned i = 0; i < SIZES; i++) s->sizes[STOCK_ROWS + i] = (struct size){width[i], height[i], i, WIDE};
    for (unsigned i = 0; i < STOCK_RATIOS * 2; i++) s->ratios[i / 2][i % 2] = WORD(RATIO_TABLE + 4 * i);
    s->ratios[STOCK_RATIOS][0] = 0x402d5555u;                   /* 65 / 24 as a float */
    s->ratios[STOCK_RATIOS][1] = WIDE;
    flush();
    const uint32_t sizes = (uint32_t)(uintptr_t)s->sizes, ratios = (uint32_t)(uintptr_t)s->ratios;
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    for (unsigned i = 0; i < 6; i++) {
        const uint32_t to = i < 2 ? sizes : ratios;
        WORD(code[i].address) = half(code[i].stock, i & 1 ? to >> 16 : to & 0xffffu);
    }
    WORD(code[6].address) = 0xe28cee28u;                        /* 40 * 16 */
    WORD(code[7].address) = 0xe3530009u;
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
}

/* ---- histogram ---- */
void fpl_page(const char *name);
void __attribute__((used)) fpl_page(const char *name)   /* a page is about to be read */
{
    struct state *s = fpl_state();
    for (unsigned n = 0; name && n < PAGES; n++) {
        unsigned i = 0;
        while (pages[n].name[i] && pages[n].name[i] == name[i]) i++;
        if (pages[n].name[i] != name[i]) continue;
        const void *const all = CALL(const void *(*)(void), 0xc0021b20u)();      /* the camera's settings */
        const bool low = !(s->settings.view & VIEW_HIGH) && CALL(const uint32_t *(*)(const void *), 0xc0021b60u)(all)[15] == RATIO_WIDE;
        if (low != s->low[n]) page_place(pages + n, low);
        s->low[n] = low;
    }
}

/* ---- settings ---- */
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->xpan < 2 && c->view < 4 && c->check == checksum(&c->magic, 3) && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) {
        s->settings = *c;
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
    apply(s);
    request(&s->worker, WORK_SAVE);
}

/* ---- menu ---- */
static int xpan_get(void *arg) { return (int)((struct state *)arg)->settings.xpan; }
static int xpan_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.xpan = (uint32_t)v;
    changed(s);
    return 0;
}
static int view_get(void *arg) { return ((struct state *)arg)->settings.view & VIEW_LINES; }
static int view_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.view = (s->settings.view & VIEW_HIGH) | (uint32_t)v;
    changed(s);
    return 0;
}
static int low_get(void *arg) { return !(((struct state *)arg)->settings.view & VIEW_HIGH); }
static int low_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.view = (s->settings.view & VIEW_LINES) | (v ? 0 : VIEW_HIGH);
    changed(s);
    return 0;
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t bars[2] = {0xe5940008u, 0xe3a02000u}, find[2] = {0x4ff0e92du, 0x468bb082u};
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    svc->borrow(svc, block, block + whole);             /* menu texts */
    flush();
    /* Reserve everything first: nothing changes unless all of it is free. */
    for (unsigned i = 0; i < WORDS; i++) {
        const uint32_t stock = words[i].stock;
        if (svc->claim(svc, words[i].address, 4, &stock, EXCLUSIVE) != 0) return 0;
    }
    for (unsigned i = 0; i < CODE; i++)
        if (svc->claim(svc, code[i].address, 4, &code[i].stock, EXCLUSIVE) != 0) return 0;
    for (unsigned i = 0; i < COLOURS; i++) {
        const uint32_t stock = MOV_R0 | colours[i].stock;
        if (svc->claim(svc, colours[i].address, 4, &stock, EXCLUSIVE) != 0) return 0;
    }
    for (unsigned i = 0; i < NAMES; i++)
        if (svc->claim(svc, names[i], 8, ratio_name[0], EXCLUSIVE) != 0) return 0;
    if (!page_claim(svc, s->work) || svc->claim(svc, PAGE_FIND, 8, find, EXCLUSIVE) != 0) return 0;
    fpl_set_state(s);
    flush();
    if (!jump(svc, 0xc02fc5a0u, bars, (void *)(uintptr_t)fpl_wide_hook) ||
        !jump(svc, 0xc02fc6f0u, bars, (void *)(uintptr_t)fpl_tall_hook)) return 0;
    extend(s);
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    WORD(PAGE_FIND + 4) = (uint32_t)(uintptr_t)fpl_page_hook;
    WORD(PAGE_FIND) = 0xf000f8dfu;                              /* Thumb: ldr.w pc, [pc] */
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
    s->rows[0] = (struct row){.kind = ROW_TOGGLE, .title = "XPan Crop", .get = xpan_get, .set = xpan_set, .arg = s};
    s->views[0] = "Masked"; s->views[1] = "Lines";
    s->rows[1] = (struct row){.kind = ROW_LIST, .n_choices = 2, .title = "Crop View", .get = view_get, .set = view_set,
        .choices = s->views, .arg = s};
    s->rows[2] = (struct row){.kind = ROW_TOGGLE, .title = "Low Histogram", .get = low_get, .set = low_set, .arg = s};
    menu_start(&s->menu, svc, "Crop", s->rows, 3);
    request(&s->worker, WORK_LOAD);
    return 0;
}
