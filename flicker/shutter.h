#ifndef FPL_SHUTTER_H
#define FPL_SHUTTER_H
#include <stdbool.h>
#include <stdint.h>

enum { RATE_100 = 6803, RATE_120 = 7073 };      /* pulses of lamps on 50 and 60 Hz mains, as `rate` below */

/* Exposure values of the camera, 1/1024 stops:
 * ev = correction + av + tv - sv, tv = log2(1 / seconds), sv = log2 gain. */
struct exposure { int32_t ev, av, tv, sv, correction, index, flags; };
struct exposure_range { int32_t tv_low, tv_high, sv_low, sv_high; };

/* Move the shutter to a whole number of light pulses and let ISO make up for
 * it. `rate` is the light's pulse rate in 1/1024 octaves above 1 Hz. */
void shutter_match(struct exposure *, const struct exposure_range *, int32_t rate);
/* Would a photo with this shutter show bands under this light? */
bool shutter_flickers(int32_t tv, int32_t rate);
/* Sensor clocks (72 MHz) per row of a still, 0 when unknown. */
uint32_t shutter_row_clocks(uint32_t width, uint32_t height, uint32_t format);
/* Pulse rate from light periods in the frame; mains snaps to exactly 100 or 120 Hz. */
float shutter_rate(float cycles, uint32_t height, uint32_t clocks);
#endif
