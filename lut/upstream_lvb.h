#ifndef FPL_UPSTREAM_LVB_H
#define FPL_UPSTREAM_LVB_H

#include <stdbool.h>
#include <stdint.h>

struct cols_rec {
    uint32_t n;
    struct { uint16_t off, _r; uint32_t val; } w[12];
};

struct lib_entry {
    uint8_t sha[8];
    uint32_t color, gamma, amount, matrix;
};

struct lvb_set {
    _Alignas(64) uint16_t tone[3][2048];
    uint32_t slots_raw[68], modes[72];
    uint8_t mat10[34 * 24], mat08[35 * 24];
    int32_t mat[9], mat1[9];
    struct cols_rec crec;
    uint32_t shift, jft, jstats[3];
    uint32_t knee, krec[4], ygam[18];
    uint8_t ycm[35 * 20], ceq[36 * 292];
};

struct lvb_mem {
    uint32_t list48[13];
    struct {
        uint32_t magic, claimed, on, pend, buf, t_off;
        uint32_t rec[2][4];
        uint32_t enables, switches, offs, restores;
    } kn;
};

struct sl_svc;

/* Caller holds the six CKNEE sites and serializes refresh. Keep memory
 * resident while the result is 0 (in use or restoring) or -1 (conflict).
 * A return of 1 indicates the hardware table fields are back to stock. */
bool fpl_upstream_lvb_knee_matches(const struct lvb_mem *memory);
int fpl_upstream_lvb_knee_step(struct lvb_mem *memory, const struct lvb_set *set,
                              const struct sl_svc *service);

/* Validate a card-loaded JFIT against the fp L parameter bounds. */
bool fpl_upstream_lvb_validate(const uint8_t *jft, uint32_t bytes);

/* Pass the JFIT v7 core with shift 0 and the selected library entry identity.
 * The caller owns both buffers and publishes the returned record separately. */
int fpl_upstream_lvb_build(struct lvb_mem *memory, struct lvb_set *set,
                           const uint8_t *jft, uint32_t bytes, const struct lib_entry *entry);

/* Prepare before publishing the Thumb entry. stock_thumb is the original
 * writer for replay, or its stock-instruction trampoline on camera. The
 * caller publishes the stub words before enabling the firmware entry. */
uintptr_t fpl_upstream_lvb_ygam_entry(uintptr_t stock_thumb);
void fpl_upstream_lvb_ygam_set(const struct lvb_set *set);

#endif
