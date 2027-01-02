/* When to take the photo. No camera calls here: test_trapfocus.py runs this
 * on made-up subjects too. Differences are in 1/64 pixel, 0 is sharp. */
#include "confirm.h"

enum trap_when { TRAP_GETS, TRAP_IS, TRAP_MOVES };
enum { LEAD_MS = 60, GAP_US = 250000, FASTEST = 1000000, JITTER = 700 /* of a reading, as speed */,
       STEP = 6 * PHASE_ONE /* the most a subject gets on between two readings; strays jump further */ };      /* from the key to the exposure, roughly; readings further apart do not belong together */
struct trap_rule { uint32_t when; int32_t zone; uint32_t early, one, rest; };
struct trap {
    struct confirm confirm;             /* several readings in a row that agree */
    int32_t last, speed, before;        /* the reading before; change per second, now and one reading earlier */
    uint32_t steady;                    /* steps in a row, none missing, the same way and about as fast */
    uint32_t at, known;                 /* its time; readings in a row */
    uint32_t outside;                   /* the subject was out of focus since the last photo */
    uint32_t done, fired_at, resting;
};

static void trap_forget(struct trap *t) { confirm_forget(&t->confirm); t->known = t->steady = 0; t->outside = 0; t->speed = t->before = 0; }
static void trap_fired(struct trap *t, uint32_t now)
{
    t->done = 1; t->fired_at = now; t->resting = 1; t->outside = 0; t->known = t->steady = 0; confirm_forget(&t->confirm);
}
/* One new reading. `good` is false when the readings said nothing. */
static bool trap_step(struct trap *t, const struct trap_rule *rule, uint32_t now, bool good, int32_t shift, bool moved)
{
    if (t->resting && now - t->fired_at >= rule->rest) t->resting = 0;
    const int32_t away = shift < 0 ? -shift : shift;
    bool sharp = confirm_step(&t->confirm, good, away, rule->zone);
    if (!good) {                        /* a blank wall, or far out of focus: outside too, if it lasts */
        if (t->confirm.missing >= LOST) t->outside = 1;
        t->known = t->steady = 0;
        return false;
    }
    if (t->known && now - t->at > GAP_US) t->known = 0;
    const int32_t from = t->last;
    const bool follows = t->known;
    const uint32_t ms = (now - t->at + 500) / 1000;
    t->before = follows ? t->speed : 0;
    t->speed = follows && ms ? (shift - from) * 1000 / (int32_t)ms : 0;
    if (t->speed > FASTEST) t->speed = FASTEST;
    if (t->speed < -FASTEST) t->speed = -FASTEST;
    t->last = shift; t->at = now; t->known++;
    if (t->confirm.out >= AGREE) t->outside = 1;
    /* A subject on its way may be sharp for too short a time to agree on it, or
     * be in front in one frame and behind in the next. Its steps are alike,
     * those of stray readings are not. */
    const int32_t a = t->speed < 0 ? -t->speed : t->speed, b = t->before < 0 ? -t->before : t->before, more = a > b ? a : b;
    const int32_t step = shift < from ? from - shift : shift - from;
    const bool alike = follows && step <= STEP && t->speed && t->before && (t->speed < 0) == (t->before < 0) && (a > b ? a - b : b - a) <= more / 4 + JITTER;
    t->steady = alike ? t->steady + 1 : 0;
    if (!sharp && t->steady >= 2) {
        const bool crossed = (from < 0) != (shift < 0) && (from < 0 ? -from : from) > rule->zone;
        if (crossed || away <= rule->zone) sharp = true;
        if (rule->early && !sharp) {    /* where it will be when the shutter opens */
            const int32_t then = shift + t->speed * LEAD_MS / 1000;
            if ((then < 0) != (shift < 0) || (then < 0 ? -then : then) <= rule->zone) sharp = true;
        }
    }
    const bool came = sharp && t->outside;
    if (t->resting || (rule->one && t->done)) return false;
    if (rule->when == TRAP_GETS) return came;
    if (rule->when == TRAP_MOVES) return sharp && moved;
    return sharp;
}

/* ---- the empty scene, and what enters it ---- */
/* The focus area in 8 x 8 fields, brightness in 1/256, and the phase reading
 * there. What is seen while waiting is learned as the empty scene. Something
 * that enters differs from it, in brightness, in distance or in both. It is not
 * learned, or the scene would look new once it has left; but what stays for some
 * 20 seconds belongs to the scene, which is then learned again. */
enum trap_start { START_MOTION, START_DISTANCE, START_BOTH };
enum { LOOK = 8, FIELDS = LOOK * LOOK, LEARNED = 10, NEARER = 96 /* 1.5 pixels of phase difference */, TWICE = 2, STAYS = 600 };
struct scene {
    uint16_t field[FIELDS];
    int32_t shift;                      /* 1/16 of 1/64 pixel */
    uint32_t known, measured;           /* looks learned; of these with a phase reading */
    uint32_t entered, stayed;           /* looks in a row that something was there; looks since it came */
    uint32_t change;                    /* of brightness, in 1/256, for the log */
};
/* Mean difference between two looks, without what the light changed as a whole. */
static uint32_t scene_change(const struct scene *s, const uint16_t *now)
{
    int32_t mean = 0;
    uint32_t sum = 0;
    for (unsigned i = 0; i < FIELDS; i++) mean += now[i] - s->field[i];
    mean /= FIELDS;
    for (unsigned i = 0; i < FIELDS; i++) { const int32_t d = now[i] - s->field[i] - mean; sum += (uint32_t)(d < 0 ? -d : d); }
    return sum / FIELDS;
}
/* One new look. `moved` tells of motion alone; returns whether the subject is there. */
static bool scene_step(struct scene *s, const uint16_t *now, bool good, int32_t shift, uint32_t start, uint32_t least, bool *moved)
{
    *moved = false; s->change = 0;
    if (!s->known) for (unsigned i = 0; i < FIELDS; i++) s->field[i] = now[i];
    bool there = false;
    if (s->known >= LEARNED) {
        s->change = scene_change(s, now);
        *moved = s->change >= least;
        const int32_t off = shift - s->shift / 16;
        /* An empty scene without a reading, a plain wall or sky, counts as far away. */
        const bool distance = good && (2 * s->measured < s->known || off >= NEARER || off <= -NEARER);
        there = start == START_MOTION ? *moved : start == START_DISTANCE ? distance : *moved && distance;
    } else s->known++;
    s->entered = there ? s->entered + 1 : 0;
    if (!there && !*moved) s->stayed = 0;
    else if (++s->stayed < STAYS) return s->entered >= TWICE;
    else { s->known = s->measured = s->entered = s->stayed = 0; return false; }
    for (unsigned i = 0; i < FIELDS; i++) s->field[i] = (uint16_t)(s->field[i] + (now[i] - s->field[i]) / 8);
    if (good) {
        if (!s->measured) s->shift = shift * 16;
        else s->shift += (shift * 16 - s->shift) / 8;
        if (s->known < LEARNED || !s->measured) s->measured++;
    }
    return s->entered >= TWICE;
}
/* Before the photo: is it the empty scene again? After focusing, distance tells
 * this only when the lens is where it waited. */
static bool scene_empty(const struct scene *s, const uint16_t *now, bool good, int32_t shift, uint32_t start, uint32_t least, bool back)
{
    if (s->known < LEARNED) return false;
    if (start != START_DISTANCE && scene_change(s, now) < least) return true;
    const int32_t off = shift - s->shift / 16;
    return start != START_MOTION && back && good && 2 * s->measured >= s->known && off < NEARER && off > -NEARER;
}
static void scene_forget(struct scene *s) { s->known = s->measured = s->entered = s->stayed = 0; }
