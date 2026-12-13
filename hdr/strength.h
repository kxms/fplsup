#ifndef FPL_HDR_STRENGTH_H
#define FPL_HDR_STRENGTH_H

#include <stdint.h>

enum fpl_hdr_strength {
    FPL_HDR_STRENGTH_MILD = 0,
    FPL_HDR_STRENGTH_BRIGHT,
    FPL_HDR_STRENGTH_STRONG,
    FPL_HDR_STRENGTH_COUNT
};

enum fpl_hdr_jpeg_quality {
    FPL_HDR_JPEG_FINE = 0,
    FPL_HDR_JPEG_NORMAL,
    FPL_HDR_JPEG_BASIC,
    FPL_HDR_JPEG_QUALITY_COUNT
};

#define FPL_HDR_STRENGTH_PATH "\\FPLHDRV.CFG"
#define FPL_HDR_STRENGTH_MAGIC 0x56524448u
enum { FPL_HDR_STRENGTH_WORDS = 5 };

static inline void fpl_hdr_settings_encode(uint32_t strength, uint32_t quality,
                                            uint32_t words[FPL_HDR_STRENGTH_WORDS])
{
    words[0] = FPL_HDR_STRENGTH_MAGIC;
    words[1] = quality == FPL_HDR_JPEG_FINE ? 1u : 2u;
    words[2] = strength;
    words[3] = quality;
    words[4] = words[0] ^ words[1] ^ words[2] ^ words[3];
}

static inline int fpl_hdr_settings_decode(const uint32_t words[FPL_HDR_STRENGTH_WORDS],
                                           unsigned *strength, unsigned *quality)
{
    if (words[0] != FPL_HDR_STRENGTH_MAGIC || (words[1] != 1u && words[1] != 2u) ||
        words[2] >= FPL_HDR_STRENGTH_COUNT || words[3] >= FPL_HDR_JPEG_QUALITY_COUNT ||
        (words[1] == 1u && words[3] != FPL_HDR_JPEG_FINE) ||
        words[4] != (words[0] ^ words[1] ^ words[2] ^ words[3]))
        return 0;
    *strength = words[2];
    *quality = words[3];
    return 1;
}

#endif
