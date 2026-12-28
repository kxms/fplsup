#include "hold.h"

/* Milliseconds: balanced, stable, tracking. */
static const uint16_t scene_ms[3] = {500, 1500, 250};   /* picture must be calm again this long */
static const uint16_t retry_ms[3] = {1200, 3000, 400};  /* after a failed run, doubling up to 8 times */

static bool passed(uint32_t from, uint32_t now, uint32_t ms) { return now - from >= ms * 1000u; }

void hold_begin(struct hold_state *h) { h->rest = h->changed = h->first = 0; }

enum refocus hold_check(struct hold_state *h, const struct hold_input *in)
{
    const uint32_t now = in->now | 1, mode = in->mode < 3 ? in->mode : 0;
    if (!h->rest) { h->rest = now; h->fails = in->failed ? h->fails + (h->fails < 4) : 0; }
    if (in->followed) { h->changed = h->first = 0; return REFOCUS_NO; }
    if (in->changed) { h->changed = now; if (!h->first) h->first = now; h->fails = h->fails > 1 ? 1 : h->fails; }
    if (h->first && (passed(h->changed, now, scene_ms[mode]) || passed(h->first, now, 3u * scene_ms[mode]))) return REFOCUS_SCENE;
    if (in->failed && passed(h->rest, now, (uint32_t)retry_ms[mode] << (h->fails ? h->fails - 1 : 0))) return REFOCUS_RETRY;
    return REFOCUS_NO;
}
