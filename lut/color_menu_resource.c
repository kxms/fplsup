#include "color_menu_resource.h"

#include <stddef.h>

#if UINTPTR_MAX == UINT32_MAX
_Static_assert(offsetof(struct fpl_lut_color_file_view, owner) == 12, "Native file view ABI");
#endif

struct color_model {
    uintptr_t stock_address;
    uint32_t stock_size;
    const uint8_t *payload;
    uint32_t size;
};

#include "color_menu_payload.h"

enum { MAX_COLOR_VIEWS = 8 };
static struct fpl_lut_color_file_view *open_views[MAX_COLOR_VIEWS];
static bool accepting_views = true;

bool fpl_lut_color_redirect_resource(struct fpl_lut_color_file_view *view)
{
    if (!view || view->owner != 0xc2e0ff8cu)
        return false;
    for (size_t index = 0; index < sizeof color_models / sizeof color_models[0]; ++index) {
        const struct color_model *model = &color_models[index];
        if ((uintptr_t)view->payload == model->stock_address && view->size == model->stock_size) {
            view->payload = model->payload;
            view->size = model->size;
            return true;
        }
    }
    return false;
}

uint32_t fpl_lut_color_open_resource(struct fpl_lut_color_file_view *view,
                                    const char *name, void *reader)
{
    if (!view)
        return 0;
    unsigned free_slot = MAX_COLOR_VIEWS;
    for (unsigned i = 0; i < MAX_COLOR_VIEWS; ++i) {
        if (open_views[i] == view)
            return 0;
        if (!open_views[i])
            free_slot = i;
    }
    const uint32_t result = ((uint32_t (*)(struct fpl_lut_color_file_view *,
                                          const char *, void *))(uintptr_t)0xc05e1d99u)(
                                              view, name, reader);
    if (result && accepting_views && free_slot < MAX_COLOR_VIEWS &&
        fpl_lut_color_redirect_resource(view))
        open_views[free_slot] = view;
    return result;
}

uint32_t fpl_lut_color_close_resource(struct fpl_lut_color_file_view *view, void *reader)
{
    if (!view)
        return 0;
    const uint32_t result = ((uint32_t (*)(struct fpl_lut_color_file_view *, void *))
                              (uintptr_t)0xc05e1de9u)(view, reader);
    if (result && !view->payload) {
        for (unsigned i = 0; i < MAX_COLOR_VIEWS; ++i)
            if (open_views[i] == view)
                open_views[i] = NULL;
    }
    return result;
}

void fpl_lut_color_resources_stop_opening(void)
{
    accepting_views = false;
}

bool fpl_lut_color_resources_quiesced(void)
{
    if (accepting_views)
        return false;
    for (unsigned i = 0; i < MAX_COLOR_VIEWS; ++i)
        if (open_views[i])
            return false;
    return true;
}

bool fpl_lut_color_resources_resume(void)
{
    if (!fpl_lut_color_resources_quiesced())
        return false;
    accepting_views = true;
    return true;
}
