#include "capture_modes.h"

#include <stddef.h>

const struct fpl_hdr_quality_row fpl_hdr_quality_rows[2] = {
    {"HDR+DNG", FPL_HDR_CAPTURE_WITH_DNG},
    {"HDR", FPL_HDR_CAPTURE_JPEG},
};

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
    atomic_init(&menu->active, FPL_HDR_CAPTURE_STOCK);
    return fpl_hdr_quality_sync(menu);
}

enum fpl_hdr_capture_mode fpl_hdr_quality_capture(const struct fpl_hdr_quality *menu,
                                                  uint32_t factory_quality)
{
    enum fpl_hdr_capture_mode mode = atomic_load_explicit(&menu->active, memory_order_acquire);
    if (mode == FPL_HDR_CAPTURE_STOCK || factory_quality != factory_for_mode(menu, mode))
        return FPL_HDR_CAPTURE_STOCK;
    return mode;
}

enum fpl_hdr_capture_mode fpl_hdr_quality_for_shot(const struct fpl_hdr_quality_source *source)
{
    uint32_t factory_quality;
    if (!source || !source->menu || !source->get_capture_quality ||
        !source->get_capture_quality(source->context, &factory_quality))
        return FPL_HDR_CAPTURE_STOCK;
    return fpl_hdr_quality_capture(source->menu, factory_quality);
}

int fpl_hdr_quality_sync(struct fpl_hdr_quality *menu)
{
    uint32_t factory;
    if (factory_read(menu, &factory) != 0) {
        atomic_store_explicit(&menu->active, FPL_HDR_CAPTURE_STOCK, memory_order_release);
        return -1;
    }
    enum fpl_hdr_capture_mode mode = fpl_hdr_quality_capture(menu, factory);
    atomic_store_explicit(&menu->active, mode, memory_order_release);
    if (menu->ops.publish_row(menu->ops.context, row_for_mode(menu, mode, factory)) != 0) {
        atomic_store_explicit(&menu->active, FPL_HDR_CAPTURE_STOCK, memory_order_release);
        return -1;
    }
    return 0;
}

int fpl_hdr_quality_select(struct fpl_hdr_quality *menu, uint32_t row)
{
    if (row >= menu->factory_count + 2u || !menu->ops.editable(menu->ops.context))
        return -1;
    uint32_t old_factory;
    if (factory_read(menu, &old_factory) != 0) {
        atomic_store_explicit(&menu->active, FPL_HDR_CAPTURE_STOCK, memory_order_release);
        return -1;
    }
    enum fpl_hdr_capture_mode old_mode = fpl_hdr_quality_capture(menu, old_factory);
    enum fpl_hdr_capture_mode mode = row < menu->factory_count ? FPL_HDR_CAPTURE_STOCK :
                                 fpl_hdr_quality_rows[row - menu->factory_count].mode;
    uint32_t factory = mode == FPL_HDR_CAPTURE_STOCK ? row : factory_for_mode(menu, mode);

    /* Keep HDR off until both the factory file plan and the menu acknowledge the choice. */
    atomic_store_explicit(&menu->active, FPL_HDR_CAPTURE_STOCK, memory_order_release);
    if ((factory == old_factory || factory_set(menu, factory) == 0) &&
        menu->ops.publish_row(menu->ops.context, row) == 0) {
        atomic_store_explicit(&menu->active, mode, memory_order_release);
        return 0;
    }
    if ((factory == old_factory || factory_set(menu, old_factory) == 0) &&
        menu->ops.publish_row(menu->ops.context, row_for_mode(menu, old_mode, old_factory)) == 0) {
        atomic_store_explicit(&menu->active, old_mode, memory_order_release);
    }
    return -1;
}
