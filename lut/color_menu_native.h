#ifndef FPL_LUT_COLOR_MENU_NATIVE_H
#define FPL_LUT_COLOR_MENU_NATIVE_H

#include "color_selection.h"

/* Bind on the serialized UI dispatcher before exposing the extra row.
 * The owner keeps the callback and its context live while the adapters run. */
bool fpl_lut_color_menu_bind(fpl_lut_color_apply apply, void *context);
void fpl_lut_color_menu_cancel(void);
bool fpl_lut_color_menu_unbind(void);

/* fp L 3.02 native call-site interfaces. */
uint32_t fpl_lut_color_from_gui(void *settings, uint32_t row);
uint32_t fpl_lut_color_to_gui(void *settings, uint32_t native);
bool fpl_lut_color_effective(uintptr_t setting, uint32_t native);

#endif
