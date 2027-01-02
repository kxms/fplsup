/* After power-on the camera shows its live view before this file is loaded: bars and grid
 * are where the stock ratio wants them, and the page was read with the stock name and the
 * histogram in its stock place. All of this is worked out once and then kept. To read the
 * page again takes 1.4 s and another page in between, so the open one is changed:
 * - Bars, lines and grid as c02f0390 does when the number of the ratio changes. A crop has
 *   the number of the ratio it replaces, so by itself the camera sees no change.
 * - The name: the camera is told to show another ratio and then this one again, the way its
 *   own display does it (c0590078: a message to the screen task, no setting is touched).
 * - The histogram, by the screen task when it looks up that name's picture: with the
 *   camera's own call for a number of a page (c05d26c0), which also works out the shape
 *   that is drawn. */
enum { UI_APP = 0xc37b6b10, UI_PAGE = 0x84c, SHOW_VALUE = 0xc0590078, SETTINGS_LOCK = 0xc3075194 + 0x54, FRAMES_OFF = 0xc3427234 + 0x1c,
       RATIO_NAME = 0xc2dffce8 /* "ST_AspectRatio" */, NUMBER_PLACE = 0xc05d18b9, NUMBER_KIND = 0xc05d18c9, NUMBER_SET = 0xc05d26c1 };
enum { LATE_NOT, LATE_ASKED, LATE_NAME, LATE_BOTH };

static SMALL uint32_t grid_of(const struct state *s);
static SMALL void bars_again(struct state *s)
{
    if (photo_settings()[AT_FILM] || *(volatile uint8_t *)(uintptr_t)FRAMES_OFF) return;
    uint32_t guard[2];
    CALL(void (*)(void *, uint32_t), 0xc0010298u)(guard, SETTINGS_LOCK);        /* the camera holds it here too, c0021b70 */
    s->grid = grid_of(s);
    for (uint32_t i = 5; i <= 6; i++)                                           /* colours of the bars and the lines */
        CALL(void (*)(uint32_t), 0xc02fb868u)(CALL(uint32_t (*)(uint32_t), 0xc02fb698u)(i));
    CALL(void (*)(uint32_t), 0xc02f2fa8u)(CALL(uint32_t (*)(void), 0xc02fd818u)());
    CALL(void (*)(uint32_t), 0xc02f4308u)(CALL(uint32_t (*)(void), 0xc0304678u)());     /* grid */
    CALL(void (*)(void *, uint32_t), 0xc00102d0u)(guard, 2);
}

/* The page's own first ratio, 21:9, is never unpacked again while the page is open. The crop
 * in its place gets a picture this camera has no use for: sizes of 24 megapixels, as in numbers.h. */
static const struct { char name[24]; uint32_t picture, stock; } spares[2] = {
    {"font_S_imageSize_2000", 0xc13ca424u, 0xc12f7fd8u}, {"font_S_imageSize_1688", 0xc13c61e8u, 0xc1252234u},
};
static uint32_t ui_list(uint32_t at, uint32_t most, uint32_t *count)        /* count, room, ..., items */
{
    const uint32_t n = WORD(at), items = WORD(at + 12);
    *count = n;
    return n && n <= most && n <= WORD(at + 4) && ui_ram(items, 4 * n) ? items : 0;
}
static bool low_wanted(const struct state *s)
{
    const uint32_t ratio = photo_settings()[AT_RATIO];
    return ratio && (ratio == ratio_at(s->settings.xpan) || (ratio == RATIO_WIDE && ratio != ratio_at(tele_place(s)))) && !(s->settings.view & VIEW_HIGH);
}

/* Box, lines and frame of the histogram have consecutive numbers in the page. */
static SMALL bool low_find(uint32_t root, uint32_t first, uint32_t node[3])
{
    struct { uint32_t items, count, at; } way[24];
    unsigned depth = 0, seen = 0, found = 0;
    for (uint32_t at = root;;) {
        const uint32_t which = WORD(at + 0x18) - first;
        if (which < 3) { node[which] = at; found |= 1u << which; }
        if (found == 7) return true;
        uint32_t count;
        const uint32_t items = ui_list(at + 0x54, 1024, &count);
        if (items) {
            if (depth == 24) return false;
            way[depth].items = items; way[depth].count = count; way[depth++].at = 0;
        } else if (count) return false;
        while (depth && way[depth - 1].at == way[depth - 1].count) depth--;
        if (!depth || ++seen > 4096) return false;
        at = WORD(way[depth - 1].items + 4 * way[depth - 1].at++);
        if (!ui_ram(at, 0x64) || WORD(at) != WORD(root)) return false;
    }
}
/* A number of the histogram as a float: where it goes. */
static SMALL bool low_number(uint32_t *v)
{
    static const uint16_t to[][2] = {{852, 682}, {762, 682}, {177, 561}, {255, 561}, {166, 336}, {256, 336}, {110, 58}, {82, 41}, {55, 27}, {28, 13}, {252, 332}};
    for (unsigned i = 0; i < sizeof to / sizeof *to; i++)
        if (*v == __builtin_bswap32(page_number(to[i][0]))) { *v = __builtin_bswap32(page_number(to[i][1])); return true; }
    return false;
}
/* Box, lines or frame: the numbers of each part, and the steps between histogram and
 * waveform. How many there are to change, or were changed; 0 if one was refused. */
static SMALL uint32_t low_node(uint32_t node, bool write)
{
    uint32_t parts, found = 0;
    const uint32_t part = ui_list(node + 0x40, 16, &parts);
    for (uint32_t i = 0; part && i < parts; i++) {
        const uint32_t p = WORD(part + 4 * i);
        if (!ui_ram(p, 0x90) || WORD(p + 0x24) != node) return 0;
        const uint32_t tracks = WORD(p + 0x34);
        if (ui_ram(tracks, 0x18) && WORD(tracks + 4) == 0x24 && WORD(tracks + 8) - 1 < 8 && ui_ram(WORD(tracks + 0x14), 0x24 * WORD(tracks + 8))) {
            for (uint32_t t = 0; t < WORD(tracks + 8); t++) {
                const uint32_t keys = WORD(WORD(tracks + 0x14) + 0x24 * t + 0x20);
                uint32_t steps;
                if (!ui_ram(keys, 0x20)) return 0;
                const uint32_t key = ui_list(keys + 0x10, 16, &steps);
                for (uint32_t k = 0; key && k < steps; k++) {
                    const uint32_t at = WORD(key + 4 * k) + 0x18;
                    if (!ui_ram(at - 0x18, 0x34)) return 0;
                    uint32_t v = WORD(at);
                    if (low_number(&v)) { found++; if (write) WORD(at) = v; }
                }
            }
            continue;
        }
        for (uint32_t k = 0; k < WORD(p + 0x14) && k < 24; k++) {
            const uint32_t kind = CALL(uint32_t (*)(uint32_t, uint32_t), NUMBER_KIND)(p, k), at = CALL(uint32_t (*)(uint32_t, uint32_t), NUMBER_PLACE)(p, k);
            if ((kind != 5 && kind != 6) || !ui_ram(at, 32)) continue;      /* a rectangle; a place or a size */
            uint32_t v[4], changed = 0;
            for (unsigned n = 0; n < (kind == 5 ? 4 : 2); n++) { v[n] = WORD(at + 4 * n); changed += low_number(v + n); }
            found += changed;
            if (write && changed && CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, const uint32_t *), NUMBER_SET)(p, 1, 0, 0, k, v)) return 0;
        }
    }
    return found;
}
/* The drawing code asks for the curve's place once and keeps it, until the camera starts the
 * curve afresh (c059ee58, as after a photo): that wipes the old one and asks again. It has one
 * curve for each kind of view, made when first used. */
static SMALL void curve_again(void)
{
    enum { CURVES = 0xc37b7430 + 0x38, CURVE_BYTES = 0x2c, CURVE_KIND = 0xc2e07d14, CURVE_AGAIN = 0xc059ee58 };
    for (uint32_t at = CURVES; at < CURVES + 4 * CURVE_BYTES; at += CURVE_BYTES)
        if (WORD(at) == CURVE_KIND) CALL(void (*)(uint32_t), CURVE_AGAIN)(at);
}
static SMALL bool low_now(struct state *s)                  /* screen task only */
{
    static const uint16_t first[PAGES] = {9260, 9243};
    const uint32_t app = WORD(UI_APP), page = ui_ram(app, 0x900) ? WORD(app + UI_PAGE) : 0;
    uint32_t node[3];
    if (!ui_ram(page, 100) || !ui_ram(WORD(page + 12), 0x64) || !WORD(page + 8) || !low_wanted(s)) return false;
    for (unsigned n = 0; n < PAGES; n++) {
        if (!same_text(pages[n].name, (const char *)(uintptr_t)WORD(page + 8))) continue;
        if (s->low[n] || !low_find(WORD(page + 12), first[n], node) ||
            low_node(node[0], false) + low_node(node[1], false) + low_node(node[2], false) != pages[n].count) return false;        /* as many as in the page's file */
        for (unsigned i = 0; i < 3; i++) low_node(node[i], true);
        page_place(pages + n, true);
        curve_again();
        s->low[n] = 1;
        return true;
    }
    return false;
}

static const char *late_name(struct state *s, const char *name)             /* c05dc068, screen task */
{
    if (!name || (name[0] != 'M' && name[0] != 'L')) return name;
    const char *const aspect = "_aspect_";
    for (unsigned i = 0; aspect[i]; i++) if (name[1 + i] != aspect[i]) return name;
    if (__atomic_load_n(&s->late, __ATOMIC_ACQUIRE) == LATE_ASKED) __atomic_store_n(&s->late, low_now(s) ? LATE_BOTH : LATE_NAME, __ATOMIC_RELEASE);
    return name[9] == '1' && !name[10] && (s->settings.xpan == 1 || tele_place(s) == 1) ? spares[name[0] == 'L'].name : name;
}

static uint32_t ratio_shown(uint32_t ratio)                 /* the display has numbers of its own, those of slots[] */
{
    for (unsigned i = 0; i < SLOTS; i++) if (slots[i].ratio == ratio) return slots[i].place;
    return 2;                                               /* 3:2 */
}
/* The worker, once, after the settings. Of several values for one name the camera shows only
 * the last (its table c0560058), so each has to be on the screen before the next is sent. */
static SMALL void late_show(struct state *s)
{
    const uint32_t *const now = photo_settings();
    void (*const show)(uint32_t, uint32_t, uint32_t) = CALL(void (*)(uint32_t, uint32_t, uint32_t), SHOW_VALUE);
    for (unsigned i = 0; i < 10; i++) {
        const uint32_t is = now[AT_RATIO];
        if (now[AT_FILM] || !is || is == RATIO_FULL || !(low_wanted(s) || is == ratio_at(s->settings.xpan) || is == ratio_at(tele_place(s)))) break;
        __atomic_store_n(&s->late, LATE_ASKED, __ATOMIC_RELEASE);
        show(0, RATIO_NAME, ratio_shown(RATIO_FULL));
        for (unsigned k = 0; k < 30 && __atomic_load_n(&s->late, __ATOMIC_ACQUIRE) == LATE_ASKED; k++) pause_ms(10);
        show(0, RATIO_NAME, ratio_shown(now[AT_RATIO]));    /* the user may have changed it meanwhile */
        if (__atomic_load_n(&s->late, __ATOMIC_ACQUIRE) != LATE_ASKED) break;       /* else no live view yet, or a menu */
        pause_ms(150);
    }
    __atomic_store_n(&s->late, LATE_NOT, __ATOMIC_RELEASE);
}
