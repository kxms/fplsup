#include "develop_parameters.h"
#include "jft_recipe.h"

#define ARRAY_LENGTH(array) (sizeof(array) / sizeof((array)[0]))

_Static_assert(ARRAY_LENGTH(frozen_matrix) == FPL_LUT_MATRIX_WORDS, "matrix length");
_Static_assert(ARRAY_LENGTH(frozen_shape_curves) ==
               FPL_LUT_CURVE_CHANNELS * FPL_LUT_CURVE_CHANNEL_SIZE, "curve length");
_Static_assert(ARRAY_LENGTH(frozen_ceq) == FPL_LUT_CEQ_WORDS, "CEQ length");
_Static_assert(ARRAY_LENGTH(frozen_ycmat_Teal) == FPL_LUT_YCMAT_WORDS, "YCMAT length");
_Static_assert(ARRAY_LENGTH(jft_extra_values) ==
               FPL_LUT_CKNEE_WORDS + FPL_LUT_YGAM_WORDS, "CKNEE and YGAM length");

static const struct fpl_lut_develop_scalars scalars = {
    .ceq = frozen_ceq,
    .ycmat = frozen_ycmat_Teal,
    .cknee = jft_extra_values,
    .ygam = jft_extra_values + FPL_LUT_CKNEE_WORDS,
};

enum fpl_lut_matrix_result fpl_lut_prepare_matrix(
    unsigned bank, const uint32_t native[FPL_LUT_MATRIX_WORDS],
    uint32_t output[FPL_LUT_MATRIX_WORDS])
{
    enum { matrix_coefficients = 18, identity_coefficient = 512 };
    if (bank != 1)
        return bank == 0 ? FPL_LUT_MATRIX_SKIPPED : FPL_LUT_MATRIX_UNEXPECTED;

    for (unsigned i = 0; i < matrix_coefficients; ++i) {
        const uint32_t expected = i % 3 == 0 ? identity_coefficient : 0;
        if (native[i] != expected)
            return FPL_LUT_MATRIX_UNEXPECTED;
    }

    for (unsigned i = 0; i < matrix_coefficients; ++i)
        output[i] = frozen_matrix[i];
    for (unsigned i = matrix_coefficients; i < FPL_LUT_MATRIX_WORDS; ++i)
        output[i] = native[i];
    return FPL_LUT_MATRIX_PREPARED;
}

void fpl_lut_copy_curves(struct fpl_lut_curve_storage *storage)
{
    for (unsigned i = 0; i < ARRAY_LENGTH(frozen_shape_curves); ++i)
        storage->values[i] = frozen_shape_curves[i];
}

const struct fpl_lut_develop_scalars *fpl_lut_get_scalars(void)
{
    return &scalars;
}

void fpl_lut_prepare_ygam(volatile uint32_t fields[FPL_LUT_YGAM_FIELDS])
{
    const uint32_t *words = scalars.ygam;
    fields[0] = words[0] & 255u;
    fields[1] = (words[0] >> 8) & 255u;
    fields[2] = words[0] >> 16;
    for (unsigned i = 1; i < FPL_LUT_YGAM_WORDS - 1; ++i) {
        fields[2 * i + 1] = words[i] & 65535u;
        fields[2 * i + 2] = words[i] >> 16;
    }
    fields[FPL_LUT_YGAM_FIELDS - 1] = words[FPL_LUT_YGAM_WORDS - 1];
}
