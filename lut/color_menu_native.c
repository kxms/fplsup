#include "color_menu_native.h"

extern uint32_t fpl_lut_stock_from_gui(void *settings, uint32_t row);
extern uint32_t fpl_lut_stock_to_gui(void *settings, uint32_t native);

static struct fpl_lut_color_selection selection;
static fpl_lut_color_apply apply_color;
static void *apply_context;
volatile uint32_t fpl_lut_color_diagnostic[8];

uint32_t fpl_lut_color_route_from_gui(void *settings, uint32_t row, uint32_t caller)
{
    ++fpl_lut_color_diagnostic[0];
    fpl_lut_color_diagnostic[1] = caller;
    fpl_lut_color_diagnostic[2] = row;
    const bool handled = caller == 0xc0564a6cu || caller == 0xc0569144u || caller == 0xc057d9d4u;
    const uint32_t value = handled ? fpl_lut_color_from_gui(settings, row) :
                                    fpl_lut_stock_from_gui(settings, row);
    fpl_lut_color_diagnostic[3] = value;
    return value;
}


bool fpl_lut_color_menu_bind(fpl_lut_color_apply apply, void *context)
{
    if (!apply || apply_color)
        return false;
    apply_color = apply;
    apply_context = context;
    return true;
}

void fpl_lut_color_menu_cancel(void)
{
    fpl_lut_color_cancel(&selection);
}

bool fpl_lut_color_menu_unbind(void)
{
    if (selection.enabled && !apply_color(apply_context, false))
        return false;
    selection = (struct fpl_lut_color_selection){0};
    apply_color = 0;
    apply_context = 0;
    return true;
}

extern uint32_t fpl_lut_stock_preview(void *, uint32_t);

uint32_t fpl_lut_color_route_preview(void *settings, uint32_t row, uint32_t caller)
{
    ++fpl_lut_color_diagnostic[0];
    fpl_lut_color_diagnostic[1] = caller;
    fpl_lut_color_diagnostic[2] = row;
    const uint32_t value = caller == 0xc0564ac4u ? fpl_lut_color_from_gui(settings, row) :
                                                 fpl_lut_stock_preview(settings, row);
    fpl_lut_color_diagnostic[3] = value;
    return value;
}

uint32_t fpl_lut_color_from_gui(void *settings, uint32_t row)
{
    if (!apply_color)
        return fpl_lut_stock_from_gui(settings, row);
    const uint32_t value = row == FPL_LUT_COLOR_ROW ? FPL_LUT_COLOR_PROXY :
                           fpl_lut_stock_from_gui(settings, row);
    return fpl_lut_color_select(&selection, row, value);
}

uint32_t fpl_lut_color_to_gui(void *settings, uint32_t native)
{
    return fpl_lut_color_readback(&selection, native, fpl_lut_stock_to_gui(settings, native));
}

bool fpl_lut_color_effective(uintptr_t setting, uint32_t native)
{
    ++fpl_lut_color_diagnostic[4];
    fpl_lut_color_diagnostic[5] = (uint32_t)setting;
    fpl_lut_color_diagnostic[6] = native;
    const bool changed = fpl_lut_color_transition(&selection, setting, native, apply_color, apply_context);
    fpl_lut_color_diagnostic[7] = (uint32_t)selection.enabled | (uint32_t)changed << 1;
    return changed;
}
