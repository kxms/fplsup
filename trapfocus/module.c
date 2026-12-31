/* build: -Oz -mstackrealign */
/* Trap focus for fp L 3.02. With manual focus the camera takes the photo when the
 * subject at the focus point comes into focus. With autofocus it waits until
 * something enters the focus area, focuses on it and then takes the photo. */
#define FPL_MENU_ROWS 12
/* black, white, green, gray of the frame, see overlay.h */
#define OVERLAY_OWN(c) ((c) == 0xf010 || (c) == 0xffef || (c) == 0xf2e4 || (c) == 0xf898)
#include "menu.h"
#include "overlay.h"
#include "trap.c"
#include "mf_faces.h"

#define FPL_CFG_PATH "\\fpSup\\TRAP.CFG"
#define FPL_LOG_PATH "\\fpSup\\TRAP.LOG"

enum setting { SET_TRAP, SET_WHEN, SET_START, SET_MOTION, SET_FACE, SET_AREA, SET_ZONE, SET_REPEAT, SET_PAUSE, SET_EARLY, SET_RETURN, SET_LOG, SETTINGS };
enum { TRAP_OFF, TRAP_HALF, TRAP_ALWAYS };
enum { CFG_MAGIC = 0x33504154, CFG_WORDS = SETTINGS + 2, LOG_MAGIC = 0x334c4154, ENTRIES = 32 };
enum { WORK_LOAD = 1, WORK_SAVE = 2, WORK_WATCH = 4, WORK_LOG = 8 };
enum { STEP_MS = 12, IDLE_MS = 100, HOLD_MS = 50, STALE_US = 500000 };
/* Autofocus: how long it may take; the lens has come to rest; the way back; a
 * menu or a photo on the screen that is over sooner does not empty the scene. */
enum { FOCUS_US = 2000000, REST_US = 250000, SLOW_START_US = 1000000, BACK_US = 1500000, SETTLE_US = 300000, AWAY_US = 3000000, LOCKED_US = 600000, SEARCH_US = 300000, REDRAW_US = 250000 };
enum { FOCUS_AFS = 0, FOCUS_AFC = 1, AF_FAILED = 0xc328fa33 };
/* keys the buttons send; c02e7410 sends those of a cable release */
enum { S1 = 1, S2 = 2, KEY_S2_DOWN = 6, KEY_S2_UP = 7, CABLE_S1_DOWN = 0x6b, CABLE_S1_UP, CABLE_S2_DOWN, CABLE_S2_UP };

enum { FIRED = 1, STARTED = 2, NOT_SHARP = 4, NO_FACE = 8, BLURRY = 16, MANUAL = 32, SAID_SHARP = 64 };
/* What the frame on the screen shows. */
enum { SIGHT_WAIT, SIGHT_SHARP, SIGHT_BLIND };
struct sight { uint32_t shown; struct focus_rect at; uint32_t state; };
struct entry { uint32_t ms; int16_t shift, speed; uint8_t used, seen, did, change; };     /* change: of brightness, in 1/8 */
struct log { uint32_t magic, bytes, slots, count; struct entry entry[ENTRIES]; };
struct state {
    struct worker worker;
    struct phase phase;
    struct trap trap;
    uint32_t fresh;
    struct scene scene;
    uint16_t look[FIELDS];
    struct overlay overlay;
    struct sight want, sight;           /* what the frame should show, and what the painter reads */
    uint32_t drawn, seen;               /* when it was drawn; when there was a certain reading */
    uint32_t woken, asked;
    uint32_t still;                     /* since when the lens has held the distance of AF-S, 0 = no half press */
    uint32_t mode, left, settle;        /* focus mode; when live view was left, 0 = it is there; nothing counts before this time, 0 = none */
    int32_t standby;                    /* where the lens waits */
    struct menu menu;
    struct row rows[SETTINGS];
    const char *arm[3], *when[3], *start[3], *motion[3], *area[3], *zone[3], *pause[3], *logging[3];
    struct slot { struct state *state; uint32_t index; } slots[SETTINGS];
    volatile uint32_t value[SETTINGS];
    uint32_t touched, cfg[CFG_WORDS];
    struct log log;
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_set_state(struct state *);

/* ---- the shutter button ---- */
/* The button itself: a press sent as a cable release does not show here. */
static SMALL bool pressed(uint32_t button) { return CALL(uint32_t (*)(uint32_t, uint32_t), 0xc02dfc60u)(0, button) != 0; }
/* The full press while the finger holds the button half way: what c02e0dc8
 * does when that contact closes and opens. */
static SMALL void press(uint32_t key, uint32_t down)
{
    CALL(void (*)(uint32_t, uint32_t), 0xc02e0808u)(down, S2);
    if (CALL(uint32_t (*)(uint32_t), 0xc02e0af8u)(key))
        CALL(void (*)(uint32_t, uint32_t), 0xc02dfc30u)(CALL(uint32_t (*)(void), 0xc02dfb38u)(), key);
}
static SMALL bool cable(uint32_t key)
{
    return CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t), 0xc02e7410u)(CALL(uint32_t (*)(void), 0xc02e7010u)(), key, 1) != 0;
}
static SMALL bool release(uint32_t arm)
{
    if (arm == TRAP_HALF) {
        press(KEY_S2_DOWN, 1); pause_ms(HOLD_MS); press(KEY_S2_UP, 0);
        return true;
    }
    if (!cable(CABLE_S1_DOWN)) return false;        /* the button itself is in use */
    cable(CABLE_S2_DOWN); pause_ms(HOLD_MS); cable(CABLE_S2_UP); cable(CABLE_S1_UP);
    return true;
}

/* ---- the lens ---- */
static SMALL int32_t lens_now(void) { return CALL(int32_t (*)(void), 0xc035ff60u)(); }
static SMALL bool lens_still(void) { return CALL(uint32_t (*)(void), 0xc0360130u)() != 0; }
static SMALL void lens_back(const struct state *s)
{
    if (!CALL(uint32_t (*)(void), 0xc035f778u)() || !lens_still()) return;     /* no autofocus lens, or on its way */
    CALL(void (*)(int32_t), 0xc023a4e0u)(s->standby);
    const uint32_t from = microseconds();
    do pause_ms(STEP_MS); while (!lens_still() && microseconds() - from < BACK_US);
}

/* ---- the focus area in the live picture ---- */
static SMALL bool look(struct state *s, const struct focus_rect *r)
{
    enum { FINE = 4 * LOOK };           /* 16 pixels in each field, against noise */
    struct live l;
    if (!live_open(&l)) return false;
    const uint32_t *a = l.about;
    for (unsigned i = 0; i < FIELDS; i++) s->look[i] = 0;
    for (uint32_t y = 0; y < FINE; y++) {
        const uint32_t row = a[3] + ((r->y + r->h * (2 * y + 1) / (2 * FINE)) * a[5] >> 16);
        for (uint32_t x = 0; x < FINE; x++)
            s->look[y / 4 * LOOK + x / 4] += l.from[(row * a[0] + a[2] + ((r->x + r->w * (2 * x + 1) / (2 * FINE)) * a[4] >> 16)) * 2] * 16u;
    }
    live_close(&l);
    return true;
}
/* Where the trap is: the face or eye if only that counts, else around the focus
 * point. Returns false if there is no such place now. */
static SMALL bool area(const struct state *s, uint32_t mode, struct focus_rect *r)
{
    static const uint16_t part[3] = {0, 9362, 16384};       /* the point itself, a seventh, a quarter */
    if (!focus_point(r)) return false;
    /* Autofocus focuses on the camera's own area. */
    const uint32_t least = mode == FOCUS_MF ? part[s->value[SET_AREA]] : 0;
    if (r->w < least || r->h < least) {
        const uint32_t x = r->x + r->w / 2, y = r->y + r->h / 2;
        r->w = r->h = least;
        r->x = x < least / 2 ? 0 : x > 65536 - least / 2 ? 65536 - least : x - least / 2;
        r->y = y < least / 2 ? 0 : y > 65536 - least / 2 ? 65536 - least : y - least / 2;
    }
    struct focus_rect face;
    if (!s->value[SET_FACE]) return true;
    if (!face_box(&face)) return false;
    *r = face;
    return true;
}
/* The fields read there, which are larger than a small focus point: this is
 * what the frame has to show. */
static SMALL bool measure(struct state *s, struct focus_rect *r, struct focus_reading *out)
{
    struct phase_map map;
    struct focus_rect real = *r;
    if (!phase_where(&map)) return false;
    const bool good = phase_in(&s->phase, &map, r, out, &real);
    *r = real;
    if (r->x + r->w > 65536) r->w = 65536 - r->x;
    if (r->y + r->h > 65536) r->h = 65536 - r->y;
    return good;
}

/* ---- the frame on the screen ---- */
static void draw(void *context, struct canvas *c, const struct picture *p)
{
    (void)p;
    static const uint16_t color[3] = {0xffef, 0xf2e4, 0xf898};
    const struct sight now = ((const struct state *)context)->sight;
    if (!now.shown) return;
    int32_t b[4];
    overlay_place(c, &now.at, b);
    const int32_t thin = c->across >= 1600 ? 2 : 1, arm = (b[2] - b[0]) / 4;
    int32_t in[4] = {b[0] + thin, b[1] + thin, b[2] - thin, b[3] - thin};
    if (in[2] - in[0] < 8 || in[3] - in[1] < 8) return;
    overlay_frame(c, in, 2 * thin, now.state == SIGHT_SHARP ? c->across : arm, color[now.state]);
    overlay_frame(c, b, thin, now.state == SIGHT_SHARP ? c->across : arm + thin, 0xf010);
}
static SMALL void show(struct state *s)
{
    const uint32_t now = microseconds();
    const struct sight *w = &s->want;
    if (!w->shown && !s->sight.shown) return;
    if (w->shown) { overlay_attach(&s->overlay, true); if (!s->overlay.attached) return; }
    const bool same = w->shown == s->sight.shown && w->state == s->sight.state && w->at.x == s->sight.at.x && w->at.y == s->sight.at.y &&
        w->at.w == s->sight.at.w && w->at.h == s->sight.at.h;
    if (same && now - s->drawn < REDRAW_US) return;     /* now and then again: an icon may have been there */
    s->sight = *w; s->drawn = now;
    overlay_redraw();
}

/* ---- watching, from the worker task ---- */
static SMALL int16_t narrow(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }
static void note(struct state *s, uint32_t now, const struct focus_reading *r, uint32_t did)
{
    if (!s->value[SET_LOG]) return;
    struct entry *e = s->log.entry + s->log.count++ % ENTRIES;
    const uint32_t change = s->scene.change / 32;
    e->ms = now / 1000;
    e->shift = narrow(r->shift); e->speed = narrow(s->trap.speed);
    e->used = (uint8_t)r->used; e->seen = (uint8_t)r->seen; e->did = (uint8_t)did; e->change = (uint8_t)(change > 255 ? 255 : change);
}
/* The camera's autofocus works. True once the subject is sharp: by the phase
 * readings twice in a row with the lens at rest, or because the camera says so
 * and the lens stays where it is. */
static bool focused(struct state *s, uint32_t arm, uint32_t mode, int32_t zone, uint32_t least)
{
    const uint32_t from = microseconds();
    const int32_t first = lens_now();
    uint32_t rest = from, now = from, sharp = 0;
    bool moved = false, good = false, done = false;
    struct focus_reading reading = {0};
    struct focus_rect r, at;
    do {
        pause_ms(STEP_MS);
        now = microseconds();
        /* A press sent as a cable release does not show on the button. A finger there takes over. */
        if (s->value[SET_TRAP] != arm || focus_mode() != mode || !live_view() || !focus_point(&at) || pressed(S2) || pressed(S1) != (arm == TRAP_HALF)) return false;
        if (lens_now() != first) moved = true;
        if (!lens_still()) { rest = now; sharp = 0; }
        else if (phase_read(&s->phase) == PHASE_NEW) {
            if (area(s, mode, &at)) { r = at; good = measure(s, &r, &reading); } else good = false;     /* the eye may be gone for a moment */
            /* The lens is at rest too before the camera has begun. */
            sharp = good && (moved || now - from >= SEARCH_US) && reading.shift <= zone && reading.shift >= -zone ? sharp + 1 : 0;
            note(s, now, &reading, STARTED);
            if (sharp >= AGREE) done = true;
        }
        if (now - rest >= REST_US && (moved || now - from >= SLOW_START_US) && !BYTE(AF_FAILED)) done = true;
    } while (!done && now - from < FOCUS_US);
    if (!done) return false;
    if (s->value[SET_FACE]) return area(s, mode, &r);   /* the face itself tells that somebody is there */
    s->want.state = SIGHT_SHARP; show(s);
    return look(s, &s->want.at) && !scene_empty(&s->scene, s->look, good, reading.shift, s->value[SET_START], least, lens_now() == s->standby);
}
/* Something entered the focus area: focus on it and take the photo. */
static bool shoot(struct state *s, uint32_t arm, uint32_t mode, int32_t zone, uint32_t least)
{
    const struct focus_reading none = {0};
    bool fired = false;
    if (arm == TRAP_HALF) {
        if (focused(s, arm, mode, zone, least)) fired = release(arm);
    } else {
        if (!cable(CABLE_S1_DOWN)) return false;    /* the button itself is in use */
        if (focused(s, arm, mode, zone, least)) { cable(CABLE_S2_DOWN); pause_ms(HOLD_MS); cable(CABLE_S2_UP); fired = true; }
        cable(CABLE_S1_UP);
        pause_ms(HOLD_MS);
        if (s->value[SET_RETURN]) lens_back(s);
        else scene_forget(&s->scene);               /* everything looks different from here */
    }
    if (!fired) { s->trap.fired_at = microseconds(); s->trap.resting = 1; }
    note(s, microseconds(), &none, fired ? FIRED : NOT_SHARP);
    s->settle = (microseconds() + SETTLE_US) | 1;
    s->scene.entered = 0;
    return fired;
}
static SMALL void forget(struct state *s) { trap_forget(&s->trap); scene_forget(&s->scene); s->settle = 0; }
static uint32_t watch(struct state *s)
{
    static const uint16_t zone[3] = {PHASE_ONE / 4, PHASE_ONE / 2, PHASE_ONE}, rest[3] = {500, 1000, 3000}, motion[3] = {12 * 256, 6 * 256, 3 * 256};
    const uint32_t arm = s->value[SET_TRAP], mode = focus_mode(), now = microseconds();
    struct focus_rect r;
    const bool half = pressed(S1);
    /* "One" photo per press, or with "Always" until the button was touched. */
    if (arm == TRAP_HALF ? !half : half) s->trap.done = 0;
    if (mode != s->mode) { s->mode = mode; s->woken = 0; forget(s); }
    s->want.shown = 0;
    if (!live_view()) {
        trap_forget(&s->trap);
        if (!s->left) s->left = now | 1;
        if ((int32_t)(now - s->left) > AWAY_US) scene_forget(&s->scene);
        s->settle = (now + SETTLE_US) | 1;
        return IDLE_MS;
    }
    s->left = 0;
    if (mode == FOCUS_MF) face_ask(&s->woken);
    if (s->value[SET_FACE]) faces_keep(&s->asked);
    struct focus_reading reading = {0};
    /* The frame is there as soon as the trap is set, also before the button is held. */
    const bool place = mode <= FOCUS_MF && !magnified() && area(s, mode, &r);
    const uint32_t read = place ? phase_read(&s->phase) : PHASE_NONE;
    const bool good = place && read != PHASE_NONE && measure(s, &r, &reading);
    if (good) s->seen = now;
    if (place) { s->want.shown = 1; s->want.at = r; s->want.state = s->trap.confirm.sharp ? SIGHT_SHARP : now - s->seen > STALE_US ? SIGHT_BLIND : SIGHT_WAIT; }
    if (!place && s->value[SET_FACE] && mode <= FOCUS_MF) {
        /* Nobody there. That is outside, and nothing is learned from it. */
        trap_forget(&s->trap); s->trap.outside = 1; s->scene.entered = 0;
        return STEP_MS * 2;
    }
    if (!place || pressed(S2) || (arm == TRAP_HALF) != half) {
        forget(s); s->still = 0;
        return half || arm != TRAP_HALF ? IDLE_MS : STEP_MS * 2;
    }
    if (read == PHASE_NONE) { forget(s); return IDLE_MS; }
    if (read == PHASE_SAME) {
        if (now - s->fresh > STALE_US) trap_forget(&s->trap);
        return STEP_MS;
    }
    s->fresh = now;
    if (s->settle && (int32_t)(now - s->settle) < 0) return STEP_MS;
    s->settle = 0;
    /* A distance that autofocus holds, with the button half way, is a trap like one set by hand. */
    const bool fixed = mode == FOCUS_MF || (mode == FOCUS_AFS && arm == TRAP_HALF);
    if (mode != FOCUS_MF && fixed) {        /* the end of focusing itself is no subject that gets sharp */
        if (!s->still || !lens_still()) s->still = now | 1;
        if ((int32_t)(now - s->still) < LOCKED_US) { forget(s); return STEP_MS; }
    }
    if (!s->scene.known) s->standby = lens_now();
    /* Stray readings can say "sharp" while the picture is a blur. */
    const bool wide = s->value[SET_ZONE] == 2, blurry = !wide && good && reading.shift <= PHASE_ONE && reading.shift >= -PHASE_ONE && picture_blur(&r) >= BLURRED;
    const uint32_t least = motion[s->value[SET_MOTION]];
    bool moved = false, there = false;
    if (look(s, &r) && !s->value[SET_FACE]) there = scene_step(&s->scene, s->look, good, reading.shift, s->value[SET_START], least, &moved);
    const struct trap_rule rule = {
        .when = s->value[SET_WHEN], .zone = zone[s->value[SET_ZONE]], .early = s->value[SET_EARLY],
        .one = !s->value[SET_REPEAT], .rest = rest[s->value[SET_PAUSE]] * 1000u,
    };
    if (s->value[SET_FACE]) { moved = true; there = true; }     /* somebody is there: nothing else has to move */
    bool fire = trap_step(&s->trap, &rule, now, good && !blurry, reading.shift, moved);
    if (!fixed) fire = there && !s->trap.resting && !(rule.one && s->trap.done);
    note(s, now, &reading, (mode == FOCUS_MF ? MANUAL : 0) | (blurry ? BLURRY : 0) | (s->trap.confirm.sharp ? SAID_SHARP : 0));
    if (fire && (fixed ? release(arm) : shoot(s, arm, mode, rule.zone, least))) {
        trap_fired(&s->trap, microseconds());
        if (fixed) note(s, now, &reading, FIRED);
    }
    return STEP_MS;
}

/* ---- card files, only from the worker task ---- */
static const uint8_t limit[SETTINGS] = {3, 3, 3, 3, 2, 3, 3, 2, 3, 2, 2, 2};
static void load(struct state *s)
{
    if (!card_file(&s->worker, FPL_CFG_PATH, s->cfg, sizeof s->cfg, false)) return;
    if (s->cfg[0] != CFG_MAGIC || s->cfg[CFG_WORDS - 1] != checksum(s->cfg, CFG_WORDS - 1)) return;
    for (unsigned i = 0; i < SETTINGS; i++) if (s->cfg[1 + i] >= limit[i]) return;
    if (__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) return;
    for (unsigned i = 0; i < SETTINGS; i++) s->value[i] = s->cfg[1 + i];
    /* A camera that was just switched on takes no photos by itself. */
    if (s->value[SET_TRAP] == TRAP_ALWAYS) s->value[SET_TRAP] = TRAP_OFF;
}
static void save(struct state *s)
{
    s->cfg[0] = CFG_MAGIC;
    for (unsigned i = 0; i < SETTINGS; i++) s->cfg[1 + i] = s->value[i];
    s->cfg[CFG_WORDS - 1] = checksum(s->cfg, CFG_WORDS - 1);
    card_file(&s->worker, FPL_CFG_PATH, s->cfg, sizeof s->cfg, true);
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    if (jobs & WORK_LOAD) load(s);
    if (jobs & WORK_SAVE) save(s);
    if (jobs & WORK_LOG) card_file(&s->worker, FPL_LOG_PATH, &s->log, sizeof s->log, true);
    if (!s->value[SET_TRAP]) {
        trap_forget(&s->trap); s->want.shown = 0;
        if (!s->sight.shown) { overlay_attach(&s->overlay, false); return; }    /* the task ends */
        show(s);                        /* once more, so that the screen task clears it */
        pause_ms(IDLE_MS);
        __atomic_fetch_or(&s->worker.jobs, WORK_WATCH, __ATOMIC_SEQ_CST);
        return;
    }
    const uint32_t wait = watch(s);
    show(s);
    pause_ms(wait);
    __atomic_fetch_or(&s->worker.jobs, WORK_WATCH, __ATOMIC_SEQ_CST);
}

/* ---- menu ---- */
static int get(void *arg) { const struct slot *p = arg; return (int)p->state->value[p->index]; }
static int set(void *arg, int v)
{
    const struct slot *p = arg;
    struct state *s = p->state;
    if (v < 0 || v >= limit[p->index]) return -1;
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    s->value[p->index] = (uint32_t)v;
    if (p->index == SET_TRAP) { s->trap.done = 0; s->mode = ~0u; }
    request(&s->worker, WORK_SAVE);
    return 0;
}
static int log_set(void *arg, int v)
{
    if (v != 2) return set(arg, v);
    request(&((const struct slot *)arg)->state->worker, WORK_LOG);
    return 0;
}
static void add(struct state *s, unsigned i, const char *title, const char **choices, const char *a, const char *b, const char *c)
{
    struct row *r = s->rows + i;
    s->slots[i].state = s; s->slots[i].index = i;
    r->kind = choices ? ROW_LIST : ROW_TOGGLE;
    if (choices) { r->n_choices = 3; choices[0] = a; choices[1] = b; choices[2] = c; }
    r->title = title; r->get = get; r->set = set; r->choices = choices; r->arg = s->slots + i;
}

int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    fpl_set_state(s);
    s->value[SET_MOTION] = 1; s->value[SET_AREA] = 1; s->value[SET_ZONE] = 1; s->value[SET_PAUSE] = 1; s->value[SET_REPEAT] = 1; s->value[SET_RETURN] = 1;
    s->log.magic = LOG_MAGIC; s->log.bytes = sizeof(struct entry); s->log.slots = ENTRIES;
    overlay_begin(&s->overlay, draw, s);
    svc->borrow(svc, block, block + whole);
    flush();
    add(s, SET_TRAP, "Trap Focus", s->arm, "Off", "Half Press", "Always");
    add(s, SET_WHEN, "MF: Fire When", s->when, "Gets Sharp", "Is Sharp", "Moves & Sharp");
    add(s, SET_START, "AF: Start When", s->start, "Motion", "Distance", "Both");
    add(s, SET_MOTION, "Motion Sensing", s->motion, "Low", "Normal", "High");
    add(s, SET_FACE, "Only Face/Eye", 0, 0, 0, 0);
    add(s, SET_AREA, "MF: Trap Area", s->area, "Focus Point", "Medium", "Large");
    add(s, SET_ZONE, "Focus Zone", s->zone, "Exact", "Normal", "Wide");
    add(s, SET_REPEAT, "Keep Firing", 0, 0, 0, 0);
    add(s, SET_PAUSE, "Pause Between", s->pause, "0.5 s", "1 s", "3 s");
    add(s, SET_EARLY, "Fire Early", 0, 0, 0, 0);
    add(s, SET_RETURN, "AF: Return Focus", 0, 0, 0, 0);
    add(s, SET_LOG, "Trap Log", s->logging, "Off", "On", "Save Now");
    s->rows[SET_LOG].set = log_set;
    face_unlock(svc);
    faces_start(svc);
    menu_start(&s->menu, svc, "Trap Focus", s->rows, SETTINGS);
    request(&s->worker, WORK_LOAD);
    return 0;
}
