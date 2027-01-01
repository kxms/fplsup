/* build: -Os -mstackrealign */
/* XPan (65:24) and 1.17x crops and crop lines for the fp L 3.02.
 * Each crop takes the place of one of the camera's aspect ratios, which one is a
 * setting. 1.17x is the middle of the sensor in 3:2: with a 24 mm lens the view of
 * 28 mm. Development, live view, focus areas and file data all follow through the
 * camera's own code. Live view keeps the whole picture, and what lies outside a crop is
 * covered as the camera's own setting Outer Frame says, black or half transparent. The crop zoom can
 * be shown the same way: live view stays whole, with the photo's part of it in a frame. Grid and focus point keep to the photo. The histogram moves below a wide picture. */
#define OVERLAY_OWN(c) ((c) == 0xf003 || (c) == 0xfffb)     /* black, white */
#define OVERLAY_STILL(context) lines_still(context)
static int lines_still(const void *context);
#include "menu.h"
#include "overlay.h"

enum { SIZES = 5, SLOTS = 5, KNOWN_SIZES = 35 + 2 * SIZES + 1, NAMES = 34, STOCK_ROWS = 35, STOCK_RATIOS = 8, CFG_MAGIC = 0x504f5243, WORK_LOAD = 1, WORK_SAVE = 2, WORK_WATCH = 4, WORK_PLAN = 8 };
#define CFG_PATH "\\fpSup\\CROP.CFG"
#include "histogram.h"
#include "names.h"
#include "pictures.h"
#include "numbers.h"

/* view: bit 0 is no longer used, VIEW_HIGH (leave the histogram in the picture), VIEW_ZOOM (frame
 * instead of the camera's crop zoom), VIEW_ANY (focus points outside the photo, too) and from bit
 * VIEW_TELE on the place of the 1.17x crop. A place is 0 (off) or the number of a
 * slot + 1, so files from before the choice (0 or 1, no 1.17x) mean the same. */
struct settings { uint32_t magic, xpan, view, check; };
/* What the live view frame was last asked for, behind the settings in the file. */
struct seen { uint32_t frames, close, ratio, width, height; int32_t area[6]; };
enum { VIEW_HIGH = 2, VIEW_ZOOM = 4, VIEW_ANY = 8, VIEW_TELE = 8 /* from this bit on */, ROW_XPAN = 0, ROW_TELE = 1, ROWS = 5 };
struct size { uint32_t width, height, step, ratio; };
enum { FULL_WIDTH = 9520, FULL_HEIGHT = 6328, TELE_WIDTH = 8112, TELE_HEIGHT = 5392, FIRST_WIDTH = 8128, FIRST_HEIGHT = 5400 };
/* The camera's settings at work, as words: photo size, ratio, film, the crop zoom, and how much
 * larger it is shown while two fingers change it. */
enum { AT_WIDTH = 7, AT_HEIGHT = 8, AT_RATIO = 15, AT_FILM = 17, AT_ZOOM = 0x594 / 4, AT_PINCH = 0x5b8 / 4, SETTINGS_WORDS = 0x5e4 / 4 };
static const uint32_t *photo_settings(void);
#include "frame.h"
struct state {
    struct worker worker;
    struct settings settings;
    struct { struct settings settings; struct seen seen; } card;
    struct seen seen;
    struct menu menu;
    struct row rows[ROWS];
    struct menu_window xpan, tele;
    const char *zooms[2], *points[2];
    uint32_t touched;
    uint32_t dots;                          /* what the open page shows, dots.h; 0: as the camera made it */
    uint32_t low[PAGES];                /* where each page has the histogram now */
    uint32_t late;                      /* late.h */
    uint32_t work[PAGE_BYTES / 4];
    struct size sizes[KNOWN_SIZES];
    uint32_t ratios[STOCK_RATIOS + 1][2];
    struct lines lines;
    struct number *number;              /* in the camera's own memory; 0 without */
    uint32_t *all;                      /* so is this: a copy of all settings */
    uint32_t grid;                      /* inside.h: what the grid was laid out for */
    struct framed framed;               /* and the camera's rectangles */
    int32_t diagonal[16];
};
_Static_assert(offsetof(struct state, worker) == 0, "file objects need 8-byte alignment");
const uint32_t fpl_state_bytes __attribute__((used)) = sizeof(struct state);

extern void fpl_frame_hook(void);
extern void fpl_ratio_hook(void);
extern void fpl_round_hook(void);
extern void fpl_grid_hook(void);
extern void fpl_diagonals_hook(void);
extern void fpl_point_hook(void);
extern void fpl_phase_hook(void);
extern void fpl_page_hook(void);
extern void fpl_coarse_hook(void);
extern void fpl_region_hook(void);
extern void fpl_picture_hook(void);
extern void fpl_number_hook(void);
extern void fpl_plan_hook(void);
extern void fpl_whole_view(uint32_t);
extern void fpl_set_state(struct state *);
extern struct state *fpl_state(void);

static uint32_t tele_place(const struct state *s) { return s->settings.view >> VIEW_TELE; }

/* ---- the ratios a crop can replace ---- */
enum { RATIO_WIDE = 5, RATIO_FULL = 2 };                /* the camera's numbers for 21:9 and 3:2 */
/* Its number and its place in the camera's lists: for development, of places in the
 * full picture and size settings, of small pictures in playback. */
static const struct { uint8_t ratio, developed, place, small; } slots[SLOTS] = {
    {RATIO_WIDE, 1, 0, 0}, {3, 2, 1, 1}, {1, 4, 4, 3}, {8, 5, 5, 7}, {4, 6, 6, 4},
};
static uint32_t ratio_at(uint32_t place) { return place ? slots[place - 1].ratio : 0; }

static const uint16_t width[SIZES] = {9520, 6240, 4768, 3840, 1920}, wide[SIZES] = {3512, 2304, 1760, 1416, 712};
/* 3:2, both edges divided by 1.17. Widths are multiples of 16 and heights of 8, as all
 * nearly all the camera's own. No other photo has these sizes: by them fpl_region() knows the
 * photos to crop, however late they are developed. The first is pixel for pixel. It is not
 * 8128 wide: from ISO 3200 on the camera takes noise away in two parts, c013c050, and makes
 * the first 4116 wide there, over the 4096 it can hold, so that columns up to there repeated.
 * Photos of that first size exist, so playback still knows it. */
static const uint16_t tele_width[SIZES] = {TELE_WIDTH, 5328, 4080, 3280, 1648}, tele[SIZES] = {TELE_HEIGHT, 3536, 2712, 2184, 1096};

/* The camera's lists as a whole: address, bytes, checksum. */
enum { RATIOS = 0xc0b846e0, PLACES = 0xc0b852b8, SETTINGS = 0xc0737c20, SCREEN = 0xc0bf57dc, SMALL_ONES = 0xc0cea2cc };
static const uint32_t developed[SIZES] = {0xc09a54a4u, 0xc09a55f4u, 0xc09a55a0u, 0xc09a554cu, 0xc09a54f8u};
static const struct { uint32_t address, bytes, sum; } lists[] = {
    {RATIOS, 72, 0x2fc81d5cu},                          /* the ratio itself, c02df048 */
    {0xc09a54a4u, 84, 0x230373fdu}, {0xc09a55f4u, 84, 0x7b0d7e1du}, {0xc09a55a0u, 84, 0x2da9c3b5u},
    {0xc09a554cu, 84, 0xd206b4b5u}, {0xc09a54f8u, 84, 0xdb3664e5u},                     /* development, c02c8650 */
    {PLACES, 280, 0xdd4c982du},                         /* place in the full picture, c02df7e0 */
    {SETTINGS, 308, 0x602813d0u},                       /* image size setting, c0088ee0 */
    {SCREEN, 72, 0x2eff56e3u}, {SMALL_ONES, 96, 0x9cc55357u},                           /* playback */
};
enum { LISTS = sizeof lists / sizeof *lists };
/* What the lists say of a slot: ratio, size on the screen, height of the small picture. */
struct shape { uint16_t across, down, screen_width, screen_height, small; };
static const struct shape stock_shape[SLOTS] = {
    {21, 9, 1620, 694, 80}, {16, 9, 1620, 910, 102}, {4, 3, 1440, 1080, 136}, {161, 129, 1340, 1080, 144}, {1, 1, 1080, 1080, 178},
}, xpan_shape = {65, 24, 1620, 598, 68}, tele_shape = {3, 2, 1620, 1080, 120};

static const char stock_name[SLOTS][8] = {"\0" "21 : 9", "\0" "16 : 9", "\0" "4 : 3", "\0" "7 : 6", "\0" "1 : 1"};
static const char xpan_name[8] = "\0XPan", tele_name[8] = "\0" "1.17x";
static uint32_t name_word(const char *name, unsigned k)
{
    const uint8_t *b = (const uint8_t *)name + 4 * k;
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}
static void pair(uint32_t address, uint32_t a, uint32_t b) { WORD(address) = a; WORD(address + 4) = b; }

/* The camera's settings at work, c0021b20 and c0021b60: 7 and 8 are the photo's size, 17 is
 * not 0 for film. It takes the size from the list when a setting changes, so at power-on
 * before this file is loaded. Then, and when a crop moves, the size has to follow. */
enum { SETTINGS_AT_WORK = 0xc3075194 + 0x5c };
static uint32_t size_place(unsigned n, unsigned i) { return SETTINGS + 44 * slots[n].place + 4 + 8 * i; }

static void apply(struct state *s)
{
    uint32_t flags, follow = 0;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    volatile uint32_t *const photo = (volatile uint32_t *)(uintptr_t)WORD(SETTINGS_AT_WORK);
    if (photo && !photo[AT_FILM])
        for (unsigned n = 0; n < SLOTS; n++)
            for (unsigned i = 0; i < SIZES; i++)
                if (photo[AT_WIDTH] == WORD(size_place(n, i)) && photo[AT_HEIGHT] == WORD(size_place(n, i) + 4)) follow = size_place(n, i);
    for (unsigned n = 0; n < SLOTS; n++) {
        const bool xpan = s->settings.xpan == n + 1, close = tele_place(s) == n + 1;
        const struct shape *const to = xpan ? &xpan_shape : close ? &tele_shape : stock_shape + n;
        const char *const name = xpan ? xpan_name : close ? tele_name : stock_name[n];
        pair(RATIOS + 8 * slots[n].ratio, to->across, to->down);
        pair(SCREEN + 8 * slots[n].ratio, to->screen_width, to->screen_height);
        WORD(SMALL_ONES + 12 * slots[n].small + 8) = to->small;
        for (unsigned i = 0; i < SIZES; i++) {
            uint32_t w = close ? tele_width[i] : width[i], h = xpan ? wide[i] : tele[i];
            if (!xpan && !close)
                for (unsigned k = 0; k < STOCK_ROWS; k++)
                    if (s->sizes[k].step == i && s->sizes[k].ratio == slots[n].ratio) { w = s->sizes[k].width; h = s->sizes[k].height; }
            pair(developed[i] + 12 * slots[n].developed + 4, w, h);
            pair(PLACES + 56 * i + 8 * slots[n].place, w, h);
            pair(size_place(n, i), w, h);
        }
        for (unsigned i = 0; i < NAMES; i++) pair(names[i][n], name_word(name, 0), name_word(name, 1));
    }
    if (follow) { photo[AT_WIDTH] = WORD(follow); photo[AT_HEIGHT] = WORD(follow + 4); }
    /* A photo of a crop's size has the ratio that means the crop now. */
    const uint32_t panorama = s->settings.xpan ? ratio_at(s->settings.xpan) : RATIO_WIDE;
    const uint32_t middle = tele_place(s) ? ratio_at(tele_place(s)) : RATIO_FULL;
    for (unsigned i = 0; i < SIZES; i++) { s->sizes[STOCK_ROWS + i].ratio = panorama; s->sizes[STOCK_ROWS + SIZES + i].ratio = middle; }
    s->sizes[KNOWN_SIZES - 1].ratio = middle;
    s->ratios[STOCK_RATIOS][1] = panorama;
    fpl_whole_view(s->settings.view & VIEW_ZOOM);
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
}

/* ---- known picture sizes: always the stock ones and those of the crops ---- */
enum { SIZE_TABLE = 0xc0b85048, RATIO_TABLE = 0xc0b85278 };
static const struct { uint32_t address, stock; } code[] = {
    {0xc02df5e8u, 0xe305c048u}, {0xc02df5ecu, 0xe34cc0b8u},     /* movw/movt r12, sizes */
    {0xc02df768u, 0xe305a278u}, {0xc02df76cu, 0xe34ca0b8u},     /* movw/movt r10, ratios */
    {0xc02df798u, 0xe305a278u}, {0xc02df79cu, 0xe34ca0b8u},
    {0xc02df5f4u, 0xe28cee23u},                                 /* add lr, r12, #35 * 16 */
    {0xc02df7c4u, 0xe3530008u},                                 /* cmp r3, #8 */
};
enum { CODE = sizeof code / sizeof *code };
static uint32_t half(uint32_t stock, uint32_t value)            /* another 16-bit number for movw or movt */
{
    return (stock & 0xfff0f000u) | (value & 0xf000u) << 4 | (value & 0xfffu);
}
static void extend(struct state *s)
{
    for (unsigned i = 0; i < STOCK_ROWS * 4; i++) ((uint32_t *)s->sizes)[i] = WORD(SIZE_TABLE + 4 * i);
    for (unsigned i = 0; i < SIZES; i++) {
        s->sizes[STOCK_ROWS + i] = (struct size){width[i], wide[i], i, RATIO_WIDE};
        s->sizes[STOCK_ROWS + SIZES + i] = (struct size){tele_width[i], tele[i], i, RATIO_FULL};
    }
    s->sizes[KNOWN_SIZES - 1] = (struct size){FIRST_WIDTH, FIRST_HEIGHT, 0, RATIO_FULL};
    for (unsigned i = 0; i < STOCK_RATIOS * 2; i++) s->ratios[i / 2][i % 2] = WORD(RATIO_TABLE + 4 * i);
    s->ratios[STOCK_RATIOS][0] = 0x402d5555u;                   /* 65 / 24 as a float */
    s->ratios[STOCK_RATIOS][1] = RATIO_WIDE;
    flush();
    const uint32_t sizes = (uint32_t)(uintptr_t)s->sizes, ratios = (uint32_t)(uintptr_t)s->ratios;
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    for (unsigned i = 0; i < 6; i++) {
        const uint32_t to = i < 2 ? sizes : ratios;
        WORD(code[i].address) = half(code[i].stock, i & 1 ? to >> 16 : to & 0xffffu);
    }
    WORD(code[6].address) = 0xe28cee2eu;                        /* KNOWN_SIZES * 16 */
    _Static_assert(KNOWN_SIZES == 0x2e, "the number of sizes is part of that instruction");
    WORD(code[7].address) = 0xe3530009u;
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
}

/* ---- questions of the camera's code, asked in entry.S ---- */
static bool tele_size(uint32_t w, uint32_t h)
{
    for (unsigned i = 0; i < SIZES; i++) if (w == tele_width[i] && h == tele[i]) return true;
    return false;
}
/* The camera has written down what it needs to choose how the sensor is read: from [4] on the
 * photo's size, which it looks for in a list. Not there, it falls back to 14 bits, while the
 * DNG says what the setting for the bits says. So 1.17x counts as the whole picture, which
 * it is until it is developed. */
void fpl_plan_size(uint32_t *wanted);
void __attribute__((used)) fpl_plan_size(uint32_t *wanted)
{
    if (tele_size(wanted[4], wanted[5])) { wanted[4] = FULL_WIDTH; wanted[5] = FULL_HEIGHT; }
}
/* A picture's ratio by its shape alone, c02df1e8: everything wider than 2.52 is XPan. The
 * camera also asks this for its own setting, from the photo's size (c0021c40), and the live
 * view goes by the answer. 1.17x has the shape of 3:2, so it is known by its sizes. */
uint32_t fpl_coarse(const uint32_t *size);
uint32_t __attribute__((used)) fpl_coarse(const uint32_t *size)         /* 0: as the camera says */
{
    const struct state *s = fpl_state();
    if (tele_place(s) && (tele_size(size[0], size[1]) || (size[0] == FIRST_WIDTH && size[1] == FIRST_HEIGHT))) return ratio_at(tele_place(s));
    return s->settings.xpan && size[1] && size[0] * 100u >= size[1] * 252u ? ratio_at(s->settings.xpan) : 0;
}
/* The part of the sensor a photo is developed from. The camera has just chosen the
 * largest of the photo's shape: width, height, x and y at request[35] on, the first two
 * with a margin added. For a 1.17x photo it is the middle of that, in even steps. */
void fpl_region(uint16_t *request, const uint32_t *margin);
void __attribute__((used)) fpl_region(uint16_t *request, const uint32_t *margin)
{
    for (unsigned i = 0; i < SIZES; i++) {
        if (request[22] != tele_width[i] || request[23] != tele[i]) continue;
        for (unsigned k = 0; k < 2; k++) {
            const uint32_t whole = request[35 + k] - margin[k];
            const uint32_t part = ((whole * TELE_WIDTH + FULL_WIDTH / 2) / FULL_WIDTH + 1) & ~1u;
            request[35 + k] = (uint16_t)(part + margin[k]);
            request[37 + k] = (uint16_t)(request[37 + k] + (((whole - part) / 2 + 1) & ~1u));
        }
        return;
    }
}

/* Each frame of the autofocus gets a copy of the crop zoom (c0228d28), and phase detection is
 * refused unless that is 100 or 153 percent (c0278f90, c028ce30), for otherwise the sensor is
 * read in another way. A framed zoom is read like none, so it counts as none. */
uint32_t fpl_phase(const uint32_t *settings);
uint32_t __attribute__((used)) fpl_phase(const uint32_t *settings)
{
    return zoom_framed(fpl_state()->settings.view & VIEW_ZOOM, settings) ? 100 : settings[AT_ZOOM];
}

#include "late.h"

/* ---- names of the ratios in the quick menu and the live view, which are pictures ---- */
static const struct { uint32_t stock[SLOTS]; uint16_t xpan, tele; } pictures[] = {
    {{0xc1252234u, 0xc1252b90u, 0xc1254618u, 0xc1254d7cu, 0xc1255464u}, XPAN_LARGE, TELE_LARGE},
    {{0xc12f7fd8u, 0xc12f87c0u, 0xc12f9e5cu, 0xc12fa46cu, 0xc12faa7cu}, XPAN_MEDIUM, TELE_MEDIUM},
    {{0xc149c994u, 0xc149d0ecu, 0xc149e5a4u, 0xc149eba0u, 0xc149f104u}, XPAN_QUICK, TELE_QUICK},
    {{0xc14eacf8u, 0xc14eb08cu, 0xc14eb920u, 0xc14ebbfcu, 0xc14ebeccu}, XPAN_MENU, TELE_MENU},
};
/* The camera unpacks a picture, each time a page opens. Another one, or 0. */
const uint32_t *fpl_picture(uint32_t stock);
const uint32_t *__attribute__((used)) fpl_picture(uint32_t stock)
{
    const struct state *s = fpl_state();
    for (unsigned i = 0; i < 2; i++) if (stock == spares[i].picture) stock = spares[i].stock;
    for (unsigned i = 0; i < sizeof pictures / sizeof *pictures; i++)
        for (unsigned n = 0; n < SLOTS; n++)
            if (pictures[i].stock[n] == stock)
                return s->settings.xpan == n + 1 ? drawn + pictures[i].xpan : tele_place(s) == n + 1 ? drawn + pictures[i].tele : 0;
    return number_picture(s->number, stock);
}

static const uint32_t *photo_settings(void)
{
    const void *const all = CALL(const void *(*)(void), 0xc0021b20u)();
    return CALL(const uint32_t *(*)(const void *), 0xc0021b60u)(all);
}

#include "inside.h"
#include "dots.h"

/* ---- the live view frame ---- */
/* The camera has four rectangles for it, two lines and two bars, and two colours. That of the
 * bars is black or half transparent, as set in its menu. Here all four get that colour and cover what
 * is not in the photo, on all sides: frame.h. */
struct shown { uint32_t pool, colour, look; const int32_t *area; };
struct box { int32_t x, y, width, height; };
enum { COLOUR_BAR = 5 };
/* The frame there should be; width 0: the camera's own. Without crop or framed zoom nothing is touched. */
static SMALL void framed_now(const struct state *s, struct framed *f)
{
    const uint32_t ratio = photo_settings()[AT_RATIO];
    const bool ours = inside_of(s, f), on = s->settings.xpan || tele_place(s) || s->settings.view & VIEW_ZOOM;
    if (!ours && (!on || photo_settings()[AT_FILM] || ratio == RATIO_FULL || ratio - 1 >= 8 || f->width - 1 >= 10000 || f->height - 1 >= 7000))
        f->width = f->height = f->percent = f->close = 0;
}
/* Instead of c02fc3e8, which places the rectangles for the ratio at work. False: it goes on itself. */
bool fpl_frame(const void *view, struct shown *const *r);
bool __attribute__((used)) fpl_frame(const void *view, struct shown *const *r)
{
    (void)view;
    struct state *s = fpl_state();
    const uint32_t *const photo = photo_settings();
    const int32_t *const area = r[0]->area, w = area[4], h = area[5];
    framed_now(s, &s->framed);
    s->seen.frames++; s->seen.close += s->framed.close;
    s->seen.ratio = photo[AT_RATIO]; s->seen.width = photo[AT_WIDTH]; s->seen.height = photo[AT_HEIGHT];
    for (unsigned i = 0; i < 6; i++) s->seen.area[i] = area[i];
    if (!s->framed.width || w < 16 || h < 16) return false;
    int32_t in[4];
    inside_box(&s->framed, w, h, in);
    /* All in even steps: the camera's own frames never begin at an odd place. */
    const int32_t x = (in[0] + 1) & ~1, y = (in[1] + 1) & ~1, down = h - 2 * y;
    const struct box none = {-area[2], -area[3], 0, 0};         /* nowhere, c02f2a00 */
    const struct box side[4] = {{0, 0, w, y}, {0, y + down, w, y}, {0, y, x, down}, {w - x, y, x, down}};
    for (unsigned i = 0; i < 4; i++) {
        const uint32_t own = r[i]->colour;
        r[i]->colour = CALL(uint32_t (*)(uint32_t), 0xc02fb698u)(COLOUR_BAR);
        CALL(void (*)(struct shown *, const struct box *, int), 0xc02f2a00u)(r[i], side[i].width && side[i].height ? side + i : &none, 0);
        r[i]->colour = own;
    }
    return true;
}

const char *fpl_number(const char *name);
const char *__attribute__((used)) fpl_number(const char *name)              /* the camera looks for a picture */
{
    struct state *s = fpl_state();
    const char *const own = late_name(s, name);
    return own == name ? number_find(s->number, name) : own;
}

/* ---- histogram ---- */
void fpl_page(const uint32_t *page);
void __attribute__((used)) fpl_page(const uint32_t *page)       /* a page is wanted: its name, what is loaded of it */
{
    struct state *s = fpl_state();
    if (page[3]) return;                /* already read */
    const char *const name = (const char *)(uintptr_t)page[2];
    for (unsigned n = 0; name && n < PAGES; n++) {
        if (!same_text(name, pages[n].name)) continue;
        const uint32_t part = page_part(page, pages + n);
        const bool low = part && low_wanted(s);             /* a page nobody knows: the curve stays, too */
        if (low != s->low[n]) page_place(pages + n, low);
        if (part && part != pages[n].address) page_edit((uint8_t *)(uintptr_t)part, pages + n, low);
        s->low[n] = low;
    }
}

/* ---- settings ---- */
/* The camera chooses anew what the sensor reads when the zoom changes. So tell it of one, and
 * back, the way it does itself (c04a53a0): a copy of all settings, handed to c0021b70. */
static SMALL void settings_tell(uint32_t *all, uint32_t zoom)
{
    const uint32_t *const now = photo_settings();
    for (unsigned i = 0; i < SETTINGS_WORDS; i++) all[i] = now[i];
    all[AT_ZOOM] = zoom;
    CALL(void (*)(const void *, const uint32_t *), 0xc0021b70u)(CALL(const void *(*)(void), 0xc0021b20u)(), all);
}
static SMALL void plan_again(uint32_t *all)
{
    const uint32_t *now = photo_settings();
    const uint32_t zoom = now[AT_ZOOM], other = zoomed(now) ? 100 : 110;
    if (!all || now[AT_FILM] || zoom < 100 || zoom > 1000 || now[AT_ZOOM + 1] != 100 || now[AT_PINCH] != now[AT_PINCH + 1]) return;
    settings_tell(all, other);
    pause_ms(300);
    if (photo_settings()[AT_ZOOM] == other) settings_tell(all, zoom);     /* else the user has changed it since */
}
static void run(void *context, uint32_t jobs)
{
    struct state *s = context;
    struct settings *c = &s->card.settings;
    bool again = jobs & WORK_PLAN;
    if (jobs & WORK_LOAD && card_file(&s->worker, CFG_PATH, c, sizeof *c, false) && c->magic == CFG_MAGIC &&
        c->xpan <= SLOTS && !(c->view & 0xf0u) && c->view >> VIEW_TELE <= SLOTS && (!c->xpan || c->xpan != c->view >> VIEW_TELE) &&
        c->check == checksum(&c->magic, 3) && !__atomic_load_n(&s->touched, __ATOMIC_ACQUIRE)) {
        s->settings = *c;
        apply(s);
        /* The camera has set up its live view before this feature was there. */
        again = s->settings.xpan || s->settings.view >> VIEW_TELE || s->settings.view & VIEW_ZOOM;
    }
    if (jobs & WORK_LOAD) { bars_again(s); point_keep(s); late_show(s); }
    if (again) { plan_again(s->all); bars_again(s); }
    if (jobs & WORK_SAVE) {
        *c = s->settings;
        c->check = checksum(&c->magic, 3);
        s->card.seen = s->seen;
        card_file(&s->worker, CFG_PATH, &s->card, sizeof s->card, true);
    }
    struct framed frame;
    framed_now(s, &frame);
    const bool other = inside_watch(s, &frame);
    lines_watch(&s->lines, &frame);
    if (other || s->lines.overlay.attached || s->settings.xpan || tele_place(s) || s->settings.view & VIEW_ZOOM) {
        pause_ms(200);
        __atomic_fetch_or(&s->worker.jobs, WORK_WATCH, __ATOMIC_SEQ_CST);
    }
}
static void changed(struct state *s)
{
    __atomic_store_n(&s->touched, 1, __ATOMIC_RELEASE);
    apply(s);
    request(&s->worker, WORK_SAVE);
}

/* ---- menu ---- */
static const char places[SLOTS + 1][12] = {"Off", "for 21:9", "for 16:9", "for 4:3", "for 7:6", "for 1:1"};
static void tele_put(struct state *s, uint32_t place) { s->settings.view = (s->settings.view & ((1u << VIEW_TELE) - 1)) | place << VIEW_TELE; }
static int xpan_get(void *arg)
{
    struct state *s = arg;
    return menu_window(&s->xpan, places[0], sizeof places[0], SLOTS + 1, s->settings.xpan);
}
static int tele_get(void *arg)
{
    struct state *s = arg;
    return menu_window(&s->tele, places[0], sizeof places[0], SLOTS + 1, tele_place(s));
}
/* One ratio can't be both: the crop chosen last gets it, the other is switched off. */
static int xpan_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 2) return -1;
    s->settings.xpan = s->xpan.first + (uint32_t)v;
    const bool taken = s->settings.xpan && s->settings.xpan == tele_place(s);
    if (taken) tele_put(s, 0);
    changed(s);
    if (taken) menu_refresh(&s->menu, ROW_TELE);
    return 0;
}
static int tele_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 2) return -1;
    tele_put(s, s->tele.first + (uint32_t)v);
    const bool taken = s->settings.xpan && s->settings.xpan == tele_place(s);
    if (taken) s->settings.xpan = 0;
    changed(s);
    if (taken) menu_refresh(&s->menu, ROW_XPAN);
    return 0;
}
static int low_get(void *arg) { return !(((struct state *)arg)->settings.view & VIEW_HIGH); }
static int low_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.view = (s->settings.view & ~(uint32_t)VIEW_HIGH) | (v ? 0 : VIEW_HIGH);
    changed(s);
    return 0;
}

static int zoom_get(void *arg) { return (((struct state *)arg)->settings.view & VIEW_ZOOM) != 0; }
static int zoom_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.view = (s->settings.view & ~(uint32_t)VIEW_ZOOM) | (v ? VIEW_ZOOM : 0);
    changed(s);
    request(&s->worker, WORK_PLAN);
    return 0;
}

static int any_get(void *arg) { return (((struct state *)arg)->settings.view & VIEW_ANY) != 0; }
static int any_set(void *arg, int v)
{
    struct state *s = arg;
    if (v < 0 || v > 1) return -1;
    s->settings.view = (s->settings.view & ~(uint32_t)VIEW_ANY) | (v ? VIEW_ANY : 0);
    changed(s);                                             /* point_keep() moves the point back in, from the worker */
    return 0;
}

/* ---- start ---- */
enum { PICTURE_UNPACK = 0xc05fe28c };
int fpl_entry(uint8_t *block, const struct service *svc, const char *path);
int fpl_entry(uint8_t *block, const struct service *svc, const char *path)
{
    (void)path;
    static const uint32_t phase[2] = {0xe5953594u, 0xe595c598u};
    static const uint32_t grid[2] = {0xe92d4070u, 0xe24dd028u}, diagonals[2] = {0xe92d48f0u, 0xe24dd018u}, point[2] = {0xe92d4070u, 0xe24dd018u}, places_for[2] = {0xe92d44f0u, 0xe24dd010u}, round[2] = {0xe92d44f0u, 0xe1a06000u};
    static const uint32_t frame[2] = {0xe92d40f0u, 0xe1a06000u}, plan[2] = {0xe595c594u, 0xe5956598u}, coarse[2] = {0xe92d4010u, 0xe1a0c000u},
        region[2] = {0xe3a02064u, 0xe1c426b0u}, open[2] = {0x48f0e92du, 0x4602b086u}, unpack[2] = {0x0f00f1bbu, 0x983cd03du}, find[2] = {0x4df0e92du, 0x468bb081u};
    const uint32_t bytes = ((const uint32_t *)(void *)block)[2], whole = ((const uint32_t *)(void *)block)[3];
    struct state *s = (struct state *)(void *)(block + ((bytes + 63u) & ~63u));
    s->worker.run = run; s->worker.context = s;
    s->settings.magic = CFG_MAGIC;
    overlay_begin(&s->lines.overlay, lines_draw, &s->lines);
    svc->borrow(svc, block, block + whole);             /* menu texts */
    flush();
    /* Reserve everything first: nothing changes unless all of it is free. */
    for (unsigned i = 0; i < LISTS; i++) {
        for (unsigned k = 0; k < lists[i].bytes / 4; k++) s->work[k] = WORD(lists[i].address + 4 * k);
        if (checksum(s->work, lists[i].bytes / 4) != lists[i].sum || svc->claim(svc, lists[i].address, lists[i].bytes, s->work, EXCLUSIVE) != 0) return 0;
    }
    for (unsigned i = 0; i < CODE; i++)
        if (svc->claim(svc, code[i].address, 4, &code[i].stock, EXCLUSIVE) != 0) return 0;
    for (unsigned n = 0; n < SLOTS; n++) {
        const uint32_t stock[2] = {name_word(stock_name[n], 0), name_word(stock_name[n], 1)};
        for (unsigned i = 0; i < NAMES; i++) if (svc->claim(svc, names[i][n], 8, stock, EXCLUSIVE) != 0) return 0;
    }
    if (!page_claim(svc, s->work) || svc->claim(svc, PAGE_OPEN, 8, open, EXCLUSIVE) != 0 ||
        svc->claim(svc, PICTURE_UNPACK, 8, unpack, EXCLUSIVE) != 0 || svc->claim(svc, NUMBER_FIND, 8, find, EXCLUSIVE) != 0) return 0;
    s->number = spare(sizeof *s->number);
    s->all = spare(4 * SETTINGS_WORDS);
    fpl_set_state(s);
    flush();
    if (!jump(svc, 0xc02df1e8u, coarse, (void *)(uintptr_t)fpl_coarse_hook) ||
        !jump(svc, 0xc0427bbcu, region, (void *)(uintptr_t)fpl_region_hook) || !jump(svc, 0xc02fc3e8u, frame, (void *)(uintptr_t)fpl_frame_hook) ||
        !jump(svc, 0xc03094b0u, grid, (void *)(uintptr_t)fpl_grid_hook) || !jump(svc, 0xc0303270u, diagonals, (void *)(uintptr_t)fpl_diagonals_hook) ||
        !jump(svc, 0xc0228d28u, phase, (void *)(uintptr_t)fpl_phase_hook) ||
        !jump(svc, 0xc008b190u, point, (void *)(uintptr_t)fpl_point_hook) ||
        !jump(svc, 0xc008abc8u, places_for, (void *)(uintptr_t)fpl_ratio_hook) || !jump(svc, 0xc055c980u, round, (void *)(uintptr_t)fpl_round_hook) ||
        !jump(svc, 0xc0436f4cu, plan, (void *)(uintptr_t)fpl_plan_hook)) return 0;
    extend(s);
    uint32_t flags;
    __asm__ volatile("mrs %0, cpsr\n cpsid i" : "=r"(flags) :: "memory");
    WORD(PAGE_OPEN + 4) = (uint32_t)(uintptr_t)fpl_page_hook;
    WORD(PAGE_OPEN) = 0xf000f8dfu;                              /* Thumb: ldr.w pc, [pc] */
    WORD(PICTURE_UNPACK + 4) = (uint32_t)(uintptr_t)fpl_picture_hook;
    WORD(PICTURE_UNPACK) = 0xf000f8dfu;
    WORD(NUMBER_FIND + 4) = (uint32_t)(uintptr_t)fpl_number_hook;
    WORD(NUMBER_FIND) = 0xf000f8dfu;
    flush();
    __asm__ volatile("msr cpsr_c, %0" :: "r"(flags) : "memory");
    s->rows[ROW_XPAN] = (struct row){.kind = ROW_LIST, .n_choices = 3, .title = "XPan Crop", .get = xpan_get, .set = xpan_set,
        .choices = s->xpan.choices, .arg = s};
    s->rows[ROW_TELE] = (struct row){.kind = ROW_LIST, .n_choices = 3, .title = "1.17x Crop", .get = tele_get, .set = tele_set,
        .choices = s->tele.choices, .arg = s};
    s->zooms[0] = "Zoomed"; s->zooms[1] = "Framed";
    s->rows[2] = (struct row){.kind = ROW_LIST, .n_choices = 2, .title = "Crop Zoom View", .get = zoom_get, .set = zoom_set,
        .choices = s->zooms, .arg = s};
    s->points[0] = "In Frame"; s->points[1] = "Whole Picture";
    s->rows[4] = (struct row){.kind = ROW_LIST, .n_choices = 2, .title = "Focus Area", .get = any_get, .set = any_set,
        .choices = s->points, .arg = s};
    s->rows[3] = (struct row){.kind = ROW_TOGGLE, .title = "Low Histogram", .get = low_get, .set = low_set, .arg = s};
    menu_scroll(&s->menu, ROW_XPAN, &s->xpan);
    menu_scroll(&s->menu, ROW_TELE, &s->tele);
    menu_start(&s->menu, svc, "Crop", s->rows, ROWS);
    request(&s->worker, WORK_LOAD);
    return 0;
}
