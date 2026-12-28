#ifndef FPL_BAND_H
#define FPL_BAND_H
#include <stdbool.h>
#include <stdint.h>

/* Row banding from flickering light in packed fp L Bayer data.
 * Only position-independent code and caller-owned memory. */
enum {
    BAND_STRIPS = 12, BAND_STRIP_PX = 256, BAND_ROWS_PER_BIN = 8,
    BAND_BINS = 800, BAND_HARMONICS = 4, BAND_SITES = 4,
};
/* Light periods over the full height. */
#define BAND_MAINS 40.0f
#define BAND_FASTEST 100.0f
/* Fine bands: rows are read in pairs, finer than the bins above. */
enum { FINE_STRIPS = 6, FINE_STRIP_PX = 96, FINE_PAIRS = 3200, FINE_REACH = 16, FINE_NODES = 9, FINE_HARMONICS = 3, FINE_COLUMNS = 24, FINE_TILES = 32,
       FINE_BLOCK = 64, FINE_FIRST = 90, FINE_STEP = 2, FINE_RATES = 600 };
enum band_mode { BAND_OFF, BAND_AUTO, BAND_ALWAYS };

struct band_image {
    uint8_t *data;
    uint32_t width, height, format;     /* 0 = 12-bit, 1 = 14-bit, 2 = 16-bit */
};
struct band_wave { float c[BAND_HARMONICS], s[BAND_HARMONICS]; };
struct band_model {
    float cycles;                       /* light periods over the full height */
    float strength;                     /* fundamental, 0.05 = +-5 percent */
    float score;                        /* fundamental over its own noise */
    struct band_wave site[BAND_SITES];  /* log light; CFA site = (row & 1) * 2 + (col & 1) */
};
/* Fast light. Several lamps, each with its own share of the light, shift the
 * bands from place to place: the wave itself is a map, kept in fine_work. */
struct fine_wave { float re, im; };
struct fine_model {
    float cycles, strength, score;      /* score: agreement between left and right, 1 = perfect */
    float over[FINE_HARMONICS];         /* typical strength of the rate and its overtones, 0 = not there */
    struct fine_wave site[BAND_SITES][FINE_HARMONICS];  /* each colour's share of the map */
};
typedef struct fine_wave fine_map[FINE_COLUMNS][FINE_NODES];
struct fine_work {
    int8_t strip[FINE_STRIPS][FINE_PAIRS];      /* deviation from the surroundings in 0.1 percent, -128 = unusable */
    union {
        struct { int16_t all[FINE_PAIRS]; float power[FINE_RATES]; };
        struct { fine_map map[FINE_HARMONICS]; union { float noise[FINE_HARMONICS][FINE_COLUMNS][FINE_NODES]; float take[FINE_COLUMNS][FINE_TILES]; }; };
    };
    union { uint16_t ring[FINE_STRIPS][64]; fine_map next; };
};
enum { ROWS_COLUMNS = 32, ROWS_PART = 512 };
struct rows_work { int16_t half[2][6400]; uint32_t ring[16][ROWS_COLUMNS]; };  /* 1/16 counts */
struct band_work {
    union {
        struct {
            uint16_t strip[BAND_STRIPS][BAND_BINS];
            float all[BAND_BINS], one[BAND_BINS], sum[BAND_BINS + 1];
        };
        struct fine_work fine;
        struct rows_work rows;
    };
};

bool band_supported(const struct band_image *);
uint32_t band_stride(const struct band_image *);
/* True only when one coherent light frequency explains the rows. */
bool band_find(const struct band_image *, enum band_mode, struct band_work *, struct band_model *);
void band_correct(const struct band_image *, const struct band_model *);
bool fine_find(const struct band_image *, struct fine_work *, struct fine_model *);
void fine_correct(const struct band_image *, const struct fine_work *, const struct fine_model *);
float rows_find(const struct band_image *, struct rows_work *);
void rows_correct(const struct band_image *, const struct rows_work *);
float band_level(const struct band_model *, unsigned site, uint32_t row, uint32_t height);
/* One row, gains in 1/16384. The camera uses the assembly form; both agree bit for bit. */
void band_row(uint8_t *row, uint32_t width, uint32_t format, int even, int odd);
void band_row_reference(uint8_t *row, uint32_t width, uint32_t format, int even, int odd);
#endif
