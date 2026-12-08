#include "capture_modes.h"

#include <stddef.h>

const struct fpl_hdr_quality_row fpl_hdr_quality_rows[2] = {
    {"HDR+DNG", FPL_HDR_CAPTURE_WITH_DNG},
    {"HDR", FPL_HDR_CAPTURE_JPEG},
};
const char fpl_hdr_quality_menu_key[] = "MV_fpL_HDRQuality";

enum { MODE_BITS = 2, MODE_MASK = (1u << MODE_BITS) - 1u };

static void publish_mode(struct fpl_hdr_quality *menu, enum fpl_hdr_capture_mode mode)
{
    const unsigned previous = atomic_load_explicit(&menu->selection, memory_order_relaxed);
    const unsigned revision = (previous & ~MODE_MASK) + (1u << MODE_BITS);
    atomic_store_explicit(&menu->selection, revision | (unsigned)mode, memory_order_release);
}

static uint32_t factory_for_mode(const struct fpl_hdr_quality *menu,
                                 enum fpl_hdr_capture_mode mode)
{
    return mode == FPL_HDR_CAPTURE_JPEG ? menu->jpeg_fine : menu->dng_jpeg;
}

static uint32_t row_for_mode(const struct fpl_hdr_quality *menu,
                             enum fpl_hdr_capture_mode mode, uint32_t factory)
{
    if (mode == FPL_HDR_CAPTURE_STOCK)
        return factory;
    return menu->factory_count + (mode == FPL_HDR_CAPTURE_JPEG ? 1u : 0u);
}

static int factory_read(const struct fpl_hdr_quality *menu, uint32_t *value)
{
    return menu->ops.get_factory_quality(menu->ops.context, value) ||
           *value >= menu->factory_count ? -1 : 0;
}

static int factory_set(const struct fpl_hdr_quality *menu, uint32_t value)
{
    uint32_t readback;
    if (menu->ops.set_factory_quality(menu->ops.context, value) != 0)
        return -1;
    return factory_read(menu, &readback) == 0 && readback == value ? 0 : -1;
}

int fpl_hdr_quality_init(struct fpl_hdr_quality *menu, const struct fpl_hdr_quality_ops *ops,
                         uint32_t factory_count, uint32_t jpeg_fine, uint32_t dng_jpeg)
{
    if (!menu || !ops || !ops->editable || !ops->get_factory_quality ||
        !ops->set_factory_quality || !ops->publish_row || factory_count > 32u ||
        jpeg_fine >= factory_count || dng_jpeg >= factory_count || jpeg_fine == dng_jpeg)
        return -1;
    menu->ops = *ops;
    menu->factory_count = factory_count;
    menu->jpeg_fine = jpeg_fine;
    menu->dng_jpeg = dng_jpeg;
    atomic_init(&menu->selection, FPL_HDR_CAPTURE_STOCK);
    return fpl_hdr_quality_sync(menu);
}

static enum fpl_hdr_capture_mode resolve_mode(const struct fpl_hdr_quality *menu,
                                              unsigned selection, uint32_t factory_quality)
{
    const enum fpl_hdr_capture_mode mode = selection & MODE_MASK;
    if (mode == FPL_HDR_CAPTURE_STOCK || factory_quality != factory_for_mode(menu, mode))
        return FPL_HDR_CAPTURE_STOCK;
    return mode;
}

enum fpl_hdr_capture_mode fpl_hdr_quality_capture(const struct fpl_hdr_quality *menu,
                                                  uint32_t factory_quality)
{
    const unsigned selection = atomic_load_explicit(&menu->selection, memory_order_acquire);
    return resolve_mode(menu, selection, factory_quality);
}

struct fpl_hdr_shot_quality fpl_hdr_quality_for_shot(const struct fpl_hdr_quality_source *source,
                                                    uintptr_t capture_request)
{
    struct fpl_hdr_shot_quality shot = {.mode = FPL_HDR_CAPTURE_STOCK};
    if (!capture_request || !source || !source->menu || !source->get_capture_quality)
        return shot;

    const struct fpl_hdr_quality *menu = source->menu;
    const unsigned before = atomic_load_explicit(&menu->selection, memory_order_acquire);
    uint32_t factory_quality;
    if (!source->get_capture_quality(source->context, capture_request, &factory_quality) ||
        factory_quality >= menu->factory_count)
        return shot;
    shot.factory_known = true;
    shot.factory_quality = factory_quality;
    if (before == atomic_load_explicit(&menu->selection, memory_order_acquire))
        shot.mode = resolve_mode(menu, before, factory_quality);
    return shot;
}

int fpl_hdr_quality_sync(struct fpl_hdr_quality *menu)
{
    uint32_t factory;
    if (factory_read(menu, &factory) != 0) {
        publish_mode(menu, FPL_HDR_CAPTURE_STOCK);
        return -1;
    }
    enum fpl_hdr_capture_mode mode = fpl_hdr_quality_capture(menu, factory);
    if (menu->ops.publish_row(menu->ops.context, row_for_mode(menu, mode, factory)) != 0) {
        publish_mode(menu, FPL_HDR_CAPTURE_STOCK);
        return -1;
    }
    publish_mode(menu, mode);
    return 0;
}

int fpl_hdr_quality_select(struct fpl_hdr_quality *menu, uint32_t row)
{
    if (row >= menu->factory_count + 2u || !menu->ops.editable(menu->ops.context))
        return -1;
    uint32_t old_factory;
    if (factory_read(menu, &old_factory) != 0) {
        publish_mode(menu, FPL_HDR_CAPTURE_STOCK);
        return -1;
    }
    enum fpl_hdr_capture_mode old_mode = fpl_hdr_quality_capture(menu, old_factory);
    enum fpl_hdr_capture_mode mode = row < menu->factory_count ? FPL_HDR_CAPTURE_STOCK :
                                 fpl_hdr_quality_rows[row - menu->factory_count].mode;
    uint32_t factory = mode == FPL_HDR_CAPTURE_STOCK ? row : factory_for_mode(menu, mode);

    /* Keep HDR off until both the factory file plan and the menu acknowledge the choice. */
    publish_mode(menu, FPL_HDR_CAPTURE_STOCK);
    if ((factory == old_factory || factory_set(menu, factory) == 0) &&
        menu->ops.publish_row(menu->ops.context, row) == 0) {
        publish_mode(menu, mode);
        return 0;
    }
    if ((factory == old_factory || factory_set(menu, old_factory) == 0) &&
        menu->ops.publish_row(menu->ops.context, row_for_mode(menu, old_mode, old_factory)) == 0) {
        publish_mode(menu, old_mode);
    }
    return -1;
}

int fpl_hdr_quality_menu_selected(void *context, uint32_t row)
{
    struct fpl_hdr_quality *menu = context;
    if (!menu)
        return -1;
    const int result = fpl_hdr_quality_select(menu, row);
    if (result)
        (void)fpl_hdr_quality_sync(menu);
    return result;
}
