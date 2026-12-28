#ifndef FPL_AF_TRACK_H
#define FPL_AF_TRACK_H
#include <stdbool.h>
#include <stdint.h>

/* Continuous focus: keeps one subject sharp with small, direct lens moves.
 * Distances are lens positions; "depth" is the depth of focus to one side. */
struct candidate { int32_t steps; int32_t weight; };    /* weight 0: weak reading */
enum { TRACK_CANDIDATES = 64, TRACK_RING = 8 };
struct track_input {
    uint32_t now;               /* microseconds */
    uint32_t mode;              /* 0 balanced, 1 stable, 2 tracking */
    int32_t lens, depth;
    bool same;                  /* the detector still sees the same face, eye or object */
    unsigned count;
    const struct candidate *candidate;
};
struct track {
    bool have, learn;           /* a subject is followed; learn its phase offset */
    uint32_t seen, other_at, moved_at, flips;
    int32_t position, other, bias, side;
    unsigned filled, rested;    /* readings kept; those since the lens last stopped */
    bool weak;
    struct { uint32_t at; int32_t position; } ring[TRACK_RING];
};
enum track_result { TRACK_BLIND, TRACK_HOLD, TRACK_OTHER, TRACK_MOVE, TRACK_SWITCH };
/* Follow what is sharp at this lens position. With learn, the lens got there by
 * contrast: a small phase offset is then the lens's own and not an error. */
void track_begin(struct track *, uint32_t now, int32_t lens, bool learn);
/* Forget the subject: take the best supported one. */
void track_free(struct track *);
/* The lens moved: readings start afresh, the movement history stays. */
void track_moved(struct track *);
/* One valid reading at rest. *target is set for MOVE and SWITCH. */
enum track_result track_step(struct track *, const struct track_input *, int32_t *target);
#endif
