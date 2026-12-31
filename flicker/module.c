/* Flicker-safe shutter and warning, light band and row noise correction for fp L 3.02. */
/* build: -Oz */
#include "menu.h"
#include "band.h"
#include "shutter.h"
#include "band.c"
#include "shutter.c"
#include "patches.h"

#define FPL_LOG_PATH "\\fpSup\\BAND000.LOG"
#define FPL_CFG_PATH "\\fpSup\\FLICKER.CFG"

enum setting { SET_SHUTTER, SET_BAND, SET_RATE, SET_ROWS, SET_LOG, SET_WARN, SETTINGS };
enum { CFG_MAGIC = 0x314b4c46, CFG_WORDS = SETTINGS + 2, LOG_MAGIC = 0x32444e42 };
enum { WORK_LOAD = 1, WORK_SAVE = 2, WORK_LOG = 4, RATE_US = 1800000000 };

/* One corrected photo: what was divided out, so it can be multiplied back. */
struct record {
    uint32_t number, width, height, format;
    struct band_model model;
    float hz;                   /* light pulses per second, 0 = row time unknown */
    int32_t shutter;            /* last planned shutter, 1/1024 stops */
    uint8_t name[48];           /* still frame +0x1000 (DCF name when present) */
    struct fine_model fine;     /* bands finer than 64 rows, all 0 = none */
    float row_noise;            /* counts removed from single rows, 0 = none */
};
/* A log file: one photo. The photo task finds its bands right here; nobody else writes it. */
struct journal { uint32_t magic, count, record_bytes, reserved; struct record record; };
struct state {
    struct worker worker;
    struct band_work work;
    struct fine_kept *light;                /* its map, while the search for broad bands uses `work`; in the camera's memory */
    struct journal journal;
    /* Measured light: written by the photo task, read by the exposure task. */
    volatile int32_t rate, planned, gain;
    volatile uint32_t rate_at;
    volatile int32_t mains;                 /* what the camera's own detector last saw, and when */
    volatile uint32_t mains_at;
    struct { uint32_t gui, numerator, denominator; int warned; } shown;     /* shutter speed on the display */
    char rate_text[12], time_text[8];
    uint32_t log_index, photos;             /* log_index: first free number after the first log */
    struct menu menu;
    struct row rows[SETTINGS + 2];
    uint32_t offered;                       /* rows in use */
    const char *names[3], *from[3], *rates[2], *times[1];
    volatile uint32_t value[SETTINGS];
    uint8_t claimed, touched, numbered;     /* all of patches.h is ours; ...; log_index is known */
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);
const uint32_t fpl_gain_offset __attribute__((used)) = offsetof(struct state, gain);   /* for the test */

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
extern void fpl_still_hook(void);
extern int fpl_exposure_original(int32_t, void *, struct exposure *, int);
extern void fpl_speed_original(uint32_t, uint32_t, uint32_t, int);
extern void fpl_status_original(uint32_t, uint32_t, uint32_t);

static void apply(const struct state *s)
{
    bool changed = false;
    if (!s->claimed) return;
    for (unsigned i = 0; i < PATCHES; i++) {
        const struct patch *p = patches + i;
        const uint32_t want = s->value[SET_SHUTTER] ? p->value : p->stock;
        volatile uint32_t *at = (volatile uint32_t *)(uintptr_t)p->address;
        if (*at != want) { *at = want; changed = true; }
    }
    if (changed) flush();
}

/* ---- card files, only from the worker task ---- */
static const uint8_t limit[SETTINGS] = {2, 3, 2, 3, 2, 2};
static void load(struct state *s)
{
    uint32_t cfg[CFG_WORDS], n = CFG_WORDS;                 /* files of earlier versions lack the last one or two settings */
    while (!card_file(&s->worker, FPL_CFG_PATH, cfg, 4 * n, false)) if (--n < CFG_WORDS - 2) return;
    if (cfg[0] != CFG_MAGIC || cfg[n - 1] != checksum(cfg, n - 1)) return;
    for (unsigned i = 0; i < n - 2; i++) if (cfg[1 + i] >= limit[i]) return;
    if (__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) return;
    for (unsigned i = 0; i < n - 2; i++) s->value[i] = cfg[1 + i];
    apply(s);
}
static void save(struct state *s)
{
    uint32_t cfg[CFG_WORDS];
    cfg[0] = CFG_MAGIC;
    for (unsigned i = 0; i < SETTINGS; i++) cfg[1 + i] = s->value[i];
    cfg[CFG_WORDS - 1] = checksum(cfg, CFG_WORDS - 1);
    card_file(&s->worker, FPL_CFG_PATH, cfg, sizeof cfg, true);
}
static SMALL bool log_file(struct state *s, void *data, uint32_t bytes, bool writing)
{
    char path[] = FPL_LOG_PATH;
    uint32_t n = s->log_index;
    for (unsigned i = 13; i > 10; i--, n /= 10) path[i] = (char)('0' + n % 10);
    return card_file(&s->worker, path, data, bytes, writing);
}
static void save_log(struct state *s)
{
    if (!s->numbered) {                     /* only when there is something to write */
        /* Continue after the newest journal; never overwrite an older one. */
        uint32_t first[4];
        while (s->log_index < 999 && log_file(s, first, sizeof first, false)) s->log_index++;
        s->numbered = 1;
    }
    if (s->log_index <= 999) log_file(s, &s->journal, sizeof s->journal, true);
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    if (jobs & WORK_LOAD) load(s);
    if (jobs & WORK_SAVE) save(s);
    if (jobs & WORK_LOG) save_log(s);
}

/* ---- light rate and shutter ---- */
static int detector(void)
{
    void *d = CALL(void *(*)(void), 0xc020bdb8u)();
    return CALL(int (*)(void *), 0xc020ce00u)(d);    /* 0 none, 1 = 50 Hz, 2 = 60 Hz mains */
}
static int32_t measured(const struct state *s)
{
    const int32_t rate = s->value[SET_RATE] ? s->rate : 0;
    return rate && microseconds() - s->rate_at < RATE_US ? rate : 0;
}
/* The camera's detector forgets the light in between, for instance when a photo is taken
 * right after the last one or a subject fills the picture. The lamps have not changed. */
static int mains_light(struct state *s)
{
    const int now = detector();
    if (now == 1 || now == 2) { s->mains = now; s->mains_at = microseconds(); return now; }
    return s->mains && microseconds() - s->mains_at < RATE_US ? s->mains : 0;
}
static int32_t light(const struct state *s, int mains)
{
    const int32_t rate = measured(s);
    if (rate) return rate;
    return mains == 1 ? RATE_100 : mains == 2 ? RATE_120 : 0;
}
static void show_rate(struct state *s, float hz)
{
    static const char none[] = "none yet";
    char *t = s->rate_text;
    if (!(hz > 0)) { for (unsigned i = 0; i < sizeof none; i++) t[i] = none[i]; return; }
    uint32_t v = (uint32_t)(hz * 10 + 0.5f), digit = 10000;
    while (digit > 100 && v < digit) digit /= 10;
    for (; digit; digit /= 10) {
        *t++ = (char)('0' + v / digit % 10);
        if (digit == 10) *t++ = '.';
    }
    *t++ = ' '; *t++ = 'H'; *t++ = 'z'; *t = 0;
}
static void show_time(struct state *s, uint32_t us)      /* 0.0 s to 9.9 s */
{
    uint32_t v = us / 100000u;
    if (v > 99) v = 99;
    char *t = s->time_text;
    t[0] = (char)('0' + v / 10); t[1] = '.'; t[2] = (char)('0' + v % 10); t[3] = ' '; t[4] = 's'; t[5] = 0;
}
static float learn(struct state *s, const struct band_image *im, float cycles, bool sure)
{
    const uint32_t clocks = shutter_row_clocks(im->width, im->height, im->format);
    if (!clocks) return 0;
    const float hz = shutter_rate(cycles, im->height, clocks);
    if (hz != 100.0f && hz != 120.0f && !sure) return hz;
    s->rate = (int32_t)(logf_(hz) * (1024 / 0.69314718f) + 0.5f);
    s->rate_at = microseconds();
    show_rate(s, hz);
    return hz;
}
/* c0223a68(ev, program line, result, still): aperture, shutter and gain of a
 * photo, before they become microseconds. Integer code only. */
static int exposure(int32_t ev, void *line, struct exposure *e, int still_photo)
{
    struct state *s = fpl_state();
    const int ok = fpl_exposure_original(ev, line, e, still_photo);
    const int mains = mains_light(s);       /* also while live view is metered */
    if (!ok || still_photo != 1) return ok;
    if (s->value[SET_SHUTTER]) {
        const int32_t rate = light(s, mains);
        if (rate) {
            int32_t (*const bound)(int, int, void *) = CALL(int32_t (*)(int, int, void *), 0xc021d9b8u);
            const struct exposure_range r = {bound(0, 0, line), bound(1, 0, line), bound(0, 1, line), bound(1, 1, line)};
            shutter_match(e, &r, rate);
        }
    }
    s->planned = e->tv; s->gain = e->sv;
    return ok;
}

/* ---- warning: in S and M a shutter speed that shows bands blinks ---- */
enum { MODE_M = 1, MODE_S = 4, CINE = 1, BULB = 0x7fff0000, SPEED_BLINKS = 0xc2e04d74 };
static int warning(struct state *s)
{
    if (!s->value[SET_WARN] || s->shown.denominator - 1 >= BULB - 1) return 0;
    const uint32_t settings = CALL(uint32_t (*)(void), 0xc0055120u)();
    const uint32_t mode = CALL(uint32_t (*)(uint32_t), 0xc0055a10u)(settings);
    if ((mode != MODE_M && mode != MODE_S) || CALL(uint32_t (*)(uint32_t), 0xc0055978u)(settings) == CINE) return 0;
    const int32_t rate = light(s, detector());      /* only light that is there now */
    return rate && shutter_flickers(CALL(int32_t (*)(uint32_t, uint32_t), 0xc0217ea0u)(s->shown.numerator, s->shown.denominator), rate);
}
static void show_speed(uint32_t gui, uint32_t numerator, uint32_t denominator, int blink)
{
    struct state *s = fpl_state();
    s->shown.gui = gui; s->shown.numerator = numerator; s->shown.denominator = denominator;
    s->shown.warned = warning(s);
    fpl_speed_original(gui, numerator, denominator, blink | s->shown.warned);
}
/* The light may be measured, or change, long after the speed was shown. */
static void show_status(uint32_t display, uint32_t changed, uint32_t status)
{
    struct state *s = fpl_state();
    const int warned = warning(s);
    if (s->shown.gui && warned != s->shown.warned) {
        s->shown.warned = warned;
        CALL(void (*)(uint32_t, uint32_t, int), 0xc0598f10u)(s->shown.gui, SPEED_BLINKS, warned | CALL(int (*)(void), 0xc048f8c8u)());
    }
    fpl_status_original(display, changed, status);
}

/* ---- stills ---- */
/* The photo's own sensitivity, the way the camera asks for it to choose its noise reduction
 * (c02bcfd0). By now live view may have planned the next photo at another one. */
static int32_t photo_gain(const struct state *s, const uint32_t *f)
{
    const uint32_t shot = f[0x13c / 4];
    if (shot < 0x40000000u || shot & 3) return s->gain;
    uint32_t got[2] = {0, 0};
    CALL(void (*)(uint32_t *, uint32_t), *(const uint32_t *)(uintptr_t)(*(const uint32_t *)(uintptr_t)shot + 0x18))(got, shot);
    if (got[1] < 0x40000000u || got[1] & 3) return s->gain;
    const uint32_t iso = CALL(uint32_t (*)(uint32_t), 0xc00b4fe8u)(((const uint32_t *)(uintptr_t)got[1])[2]);
    return iso >= 1600 ? 4096 : iso >= 400 ? 2048 : 0;
}
static void correct(struct state *s, uint32_t address)
{
    const uint32_t mode = s->value[SET_BAND];
    /* Readout noise is below half a count under ISO 400: nothing to round to.
     * Up to ISO 1600 it can be measured but hardly seen: the time is better saved. */
    if (address < 0x40000000u || address & 3) return;
    const uint32_t *f = (const uint32_t *)(uintptr_t)address;
    const bool rows = s->value[SET_ROWS] && photo_gain(s, f) >= (s->value[SET_ROWS] == 2 ? 2048 : 4096);
    if (!mode && !s->value[SET_RATE] && !rows) return;
    const uint32_t type = f[1];
    /* Skip movie, cine, multi-frame and derived images. */
    if (type == 1 || type == 9 || type == 11 || type == 12 || f[3] > 4 || f[0x50 / 4] != 1 || f[0x12c / 4]) return;
    const uint32_t raw = f[0x4c / 4] & 0x7fffffffu;
    struct band_image im = {(uint8_t *)(uintptr_t)(raw + 0x80000000u), f[0x10 / 4], f[0x14 / 4], f[0x30 / 4]};
    if (raw < 0x40000000u || raw & 3 || !band_supported(&im)) return;
    if (band_stride(&im) * im.height > 0x80000000u - raw) return;
    /* Broad bands. Known flicker: look with normal limits. Otherwise look for
     * LED light with the strict ones, unless the exposure was too long to show it. */
    enum band_mode look = mode == BAND_ALWAYS ? BAND_ALWAYS : BAND_OFF;
    if (mode != BAND_ALWAYS) {
        const bool mains = mains_light(s) != 0;
        if (mains || (s->value[SET_RATE] && !(s->planned && s->planned < RATE_100 - 3)))
            look = mode == BAND_AUTO && (mains || measured(s)) ? BAND_AUTO : BAND_ALWAYS;
    }
    if (!mode && !look && !rows) return;
    CALL(void (*)(void), 0xc000e91cu)();    /* clean + invalidate: see the DMA data */
    struct record *r = &s->journal.record;
    struct band_model *m = &r->model;
    struct fine_model *fine = &r->fine;
    float hz = 0, noise = 0;
    /* Fine bands first: they would only blur the search for broad ones. The
     * camera's own detector cannot see them, so look in every photo. */
    struct band_plan plan = {0, 0, 0, 0};
    const bool thin = mode && s->light && fine_find(&im, &s->work.fine, fine);
    if (thin) {
        hz = learn(s, &im, fine->cycles, fine->strength >= 0.004f);
        fine_keep(&s->work.fine, s->light);
        plan.fine = fine; plan.light = s->light;
    }
    bool broad = look != BAND_OFF && band_find(&im, look, &s->work, &plan, m);
    if (broad) {
        /* Mains light, or a finding that also meets the strict limits. */
        hz = learn(s, &im, m->cycles, m->score >= 11 && m->strength >= 0.010f);
        if (mode) plan.broad = m;
        else broad = false;
    }
    if (rows) {
        noise = rows_find(&im, &s->work.rows, &plan);
        if (noise > 0.4f) plan.rows = &s->work.rows;
        else noise = 0;
    }
    if (!thin && !broad && !(noise > 0)) return;
    plan_correct(&im, &plan);
    CALL(void (*)(void), 0xc000e91cu)();    /* hand the pixels to the image processor */
    if (!thin && !broad) return;            /* nothing in the journal could restore row noise */
    s->photos++;
    if (!s->value[SET_LOG]) return;
    if (__atomic_load_n(&s->worker.jobs, __ATOMIC_ACQUIRE) & WORK_LOG) return;    /* last write still pending */
    if (s->journal.count) {
        if (!s->numbered) return;           /* the first one is still being written */
        s->log_index++;
    }
    r->number = s->photos; r->width = im.width; r->height = im.height; r->format = im.format;
    r->hz = hz; r->shutter = s->planned; r->row_noise = noise;
    if (!broad) for (unsigned i = 0; i < sizeof *m / 4; i++) ((uint32_t *)m)[i] = 0;
    if (!thin) for (unsigned i = 0; i < sizeof *fine / 4; i++) ((uint32_t *)fine)[i] = 0;
    const volatile uint8_t *name = (const uint8_t *)(uintptr_t)address + 0x1000;
    for (unsigned i = 0; i < sizeof r->name; i++) r->name[i] = name[i];
    s->journal.count = 1;
    request(&s->worker, WORK_LOG);
}
void fpl_still(uint32_t address);
void fpl_still(uint32_t address)
{
    struct state *s = fpl_state();
    const uint32_t start = microseconds();
    correct(s, address);
    show_time(s, microseconds() - start);
}

/* ---- menu ---- */
static int get(void *arg) { return *(const volatile int *)arg; }
static int set(void *arg, int v)
{
    struct state *s = fpl_state();
    const uint32_t i = (uint32_t)((volatile uint32_t *)arg - s->value);
    if (v < 0 || v >= limit[i]) return -1;
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    s->value[i] = (uint32_t)v;
    apply(s);
    request(&s->worker, WORK_SAVE);
    return 0;
}
static void add(struct state *s, unsigned i, const char *title, const char *const *choices)
{
    struct row *r = s->rows + s->offered++;
    r->kind = choices ? ROW_LIST : ROW_TOGGLE;
    r->n_choices = choices ? 3 : 0;
    r->title = title; r->get = get; r->set = set; r->choices = choices; r->arg = (void *)(uintptr_t)(s->value + i);
}

/* The measured rate; the other choice measures afresh. */
static int rate_get(void *arg) { (void)arg; return 0; }
static int rate_set(void *arg, int v)
{
    struct state *s = fpl_state();
    if (v < 0 || v > (arg == s->rates)) return -1;
    if (v) { s->rate = 0; s->mains = 0; show_rate(s, 0); }
    return 0;
}
static SMALL void show(struct state *s, const char *title, const char *const *texts, uint16_t n)
{
    struct row *r = s->rows + s->offered++;
    r->kind = ROW_LIST; r->n_choices = n; r->title = title;
    r->get = rate_get; r->set = rate_set; r->choices = texts; r->arg = (void *)texts;
}

int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    fpl_set_state(s);
    s->value[SET_SHUTTER] = s->value[SET_RATE] = s->value[SET_ROWS] = s->value[SET_WARN] = 1;
    s->value[SET_BAND] = BAND_AUTO;
    s->light = spare(sizeof *s->light);
    s->journal.magic = LOG_MAGIC;
    s->journal.record_bytes = sizeof(struct record);
    show_rate(s, 0); show_time(s, 0);
    svc->borrow(svc, block, block + whole); /* menu texts, the measured rate included */
    flush();

    /* Offered only when every one of its words is ours. */
    s->claimed = 1;
    for (unsigned i = 0; i < PATCHES; i++)
        if (svc->claim(svc, patches[i].address, 4, &patches[i].stock, EXCLUSIVE) != 0)
            s->claimed = 0;
    const bool photos = jump(svc, STILL_ENTRY, still_entry, (void *)(uintptr_t)fpl_still_hook);
    const bool exposures = jump(svc, EXPOSURE_ENTRY, exposure_entry, (void *)(uintptr_t)exposure);
    apply(s);
    s->names[0] = "Off"; s->names[1] = "Auto"; s->names[2] = "Always";
    s->from[0] = "Off"; s->from[1] = "ISO 1600+"; s->from[2] = "ISO 400+";
    if (s->claimed) add(s, SET_SHUTTER, "Flicker Shutter", 0);
    if (jump(svc, SPEED_ENTRY, speed_entry, (void *)(uintptr_t)show_speed) &&
        jump(svc, STATUS_ENTRY, status_entry, (void *)(uintptr_t)show_status)) add(s, SET_WARN, "Flicker Warning", 0);
    if (photos) add(s, SET_BAND, "Flicker Band Fix", s->names);
    if (photos && exposures) {
        add(s, SET_ROWS, "Row Noise Fix", s->from);
        add(s, SET_RATE, "Flicker Rate Match", 0);
        s->rates[0] = s->rate_text; s->rates[1] = "Forget";
        show(s, "Flicker Measured", s->rates, 2);
    }
    if (photos) {
        s->times[0] = s->time_text;             /* what this feature took for the last photo */
        show(s, "Time per Photo", s->times, 1);
        add(s, SET_LOG, "Flicker Log", 0);
    }
    menu_start(&s->menu, svc, "Flicker", s->rows, s->offered);
    request(&s->worker, WORK_LOAD);
    return 0;
}
