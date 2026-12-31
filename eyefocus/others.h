/* Several faces and eyes: which there are, and which one counts.
 *
 * The detector keeps up to five faces, best first: the largest, nearest to the
 * middle, nearest to the last one (c05a6f48). It looks for eyes only in the first.
 * So choosing another face means giving that one the best mark, and everything in the
 * camera that follows the first face goes along, autofocus too. */
#ifndef FPL_OTHERS_H
#define FPL_OTHERS_H
#include "follow.h"
#include "mf_faces.h"

enum { FACES = 5, FACE_EACH = 0x9c, BOX_EACH = 0x34, BOX_VALID = 0x30, BOX_RAW = 0x10 };
enum { TARGETS = FACES + 1 };
/* x, y, size: middle and size of its face as the detector counts, for the choice */
struct target { struct focus_rect at; uint32_t x, y, size, eye /* 1 or 2, 0 = a face */; };
struct targets { struct target one[TARGETS]; uint32_t count, main; };

/* What the user chose; written on the camera's menu task, read on the detector's. */
struct choice { volatile uint32_t on, x, y, size, eye, seen, hit; };
extern void fpl_set_choice(struct choice *);
extern struct choice *fpl_choice(void);
extern void fpl_rank_hook(void);
uint32_t fpl_face_rank(const uint32_t *face);
void fpl_eye_pick(uint32_t found, uint32_t eye);

enum { CHOICE_US = 3000000 };           /* not found for so long: the camera chooses again */
/* c05a6f48 gives a mark to every face of a picture. 0: the camera's own mark. */
uint32_t fpl_face_rank(const uint32_t *face)
{
    struct choice *c = fpl_choice();
    if (!c || !c->on) return 0;
    if (microseconds() - c->seen > CHOICE_US) { c->on = 0; return 0; }
    const int32_t dx = size_of((int32_t)(face[2] - c->x)), dy = size_of((int32_t)(face[3] - c->y)), near = (int32_t)(face[4] - face[4] / 4);
    /* Somebody nearer to the camera may stand right beside the chosen one. */
    if (dx >= near || dy >= near || size_of((int32_t)(face[4] - c->size)) > (int32_t)(c->size / 2)) return 0;
    c->hit = 1;
    return 0x40000000u - (uint32_t)(dx * dx + dy * dy);
}
/* c05a6ee0, after the faces and again after the eyes of the first one: which of the
 * boxes counts. The camera takes the eye it finds better; the user's choice goes first. */
void fpl_eye_pick(uint32_t found, uint32_t eye)
{
    struct choice *c = fpl_choice();
    if (c && c->on && c->hit) {
        const uint32_t size = WORD(found + 0xc + BOX_RAW + 8);
        c->x = WORD(found + 0xc + BOX_RAW) + size / 2; c->y = WORD(found + 0xc + BOX_RAW + 4) + size / 2; c->size = size;
        c->seen = microseconds(); c->hit = 0;
    }
    if (!BYTE(found + 8)) return;
    const bool one = BYTE(found + 0xc + BOX_EACH + BOX_VALID), two = BYTE(found + 0xc + 2 * BOX_EACH + BOX_VALID);
    if (!one && !two) WORD(found + 4) = 0;
    else if (eye == 1 || eye == 2) WORD(found + 4) = c && c->on && ((c->eye == 1 && one) || (c->eye == 2 && two)) ? c->eye : eye;
}

static SMALL void targets_add(struct targets *t, uint32_t block, uint32_t face, uint32_t eye)
{
    const uint32_t from = block + 0x284 + FACE_EACH * face, box = from + BOX_EACH * eye;
    struct target *n = t->one + t->count;
    if (!BYTE(box + BOX_VALID) || !face_place(block, box, &n->at)) return;
    n->size = WORD(from + BOX_RAW + 8);
    n->x = WORD(from + BOX_RAW) + n->size / 2; n->y = WORD(from + BOX_RAW + 4) + n->size / 2; n->eye = eye;
    t->count++;
}
/* The one the camera goes by first of all, at `main`. */
static SMALL void targets_read(struct targets *t)
{
    t->count = t->main = 0;
    if (focus_mode() == FOCUS_MF && !faces_run()) return;
    const uint32_t block = faces_block(), chosen = WORD(block + 0x27c);
    if (!BYTE(block + 0x280) || chosen > 2) return;
    targets_add(t, block, 0, chosen);
    if (!t->count) return;
    if (chosen) targets_add(t, block, 0, 3 - chosen);
    for (uint32_t i = 1; i < FACES; i++) targets_add(t, block, i, 0);
}
static SMALL uint32_t target_middle(const struct target *t) { return t->at.x + t->at.w / 2; }
/* The next one to the right or left; behind the last one it begins again. */
static SMALL uint32_t targets_next(const struct targets *t, bool right)
{
    uint32_t next = t->main, end = t->main;
    const uint32_t from = target_middle(t->one + t->main);
    for (uint32_t i = 0; i < t->count; i++) {
        const uint32_t x = target_middle(t->one + i);
        if (right ? x > from : x < from) { if (next == t->main || (right ? x < target_middle(t->one + next) : x > target_middle(t->one + next))) next = i; }
        if (right ? x < target_middle(t->one + end) : x > target_middle(t->one + end)) end = i;
    }
    return next == t->main ? end : next;
}
static SMALL void choice_make(struct choice *c, const struct target *t)
{
    c->on = 0; c->hit = 0;
    c->x = t->x; c->y = t->y; c->size = t->size; c->eye = t->eye; c->seen = microseconds();
    __atomic_store_n(&c->on, 1, __ATOMIC_RELEASE);
}
static SMALL bool choice_start(const struct service *svc, struct choice *c)
{
    static const uint32_t rank[2] = {0xe92d4df0u, 0xe24dd00cu}, eye[2] = {0xe52d4004u, 0xe1a0c000u};
    fpl_set_choice(c);
    return jump(svc, 0xc05a6ee0u, eye, (void *)(uintptr_t)fpl_eye_pick) && jump(svc, 0xc05a6f48u, rank, (void *)(uintptr_t)fpl_rank_hook);
}
#endif
