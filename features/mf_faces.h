/* Face and eye detection in manual focus on fp L 3.02.
 *
 * The camera looks for faces only when it can use them for autofocus: c03a5f38
 * says "no autofocus" in manual focus, so c039fda0 does not start the detector and
 * c039b9c8 stops it. What it found last stays where every reader looks. With this
 * it goes on in manual focus, except in the enlarged view, where the detector
 * would see only a part of the picture. The camera then draws its own frame too.
 *
 * With AF+MF switched on, a turn of the ring puts up a mark "focused by hand" in
 * every focus mode (c039b7f0). It is meant for autofocus: until the shutter button
 * is pressed the detector is stopped, may not start and frames are hidden (c039b9c8,
 * c039fda0, c048e9f0). In manual focus that would be always. So the ring handler
 * finds AF+MF off there, and a mark from before, set in autofocus, is taken away.
 *
 * Started and stopped only from the camera's recording task, as the camera does.
 * Several features may bring this along; the first one does it for all. */
#ifndef FPL_MF_FACES_H
#define FPL_MF_FACES_H
#include "focus.h"

enum { FACES_GATE = 0xc03a5f38, FACES_TURN = 0xc03892a0, FACES_RING = 0xc039b818, FACES_AGAIN_US = 1000000 };
extern uint32_t *fpl_faces_word(void);
extern void fpl_faces_gate(void);
extern void fpl_faces_turn(void);
extern void fpl_faces_ring(void);
uint32_t fpl_faces_manual(void);
uint32_t fpl_faces_wanted(void);
void fpl_faces_step(uint32_t task);

uint32_t fpl_faces_wanted(void) { return focus_mode() == FOCUS_MF && !magnified(); }
/* Whether the detector should change: it runs where it should not, or the other way round. */
static SMALL bool faces_wrong(void) { return focus_mode() == FOCUS_MF && WORD(model() + 4 * FACE_SETTING) && faces_run() == magnified(); }
uint32_t fpl_faces_manual(void) { return focus_mode() == FOCUS_MF; }
enum { HAND_BLOCK = 0x7c, HAND_WORDS = 17, HAND_MARK = 0x85 };
static SMALL bool hand_mark(void) { return fpl_faces_wanted() && BYTE(faces_block() + HAND_MARK); }
/* As c039a870 changes its neighbor. */
static SMALL void hand_clear(void)
{
    const uint32_t from = faces_block() + HAND_BLOCK;
    uint32_t block[HAND_WORDS];
    for (unsigned i = 0; i < HAND_WORDS; i++) block[i] = WORD(from + 4 * i);
    ((uint8_t *)block)[HAND_MARK - HAND_BLOCK] = 0;
    CALL(void (*)(uint32_t, const uint32_t *), 0xc0017ca0u)(CALL(uint32_t (*)(void), 0xc00178d8u)(), block);
}
void fpl_faces_step(uint32_t task)
{
    const uint32_t state = WORD(task + 0x144), now = microseconds();
    uint32_t *const last = fpl_faces_word();
    if (state > 7 || !(state & 1)) return;                      /* only in live view, not while a photo is taken */
    if (hand_mark()) hand_clear();
    if (!faces_wrong()) return;
    const bool start = !faces_run();
    if (start && *last && now - *last < FACES_AGAIN_US) return;
    if (start) *last = now | 1;
    const uint32_t control = CALL(uint32_t (*)(void), 0xc0399ea8u)();
    CALL(void (*)(uint32_t), 0xc039ff88u)(control);             /* ends it and clears what was found */
    const uint32_t from[2] = {WORD(0xc0bc3d40), WORD(0xc0bc3d44)};
    if (start) CALL(void (*)(uint32_t, uint32_t, const uint32_t *), 0xc039fda0u)(control, 1, from);
}
/* From a feature's own task, now and then: the recording task may have nothing to
 * do. It gets the message the detector sends when it wants to be started again. */
static SMALL void faces_keep(uint32_t *asked)
{
    const uint32_t now = microseconds(), again = 1;
    if (!(faces_wrong() || hand_mark()) || (*asked && now - *asked < FACES_AGAIN_US / 2)) return;
    *asked = now | 1;
    CALL(uint32_t (*)(uint32_t, const uint32_t *), 0xc0399ae0u)(0, &again);
}
/* After switching on with manual focus the camera has made its frames while faces
 * were "off": they stay empty, and its recording task may keep the old "off" too. A
 * visit to the menu cures it, because everything is set up again when that setting
 * changes. So it is changed, off and on, when live view goes on for a while without
 * a detector or without real frames. Only a net below face_unlock() and face_ask(), which
 * do it at once. Only the feature that brought detection does it. */
enum { FRAME_DRAWER = 0xc343698c, FRAME_KIND_A = 0xc0b8b57c, FRAME_KIND_B = 0xc0b8aae0 };
struct faces_care { uint32_t since, tries; };
static SMALL bool frames_missing(void)
{
    for (unsigned i = 0; i < 2; i++) {
        const uint32_t layer = WORD(FRAME_DRAWER + 4 * i), kind = layer ? WORD(layer + 0x1c) : 0;
        if (kind == FRAME_KIND_A || kind == FRAME_KIND_B) return false;
    }
    return true;
}
static SMALL void faces_mend(struct faces_care *c, bool live)
{
    enum { WAIT_US = 1500000, TRIES = 4, OFF_MS = 100 };
    const uint32_t now = microseconds(), want = face_wanted();
    if (!live || magnified() || want < 1 || want > 2 || WORD(FACES_TURN + 4) != (uint32_t)(uintptr_t)fpl_faces_turn || !(faces_wrong() || frames_missing())) { c->since = 0; if (live) c->tries = 0; return; }
    if (!c->since) { c->since = now | 1; return; }
    if (c->tries >= TRIES || now - c->since < (uint32_t)WAIT_US << c->tries) return;
    c->tries++; c->since = now | 1;
    face_publish(0);
    pause_ms(OFF_MS);
    face_publish(want);
    /* The live view task sets itself up again, as when the enlarged view ends. A message. */
    CALL(void (*)(uint32_t, uint32_t), 0xc0371608u)(CALL(uint32_t (*)(void), 0xc0370f10u)(), 100);
}
static SMALL void faces_start(const struct service *svc)
{
    static const uint32_t gate[2] = {0xe92d4010u, 0xe1a04000u}, turn[2] = {0xe92d4170u, 0xe24dd0e4u}, ring[2] = {0xe5dcb1f4u, 0xe1a00004u};
    if (WORD(FACES_RING) == ring[0]) jump(svc, FACES_RING, ring, (void *)(uintptr_t)fpl_faces_ring);
    if (WORD(FACES_GATE) != gate[0] || WORD(FACES_TURN) != turn[0]) return;     /* another feature did it */
    if (jump(svc, FACES_TURN, turn, (void *)(uintptr_t)fpl_faces_turn)) jump(svc, FACES_GATE, gate, (void *)(uintptr_t)fpl_faces_gate);
}
#endif
