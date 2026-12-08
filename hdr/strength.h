#ifndef FPL_HDR_STRENGTH_H
#define FPL_HDR_STRENGTH_H

#include <stdint.h>

enum fpl_hdr_strength {
    FPL_HDR_STRENGTH_MILD = 0,
    FPL_HDR_STRENGTH_BRIGHT,
    FPL_HDR_STRENGTH_STRONG,
    FPL_HDR_STRENGTH_COUNT
};

#define FPL_HDR_STRENGTH_PATH "\\FPLHDRV.CFG"
#define FPL_HDR_STRENGTH_MAGIC 0x56524448u
enum { FPL_HDR_STRENGTH_WORDS = 5 };

static inline void fpl_hdr_strength_encode(uint32_t strength, uint32_t words[FPL_HDR_STRENGTH_WORDS])
{
    words[0] = FPL_HDR_STRENGTH_MAGIC;
    words[1] = 1u;
    words[2] = strength;
    words[3] = 0u;
    words[4] = words[0] ^ words[1] ^ words[2];
}

static inline unsigned fpl_hdr_strength_decode(const uint32_t words[FPL_HDR_STRENGTH_WORDS])
{
    if (words[0] != FPL_HDR_STRENGTH_MAGIC || words[1] != 1u ||
        words[2] >= FPL_HDR_STRENGTH_COUNT || words[3] ||
        words[4] != (words[0] ^ words[1] ^ words[2]))
        return FPL_HDR_STRENGTH_COUNT;
    return words[2];
}

#endif
