/* Steady values from phase readings, for features that show or judge them.
 *
 * Measured on an fp L: of the readings of one field every fourth is certain, and
 * those differ by a pixel and more from one to the next. So what counts is the
 * mean of the last few without the lowest and the highest. */
#ifndef FPL_FOLLOW_H
#define FPL_FOLLOW_H
#include "focus.h"

enum { LAST = 5, FRESH_MS = 900, STALE_US = 500000, GONE_US = 700000 };
struct place { int32_t smooth; uint32_t held; int16_t last[LAST]; uint16_t when[LAST]; uint32_t next; };

static SMALL int32_t size_of(int32_t v) { return v < 0 ? -v : v; }
static SMALL void words(void *to, const void *from, uint32_t bytes)     /* no memcpy or memset here */
{
    for (uint32_t i = 0; i < bytes / 4; i++) ((volatile uint32_t *)to)[i] = from ? ((const uint32_t *)from)[i] : 0;
}
static SMALL void place_forget(struct place *p) { words(p, 0, sizeof *p); }
static SMALL void follow(struct place *p, bool good, int32_t shift, uint32_t now)
{
    const uint32_t ms = now / 1000;
    if (good) {
        const uint32_t at = p->next++ % LAST;
        p->last[at] = (int16_t)(shift > 32767 ? 32767 : shift < -32767 ? -32767 : shift); p->when[at] = (uint16_t)ms;
    }
    int32_t least = 0x7fffffff, most = -0x7fffffff, sum = 0, n = 0;
    for (uint32_t i = 0; i < LAST && i < p->next; i++) {
        if ((uint16_t)(ms - p->when[i]) > FRESH_MS) continue;
        const int32_t v = p->last[i];
        n++; sum += v; least = v < least ? v : least; most = v > most ? v : most;
    }
    p->held = (uint32_t)n;
    if (!n) { p->next = 0; return; }
    p->smooth = n > 2 ? (sum - least - most) / (n - 2) : sum / n;
}
/* Stray readings can say "sharp" while the picture is a blur. */
static SMALL bool blurred(const struct place *p, const struct focus_rect *r, bool zoomed, uint32_t *blur)
{
    *blur = !zoomed && p->held && size_of(p->smooth) <= PHASE_ONE ? picture_blur(r) : 0;
    return *blur >= BLURRED;
}
/* Enlarged, a small part of the picture lies in one field, and that alone is
 * uncertain most of the time: then the fields above and below help. */
static SMALL bool look(const struct phase *p, const struct phase_map *m, const struct focus_rect *r, bool zoomed, struct focus_reading *out)
{
    if (phase_in(p, m, r, out, 0)) return true;
    if (!zoomed) return false;
    const uint32_t high = 3 * (uint32_t)m->h, middle = r->y + r->h / 2;
    const struct focus_rect more = {r->x, middle > high / 2 ? middle - high / 2 : 0, r->w, high};
    return phase_in(p, m, &more, out, 0);
}

/* From the whole picture to the part of it that is on the screen, and back. */
static SMALL uint32_t on_screen(uint32_t v, uint32_t from, uint32_t length)
{
    return v <= from ? 0 : v - from >= length ? 65536 : ((v - from) << 12) / (length >> 4);
}
static SMALL uint32_t in_picture(uint32_t v, uint32_t from, uint32_t length) { return from + ((v >> 2) * (length >> 2) >> 12); }
static SMALL void middle(struct focus_rect *r, uint32_t part)
{
    r->x += r->w * (part - 1) / (2 * part); r->w /= part; r->y += r->h * (part - 1) / (2 * part); r->h /= part;
}
static SMALL uint32_t clamp(uint32_t v, uint32_t size) { return v < size / 2 ? 0 : v > 65536 - size / 2 ? 65536 - size : v - size / 2; }
#endif
