#ifndef FPL_LUT_COLOR_MENU_RESOURCE_H
#define FPL_LUT_COLOR_MENU_RESOURCE_H

#include <stdbool.h>
#include <stdint.h>

/* Borrowed native file view for fp L 3.02. The caller owns its UI lifetime. */
struct fpl_lut_color_file_view {
    uint32_t size;
    const uint8_t *payload;
    uint32_t state;
    uintptr_t owner;
};

bool fpl_lut_color_redirect_resource(struct fpl_lut_color_file_view *view);
/* fp L 3.02 resource-open adapter. Preserves the native success result. */
uint32_t fpl_lut_color_open_resource(struct fpl_lut_color_file_view *view,
                                    const char *name, void *reader);
uint32_t fpl_lut_color_close_resource(struct fpl_lut_color_file_view *view, void *reader);
/* Serialized on the resource owner thread. Stop preserves outstanding views. */
void fpl_lut_color_resources_stop_opening(void);
bool fpl_lut_color_resources_quiesced(void);
bool fpl_lut_color_resources_resume(void);

#endif
