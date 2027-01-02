/* build: -Os -mstackrealign */
/* Camera Info for fp L 3.02: writes a text file with the camera's settings, those of the
 * loaded features and how the last photos were developed, for finding faults.
 * Numbers only, by the camera's own names of them. Left out is what could say whose camera
 * it is, or where and when it was used: see kept(). */
#include "menu.h"

enum { TEXT_BYTES = 32768, PHOTOS = 8, FILES = 100, WORK_SAVE = 1, REPORT = 1 };
/* The camera's settings at work, as words, see crop/module.c. */
enum { AT_WIDTH = 7, AT_HEIGHT = 8, AT_RATIO = 15, AT_FILM = 17, AT_ZOOM = 0x594 / 4, AT_PINCH = 0x5b8 / 4 };
struct photo { uint32_t width, height, raw_width, raw_height, zoom, ratio; uint16_t part[4], margin[4], percent; };
struct state {
    struct worker worker;
    struct menu menu;
    struct row row;
    const char *choices[2];
    char result[24], path[24];
    uint32_t taken;                     /* photos since power-on */
    struct photo photos[PHOTOS];
    char *text;                         /* in the camera's own memory; 0 without */
    uint32_t used;
    uint32_t look[4];                   /* the beginning of a file, to see whether there is one */
    const struct service *svc;
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);
extern void fpl_photo_hook(void);
extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);

/* ---- text ---- */
static SMALL void put(struct state *s, const char *t) { while (*t && s->used < TEXT_BYTES - 1) s->text[s->used++] = *t++; }
static SMALL void line(struct state *s) { put(s, "\r\n"); }
static SMALL uint32_t digits(char *to, uint32_t v)
{
    uint32_t n = 1;
    for (uint32_t k = v; k >= 10; k /= 10) n++;
    for (uint32_t i = n; i--; v /= 10) to[i] = (char)('0' + v % 10);
    to[n] = 0;
    return n;
}
static SMALL void number(struct state *s, int32_t v)
{
    char d[12];
    if (v < 0) put(s, "-");
    digits(d, v < 0 ? 0u - (uint32_t)v : (uint32_t)v);
    put(s, d);
}
static SMALL void named(struct state *s, const char *name, int32_t v) { put(s, name); number(s, v); }
static SMALL void pair(struct state *s, const char *name, uint32_t a, const char *between, uint32_t b)
{
    named(s, name, (int32_t)a); named(s, between, (int32_t)b);
}

/* ---- the camera's settings ---- */
/* Each is an object with its number, functions and, from the compiler, a name. */
enum { ALL_SETTINGS = 0xc31c8e98, FIRST = 8, END = 0x1dc4, NAMED = 0xc0724af8, TABLES = 0xc0730000, TABLES_END = 0xc0760000, PREFIX = 8 };
static const char private[][20] = {
    "Copyright", "Photographer", "File", "ReelNumber", "CameraId", "CustomMode", "WhiteBalanceMem", "LensId", "LensColorShading",
    "DataAddress", "Factory", "Date", "Time", "SummerTime", "Language",
};
static SMALL const char *setting_name(uint32_t at)
{
    static const char prefix[PREFIX + 1] = "MenuItem";
    const uint32_t table = WORD(at + 12);
    if (table < TABLES || table >= TABLES_END || table & 3) return 0;
    const uint32_t type = WORD(table + 4);
    if (type < TABLES - 0x10000 || type >= TABLES_END || type & 3 || WORD(type) != NAMED) return 0;
    const char *const name = (const char *)(uintptr_t)WORD(type + 4);
    if ((uint32_t)(uintptr_t)name < TABLES - 0x10000 || (uint32_t)(uintptr_t)name >= TABLES_END) return 0;
    for (unsigned i = 0; i < PREFIX; i++) if (name[i] != prefix[i]) return 0;
    return name + PREFIX;
}
static SMALL bool kept(const char *name)
{
    for (unsigned i = 0; i < sizeof private / sizeof *private; i++) {
        unsigned k = 0;
        while (private[i][k] && private[i][k] == name[k]) k++;
        if (!private[i][k]) return false;
    }
    return true;
}
/* How a setting is kept, by the store in the function that changes it: 1, 2 or 4 bytes, 8 for
 * a fraction, 0 for anything else, such as a text's address or a rectangle. */
static SMALL uint32_t setting_width(uint32_t table)
{
    enum { TEXT_SET = 0xc00a40e8, LETTER_SET = 0xc0083d78, SIZE_SET = 0xc009b2e8, POINT_SET = 0xc009b278, EXPOSURE_MODE = 0xc009bca0, DISPLAY_MODE = 0xc00ab618 };
    const uint32_t set = WORD(table + 0x2c);
    if (set < 0xc0060000u || set >= 0xc00c0000u || set & 3 || set == TEXT_SET || set == LETTER_SET || set == SIZE_SET || set == POINT_SET) return 0;
    if (set == EXPOSURE_MODE || set == DISPLAY_MODE) return 4;
    for (unsigned i = 1; i < 40; i++) {
        const uint32_t w = WORD(set + 4 * i);
        if (w >> 16 == 0xe92d) break;                           /* push: the next function */
        if ((w >> 16 & 15) == 13) continue;                     /* the stack */
        if ((w & 0xfff00fffu) == 0xe5c00000u) return 1;
        if ((w & 0xfff00fffu) == 0xe1c000b0u) return 2;
        if ((w & 0xfff00fffu) != 0xe5800000u) continue;
        for (unsigned k = 1; k < 4; k++) if ((WORD(set + 4 * (i + k)) & 0xfff00fffu) == 0xe5800004u) return 8;
        return 4;
    }
    return 0;
}
static SMALL void settings_text(struct state *s)
{
    const uint32_t all = WORD(ALL_SETTINGS);
    if (!all) return;
    for (uint32_t at = all + FIRST; at + 16 <= all + END; at += 4) {
        const char *const name = setting_name(at);
        if (!name || !kept(name)) continue;
        const uint32_t table = WORD(at + 12), width = setting_width(table);
        const uint32_t kinds = width ? CALL(uint32_t (*)(uint32_t), WORD(table + 0x1c))(at) : 0;
        if (!kinds) continue;
        /* One value, or one for each mode: then 0xffff means the current one. */
        const uint32_t from = CALL(uint32_t (*)(uint32_t, uint32_t), WORD(table + 0x18))(at, kinds == 1 ? 0 : 0xffff);
        if (from < 0xc0000000u) continue;
        put(s, name);
        named(s, " = ", width == 1 ? (int8_t)BYTE(from) : width == 2 ? (int16_t)(BYTE(from) | BYTE(from + 1) << 8) : (int32_t)WORD(from));
        if (width == 8) named(s, "/", (int32_t)WORD(from + 4));
        line(s);
    }
}

/* ---- the features' settings ---- */
/* A row's value: of a list its text, else On or Off. */
static SMALL void row_text(struct state *s, const struct row *r, const char *before)
{
    put(s, before); put(s, r->title ? r->title : "?");
    if (r->kind == ROW_TOGGLE || r->kind == ROW_LIST) {
        const int v = r->get ? r->get(r->arg) : -1;
        put(s, " = ");
        if (r->kind == ROW_TOGGLE) put(s, v ? "On" : "Off");
        else if (v >= 0 && v < r->n_choices && r->choices && r->choices[v]) put(s, r->choices[v]);
        else number(s, v);
    } else if (r->value) { put(s, " = "); put(s, r->value); }
    line(s);
}
static SMALL bool place_ok(const void *p) { return (uint32_t)(uintptr_t)p >= 0xc0000000u && !((uint32_t)(uintptr_t)p & 3); }
static SMALL void features_text(struct state *s, const struct service *svc)
{
    /* Our own page is open, so the first of the loader's rows are kept in our menu for now. */
    const struct menu *const own = &s->menu;
    const uint32_t n = own->active ? own->home_count : svc->page_count(svc);
    for (uint32_t i = 0; i < n && i < 64; i++) {
        const struct row *const r = !own->active ? svc->page_row(svc, i) :
            (const struct row *)(uintptr_t)(i < own->count ? own->saved[3 * i] : *menu_state(own, MENU_LIST + 12 * i));
        if (!place_ok(r) || r == &s->row || r == &own->home) continue;
        row_text(s, r, "");
        /* A feature of ours keeps its rows behind this one, see menu.h. */
        const struct menu *const m = r->arg;
        if (r->kind != ROW_JUMP || !place_ok(m) || m->svc != svc || m->title != r->title || !place_ok(m->rows) || m->count > 16) continue;
        for (uint32_t k = 0; k < m->count; k++) row_text(s, m->rows + k, "  ");
    }
}

/* ---- photos ---- */
static const uint32_t *photo_settings(void)
{
    const void *const all = CALL(const void *(*)(void), 0xc0021b20u)();
    return CALL(const uint32_t *(*)(const void *), 0xc0021b60u)(all);
}
/* On the camera's development task: only remember. */
void fpl_photo(const uint16_t *request, const uint32_t *job);
void __attribute__((used)) fpl_photo(const uint16_t *request, const uint32_t *job)
{
    struct state *s = fpl_state();
    const uint32_t *const given = (const uint32_t *)(uintptr_t)job[0], *const now = photo_settings();
    struct photo *const p = s->photos + s->taken % PHOTOS;
    p->width = request[22]; p->height = request[23]; p->percent = request[48];
    for (unsigned i = 0; i < 4; i++) p->part[i] = request[35 + i];
    p->raw_width = given ? given[0] : 0; p->raw_height = given ? given[1] : 0;
    p->margin[0] = (uint16_t)(given ? given[6] : 0); p->margin[1] = (uint16_t)(given ? given[7] : 0);
    p->margin[2] = (uint16_t)job[28]; p->margin[3] = (uint16_t)job[29];
    p->zoom = now ? now[AT_ZOOM] : 0; p->ratio = now ? now[AT_RATIO] : 0;
    s->taken++;
}
static SMALL void photos_text(struct state *s)
{
    const uint32_t end = s->taken;
    named(s, "Since power-on: ", (int32_t)end); line(s);
    for (uint32_t i = end > PHOTOS ? end - PHOTOS : 0; i < end; i++) {
        const struct photo *const p = s->photos + i % PHOTOS;
        const uint32_t across = (uint32_t)(p->part[0] - p->margin[2]), down = (uint32_t)(p->part[1] - p->margin[3]);
        named(s, "Photo ", (int32_t)i + 1);
        pair(s, ": ", p->width, "x", p->height); pair(s, " from ", across, "x", down); pair(s, " at ", p->part[2], ",", p->part[3]);
        pair(s, " of ", p->raw_width, "x", p->raw_height); pair(s, ", left out ", p->margin[0], ",", p->margin[1]);
        named(s, ", ratio ", (int32_t)p->ratio); named(s, ", zoom ", (int32_t)p->zoom); named(s, ", percent ", p->percent);
        /* Width against height, in thousandths: 1000 is a photo with square pixels. */
        if (across && down && p->width && p->height) named(s, ", shape ", (int32_t)((p->width * 1000u / across) * 1000u / (p->height * 1000u / down ? p->height * 1000u / down : 1)));
        line(s);
    }
}

/* ---- the file ---- */
static SMALL void report(struct state *s, const struct service *svc)
{
    s->used = 0;
    named(s, "Camera Info ", REPORT); put(s, " for Sigma fp L 3.02"); line(s);
    put(s, "Numbers of settings, as the camera keeps them. No names, serial numbers, dates, places or pictures."); line(s);
    line(s); put(s, "[Features]"); line(s);
    features_text(s, svc);
    line(s); put(s, "[Photos]"); line(s);
    photos_text(s);
    const uint32_t *const now = photo_settings();
    if (now) {
        line(s); put(s, "[At work]"); line(s);
        pair(s, "Photo size = ", now[AT_WIDTH], "x", now[AT_HEIGHT]); line(s);
        named(s, "Ratio = ", (int32_t)now[AT_RATIO]); line(s);
        named(s, "Film = ", (int32_t)now[AT_FILM]); line(s);
        pair(s, "Zoom = ", now[AT_ZOOM], "/", now[AT_ZOOM + 1]); line(s);
        pair(s, "Zoom while changing = ", now[AT_PINCH], "/", now[AT_PINCH + 1]); line(s);
    }
    line(s); put(s, "[Camera settings]"); line(s);
    settings_text(s);
}
static SMALL void say(struct state *s, const char *t) { menu_put(s->result, t); }
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    if (!(jobs & WORK_SAVE)) return;
    static const char start[] = "\\fpSup\\INFO";
    for (uint32_t i = 0; i < FILES; i++) {
        uint32_t n = 0;
        for (; start[n]; n++) s->path[n] = start[n];
        n += digits(s->path + n, i);
        const char end[4] = {'.', 'T', 'X', 'T'};
        for (unsigned k = 0; k < 4; k++) s->path[n++] = end[k];
        s->path[n] = 0;
        if (card_file(&s->worker, s->path, s->look, sizeof s->look, false)) continue;   /* there is one */
        const bool ok = card_file(&s->worker, s->path, s->text, s->used, true);
        say(s, ok ? s->path + sizeof "\\fpSup\\" - 1 : "Card Error");
        break;
    }
    __atomic_store_n(&s->used, 0, __ATOMIC_RELEASE);
}

/* ---- menu ---- */
static int info_get(void *arg) { (void)arg; return 0; }
static int info_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    if (v == 0) return 0;
    if (!s->text) { say(s, "No Memory"); return 0; }
    if (__atomic_load_n(&s->used, __ATOMIC_ACQUIRE)) return 0;      /* one is being written */
    report(s, s->svc);
    say(s, "Saving");
    request(&s->worker, WORK_SAVE);
    return 0;
}

/* ---- start ---- */
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t photo[2] = {0xe3a02001u, 0xe1c426beu};
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    s->svc = svc;
    svc->borrow(svc, block, block + whole);             /* menu texts */
    s->text = spare(TEXT_BYTES);
    fpl_set_state(s);
    flush();
    if (!jump(svc, 0xc0427bc4u, photo, (void *)(uintptr_t)fpl_photo_hook)) return 0;
    say(s, "Not Saved");
    s->choices[0] = s->result; s->choices[1] = "Save Now";
    s->row = (struct row){.kind = ROW_LIST, .n_choices = 2, .title = "Report", .get = info_get, .set = info_set, .choices = s->choices, .arg = s};
    menu_start(&s->menu, svc, "Camera Info", &s->row, 1);
    return 0;
}
