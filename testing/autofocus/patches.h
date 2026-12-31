#ifndef FPL_AF_PATCHES_H
#define FPL_AF_PATCHES_H
#include <stdint.h>

/* Every site is one aligned word of fp L 3.02. value[] is indexed by AF-C mode
 * (balanced, stable, tracking); other groups use value[0]. */
enum { GROUP_AF, GROUP_FACE, GROUPS };
enum { AF_BALANCED, AF_STABLE, AF_TRACKING, AF_MODES };
struct patch { uint32_t address, stock, value[AF_MODES]; uint32_t group; };

#define MOV(rd, n)      (0xe3a00000u | (rd) << 12 | (n))
#define CMP(rn, n)      (0xe3500000u | (rn) << 16 | (n))
#define AF(a, rd, s, b, t, k) {a, MOV(rd, s), {MOV(rd, b), MOV(rd, t), MOV(rd, k)}, GROUP_AF}
#define ONE(a, s, v, g) {a, s, {v, v, v}, g}

static const struct patch patches[] = {
    /* Phase tracking has settled: drive to its target and hold (state 4),
     * instead of starting a contrast search there (state 2). */
    AF(0xc027e528u, 4, 2,   4, 4, 4),
    /* Tracking: frames in agreement before a move, then frames without a
     * usable phase reading before falling back to a contrast search. */
    AF(0xc0295978u, 3, 3,   3, 4, 2),
    AF(0xc0295980u, 3, 2,   2, 3, 1),
    AF(0xc0295988u, 3, 10,  16, 30, 12),
    AF(0xc0295990u, 3, 1,   3, 6, 2),
    /* How far two phase readings may differ and still agree. */
    AF(0xc0295940u, 3, 20,  40, 30, 60),
    /* Direction changes before a contrast search. */
    AF(0xc02959b8u, 3, 3,   5, 7, 4),
    /* Focus held: frames of contrast change, frames and size of brightness
     * change, then distance and frames of phase drift, before refocusing. */
    AF(0xc02957fcu, 1, 5,   8, 14, 5),
    AF(0xc029582cu, 1, 7,   12, 20, 7),
    AF(0xc029584cu, 1, 32,  48, 64, 32),
    AF(0xc02a2358u, 3, 40,  40, 56, 40),
    AF(0xc02a2360u, 3, 5,   6, 9, 3),
    /* Low light: phase detection stays allowed one stop further. */
    AF(0xc02a7440u, 4, 100, 50, 50, 50),
    AF(0xc02a74bcu, 4, 200, 100, 100, 100),
    AF(0xc02a74c8u, 4, 141, 71, 71, 71),
    ONE(0xc0278eacu, 0xe3500b02u, 0xe3500b01u, GROUP_AF),  /* down to EV 1, was 2 */
    ONE(0xc0278e1cu, 0xe3500e32u, 0xe3500e47u, GROUP_AF),  /* up to f/11, was f/8 */
    /* Camera shake level that stops phase tracking. */
    ONE(0xc027da94u, CMP(1, 3), CMP(1, 5), GROUP_AF),

    /* Half-pressed AF-C (task c0289f08): a run that failed or saw the subject
     * move goes to the "again?" check instead of starting over at once; camera
     * movement with a face no longer starts an endless contrast sweep; the
     * phase drive corrects from 2 depth units per step, was 7. */
    ONE(0xc028bdf8u, 0x0a000004u, 0x0a000008u, GROUP_AF),
    ONE(0xc028be0cu, 0x0a000003u, 0xea000003u, GROUP_AF),
    ONE(0xc02a48c8u, 0xebf8a1f8u, 0xe3a00000u, GROUP_AF),
    ONE(0xc02a4a44u, 0xe3a02007u, 0xe3a02002u, GROUP_AF),

    /* Face and eye: detector threshold (Thumb pair), runs a lost face is kept
     * (Thumb pair), frames a lost eye is kept, minimum confidence of eyes in
     * turned faces, and the area change in percent that restarts focus. */
    ONE(0xc0671094u, 0x900f2008u, 0x900f2006u, GROUP_FACE),
    ONE(0xc06745d4u, 0x20086120u, 0x200c6120u, GROUP_FACE),
    ONE(0xc05ab104u, CMP(12, 10), CMP(12, 16), GROUP_FACE),
    ONE(0xc05ab040u, CMP(5, 50), CMP(5, 35), GROUP_FACE),
    ONE(0xc05ab058u, CMP(5, 50), CMP(5, 35), GROUP_FACE),
    ONE(0xc05ab080u, CMP(5, 50), CMP(5, 35), GROUP_FACE),
    ONE(0xc0288538u, MOV(7, 2), MOV(7, 8), GROUP_FACE),
    ONE(0xc028853cu, MOV(10, 2), MOV(10, 8), GROUP_FACE),

};
enum { PATCHES = sizeof patches / sizeof patches[0] };

/* Function entries replaced by a jump; the first two instructions move along. */
static const uint32_t face_entry[2] = {0xe92d41f0u, 0xe24dd008u};
static const uint32_t eye_entry[2] = {0xe92d4df0u, 0xe24dd00cu};
static const uint32_t scene_entry[2] = {0xe92d4df0u, 0xe24dd010u};
static const uint32_t focus_entry[2] = {0xe92d4ff0u, 0xe24dd004u};
static const uint32_t finish_entry[2] = {0xe92d4030u, 0xe24dd01cu};
static const uint32_t frame_entry[2] = {0xe92d4ff0u, 0xe24dd004u};
static const uint32_t draw_entry[2] = {0xe92d4ff0u, 0xe24dd020u};
static const uint32_t erase_entry[2] = {0xe92d4030u, 0xe24dd008u};
static const uint32_t layer_entry[2] = {0xe92d4070u, 0xe24dd008u};
enum { FACE_ENTRY = 0xc02732a8, EYE_ENTRY = 0xc0273330,
       SCENE_ENTRY = 0xc0287618, FOCUS_ENTRY = 0xc028a6a0, FINISH_ENTRY = 0xc024ec30, FRAME_ENTRY = 0xc02a4848,
       DRAW_ENTRY = 0xc02f3760, ERASE_ENTRY = 0xc02fdc30, LAYER_ENTRY = 0xc02fdf08 };
#endif
