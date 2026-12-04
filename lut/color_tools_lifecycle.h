#ifndef FPL_COLOR_TOOLS_LIFECYCLE_H
#define FPL_COLOR_TOOLS_LIFECYCLE_H

#include "color_menu_lifecycle.h"
#include "../display/menu_resources.h"

/* Both pages must already be prepared with the same shared pool. Call only
 * on the GUI owner. Keep both buffers alive until restore returns zero. */
int fpl_lut_color_tools_install(struct fpl_display_menu_resources *tools,
                               struct fpl_lut_color_resources *color);
int fpl_lut_color_tools_restore(struct fpl_display_menu_resources *tools,
                               struct fpl_lut_color_resources *color);

#endif
