/* Sharp or not, from phase readings. No camera calls here.
 *
 * Measured on an fp L: with nothing sharp in a field most readings are uncertain,
 * and those that are not jump by many pixels. Sooner or later one of them says
 * "sharp". A real subject gives readings that agree. So several in a row have to,
 * and a few missing ones in between do not matter. */
#ifndef FPL_CONFIRM_H
#define FPL_CONFIRM_H
#include <stdbool.h>
#include <stdint.h>

enum { AGREE = 3, MISSING = 3 /* in a row, before what was seen no longer counts */, LOST = 8 };
struct confirm { uint32_t in, out, missing, sharp; };
static __attribute__((unused)) void confirm_forget(struct confirm *c) { c->in = c->out = c->missing = c->sharp = 0; }
/* `away` is the distance from sharp without its sign. */
static __attribute__((unused)) bool confirm_step(struct confirm *c, bool good, int32_t away, int32_t zone)
{
    if (!good) {
        if (++c->missing >= MISSING) c->in = c->out = 0;
        if (c->missing >= LOST) c->sharp = 0;
        return c->sharp;
    }
    c->missing = 0;
    if (away <= zone) { c->in++; c->out = 0; }
    else { c->in = 0; if (away > zone * 3 / 2) c->out++; }
    if (c->in >= AGREE) c->sharp = 1;
    if (c->out >= 2) c->sharp = 0;
    return c->sharp;
}
#endif
