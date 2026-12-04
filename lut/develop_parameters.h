#ifndef FPL_DEVELOP_PARAMETERS_H
#define FPL_DEVELOP_PARAMETERS_H

#include <stdint.h>

enum {
    FPL_LUT_MATRIX_WORDS = 22,
    FPL_LUT_CURVE_CHANNELS = 3,
    FPL_LUT_CURVE_CHANNEL_SIZE = 2048,
    FPL_LUT_CEQ_WORDS = 337,
    FPL_LUT_YCMAT_WORDS = 24,
    FPL_LUT_CKNEE_WORDS = 4,
    FPL_LUT_YGAM_WORDS = 18,
    FPL_LUT_YGAM_FIELDS = 36,
    FPL_LUT_CURVE_ALIGNMENT = 64
};

enum fpl_lut_matrix_result {
    FPL_LUT_MATRIX_UNEXPECTED = -1,
    FPL_LUT_MATRIX_SKIPPED = 0,
    FPL_LUT_MATRIX_PREPARED = 1
};

struct fpl_lut_curve_storage {
    _Alignas(FPL_LUT_CURVE_ALIGNMENT)
    uint16_t values[FPL_LUT_CURVE_CHANNELS * FPL_LUT_CURVE_CHANNEL_SIZE];
};

struct fpl_lut_develop_scalars {
    const uint32_t *ceq;
    const uint32_t *ycmat;
    const uint32_t *cknee;
    const uint32_t *ygam;
};

/* Call after the adapter has identified the still-develop request. */
enum fpl_lut_matrix_result fpl_lut_prepare_matrix(
    unsigned bank, const uint32_t native[FPL_LUT_MATRIX_WORDS],
    uint32_t output[FPL_LUT_MATRIX_WORDS]);

/* The adapter owns the buffer and keeps it alive through ISP completion. */
void fpl_lut_copy_curves(struct fpl_lut_curve_storage *storage);
const struct fpl_lut_develop_scalars *fpl_lut_get_scalars(void);
void fpl_lut_prepare_ygam(volatile uint32_t fields[FPL_LUT_YGAM_FIELDS]);

#endif
