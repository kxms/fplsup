/* build: -Oz -mstackrealign */
/* Rangefinder patch for manual focus on fp L 3.02. */
/* black, white, green, gray of the frames; second picture: gray that lets half through, or
 * nearly none and with a trace of color, which tells it from the icons */
#define OVERLAY_OWN(c) ((c) == 0xf001 || (c) == 0xfffe || (c) == 0xf2f4 || (c) == 0xf889 || \
    ((c) >> 12 == 9 && ((c) >> 4 & 0xff) == ((c) & 0xff) && ((c) & 15) != 0 && ((c) & 15) != 9 && ((c) & 15) != 15) || \
    ((c) >> 12 == 14 && ((c) >> 8 & 15) == ((c) >> 4 & 15) && (((c) >> 4 ^ (c)) & 15) == 1))
#define FPL_MENU_ROWS 9
#include "menu.h"
#include "overlay.h"
#include "follow.h"
#include "mf_faces.h"

#define FPL_CFG_PATH "\\fpSup\\RANGE.CFG"
#define FPL_LOG_PATH "\\fpSup\\RANGE.LOG"

enum setting { SET_PATCH, SET_SIZE, SET_PLACE, SET_SHIFT, SET_ZONE, SET_GREEN, SET_STYLE, SET_UNUSED /* once another feature, now a module */, SET_LOG, SETTINGS };
enum { STYLE_DOUBLE, STYLE_SPLIT, STYLE_PRISM, STYLES };
enum { PLACE_CENTER, PLACE_POINT, PLACE_FACE };
enum { ROW_PEAKING = SETTINGS, ROWS };
enum { CFG_MAGIC = 0x33474652, CFG_OLD = 0x32474652 /* with something else in place of the style */, CFG_WORDS = SETTINGS + 3 /* and the peaking color */, LOG_MAGIC = 0x334c4652, ENTRIES = 16 };
enum { WORK_LOAD = 1, WORK_SAVE = 2, WORK_WATCH = 4, WORK_LOG = 8 };
enum { STEP_MS = 33, IDLE_MS = 150, REDRAW_US = 250000, NOTE_US = 250000, FULL = 16, STEPS = 4 };
enum { PEAKING_OFF = 0xffff, PEAKING_COLORS = 8 };
enum { ACROSS = 4, DOWN = 8 };          /* places in the patch with a difference of their own */

/* What is on the screen now; the painter reads it on the camera's screen task. */
struct patch {
    uint32_t shown, state;
    struct focus_rect at;               /* in 1/65536 of what is on the screen */
    int32_t move[DOWN][ACROSS];         /* of the second picture there, in 1/65536 of the screen's width */
    uint32_t cover;                     /* of the second picture: comes and goes in steps, FULL is all of it */
};
enum { PATCH_BLIND, PATCH_APART, PATCH_SHARP };     /* no reading, two pictures, one picture */
struct entry { uint32_t ms; int16_t shift, smooth; uint8_t used, seen, state, blur; };
/* What the enlarged view was like when it was last looked at. */
struct about { uint32_t read, mapped, live[2], frame[2], part[6], readout[7], drawn, ghosts, mode; };
struct log { uint32_t magic, bytes, slots, count; struct entry entry[ENTRIES]; struct about about; };
struct state {
    struct worker worker;
    struct overlay overlay;
    struct patch patch;
    struct phase phase;
    uint32_t fresh, drawn, noted, woken, mode, zoomed;
    struct place center, cell[DOWN][ACROSS];
    struct confirm sharp;
    struct focus_rect face;             /* where the camera found one last */
    uint32_t asked, face_seen, middle_x, middle_y, place;
    struct menu menu;
    struct row rows[ROWS];
    const char *styles[STYLES], *sizes[3], *places[3], *shifts[3], *zones[3], *logging[3];
    struct slot { struct state *state; uint32_t index; } slots[ROWS];
    volatile uint32_t value[SETTINGS], color;
    uint32_t touched, cfg[CFG_WORDS];
    struct log log;
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);

/* ---- drawing ---- */
/* The live picture once more, as gray that lets half of the one below through.
 * Every place is moved by its own difference, in between it changes evenly. The
 * closer the pictures come the more pixels are left out, so that they melt into
 * one instead of jumping together.
 * Split: only every other of four bands, and the live picture does not show through
 * there. Lines that cross the bands are broken until the picture is sharp.
 * Prism: small pyramids, each of their four sides moved its own way by half the
 * difference. The picture is shattered until it is sharp. */
static bool ghost(struct canvas *c, const struct picture *p, const struct patch *now, const int32_t *b, uint32_t style)
{
    enum { APART = 4, BANDS = 4 };      /* pixels, for all of the second picture */
    const bool split = style == STYLE_SPLIT, prism = style == STYLE_PRISM;
    const int32_t apart = style ? 1 : APART, side = c->across >= 1600 ? 32 : 16;
    static const uint8_t even[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int32_t w = b[2] - b[0], h = b[3] - b[1];
    struct live l;
    if (!live_open(&l)) return false;
    /* The part of the live picture on the screen, should it be larger or smaller than announced. */
    const uint32_t lw = l.about[0], lh = l.about[1], fw = p->in.frame_w, fh = p->in.frame_h;
    const bool fits = lw >= 64 && lh >= 64 && lw <= 4096 && lh <= 4096 && fw <= 4096 && fh <= 4096;
    if (fits) {
        const uint32_t px = p->in.x * lw / fw, py = p->in.y * lh / fh, pw = p->in.w * lw / fw, ph = p->in.h * lh / fh;
        const uint32_t each = (pw << 16) / (uint32_t)c->across, line = (ph << 16) / (uint32_t)c->down;
        for (int32_t y = b[1]; y < b[3]; y++) {
            if (split && !((y - b[1]) * BANDS / h & 1)) continue;
            const uint8_t *row = l.from + ((py + ((uint32_t)(y - c->top) * line >> 16)) * lw + px) * 2;
            int32_t v = ((y - b[1]) * 2 + 1) * DOWN * 128 / h - 128;
            v = v < 0 ? 0 : v > (DOWN - 1) * 256 ? (DOWN - 1) * 256 : v;
            const int32_t *m = now->move[v >> 8], *n = now->move[v >> 8 < DOWN - 1 ? (v >> 8) + 1 : v >> 8];
            int32_t move[ACROSS + 1];
            for (unsigned i = 0; i < ACROSS; i++) move[i] = (m[i] + (n[i] - m[i]) * (v & 255) / 256) * c->across / 256;   /* 1/256 pixel */
            move[ACROSS] = move[ACROSS - 1];
            uint16_t *to = c->to + y * c->width;
            for (int32_t x = b[0]; x < b[2]; x++) {
                int32_t u = ((x - b[0]) * 2 + 1) * ACROSS * 128 / w - 128;
                u = u < 0 ? 0 : u;
                const int32_t a = move[u >> 8], fine = a + (move[(u >> 8) + 1] - a) * (u & 255) / 256;
                int32_t d = (fine + (fine < 0 ? -128 : 128)) / 256;
                const uint8_t *line_of = row;
                if (prism) {
                    const int32_t i = (x - b[0]) & (side - 1), k = (y - b[1]) & (side - 1);
                    const bool right = i > k, low = i + k >= side;
                    d /= 2;
                    if (right != low) {     /* above and below the middle of a pyramid */
                        int32_t up = y - c->top - (low ? d : -d);
                        up = up < 0 ? 0 : up >= c->down ? c->down - 1 : up;
                        line_of = l.from + ((py + ((uint32_t)up * line >> 16)) * lw + px) * 2;
                        d = 0;
                    } else if (!right) d = -d;
                }
                const int32_t from = x - c->left - d;
                const uint32_t near = (uint32_t)size_of(fine) / (uint32_t)(apart * 256 / FULL), cover = near < now->cover ? near : now->cover;
                if (even[y & 3][x & 3] >= cover || from < 0 || from >= c->across || to[x]) continue;
                uint32_t g = (line_of[2 * ((uint32_t)from * each >> 16)] + even[y & 3][x & 3]) >> 4;
                g = g < 1 ? 1 : g > 14 ? 14 : g == 9 ? 8 : g;       /* grays the camera's icons do not have */
                to[x] = (uint16_t)(style ? 0xe000 | g << 8 | g << 4 | (g ^ 1) : 0x9000 | g << 8 | g << 4 | g);
            }
        }
    }
    live_close(&l);
    return fits;
}
static void draw(void *context, struct canvas *c, const struct picture *p)
{
    struct state *s = context;
    const struct patch *now = &s->patch;
    const int32_t thin = c->across >= 1600 ? 2 : 1;
    int32_t b[4];
    if (now->shown) {
        overlay_place(c, &now->at, b);
        const int32_t in[4] = {b[0] + thin, b[1] + thin, b[2] - thin, b[3] - thin}, inner[4] = {in[0] + thin, in[1] + thin, in[2] - thin, in[3] - thin};
        if (b[2] - b[0] >= 24 && b[3] - b[1] >= 16) {
            overlay_frame(c, b, thin, c->across, 0xf001);
            overlay_frame(c, in, thin, c->across, now->state == PATCH_SHARP && s->value[SET_GREEN] ? 0xf2f4 : now->state == PATCH_BLIND ? 0xf889 : 0xfffe);
            s->log.about.drawn++; s->log.about.frame[0] = p->in.frame_w; s->log.about.frame[1] = p->in.frame_h;
            if (now->cover) s->log.about.ghosts += ghost(c, p, now, inner, s->value[SET_STYLE]);
        }
    }
}

/* ---- measuring, from the worker task ---- */
/* Returns how long to wait. */
static uint32_t watch(struct state *s)
{
    static const uint16_t part[3] = {6554, 9362, 13107};    /* a tenth, a seventh, a fifth of the width */
    static struct focus_rect whole = {0, 0, 65536, 65536};
    const uint32_t now = microseconds(), mode = focus_mode();
    const bool wanted = s->value[SET_PATCH] && mode == FOCUS_MF && live_view();
    const uint32_t zone = 8u << s->value[SET_ZONE];
    if (mode != s->mode) { s->mode = mode; s->woken = 0; }
    if (!wanted) {
        place_forget(&s->center); s->face_seen = 0; confirm_forget(&s->sharp);
        if (s->patch.shown) { s->patch.shown = 0; overlay_redraw(); }
        else overlay_attach(&s->overlay, false);            /* a turn later, when the screen task has cleared it */
        return IDLE_MS;
    }
    if (s->value[SET_PLACE] == PLACE_FACE) { face_ask(&s->woken); faces_keep(&s->asked); }
    struct phase_map map;
    struct focus_rect seen = whole, r;
    struct focus_reading reading = {0};
    const bool zoomed = magnified();
    if (zoomed && !magnified_part(&seen)) seen = whole;
    const uint32_t read = phase_read(&s->phase);
    const bool fresh = read == PHASE_NEW;
    if (fresh) s->fresh = now;
    const bool mapped = phase_where(&map), alive = read != PHASE_NONE && mapped && now - s->fresh < STALE_US;
    uint32_t blur = 0;

    const enum face found = face_box(&r);
    if (found != FACE_NONE) { if (found == FACE_FACE) middle(&r, 3); s->face = r; s->face_seen = now | 1; }
    else if (s->face_seen && now - s->face_seen > GONE_US) s->face_seen = 0;

    struct patch next;
    words(&next, 0, sizeof next);
    /* The patch is as large on the screen in the enlarged view, and shows a smaller part. */
    const uint32_t size = part[s->value[SET_SIZE]];
    uint32_t x = 32768, y = 32768;
    const bool face = s->value[SET_PLACE] == PLACE_FACE && s->face_seen;
    if (face) { x = s->face.x + s->face.w / 2; y = s->face.y + s->face.h / 2; }
    else if (s->value[SET_PLACE] != PLACE_CENTER && focus_point(&r)) { x = r.x + r.w / 2; y = r.y + r.h / 2; }
    /* The enlarged view is centered on the subject, and no faces are looked for there. */
    if (zoomed && (s->value[SET_PLACE] == PLACE_FACE || x < seen.x || x > seen.x + seen.w || y < seen.y || y > seen.y + seen.h)) { x = seen.x + seen.w / 2; y = seen.y + seen.h / 2; }
    /* A detected eye trembles a little; the patch does not. */
    if (face && s->place == PLACE_FACE && size_of((int32_t)(x - s->middle_x)) < (int32_t)size / 6 && size_of((int32_t)(y - s->middle_y)) < (int32_t)size / 6) { x = s->middle_x; y = s->middle_y; }
    s->middle_x = x; s->middle_y = y; s->place = face ? PLACE_FACE : PLACE_POINT;
    next.shown = 1;
    next.at.w = next.at.h = size;
    next.at.x = clamp(on_screen(x, seen.x, seen.w), size); next.at.y = clamp(on_screen(y, seen.y, seen.h), size);
    const struct focus_rect patch = {in_picture(next.at.x, seen.x, seen.w), in_picture(next.at.y, seen.y, seen.h), in_picture(size, 0, seen.w), in_picture(size, 0, seen.h)};
    const bool other = !s->patch.shown || zoomed != s->zoomed || size_of((int32_t)(next.at.x - s->patch.at.x)) > (int32_t)size / 4 || size_of((int32_t)(next.at.y - s->patch.at.y)) > (int32_t)size / 4;
    if (other) {
        place_forget(&s->center); confirm_forget(&s->sharp);        /* another subject */
        for (unsigned i = 0; i < DOWN; i++) for (unsigned k = 0; k < ACROSS; k++) place_forget(&s->cell[i][k]);
    }
    s->zoomed = zoomed;
    struct focus_rect core = patch;
    middle(&core, 3);
    if (face) core = s->face;
    if (fresh || !alive) {
        const bool good = alive && look(&s->phase, &map, &core, zoomed, &reading);
        follow(&s->center, good, reading.shift, now);
        const bool veil = blurred(&s->center, &core, zoomed, &blur);
        confirm_step(&s->sharp, good && !veil, size_of(s->center.smooth), (int32_t)zone);
        /* Enlarged, all of the patch lies in the same field or two. */
        for (unsigned i = 0; i < DOWN && !zoomed; i++) for (unsigned k = 0; k < ACROSS; k++) {
            const struct focus_rect one = {patch.x + patch.w * k / ACROSS, patch.y + patch.h * i / DOWN, patch.w / ACROSS, patch.h / DOWN};
            struct focus_reading there = {0, 0, 0};
            const bool sure = alive && phase_in(&s->phase, &map, &one, &there, 0);
            follow(&s->cell[i][k], sure, there.shift, now);
        }
    }
    next.state = !s->center.held ? PATCH_BLIND : s->sharp.sharp ? PATCH_SHARP : PATCH_APART;
    /* Without a reading the second picture fades where it is. */
    const uint32_t before = other ? 0 : s->patch.cover, want = next.state == PATCH_BLIND ? 0 : FULL;
    next.cover = before < want ? before + FULL / STEPS : before > want ? before - FULL / STEPS : want;
    /* Enlarged, the same difference is larger too. */
    const int32_t gain = (int32_t)(4u << s->value[SET_SHIFT]) * (zoomed ? 2 : 1), most = (int32_t)size * 3 / 4;
    for (unsigned i = 0; i < DOWN; i++) for (unsigned k = 0; k < ACROSS; k++) {
        const int32_t old = s->patch.move[i][k];
        if (next.state == PATCH_BLIND) { next.move[i][k] = old; continue; }
        const struct place *from = &s->center;
        for (unsigned d = 0; d < DOWN * ACROSS && from == &s->center && !zoomed; d++) {     /* the next one above or below, then beside */
            const unsigned col = (k + d / DOWN) % ACROSS, n = (d % DOWN + 1) / 2, row = d & 1 ? i + n : i - n;
            if (row < DOWN && s->cell[row][col].held >= 2) from = &s->cell[row][col];
        }
        /* What differs little from the middle belongs to the same subject and moves with it. */
        enum { SAME = PHASE_ONE * 3 / 2 };
        const int32_t more = from->smooth - s->center.smooth, own = size_of(more) - SAME;
        int32_t v = s->center.smooth + (own <= 0 ? 0 : own >= SAME ? more : more * own / SAME);
        v = v > (int32_t)zone ? v - (int32_t)zone : v < -(int32_t)zone ? v + (int32_t)zone : 0;
        v = v * gain * (65536 / 1024) / PHASE_ONE;
        v = v > most ? most : v < -most ? -most : v;
        /* It glides there. When it only just appears it starts there. */
        const int32_t way = v - old;
        next.move[i][k] = !before || size_of(way) < 16 ? v : old + way / (size_of(way) > 16 * 64 ? 2 : 4);
    }
    overlay_attach(&s->overlay, true);
    if (!s->overlay.attached) return IDLE_MS;
    if (s->value[SET_LOG] && (fresh || now - s->noted > NOTE_US)) {
        struct entry *e = s->log.entry + s->log.count++ % ENTRIES;
        const int32_t v = reading.shift, w = s->center.smooth;
        s->noted = now;
        *e = (struct entry){now / 1000, (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v), (int16_t)w, (uint8_t)reading.used, (uint8_t)reading.seen,
            (uint8_t)(next.state | (next.cover ? 4 : 0) | (zoomed ? 8 : 0) | (uint32_t)found << 4 | (fresh ? 64 : 0) | (mapped ? 128 : 0)), (uint8_t)(blur > 255 ? 255 : blur)};
        if (zoomed) {
            struct about *a = &s->log.about;
            const uint32_t *l = CALL(const uint32_t *(*)(uint32_t), 0xc0424040u)(CALL(uint32_t (*)(void), 0xc0423e60u)());
            a->read = read; a->mapped = mapped; a->mode = CALL(uint32_t (*)(void), 0xc032c7c0u)();
            a->live[0] = l ? l[0] : 0; a->live[1] = l ? l[1] : 0;
            for (unsigned i = 0; i < 6; i++) a->part[i] = WORD(model() + 0x59c + 4 * i);
            for (unsigned i = 0; i < 7; i++) a->readout[i] = WORD(READOUT + 4 * i + 4);
        }
    }
    /* The second picture lives: it is drawn anew as long as there is one. */
    bool same = true;
    const uint32_t *a = (const uint32_t *)&next, *b = (const uint32_t *)&s->patch;
    for (unsigned i = 0; i < sizeof next / 4 && same; i++) same = a[i] == b[i];
    for (unsigned i = 0; i < DOWN && same && next.cover; i++) for (unsigned k = 0; k < ACROSS; k++) if (next.move[i][k]) same = false;
    if (same && now - s->drawn < REDRAW_US) return STEP_MS;
    words(&s->patch, &next, sizeof next); s->drawn = now;
    overlay_redraw();
    return STEP_MS;
}

/* ---- card files, only from the worker task ---- */
static const uint8_t limit[SETTINGS] = {2, 3, 3, 3, 3, 2, STYLES, 2, 2};
static void load(struct state *s)
{
    if (!card_file(&s->worker, FPL_CFG_PATH, s->cfg, sizeof s->cfg, false)) return;
    if ((s->cfg[0] != CFG_MAGIC && s->cfg[0] != CFG_OLD) || s->cfg[CFG_WORDS - 1] != checksum(s->cfg, CFG_WORDS - 1)) return;
    for (unsigned i = 0; i < SETTINGS; i++) if (s->cfg[1 + i] >= limit[i]) return;
    if (s->cfg[1 + SETTINGS] >= PEAKING_COLORS || __atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) return;
    if (s->cfg[0] == CFG_OLD) s->cfg[1 + SET_STYLE] = STYLE_DOUBLE;
    for (unsigned i = 0; i < SETTINGS; i++) s->value[i] = s->cfg[1 + i];
    s->color = s->cfg[1 + SETTINGS];
}
static void save(struct state *s)
{
    s->cfg[0] = CFG_MAGIC;
    for (unsigned i = 0; i < SETTINGS; i++) s->cfg[1 + i] = s->value[i];
    s->cfg[1 + SETTINGS] = s->color;
    s->cfg[CFG_WORDS - 1] = checksum(s->cfg, CFG_WORDS - 1);
    card_file(&s->worker, FPL_CFG_PATH, s->cfg, sizeof s->cfg, true);
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    if (jobs & WORK_LOAD) load(s);
    if (jobs & WORK_SAVE) save(s);
    if (jobs & WORK_LOG) card_file(&s->worker, FPL_LOG_PATH, &s->log, sizeof s->log, true);
    const uint32_t wait = watch(s);
    if (!s->value[SET_PATCH] && !s->overlay.attached) return;    /* nothing left to do: the task ends */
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
    request(&s->worker, WORK_SAVE);
    return 0;
}
static int log_set(void *arg, int v)
{
    if (v != 2) return set(arg, v);
    request(&((const struct slot *)arg)->state->worker, WORK_LOG);
    return 0;
}
/* The camera's own setting: its menu and this row always agree. The camera
 * has one value for off and color, so the color is kept here meanwhile. */
static uint32_t peaking(void) { return CALL(uint32_t (*)(uint32_t), 0xc0058300u)(CALL(uint32_t (*)(void), 0xc0055120u)()); }
static int peaking_get(void *arg)
{
    struct state *s = ((const struct slot *)arg)->state;
    const uint32_t v = peaking();
    if (v < PEAKING_COLORS) s->color = v;
    return v != PEAKING_OFF;
}
static int peaking_set(void *arg, int v)
{
    struct state *s = ((const struct slot *)arg)->state;
    if (v < 0 || v > 1) return -1;
    if (v == peaking_get(arg)) return 0;
    CALL(void (*)(uint32_t, uint32_t, uint32_t), 0xc00582c8u)(CALL(uint32_t (*)(void), 0xc0055120u)(), v ? s->color : PEAKING_OFF, 1);
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    request(&s->worker, WORK_SAVE);
    return 0;
}
static void add(struct state *s, unsigned i, const char *title, const char *const *choices)
{
    struct row *r = s->rows + s->menu.count++;
    s->slots[i].state = s; s->slots[i].index = i;
    r->kind = choices ? ROW_LIST : ROW_TOGGLE;
    r->n_choices = choices ? limit[i] > 2 ? 3 : 2 : 0;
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
    s->value[SET_SIZE] = 1; s->value[SET_PLACE] = PLACE_FACE; s->value[SET_SHIFT] = 1; s->value[SET_ZONE] = 1;
    s->value[SET_GREEN] = 1;
    s->log.magic = LOG_MAGIC; s->log.bytes = sizeof(struct entry); s->log.slots = ENTRIES;
    overlay_begin(&s->overlay, draw, s);
    svc->borrow(svc, block, block + whole);
    flush();
    face_unlock(svc);
    faces_start(svc);
    s->styles[STYLE_DOUBLE] = "Double Image"; s->styles[STYLE_SPLIT] = "Split Image"; s->styles[STYLE_PRISM] = "Microprism";
    s->sizes[0] = "Small"; s->sizes[1] = "Medium"; s->sizes[2] = "Large";
    s->places[0] = "Center"; s->places[1] = "Focus Point"; s->places[2] = "Face/Eye";
    s->zones[0] = "Exact"; s->zones[1] = "Normal"; s->zones[2] = "Wide";
    s->shifts[0] = "Small"; s->shifts[1] = "Normal"; s->shifts[2] = "Large";
    s->logging[0] = "Off"; s->logging[1] = "On"; s->logging[2] = "Save Now";
    add(s, SET_PATCH, "Focus Patch", 0);
    add(s, SET_STYLE, "Patch Style", s->styles);
    add(s, SET_SIZE, "Patch Size", s->sizes);
    add(s, SET_PLACE, "Patch Position", s->places);
    add(s, SET_SHIFT, "Image Offset", s->shifts);
    add(s, SET_ZONE, "Confirm Zone", s->zones);
    add(s, SET_GREEN, "Green When Sharp", 0);
    add(s, ROW_PEAKING, "Focus Peaking", 0);
    s->rows[s->menu.count - 1].get = peaking_get; s->rows[s->menu.count - 1].set = peaking_set;
    add(s, SET_LOG, "Patch Log", s->logging); s->rows[s->menu.count - 1].n_choices = 3;
    s->rows[s->menu.count - 1].set = log_set;
    menu_start(&s->menu, svc, "Rangefinder", s->rows, s->menu.count);
    request(&s->worker, WORK_LOAD);
    return 0;
}
