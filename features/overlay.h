/* Frames over the live picture of fp L 3.02, drawn by the camera's own screen
 * task on overlay layer 2.
 *
 * The camera's icons are on that layer too. The screen has three buffers that
 * take turns, and the camera paints only those icons that changed. So a painter
 * that asks for a turn of its own has to keep the other buffers up to date:
 * whole() makes the camera copy the last buffer to the next one, or every icon
 * would flicker. The own drawing is copied along. It is taken out again by its
 * colors, which nothing else uses, and it only goes where the layer is empty:
 * the icons stay on top and are never touched.
 *
 * Before including: #define OVERLAY_OWN(color), true for the feature's colors. */
#ifndef FPL_OVERLAY_H
#define FPL_OVERLAY_H
#include "focus.h"

enum { OVERLAY_MARK = 0x4f4c5046 };         /* first word of the table; the camera never calls it */
struct canvas {
    uint16_t *to;
    int32_t width, height;                  /* of the buffer */
    int32_t left, top, across, down;        /* the live picture in it */
    int32_t box[4];                         /* what was drawn on: x0, y0, x1, y1 */
    int32_t ring;                           /* not 0: only so far from the edges of the box, for frames around the picture */
};
struct window { uint32_t frame_w, frame_h, w, h, x, y; };
struct picture { struct window in, out; };
struct overlay {
    const uint32_t *calls;                  /* the camera keeps the address of this object */
    void (*draw)(void *, struct canvas *, const struct picture *);
    void *context;
    uint32_t table[8];
    int32_t old[4][4];                      /* boxes of the last turns */
    uint32_t turn, attached;
    struct overlay *next;                   /* other features that share the place, see overlay_attach. Up to here the same in all of them */
    int32_t ring[4];                        /* of the last turns */
};

static SMALL void window_read(uint32_t at, struct window *w)
{
    const uint32_t a = WORD(at), b = WORD(at + 4), c = WORD(at + 8);
    w->frame_w = a & 0xffff; w->frame_h = a >> 16; w->w = b & 0xffff; w->h = b >> 16; w->x = c & 0xffff; w->y = c >> 16;
}
/* The display driver's list of pictures, see display/preview.c: the screen has
 * number 0, an external one 3 or 4. */
static SMALL bool picture_find(struct picture *p)
{
    enum { LIST = 0xc342727c + 0x9c, EACH = 200 };
    static const uint8_t number[3] = {0, 3, 4};
    for (unsigned i = 0; i < 3; i++) {
        const uint32_t at = LIST + EACH * number[i], message = at + 4;
        if (BYTE(at) != 1 || WORD(message + 4) != 2 || WORD(message + 8) != number[i] || WORD(message + 0xa4)) continue;
        window_read(message + 8 + 0x60, &p->in); window_read(message + 8 + 0x78, &p->out);
        return p->in.w && p->in.h && p->out.w && p->out.h && p->out.frame_w && p->out.frame_h &&
            p->in.x + p->in.w <= p->in.frame_w && p->in.y + p->in.h <= p->in.frame_h &&
            p->out.x + p->out.w <= p->out.frame_w && p->out.y + p->out.h <= p->out.frame_h;
    }
    return false;
}

static SMALL void overlay_fill(struct canvas *c, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t color)
{
    if (x0 < c->left) x0 = c->left;
    if (y0 < c->top) y0 = c->top;
    if (x1 > c->left + c->across) x1 = c->left + c->across;
    if (y1 > c->top + c->down) y1 = c->top + c->down;
    for (int32_t y = y0; y < y1; y++) for (int32_t x = x0; x < x1; x++)
        if (!c->to[y * c->width + x]) c->to[y * c->width + x] = color;
}
/* The drawing that follows stays within this box. */
static SMALL void overlay_cover(struct canvas *c, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (x0 < c->box[0]) c->box[0] = x0;
    if (y0 < c->box[1]) c->box[1] = y0;
    if (x1 > c->box[2]) c->box[2] = x1;
    if (y1 > c->box[3]) c->box[3] = y1;
}
/* `arm` pixels from every corner, or all around. */
static SMALL void overlay_frame(struct canvas *c, const int32_t *b, int32_t thick, int32_t arm, uint16_t color)
{
    const int32_t x0 = b[0], y0 = b[1], x1 = b[2], y1 = b[3];
    const int32_t w = 2 * arm < x1 - x0 ? arm : x1 - x0, h = 2 * arm < y1 - y0 ? arm : y1 - y0;
    overlay_cover(c, x0, y0, x1, y1);
    for (unsigned i = 0; i < 2; i++) {
        const int32_t y = i ? y1 - thick : y0, x = i ? x1 - thick : x0;
        overlay_fill(c, x0, y, x0 + w, y + thick, color); overlay_fill(c, x1 - w, y, x1, y + thick, color);
        overlay_fill(c, x, y0, x + thick, y0 + h, color); overlay_fill(c, x, y1 - h, x + thick, y1, color);
    }
}
/* A rectangle in 1/65536 of what is on the screen, in pixels of the buffer. */
static SMALL void overlay_place(const struct canvas *c, const struct focus_rect *r, int32_t *b)
{
    b[0] = c->left + (int32_t)(r->x * (uint32_t)c->across >> 16); b[2] = c->left + (int32_t)((r->x + r->w) * (uint32_t)c->across >> 16);
    b[1] = c->top + (int32_t)(r->y * (uint32_t)c->down >> 16); b[3] = c->top + (int32_t)((r->y + r->h) * (uint32_t)c->down >> 16);
}

static uint32_t overlay_one(struct overlay *o, const uint32_t *surface, uint32_t why)
{
    (void)why;
    uint16_t *const to = (uint16_t *)(uintptr_t)surface[1];
    const uint32_t *const size = (const uint32_t *)(uintptr_t)surface[2];
    if (!to || !size) return 0;
    struct canvas c = {.to = to, .width = (int32_t)size[0], .height = (int32_t)size[1], .box = {0x7fff, 0x7fff, 0, 0}};
    if (c.width < 64 || c.height < 64 || c.width > 4096 || c.height > 4096) return 0;
    bool changed = false;
#ifdef OVERLAY_STILL            /* what stands still need not be taken out before it is drawn again */
    if (!OVERLAY_STILL(o->context))
#endif
    for (unsigned i = 0; i < 4; i++) {
        const int32_t *b = o->old[i], ring = o->ring[i];
        if (b[2] <= b[0] || b[3] <= b[1] || b[2] > c.width || b[3] > c.height) continue;
        changed = true;
        /* The memory is slow: never look at the same place twice, nor at what a frame leaves free. */
        bool again = false;
        for (unsigned k = 0; k < i; k++) { const int32_t *d = o->old[k]; again |= d[0] == b[0] && d[1] == b[1] && d[2] == b[2] && d[3] == b[3] && o->ring[k] == ring; }
        if (again) continue;
        for (int32_t y = b[1]; y < b[3]; y++) {
            uint16_t *const line = to + y * c.width;
            const bool sides = ring && y >= b[1] + ring && y < b[3] - ring;
            for (int32_t x = b[0]; x < b[2]; x++) {
                if (sides && x == b[0] + ring && b[2] - ring > x) x = b[2] - ring;
                if (line[x] && OVERLAY_OWN(line[x])) line[x] = 0;
            }
        }
    }
    struct picture p;
    if (picture_find(&p)) {
        c.left = (int32_t)(p.out.x * size[0] / p.out.frame_w); c.top = (int32_t)(p.out.y * size[1] / p.out.frame_h);
        c.across = (int32_t)(p.out.w * size[0] / p.out.frame_w); c.down = (int32_t)(p.out.h * size[1] / p.out.frame_h);
        o->draw(o->context, &c, &p);
        if (c.box[2] > c.left + c.across) c.box[2] = c.left + c.across;
        if (c.box[3] > c.top + c.down) c.box[3] = c.top + c.down;
        if (c.box[0] < c.left) c.box[0] = c.left;
        if (c.box[1] < c.top) c.box[1] = c.top;
    }
    o->ring[o->turn & 3] = c.ring;
    int32_t *keep = o->old[o->turn++ & 3];
    for (unsigned i = 0; i < 4; i++) keep[i] = c.box[i];
    return changed || c.box[2] > c.box[0];
}
static uint32_t overlay_paint(struct overlay *o, const uint32_t *surface, uint32_t why)
{
    uint32_t changed = overlay_one(o, surface, why);
    if (o->next) changed |= CALL(uint32_t (*)(struct overlay *, const uint32_t *, uint32_t), o->next->table[3])(o->next, surface, why);
    return changed;
}
static void overlay_told(void) {}
static uint32_t overlay_whole(void) { return 1; }

static SMALL void overlay_begin(struct overlay *o, void (*draw)(void *, struct canvas *, const struct picture *), void *context)
{
    o->table[0] = OVERLAY_MARK;
    o->calls = o->table; o->draw = draw; o->context = context;
    o->table[2] = o->table[4] = o->table[5] = o->table[6] = (uint32_t)(uintptr_t)overlay_told;
    o->table[3] = (uint32_t)(uintptr_t)overlay_paint;
    o->table[7] = (uint32_t)(uintptr_t)overlay_whole;
}
/* Nothing of the last turns is left in any of the screen's buffers. */
static SMALL bool overlay_clean(const struct overlay *o)
{
    for (unsigned i = 0; i < 4; i++) if (o->old[i][2] > o->old[i][0] && o->old[i][3] > o->old[i][1]) return false;
    return true;
}
/* At most three may share a layer, and the camera stops with an error at the
 * fourth. So all features together take one place: the first one is on the
 * camera's list, the others hang on it. The screen task holds the same lock
 * while it draws. */
static SMALL void overlay_attach(struct overlay *o, bool on)
{
    enum { LAYER = 2, PLACES = 3 };
    if (o->attached == on) return;
    const uint32_t screen = CALL(uint32_t (*)(void), 0xc0523fb0u)(), layers = WORD(screen + 4);
    if (!layers) return;
    uint32_t guard[2];
    CALL(void (*)(void *, uint32_t), 0xc0010298u)(guard, layers + 0x78);
    volatile uint32_t *place = &WORD(layers + 12 * LAYER);
    struct overlay *first = 0;
    for (unsigned i = 0; i < PLACES && !first; i++)
        if (place[i] && WORD(WORD(place[i])) == OVERLAY_MARK) { first = (struct overlay *)(uintptr_t)place[i]; place += i; }
    bool done = false;
    if (on) {
        if (first) { o->next = first->next; first->next = o; done = true; }
    } else if (first == o && o->next) { *place = (uint32_t)(uintptr_t)o->next; o->next = 0; done = true; }
    else if (first != o) {
        for (struct overlay *p = first; p; p = p->next) if (p->next == o) { p->next = o->next; break; }
        o->next = 0; done = true;
    }
    const bool full = WORD(layers + 0x48 + 4 * LAYER) >= PLACES;
    CALL(void (*)(void *, uint32_t), 0xc00102d0u)(guard, 2);
    if (!done) {
        if (on && full) return;
        CALL(void (*)(uint32_t, uint32_t, struct overlay *), on ? 0xc0524440u : 0xc0524468u)(screen, LAYER, o);
    }
    o->attached = on;
    /* The other buffers may hold older icons. c03e03a0 asks for everything to be
     * painted again whenever it puts something on this layer or takes it off. */
    const uint32_t all[3] = {0x101, 0xffffffffu, 0};
    CALL(void (*)(uint32_t, const uint32_t *), 0xc0524520u)(screen, all);
}
static SMALL void overlay_redraw(void)
{
    const uint32_t screen = CALL(uint32_t (*)(void), 0xc0523fb0u)();
    CALL(void (*)(uint32_t, uint32_t), 0xc05244c0u)(screen, 2);
    CALL(void (*)(uint32_t), 0xc05244f8u)(screen);
}
#endif
