/* build: -Oz -mstackrealign */
/* Faces and eyes on fp L 3.02. The frame around an eye becomes a box around the face
 * and two lines that cross at the eye; other faces and eyes get gray ones, and LEFT
 * and RIGHT choose among them.
 *
 * In manual focus the camera goes on looking for faces, and the frame turns green when
 * the eye is sharp. The camera's own enlarging goes to the eye; the enlarged view then
 * follows it, and a green border says that it is sharp. */
#define OVERLAY_OWN(c) ((c) == 0xf002 || (c) == 0xf2f5 || (c) == 0xfffd || (c) == 0xf9a8)     /* black, green, white, gray */
#include "menu.h"
#include "overlay.h"
#include "follow.h"
#include "mf_faces.h"
#include "chase.h"
#include "crosshair.h"
#include "others.h"

#define FPL_CFG_PATH "\\fpSup\\EYE.CFG"

enum setting { SET_CROSS, SET_OTHERS, SET_CONFIRM, SET_ZONE, SET_FOLLOW, SETTINGS };
enum { ROW_ENLARGE = SETTINGS, ROWS };
enum { CFG_MAGIC = 0x31455945, CFG_WORDS = SETTINGS + 2 };
enum { WORK_LOAD = 1, WORK_SAVE = 2, WORK_WATCH = 4 };
enum { STEP_MS = 40, IDLE_MS = 200, REDRAW_US = 250000, CLEAR_US = 60000, SETTLE_US = 120000 /* no picture shows a new place of the view sooner */, LATE_US = 1000000 /* nor later */, LEAF_SURE = 25 /* times found: a second */, BEGIN_US = 300000,
       KEEP_US = 600000 /* a short break is none */, BEFORE_COUNTS_US = 1000000 /* that it was sharp in the whole picture */, LEFT_US = 500000, LOST_US = 2000000 /* the eye is gone: at the edge of the picture, elsewhere */ };

/* What is on the screen now; the painter reads it on the camera's screen task. */
enum { SHOW_NONE, SHOW_FOUND, SHOW_SHARP, SHOW_BORDER };
enum { GRAY = 0xf9a8, MORE_LEFT = 1, MORE_RIGHT = 2 };
struct corners { uint32_t shown; struct focus_rect at, others[TARGETS - 1]; uint32_t count, eyes /* a bit each */, more /* sides with arrows */; struct focus_rect face; };
/* The eye in the enlarged view, in 1/65536 of the whole picture. */
struct hunt { uint32_t since, wait, taken /* and how often it was found again */, x, y, wide, old_x, old_y /* in the view before it was moved */; int32_t aside_x, aside_y; struct leaf leaf; struct crest crest; };
extern uint32_t *fpl_lens_word(void);
struct state {
    struct worker worker;
    struct overlay overlay;
    struct corners corners;
    struct phase phase;
    uint32_t fresh, drawn, woken, mode, asked, zoomed, enlarged /* with a face in the picture */, green /* the camera's frame is, by us */;
    struct place eye;
    struct hunt hunt;
    struct confirm sharp;
    struct cross cross;
    struct choice choice;
    struct targets targets;             /* as they were when the view was enlarged */
    struct faces_care care;
    uint32_t live, found /* the enlarged eye, the last time */, sure /* it was followed for a while */, green_before, begun /* enlarging */;
    volatile uint32_t hop /* to this target, plus 1 */, leave /* the enlarged view */;
    struct focus_rect face;             /* where the camera found one last */
    uint32_t face_seen;
    struct menu menu;
    struct row rows[ROWS];
    const char *zones[3];
    struct slot { struct state *state; uint32_t index; } slots[ROWS];
    volatile uint32_t value[SETTINGS];
    uint32_t touched, cfg[CFG_WORDS];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

static SMALL void draw_others(const struct corners *o, struct canvas *c, int32_t thin)
{
    int32_t b[4];
    for (uint32_t i = 0; i < o->count; i++) {
        overlay_place(c, o->others + i, b);
        const int32_t x = (b[0] + b[2]) / 2, y = (b[1] + b[3]) / 2, half = thin / 2;
        /* An eye: a cross a little larger than it. A face: box and lines, like the camera's own. */
        if (o->eyes >> i & 1) { const int32_t arm = (b[2] - b[0]) / 2 + 6 * thin; b[0] = x - arm; b[2] = x + arm; b[1] = y - arm; b[3] = y + arm; overlay_cover(c, b[0], b[1], b[2], b[3]); }
        else overlay_frame(c, b, thin, c->across, GRAY);
        overlay_fill(c, b[0], y - half, b[2], y - half + thin, GRAY);
        overlay_fill(c, x - half, b[1], x - half + thin, b[3], GRAY);
    }
    if (!o->more) return;
    overlay_place(c, &o->face, b);
    const int32_t y = (b[1] + b[3]) / 2, size = 7 * thin;
    for (uint32_t right = 0; right < 2; right++) {
        if (!(o->more & (right ? MORE_RIGHT : MORE_LEFT))) continue;
        const int32_t tip = right ? b[2] + 4 * thin + size : b[0] - 4 * thin - size;
        overlay_cover(c, right ? tip - size : tip, y - size, right ? tip : tip + size, y + size);
        for (int32_t i = 0; i < size; i++) overlay_fill(c, right ? tip - i - 1 : tip + i, y - i, right ? tip - i : tip + i + 1, y + i + 1, 0xfffd);
    }
}
static void draw(void *context, struct canvas *c, const struct picture *p)
{
    const struct state *s = context;
    const int32_t thin = c->across >= 1600 ? 2 : 1;
    int32_t b[4];
    (void)p;
    if (s->corners.count) draw_others(&s->corners, c, thin + 1);
    if (!s->corners.shown) return;
    overlay_place(c, &s->corners.at, b);
    if (s->corners.shown == SHOW_BORDER) { overlay_frame(c, b, 6 * thin, c->across, 0xf2f5); if (!s->corners.count) c->ring = 6 * thin; return; }
    if (s->corners.shown == SHOW_FOUND) { overlay_frame(c, b, thin, (b[2] - b[0]) / 4 + 2, 0xfffd); return; }
    const int32_t arm = (b[2] - b[0]) / 4 + 2, out[4] = {b[0] - thin, b[1] - thin, b[2] + thin, b[3] + thin};
    overlay_frame(c, b, 2 * thin, arm, 0xf2f5);
    overlay_frame(c, out, thin, arm + thin, 0xf002);
}

/* The camera's own frame, and with it the lines of Eye Crosshair, has the color of
 * the last autofocus: c02ef940 keeps it beside its copy of what was found, and
 * c02f35d8 draws both. In manual focus nobody else writes there. */
enum { FRAME = FRAME_DRAWER, FRAME_COPY = 0xc3434b90, FRAME_STATE = FRAME_COPY + 0x470, FRAME_FOCUS = 1 };
static SMALL void frame_color(struct state *s, bool green)
{
    if (!green && !s->green) return;
    s->green = green;
    if (WORD(FRAME_STATE) == green) return;
    WORD(FRAME_STATE) = green ? FRAME_FOCUS : 0;
    if (WORD(FACE_FRAMES)) CALL(void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t), 0xc02f35d8u)(FRAME, WORD(FRAME_STATE), FRAME_COPY, WORD(WORD(FRAME + 0x18) + 0x470), 1);
}

/* ---- the enlarged view ---- */
/* LENS writes down which part is shown, LENS_SHOW asks the live view task to show it:
 * a message, so any task may. The camera does both when its own focus point moves (c04a27e8). */
enum { LENS = 0xc04a2d80, LENS_SHOW = 0xc04a3128, LENS_ON = 0x5c, LENS_X = 0x50 /* and y: the middle, of 1024 x 682 */ };
extern void fpl_lens_hook(void);
/* Finds the eye again in the enlarged picture and says whether it is sharp. False
 * while there is nothing to say. */
static SMALL bool chase(struct state *s, const struct focus_rect *seen, uint32_t now, bool *sharp)
{
    static const uint8_t part[3] = {15, 14, 12};
    struct hunt *const h = &s->hunt;
    *sharp = h->crest.sharp;
    if (now - h->since < h->wait) return true;
    uint8_t cells[CELLS_X * CELLS_Y];
    struct live l;
    if (!live_open(&l)) return false;
    const struct light light = {l.from, l.about[0], l.about[2], l.about[3], l.about[4], l.about[5]};
    cells_read(&light, cells);
    if (h->wide && h->wide != seen->w) { words(&h->crest, 0, sizeof h->crest); h->taken = 0; }
    h->wide = seen->w;
    uint32_t x, y, far;
    if (!h->taken) {
        x = on_screen(h->x, seen->x, seen->w) * CELLS_X; y = on_screen(h->y, seen->y, seen->h) * CELLS_Y;
        uint32_t u = x >> 16, v = y >> 16;
        u = u < LEAF_X / 2 ? 0 : u > CELLS_X - LEAF_X / 2 ? CELLS_X - LEAF_X : u - LEAF_X / 2;
        v = v < LEAF_Y / 2 ? 0 : v > CELLS_Y - LEAF_Y / 2 ? CELLS_Y - LEAF_Y : v - LEAF_Y / 2;
        leaf_take(&h->leaf, cells, u, v);
        h->aside_x = (int32_t)(x - (u << 16)); h->aside_y = (int32_t)(y - (v << 16));
        h->taken = 1; far = 0;
    } else {
        far = leaf_find(&h->leaf, cells, &x, &y);
        /* Nearer to where it was than to where it should be now: still the old picture. */
        if (far <= LEAF_LOST && h->old_x && now - h->since < LATE_US) {
            const int32_t at_x = (int32_t)(((x << 16) + (uint32_t)h->aside_x) / CELLS_X), at_y = (int32_t)(((y << 16) + (uint32_t)h->aside_y) / CELLS_Y);
            if (size_of(at_x - (int32_t)h->old_x) + size_of(at_y - (int32_t)h->old_y) <
                size_of(at_x - (int32_t)on_screen(h->x, seen->x, seen->w)) + size_of(at_y - (int32_t)on_screen(h->y, seen->y, seen->h))) { live_close(&l); return true; }
        }
        h->old_x = 0;
        if (far > LEAF_LOST) {
            /* Right after the start: that was still another picture. */
            if (h->taken < LEAF_SURE) h->taken = 0;
            live_close(&l); *sharp = false; return false;
        }
        if (h->taken < LEAF_SURE) h->taken++;
        const uint32_t u = x, v = y;
        x = (x << 16) + (uint32_t)h->aside_x; y = (y << 16) + (uint32_t)h->aside_y;
        if (far > LEAF_OLD) leaf_take(&h->leaf, cells, u, v);     /* the head has turned a little */
    }
    x /= CELLS_X; y /= CELLS_Y;
    const uint32_t detail = edges(&light, x * light.w >> 16, y * light.h >> 16);
    /* It was sharp in the whole picture: then this is what sharp looks like here. If
     * there is more to come, that counts from then on. */
    if (s->green_before && detail) {
        s->green_before = 0;
        if (!h->crest.best) { h->crest.low = h->crest.best = detail; h->crest.passed = detail + detail / 5 /* a first value is a rough one */; h->crest.stage = CREST_KNOWN; h->crest.sharp = 1; }
    }
    *sharp = crest_step(&h->crest, detail, part[s->value[SET_ZONE]]);
    live_close(&l);
    h->x = in_picture(x, seen->x, seen->w); h->y = in_picture(y, seen->y, seen->h);
    return true;
}
static SMALL void lens_move(struct state *s, const struct focus_rect *seen, uint32_t lens, uint32_t now)
{
    struct hunt *const h = &s->hunt;
    h->old_x = on_screen(h->x, seen->x, seen->w) | 1; h->old_y = on_screen(h->y, seen->y, seen->h);
    WORD(lens + LENS_X) = h->x * 1024 >> 16; WORD(lens + LENS_X + 4) = h->y * 682 >> 16;
    CALL(uint32_t (*)(uint32_t), LENS)(lens);
    CALL(void (*)(uint32_t), LENS_SHOW)(lens);
    h->since = now; h->wait = SETTLE_US;
}
/* Moves the view when the eye has left its middle, as far as the picture goes. A
 * function of its own: the camera's part of it wants most of the task's stack. */
static SMALL void lens_follow(struct state *s, const struct focus_rect *seen, uint32_t now)
{
    struct hunt *const h = &s->hunt;
    const uint32_t lens = *fpl_lens_word();
    if (now - h->since < h->wait || h->taken < 4) return;
    const uint32_t to_x = clamp(h->x, seen->w), to_y = clamp(h->y, seen->h);
    if (s->value[SET_FOLLOW] && lens && WORD(lens + LENS_ON) && (size_of((int32_t)(to_x - seen->x)) > (int32_t)(seen->w / 16) || size_of((int32_t)(to_y - seen->y)) > (int32_t)(seen->h / 16))) {
        lens_move(s, seen, lens, now);
    }
}
/* To another eye or face, as far away as it was before enlarging. */
static SMALL void lens_hop(struct state *s, const struct focus_rect *seen, uint32_t now)
{
    struct hunt *const h = &s->hunt;
    const uint32_t to = s->hop - 1, lens = *fpl_lens_word();
    s->hop = 0;
    if (to >= s->targets.count || !lens || !WORD(lens + LENS_ON)) return;
    const struct target *a = s->targets.one + s->targets.main, *b = s->targets.one + to;
    const int32_t x = (int32_t)(h->x + target_middle(b) - target_middle(a)), y = (int32_t)(h->y + b->at.y + b->at.h / 2 - a->at.y - a->at.h / 2);
    s->targets.main = to;
    h->x = x < 0 ? 0 : x > 65535 ? 65535 : (uint32_t)x; h->y = y < 0 ? 0 : y > 65535 ? 65535 : (uint32_t)y;
    lens_move(s, seen, lens, now);
    words(&h->crest, 0, sizeof h->crest); confirm_forget(&s->sharp); place_forget(&s->eye);
    h->taken = 0; h->old_x = 0; h->wait = BEGIN_US; s->sure = s->green_before = 0;
}
/* Back to the whole picture, the camera's own way: its clock for the enlarged view
 * runs out (5: c047dbd8). Views that have no such clock end in fpl_zoom_clock(). */
enum { CLOCK = 5, CLOCK_ENTRY = 0xc04815e8 };
static SMALL void lens_leave(struct state *s)
{
    if (s->leave) return;
    s->leave = 1;
    CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t), 0xc0511180u)(CALL(uint32_t (*)(void), 0xc0511128u)(), CLOCK, 100, 1);
}
/* c04815e8 does nothing: it is what views without a clock do when one runs out. */
static void fpl_zoom_clock(uint32_t view, uint32_t clock)
{
    struct state *s = fpl_state();
    if (clock != CLOCK || !s->leave || !magnified()) return;
    s->leave = 0;
    CALL(void (*)(uint32_t, uint32_t, uint32_t), 0xc047dc38u)(WORD(view + 0xc), 1, 0);
}

/* ---- LEFT and RIGHT ---- */
enum { BUTTON_RIGHT = 7, BUTTON_LEFT = 8, BUTTON_ENTRY = 0xc0481d20 };
extern void fpl_button_hook(void);
uint32_t fpl_button(uint32_t view, uint32_t button, const uint8_t *down);
/* On the camera's menu task. True: the button does nothing else. */
uint32_t fpl_button(uint32_t view, uint32_t button, const uint8_t *down)
{
    struct state *s = fpl_state();
    (void)view;
    if ((button != BUTTON_RIGHT && button != BUTTON_LEFT) || !s->value[SET_OTHERS] || !live_view()) return 0;
    if (magnified()) {
        if (!s->enlarged || !s->value[SET_FOLLOW] || s->targets.count < 2) return 0;
        if (*down && !s->hop) { const uint32_t to = targets_next(&s->targets, button == BUTTON_RIGHT); s->hop = to + 1; choice_make(&s->choice, s->targets.one + to); }
        return 1;
    }
    struct targets t;
    targets_read(&t);
    if (t.count < 2) return 0;
    if (*down) choice_make(&s->choice, t.one + targets_next(&t, button == BUTTON_RIGHT));
    return 1;
}
/* Gray marks for all but the one that counts. Only while the camera shows its frame. */
static SMALL void mark_others(const struct state *s, struct corners *to)
{
    struct targets t;
    if (!s->value[SET_OTHERS] || !WORD(FACE_FRAMES)) return;
    targets_read(&t);
    if (t.count < 2) return;
    const uint32_t from = target_middle(t.one + t.main);
    for (uint32_t i = 0; i < t.count; i++) {
        if (i == t.main) continue;
        to->others[to->count] = t.one[i].at;
        if (t.one[i].eye) to->eyes |= 1u << to->count;
        to->count++;
        to->more |= target_middle(t.one + i) < from ? MORE_LEFT : MORE_RIGHT;
    }
    const uint32_t block = faces_block();
    if (!face_place(block, block + 0x284, &to->face)) to->face = t.one[t.main].at;
}

/* What is new goes to the screen. */
static SMALL uint32_t show(struct state *s, const struct corners *next, uint32_t now)
{
    if (next->shown || next->count) { overlay_attach(&s->overlay, true); if (!s->overlay.attached) return IDLE_MS; }
    bool same = true;
    const uint32_t *a = (const uint32_t *)next, *b = (const uint32_t *)&s->corners;
    for (unsigned i = 0; i < sizeof *next / 4 && same; i++) same = a[i] == b[i];
    if (same && !next->shown && !next->count) {
        /* The place is given back when the screen task has taken out everything. */
        if (!s->overlay.attached || now - s->drawn < CLEAR_US) return STEP_MS;
        if (overlay_clean(&s->overlay)) overlay_attach(&s->overlay, false);
        else { s->drawn = now; overlay_redraw(); }
        return STEP_MS;
    }
    if (same && now - s->drawn < REDRAW_US) return STEP_MS;
    words(&s->corners, next, sizeof *next); s->drawn = now;
    overlay_redraw();
    return STEP_MS;
}
/* Returns how long to wait. */
static uint32_t watch(struct state *s)
{
    const uint32_t now = microseconds(), mode = focus_mode(), zone = 8u << s->value[SET_ZONE];
    const bool live = live_view(), wanted = mode == FOCUS_MF && live && (s->value[SET_CONFIRM] || s->value[SET_FOLLOW]);
    struct corners next;
    words(&next, 0, sizeof next);
    if (mode != s->mode) { s->mode = mode; s->woken = 0; }
    /* Also for the enlarging alone: the camera has to look for faces. */
    if (mode == FOCUS_MF && live) { face_ask(&s->woken); faces_keep(&s->asked); }
    faces_mend(&s->care, mode == FOCUS_MF && live);
    if (live && !magnified()) mark_others(s, &next);
    if (wanted) s->live = now;
    else {
        if (mode != FOCUS_MF || now - s->live > KEEP_US) {
            frame_color(s, false);
            place_forget(&s->eye); s->face_seen = s->zoomed = s->enlarged = 0; confirm_forget(&s->sharp);
        }
        show(s, &next, now);
        return live && s->value[SET_OTHERS] ? 2 * STEP_MS : IDLE_MS;
    }
    struct phase_map map;
    struct focus_rect seen = {0, 0, 65536, 65536}, r;
    struct focus_reading reading = {0, 0, 0};
    const bool zoomed = magnified();
    if (zoomed && !magnified_part(&seen)) { seen.x = seen.y = 0; seen.w = seen.h = 65536; }
    if (zoomed != s->zoomed) {
        s->zoomed = zoomed; s->enlarged = zoomed && s->face_seen;
        s->green_before = s->enlarged && s->sharp.sharp;
        s->hop = s->leave = s->sure = 0; s->found = s->begun = now;
        words(&s->hunt, 0, sizeof s->hunt);
        s->hunt.since = now; s->hunt.wait = BEGIN_US;
        s->hunt.x = seen.x + seen.w / 2; s->hunt.y = seen.y + seen.h / 2;       /* the camera begins at the eye */
        const uint32_t x = s->face.x + s->face.w / 2, y = s->face.y + s->face.h / 2;
        if (x > seen.x && x < seen.x + seen.w && y > seen.y && y < seen.y + seen.h) { s->hunt.x = x; s->hunt.y = y; }
        place_forget(&s->eye); confirm_forget(&s->sharp); s->face_seen = 0;
    }
    if (zoomed && now - s->begun > BEFORE_COUNTS_US) s->green_before = 0;
    const uint32_t read = phase_read(&s->phase);
    const bool fresh = read == PHASE_NEW;
    if (fresh) s->fresh = now;
    const bool alive = read != PHASE_NONE && phase_where(&map) && now - s->fresh < STALE_US;

    const enum face found = face_box(&r);
    bool peak = false;
    if (!zoomed && s->value[SET_OTHERS]) targets_read(&s->targets);     /* the last ones before enlarging stay */
    if (zoomed) {
        /* No faces are looked for there; the picture itself says where the eye went. */
        if (s->hop && s->enlarged) lens_hop(s, &seen, now);
        if (s->enlarged && chase(s, &seen, now, &peak)) {
            s->found = now; if (s->hunt.taken >= LEAF_SURE) s->sure = 1;
            s->face.w = seen.w / 6; s->face.h = seen.h / 6;
            s->face.x = clamp(s->hunt.x, s->face.w); s->face.y = clamp(s->hunt.y, s->face.h);
            s->face_seen = now | 1;
            lens_follow(s, &seen, now);
        } else {
            s->face_seen = 0;
            enum { EDGE = 65536 / 8 };
            const struct hunt *h = &s->hunt;
            const bool edge = h->x < EDGE || h->y < EDGE || h->x > 65536 - EDGE || h->y > 65536 - EDGE;
            s->green_before = 0;
            if (s->sure && s->value[SET_FOLLOW] && now - s->found > (edge ? LEFT_US : LOST_US)) lens_leave(s);
        }
    } else if (found != FACE_NONE) {
        if (found == FACE_FACE) middle(&r, 3);
        /* Somebody else, or the same one far away from before: what was measured no longer counts. */
        if (s->face_seen && (size_of((int32_t)(r.x + r.w / 2 - s->face.x - s->face.w / 2)) > (int32_t)(r.w + r.w / 2) || size_of((int32_t)(r.y + r.h / 2 - s->face.y - s->face.h / 2)) > (int32_t)(r.h + r.h / 2))) { place_forget(&s->eye); confirm_forget(&s->sharp); }
        s->face = r; s->face_seen = now | 1;
    }
    else if (s->face_seen && now - s->face_seen > GONE_US) { s->face_seen = 0; place_forget(&s->eye); confirm_forget(&s->sharp); }
    if (s->face_seen && (fresh || !alive)) {
        uint32_t blur;
        const bool good = alive && look(&s->phase, &map, &s->face, zoomed, &reading);
        follow(&s->eye, good, reading.shift, now);
        const bool veil = blurred(&s->eye, &s->face, zoomed, &blur);
        confirm_step(&s->sharp, good && !veil, size_of(s->eye.smooth), (int32_t)zone);
    }
    /* Green around the picture: in the enlarged view a face can be larger than the screen. */
    if (zoomed) {
        if (s->value[SET_CONFIRM] && s->face_seen && (s->green_before || (s->hunt.crest.stage == CREST_KNOWN ? peak : s->sharp.sharp))) { next.shown = SHOW_BORDER; next.at = (struct focus_rect){0, 0, 65536, 65536}; }
    } else if (s->value[SET_CONFIRM] && s->face_seen && !WORD(FACE_FRAMES)) {   /* else the camera's own frame shows both */
        r = s->face;
        enum { LEAST = 65536 / 28 };
        if (r.w < LEAST) { r.x = clamp(r.x + r.w / 2, LEAST); r.w = LEAST; }
        if (r.h < LEAST) { r.y = clamp(r.y + r.h / 2, LEAST); r.h = LEAST; }
        const uint32_t x0 = on_screen(r.x, seen.x, seen.w), x1 = on_screen(r.x + r.w, seen.x, seen.w), y0 = on_screen(r.y, seen.y, seen.h), y1 = on_screen(r.y + r.h, seen.y, seen.h);
        if (x1 > x0 + 512 && y1 > y0 + 512) { next.shown = s->sharp.sharp ? SHOW_SHARP : SHOW_FOUND; next.at = (struct focus_rect){x0, y0, x1 - x0, y1 - y0}; }
    }
    frame_color(s, s->value[SET_CONFIRM] && !zoomed && s->face_seen && s->sharp.sharp);
    return show(s, &next, now);
}

/* ---- card file, only from the worker task ---- */
static const uint8_t limit[SETTINGS] = {2, 2, 2, 3, 2};
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    uint32_t *const c = s->cfg;
    if (jobs & WORK_LOAD && card_file(&s->worker, FPL_CFG_PATH, c, sizeof s->cfg, false) && c[0] == CFG_MAGIC &&
        c[CFG_WORDS - 1] == checksum(c, CFG_WORDS - 1) && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE))
        for (unsigned i = 0; i < SETTINGS; i++) if (c[1 + i] < limit[i]) s->value[i] = c[1 + i];
    s->cross.on = s->value[SET_CROSS];
    if (jobs & WORK_SAVE) {
        c[0] = CFG_MAGIC;
        for (unsigned i = 0; i < SETTINGS; i++) c[1 + i] = s->value[i];
        c[CFG_WORDS - 1] = checksum(c, CFG_WORDS - 1);
        card_file(&s->worker, FPL_CFG_PATH, c, sizeof s->cfg, true);
    }
    pause_ms(watch(s));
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
    s->cross.on = s->value[SET_CROSS];
    if (!s->value[SET_OTHERS]) s->choice.on = 0;
    request(&s->worker, WORK_SAVE);
    return 0;
}
/* The camera's own setting for enlarging when the ring turns in manual focus,
 * read and written as its menu does (c0465bec, c04a69d0): both always agree. */
static uint32_t settings(void) { return CALL(uint32_t (*)(void), 0xc0055120u)(); }
static int enlarge_get(void *arg) { (void)arg; return CALL(uint32_t (*)(uint32_t), 0xc0057c78u)(settings()) != 0; }
static int enlarge_set(void *arg, int v)
{
    (void)arg;
    if (v < 0 || v > 1) return -1;
    CALL(void (*)(uint32_t, uint32_t, uint32_t), 0xc0057c40u)(settings(), (uint32_t)v, 0);
    return 0;
}
static struct row *add(struct state *s, unsigned i, const char *title, const char *const *choices)
{
    struct row *r = s->rows + s->menu.count++;
    s->slots[i].state = s; s->slots[i].index = i;
    r->kind = choices ? ROW_LIST : ROW_TOGGLE;
    r->n_choices = choices ? 3 : 0;
    r->title = title; r->get = get; r->set = set; r->choices = choices; r->arg = s->slots + i;
    return r;
}

int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    for (unsigned i = 0; i < SETTINGS; i++) s->value[i] = 1;
    s->cross.on = 1;
    fpl_set_state(s);
    overlay_begin(&s->overlay, draw, s);
    svc->borrow(svc, block, block + whole);
    flush();
    face_unlock(svc);
    faces_start(svc);
    static const uint32_t lens[2] = {0xe92d4130u, 0xe3005618u};
    jump(svc, LENS, lens, (void *)(uintptr_t)fpl_lens_hook);
    fpl_set_cross(&s->cross);
    crosshair_start(svc);
    static const uint32_t button[2] = {0xe92d40f0u, 0xe24dd008u}, clock[2] = {0xe52d4004u, 0xe1a0c000u};
    jump(svc, CLOCK_ENTRY, clock, (void *)(uintptr_t)fpl_zoom_clock);
    if (choice_start(svc, &s->choice)) jump(svc, BUTTON_ENTRY, button, (void *)(uintptr_t)fpl_button_hook);
    add(s, SET_CROSS, "Eye Crosshair", 0);
    add(s, SET_OTHERS, "Choose Among Faces", 0);
    s->zones[0] = "Exact"; s->zones[1] = "Normal"; s->zones[2] = "Wide";
    add(s, SET_CONFIRM, "Eye Confirm", 0);
    add(s, SET_ZONE, "Eye Confirm Zone", s->zones);
    struct row *r = add(s, ROW_ENLARGE, "Enlarge on Eye", 0);
    r->get = enlarge_get; r->set = enlarge_set;
    add(s, SET_FOLLOW, "Enlarged View Follows", 0);
    menu_start(&s->menu, svc, "Eye Focus", s->rows, s->menu.count);
    request(&s->worker, WORK_LOAD);
    return 0;
}
