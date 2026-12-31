/* Highlight Guard: darker automatic exposure for bright areas, fp L 3.02. */
/* build: -Os */
#include "menu.h"

#define FPL_CFG_PATH "\\fpSup\\HIGHLGT.CFG"
enum { CFG_MAGIC = 0x44524748, CFG_WORDS = 3, WORK_LOAD = 1, WORK_SAVE = 2 };
enum { MEASURE = 0xc0216e58, PREVIEW = 0xc0216ea8, TARGET = 0xc02241d0 };
/* Exposure values are log2 in 1/1024 stops, larger = darker. */
enum { STOP = 1024, LIMIT = 2 * STOP, TARGET_BASE = 0x33d9, GREY = 13370 };    /* 1024 * log2(8522.4) */
enum { SIDE = 16, BLOCKS = SIDE * SIDE, GRID_WORDS = BLOCKS / 2, MOST_IGNORED = 8 };
/* Block means are linear RAW, (12 bit - black 256) * 16: at most 61424. */
enum { WHITE = 61424, FULL = 16288, CLIPPED = 58000 }; /* FULL: 1024 * log2(WHITE) */
enum { MISSES = 8 };

struct state {
    struct worker worker;
    uint16_t grid[5][BLOCKS];           /* up to four colours, then brightness */
    struct menu menu;
    struct row row;
    const char *names[3];
    volatile uint32_t value;
    uint32_t touched, cfg[CFG_WORDS];
    int32_t wish;                       /* live view exposure the camera chose without the guard */
    uint32_t top;                       /* the block that decides, newest frame */
    int32_t frame, seen;                /* newest frame: its exposure value, and the one its highlights need */
    int32_t need, brightness;           /* the lowest exposure value that keeps them; scene when learned */
    uint32_t fresh, clipped, known, misses;
    volatile int32_t goal, shift;       /* for photos; for live view, following slowly */
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);
const uint32_t fpl_goal_offset __attribute__((used)) = offsetof(struct state, goal);    /* for the test */

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
extern uint32_t fpl_measure_original(void);
extern int32_t fpl_preview_original(int32_t *);
extern int32_t fpl_target_original(int32_t, void *, uint32_t, int);

/* Soft leaves out the brightest 8 of 256 blocks and lets the next one reach
 * 80 % of full scale; Strong counts every block and allows 50 %. */
static const struct { int16_t ignored, margin; } modes[3] = {{0, 0}, {MOST_IGNORED, 330}, {0, STOP}};

static int32_t log2_1024(uint32_t v)
{
    int32_t whole = 31 - __builtin_clz(v | 1), part = 0;
    uint32_t x = whole > 15 ? v >> (whole - 15) : v << (15 - whole);
    for (int i = 0; i < 10; i++) {
        x = x * x >> 15;
        part <<= 1;
        if (x >> 16) { part |= 1; x >>= 1; }
    }
    return whole * STOP + part;
}

/* Stills in P, A and S (2, 3, 4; 1 is M with Bulb). Not video, not the
 * camera's own multi-exposure lists. */
static bool active(const struct state *s)
{
    const uint32_t mode = WORD(0xc32010dcu);
    return s->value && mode >= 2 && mode <= 4 && !WORD(0xc3201118u) && !WORD(0xc320118cu) && !BYTE(0xc3201190u);
}

static bool locked(const int32_t *lock)
{
    return CALL(int (*)(const void *), 0xc0217750u)(lock) != 0;
}

/* The colour grids lie in front of the brightness grid that stock metering has
 * just copied. The copy must match, so all values are from the same frame. */
static unsigned colours(struct state *s, const uint32_t *o)
{
    const uint32_t control = WORD(0x30058240u);
    if ((o[0x808 / 4] & 0xffff) != (SIDE | SIDE << 8) || !(control & 1) || WORD(0x30058124u) & 0x10000) return 0;
    /* c01243b8 and c0124330 are Thumb code. */
    if (o[0] >= CALL(uint32_t (*)(void), 0xc01243b9u)()) return 0;
    const uint32_t y = CALL(uint32_t (*)(uint32_t), 0xc0124331u)(o[0]);
    const uint32_t n = control & 0x10 ? 4 : 3;
    if (y < n * GRID_WORDS || y >= 0x3f000000u) return 0;
    CALL(void (*)(void *, uintptr_t, uint32_t), 0xc001510cu)(s->grid[0], (y - n * GRID_WORDS) * 4 + 0x40000000u, (n + 1) * sizeof s->grid[0]);
    const uint32_t *stock = (const uint32_t *)(uintptr_t)o[0x80c / 4], *mine = (const uint32_t *)(const void *)s->grid[n];
    if (!stock) return 0;
    for (unsigned i = 0; i < GRID_WORDS; i++) if (stock[i] != mine[i]) return 0;
    return n;
}

/* c0216e58(): brightness of the newest live view frame. The camera weighs the
 * blocks by how near they are to clipping, so a frame the guard made darker
 * would change its choice. It is shown the frame it would have taken instead:
 * brighter by the same amount and clipped, and the result is scaled back. */
static uint32_t measure(void)
{
    struct state *s = fpl_state();
    s->top = 0;
    if (!active(s)) return fpl_measure_original();
    uint32_t *const o = CALL(uint32_t *(*)(void), 0xc02056a8u)();
    CALL(void (*)(uint32_t *, uint32_t), 0xc0209ad8u)(o, o[0]);
    const unsigned n = colours(s, o);
    uint32_t gain = 4096;
    if (n) {
        const unsigned ignored = (unsigned)modes[s->value].ignored;
        uint32_t top[MOST_IGNORED + 1];
        for (unsigned k = 0; k <= ignored; k++) top[k] = 0;
        int32_t darker = (int32_t)o[0x820 / 4] - s->wish;
        if (darker > s->shift) darker = s->shift;
        if (darker > 0) {               /* 4096 * 2^(darker / 1024), within 0.3 % */
            const uint32_t f = (uint32_t)darker & 1023;
            gain = (4096 + ((2689 + (1407 * f >> 10)) * f >> 10)) << (darker >> 10);
        }
        const uint8_t *const w = (const uint8_t *)(uintptr_t)0xc2f2e2f4u;   /* R, Gr, Gb, B in brightness, sum 512 */
        uint16_t *const shown = (uint16_t *)(uintptr_t)o[0x80c / 4];
        for (unsigned i = 0; i < BLOCKS; i++) {
            uint32_t most = 0, lost = 0;
            for (unsigned c = 0; c < n; c++) {
                const uint32_t v = s->grid[c][i], b = v * gain >> 12;
                if (v > most) most = v;
                if (b > WHITE) lost += (b - WHITE) * (n == 4 ? w[c] : c == 1 ? w[1] + w[2] : w[c + c / 2]);
            }
            for (unsigned k = 0; k <= ignored; k++)
                if (most > top[k]) { const uint32_t t = top[k]; top[k] = most; most = t; }
            if (gain > 4096) {
                const uint32_t b = (uint32_t)s->grid[n][i] * gain >> 12;
                lost >>= 9;
                const uint32_t v = b > lost ? b - lost : 0;
                shown[i] = v > 0xffff ? 0xffff : (uint16_t)v;
            }
        }
        s->top = top[ignored];
    }
    uint32_t y = CALL(uint32_t (*)(void), 0xc020d758u)();
    if (gain > 4096) {
        y = ((y << 12) + gain / 2) / gain;      /* 16 bit before, no overflow */
        uint16_t *const shown = (uint16_t *)(uintptr_t)o[0x80c / 4];
        for (unsigned i = 0; i < BLOCKS; i++) shown[i] = s->grid[n][i];
    }
    s->fresh = 1;
    return y ? y : 1;
}

/* What the highlights need. A clipped block only gives a lower limit. Without
 * exposure compensation the live view gets darker until nothing clips. With a
 * positive one it goes on clipping as asked, so a value once learned is kept
 * while the scene stays the same; otherwise go half a stop darker and look. */
static void learn(struct state *s, int32_t brightness, int32_t base, int32_t compensation)
{
    const int32_t moved = brightness - s->brightness;
    if (!s->clipped) { s->need = s->seen; s->brightness = brightness; s->known = 1; return; }
    if (s->known && moved <= STOP / 2 && moved >= -STOP / 2 && s->need >= s->seen - STOP / 16) return;
    s->known = 0;
    const int32_t darker = s->frame + compensation + STOP / 2;
    s->need = darker > s->seen ? darker : s->seen;
    if (s->need > base + LIMIT) s->need = base + LIMIT;
}

/* c0216ea8(metering): correction of the live view exposure in the same frame. */
static int32_t preview(int32_t *metering)
{
    struct state *s = fpl_state();
    const int32_t stock = fpl_preview_original(metering);
    if (!metering) return stock;
    if (!active(s)) { s->goal = s->shift = 0; s->fresh = s->known = 0; return stock; }
    /* What the camera would choose without exposure compensation. */
    const int32_t base = metering[11] + stock + metering[1] + TARGET_BASE - metering[0];
    const int32_t *const lock = CALL(const int32_t *(*)(void), 0xc0213340u)();
    if (locked(lock)) s->fresh = 0;     /* AE lock holds the guard too */
    else s->wish = base - metering[1];
    if (s->fresh) {
        s->fresh = 0;
        if (s->top) {
            /* Exposure of that frame, from the camera's own scene brightness. */
            s->frame = lock[2] - (log2_1024(WORD(0xc3201084u)) - GREY);
            s->seen = s->frame + log2_1024(s->top) - FULL + modes[s->value].margin;
            s->clipped = s->top >= CLIPPED;
            s->misses = 0;
            learn(s, metering[11], base, metering[1]);
        } else if (s->misses < MISSES) s->misses++;
        else s->need = base;            /* no data for a while: let go */
        int32_t want = s->need - base, goal = s->goal, step;
        want = want < 0 ? 0 : want > LIMIT ? LIMIT : want;
        if (!want || want > goal + STOP / 32 || want < goal - STOP / 6) s->goal = goal = want;
        step = goal - s->shift;
        if (step > 0) step = step > STOP ? STOP / 4 : (step + 3) / 4;
        else step = step < -STOP ? -STOP / 16 : (step - 15) / 16;
        s->shift += step;
    }
    return stock + s->shift;
}

/* c02241d0(brightness, settings, ..., kind): target of a photo (1) or live view. */
static int32_t target(int32_t brightness, void *settings, uint32_t third, int kind)
{
    const struct state *s = fpl_state();
    const int32_t stock = fpl_target_original(brightness, settings, third, kind);
    return active(s) ? stock + (kind == 1 ? s->goal : s->shift) : stock;
}

/* ---- settings ---- */
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    uint32_t *const c = s->cfg;
    if (jobs & WORK_LOAD && card_file(&s->worker, FPL_CFG_PATH, c, sizeof s->cfg, false) &&
        c[0] == CFG_MAGIC && c[1] <= 2 && c[2] == checksum(c, 2) && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE))
        s->value = c[1];
    if (jobs & WORK_SAVE) {
        c[0] = CFG_MAGIC; c[1] = s->value; c[2] = checksum(c, 2);
        card_file(&s->worker, FPL_CFG_PATH, c, sizeof s->cfg, true);
    }
}
static int get(void *arg) { return (int)((const struct state *)arg)->value; }
static int set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 2) return -1;
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    s->known = 0;
    s->value = (uint32_t)v;
    request(&s->worker, WORK_SAVE);
    return 0;
}

int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t stock[3][2] = {
        {0xe92d4010, 0xe24dd008}, {0xe92d4030, 0xe24dd004}, {0xe92d4df0, 0xe24dd010}};
    static const uint32_t at[3] = {MEASURE, PREVIEW, TARGET};
    uint32_t to[3];
    to[0] = (uint32_t)(uintptr_t)measure; to[1] = (uint32_t)(uintptr_t)preview; to[2] = (uint32_t)(uintptr_t)target;
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    fpl_set_state(s);
    svc->borrow(svc, block, block + whole);
    flush();
    /* All three or nothing. */
    for (unsigned i = 0; i < 3; i++) if (svc->claim(svc, at[i], 8, stock[i], EXCLUSIVE) != 0) return 0;
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    for (unsigned i = 0; i < 3; i++) {
        volatile uint32_t *const w = (volatile uint32_t *)(uintptr_t)at[i];
        w[1] = to[i];
        w[0] = 0xe51ff004u;             /* ldr pc, [pc, #-4] */
    }
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
    s->names[0] = "Off"; s->names[1] = "Soft"; s->names[2] = "Strong";
    struct row *r = &s->row;
    r->kind = ROW_LIST; r->n_choices = 3; r->title = "Highlight Guard";
    r->get = get; r->set = set; r->choices = s->names; r->arg = s;
    menu_start(&s->menu, svc, "Highlight Guard", r, 1);
    request(&s->worker, WORK_LOAD);
    return 0;
}
