/* The frame around what a photo will show: for the crops, for the crop zoom when it is only
 * framed, and while one of these is on for the camera's other ratios, too. What lies outside
 * is covered by the camera's own four rectangles in live view, black or half transparent as
 * its menu says under Outer Frame. Half transparent, the edge gets a white line between two
 * black ones. That is drawn on the layer of the icons, see features/overlay.h. */
#ifndef CROP_FRAME_H
#define CROP_FRAME_H
enum { OUTER_BLACK = 0x390 /* a byte of the settings at work; 0: half transparent */, FRAME_BLACK = 0xf003, FRAME_WHITE = 0xfffb, PART = 4096 };
/* What a frame follows from. Width 0: none of ours. */
struct framed { uint32_t width, height, percent, close; };
struct lines { struct overlay overlay; struct window window; struct framed framed; uint32_t shown, drawn; };
static SMALL bool differ(const void *one, const void *other, unsigned bytes)
{
    const uint32_t *a = one, *b = other;
    for (unsigned i = 0; i < bytes / 4; i++) if (a[i] != b[i]) return true;
    return false;
}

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
/* x, y, width, height of the photo in a whole picture of that size. */
static SMALL void inside_box(const struct framed *f, int32_t across, int32_t down, int32_t box[4])
{
    const uint32_t a = (f->width >> 2) * (FULL_HEIGHT >> 3), b = (f->height >> 2) * (FULL_WIDTH >> 3);      /* times 4096 they fit */
    box[2] = part_of(across, a >> 1, b >> 1, f); box[3] = part_of(down, b >> 1, a >> 1, f);
    box[0] = (across - box[2]) / 2; box[1] = (down - box[3]) / 2;
}
static void lines_draw(void *context, struct canvas *c, const struct picture *p)
{
    const struct lines *l = context;
    int32_t box[4];
    (void)p;
    if (!l->shown) return;
    inside_box(&l->framed, c->across, c->down, box);
    const int32_t x = c->left + box[0], y = c->top + box[1], right = 2 * c->left + c->across - x, low = 2 * c->top + c->down - y;
    const int32_t thick = c->across >= 1200 ? 2 : 1, all = c->across;
    /* The photo is what lies within all three. */
    const int32_t in[4] = {x - 1, y - 1, right + 1, low + 1}, white[4] = {x - 1 - thick, y - 1 - thick, right + 1 + thick, low + 1 + thick}, out[4] = {white[0] - 1, white[1] - 1, white[2] + 1, white[3] + 1};
    overlay_frame(c, in, 1, all, FRAME_BLACK);
    overlay_frame(c, white, thick, all, FRAME_WHITE);
    overlay_frame(c, out, 1, all, FRAME_BLACK);
}
/* From the worker task, with the frame there should be now. */
static SMALL void lines_watch(struct lines *l, const struct framed *f)
{
    enum { AGAIN_US = 1000000 };
    const uint32_t now = microseconds();
    struct picture p;
    bool show = f->width && !((const uint8_t *)photo_settings())[OUTER_BLACK] && live_view() && !magnified() && picture_find(&p);
    /* Another frame or another place on the screen: take the old one out first. */
    if (show && l->shown) show = !differ(&p.out, &l->window, sizeof p.out) && !differ(f, &l->framed, sizeof *f);
    else if (show) { l->window = p.out; l->framed = *f; }
    if (show != l->shown) {
        if (show) { overlay_attach(&l->overlay, true); if (!l->overlay.attached) return; }
        l->shown = show; l->drawn = now;
        overlay_redraw();
    } else if (show && now - l->drawn > AGAIN_US) { l->drawn = now; overlay_redraw(); }
    else if (!show && l->overlay.attached) {        /* taken out of every buffer of the screen first */
        if (overlay_clean(&l->overlay)) overlay_attach(&l->overlay, false); else overlay_redraw();
    }
}
#endif
