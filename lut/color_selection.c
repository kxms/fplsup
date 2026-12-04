#include "color_selection.h"

uint32_t fpl_lut_color_select(struct fpl_lut_color_selection *selection,
                              uint32_t row, uint32_t stock_native)
{
    const bool custom = row == FPL_LUT_COLOR_ROW;
    selection->pending = custom ? FPL_LUT_COLOR_ENABLE : FPL_LUT_COLOR_STOCK;
    selection->expected_native = custom ? FPL_LUT_COLOR_PROXY : stock_native;
    return selection->expected_native;
}

void fpl_lut_color_cancel(struct fpl_lut_color_selection *selection)
{
    selection->pending = FPL_LUT_COLOR_NONE;
}

int fpl_lut_color_commit(struct fpl_lut_color_selection *selection,
                         uint32_t native, fpl_lut_color_apply apply, void *context)
{
    const enum fpl_lut_color_intent pending = selection->pending;
    fpl_lut_color_cancel(selection);
    if (pending == FPL_LUT_COLOR_NONE && native == FPL_LUT_COLOR_PROXY)
        return 0;
    if (pending != FPL_LUT_COLOR_NONE && native != selection->expected_native)
        return -1;

    const bool enable = pending == FPL_LUT_COLOR_ENABLE;
    if (enable == selection->enabled)
        return 0;
    if (!apply || !apply(context, enable))
        return -1;

    selection->enabled = enable;
    return 1;
}

uint32_t fpl_lut_color_readback(const struct fpl_lut_color_selection *selection,
                                uint32_t native, uint32_t stock_row)
{
    return selection->enabled && native == FPL_LUT_COLOR_PROXY
        ? FPL_LUT_COLOR_ROW : stock_row;
}

bool fpl_lut_color_transition(struct fpl_lut_color_selection *selection, uintptr_t setting,
                              uint32_t effective, fpl_lut_color_apply apply, void *context)
{
    return selection && setting == FPL_LUT_COLOR_SETTING &&
           fpl_lut_color_commit(selection, effective, apply, context) == 1;
}
