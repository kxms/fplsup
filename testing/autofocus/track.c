#include "track.h"

/* Milliseconds something else must hold the frame before focus goes there. */
static const uint16_t switch_ms[3] = {500, 1500, 200};
enum { MEMORY_US = 500000, LEAD_US = 60000, FLIP_US = 1000000, CALM_US = 1500000 };

static int32_t away(int32_t a, int32_t b) { return a < b ? b - a : a - b; }

void track_begin(struct track *t, uint32_t now, int32_t lens, bool learn)
{
    t->have = true; t->learn = learn; t->weak = false;
    t->seen = now; t->other_at = 0; t->moved_at = now; t->flips = 0;
    t->position = lens; t->other = t->bias = t->side = 0;
    t->filled = t->rested = 0;
}
void track_free(struct track *t) { t->have = t->learn = false; t->filled = t->rested = 0; t->other_at = 0; t->bias = 0; }
void track_moved(struct track *t) { t->rested = 0; }

/* Weighted mean of the readings within reach of a lens position. */
static int32_t gather(const struct track_input *in, int32_t around, int32_t reach, int32_t *support)
{
    int32_t sum = 0, weight = 0, n = 0, loose = 0;
    for (unsigned i = 0; i < in->count; i++) {
        const int32_t off = in->lens + in->candidate[i].steps - around, w = in->candidate[i].weight;
        if (off > reach || off < -reach) continue;
        sum += off * w; weight += w; loose += off; n++;
    }
    *support = weight;
    return around + (weight ? sum / weight : n ? loose / n : 0);
}
/* The reading nearest to a lens position; strong ones first. */
static bool nearest(const struct track_input *in, int32_t to, int32_t reach, bool weak, int32_t *found)
{
    int32_t best = reach + 1;
    for (unsigned i = 0; i < in->count; i++) {
        const int32_t at = in->lens + in->candidate[i].steps;
        if ((in->candidate[i].weight == 0) != weak || away(at, to) >= best) continue;
        best = away(at, to); *found = at;
    }
    return best <= reach;
}
static void push(struct track *t, uint32_t now, int32_t position)
{
    unsigned drop = 0;
    while (drop < t->filled && now - t->ring[drop].at > MEMORY_US) drop++;
    if (t->filled - drop == TRACK_RING) drop++;
    for (unsigned i = drop; i < t->filled; i++) t->ring[i - drop] = t->ring[i];
    t->filled -= drop;
    t->ring[t->filled].at = now; t->ring[t->filled++].position = position;
    if (t->rested < TRACK_RING) t->rested++;
}
/* Mean of ring[from..to), times relative to now. */
static int32_t mean(const struct track *t, unsigned from, unsigned to, uint32_t now, int32_t *age)
{
    int32_t sum = 0, ages = 0;
    const int32_t n = (int32_t)(to - from), base = t->ring[from].position;
    for (unsigned i = from; i < to; i++) { sum += t->ring[i].position - base; ages += (int32_t)(now - t->ring[i].at); }
    *age = ages / n;
    return base + sum / n;
}
/* Subject moving along the lens axis: change over the remembered time. */
static bool moving(const struct track *t, uint32_t now, int32_t depth, int32_t *change, int32_t *span, int32_t *latest, int32_t *age)
{
    if (t->filled < 4) return false;
    int32_t old;
    const unsigned half = t->filled / 2;
    const int32_t before = mean(t, 0, half, now, &old);
    *latest = mean(t, half, t->filled, now, age);
    *change = *latest - before; *span = old - *age;
    if (*span < 50000 || away(*change, 0) * 4 <= depth * 5) return false;
    /* One sudden jump is not a movement to predict. */
    for (unsigned i = 1; i < t->filled; i++)
        if (away(t->ring[i].position, t->ring[i - 1].position) * 5 > away(*change, 0) * 4) return false;
    return true;
}

enum track_result track_step(struct track *t, const struct track_input *in, int32_t *target)
{
    const uint32_t now = in->now | 1, mode = in->mode < 3 ? in->mode : 0;    /* 0 means never */
    const int32_t depth = in->depth > 1 ? in->depth : 2;
    int32_t at = 0, support = 0, change = 0, span = 1, latest = 0, age = 0;
    if (!in->count) return TRACK_BLIND;

    if (t->have) {
        /* Where the subject should be now, and how far it may have gone. */
        const uint32_t unseen = now - t->seen;
        int32_t expected = t->position + t->bias, reach = 8 * depth + (int32_t)((unseen > 1000000 ? 1000 : unseen / 1000) * 22 * (uint32_t)depth / 1000);
        if (moving(t, now, depth, &change, &span, &latest, &age) && unseen < MEMORY_US)
            expected = latest + change * (age / 64) / (span / 64) + t->bias;
        bool weak = false;
        if (!nearest(in, expected, reach, false, &at) && !(weak = nearest(in, expected, reach, true, &at))) {
            /* Something else fills the frame. Go there only when it stays. */
            int32_t best = 0, where = 0;
            for (unsigned i = 0; i < in->count; i++) {
                if (!in->candidate[i].weight) continue;
                const int32_t p = gather(in, in->lens + in->candidate[i].steps, 2 * depth, &support);
                if (support > best) { best = support; where = p; }
            }
            if (!best) return TRACK_BLIND;
            if (!t->other_at || away(where, t->other) > 6 * depth) t->other_at = now;
            t->other = where;
            if (now - t->other_at < (uint32_t)switch_ms[mode] * (in->same ? 250u : 1000u)) return TRACK_OTHER;
            track_begin(t, now, where, false);
            *target = where;
            return TRACK_SWITCH;
        }
        at = gather(in, at, depth + depth / 2, &support);
        if (weak != t->weak) { t->weak = weak; t->rested = 0; }
    } else {
        /* No subject yet: the best supported distance. */
        int32_t best = 0;
        for (unsigned i = 0; i < in->count; i++) {
            if (!in->candidate[i].weight) continue;
            const int32_t p = gather(in, in->lens + in->candidate[i].steps, 2 * depth, &support);
            if (support > best) { best = support; at = p; }
        }
        if (!best) return TRACK_BLIND;
        track_begin(t, now, at, false);
    }

    t->seen = now; t->other_at = 0;
    if (t->learn && t->rested >= 3) {
        int32_t ignored;
        const int32_t offset = mean(t, t->filled - t->rested, t->filled, now, &ignored) - in->lens;
        t->learn = false;
        if (away(offset, 0) <= 3 * depth) { t->bias = offset; t->filled = t->rested = 0; }
    }
    at -= t->bias;
    push(t, now, at);
    t->position = at;
    if (t->learn) return TRACK_HOLD;
    if (now - t->moved_at > CALM_US) t->flips = 0;

    int32_t goal, limit;
    if (!t->weak && moving(t, now, depth, &change, &span, &latest, &age)) {
        /* Aim at where it will be when the lens arrives, but not far beyond. */
        int32_t lead = change * ((age + LEAD_US) / 64) / (span / 64);    /* fits 32 bits */
        if (away(lead, 0) > 4 * depth) lead = lead < 0 ? -4 * depth : 4 * depth;
        goal = latest + lead; limit = depth;
    } else {
        const unsigned n = t->rested > 4 && !t->weak ? 4 : t->rested;
        if (n < (t->weak ? 6u : 2u)) return TRACK_HOLD;
        goal = mean(t, t->filled - n, t->filled, now, &age);
        /* Two readings must agree; small errors need four. */
        if (n < 4 && away(at, goal) > depth) return TRACK_HOLD;
        limit = n >= 4 && !t->weak ? depth * 7 / 10 : depth * 3 / 2;
    }
    limit += limit * (int32_t)t->flips / 2;
    const int32_t error = goal - in->lens;
    if (away(error, 0) <= limit) return TRACK_HOLD;
    /* To and fro in small steps is noise, not a subject: get calmer. */
    const int32_t side = error < 0 ? -1 : 1;
    if (t->side && side != t->side && now - t->moved_at < FLIP_US && away(error, 0) < 4 * depth) t->flips += t->flips < 4;
    t->side = side; t->moved_at = now;
    *target = goal;
    return TRACK_MOVE;
}
