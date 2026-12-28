/* Double exposure for fp L 3.02: the JPEG of every second photo shows both.
 * The RAW data of both photos and the JPEG of the first stay as they are. */
#include "menu.h"

enum { STILL_REC = 0, HEAP_RAW = 10, HEAP_RAW_SUB = 14, LIST_JPEG = 0, LIST_DNG = 1, PICTURES = 4,
       WIDTH_MAX = 9600, HEIGHT_MAX = 7168, TIME_LIMIT = 600,
       CFG_MAGIC = 0x314c4244, WORK_LOAD = 1, WORK_SAVE = 2,
       AVERAGE = 0, ADD, LIGHTEN, BLENDS };
#define CFG_PATH "\\fpSup\\DOUBLE.CFG"

struct settings { uint32_t magic, blend, check; };
/* Size, cut-out and place of each picture of a photo: full size and previews. */
struct layout { uint32_t bytes, orientation, shape[PICTURES][6]; };
/* The first photo is kept in memory (KEPT), or being written or used (BUSY). */
enum { NONE, KEPT, BUSY };

struct state {
    struct worker worker;
    struct settings settings, card;
    struct menu menu;
    struct row rows[3];
    const char *nexts[2];
    const char *blends[BLENDS];
    uint32_t on, touched;
    uint32_t hold, cancel, no_memory;
    uint8_t *first;                 /* the kept photo */
    struct layout layout;
    uint32_t taken;                 /* when, in seconds */
    char next[20];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
extern void fpl_shot_hook(void);
extern uint32_t fpl_alloc_stock(const uint32_t *, uint32_t, uint32_t, uint32_t *, uint32_t);
extern uint32_t fpl_mode_stock(uint32_t);
extern void double_copy(void *, const void *, uint32_t);
extern void double_light(uint8_t *, const uint8_t *, uint32_t, float);
extern void double_lighten(uint8_t *, const uint8_t *, uint32_t);

static uint32_t *heap(uint32_t which) { return CALL(uint32_t *(*)(uint32_t), 0xc001cf78u)(which); }
static uint32_t memory_mode(void) { return *CALL(const uint32_t *(*)(void), 0xc001e640u)(); }
static uint32_t seconds(void)
{
    uint32_t t[2];                  /* {part of the second, seconds since the start} */
    CALL(void (*)(uint32_t *), 0xc0029120u)(t);
    return t[1];
}

/* ---- the kept photo ----
 * It lies in the camera's own RAW buffer memory, allocated the camera's way.
 * The camera always comes first: see fpl_alloc and fpl_mode. */
static uint32_t lock(void)
{
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    return flags;
}
static void unlock(uint32_t flags) { __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory"); }

static bool take(struct state *s)
{
    const uint32_t flags = lock();
    const bool mine = s->hold == KEPT;
    if (mine) { s->hold = BUSY; s->cancel = 0; }
    unlock(flags);
    return mine;
}
/* Give the memory back. While it is in use that is left to fpl_double. */
static bool drop(struct state *s)
{
    const uint32_t flags = lock();
    uint8_t *const first = s->hold == KEPT ? s->first : 0;
    if (first) s->hold = NONE; else s->cancel = 1;
    unlock(flags);
    if (first) CALL(void (*)(uint32_t *, void *), 0xc001d2b8u)(heap(HEAP_RAW), first);
    return first != 0;
}
/* The end of BUSY. */
static void put(struct state *s, bool keep)
{
    const uint32_t flags = lock();
    s->hold = KEPT;
    keep &= !s->cancel;
    unlock(flags);
    if (!keep) drop(s);
}

/* c001d038, behind every allocation: whenever the camera would get nothing, or
 * wants all there is, it gets the kept photo's memory. Composite Low ISO asks
 * for 16 buffers that just fit, so there the photo goes before the first one. */
#define COMPOSITE 0xc037ad28u        /* the caller, as noted with the allocation */
uint32_t fpl_alloc(const uint32_t *from, uint32_t bytes, uint32_t align, uint32_t *got, uint32_t tag);
uint32_t fpl_alloc(const uint32_t *from, uint32_t bytes, uint32_t align, uint32_t *got, uint32_t tag)
{
    struct state *s = fpl_state();
    if (!tag) tag = (uint32_t)(uintptr_t)__builtin_return_address(0);   /* as the stock function notes it */
    const bool ours = __atomic_load_n(&s->hold, __ATOMIC_ACQUIRE) != NONE &&
                      from[0] == ((uint32_t)(uintptr_t)s->first >> 30 == 2 ? HEAP_RAW_SUB : HEAP_RAW);
    if (ours && (bytes >= 0xfffffffeu || tag == COMPOSITE)) drop(s);
    const uint32_t at = fpl_alloc_stock(from, bytes, align, got, tag);
    return at || !ours || !drop(s) ? at : fpl_alloc_stock(from, bytes, align, got, tag);
}
/* c001ce88 lays the memory out anew, for playback for example. */
uint32_t fpl_mode(uint32_t mode);
uint32_t fpl_mode(uint32_t mode)
{
    struct state *s = fpl_state();
    if (__atomic_load_n(&s->hold, __ATOMIC_ACQUIRE) != NONE && mode != memory_mode()) drop(s);
    return fpl_mode_stock(mode);
}

/* ---- photos ---- */
static bool picture_type(uint32_t type)     /* c0397d48: normal, tone, low ISO, blend, fast series */
{
    return type == 0 || type == 3 || type == 4 || type == 7 || type == 9;
}
/* The developed pictures of a shot, through the cached view of their memory. */
static bool pictures(uintptr_t list, struct layout *l, uint8_t *at[PICTURES])
{
    l->bytes = 0;
    for (unsigned i = 0; i < PICTURES; i++) {
        const uint32_t *p = CALL(const uint32_t *(*)(uintptr_t, uint32_t), 0xc0696f10u)(list, i);
        const uint32_t w = p[0], h = p[1], bytes = 2 * w * h;
        for (unsigned j = 0; j < 6; j++) l->shape[i][j] = 0;
        at[i] = 0;
        if (!p[7] || !w || !h) { if (i) continue; return false; }
        const uint32_t memory = CALL(uint32_t (*)(uint32_t), 0xc042b240u)(p[7]);
        /* two bytes a pixel, row after row */
        if (w > WIDTH_MAX || h > HEIGHT_MAX || (w & 1) || p[9] & 255 || p[10] || (memory & 3) ||
            memory < 0x40000000u || memory > 0x80000000u - bytes) return false;
        for (unsigned j = 0; j < 6; j++) l->shape[i][j] = p[j];
        l->bytes += (bytes + 63) & ~63u;
        at[i] = (uint8_t *)(uintptr_t)(memory + 0x80000000u);
    }
    return true;
}
static bool same(const struct layout *a, const struct layout *b)
{
    const uint32_t *x = (const uint32_t *)(const void *)a, *y = (const uint32_t *)(const void *)b;
    for (unsigned i = 0; i < sizeof *a / 4; i++) if (x[i] != y[i]) return false;
    return true;
}
static void few_bytes(uint8_t *to, const uint8_t *from, uint32_t n)
{
    while (n--) { *to++ = *from++; __asm__ volatile(""); }
}
static void keep(uint8_t *to, const struct layout *l, uint8_t *const at[PICTURES])
{
    for (unsigned i = 0; i < PICTURES; i++) {
        const uint32_t bytes = 2 * l->shape[i][0] * l->shape[i][1];
        if (!bytes) continue;
        if (bytes >= 64) double_copy(to, at[i], bytes / 64);
        few_bytes(to + (bytes & ~63u), at[i] + (bytes & ~63u), bytes & 63);
        to += (bytes + 63) & ~63u;
    }
}
static void blend_blocks(uint32_t how, uint8_t *picture, const uint8_t *first, uint32_t blocks)
{
    if (how == LIGHTEN) double_lighten(picture, first, blocks);
    else double_light(picture, first, blocks, how == ADD ? 1.41421356f : 1.0f);
}
static void blend(uint32_t how, const uint8_t *first, const struct layout *l, uint8_t *const at[PICTURES])
{
    for (unsigned i = 0; i < PICTURES; i++) {
        const uint32_t bytes = 2 * l->shape[i][0] * l->shape[i][1], rest = bytes & 15, whole = bytes - rest;
        if (!bytes) continue;
        if (whole) blend_blocks(how, at[i], first, whole / 16);
        if (rest) {
            uint32_t a[4] = {0, 0, 0, 0}, b[4] = {0, 0, 0, 0};
            few_bytes((uint8_t *)a, at[i] + whole, rest);
            few_bytes((uint8_t *)b, first + whole, rest);
            blend_blocks(how, (uint8_t *)a, (const uint8_t *)b, 1);
            few_bytes(at[i] + whole, (const uint8_t *)a, rest);
        }
        first += (bytes + 63) & ~63u;
    }
}

/* Called once per shot, developed and about to become a JPEG. */
void fpl_double(const uint32_t *shot);
void fpl_double(const uint32_t *shot)
{
    struct state *s = fpl_state();
    if (!__atomic_load_n(&s->on, __ATOMIC_ACQUIRE)) return;
    if (!picture_type(shot[1]) || shot[0x1b8 / 4] || memory_mode() != STILL_REC) return;    /* not one plain photo */
    const uintptr_t *lists = (const uintptr_t *)(uintptr_t)shot[0x138 / 4];
    struct layout now;
    uint8_t *at[PICTURES];
    /* Without a DNG the second photo itself would be lost, so leave it alone. */
    if (((const uint32_t *)lists[0])[2] != LIST_DNG || ((const uint32_t *)lists[1])[2] != LIST_JPEG ||
        !pictures(lists[0], &now, at)) { drop(s); return; }
    now.orientation = CALL(uint32_t (*)(void), 0xc00c62f0u)();
    const uint32_t time = seconds();

    if (take(s)) {
        const bool second = same(&now, &s->layout) && time - s->taken <= TIME_LIMIT;
        if (second) {
            CALL(void (*)(void), 0xc000e91cu)();        /* the pictures came past the cache */
            blend(s->settings.blend, s->first, &now, at);
            CALL(void (*)(void), 0xc000e91cu)();        /* hand them to the encoder */
        }
        put(s, false);
        if (second) return;                             /* otherwise this one is a new first photo */
    }
    uint32_t *const raw = heap(HEAP_RAW);
    uint32_t first = CALL(uint32_t (*)(uint32_t *, uint32_t, uint32_t, uint32_t *, uint32_t), 0xc001d1e8u)(raw, now.bytes, 64, 0, 0);
    if (!first) first = fpl_alloc_stock(raw, now.bytes, 64, 0, 0x4c4258u);  /* slower, without the cache */
    s->no_memory = !first;
    if (!first) return;
    s->first = (uint8_t *)(uintptr_t)first;
    s->layout = now;
    s->taken = time;
    s->cancel = 0;
    __atomic_store_n(&s->hold, BUSY, __ATOMIC_RELEASE);
    CALL(void (*)(void), 0xc000e91cu)();
    keep(s->first, &now, at);
    CALL(void (*)(void), 0xc000e91cu)();                /* nothing of it may stay in the cache */
    put(s, __atomic_load_n(&s->on, __ATOMIC_ACQUIRE) != 0);
}

/* ---- settings ---- */
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->blend < BLENDS && c->check == checksum((const uint32_t *)(const void *)c, 2) &&
        !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) s->settings = *c;
    if (jobs & WORK_SAVE) {
        *c = s->settings;
        c->check = checksum((const uint32_t *)(const void *)c, 2);
        card_file(&s->worker, CFG_PATH, c, sizeof *c, true);
    }
}

/* ---- menu ---- */
enum { ROW_ON, ROW_BLEND, ROW_NEXT };
/* What the next photo will be; redraws the row when that changed. */
static void update(struct state *s)
{
    if (__atomic_load_n(&s->hold, __ATOMIC_ACQUIRE) == KEPT && seconds() - s->taken > TIME_LIMIT) drop(s);
    const uint32_t *photo = CALL(const uint32_t *(*)(uint32_t), 0xc0203d60u)(CALL(uint32_t (*)(void), 0xc0203b70u)());
    const char *text = !s->on ? "Off" : photo[0x30 / 4] ? "Use DNG+JPEG" : s->hold != NONE ? "2nd of 2" :
                       s->no_memory ? "No Memory" : "1st of 2";
    bool changed = false;
    unsigned i = 0;
    do { changed |= s->next[i] != text[i]; s->next[i] = text[i]; } while (text[i++]);
    if (!changed) return;
    menu_refresh(&s->menu, ROW_NEXT);
}
static int on_get(void *arg) { struct state *s = arg; update(s); return (int)s->on; }
static int on_set(void *arg, int v)
{
    struct state *s = arg;
    if (v != 0 && v != 1) return -1;
    __atomic_store_n(&s->on, (uint32_t)v, __ATOMIC_SEQ_CST);
    s->no_memory = 0;
    if (!v) drop(s);
    update(s);
    return 0;
}
static int blend_get(void *arg) { return (int)((struct state *)arg)->settings.blend; }
static int blend_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v >= BLENDS) return -1;
    s->settings.blend = (uint32_t)v;
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    request(&s->worker, WORK_SAVE);
    return 0;
}
/* What the next photo will be; the other choice forgets the first one. */
static int next_get(void *arg) { (void)arg; return 0; }
static int next_set(void *arg, int v)
{
    struct state *s = arg;
    if (v != 0 && v != 1) return -1;
    if (v) { drop(s); s->no_memory = 0; }
    update(s);
    return 0;
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const struct { uint32_t address, stock[2]; } site[3] = {
        {0xc001d038u, {0xe92d4cf0u, 0xe24dd018u}},      /* allocate */
        {0xc001ce88u, {0xe92d4030u, 0xe24dd008u}},      /* memory layout */
        {0xc037dc5cu, {0xe5941138u, 0xe1a00002u}},      /* encode a shot */
    };
    const uint32_t to[3] = {(uint32_t)(uintptr_t)fpl_alloc, (uint32_t)(uintptr_t)fpl_mode, (uint32_t)(uintptr_t)fpl_shot_hook};
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    s->next[0] = 'O'; s->next[1] = 'f'; s->next[2] = 'f';
    fpl_set_state(s);
    svc->borrow(svc, block, block + whole);             /* menu texts */
    flush();
    for (unsigned i = 0; i < 3; i++)
        if (svc->claim(svc, site[i].address, 8, site[i].stock, EXCLUSIVE) != 0) return 0;
    const uint32_t flags = lock();
    for (unsigned i = 0; i < 3; i++) {
        WORD(site[i].address + 4) = to[i];
        WORD(site[i].address) = 0xe51ff004u;            /* ldr pc, [pc, #-4] */
    }
    flush();
    unlock(flags);
    s->nexts[0] = s->next; s->nexts[1] = "Start Over";
    s->blends[0] = "Average"; s->blends[1] = "Add"; s->blends[2] = "Lighten";
    s->rows[ROW_ON] = (struct row){.kind = ROW_TOGGLE, .title = "Double Exposure", .get = on_get, .set = on_set, .arg = s};
    s->rows[ROW_BLEND] = (struct row){.kind = ROW_LIST, .n_choices = BLENDS, .title = "Exposure Blend", .get = blend_get, .set = blend_set,
        .choices = s->blends, .arg = s};
    s->rows[ROW_NEXT] = (struct row){.kind = ROW_LIST, .n_choices = 2, .title = "Next Photo", .get = next_get, .set = next_set,
        .choices = s->nexts, .arg = s};
    menu_start(&s->menu, svc, "Double Exposure", s->rows, 3);
    request(&s->worker, WORK_LOAD);
    return 0;
}
