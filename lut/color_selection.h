#ifndef FPL_LUT_COLOR_SELECTION_H
#define FPL_LUT_COLOR_SELECTION_H

#include <stdbool.h>
#include <stdint.h>

enum { FPL_LUT_COLOR_ROW = 16, FPL_LUT_COLOR_PROXY = 12 /* Native OFF, as in fpSup COL-Share. */ };
#define FPL_LUT_COLOR_SETTING UINT32_C(0xc31ab9a8)

enum fpl_lut_color_intent {
    FPL_LUT_COLOR_NONE,
    FPL_LUT_COLOR_STOCK,
    FPL_LUT_COLOR_ENABLE,
};

/* Owned by the serialized COLOR menu dispatcher. Zero initializes to stock. */
struct fpl_lut_color_selection {
    enum fpl_lut_color_intent pending;
    uint32_t expected_native;
    bool enabled;
};

typedef bool (*fpl_lut_color_apply)(void *context, bool enable);

uint32_t fpl_lut_color_select(struct fpl_lut_color_selection *selection,
                              uint32_t row, uint32_t stock_native);
void fpl_lut_color_cancel(struct fpl_lut_color_selection *selection);

/* -1: rejected, 0: unchanged, 1: applied and needs the native notification. */
int fpl_lut_color_commit(struct fpl_lut_color_selection *selection,
                         uint32_t native, fpl_lut_color_apply apply, void *context);
uint32_t fpl_lut_color_readback(const struct fpl_lut_color_selection *selection,
                                uint32_t native, uint32_t stock_row);

/* True requests notification even when the stock value stayed the same. */
bool fpl_lut_color_transition(struct fpl_lut_color_selection *selection, uintptr_t setting,
                              uint32_t effective, fpl_lut_color_apply apply, void *context);

#endif
