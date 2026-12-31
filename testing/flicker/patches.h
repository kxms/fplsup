#ifndef FPL_FLICKER_PATCHES_H
#define FPL_FLICKER_PATCHES_H
#include <stdint.h>

/* Every site is one aligned word of fp L 3.02. */
enum { GROUP_SHUTTER, GROUPS };
struct patch { uint32_t address, stock, value, group; };

#define ONE(a, s, v, g) {a, s, v, g}

static const struct patch patches[] = {
    /* Flicker detected: also bring faster minimum shutter speeds down to
     * 1/100 or 1/120 (log2 time in 1/1024 stops). Aperture is untouched. */
    ONE(0xc0212034u, 0xba000005u, 0xe1a00000u, GROUP_SHUTTER),
    ONE(0xc090f200u, 7498, 7073, GROUP_SHUTTER),
    ONE(0xc090f288u, 9121, 7073, GROUP_SHUTTER),
    ONE(0xc090f28cu, 8097, 7073, GROUP_SHUTTER),
    ONE(0xc090f294u, 8852, 6803, GROUP_SHUTTER),
    ONE(0xc090f298u, 7827, 6803, GROUP_SHUTTER),
};
enum { PATCHES = sizeof patches / sizeof patches[0] };

/* Function entries replaced by a jump; the first two instructions move along. */
static const uint32_t still_entry[2] = {0xe92d4110u, 0xe24dd018u};
static const uint32_t exposure_entry[2] = {0xe92d4df0u, 0xe24dd004u};
enum { STILL_ENTRY = 0xc037fd60, EXPOSURE_ENTRY = 0xc0223a68 };
#endif
