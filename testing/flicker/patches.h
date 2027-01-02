#ifndef FPL_FLICKER_PATCHES_H
#define FPL_FLICKER_PATCHES_H
#include <stdint.h>

/* Every site is one aligned word of fp L 3.02. */
struct patch { uint32_t address, stock, value; };

#define ONE(a, s, v) {a, s, v}

static const struct patch patches[] = {
    /* Flicker detected: also bring faster minimum shutter speeds down to
     * 1/100 or 1/120 (log2 time in 1/1024 stops). Aperture is untouched. */
    ONE(0xc0212034u, 0xba000005u, 0xe1a00000u),
    ONE(0xc090f200u, 7498, 7073),
    ONE(0xc090f288u, 9121, 7073),
    ONE(0xc090f28cu, 8097, 7073),
    ONE(0xc090f294u, 8852, 6803),
    ONE(0xc090f298u, 7827, 6803),
};
enum { PATCHES = sizeof patches / sizeof patches[0] };

/* Function entries replaced by a jump; the first two instructions move along. */
static const uint32_t still_entry[2] = {0xe92d4110u, 0xe24dd018u};
static const uint32_t exposure_entry[2] = {0xe92d4df0u, 0xe24dd004u};
static const uint32_t speed_entry[2] = {0xe92d48f0u, 0xe1a04000u};
static const uint32_t status_entry[2] = {0xe92d4bf0u, 0xe24dd0b4u};
enum { STILL_ENTRY = 0xc037fd60, EXPOSURE_ENTRY = 0xc0223a68, SPEED_ENTRY = 0xc05998b0, STATUS_ENTRY = 0xc048fbf0 };
#endif
