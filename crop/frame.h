/* A frame on all four sides: around the 1.17x crop, and around the photo when the camera's
 * crop zoom is only framed. The camera's own frame has two white lines and two black strips,
 * enough for a crop with bars on two sides. So this one is drawn on the layer of the icons,
 * see features/overlay.h: white edged in black, or black all around. */
#ifndef CROP_FRAME_H
#define CROP_FRAME_H
enum { FRAME_BLACK = 0xf003, FRAME_WHITE = 0xfffb, PART = 4096 };
/* What a frame follows from. mask: black instead of lines. */
struct framed { uint32_t width, height, percent, close, mask; };
struct lines { struct overlay overlay; struct window window; struct framed framed; uint32_t shown, drawn, instead; };    /* instead: a ratio whose own lines the camera has left to us */

/* A crop zoom at work, for photos. */
static SMALL bool zoomed(const uint32_t *settings) { return !settings[AT_FILM] && settings[AT_ZOOM] > 100 && settings[AT_ZOOM] <= 1000 && settings[AT_ZOOM + 1] == 100; }
static SMALL bool zoom_framed(bool wanted, const uint32_t *settings) { return wanted && zoomed(settings); }

static int lines_still(const void *context) { return ((const struct lines *)context)->shown != 0; }
/* The photo's part of the live picture on one axis: the photo's shape in the sensor's, the 1.17x crop, the zoom. */
static SMALL int32_t part_of(int32_t all, uint32_t own, uint32_t other, const struct framed *f)
{
    uint32_t part = own >= other ? PART : own * PART / other;
    if (f->close) part = part * TELE_WIDTH / FULL_WIDTH;
    return (int32_t)((uint32_t)all * part / PART * 100 / f->percent);
}
/* Black wherever nothing is. Two pixels at a time: this is most of the picture. */
static SMALL void mask_fill(const struct canvas *c, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    for (int32_t y = y0; y < y1; y++) {
        uint16_t *p = c->to + y * c->width + x0, *const e = p + (x1 - x0);
        if ((uintptr_t)p & 2 && p < e) { if (!*p) *p = FRAME_BLACK; p++; }
        for (; p + 1 < e; p += 2) {
            uint32_t *const two = (uint32_t *)(void *)p;
            if (*two == 0) *two = FRAME_BLACK * 0x10001u;
            else if (*two != FRAME_BLACK * 0x10001u) { if (!p[0]) p[0] = FRAME_BLACK; if (!p[1]) p[1] = FRAME_BLACK; }
        }
        if (p < e && !*p) *p = FRAME_BLACK;
    }
}
static void lines_draw(void *context, struct canvas *c, const struct picture *p)
{
    const struct lines *l = context;
    const struct framed *const f = &l->framed;
    (void)p;
    if (!l->shown) return;
    const uint32_t a = (f->width >> 2) * (FULL_HEIGHT >> 3), b = (f->height >> 2) * (FULL_WIDTH >> 3);      /* times 4096 they fit */
    const int32_t x = c->left + (c->across - part_of(c->across, a >> 1, b >> 1, f)) / 2, y = c->top + (c->down - part_of(c->down, b >> 1, a >> 1, f)) / 2;
    const int32_t right = 2 * c->left + c->across - x, low = 2 * c->top + c->down - y;
    if (f->mask) {
        const int32_t end = c->left + c->across, bottom = c->top + c->down;
        if (c->left < 0 || c->top < 0 || end > c->width || bottom > c->height) return;
        overlay_cover(c, c->left, c->top, end, bottom);
        mask_fill(c, c->left, c->top, end, y); mask_fill(c, c->left, low, end, bottom);
        mask_fill(c, c->left, y, x, low); mask_fill(c, right, y, end, low);
        return;
    }
    const int32_t thick = c->across >= 1200 ? 2 : 1, all = c->across;
    /* The photo is what lies within all three. */
    const int32_t in[4] = {x - 1, y - 1, right + 1, low + 1}, white[4] = {x - 1 - thick, y - 1 - thick, right + 1 + thick, low + 1 + thick}, out[4] = {white[0] - 1, white[1] - 1, white[2] + 1, white[3] + 1};
    overlay_frame(c, in, 1, all, FRAME_BLACK);
    overlay_frame(c, white, thick, all, FRAME_WHITE);
    overlay_frame(c, out, 1, all, FRAME_BLACK);
}
/* From the worker task. close: the ratio that means 1.17x, or 0. False when nothing is left to do. */
static SMALL bool lines_watch(struct lines *l, bool lines, bool zoom, uint32_t close)
{
    enum { AGAIN_US = 1000000 };
    const uint32_t now = microseconds();
    struct picture p;
    struct framed f = {0, 0, 100, 0, !lines};
    bool wanted = zoom || (lines && (close || l->instead)), show = false;
    if (wanted && live_view()) {
        const uint32_t *const at_work = photo_settings(), ratio = at_work[AT_RATIO];
        const bool small = zoom_framed(zoom, at_work), ours = l->instead && l->instead == ratio;
        f.width = at_work[AT_WIDTH]; f.height = at_work[AT_HEIGHT]; f.close = close && ratio == close;
        if (small) f.percent = at_work[AT_ZOOM];
        wanted = zoom || (lines && (close || ours));
        show = (small || (lines && (f.close || ours))) && f.width && f.height && f.width <= 10000 && f.height <= 7000 &&
            !magnified() && picture_find(&p);
    }
    /* Another frame or another place on the screen: take the old one out first. */
    if (show && l->shown) {
        const uint32_t *a = (const uint32_t *)&p.out, *b = (const uint32_t *)&l->window;
        for (unsigned i = 0; i < sizeof p.out / 4; i++) if (a[i] != b[i]) show = false;
        a = (const uint32_t *)&f; b = (const uint32_t *)&l->framed;
        for (unsigned i = 0; i < sizeof f / 4; i++) if (a[i] != b[i]) show = false;
    } else if (show) { l->window = p.out; l->framed = f; }
    if (show != l->shown) {
        if (show) { overlay_attach(&l->overlay, true); if (!l->overlay.attached) return true; }
        l->shown = show; l->drawn = now;
        overlay_redraw();
    } else if (show && now - l->drawn > AGAIN_US) { l->drawn = now; overlay_redraw(); }
    else if (!show && l->overlay.attached && now - l->drawn > AGAIN_US / 4) overlay_attach(&l->overlay, false);       /* the screen task has cleared it */
    return wanted || l->overlay.attached;
}
#endif
