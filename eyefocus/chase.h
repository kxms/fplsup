/* Follows a place through the live picture and tells how sharp it is. Reads only
 * the picture itself, so it works where the camera looks for no faces and the
 * sensor may give no phase readings: in the enlarged view.
 *
 * Follow: the picture in coarse cells, 48 x 32. What was around the place at the
 * start is looked for in every later picture. Cells are so large that focusing
 * does not change them much.
 *
 * Sharpness: differences between neighbors against differences far apart, which
 * focusing leaves alone. There is no telling from one picture whether that is
 * the most there is. So the best counts once it was passed: up, and down again. */
#ifndef FPL_CHASE_H
#define FPL_CHASE_H
#include <stdbool.h>
#include <stdint.h>

enum { CELLS_X = 48, CELLS_Y = 32, LEAF_X = 20, LEAF_Y = 16, LEAF = LEAF_X * LEAF_Y };
struct light { const uint8_t *from; uint32_t line, x, y, w, h; };      /* two bytes a pixel, brightness first; the part in use */
struct leaf { uint8_t cell[LEAF]; uint32_t texture; };                  /* texture: sum of the differences from its mean */
struct crest { uint32_t low, best, passed, stage, dips, sharp, turns; };
enum { CREST_NEW, CREST_LOW, CREST_TOP, CREST_KNOWN };

#ifndef SMALL
#define SMALL __attribute__((minsize, noinline, unused))
#endif
static SMALL void cells_read(const struct light *l, uint8_t *to)
{
    for (uint32_t y = 0; y < CELLS_Y; y++) for (uint32_t x = 0; x < CELLS_X; x++) {
        uint32_t sum = 0;
        for (uint32_t i = 0; i < 16; i++) {
            const uint32_t px = l->x + ((8 * x + 2 * (i & 3) + 1) * l->w) / (8 * CELLS_X), py = l->y + ((8 * y + 2 * (i >> 2) + 1) * l->h) / (8 * CELLS_Y);
            sum += l->from[2 * (py * l->line + px)];
        }
        *to++ = (uint8_t)(sum / 16);
    }
}
/* How much the cells from there on differ from the leaf, or from their own mean
 * without one. A change of brightness does not count. */
static SMALL uint32_t leaf_far(const uint8_t *at, const uint8_t *leaf)
{
    int32_t sum = 0;
    uint32_t far = 0;
    for (uint32_t turn = 0; turn < 2; turn++) {
        for (uint32_t i = 0; i < LEAF; i++) {
            const int32_t d = at[i / LEAF_X * CELLS_X + i % LEAF_X] - (leaf ? leaf[i] : 0);
            if (!turn) sum += d;
            else far += (uint32_t)(d > sum ? d - sum : sum - d);
        }
        if (!turn) sum = (sum + (sum < 0 ? -LEAF / 2 : LEAF / 2)) / LEAF;
    }
    return far;
}
static SMALL void leaf_take(struct leaf *leaf, const uint8_t *cells, uint32_t x, uint32_t y)
{
    const uint8_t *at = cells + y * CELLS_X + x;
    for (uint32_t i = 0; i < LEAF; i++) leaf->cell[i] = at[i / LEAF_X * CELLS_X + i % LEAF_X];
    leaf->texture = leaf_far(at, 0);
}
/* Where the leaf is now. Returns the difference there in 1/16 of its texture;
 * more than LEAF_LOST is something else. */
enum { LEAF_LOST = 8, LEAF_OLD = 5 };
static SMALL uint32_t leaf_find(const struct leaf *leaf, const uint8_t *cells, uint32_t *x, uint32_t *y)
{
    uint32_t least = 0xffffffff;
    for (uint32_t v = 0; v <= CELLS_Y - LEAF_Y; v++) for (uint32_t u = 0; u <= CELLS_X - LEAF_X; u++) {
        const uint32_t far = leaf_far(cells + v * CELLS_X + u, leaf->cell);
        if (far < least) { least = far; *x = u; *y = v; }
    }
    return leaf->texture < 4 * LEAF ? 16 : least * 16 / leaf->texture;
}
/* Around a place in pixels of the part in use. 0 when there is nothing to see. */
static SMALL uint32_t edges(const struct light *l, uint32_t x, uint32_t y)
{
    enum { WIDE = 224, LINES = 40, STEP = 5, APART = 32 };
    uint32_t near = 0, far = 0;
    if (l->w < WIDE + APART || l->h < LINES * STEP) return 0;
    x = x < WIDE / 2 ? 0 : x - WIDE / 2; y = y < LINES * STEP / 2 ? 0 : y - LINES * STEP / 2;
    if (x > l->w - WIDE - APART) x = l->w - WIDE - APART;
    if (y > l->h - LINES * STEP) y = l->h - LINES * STEP;
    for (uint32_t i = 0; i < LINES; i++) {
        const uint8_t *p = l->from + 2 * ((l->y + y + i * STEP) * l->line + l->x + x);
        for (uint32_t k = 0; k < WIDE; k++, p += 2) {
            const int32_t d = p[4] - p[0], e = p[2 * APART] - p[0];
            near += (uint32_t)(d * d); far += (uint32_t)(e * e);
        }
    }
    far /= 1024;
    return far < WIDE * LINES * 36 / 1024 ? 0 : near / far;
}
/* One more value. True when it is within `part` of 16 of the best, and that was
 * passed. Starts and ends only when a few values agree, and ends a little later. */
static SMALL bool crest_step(struct crest *c, uint32_t v, uint32_t part)
{
    enum { DIPS = 4 };                  /* so many in a row: not a shake of the hand */
    if (!v) return false;
    if (!c->best) c->low = v;
    if (v < c->low) c->low = v;
    if (v > c->best) {
        c->best = v;
        if (c->stage == CREST_KNOWN && v > c->passed + c->passed / 8) c->stage = CREST_TOP;
        if (c->low <= v * 3 / 4 && c->stage < CREST_TOP) c->stage = CREST_TOP;
    }
    if (v <= c->best * 3 / 4) {
        if (++c->dips == DIPS) {
            if (c->stage == CREST_TOP) { c->stage = CREST_KNOWN; c->passed = c->best; }
            else if (c->stage == CREST_NEW) c->stage = CREST_LOW;
        }
    } else {
        c->dips = 0;
        if (c->stage == CREST_LOW && v >= c->best * 7 / 8) c->stage = CREST_TOP;
    }
    const bool now = c->stage == CREST_KNOWN && v >= c->best * (c->sharp ? part - 2 : part) / 16;
    c->turns = now == c->sharp ? 0 : c->turns + 1;
    if (c->turns > c->sharp + 1) { c->sharp = now; c->turns = 0; }
    return c->sharp;
}
#endif
