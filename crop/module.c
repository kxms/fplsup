/* XPan crop (65:24) and crop lines for the fp L 3.02.
 * XPan takes the place of the camera's 21:9 ratio while it is switched on, so
 * development, live view, focus areas and file data all follow through the
 * camera's own code. Crop lines keep the whole picture visible in live view,
 * for every aspect ratio. */
#include "standalone.h"

enum { SIZES = 5, WIDE = 5, STOCK_ROWS = 35, STOCK_RATIOS = 8, CFG_MAGIC = 0x504f5243, WORK_LOAD = 1, WORK_SAVE = 2 };
#define CFG_PATH "\\fpSup\\CROP.CFG"

struct settings { uint32_t magic, xpan, lines, check; };
struct size { uint32_t width, height, step, ratio; };
struct state {
    struct worker worker;
    const struct service *svc;
    struct settings settings, card;
    struct row rows[2];
    uint32_t touched;
    char view[12];
    struct size sizes[STOCK_ROWS + SIZES];
    uint32_t ratios[STOCK_RATIOS + 1][2];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_show_lines(uint32_t);
extern void fpl_wide_hook(void);
extern void fpl_tall_hook(void);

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

static void apply(const struct state *s)
{
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    for (unsigned i = 0; i < WORDS; i++) WORD(words[i].address) = s->settings.xpan ? words[i].xpan : words[i].stock;
    fpl_show_lines(s->settings.lines);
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

/* ---- settings ---- */
static void show(struct state *s)
{
    static const char names[2][8] = {"Masked", "Lines"};
    for (unsigned i = 0; i < 8; i++) s->view[i] = names[s->settings.lines][i];
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->xpan < 2 && c->lines < 2 && c->check == checksum(&c->magic, 3) && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) {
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
static int xpan_get(void *arg) { return (int)((struct state *)arg)->settings.xpan; }
static int xpan_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.xpan = (uint32_t)v;
    changed(s);
    return 0;
}
static int next_view(void *arg)
{
    struct state *s = arg;
    s->settings.lines ^= 1;
    changed(s);
    const uint32_t n = s->svc->page_count(s->svc);
    for (uint32_t i = 0; i < n; i++)
        if (s->svc->page_row(s->svc, i) == s->rows + 1) s->svc->page_refresh(s->svc, (int)i);
    return 0;
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t bars[2] = {0xe5940008u, 0xe3a02000u};
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->svc = svc; s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    show(s);
    svc->borrow(svc, block, block + whole);             /* menu texts */
    flush();
    /* Reserve everything first: nothing changes unless all of it is free. */
    for (unsigned i = 0; i < WORDS; i++) {
        const uint32_t stock = words[i].stock;
        if (svc->claim(svc, words[i].address, 4, &stock, EXCLUSIVE) != 0) return 0;
    }
    for (unsigned i = 0; i < CODE; i++)
        if (svc->claim(svc, code[i].address, 4, &code[i].stock, EXCLUSIVE) != 0) return 0;
    if (!jump(svc, 0xc02fc5a0u, bars, (void *)(uintptr_t)fpl_wide_hook) ||
        !jump(svc, 0xc02fc6f0u, bars, (void *)(uintptr_t)fpl_tall_hook)) return 0;
    extend(s);
    s->rows[0] = (struct row){.kind = ROW_TOGGLE, .title = "XPan Crop", .get = xpan_get, .set = xpan_set, .arg = s};
    s->rows[1] = (struct row){.kind = ROW_ACTION, .title = "Crop View", .value = s->view, .open = next_view, .arg = s};
    svc->page_add(svc, s->rows);
    svc->page_add(svc, s->rows + 1);
    request(&s->worker, WORK_LOAD);
    return 0;
}
