/* One row per feature on the fpSup page, its settings on a page of their own.
 *
 * The page is FT_Sub in the page file (build_menu_page.py): the fpSup page once
 * more, with its tabs and rows. The v4 loader fills and serves it from its list
 * of rows. While the page is open that list holds the feature's rows; with MENU,
 * or when the fpSup page opens in any other way, it gets its own back. The page
 * tells of this, and of UP and DOWN in an open list, by writing PH_Choice2 and 5.
 * The loader hands these to the rows of its photo page, which are ours meanwhile.
 *
 * The loader's functions are not in the service table: they are looked for next
 * to page_row() and used only when every instruction is the known one, apart from
 * addresses: the camera moves the loader to memory of its own. With any
 * other loader or page file the settings go to the fpSup page, one row each.
 *
 * Only ROW_TOGGLE and ROW_LIST belong here. OK opens a list of choices on
 * every row but a ROW_JUMP, and a ROW_ACTION has nothing to put in it. */
#ifndef FPL_MENU_H
#define FPL_MENU_H
#include "standalone.h"

enum { MENU_CODE = 67, MENU_CODE_SUM = 0xa0d8c1cf, MENU_PARTS_SUM = 0xa724c0e3 };
/* The 32-feature loader moved the two draw helpers together. Both
 * layouts must match exactly the same instruction signatures. */
enum { MENU_POST = -0x7c, MENU_TAB = 0x3330, MENU_TAB_13 = 0x33c0, SLOT_FROM_TAB = 0x938 };
/* in the loader's state */
enum { MENU_COUNT = 0x4a34, MENU_LIST = 0x4a38, MENU_HOME = 0x4d64, MENU_PAGE = 0x4d68 };
enum { MENU_VARIABLES = 218, MENU_SHOWN = 6, MENU_TITLE_ROW = 5, MENU_TABS = 98, MENU_TABS_END = 126 };    /* in the page file */
#ifndef FPL_MENU_ROWS                   /* a feature with more settings says so before it includes this */
#define FPL_MENU_ROWS 8
#endif
enum { MENU_MOST = FPL_MENU_ROWS, MENU_TEXT = 24 };
enum { TELL_BACK = 0, TELL_OPEN = 1, TELL_UP = 11, TELL_DOWN = 21, TELL_CLOSED = 31, TELLS = 41 };

/* A setting with more than three values: the list shows three and scrolls. */
struct menu_window { const char *choices[3]; uint32_t first, count, open, cursor; };
struct menu {
    const struct service *svc;
    const char *title;
    const struct row *rows;             /* the settings */
    uint32_t count;
    uint32_t tab;
    uint32_t show;                      /* the loader's function, 0 = no pages */
    char *heading, *request;            /* title of the page, name of the page to open */
    uint32_t active, listen;            /* our rows are in the loader's list; the page's word counts */
    uint32_t home_count, home_page, saved[3 * MENU_MOST];
    struct row home, tell[4];
    const char *none[3];
    struct menu_window *window[MENU_MOST];
};

static SMALL uint32_t menu_find(const struct service *svc)
{
    const uint32_t from = (uint32_t)(uintptr_t)svc->page_row;
    if (from & 3) return 0;
    for (uint32_t at = from; at < from + 0x400; at += 4) {
        if (WORD(at) != 0xe92d48f0u || WORD(at + 4) != 0xe28db010u || WORD(at + 8) != 0xe7c1d01fu) continue;
        uint32_t h = 2166136261u;
        for (unsigned i = 0; i < MENU_CODE; i++) {
            uint32_t w = WORD(at + 4 * i);
            if ((i >= 57 && i <= 59) || i == 61) w &= 0xfff0f000u;  /* movw, movt: two names */
            h = (h ^ w) * 16777619u;
        }
        if (h == MENU_CODE_SUM) return at;
    }
    return 0;
}
static SMALL uint32_t menu_sum(uint32_t h, uint32_t at, uint32_t n)
{
    for (; n; n--, at += 4) h = (h ^ WORD(at)) * 16777619u;
    return h;
}
/* The page file is the one with our page: it has a text for the title, FT_TITLE
 * and so on, long enough for any title. */
static SMALL bool menu_file(struct menu *m)
{
    const uint32_t file = WORD((uint32_t)(uintptr_t)m->svc + MENU_HOME);
    if (file < 0xc0000000u || file & 3 || WORD(file) != 0x53345446u || WORD(file + 28) != MENU_VARIABLES || WORD(file + 48) != 8) return false;
    char *const t = (char *)(uintptr_t)file;
    m->request = t + WORD(file + WORD(file + 44) + 28);
    for (uint32_t i = 76, run = 0; i < WORD(file + 4); i++) {
        run = t[i] == '_' ? run + 1 : 0;
        if (run == 23 && t[i - 23] == 'E' && !t[i + 1]) { m->heading = t + i - 30; return true; }
    }
    return false;
}

/* ---- the page ---- */
static SMALL volatile uint32_t *menu_state(const struct menu *m, uint32_t at) { return &WORD((uint32_t)(uintptr_t)m->svc + at); }
static SMALL void menu_post(const struct menu *m, uint32_t variable, uint32_t value)
{
    CALL(void (*)(uint32_t, uint32_t, uint32_t), m->show + MENU_POST)(*menu_state(m, MENU_HOME), variable, value);
}
static SMALL void menu_draw(const struct menu *m)
{
    menu_post(m, MENU_TITLE_ROW, *menu_state(m, MENU_COUNT) > MENU_SHOWN);
    for (uint32_t i = MENU_TABS; i < MENU_TABS_END; i++)
        menu_post(m, i, CALL(uint32_t (*)(const struct service *, uint32_t), m->tab)(m->svc, i));
    for (uint32_t i = 0; i < MENU_SHOWN; i++) CALL(void (*)(const struct service *, uint32_t), m->tab + SLOT_FROM_TAB)(m->svc, i);
}
static SMALL void menu_put(char *to, const char *text)
{
    uint32_t i = 0;
    for (; i < MENU_TEXT - 1 && text[i]; i++) to[i] = text[i];
    to[i] = 0;
}
static SMALL void menu_shut(const struct menu *m)
{
    for (uint32_t i = 0; i < m->count; i++) if (m->window[i]) m->window[i]->open = 0;
}
/* The fpSup page has its rows again. */
static SMALL void menu_back(struct menu *m)
{
    if (!m->active) return;
    m->active = 0;
    menu_shut(m);
    for (uint32_t i = 0; i < 3 * m->count; i++) *menu_state(m, MENU_LIST + 4 * i) = m->saved[i];
    *menu_state(m, MENU_COUNT) = m->home_count;
    *menu_state(m, MENU_PAGE) = m->home_page;
    menu_draw(m);
}
/* OK or Right on the feature's row, on the camera's menu task. */
static SMALL int menu_open(void *arg)
{
    struct menu *m = arg;
    const uint32_t n = *menu_state(m, MENU_COUNT);
    if (m->active || n > 64) return -1;
    m->listen = 0;                      /* these rows are drawn now: not the page's word */
    const int result = CALL(int (*)(const struct service *, const struct row *, uint32_t), m->show)(m->svc, m->tell, 4);
    m->listen = 1;
    if (result != 0) return result;
    m->home_count = n; m->home_page = *menu_state(m, MENU_PAGE);
    for (uint32_t i = 0; i < 3 * m->count; i++) {
        volatile uint32_t *w = menu_state(m, MENU_LIST + 4 * i);
        m->saved[i] = *w;
        *w = i % 3 ? m->saved[i % 3] : (uint32_t)(uintptr_t)(m->rows + i / 3);  /* the rest as in the first row */
    }
    *menu_state(m, MENU_PAGE) = 0;
    *menu_state(m, MENU_COUNT) = m->count;
    m->active = 1;
    menu_put(m->heading, m->title);
    menu_put(m->request, "FT_Sub");
    menu_draw(m);
    return 0;
}
/* The page's word: MENU, or something about the list of the row at `place`. */
static SMALL int menu_told(void *arg, int v)
{
    struct menu *m = arg;
    if (!m->active) return 0;
    if (v == TELL_BACK) { menu_back(m); return 0; }
#ifndef FPL_MENU_FIXED_LISTS
    const uint32_t what = (uint32_t)v - 1, place = what % 10, page = *menu_state(m, MENU_PAGE);
    const uint32_t row = m->count > MENU_SHOWN ? 5 * page + place - 1 : place;
    struct menu_window *w = row < m->count ? m->window[row] : 0;
    if (!w) return 0;
    const uint32_t kind = (uint32_t)v - place;
    if (kind == TELL_OPEN) {
        w->open = 1;
    } else if (kind == TELL_CLOSED) {
        w->open = 0;
    } else if (!w->open) {
        return 0;
    } else if (kind == TELL_UP) {
        if (w->cursor) { w->cursor--; return 0; }
        if (!w->first) return 0;
        w->first--;
    } else {
        if (w->cursor < 2) { w->cursor++; return 0; }
        if (w->first + 3 >= w->count) return 0;
        w->first++;
    }
    m->svc->page_refresh(m->svc, (int)row);
#endif
    return 0;
}
static SMALL int menu_idle(void *arg) { (void)arg; return 0; }
static SMALL int menu_entered(void *arg)        /* the fpSup page opened */
{
    struct menu *m = arg;
    if (m->listen) menu_back(m);
    return 0;
}

/* ---- for the feature ---- */
/* From fpl_entry, after borrow(). Rows and texts stay where they are. */
static SMALL bool menu_draw_matches(uint32_t show, uint32_t tab)
{
    /* Words 20 and 21 hold a relocated address. */
    uint32_t h = menu_sum(2166136261u, show + MENU_POST, 31);
    h = menu_sum(h, tab, 20);
    h = menu_sum(h, tab + 88, 44);
    return menu_sum(h, tab + SLOT_FROM_TAB, 66) == MENU_PARTS_SUM;
}

static SMALL void menu_start(struct menu *m, const struct service *svc, const char *title, const struct row *rows, uint32_t count)
{
    m->svc = svc; m->title = title; m->rows = rows; m->count = count;
    if (!count) return;
    const uint32_t show = count <= MENU_MOST ? menu_find(svc) : 0;
    if (show && menu_draw_matches(show, show + MENU_TAB)) m->tab = show + MENU_TAB;
    else if (show && menu_draw_matches(show, show + MENU_TAB_13)) m->tab = show + MENU_TAB_13;
    else m->tab = 0;
    if (!m->tab || !menu_file(m)) {
        for (uint32_t i = 0; i < count; i++) svc->page_add(svc, rows + i);
        return;
    }
    m->show = show;
    /* The block was cleared by the loader, so only what is not 0. */
    for (uint32_t i = 0; i < 4; i++) {
        struct row *r = m->tell + i;
        r->kind = ROW_LIST; r->n_choices = TELLS; r->title = title; r->choices = m->none;
        r->get = i == 3 ? menu_entered : menu_idle; r->set = menu_told; r->arg = m;
    }
    m->home.kind = ROW_JUMP; m->home.title = title; m->home.open = menu_open; m->home.arg = m;
    svc->page_add(svc, &m->home);
}
/* Draw one setting again, if it is on the screen. Only on the menu task. */
static SMALL void menu_refresh(const struct menu *m, uint32_t row)
{
    const uint32_t n = m->svc->page_count(m->svc);
    for (uint32_t i = 0; i < n; i++)
        if (m->svc->page_row(m->svc, i) == m->rows + row) m->svc->page_refresh(m->svc, (int)i);
}

#ifndef FPL_MENU_FIXED_LISTS
/* For get() of a row with many values, whose choices are those of a window:
 * three neighbours, the current one among them, or what was scrolled to. set(v)
 * means first + v. Before menu_start(), menu_scroll() names the window. */
static SMALL int menu_window(struct menu_window *w, const char *names, uint32_t stride, uint32_t count, uint32_t value)
{
    if (!w->open) {
        uint32_t first = value ? value - 1 : 0;
        if (first > count - 3) first = count - 3;
        w->first = first; w->cursor = value - first; w->count = count;
    }
    for (uint32_t i = 0; i < 3; i++) w->choices[i] = names + (w->first + i) * stride;
    return (int)w->cursor;
}
static inline void menu_scroll(struct menu *m, uint32_t row, struct menu_window *w) { m->window[row] = w; }
#endif
#endif
