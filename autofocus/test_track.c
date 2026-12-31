/* Host test of the focus tracker with a simulated lens.
 * Readings arrive two frames late, are noisy and mixed while the lens moves.
 * usage: test_track */
#include "track.h"
#include "hold.h"
#include "track.c"
#include "hold.c"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FPS = 60, SETTLE = 2, DELAY = 2, SPEED = 60, DEPTH = 20 };
static uint64_t seed;
static double uniform(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (double)(seed >> 33) / 2147483648.0; }
static double noise(double sd) { double a = 0; for (int i = 0; i < 12; i++) a += uniform(); return sd * (a - 6); }

struct scene {
    double (*subject)(double);      /* lens position at which the subject is sharp */
    double (*other)(double);        /* something else in the area */
    double (*share)(double);        /* part of the readings that see the subject */
    double sd, reversals, bias; bool same, weak;
};
struct result { double worst, mean, busy; unsigned moves, switches; double switched, lens, turns; };

static struct result run(const struct scene *s, uint32_t mode, double seconds, double from, unsigned start_seed)
{
    struct track t; memset(&t, 0, sizeof t);
    struct result r; memset(&r, 0, sizeof r);
    double lens = s->subject(0) + s->bias * 0, target = lens, past[DELAY + 1]; int rest = 0, last = 0; unsigned n = 0;
    seed = 99 + start_seed;
    for (int i = 0; i <= DELAY; i++) past[i] = lens;
    track_begin(&t, 1, (int32_t)lens, s->bias != 0);
    for (int f = 1; f < seconds * FPS; f++) {
        const double now = f / (double)FPS, step = target - lens;
        lens += step > SPEED ? SPEED : step < -SPEED ? -SPEED : step;
        for (int i = DELAY; i; i--) past[i] = past[i - 1];
        past[0] = lens;
        rest = step != 0 ? 0 : rest + 1;
        const double error = fabs(s->subject(now) - lens);
        if (now >= from) { r.worst = fmax(r.worst, error); r.mean += error; n++; r.busy += step != 0; }
        if (rest <= SETTLE) { if (!rest) track_moved(&t); continue; }
        struct candidate c[12]; unsigned k = 0;
        const double then = now - DELAY / (double)FPS;
        for (int i = 0; i < 12; i++) {
            const bool on = (i + 0.5) / 12 < s->share(then);
            if (!on && !s->other) continue;
            const double at = on ? s->subject(then) + s->bias : s->other(then);
            c[k].steps = (int32_t)lround(at - past[DELAY] + noise(s->sd)); c[k++].weight = s->weak ? 0 : 30;
        }
        const struct track_input in = {(uint32_t)(now * 1e6), mode, (int32_t)lround(lens), DEPTH, s->same, k, c};
        int32_t goal = 0;
        const enum track_result x = track_step(&t, &in, &goal);
        if (x == TRACK_SWITCH) { r.switches++; r.switched = now; }
        if (x == TRACK_MOVE || x == TRACK_SWITCH) {
            const int side = goal > lens ? 1 : -1;
            if (now >= from) { r.moves++; r.turns += last && side != last; }
            last = side; target = goal; track_moved(&t);
        }
    }
    r.mean /= n; r.busy /= n; r.lens = lens;
    return r;
}
static double still(double t) { (void)t; return 1000; }
static double all(double t) { (void)t; return 1; }
static double walk(double t) { return t < 1 ? 1000 : 1000 + 100 * (t - 1); }            /* 5 depths a second */
static double hurry(double t) { return t < 1 ? 1000 : 1000 + 300 * (t - 1); }           /* 15 depths a second */
static double sway(double t) { return 1000 + 30 * sin(2 * M_PI * 0.5 * t); }            /* person rocking back and forth */
static double stop(double t) { return t < 1 ? 1000 : t < 3 ? 1000 + 100 * (t - 1) : 1200; }
static double leap(double t) { return t < 2 ? 1000 : 1100; }                            /* half a step closer at once */
static double behind(double t) { (void)t; return 1900; }
static double front(double t) { (void)t; return 300; }
static double part(double t) { (void)t; return 0.3; }                                   /* background fills most of the area */
static double passer(double t) { return t > 2 && t < 2.4 ? 0 : 1; }                     /* someone walks through */
static double gone(double t) { return t > 2 ? 0 : 1; }

int main(void)
{
    static const char *names[3] = {"balanced", "stable", "tracking"};
    static const double wait[3] = {0.5, 1.5, 0.2};
    for (uint32_t m = 0; m < 3; m++) {
        struct result r; double worst = 0, moves = 0, turns = 0, mean = 0;
#define CASE(...) const struct scene s = {__VA_ARGS__}; worst = moves = turns = mean = 0; \
        for (unsigned k = 0; k < 20; k++)
        { CASE(still, 0, all, 6, 0, 0, true, false) { r = run(&s, m, 20, 0, k); worst = fmax(worst, r.worst); moves += r.moves; assert(!r.switches); }
          printf("%-8s still, noisy: %.1f moves in 20 s, worst %.2f depths\n", names[m], moves / 20, worst / DEPTH); assert(moves / 20 < 2 && worst < DEPTH); }
        { CASE(still, 0, all, 14, 0, 0, true, false) { r = run(&s, m, 20, 0, k); worst = fmax(worst, r.worst); moves += r.moves; }
          printf("%-8s still, very noisy: %.1f moves in 20 s, worst %.2f depths\n", names[m], moves / 20, worst / DEPTH); assert(moves / 20 < 6 && worst < 1.6 * DEPTH); }
        { CASE(walk, 0, all, 6, 0, 0, true, false) { r = run(&s, m, 6, 1.5, k); worst = fmax(worst, r.worst); mean += r.mean; turns += r.turns; assert(!r.switches); }
          printf("%-8s walking: mean %.2f, worst %.2f depths, %.1f turns\n", names[m], mean / 20 / DEPTH, worst / DEPTH, turns / 20); assert(mean / 20 < DEPTH && worst < 2.2 * DEPTH); }
        { CASE(hurry, 0, all, 6, 0, 0, true, false) { r = run(&s, m, 6, 1.5, k); worst = fmax(worst, r.worst); mean += r.mean; turns += r.turns; }
          printf("%-8s hurrying: mean %.2f, worst %.2f depths, %.1f turns\n", names[m], mean / 20 / DEPTH, worst / DEPTH, turns / 20); assert(mean / 20 < 1.6 * DEPTH); }
        { CASE(sway, 0, all, 6, 0, 0, true, false) { r = run(&s, m, 10, 0.5, k); worst = fmax(worst, r.worst); mean += r.mean; assert(!r.switches); }
          printf("%-8s swaying: mean %.2f, worst %.2f depths\n", names[m], mean / 20 / DEPTH, worst / DEPTH); assert(mean / 20 < DEPTH && worst < 2.2 * DEPTH); }
        { CASE(stop, 0, all, 6, 0, 0, true, false) { r = run(&s, m, 6, 3.5, k); worst = fmax(worst, r.worst); turns += r.turns; }
          printf("%-8s stops walking: worst %.2f depths after 0.5 s, %.1f turns\n", names[m], worst / DEPTH, turns / 20); assert(worst < 1.3 * DEPTH && turns / 20 < 2); }
        { CASE(leap, 0, all, 6, 0, 0, true, false) { r = run(&s, m, 4, 2.3, k); worst = fmax(worst, r.worst); }
          printf("%-8s moves half a step: worst %.2f depths after 0.3 s\n", names[m], worst / DEPTH); assert(worst < 1.3 * DEPTH); }
        { CASE(still, behind, part, 6, 0, 0, true, false) { r = run(&s, m, 20, 0, k); worst = fmax(worst, r.worst); assert(!r.switches); }
          printf("%-8s background fills 70%%: stays, worst %.2f depths\n", names[m], worst / DEPTH); assert(worst < DEPTH); }
        { CASE(still, front, passer, 6, 0, 0, false, false) { r = run(&s, m, 5, 0, k); worst = fmax(worst, r.worst); moves += r.switches; if (m < 2) assert(!r.switches); }
          printf("%-8s someone passes for 0.4 s: %.1f switches\n", names[m], moves / 20); }
        { CASE(still, front, gone, 6, 0, 0, false, false) { r = run(&s, m, 6, 5, k); assert(r.switches == 1 && fabs(r.lens - 300) < DEPTH); worst = fmax(worst, r.switched - 2); assert(fabs(r.switched - 2 - wait[m]) < 0.1); }
          printf("%-8s new subject stays: focus switches after %.2f s\n", names[m], worst); }
        { CASE(still, 0, all, 4, 0, 45, true, false) { r = run(&s, m, 10, 0, k); worst = fmax(worst, r.worst); }
          printf("%-8s phase offset of 2.2 depths after a contrast run: worst %.2f depths\n", names[m], worst / DEPTH); assert(worst < DEPTH); }
        { CASE(sway, 0, all, 14, 0, 0, true, true) { r = run(&s, m, 20, 1, k); worst = fmax(worst, r.worst); mean += r.mean; assert(!r.switches); }
          printf("%-8s low light, weak readings, swaying: mean %.2f, worst %.2f depths\n", names[m], mean / 20 / DEPTH, worst / DEPTH); assert(mean / 20 < 1.2 * DEPTH); }
        /* Without phase detection: a run only after the picture changed and calmed down. */
        struct hold_state h = {0}; hold_begin(&h); unsigned runs = 0; uint32_t last = 0;
        for (uint32_t us = 2; us < 10000000; us += 16667) {
            const struct hold_input in = {us, m, false, us > 3000000 && us < 4000000, false};
            if (hold_check(&h, &in) == REFOCUS_SCENE) { runs++; last = us; hold_begin(&h); }
        }
        assert(runs >= 1 && runs <= 2 && last > 3200000 && last < 6000000);
    }
    puts("tracker: all cases hold");
    return 0;
}
