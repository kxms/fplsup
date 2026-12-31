/* The camera's frame around a detected eye, as in Panasonic cameras: the face in a
 * box and two lines that cross at the eye. Drawn with the camera's own frame
 * hardware, on two slots it does not use. */
#ifndef FPL_CROSSHAIR_H
#define FPL_CROSSHAIR_H
#include "mf_faces.h"

struct cross { volatile uint32_t on, layer[2]; };       /* layers that show the lines */
extern void fpl_set_cross(struct cross *);
extern struct cross *fpl_cross(void);

/* Function entries replaced by a jump; the first two instructions move along. */
static const uint32_t draw_entry[2] = {0xe92d4ff0u, 0xe24dd020u};
static const uint32_t erase_entry[2] = {0xe92d4030u, 0xe24dd008u};
static const uint32_t layer_entry[2] = {0xe92d4070u, 0xe24dd008u};
enum { DRAW_ENTRY = 0xc02f3760, ERASE_ENTRY = 0xc02fdc30, LAYER_ENTRY = 0xc02fdf08 };
extern void fpl_draw_original(uint32_t, uint32_t, const int32_t *, const uint32_t *, uint32_t);
extern void fpl_erase_hook(void);
extern void fpl_layer_hook(void);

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
    struct cross *s = fpl_cross();
    for (unsigned i = 0; i < 2; i++) {
        if (!layer || s->layer[i] != layer) continue;
        s->layer[i] = 0;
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
    struct cross *s = fpl_cross();
    if (drawer != FRAME_DRAWER || index) { fpl_draw_original(drawer, index, box, img, show); return; }
    const uint32_t shared = WORD(drawer + 0x18), chosen = WORD(shared + 4);
    const int32_t *face = (const int32_t *)(uintptr_t)(shared + 0xc);
    int32_t x = 0, y = 0;
    bool cross = s->on && WORD(shared + 0x470) == 2 && (chosen == 1 || chosen == 2) &&
        box == face + 13 * chosen && *img && !magnified();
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
        if (s->layer[i] && (!cross || s->layer[i] != layer)) fpl_eye_hide(s->layer[i]);
        if (!cross || (kind != FRAME_KIND_A && kind != FRAME_KIND_B) || !WORD(layer + 0x40)) continue;
        const uint32_t wide = WORD(layer + 0x10), q = (wide << 7) / *img, thick = wide >= 0x500 ? 3 : 2;
        const uint32_t left = q * (uint32_t)face[0] >> 7, top = q * (uint32_t)face[1] >> 7;
        const uint32_t w = q * (uint32_t)face[2] >> 7, h = q * (uint32_t)face[3] >> 7;
        if (w < 24 || h < 24) { fpl_eye_hide(s->layer[i]); continue; }
        /* Ends stay clear of the box, the lines clear of its edges. */
        uint32_t dx = q * (uint32_t)x >> 7, dy = q * (uint32_t)y >> 7;
        dx = dx < 6 ? 6 : dx > w - 9 ? w - 9 : dx; dy = dy < 6 ? 6 : dy > h - 9 ? h - 9 : dy;
        const uint32_t line[2][4] = {{left + 4, top + dy, w - 8, thick}, {left + dx, top + 4, thick, h - 8}};
        s->layer[i] = layer;
        for (unsigned v = 0; v < 2; v++) {
            uint32_t copy[7];
            line_slot(copy, layer, v);
            CALL(void (*)(void *, const uint32_t *, int), 0xc02f2a00u)(copy, line[v], BYTE(WORD(layer + 0x40) + 0x16));
        }
    }
    CALL(void (*)(void *, uint32_t), 0xc00102d0u)(guard, 2);
}
/* Hiding first, so lines can never outlive their layer. */
static bool crosshair_start(const struct service *svc)
{
    return jump(svc, ERASE_ENTRY, erase_entry, (void *)(uintptr_t)fpl_erase_hook) &&
        jump(svc, LAYER_ENTRY, layer_entry, (void *)(uintptr_t)fpl_layer_hook) &&
        jump(svc, DRAW_ENTRY, draw_entry, (void *)(uintptr_t)eye_draw);
}

#endif
