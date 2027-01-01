/* The screen where a focus point is chosen shows all 7 x 7 places. Here those stay whose focus
 * frame has room in the photo, at the size chosen just now. Each dot is a part of the page with
 * a place of its own: one that is not to be had is moved off the screen. The camera itself
 * hides the outer rows for 21:9 and the outer columns for 1:1, by making them transparent, for
 * the limits it has there; ours are others, so what we show is made visible again.
 * Asked once a turn of the screen task, after the page was opened or changed and before the
 * next one is drawn (entry.S). Only the dots of a page that is open change, nothing of its file. */
#ifndef CROP_DOTS_H
#define CROP_DOTS_H
enum { DOTS_PART = 4296, DOTS_FIRST = 4422, DOTS = 7, DOTS_STEP = 112, DOTS_DONE = 1u << 31, DOT_PLACE = 0, DOT_OPACITY = 5, DOT_SEEN = 0x3ebd70a4 /* 0.37 as a float */ };

static SMALL uint32_t ui_child(uint32_t node, uint32_t number)
{
    uint32_t count;
    const uint32_t items = ui_list(node + 0x54, 64, &count);
    for (uint32_t i = 0; items && i < count; i++) {
        const uint32_t at = WORD(items + 4 * i);
        if (ui_ram(at, 0x64) && WORD(at + 0x18) == number) return at;
    }
    return 0;
}
static SMALL uint32_t ui_numbers(uint32_t node)              /* the part with place, size and opacity */
{
    uint32_t count;
    const uint32_t items = ui_list(node + 0x40, 16, &count), at = items ? WORD(items) : 0;
    return ui_ram(at, 0x90) && WORD(at + 0x24) == node && WORD(at + 0x14) > DOT_OPACITY ? at : 0;
}
static SMALL void ui_number(uint32_t part, uint32_t which, const uint32_t *v)
{
    CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t *), NUMBER_SET)(part, 1, 0, 0, which, v);
}
/* The camera's steps for the opacity of a dot, which it applies again and again: all as at first. */
static SMALL void dot_visible(uint32_t node)
{
    uint32_t parts, steps;
    const uint32_t part = ui_list(node + 0x40, 16, &parts);
    for (uint32_t i = 0; part && i < parts; i++) {
        const uint32_t p = WORD(part + 4 * i), tracks = ui_ram(p, 0x90) && WORD(p + 0x24) == node ? WORD(p + 0x34) : 0;
        if (!ui_ram(tracks, 0x18) || WORD(tracks + 4) != 0x24 || WORD(tracks + 8) - 1 >= 8 || !ui_ram(WORD(tracks + 0x14), 0x24 * WORD(tracks + 8))) continue;
        for (uint32_t k = 0; k < WORD(tracks + 8); k++) {
            const uint32_t track = WORD(tracks + 0x14) + 0x24 * k, keys = WORD(track + 0x20);
            const uint32_t key = WORD(track + 0x10) == DOT_OPACITY && ui_ram(keys, 0x20) ? ui_list(keys + 0x10, 16, &steps) : 0;
            for (uint32_t n = 0; key && n < steps; n++) if (ui_ram(WORD(key + 4 * n), 0x34)) WORD(WORD(key + 4 * n) + 0x18) = DOT_SEEN;
        }
    }
}
/* A bit for each row, and for each column from bit 7 on. False: a page nobody knows, nothing has changed. */
static SMALL bool dots_put(uint32_t root, uint32_t shown, bool ours)
{
    uint32_t dot[DOTS][DOTS], nodes[DOTS][DOTS];
    const uint32_t all = ui_child(root, DOTS_PART);
    for (uint32_t y = 0; all && y < DOTS; y++) {
        const uint32_t row = ui_child(all, DOTS_FIRST + (DOTS + 1) * y);
        for (uint32_t x = 0; x < DOTS; x++) {
            const uint32_t node = row ? ui_child(row, DOTS_FIRST + (DOTS + 1) * y + 1 + x) : 0;
            nodes[y][x] = node; dot[y][x] = node ? ui_numbers(node) : 0;
            if (!dot[y][x]) return false;
        }
    }
    if (!all) return false;
    for (uint32_t y = 0; y < DOTS; y++) for (uint32_t x = 0; x < DOTS; x++) {
        const bool here = shown >> y & shown >> (DOTS + x) & 1;
        const float place[2] = {here ? (float)(int32_t)(DOTS_STEP * x) : -4096.0f, 0};
        uint32_t v[2];
        __builtin_memcpy(v, place, sizeof v);
        ui_number(dot[y][x], DOT_PLACE, v);
        if (here && ours) dot_visible(nodes[y][x]);
    }
    return true;
}
static SMALL uint32_t dots_wanted(const struct framed *f)
{
    uint32_t area[10], shown = 0;
    int32_t box[4];
    const uint32_t all = CALL(uint32_t (*)(void), 0xc0055120u)();
    CALL(void (*)(uint32_t *, uint32_t, uint32_t, uint32_t), 0xc008abc8u)(area, 0, CALL(uint32_t (*)(uint32_t), 0xc00574f0u)(all), POINT_RATIO);
    const uint32_t *const places = (const uint32_t *)(uintptr_t)area[0], *const size = (const uint32_t *)(uintptr_t)area[1];
    inside_box(f, PICTURE_WIDTH, PICTURE_HEIGHT, box);
    for (unsigned k = 0; k < 2; k++)
        for (uint32_t i = 0; i < DOTS; i++)
            shown |= (uint32_t)(inside_cell(i, (int32_t)places[1 + k], (int32_t)places[3 + k], DOTS, (int32_t)size[k], box[k], box[k] + box[2 + k]) == i) << ((k ? 0 : DOTS) + i);
    return shown;
}
/* True: something has changed, draw it. */
bool fpl_round(void);
bool __attribute__((used)) fpl_round(void)
{
    enum { EVERY = (1u << 2 * DOTS) - 1, OURS = 1u << 2 * DOTS };
    struct state *s = fpl_state();
    const uint32_t app = WORD(UI_APP), page = ui_ram(app, 0x900) ? WORD(app + UI_PAGE) : 0, name = ui_ram(page, 100) ? WORD(page + 8) : 0;
    const uint32_t root = name >= 0xc0000000u && name < 0xc8000000u && same_text("FocusAreaButtonMenu_2_1", (const char *)(uintptr_t)name) ? WORD(page + 12) : 0;
    if (!ui_ram(root, 0x64)) { s->dots = 0; return false; }
    struct framed f;
    const bool any = point_free(s), ours = any || inside_of(s, &f);
    if (!ours && !s->dots) return false;
    const uint32_t key = DOTS_DONE | (ours ? OURS : 0) | (any || !ours ? EVERY : dots_wanted(&f));
    if (key == s->dots || !dots_put(root, key, ours)) return false;
    s->dots = key;
    return true;
}
#endif
