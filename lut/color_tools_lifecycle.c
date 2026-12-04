#include "color_tools_lifecycle.h"

static bool same_owner(const struct fpl_display_menu_resources *tools,
                       const struct fpl_lut_color_resources *color)
{
    return tools && color && color->shared_pool && tools->layout && color->layout &&
           tools->app == color->app && tools->reader == color->reader &&
           tools->index == color->index && tools->layout != color->layout &&
           tools->replacement_pool == color->replacement_pool &&
           tools->replacement_pool_bytes == color->replacement_pool_bytes;
}

int fpl_lut_color_tools_install(struct fpl_display_menu_resources *tools,
                               struct fpl_lut_color_resources *color)
{
    if (!same_owner(tools, color))
        return -1;
    if (color->installed)
        return tools->installed && !tools->fault && !color->fault ? 0 : -1;
    int result = fpl_lut_color_resources_preflight(color);
    if (result)
        return result;
    if (!tools->installed) {
        result = fpl_display_menu_resources_install(tools);
        if (result)
            return result;
    }
    return fpl_lut_color_resources_install(color);
}

int fpl_lut_color_tools_restore(struct fpl_display_menu_resources *tools,
                               struct fpl_lut_color_resources *color)
{
    if (!same_owner(tools, color))
        return -1;
    int result = fpl_lut_color_resources_restore(color);
    if (result)
        return result;
    return fpl_display_menu_resources_restore(tools);
}
