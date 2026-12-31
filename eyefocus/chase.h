/* Follows a place through the live picture and tells how sharp it is. Reads only
 * the picture itself, so it works where the camera looks for no faces and the
 * sensor may give no phase readings: in the enlarged view.
 *
 * Follow: the picture in coarse cells, 48 x 32. What was around the place at the
 * start is looked for in every later picture. Cells are so large that focusing
 * does not change them much.
 *
 * Sharpness: how much of an edge's swing lies within two pixels. A sharp edge has
 * nearly all of it there, a blurred one little, whatever is in the picture: so one
 * picture is enough, and green comes at once. Worked out with 20 eyes in photos of
 * an fp L, shown as the enlarged view shows them with a known blur: sharp ones give
 * 155 to 230, with a blur of 6 pixels of the photo 110 to 170, of 12 below 135.
 * What the best is still differs from one eye to the next: see crest_step(). */
#ifndef FPL_CHASE_H
#define FPL_CHASE_H
#include <stdbool.h>
#include <stdint.h>

enum { CELLS_X = 48, CELLS_Y = 32, LEAF_X = 20, LEAF_Y = 16, LEAF = LEAF_X * LEAF_Y };
struct light { const uint8_t *from; uint32_t line, x, y, w, h; };      /* two bytes a pixel, brightness first; the part in use */
struct leaf { uint8_t cell[LEAF]; uint32_t texture; };                  /* texture: sum of the differences from its mean */
struct crest { uint32_t best /* in 1/16 */, before, passed, dips, seen /* a bit for each picture */, sharp; };

#ifndef SMALL
#define SMALL __attribute__((minsize, noinline, unused))
#endif
static SMALL void cells_read(const struct light *l, uint8_t *to)
{
    uint32_t at[4 * CELLS_X];
    for (uint32_t i = 0; i < 4 * CELLS_X; i++) at[i] = 2 * (l->x + (2 * i + 1) * l->w / (8 * CELLS_X));
    for (uint32_t y = 0; y < CELLS_Y; y++, to += CELLS_X) {
        uint32_t sum[CELLS_X];
        for (uint32_t i = 0; i < 4; i++) {
            const uint8_t *const row = l->from + 2 * (l->y + (8 * y + 2 * i + 1) * l->h / (8 * CELLS_Y)) * l->line;
            for (uint32_t k = 0; k < 4 * CELLS_X; k++) sum[k / 4] = (i || k % 4 ? sum[k / 4] : 0) + row[at[k]];
        }
        for (uint32_t x = 0; x < CELLS_X; x++) to[x] = (uint8_t)(sum[x] / 16);
    }
}
/* How much the cells from there on differ from the leaf, or from their own mean
 * without one. A change of brightness does not count. */
static SMALL uint32_t leaf_far(const uint8_t *at, const uint8_t *leaf)
{
    int32_t sum = 0;
    uint32_t far = 0;
    for (uint32_t turn = 0; turn < 2; turn++) {
        const uint8_t *a = at, *b = leaf;
        for (uint32_t y = 0; y < LEAF_Y; y++, a += CELLS_X - LEAF_X) for (uint32_t x = 0; x < LEAF_X; x++) {
            const int32_t d = *a++ - (b ? *b++ : 0);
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
 * more than LEAF_LOST is something else. Looks near *x, *y only if told so. */
enum { LEAF_LOST = 8, LEAF_OLD = 5, LEAF_SAME = 3 /* seldom more from one picture to the next */, LEAF_NEAR = 3 };
static SMALL uint32_t leaf_find(const struct leaf *leaf, const uint8_t *cells, uint32_t *x, uint32_t *y, bool near)
{
    uint32_t least = 0xffffffff, u0 = 0, v0 = 0, u1 = CELLS_X - LEAF_X, v1 = CELLS_Y - LEAF_Y;
    if (near) {
        if (*x > LEAF_NEAR) u0 = *x - LEAF_NEAR;
        if (*y > LEAF_NEAR) v0 = *y - LEAF_NEAR;
        if (*x + LEAF_NEAR < u1) u1 = *x + LEAF_NEAR;
        if (*y + LEAF_NEAR < v1) v1 = *y + LEAF_NEAR;
    }
    for (uint32_t v = v0; v <= v1; v++) for (uint32_t u = u0; u <= u1; u++) {
        const uint32_t far = leaf_far(cells + v * CELLS_X + u, leaf->cell);
        if (far < least) { least = far; *x = u; *y = v; }
    }
    return leaf->texture < 4 * LEAF ? 16 : least * 16 / leaf->texture;
}
/* Around a place in pixels of the part in use, at every `step`th pixel. 32 lines
 * across and 32 down, each with its steepest place and the swing around it; the
 * steepest 24 count. 0 when nothing there stands out from the noise. The window is
 * small on purpose: glasses and hair are nearer than the eye. */
static SMALL uint32_t crisp(const struct light *l, uint32_t x, uint32_t y, uint32_t step)
{
    enum { WIDE = 128, HIGH = 96, LINES = 32, REACH = 6, TOP = 24, LEAST = 60 /* of three pixels together: 20 */, CLEAR = 9 };
    const uint32_t wide = WIDE * step, high = HIGH * step;
    if (l->w < wide + 2 * step || l->h < high + 2 * step) return 0;
    x = x < wide / 2 + step ? step : x - wide / 2; y = y < high / 2 + step ? step : y - high / 2;
    if (x > l->w - wide - step) x = l->w - wide - step;
    if (y > l->h - high - step) y = l->h - high - step;
    uint32_t steep[TOP], swing[TOP], n = 0, quiet = 0;
    for (uint32_t i = 0; i < 2 * LINES; i++) {
        const bool down = i & 1;
        const uint32_t each = 2 * step * (down ? l->line : 1), side = 2 * step * (down ? 1 : l->line), count = down ? HIGH : WIDE;
        const uint8_t *p = l->from + 2 * ((l->y + y) * l->line + l->x + x) + i / 2 * (down ? WIDE / LINES : HIGH / LINES) * side;
        int32_t t[WIDE], most = 0;
        uint32_t at = 1, rest = 0xffffffff, sum = 0;
        for (uint32_t k = 0; k < count; k++, p += each) {
            t[k] = *(p - side) + *p + p[side];          /* three together: less noise, edges stay */
            if (k < 2) continue;
            const int32_t d = t[k] > t[k - 2] ? t[k] - t[k - 2] : t[k - 2] - t[k];
            if (d > most) { most = d; at = k - 1; }
            sum += (uint32_t)d;
            if (!(k & 15)) { if (sum < rest) rest = sum; sum = 0; }
        }
        quiet += rest;                                  /* where a line is calmest there is only noise */
        int32_t low = t[at], top = low;
        for (uint32_t k = at < REACH ? 0 : at - REACH; k <= at + REACH && k < count; k++) { if (t[k] < low) low = t[k]; if (t[k] > top) top = t[k]; }
        uint32_t to = n < TOP ? n++ : TOP;
        if (to == TOP) { if ((uint32_t)most <= steep[TOP - 1]) continue; to--; }
        for (; to && steep[to - 1] < (uint32_t)most; to--) { steep[to] = steep[to - 1]; swing[to] = swing[to - 1]; }
        steep[to] = (uint32_t)most; swing[to] = (uint32_t)(top - low);
    }
    uint32_t a = 0, b = 0;
    for (uint32_t i = 0; i < TOP; i++) { a += steep[i]; b += swing[i]; }
    return b < TOP * LEAST || b * 16 / TOP < quiet / (2 * LINES) * CLEAR ? 0 : a * 256 / b;
}
/* One more picture. It is sharp when it reaches `least`, and `part` of 16 of the
 * best there was: that one is sharper than sharp with a good lens and a clear edge.
 * Where nothing ever reaches `least`, a soft lens or a dim light, the best counts
 * once it was passed. The best needs two pictures and fades within some seconds,
 * so that one stray value or another pose does not count for ever.
 *
 * Green comes with the second sharp picture of three. It stays for the last six,
 * a sixth of a second: a shaking hand blurs some of them. */
static SMALL bool crest_step(struct crest *c, uint32_t v, uint32_t part, uint32_t least)
{
    enum { DIPS = 8, WORTH = 110 * 16 };
    const uint32_t sure = 16 * (v < c->before ? v : c->before);
    c->before = v;
    c->best -= c->best >> 9;
    if (sure > c->best) c->best = sure;
    if (c->passed && c->best > c->passed + c->passed / 8) c->passed = 0;       /* there was more to come */
    if (v && 16 * v <= c->best * 3 / 4) { if (++c->dips >= DIPS && c->best >= WORTH && !c->passed) c->passed = c->best; }
    else c->dips = 0;
    if (c->sharp) { part--; least -= least / 16; }
    c->seen = c->seen << 1 | (v && 256 * v >= c->best * part && (v >= least || c->passed));
    c->sharp = c->sharp ? (c->seen & 63) != 0 : (c->seen & 3) == 3 || (c->seen & 5) == 5;
    return c->sharp;
}
#endif
