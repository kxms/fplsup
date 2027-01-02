/* What belongs to the picture but is laid out by the number of the ratio alone: the grid, and
 * where the focus point may go. Both keep to the photo's part of the live picture, by the
 * measures of frame.h. Asked in entry.S.
 * - Grid: c03094b0 says which part of the view it divides. Its diagonals have a table of sizes
 *   (c0303270); any other size got those of 21:9.
 * - Focus point: whatever moves it, buttons, a finger or another setting, ends in c008b190,
 *   which makes a rectangle of a column and a row. Only 21:9 and 1:1 were limited, roughly.
 *   If wanted it may be anywhere, VIEW_ANY. Which dots are shown to choose from: dots.h. */
#ifndef CROP_INSIDE_H
#define CROP_INSIDE_H
enum { PICTURE_WIDTH = 1024, PICTURE_HEIGHT = 682 /* what focus points are measured in */, POINT_RATIO = 2 /* 3:2, as c0059430 counts */,
       POINT_OVER = 4 /* so far a focus frame may reach over the edge: one that lies on it has room */ };

/* False: the whole picture, or what the camera does is right. */
static SMALL bool inside_of(const struct state *s, struct framed *f)
{
    const uint32_t *const photo = photo_settings(), ratio = photo[AT_RATIO];
    f->width = photo[AT_WIDTH]; f->height = photo[AT_HEIGHT]; f->percent = 100;
    if (photo[AT_FILM] || !ratio || f->width - 1 >= 10000 || f->height - 1 >= 7000) return false;
    f->close = tele_place(s) && ratio == ratio_at(tele_place(s));
    if (zoom_framed(s->settings.view & VIEW_ZOOM, photo)) f->percent = photo[AT_ZOOM];
    return f->close || f->percent != 100 || (s->settings.xpan && ratio == ratio_at(s->settings.xpan));
}
/* ---- grid ---- */
static SMALL uint32_t grid_of(const struct state *s)        /* which one; 0: the camera's */
{
    struct framed f;
    return inside_of(s, &f) ? f.percent << 2 | f.close << 1 | 1 : 0;
}
bool fpl_grid(int32_t *box, const int32_t *view);
bool __attribute__((used)) fpl_grid(int32_t *box, const int32_t *view)
{
    struct state *s = fpl_state();
    struct framed f;
    s->grid = grid_of(s);
    if (!inside_of(s, &f) || view[4] < 16 || view[5] < 16) return false;
    inside_box(&f, view[4], view[5], box);
    return true;
}
/* Two stripes from corner to corner, four points each, as in the camera's table. */
bool fpl_diagonals(const int32_t **to, const int32_t *grid);
bool __attribute__((used)) fpl_diagonals(const int32_t **to, const int32_t *grid)
{
    struct state *s = fpl_state();
    struct framed f;
    const int32_t w = grid[17] - 1, h = grid[18] - 1;
    if (!inside_of(s, &f) || w < 8 || h < 8) return false;
    const int32_t longer = w > h ? w : h, shorter = w > h ? h : w;
    const int32_t wide = (grid[8] * (longer + shorter * 3 / 8) + h / 2) / h, a = wide / 2, b = wide - a;
    int32_t *const d = s->diagonal;
    d[0] = -a; d[1] = 0; d[2] = b; d[3] = 0; d[4] = w - b; d[5] = h; d[6] = w + a; d[7] = h;
    d[8] = w - b; d[9] = 0; d[10] = w + a; d[11] = 0; d[12] = -a; d[13] = h; d[14] = b; d[15] = h;
    to[0] = d; to[1] = d + 8;
    return true;
}

/* ---- focus point ---- */
/* The focus point may be anywhere in the live picture, to have the focus before something enters the photo. */
static bool point_free(const struct state *s) { return s->settings.view & VIEW_ANY && !photo_settings()[AT_FILM]; }
/* The camera's own limits come with the ratio a grid is made for (c008abc8): for 21:9 no outer rows,
 * for 1:1 no outer columns. Where ours hold, or none, it is asked for that of 3:2, which has none. */
uint32_t fpl_ratio(uint32_t ratio);
uint32_t __attribute__((used)) fpl_ratio(uint32_t ratio)
{
    struct framed f;
    const struct state *s = fpl_state();
    return point_free(s) || inside_of(s, &f) ? POINT_RATIO : ratio;
}
/* The nearest place on one axis where the focus frame lies within from ... to; the middle if it is too large. */
static SMALL uint32_t inside_cell(uint32_t cell, int32_t first, int32_t step, uint32_t cells, int32_t size, int32_t from, int32_t to)
{
    first += step / 2 - size / 2;
    from -= POINT_OVER; to += POINT_OVER;
    if (cell >= cells) cell = cells - 1;
    while (cell + 1 < cells && first + (int32_t)cell * step < from) cell++;
    while (cell && first + (int32_t)cell * step + size > to) cell--;
    return first + (int32_t)cell * step < from ? cells / 2 : cell;
}
/* from: who asks. The camera also tries places one by one until one fits its own limits (c008b4c8): not those. */
void fpl_point(const uint32_t *const *area, uint32_t *cell, uint32_t from);
void __attribute__((used)) fpl_point(const uint32_t *const *area, uint32_t *cell, uint32_t from)
{
    struct framed f;
    if ((from != 0xc008ad0cu && from != 0xc008ad5cu && from != 0xc008aee4u) || point_free(fpl_state()) || !inside_of(fpl_state(), &f)) return;
    const uint32_t *const places = area[0], *const size = area[1];
    int32_t box[4];
    inside_box(&f, PICTURE_WIDTH, PICTURE_HEIGHT, box);
    for (unsigned k = 0; k < 2; k++)
        cell[k] = inside_cell(cell[k], (int32_t)places[1 + k], (int32_t)places[3 + k], places[5 + k], (int32_t)size[k], box[k], box[k] + box[2 + k]);
}

/* The camera asks for all that when the ratio or the point changes, not when the zoom does. From the worker. */
static SMALL void point_keep(const struct state *s)
{
    struct framed f;
    int32_t box[4];
    uint32_t at[4], to[4], area[10], other = 0;
    if (point_free(s) || !inside_of(s, &f)) return;
    const uint32_t all = CALL(uint32_t (*)(void), 0xc0055120u)(), mode = CALL(uint32_t (*)(uint32_t), 0xc0057420u)(all);
    if (mode > 2) return;
    inside_box(&f, PICTURE_WIDTH, PICTURE_HEIGHT, box);
    CALL(void (*)(uint32_t *, uint32_t), 0xc0057280u)(at, all);
    if ((int32_t)at[0] >= box[0] - POINT_OVER && (int32_t)at[1] >= box[1] - POINT_OVER &&
        (int32_t)(at[0] + at[2]) <= box[0] + box[2] + POINT_OVER && (int32_t)(at[1] + at[3]) <= box[1] + box[3] + POINT_OVER) return;
    CALL(void (*)(uint32_t *, uint32_t, uint32_t, uint32_t), 0xc008abc8u)(area, mode, CALL(uint32_t (*)(uint32_t), 0xc00574f0u)(all), CALL(uint32_t (*)(uint32_t), 0xc0059430u)(all));
    CALL(void (*)(uint32_t *, const uint32_t *, const uint32_t *), 0xc008ad68u)(to, area, at);
    for (unsigned i = 0; i < 4; i++) other |= at[i] ^ to[i];
    if (!other) return;                         /* a large field in a small frame: in the middle already */
    /* As when the eye moves it, c04a2894: a new point, then all settings are told. */
    CALL(void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t), 0xc0057218u)(all, to[0], to[1], to[2], to[3], 0);
    CALL(void (*)(uint32_t), 0xc0055760u)(all);
}
/* True while the grid or the frame on the screen is another one. f: the frame there should be. */
static SMALL bool inside_watch(struct state *s, const struct framed *f)
{
    const bool other = grid_of(s) != s->grid || differ(f, &s->framed, sizeof *f);
    if (!live_view() || magnified()) return other;
    if (other) bars_again(s);
    point_keep(s);
    return false;
}
#endif
