/* Focus point, faces, live view page and phase readings of fp L 3.02, for
 * features that help with manual focus. Everything here only reads what the
 * camera keeps anyway, except face_unlock() and face_ask().
 *
 * In live view the sensor delivers phase differences in up to 7 columns and 31
 * rows. They need no lens data, so they are there for adapted lenses too. */
#ifndef FPL_FOCUS_H
#define FPL_FOCUS_H
#include "standalone.h"
#include "confirm.h"

enum { FOCUS_MF = 2 };
enum { PHASE_DATA = 0xc320562c, PHASE_SENSOR = 0xc31fff34, PHASE_SENSOR_READY = 0xc31fff78 };
enum { PHASE_CELLS = 217, PHASE_ZERO = 0x2a0 /* reading of a sharp picture is -PHASE_ZERO */, PHASE_SURE = 50 };
enum { PHASE_ONE = 64 /* one pixel of difference */ };
enum { GUI = 0xc37b6b10, READOUT = 0xc343b860 };

struct focus_rect { uint32_t x, y, w, h; };     /* in 1/65536 of the picture */
struct phase { uint32_t cell[PHASE_CELLS]; };   /* as the sensor sends them */
struct focus_reading {
    int32_t shift;                      /* in 1/64 pixel; 0 = sharp, the sign tells front from back */
    uint32_t used, seen;                /* readings that count, readings in the rectangle */
};

static SMALL uint32_t focus_settings(void)
{
    return CALL(uint32_t (*)(uint32_t), 0xc0203d60u)(CALL(uint32_t (*)(void), 0xc0203b70u)());
}
static SMALL uint32_t focus_mode(void) { return WORD(focus_settings() + 0x1bc); }

/* The focus point the user chose, as the camera hands it to its autofocus. */
static SMALL bool focus_point(struct focus_rect *r)
{
    const uint32_t at = focus_settings() + 0xc0, w = WORD(at), h = WORD(at + 4);
    const uint32_t x0 = WORD(at + 8), y0 = WORD(at + 12), x1 = WORD(at + 16), y1 = WORD(at + 20);
    if (!w || !h || w > 16384 || h > 16384 || x0 >= x1 || y0 >= y1 || x1 > w || y1 > h) return false;
    r->x = (x0 << 16) / w; r->w = ((x1 - x0) << 16) / w;
    r->y = (y0 << 16) / h; r->h = ((y1 - y0) << 16) / h;
    return true;
}
/* Stills live view is on the screen: no menu, no playback, no change of page. The
 * word at 0x14 says no more than that the camera handles some event just now, as it
 * does whenever a number on the screen changes: a turn of the focus ring sets it. */
static SMALL bool live_view(void)
{
    static const char name[] = "LV_STILL";
    const uint32_t app = WORD(GUI), page = app ? WORD(app + 0x84c) : 0;
    if (!page || page != WORD(app + 0x850) || WORD(page + 4) != app) return false;
    const uint32_t text = WORD(page + 8);
    if (text < 0xc0000000u) return false;
    for (unsigned i = 0; i < sizeof name - 1; i++) if (BYTE(text + i) != (uint8_t)name[i]) return false;
    return true;
}
/* The settings block all tasks read. */
static SMALL uint32_t model(void) { return CALL(uint32_t (*)(uint32_t), 0xc0021b60u)(CALL(uint32_t (*)(void), 0xc0021b20u)()); }
/* The enlarged view, as c04a2d80 announces it, and which part of the picture it shows. */
static SMALL bool magnified(void) { return WORD(model() + 0x58c) != 0; }
static SMALL bool magnified_part(struct focus_rect *r)
{
    const uint32_t at = model() + 0x59c, w = WORD(at), h = WORD(at + 4), x = WORD(at + 8), y = WORD(at + 12), pw = WORD(at + 16), ph = WORD(at + 20);
    if (!w || !h || w > 16384 || h > 16384 || !pw || !ph || x + pw > w || y + ph > h) return false;
    r->x = (x << 16) / w; r->w = (pw << 16) / w; r->y = (y << 16) / h; r->h = (ph << 16) / h;
    return true;
}

/* ---- faces ----
 * What the camera's own frame on the screen is drawn from (c04a2e70 reads it
 * too, to enlarge the eye). */
enum face { FACE_NONE, FACE_FACE, FACE_EYE };
enum { FACES_STATE = 0xc37cc898, FACES_RUN = 1, FACE_FRAMES = 0xc3436998 /* how many the camera shows now */ };
static SMALL bool faces_run(void) { return WORD(FACES_STATE) == FACES_RUN; }
static SMALL uint32_t faces_block(void) { return CALL(uint32_t (*)(uint32_t), 0xc0017ac8u)(CALL(uint32_t (*)(void), 0xc00178d8u)()); }
/* One of its boxes. The camera scales both ways by the width (c02f3760, c04a2e70):
 * the picture is the upper two thirds of a square, whatever the height beside it says. */
static SMALL bool face_place(uint32_t block, uint32_t from, struct focus_rect *r)
{
    const uint32_t wide = WORD(block + 0x590), high = wide * 682 / 1024;
    const uint32_t x = WORD(from), w = WORD(from + 8), h = WORD(from + 12);
    if (!wide || !high || wide > 16384 || high > 16384) return false;
    uint32_t box[4] = {x, WORD(from + 4), w, h};
    CALL(void (*)(uint32_t *), 0xc04a30c8u)(box);       /* a live picture of 16:9 has bars above and below */
    const uint32_t y = box[1];
    if (!w || !h || w > wide || h > high || x > wide - w || y > high - h) return false;
    r->x = (x << 16) / wide; r->w = (w << 16) / wide; r->y = (y << 16) / high; r->h = (h << 16) / high;
    return true;
}
static SMALL enum face face_box(struct focus_rect *r)
{
    /* What was found last stays there when the detector ends (see mf_faces.h). */
    if (focus_mode() == FOCUS_MF && !faces_run()) return FACE_NONE;
    const uint32_t at = faces_block(), chosen = WORD(at + 0x27c);
    if (!BYTE(at + 0x280) || chosen > 2 || !face_place(at, at + 0x284 + 0x34 * chosen, r)) return FACE_NONE;
    return chosen ? FACE_EYE : FACE_FACE;
}
/* c009fba8 answers "Face/Eye Detection: off" whenever the focus mode is manual.
 * Without that test the user's own setting counts there too. Several features
 * may want this; the first one does it. */
/* The camera works a setting out once and keeps the answer until something it depends
 * on changes. Switched on in manual focus, that answer was "off", from before this was
 * loaded, and stayed until a menu was opened. So the mark "still right" is taken away,
 * as c0077dfc does it; the next one to ask gets it worked out again. */
static SMALL void face_forget(void)
{
    enum { TO_FACE = 0xe4, KEPT = 5 };
    const uint32_t kind = CALL(uint32_t (*)(void), 0xc0055120u)(), all = WORD(kind), table = WORD(all + 4);
    BYTE(CALL(uint32_t (*)(uint32_t), WORD(table + TO_FACE))(all) + KEPT) = 0;
}
static SMALL void face_unlock(const struct service *svc)
{
    static const uint32_t at = 0xc009fc20, stock = 0x1a000002, always = 0xea000002;
    if (WORD(at) != always) {
        if (svc->claim(svc, at, 4, &stock, EXCLUSIVE) != 0) return;
        WORD(at) = always;
        flush();
    }
    face_forget();
}
/* A camera that was started with manual focus has "off" in its settings block
 * until something is changed there, and some menus bring that "off" back. Hands it
 * the real value, the way c022a198 changes a value. */
enum { MODEL_WORDS = 0x5e4 / 4, FACE_SETTING = 0xe8 / 4 };
static SMALL uint32_t face_wanted(void) { return CALL(uint32_t (*)(uint32_t), 0xc00577b8u)(CALL(uint32_t (*)(void), 0xc0055120u)()); }
static SMALL void face_publish(uint32_t value)
{
    uint32_t room[MODEL_WORDS];         /* fits on the task's stack of 8 KB, as it does where the camera makes one (c04a2d80) */
    const uint32_t from = model();
    for (unsigned i = 0; i < MODEL_WORDS; i++) room[i] = WORD(from + 4 * i);
    room[FACE_SETTING] = value;
    CALL(void (*)(uint32_t, const uint32_t *), 0xc0021b70u)(CALL(uint32_t (*)(void), 0xc0021b20u)(), room);
}
static SMALL void face_ask(uint32_t *last)
{
    enum { AGAIN_US = 500000 };         /* as often as needed, but never a race with somebody else */
    const uint32_t now = microseconds(), want = face_wanted();
    if ((*last && now - *last <= AGAIN_US) || want < 1 || want > 2 || WORD(model() + 4 * FACE_SETTING) == want) return;
    face_publish(want);
    *last = now | 1;
}
static inline void pause_ms(uint32_t ms) { CALL(void (*)(uint32_t), 0xc03707f0u)(ms); }

/* All readings of the newest frame. No real frame has the same ones as the
 * frame before, so the same again means that no new one has come. */
enum { PHASE_NONE, PHASE_SAME, PHASE_NEW };
static SMALL uint32_t phase_read(struct phase *p)
{
    if (!(WORD(PHASE_SENSOR_READY) & 1)) return PHASE_NONE;     /* this sensor or mode has none */
    const uint32_t from = CALL(uint32_t (*)(uint32_t), 0xc0316d70u)(PHASE_SENSOR);
    if (!from) return PHASE_NONE;
    uint32_t change = 0;
    for (unsigned i = 0; i < PHASE_CELLS; i++) {
        const uint32_t c = WORD(from + 4 * i);
        change |= c ^ p->cell[i]; p->cell[i] = c;
    }
    return change ? PHASE_NEW : PHASE_SAME;
}
/* One reading, as c027fdd8 takes it apart, but with the sharp picture at 0 and
 * without the lens's direction, which may be unknown. Negative with no whole
 * pixel is a small negative one; the camera would take 256 pixels off. */
static SMALL int32_t phase_shift(uint32_t cell)
{
    const int32_t fine = (int32_t)(cell >> 20 & 7) * 8, whole = (int32_t)(cell >> 23 & 255);
    return (cell >> 31 ? -(fine + (whole ? 256 - whole : 0) * PHASE_ONE) : fine + whole * PHASE_ONE) + PHASE_ZERO;
}
static SMALL int32_t phase_sure(uint32_t cell)
{
    const uint32_t gap = 7 - (cell & 15), part = gap ? gap : 1, a = (cell >> 4 & 255) * 256, b = cell >> 12 & 255;
    const int32_t each = (int32_t)(a / part), good = each ? (each - (int32_t)b * 32) * 256 / each : (1 - (int32_t)b * 32) * 256;
    return good < 0 || (a <= part * part / 2 && !b) ? 0 : good;
}
/* Where the fields that give one reading each lie, in 1/65536 of the picture. A
 * field is large: an eighth of the picture wide and a thirtieth high. */
struct phase_map { int32_t x, y, w, h; uint32_t columns, rows; };
static SMALL bool phase_where(struct phase_map *m)
{
    const uint32_t mode = CALL(uint32_t (*)(void), 0xc032c7c0u)();
    uint32_t grid[5];                   /* left, half width, top, rows, height of a row */
    CALL(uint32_t (*)(uint32_t, uint32_t *, uint32_t), 0xc0316b60u)(PHASE_SENSOR, grid, mode);
    const uint32_t columns = CALL(uint32_t (*)(uint32_t), 0xc0284f90u)(PHASE_DATA), rows = grid[3];
    int32_t w = (int32_t)CALL(uint32_t (*)(uint32_t), 0xc032d078u)(mode), h = (int32_t)CALL(uint32_t (*)(uint32_t), 0xc032d0a8u)(mode);
    const uint32_t policy = CALL(uint32_t (*)(void), 0xc02a7670u)();
    const uint32_t frame = CALL(uint32_t (*)(uint32_t), 0xc0228d78u)(CALL(uint32_t (*)(void), 0xc0227fd0u)());
    const uint32_t times = CALL(uint32_t (*)(uint32_t, uint32_t, uint32_t), WORD(WORD(policy) + 0x10))(policy, frame, mode);
    if (!rows || !columns || rows * columns > PHASE_CELLS || times > 16 || grid[1] > 16384) return false;
    const uint32_t wide = 2 * grid[1] * times;
    int32_t left = (int32_t)grid[0], top = (int32_t)grid[2];
    if (magnified()) {
        /* Only a part of the sensor is read then. c031edf8 finds a place in the
         * picture on it so: margins, half of what is left out, and where that
         * part begins, which c031f8bc keeps in READOUT. */
        const uint32_t about = CALL(uint32_t (*)(void), 0xc0326138u)(), list = WORD(about + 0x128), count = WORD(about + 0x12c);
        uint32_t e = 0;
        for (uint32_t i = 0; i < count && i < 100 && !e; i++) if (WORD(list + 0x5c * i) == mode) e = list + 0x5c * i;
        if (!e || !BYTE(READOUT + 0x1c)) return false;
        const uint32_t about_mode = CALL(uint32_t (*)(uint32_t, uint32_t), 0xc0325140u)(CALL(uint32_t (*)(uint32_t), 0xc0326e20u)(0), mode);
        const int32_t mx = (int32_t)WORD(about_mode + 0x34), my = (int32_t)WORD(about_mode + 0x38);
        w = (int32_t)WORD(e + 4); h = (int32_t)WORD(e + 8);
        left += (int32_t)((WORD(e + 4) - WORD(e + 12)) >> 2 << 1) + (int32_t)WORD(READOUT + 0x10) - mx;
        top += (int32_t)((WORD(e + 8) - WORD(e + 16)) >> 2 << 1) + (int32_t)WORD(READOUT + 0x14) - my;
        w -= 2 * mx; h -= 2 * my;
    }
    if (w < 64 || h < 64 || w > 16384 || h > 16384 || left < -16384 || left > w || top < -16384 || top > h || !wide || wide > 16384 || grid[4] > 4096) return false;
    m->columns = columns; m->rows = rows;
    m->x = left * 65536 / w; m->w = (int32_t)((wide << 16) / columns) / w;
    m->y = top * 65536 / h; m->h = (int32_t)(grid[4] << 16) / h;
    return m->w > 0 && m->h > 0;
}
/* The fields from..to whose middle lies in the stretch, or the one around its middle. */
static SMALL bool phase_span(int32_t first, int32_t each, uint32_t count, uint32_t start, uint32_t length, uint32_t *from, uint32_t *to)
{
    const int32_t a = (int32_t)start - first, b = a + (int32_t)length, middle = a + (int32_t)(length / 2);
    if (middle < 0 || middle >= each * (int32_t)count) return false;
    int32_t i = a - each / 2 <= 0 ? 0 : (a - each / 2 + each - 1) / each, k = b - each / 2 < 0 ? -1 : (b - each / 2) / each;
    if (k >= (int32_t)count) k = (int32_t)count - 1;
    if (i > k) i = k = middle / each;
    *from = (uint32_t)i; *to = (uint32_t)k;
    return true;
}
/* Median of the certain readings there. `real`, if wanted, is what they cover. */
static SMALL bool phase_in(const struct phase *p, const struct phase_map *m, const struct focus_rect *r, struct focus_reading *out, struct focus_rect *real)
{
    out->shift = 0; out->used = out->seen = 0;
    uint32_t x0, x1, y0, y1;
    if (!phase_span(m->x, m->w, m->columns, r->x, r->w, &x0, &x1) || !phase_span(m->y, m->h, m->rows, r->y, r->h, &y0, &y1)) return false;
    if (real) {
        const int32_t left = m->x + m->w * (int32_t)x0, top = m->y + m->h * (int32_t)y0;
        real->x = left < 0 ? 0 : (uint32_t)left; real->w = (uint32_t)m->w * (x1 - x0 + 1);
        real->y = top < 0 ? 0 : (uint32_t)top; real->h = (uint32_t)m->h * (y1 - y0 + 1);
    }
    int32_t found[PHASE_CELLS];
    uint32_t n = 0;
    for (uint32_t y = y0; y <= y1; y++) for (uint32_t x = x0; x <= x1; x++) {
        const uint32_t c = p->cell[y * m->columns + x];
        out->seen++;
        if (c & 15 || phase_sure(c) < PHASE_SURE) continue;
        const int32_t v = phase_shift(c);
        uint32_t i = n++;
        for (; i && found[i - 1] > v; i--) found[i] = found[i - 1];
        found[i] = v;
    }
    out->used = n;
    if (!n) return false;
    out->shift = n & 1 ? found[n / 2] : (found[n / 2 - 1] + found[n / 2]) / 2;
    return true;
}

/* ---- the live picture ----
 * Phase readings can be near zero although nothing is sharp. The picture tells
 * then: across a sharp edge neighbors differ about as much as pixels four
 * apart, in a blur only a quarter as much. Returns 16 times the ratio of the
 * squares, 16 to 256, or 0 when there is nothing to see. */
enum { BLURRED = 200 };
struct live { const uint8_t *from; const uint32_t *about; uint32_t guard[2]; };    /* about: size, then the part in use: x, y, w, h */
static SMALL bool live_open(struct live *l)
{
    const uint32_t *a = CALL(const uint32_t *(*)(uint32_t), 0xc0424040u)(CALL(uint32_t (*)(void), 0xc0423e60u)());
    if (!a || !a[7] || a[9] & 255 || !a[4] || !a[5] || a[2] + a[4] > a[0] || a[3] + a[5] > a[1]) return false;
    l->about = a; l->from = CALL(const uint8_t *(*)(uint32_t), 0xc0022f50u)(a[7]);
    if (!l->from) return false;
    const uint32_t lock = CALL(uint32_t (*)(uint32_t), 0xc03d34c8u)(CALL(uint32_t (*)(void), 0xc03d31b8u)());
    CALL(void (*)(void *, uint32_t), 0xc0010298u)(l->guard, lock);
    return true;
}
static SMALL void live_close(struct live *l) { CALL(void (*)(void *, uint32_t), 0xc00102d0u)(l->guard, 2); }
static SMALL uint32_t picture_blur(const struct focus_rect *r)
{
    enum { LINES = 24, MOST = 128 };
    struct live l;
    if (!live_open(&l)) return 0;
    const uint32_t *a = l.about;
    uint32_t near = 0, far = 0, n = r->w * a[4] >> 16;
    const uint32_t left = a[2] + (r->x * a[4] >> 16);
    n = n > MOST ? MOST : n;
    const uint32_t x0 = left + ((r->w * a[4] >> 16) - n) / 2;
    if (n >= 16 && x0 + n <= a[2] + a[4]) for (uint32_t i = 0; i < LINES; i++) {
        const uint32_t y = a[3] + ((r->y + r->h * (2 * i + 1) / (2 * LINES)) * a[5] >> 16);
        if (y >= a[3] + a[5]) break;
        const uint8_t *row = l.from + (y * a[0] + x0) * 2;
        for (uint32_t x = 0; x + 4 < n; x++) {
            const int32_t d = row[2 * x + 2] - row[2 * x], e = row[2 * x + 8] - row[2 * x];
            near += (uint32_t)(d * d); far += (uint32_t)(e * e);
        }
    }
    live_close(&l);
    return far < LINES * n * 16 || !near ? 0 : far > 0x0fffffffu ? far / (near / 16 + 1) : far * 16 / near;
}

#endif
