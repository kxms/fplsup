#ifndef FPL_AF_HOLD_H
#define FPL_AF_HOLD_H
#include <stdbool.h>
#include <stdint.h>

/* When phase detection cannot follow (dark, plain subject, lens without it):
 * is a complete new focus run worth it? */
enum refocus { REFOCUS_NO, REFOCUS_SCENE, REFOCUS_RETRY };
struct hold_input {
    uint32_t now;           /* microseconds */
    uint32_t mode;          /* 0 balanced, 1 stable, 2 tracking */
    bool followed;          /* the tracker sees something to focus on */
    bool changed;           /* the camera's own check: the picture changed */
    bool failed;            /* the last focus run found nothing */
};
/* Times of 0 mean "never". */
struct hold_state { uint32_t rest, changed, first, fails; };
void hold_begin(struct hold_state *);
enum refocus hold_check(struct hold_state *, const struct hold_input *);
#endif
