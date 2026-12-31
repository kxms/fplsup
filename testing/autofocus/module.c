/* AF-C behaviour, face hold and eye display for fp L 3.02. */
#include "menu.h"
#include "hold.c"
#include "track.c"
#include "patches.h"

#define FPL_TRACE_PATH "\\fpSup\\AFTRACE.LOG"
#define FPL_CFG_PATH "\\fpSup\\AF-C.CFG"

enum setting { SET_MODE, SET_AF, SET_FACE, SET_EYE, SET_LOG, SETTINGS };
enum { CFG_MAGIC = 0x31434641, CFG_WORDS = SETTINGS + 2 };
enum { WORK_LOAD = 1, WORK_SAVE = 2, WORK_TRACE = 4, HOLD_US = 400000, EVENTS = 48, SAMPLES = 160, TRACE_MAGIC = 0x34544641 };
/* What AF-C did, while "AF-C Log" is on; "Save Now" writes it to the card. */
enum event_kind { EV_START, EV_RUN, EV_WAIT, EV_AGAIN, EV_SWITCH, EV_AIM };
enum event_way { WAY_STOCK, WAY_DRIVE, WAY_NEAR, WAY_SEARCH };
struct event {
    uint32_t ms;
    uint8_t kind, what;             /* START: way; AGAIN: enum refocus; AIM: detector type */
    uint8_t result, confidence;     /* enum track_result; best confidence */
    int16_t steps, depth;           /* lens steps to the subject; depth of focus */
    int16_t lens, brightness, aperture;     /* brightness and aperture in 1/1024 stops */
    uint8_t readings, average, lowest, failed;  /* usable readings; picture similarity in percent */
    uint8_t mode, command, focus, frame_area;
    uint8_t why, frames, sure, moves;       /* why no phase detection; since the last WAIT: frames, those with the subject, lens moves */
};
/* Single frames, for the delay between lens and reading. */
struct sample { uint16_t ms; int16_t lens, steps; uint8_t readings, note; };    /* note: result, +8 lens busy, +16 areas just moved */
struct trace { uint32_t magic, count, event_bytes, slots, samples, sample_bytes, sample_slots, reserved;
    struct event event[EVENTS]; struct sample sample[SAMPLES]; };
struct held { uint32_t words[13], at, valid; };
struct state {
    struct worker worker;
    struct held face, eye;
    struct hold_state hold;
    struct trace trace;
    struct track track;
    uint32_t second, frames, sure_frames, moves, driven;
    uint32_t begun;                         /* a focus run began and the tracker has not taken over */
    enum track_result result;               /* this frame's */
    int32_t steps, depth, confidence, readings;
    int32_t lens; uint32_t rest;            /* last lens position, frames since it last changed */
    int32_t aim[4], sight[4];               /* face, eye or object: where the areas are; where it was last seen */
    uint32_t aim_type, sight_type, aimed, checked, doubt, tuned;
    volatile uint32_t crossed[2];           /* layers that show the eye lines */
    struct menu menu;
    struct row rows[SETTINGS];
    uint32_t offered;                       /* rows in use */
    const char *names[3], *logging[3];
    struct slot { struct state *state; uint32_t index; } slots[SETTINGS];
    volatile uint32_t value[SETTINGS];
    uint32_t claimed[GROUPS];
    uint32_t touched;
    uint32_t cfg[CFG_WORDS];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
extern int fpl_face_original(uint32_t, uint32_t, uint32_t *);
extern int fpl_eye_original(uint32_t, uint32_t, uint32_t *);
extern void fpl_draw_original(uint32_t, uint32_t, const int32_t *, const uint32_t *, uint32_t);
extern void fpl_erase_hook(void);
extern void fpl_layer_hook(void);
extern uint32_t fpl_frame_original(uint32_t, uint32_t);
extern int fpl_scene_original(uint32_t, uint32_t, uint32_t, uint32_t);
extern void fpl_focus_original(uint32_t, uint32_t, uint32_t, uint32_t *);
extern int32_t fpl_finish_original(uint32_t, int32_t);

static void apply(const struct state *s)
{
    const uint32_t on[GROUPS] = {s->value[SET_AF], s->value[SET_FACE]};
    const uint32_t mode = s->value[SET_MODE] < AF_MODES ? s->value[SET_MODE] : 0;
    bool changed = false;
    for (unsigned i = 0; i < PATCHES; i++) {
        const struct patch *p = patches + i;
        if (!s->claimed[p->group]) continue;
        const uint32_t want = on[p->group] ? p->value[p->group == GROUP_AF ? mode : 0] : p->stock;
        volatile uint32_t *at = (volatile uint32_t *)(uintptr_t)p->address;
        if (*at != want) { *at = want; changed = true; }
    }
    if (changed) flush();
}

/* ---- card files, only from the worker task ---- */
static const uint8_t limit[SETTINGS] = {3, 2, 2, 2, 2};
static void load(struct state *s)
{
    uint32_t n = CFG_WORDS;                 /* files of earlier versions end before the log setting */
    if (!card_file(&s->worker, FPL_CFG_PATH, s->cfg, 4 * n, false) &&
        !card_file(&s->worker, FPL_CFG_PATH, s->cfg, 4 * --n, false)) return;
    if (s->cfg[0] != CFG_MAGIC || s->cfg[n - 1] != checksum(s->cfg, n - 1)) return;
    for (unsigned i = 0; i < n - 2; i++) if (s->cfg[1 + i] >= limit[i]) return;
    if (__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) return;
    for (unsigned i = 0; i < n - 2; i++) s->value[i] = s->cfg[1 + i];
    apply(s);
}
static void save(struct state *s)
{
    for (unsigned i = 0; i < CFG_WORDS; i++) s->cfg[i] = 0;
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
    if (jobs & WORK_TRACE) card_file(&s->worker, FPL_TRACE_PATH, &s->trace, sizeof s->trace, true);
}

/* ---- face and eye area: bridge short dropouts instead of refocusing on the
 * ordinary AF area ---- */
static const uint16_t kept[13] = {0, 1, 2, 3, 4, 0x405, 0x406, 0x407, 0x408, 0x805, 0x806, 0x807, 0x808};
static int hold(struct held *h, int found, uint32_t *area)
{
    if (!fpl_state()->value[SET_FACE]) { h->valid = 0; return found; }
    const uint32_t now = microseconds();
    if (found) {
        for (unsigned i = 0; i < 13; i++) h->words[i] = area[kept[i]];
        h->at = now; h->valid = 1;
        return found;
    }
    if (!h->valid || now - h->at > HOLD_US) { h->valid = 0; return 0; }
    for (unsigned i = 0; i < 13; i++) area[kept[i]] = h->words[i];
    return 1;
}
static int face_area(uint32_t a, uint32_t b, uint32_t *area)
{
    return hold(&fpl_state()->face, fpl_face_original(a, b, area), area);
}
static int eye_area(uint32_t a, uint32_t b, uint32_t *area)
{
    return hold(&fpl_state()->eye, fpl_eye_original(a, b, area), area);
}

/* ---- AF-C while the shutter button is half pressed ----
 * Task c0289f08 makes one complete focus run after another; between them the
 * lens rests, and the phase areas stay where the face or object was when the
 * run began. Here, between runs, the areas move along, phase detection is read
 * in every frame, and the lens goes straight to the subject. */
enum { PHASE_DATA = 0xc320562c, PHASE_AREAS = PHASE_DATA + 0x5b14, PHASE_CLASS = PHASE_DATA + 0x73534, PHASE_ROWS = PHASE_DATA + 0x765a8,
       PHASE_DRIVES = PHASE_DATA + 0x7db28, PHASE_TARGET = PHASE_DATA + 0x7db2c, PHASE_SCALE = PHASE_DATA + 0x7db30, PHASE_ZERO = 0x2a0,
       AREA_OFF = 0xc32992ec, SELECTED = 0xc3286ad0, SEEN = SELECTED + 0x2024, SEEN_BOX = SEEN + 0x1014,
       AF_FAILED = 0xc328fa33, AF_RESULT = 0xc328f908, AF_RESULT_2 = 0xc328f988, AF_COMMAND = 0x20c8, AF_AREA = 0x5c, AF_BRIGHTNESS = 0x8c, AF_APERTURE = 0x2170,
       NO_DRIVE = 0xc33d35e4, FOCUS_MODE = 0x1bc, FOCUS_CONTINUOUS = 1,
       REST = 2 /* frames until a reading belongs to the resting lens */, AIM_PAUSE = 6, CHECK_EVERY = 16 };

static uint32_t focus_mode(void)
{
    return WORD(CALL(uint32_t (*)(uint32_t), 0xc0203d60u)(CALL(uint32_t (*)(void), 0xc0203b70u)()) + FOCUS_MODE);
}
static uint32_t task_state(void) { return CALL(uint32_t (*)(void), 0xc0289058u)(); }
static int32_t lens_now(void) { return CALL(int32_t (*)(void), 0xc035ff60u)(); }
static bool lens_absolute(void) { return CALL(uint32_t (*)(void), 0xc0360260u)() != 0; }
static bool ours(const struct state *s, uint32_t frame)
{
    const uint32_t command = WORD(frame + AF_COMMAND);
    return s->value[SET_AF] && s->tuned && (command == 1 || command == 4) && focus_mode() == FOCUS_CONTINUOUS;
}
/* Which areas can be trusted: the calls made when the button is first pressed. */
static void check_areas(struct state *s, uint32_t frame)
{
    s->checked = 0;
    if (!*(uint8_t *)(uintptr_t)(CALL(uint32_t (*)(void), 0xc0326138u)() + 0xfc) || !CALL(uint32_t (*)(void), 0xc0362e58u)()) return;
    CALL(void (*)(uint32_t, uint32_t, uint32_t, uint32_t), 0xc0278728u)(PHASE_DATA, frame, 1, 0);
    CALL(void (*)(uint32_t, uint32_t, uint32_t), 0xc0283a58u)(PHASE_DATA, frame, 1);
    CALL(void (*)(uint32_t, uint32_t, uint32_t), 0xc0283bf8u)(PHASE_DATA, frame, 1);
    CALL(void (*)(uint32_t, uint32_t, uint32_t), 0xc0283f00u)(PHASE_DATA, frame, 1);
    CALL(void (*)(uint32_t), 0xc0284fa8u)(PHASE_DATA);
}
/* Depth of focus to one side in lens steps, as c0282c20 computes it. */
static int32_t focus_depth(uint32_t frame)
{
    int32_t (*const number)(uint32_t) = CALL(int32_t (*)(uint32_t), 0xc04cbf80u);
    const int32_t open = number(CALL(uint32_t (*)(void), 0xc0362fc0u)()), depth = CALL(int32_t (*)(uint32_t), 0xc03600e0u)(3) / 2;
    const int32_t wide = open > 0 ? depth * number(WORD(WORD(frame + AF_APERTURE))) / open : depth;
    return wide > 2 ? wide : 2;
}
/* All readings of this frame, every row of every area, in lens steps. */
static unsigned read_phase(struct state *s, struct candidate *c)
{
    unsigned n = 0;
    s->confidence = 0;
    const uint32_t areas = WORD(PHASE_AREAS), scale = WORD(PHASE_SCALE), policy = CALL(uint32_t (*)(void), 0xc02a7670u)();
    int32_t (*const needed)(uint32_t, uint32_t, uint32_t) = CALL(int32_t (*)(uint32_t, uint32_t, uint32_t), WORD(WORD(policy) + 0x30));
    const int32_t aperture = CALL(int32_t (*)(void), 0xc0362ef8u)();
    for (uint32_t a = 0; a < areas && a < 51; a++) {
        const uint32_t rows = PHASE_ROWS + 0x100 * a;
        uint32_t count = CALL(uint32_t (*)(uint32_t, uint32_t), 0xc0287238u)(PHASE_AREAS, a);
        if (WORD(AREA_OFF + 4 * a) || (int32_t)WORD(rows + 8) > aperture || CALL(uint32_t (*)(uint32_t), 0xc024e7a8u)(a) ||
            !(CALL(uint32_t (*)(uint32_t, uint32_t), 0xc027f3a8u)(PHASE_DATA, a) & 255)) continue;
        const int32_t enough = needed(policy, a, WORD(PHASE_CLASS + 4 * a));
        if (count > WORD(rows)) count = WORD(rows);
        for (uint32_t k = 0; k < count && k < 31; k++) {
            const uint32_t e = CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t), 0xc0287358u)(PHASE_AREAS, a, k), line = WORD(rows + 8 + 8 * k);
            const int32_t sure = (int32_t)WORD(e + 8), raw = (int32_t)(WORD(e) + scale * PHASE_ZERO);
            if (WORD(e + 4) || sure <= 0 || sure * 2 < enough) continue;
            const int32_t range = CALL(int32_t (*)(uint32_t), 0xc03602c0u)(line);
            if (range > 0 && (raw > range || raw < -range)) continue;
            if (sure > s->confidence) s->confidence = sure;
            if (n == TRACK_CANDIDATES) return n;
            c[n].steps = CALL(int32_t (*)(uint32_t, uint32_t, uint32_t, int32_t), 0xc0284f10u)(PHASE_DATA, line, WORD(rows + 12 + 8 * k), raw);
            c[n++].weight = sure >= enough ? sure - enough + 8 : 0;
        }
    }
    return n;
}
static int32_t reachable(uint32_t frame, int32_t to)
{
    int32_t (*const end)(uint32_t, uint32_t, uint32_t, uint32_t) = CALL(int32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t), 0xc023a280u);
    const int32_t near = end(frame, 1, 0, 0), far = end(frame, 1, 1, 0);
    return to < near ? near : to > far ? far : to;
}
/* Direct move, as c02839a0 does it. A lens without absolute positions gets the distance. */
static bool drive(uint32_t frame, int32_t to)
{
    const int32_t from = lens_now();
    const bool absolute = lens_absolute();
    if (absolute) to = reachable(frame, to);
    else {
        const uint32_t end = CALL(uint32_t (*)(void), 0xc0360270u)();
        if ((to > from && end == 2) || (to < from && end == 1)) return false;
    }
    if (to == from) return false;
    CALL(void (*)(int32_t, uint32_t, uint32_t), 0xc03601d8u)(absolute ? to : to - from, to < from ? 1 : 2, 0);
    WORD(AF_RESULT) = WORD(AF_RESULT_2) = (uint32_t)to;
    return true;
}

static int16_t clamp16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v); }
static uint8_t clamp8(int32_t v) { return (uint8_t)(v > 255 ? 255 : v < 0 ? 0 : v); }
static void record_event(struct state *s, enum event_kind kind, uint32_t what, uint32_t scene, uint32_t frame)
{
    if (!s->value[SET_LOG]) return;
    struct event *e = s->trace.event + s->trace.count++ % EVENTS;
    e->ms = microseconds() / 1000; e->kind = (uint8_t)kind; e->what = (uint8_t)what;
    e->result = (uint8_t)s->result; e->confidence = clamp8(s->confidence);
    e->steps = clamp16(s->steps); e->depth = clamp16(s->depth); e->lens = clamp16(lens_now());
    e->brightness = clamp16((int32_t)WORD(frame + AF_BRIGHTNESS)); e->aperture = clamp16((int32_t)WORD(WORD(frame + AF_APERTURE)));
    e->readings = clamp8(s->readings); e->average = clamp8(scene ? (int32_t)WORD(scene + 0x204) : 0); e->lowest = clamp8(scene ? (int32_t)WORD(scene + 0x200) : 0);
    e->failed = BYTE(AF_FAILED); e->mode = (uint8_t)(s->value[SET_AF] ? s->value[SET_MODE] : 3);
    e->command = (uint8_t)WORD(frame + AF_COMMAND); e->focus = (uint8_t)focus_mode(); e->frame_area = (uint8_t)WORD(frame + AF_AREA);
    e->why = (uint8_t)WORD(NO_DRIVE); e->frames = clamp8((int32_t)s->frames); e->sure = clamp8((int32_t)s->sure_frames); e->moves = clamp8((int32_t)s->moves);
}
static void record_sample(struct state *s, uint32_t now, uint32_t note)
{
    if (!s->value[SET_LOG]) return;
    struct sample *p = s->trace.sample + s->trace.samples++ % SAMPLES;
    p->ms = (uint16_t)(now / 1000); p->lens = clamp16(s->lens); p->steps = clamp16(s->steps);
    p->readings = clamp8(s->readings); p->note = (uint8_t)(s->result | note);
}

static int32_t gap(int32_t a, int32_t b) { return a < b ? b - a : a - b; }
/* How far box b is from box a, in 1/8 of its size. */
static int32_t shift(const int32_t *a, const int32_t *b)
{
    const int32_t w = a[2] - a[0], h = a[3] - a[1], size = w > h ? w : h;
    const int32_t x = gap(a[0] + a[2], b[0] + b[2]), y = gap(a[1] + a[3], b[1] + b[3]), z = gap(b[2] - b[0], w);
    const int32_t far = x > y ? x : y;
    return (far > z ? far : z) * 4 / (size > 0 ? size : 1);
}
static void copy_box(int32_t *to, const int32_t *from) { for (unsigned i = 0; i < 4; i++) to[i] = from[i]; }
/* Keep the areas on the detected face, eye or object. Returns whether it is
 * still the same one. A different one, or none, has to last as long as any
 * other new subject. */
static bool follow_sight(struct state *s, uint32_t frame, uint32_t now)
{
    static const uint16_t patience_ms[3] = {500, 1500, 200};
    CALL(void (*)(uint32_t, uint32_t), 0xc02730d8u)(SELECTED, frame);
    uint32_t type = WORD(SEEN);
    if (type < 1 || type > 3 || !WORD(SEEN + 4) || WORD(SEEN + 8) > 63) type = 0;
    int32_t box[4] = {0, 0, 0, 0};
    if (type) for (unsigned i = 0; i < 4; i++) box[i] = (int32_t)WORD(SEEN_BOX + 16 * WORD(SEEN + 8) + 4 * i);
    if (s->aimed < 255) s->aimed++;
    /* Eye and face are two views of one person: only the place counts. */
    const bool known = type && s->sight_type, near = known && shift(s->sight, box) <= (type == s->sight_type ? 8 : 24);
    if (type == 0 && s->aim_type == 0) { s->doubt = 0; return false; }
    if (near) {
        s->doubt = 0; s->sight_type = type; copy_box(s->sight, box);
        const int32_t moved = type == s->aim_type ? shift(s->aim, box) : 8;
        if (moved < 1 || (s->aimed < AIM_PAUSE && (moved < 4 || s->aimed < REST + 1))) return true;
    } else {
        const uint32_t mode = s->value[SET_MODE] < AF_MODES ? s->value[SET_MODE] : 0;
        if (!s->doubt) s->doubt = now | 1;
        if ((now | 1) - s->doubt < patience_ms[mode] * 1000u) return false;
        s->doubt = 0; s->sight_type = type; copy_box(s->sight, box);
        track_free(&s->track);
        record_event(s, EV_AIM, type, 0, frame);
    }
    s->aim_type = type; copy_box(s->aim, box); s->aimed = 0; s->checked = 255;
    BYTE(frame + 0x20c4) = 1;
    CALL(void (*)(uint32_t), 0xc0255308u)(frame);   /* phase and contrast areas, as at the start of a run */
    BYTE(frame + 0x20c4) = 0;
    return near;
}

/* c02a4848(policy, frame): asked once per frame before the task acts. */
static uint32_t each_frame(uint32_t policy, uint32_t frame)
{
    struct state *s = fpl_state();
    const uint32_t result = fpl_frame_original(policy, frame), task = task_state();
    if (WORD(task) != 0 || !ours(s, frame)) { s->rest = 0; return result; }
    const uint32_t now = microseconds();
    const int32_t lens = lens_now();
    const bool still = CALL(uint32_t (*)(void), 0xc0360130u)() != 0;
    if (!still || lens != s->lens) { s->rest = 0; track_moved(&s->track); } else if (s->rest < 255) s->rest++;
    s->lens = lens; s->depth = focus_depth(frame);
    if (s->begun && still) {                /* the run is over: take over from here */
        s->begun = 0; s->second = now; s->rest = s->frames = s->sure_frames = s->moves = 0; s->doubt = 0;
        if (BYTE(AF_FAILED) == 1) track_free(&s->track); else track_begin(&s->track, now, lens, !s->driven);
        s->result = TRACK_BLIND; s->steps = s->readings = 0;
        record_event(s, EV_RUN, 0, 0, frame);
    }
    const bool same = follow_sight(s, frame, now);
    s->frames++;
    enum track_result r = TRACK_BLIND;
    const bool valid = still && s->rest >= REST && s->aimed >= REST;
    if (valid) {
        if (++s->checked > CHECK_EVERY) check_areas(s, frame);
        struct candidate c[TRACK_CANDIDATES];
        const unsigned n = CALL(uint32_t (*)(uint32_t, uint32_t), 0xc028cdd0u)(task, frame) ? read_phase(s, c) : 0;
        const struct track_input in = {now, s->value[SET_MODE], lens, s->depth, same, n, c};
        int32_t to = lens;
        r = track_step(&s->track, &in, &to);
        s->readings = (int32_t)n;
        s->steps = r == TRACK_OTHER ? s->track.other - lens : r == TRACK_BLIND ? 0 : s->track.position - lens;
        s->result = r; s->sure_frames += r == TRACK_HOLD || r >= TRACK_MOVE;
        if (r == TRACK_SWITCH) record_event(s, EV_SWITCH, 0, 0, frame);
        if (r >= TRACK_MOVE && drive(frame, to)) {
            s->moves++; s->rest = 0; track_moved(&s->track);
            /* Positions of such a lens start again after every move. */
            if (!lens_absolute()) { s->begun = 1; s->driven = 1; }
        }
    }
    if (s->rest < 12 || !(s->frames & 7)) record_sample(s, now, (still ? 0 : 8) | (s->aimed < REST ? 16 : 0));
    if (now - s->second >= 1000000) {
        record_event(s, EV_WAIT, 0, 0xc33cfd80, frame);
        s->second = now; s->frames = s->sure_frames = s->moves = 0;
    }
    return 0;
}

/* c0287618(scene, frame, what, x): what 0 asks "still the same picture?" */
static int scene_check(uint32_t scene, uint32_t frame, uint32_t what, uint32_t x)
{
    struct state *s = fpl_state();
    const int same = fpl_scene_original(scene, frame, what, x);
    if (what || !ours(s, frame)) return same;
    /* After a failed run the camera always says "changed": ask its numbers. */
    const bool failed = BYTE(AF_FAILED) == 1 && !s->track.have;
    const bool changed = failed ? WORD(scene + 0x204) < 82 || WORD(scene + 0x200) < 70 : !same;
    const uint32_t now = microseconds();
    const struct hold_input in = {now, s->value[SET_MODE], s->result != TRACK_BLIND || (s->track.have && now - s->track.seen < 400000), changed, failed};
    const enum refocus why = hold_check(&s->hold, &in);
    if (why) record_event(s, EV_AGAIN, why, scene, frame);
    return !why;
}

/* The drive stops a few depth units short, for a contrast sweep to finish.
 * Without that sweep it has to go all the way. */
static void full_way(uint32_t frame)
{
    const uint32_t run = WORD(frame + 0x217c);
    int32_t rest = CALL(int32_t (*)(uint32_t, uint32_t), 0xc02a2d20u)(0, 2) * (int32_t)WORD(run + 0xc);
    if (WORD(run + 0x2c) == 1) rest = -rest;
    WORD(PHASE_TARGET) += (uint32_t)rest;
    WORD(AF_RESULT) += (uint32_t)rest; WORD(AF_RESULT_2) += (uint32_t)rest;
}

/* c028a6a0(task, frame, x, y) prepares a focus run. The camera can finish one
 * with phase detection alone (c0282c20), but uses that only for command 8. */
static void focus_begin(uint32_t task, uint32_t frame, uint32_t x, uint32_t *y)
{
    struct state *s = fpl_state();
    fpl_focus_original(task, frame, x, y);
    enum event_way way = WAY_STOCK;
    hold_begin(&s->hold); s->driven = 0; s->begun = 1; s->frames = s->sure_frames = s->moves = 0;
    s->result = TRACK_BLIND; s->steps = s->readings = s->confidence = 0;
    /* This run's areas were just placed on what is seen now. */
    s->aim_type = s->sight_type = 0; s->aimed = REST; s->doubt = 0;
    if (ours(s, frame)) {
        const uint32_t type = WORD(SEEN);
        if (type >= 1 && type <= 3 && WORD(SEEN + 4) && WORD(SEEN + 8) < 64) {
            s->aim_type = s->sight_type = type;
            for (unsigned i = 0; i < 4; i++) s->aim[i] = s->sight[i] = (int32_t)WORD(SEEN_BOX + 16 * WORD(SEEN + 8) + 4 * i);
        }
        way = WAY_SEARCH;
        BYTE(PHASE_DRIVES) = 0;
        check_areas(s, frame);
        if (CALL(uint32_t (*)(uint32_t, uint32_t), 0xc028cdd0u)(task, frame)) {
            s->depth = focus_depth(frame);
            if (CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t), 0xc0282c20u)(PHASE_DATA, frame, 0, 1) & 255) { way = WAY_DRIVE; full_way(frame); }
            else {
                /* Too near for the camera's own drive: go there without a sweep. */
                struct candidate c[TRACK_CANDIDATES];
                struct track first;
                int32_t to;
                const int32_t lens = lens_now();
                const unsigned n = read_phase(s, c);
                const struct track_input in = {microseconds(), 0, lens, s->depth, false, n, c};
                track_free(&first); first.weak = false;
                s->readings = (int32_t)n;
                if (track_step(&first, &in, &to) != TRACK_BLIND && lens_absolute()) {
                    to = reachable(frame, first.position); s->steps = to - lens;
                    WORD(PHASE_TARGET) = (uint32_t)to;
                    CALL(void (*)(uint32_t, uint32_t, uint32_t, uint32_t, int32_t), 0xc02848c0u)(PHASE_DATA, frame, 1, 0, to);
                    BYTE(PHASE_DRIVES) = 1;
                    way = WAY_NEAR;
                } else BYTE(AF_FAILED) = 1;     /* as prepared: a search must prove itself */
            }
            s->driven = way != WAY_SEARCH;
        }
    }
    record_event(s, EV_START, way, 0, frame);
}
/* c024ec30(frame, lens) shifts a contrast peak to best focus. A phase target
 * is not a contrast peak. */
static int32_t focus_finish(uint32_t frame, int32_t lens)
{
    return fpl_state()->driven ? lens : fpl_finish_original(frame, lens);
}

/* ---- eye display: face box with two lines crossing at the eye ---- */
enum { EYE_DRAWER = 0xc343698c, LAYER_A = 0xc0b8b57c, LAYER_B = 0xc0b8aae0 };
/* A copy of the layer's own frame object with another hardware slot. */
static void line_slot(uint32_t *copy, uint32_t layer, unsigned vertical)
{
    const uint32_t from = WORD(layer + 0x40);
    for (unsigned i = 0; i < 7; i++) copy[i] = WORD(from + 4 * i);
    ((uint8_t *)copy)[9] = vertical ? 3 : 4;
    ((uint8_t *)copy)[10] = vertical ? 14 : 17;
}
void fpl_eye_hide(uint32_t layer);
void fpl_eye_hide(uint32_t layer)
{
    struct state *s = fpl_state();
    for (unsigned i = 0; i < 2; i++) {
        if (!layer || s->crossed[i] != layer) continue;
        s->crossed[i] = 0;
        if (!WORD(layer + 0x40)) continue;
        for (unsigned v = 0; v < 2; v++) {
            uint32_t copy[7];
            line_slot(copy, layer, v);
            CALL(void (*)(void *), 0xc02f2978u)(copy);
        }
    }
}
static void eye_draw(uint32_t drawer, uint32_t index, const int32_t *box, const uint32_t *img, uint32_t show)
{
    struct state *s = fpl_state();
    if (drawer != EYE_DRAWER || index) { fpl_draw_original(drawer, index, box, img, show); return; }
    const uint32_t shared = WORD(drawer + 0x18), chosen = WORD(shared + 4);
    const int32_t *face = (const int32_t *)(uintptr_t)(shared + 0xc);
    int32_t x = 0, y = 0;
    bool cross = s->value[SET_EYE] && WORD(shared + 0x470) == 2 && (chosen == 1 || chosen == 2) &&
        box == face + 13 * chosen && *img &&
        !WORD(CALL(uint32_t (*)(uint32_t), 0xc0021b60u)(CALL(uint32_t (*)(void), 0xc0021b20u)()) + 0x44);
    if (cross) {
        x = box[0] + box[2] / 2 - face[0]; y = box[1] + box[3] / 2 - face[1];
        cross = x > 0 && y > 0 && x < face[2] && y < face[3];
    }
    fpl_draw_original(drawer, index, cross ? face : box, img, show);
    uint32_t guard[2];
    CALL(void (*)(void *, uint32_t), 0xc0010298u)(guard, WORD(drawer + 0x10));
    for (unsigned i = 0; i < 2; i++) {
        const uint32_t layer = WORD(drawer + 4 * i);
        const uint32_t kind = layer ? WORD(layer + 0x1c) : 0;
        if (s->crossed[i] && (!cross || s->crossed[i] != layer)) fpl_eye_hide(s->crossed[i]);
        if (!cross || (kind != LAYER_A && kind != LAYER_B) || !WORD(layer + 0x40)) continue;
        const uint32_t wide = WORD(layer + 0x10), q = (wide << 7) / *img, thick = wide >= 0x500 ? 3 : 2;
        const uint32_t left = q * (uint32_t)face[0] >> 7, top = q * (uint32_t)face[1] >> 7;
        const uint32_t w = q * (uint32_t)face[2] >> 7, h = q * (uint32_t)face[3] >> 7;
        if (w < 24 || h < 24) { fpl_eye_hide(s->crossed[i]); continue; }
        /* Ends stay clear of the box, the lines clear of its edges. */
        uint32_t dx = q * (uint32_t)x >> 7, dy = q * (uint32_t)y >> 7;
        dx = dx < 6 ? 6 : dx > w - 9 ? w - 9 : dx; dy = dy < 6 ? 6 : dy > h - 9 ? h - 9 : dy;
        const uint32_t line[2][4] = {{left + 4, top + dy, w - 8, thick}, {left + dx, top + 4, thick, h - 8}};
        s->crossed[i] = layer;
        for (unsigned v = 0; v < 2; v++) {
            uint32_t copy[7];
            line_slot(copy, layer, v);
            CALL(void (*)(void *, const uint32_t *, int), 0xc02f2a00u)(copy, line[v], BYTE(WORD(layer + 0x40) + 0x16));
        }
    }
    CALL(void (*)(void *, uint32_t), 0xc00102d0u)(guard, 2);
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
    apply(s);
    request(&s->worker, WORK_SAVE);
    return 0;
}
static int log_set(void *arg, int v)
{
    if (v != 2) return set(arg, v);
    request(&((const struct slot *)arg)->state->worker, WORK_TRACE);
    return 0;
}
static void add(struct state *s, unsigned i, const char *title, const char *const *choices)
{
    struct row *r = s->rows + s->offered++;
    s->slots[i].state = s; s->slots[i].index = i;
    r->kind = choices ? ROW_LIST : ROW_TOGGLE;
    r->n_choices = choices ? 3 : 0;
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
    s->value[SET_MODE] = AF_BALANCED;
    s->value[SET_AF] = s->value[SET_FACE] = s->value[SET_EYE] = 1;
    s->trace.magic = TRACE_MAGIC;
    s->trace.event_bytes = sizeof(struct event); s->trace.slots = EVENTS;
    s->trace.sample_bytes = sizeof(struct sample); s->trace.sample_slots = SAMPLES;
    svc->borrow(svc, block, block + whole); /* menu texts, the measured rate included */
    flush();

    /* A group is offered only when every one of its words is ours. */
    for (unsigned g = 0; g < GROUPS; g++) s->claimed[g] = 1;
    for (unsigned i = 0; i < PATCHES; i++)
        if (svc->claim(svc, patches[i].address, 4, &patches[i].stock, EXCLUSIVE) != 0)
            s->claimed[patches[i].group] = 0;
    if (s->claimed[GROUP_FACE]) {
        jump(svc, FACE_ENTRY, face_entry, (void *)(uintptr_t)face_area);
        jump(svc, EYE_ENTRY, eye_entry, (void *)(uintptr_t)eye_area);
    }
    /* The patches leave every "again?" to the scene check, so that hook comes first. */
    const bool tuned = s->claimed[GROUP_AF] && jump(svc, SCENE_ENTRY, scene_entry, (void *)(uintptr_t)scene_check) &&
        jump(svc, FINISH_ENTRY, finish_entry, (void *)(uintptr_t)focus_finish) &&
        jump(svc, FRAME_ENTRY, frame_entry, (void *)(uintptr_t)each_frame) &&
        jump(svc, FOCUS_ENTRY, focus_entry, (void *)(uintptr_t)focus_begin);
    if (!tuned) s->claimed[GROUP_AF] = 0;
    s->tuned = tuned;
    apply(s);
    s->names[0] = "Balanced"; s->names[1] = "Stable"; s->names[2] = "Tracking";
    if (tuned) {
        add(s, SET_MODE, "AF-C Mode", s->names);
        add(s, SET_AF, "AF-C Tuning", 0);
    }
    if (s->claimed[GROUP_FACE]) add(s, SET_FACE, "AF Face/Eye Hold", 0);
    /* Hiding first, so lines can never outlive their layer. */
    if (jump(svc, ERASE_ENTRY, erase_entry, (void *)(uintptr_t)fpl_erase_hook) &&
        jump(svc, LAYER_ENTRY, layer_entry, (void *)(uintptr_t)fpl_layer_hook) &&
        jump(svc, DRAW_ENTRY, draw_entry, (void *)(uintptr_t)eye_draw)) add(s, SET_EYE, "Eye Crosshair", 0);
    if (tuned) {
        s->logging[0] = "Off"; s->logging[1] = "On"; s->logging[2] = "Save Now";
        add(s, SET_LOG, "AF-C Log", s->logging);
        s->rows[s->offered - 1].set = log_set;
    }
    menu_start(&s->menu, svc, "AF-C", s->rows, s->offered);
    request(&s->worker, WORK_LOAD);
    return 0;
}
