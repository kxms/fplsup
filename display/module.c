#include "runtime.h"
#include "menu_settings.h"
#include "menu_bridge.h"
#ifdef FPL_DISPLAY_MENU_NATIVE
#include "menu_native.h"
extern const uint8_t fpl_display_menu_page[], fpl_display_menu_page_end[];
extern const uint8_t fpl_display_menu_pool[], fpl_display_menu_pool_end[];
int fpl_plugin_display_menu_select(void *, uint32_t, uint32_t);
#endif
#include "../usb/resident/fpl-device-hdr/loader_api.h"
#include "../usb/resident/fpl-usb-debug/owned_task_api.h"

#include "../usb/resident/aux/aux_resident_call.h"
#include <stdatomic.h>
#ifdef FPL_REBUILD_LIVE_PAGES
#include "live_lut_page_payload.h"
#endif

#ifdef FPL_DISPLAY_HDR_QUALITY
enum hdr_menu_timing {
    HDR_TIMING_MAGIC = 32, HDR_MODULE_TICK, HDR_FIRST_IDLE_TICK,
    HDR_CORE_READY_TICK, HDR_UI_READY_TICK, HDR_GUI_WORK_US, HDR_TIMING_END,
};
_Static_assert(HDR_TIMING_END == 32 + FPL_HDR_MENU_TIMING_WORDS,
               "HDR menu timing must match the resident snapshot");
volatile uint32_t fpl_plugin_diag[HDR_TIMING_END] = {
    0x444d4846u, [HDR_TIMING_MAGIC] = FPL_HDR_MENU_TIMING_MAGIC,
};
#else
volatile uint32_t fpl_plugin_diag[32] = {0x444d4846u};
#endif
static struct fpl_display_runtime runtime;
static FplOwnedTaskApi *resident;
static _Atomic bool stopping;
static bool display_detached;
static bool render_enabled;
static bool tap_enabled;
static struct fpl_display_menu_bridge menu_bridge;
static uint32_t applied_menu_sequence;
#ifdef FPL_DISPLAY_MENU_NATIVE
static struct fpl_display_menu_native native_menu;
#ifdef FPL_DISPLAY_HDR_QUALITY
#include "hdr_quality_profile.h"
#include "../hdr/capture_menu_asset.h"
static struct fpl_hdr_menu_pages quality_pages;
static struct fpl_hdr_page_storage quality_storage;
static struct fpl_hdr_quality quality_menu;
static struct fpl_lut_resource_page quality_asset_pages[FPL_HDR_QUALITY_PAGES];
static struct color_page_edit quality_asset_edits[FPL_HDR_QUALITY_EDIT_CAPACITY];
static bool quality_menu_ready;

static uint32_t hdr_menu_tick(void)
{
    return ((uint32_t (*)(void))(uintptr_t)0xc0029320u)();
}

static void begin_hdr_menu_timing(void)
{
    fpl_plugin_diag[HDR_MODULE_TICK] = hdr_menu_tick();
    for (unsigned i = HDR_FIRST_IDLE_TICK; i < HDR_TIMING_END; ++i)
        fpl_plugin_diag[i] = 0;
}
#endif
#ifndef FPL_DISPLAY_OBSERVE_ONLY
#include "display_slots_platform.h"
static struct fpl_display_slots_platform slots_platform;
#endif
#ifdef FPL_DISPLAY_COLOR_RESOURCES
#include "../lut/color_menu_page.h"
static uint8_t color_page[FPL_COLOR_PAGE_BYTES];
static int (*resident_color_files)(const FplLoaderApi *, uint32_t);
static int set_color_files(void *context, uint32_t enabled)
{
    (void)context;
    return resident_color_files(&resident->api, enabled);
}
#endif
static int (*request_gui)(const FplLoaderApi *);
static const char *flip_menu_name, *tap_menu_name;
static uint32_t resident_menu_names[6];
#ifdef FPL_ICON_STATE_PROBE
static uint32_t resident_icon_query[3];
static uint32_t resident_icon_bytes;
#ifdef FPL_PAGE_BUFFER_PROBE
static uint32_t page_buffer_descriptor[4];
static bool page_buffer_sampled;
#ifdef FPL_INSTALL_LIVE_PAGES
static uint32_t live_buffer_address, live_prepared_mask, live_rebuilt_mask, live_last_layout;
static struct fpl_lut_color_resources live_resources[6];
#endif
#endif
#ifdef FPL_ICON_BIND_PROBE
static uint32_t resident_icon_bind_result = 0xffffffffu;
#ifdef FPL_ICON_IMAGE_PROBE
static uint32_t resident_icon_image_result = 0xffffffffu;
#endif
#endif
#endif
#endif

static void apply_menu_settings_on_frame(void);

#ifdef FPL_DISPLAY_MENU_NATIVE
static uint32_t native_read32(void *context, uint32_t address)
{ (void)context; return *(volatile const uint32_t *)(uintptr_t)address; }
static uint8_t native_read8(void *context, uint32_t address)
{ (void)context; return *(volatile const uint8_t *)(uintptr_t)address; }
static void native_write32(void *context, uint32_t address, uint32_t value)
{ (void)context; *(volatile uint32_t *)(uintptr_t)address = value; }
static void native_publish(void *context)
{ (void)context; ((void (*)(void))(uintptr_t)0xc000e91cu)(); }
static int32_t native_unload(void *context, uint32_t layout)
{ (void)context; return (int32_t)((uint32_t (*)(uint32_t))(uintptr_t)0xc05d5581u)(layout); }
static int32_t native_release_cache(void *context)
{ (void)context; ((void (*)(uint32_t))(uintptr_t)0xc05625b0u)(0xc37b6d1cu); return 0; }
static bool native_gui_owner(void *context)
{
    (void)context;
    const uint32_t implementation = *(volatile const uint32_t *)(uintptr_t)0xc3782aecu;
    if (implementation < 0xc3000000u || implementation > 0xc8000000u - 4u)
        return false;
    const uint32_t owner = *(volatile const uint32_t *)(uintptr_t)implementation;
    return owner && owner == ((uint32_t (*)(void))(uintptr_t)0xc0016b0cu)();
}
static bool native_owned_range(void *context, uint32_t address, uint32_t bytes)
{
#ifdef FPL_DISPLAY_HDR_QUALITY
    if (quality_storage.address && address >= quality_storage.address && bytes &&
        bytes <= quality_storage.bytes && address - quality_storage.address <= quality_storage.bytes - bytes)
        return true;
#endif
#ifdef FPL_INSTALL_LIVE_PAGES
    if (live_buffer_address && address >= live_buffer_address &&
        bytes <= FPL_PAGE_BUFFER_PROBE && address - live_buffer_address <= FPL_PAGE_BUFFER_PROBE - bytes)
        return true;
#endif
    struct fpl_display_menu_native *state = context;
    const uint32_t base = state ? state->api.module_base : 0;
    const uint32_t size = state ? state->api.module_bytes : 0;
    return bytes && size && address >= base && bytes <= size && address - base <= size - bytes;
}
static uint32_t menu_page(void) { return (uint32_t)(uintptr_t)fpl_display_menu_page; }
static uint32_t menu_page_bytes(void) { return (uint32_t)(fpl_display_menu_page_end - fpl_display_menu_page); }
static uint32_t menu_pool(void) { return (uint32_t)(uintptr_t)fpl_display_menu_pool; }
static uint32_t menu_pool_bytes(void) { return (uint32_t)(fpl_display_menu_pool_end - fpl_display_menu_pool); }
#ifdef FPL_DISPLAY_HDR_QUALITY
static bool native_pool_prefix_matches(void *context, uint32_t pool, uint32_t stock, uint32_t bytes)
{
    (void)context;
    const volatile uint32_t *left = (const volatile uint32_t *)(uintptr_t)pool;
    const volatile uint32_t *right = (const volatile uint32_t *)(uintptr_t)stock;
    for (uint32_t i = 0; i < bytes / sizeof(uint32_t); ++i)
        if (left[i] != right[i])
            return false;
    return true;
}

static uint32_t allocate_quality_pages(void *context, uint32_t bytes)
{
    (void)context;
    return resident->hdr_menu->allocate_pages(bytes);
}

static bool release_quality_pages(void *context, uint32_t address)
{
    (void)context;
    return address == quality_storage.address && resident->hdr_menu->release_pages(address);
}

static int sync_quality_menu(void *context, const struct fpl_hdr_quality_ops *ops)
{
    struct fpl_hdr_quality *menu = context;
    if (fpl_hdr_quality_init(menu, ops, 5u, FPL_302_JPEG_FINE, FPL_302_DNG_JPEG_FINE) != 0)
        return -1;
    fpl_hdr_quality_share(menu, resident->hdr_menu->selection);
    if (fpl_hdr_quality_restore(menu, &slots_platform.hdr_preference) != 0 &&
        fpl_hdr_quality_sync(menu) != 0)
        return -1;
    quality_menu_ready = true;
    return 0;
}

static int start_quality_menu(void *context, uint32_t app, uint32_t pool, uint32_t bytes)
{
    (void)context;
    const struct fpl_display_hdr_quality_profile *profile = &fpl_display_hdr_quality_profile;
    const struct fpl_lut_color_resource_api resources = {
        &native_menu, native_gui_owner, native_owned_range, native_read32, native_read8,
        native_write32, native_publish, native_unload, native_release_cache,
        native_pool_prefix_matches,
    };
    if (!quality_menu_ready || bytes != profile->pool.bytes)
        return -1;
    if (!resident->hdr_menu->register_icons(app)) {
        native_menu.registration_detail = 11u;
        return -1;
    }
    const int result = fpl_hdr_menu_pages_start(&quality_pages, &quality_storage, &resources,
                                               app, pool, &profile->pool, quality_asset_pages);
    native_menu.registration_detail = result == 0 ? 0u :
        10u | (quality_pages.phase << 8) | (quality_pages.page << 12) |
        ((uint32_t)quality_pages.pages[quality_pages.page].wait_reason << 16);
    return result;
}

static int stop_quality_menu(void *context)
{
    if (quality_menu_ready) {
        fpl_hdr_quality_share(context, NULL);
        quality_menu_ready = false;
    }
    return fpl_hdr_menu_pages_stop(&quality_pages, &quality_storage);
}
#endif

static bool setup_native_menu(void *base, uint32_t size)
{
#ifdef FPL_DISPLAY_HDR_QUALITY
    const struct fpl_display_hdr_quality_profile *profile = &fpl_display_hdr_quality_profile;
    const FplHdrMenuData *asset = resident->hdr_menu;
    if (!asset || !asset->menu_name || !asset->selection || !asset->allocate_pages || !asset->release_pages ||
        !asset->register_icons ||
        !profile->pages ||
        !profile->page_bytes || profile->page_bytes > 0x300000u ||
        profile->pool.bytes != menu_pool_bytes() || asset->asset_bytes != profile->asset_bytes ||
        quality_storage.address || quality_menu_ready)
        return false;
    for (unsigned i = 0; i < sizeof "MV_fpL_HDRQuality"; ++i)
        if (asset->menu_name[i] != fpl_hdr_quality_menu_key[i])
            return false;
    if (!fpl_hdr_menu_asset_read(asset->asset, asset->asset_bytes, profile->pool.bytes,
            profile->pages, quality_asset_pages, quality_asset_edits, FPL_HDR_QUALITY_EDIT_CAPACITY))
        return false;
    quality_storage = (struct fpl_hdr_page_storage){
        .allocate = allocate_quality_pages, .release = release_quality_pages, .bytes = profile->page_bytes,
    };
#endif
    const struct fpl_display_menu_resource_api resource_api = {
        &native_menu, native_gui_owner, native_owned_range, native_read32, native_read8,
        native_write32, native_publish, native_unload, native_release_cache,
    };
    const struct fpl_display_menu_native_api api = {
        .resource_api = resource_api,
        .context = (void *)fpl_plugin_diag,
        .module_base = (uint32_t)(uintptr_t)base,
        .module_bytes = size,
#ifdef FPL_DISPLAY_MENU_FEATURES
        .stable_desqueeze_name = (FPL_DISPLAY_MENU_FEATURES & (1u << FPL_DISPLAY_MENU_DESQUEEZE)) ?
                                 resident->display_menu_name : 0,
#else
        .stable_desqueeze_name = resident->display_menu_name,
#endif
        .stable_flip_name = flip_menu_name,
        .stable_tap_name = tap_menu_name,
        .page = menu_page, .page_bytes = menu_page_bytes,
        .pool = menu_pool, .pool_bytes = menu_pool_bytes,
#ifdef FPL_DISPLAY_COLOR_RESOURCES
        .color_page = (uint32_t)(uintptr_t)color_page,
        .set_color_files = set_color_files,
#endif
        .select = fpl_plugin_display_menu_select,
#ifdef FPL_DISPLAY_HDR_QUALITY
        .quality_context = &quality_menu,
        .quality_pages_start = start_quality_menu, .quality_pages_stop = stop_quality_menu,
        .stable_quality_name = asset->menu_name,
        .quality_select = fpl_hdr_quality_menu_selected, .quality_sync = sync_quality_menu,
#endif
    };
    fpl_display_menu_native_init(&native_menu, &api);
    return true;
}

#endif

enum display_diagnostic {
    DISPLAY_TOUCH_FILTERS = 2,
    DISPLAY_GEOMETRY_ACTION = 3,
    DISPLAY_FRAME_SEEN = 4,
    DISPLAY_FRAME_RESULT,
    DISPLAY_FRAME_COMMITTED,
    DISPLAY_TOUCH_SEEN,
    DISPLAY_TOUCH_ACCEPTED,
    DISPLAY_SQUEEZE_MILLI,
    DISPLAY_FLAGS,
    DISPLAY_FRAME_STAGE,
    DISPLAY_FRAME_SELECTOR,
    DISPLAY_FRAME_FORMAT,
    DISPLAY_FRAME_MASKS,
    DISPLAY_FRAME_LAYER,
    DISPLAY_FRAME_GEOMETRY,
    DISPLAY_FRAME_DETAIL_END = DISPLAY_FRAME_GEOMETRY + 6,
    DISPLAY_FRAME_TOTAL = DISPLAY_FRAME_DETAIL_END,
    DISPLAY_FRAME_APPLIED,
    DISPLAY_FRAME_LOCK_REJECTED,
    DISPLAY_FRAME_SNAPSHOT_REJECTED,
    DISPLAY_FRAME_ROUTE_REJECTED,
    DISPLAY_FRAME_UPDATE_REJECTED,
    DISPLAY_FRAME_ZOOM,
    DISPLAY_SINGLE_CONTACT_RECORDS,
    DISPLAY_MENU_INSTALL_STATE,
    DISPLAY_MENU_INSTALL_FLAGS,
    DISPLAY_REPORT_END,
};

enum {
    DISPLAY_MENU_NOT_OBSERVED,
    DISPLAY_MENU_NO_ARGUMENTS,
    DISPLAY_MENU_OTHER_ORIGIN,
    DISPLAY_MENU_VALID_EVENT,
    DISPLAY_MENU_DEFERRED,
    DISPLAY_MENU_INSTALLED,
    DISPLAY_MENU_FAILED,
};

_Static_assert(DISPLAY_REPORT_END <= sizeof fpl_plugin_diag / sizeof fpl_plugin_diag[0],
               "Display diagnostics must fit the resident snapshot");

#ifndef FPL_DISPLAY_OBSERVE_ONLY
static void report_frame_geometry(const struct fpl_display_frame *frame)
{
    struct fpl_picture_geometry geometry;
    if (frame->stage != FPL_DISPLAY_FRAME_UPDATE ||
        (!frame->geometry_action && frame->result != FPL_PREVIEW_UNAVAILABLE) ||
        !fpl_preview_read_picture(frame->descriptor, frame->size, &geometry))
        return;
    uint32_t taps = fpl_plugin_diag[DISPLAY_GEOMETRY_ACTION] >> 8;
    if (frame->geometry_action == FPL_DISPLAY_GEOMETRY_TAP && taps < 0x00ffffffu)
        ++taps;
    fpl_plugin_diag[DISPLAY_GEOMETRY_ACTION] = (taps << 8) | frame->geometry_action;
    fpl_plugin_diag[DISPLAY_FRAME_SELECTOR] = frame->output_selector;
    fpl_plugin_diag[DISPLAY_FRAME_FORMAT] = frame->output_format;
    fpl_plugin_diag[DISPLAY_FRAME_MASKS] = frame->geometry_action ? frame->cached_crop : frame->layer_masks;
    fpl_plugin_diag[DISPLAY_FRAME_LAYER] = geometry.logical_layer;
    for (unsigned i = 0; i < 2; ++i) {
        const struct fpl_picture_rect r = geometry.rectangles[i];
        fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY + i * 3] = r.frame_width | (uint32_t)r.frame_height << 16;
        fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY + i * 3 + 1] = r.width | (uint32_t)r.height << 16;
        fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY + i * 3 + 2] = r.x | (uint32_t)r.y << 16;
    }
}
#endif

static uint32_t on_frame(const struct aux_resident_call *call)
{
    const bool stop_requested = atomic_load_explicit(&stopping, memory_order_acquire);
    if (!stop_requested)
        apply_menu_settings_on_frame();
    const bool observe = !stop_requested;
    if (observe)
        fpl_plugin_diag[DISPLAY_FRAME_SEEN] = 1;
#ifdef FPL_DISPLAY_OBSERVE_ONLY
    (void)call;
    return 0;
#else
    if ((!render_enabled && !runtime.restore_pending) ||
        !call || !call->args[0] || !call->args[1])
        return 0;
    struct fpl_display_frame frame = {
        .dispatch = call->args[0], .descriptor = (uint8_t *)(uintptr_t)call->args[1],
        .size = 0x9c,
    };
    const uint32_t handled = fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_FRAME, &frame);
    if (observe) {
        ++fpl_plugin_diag[DISPLAY_FRAME_TOTAL];
        fpl_plugin_diag[DISPLAY_FRAME_RESULT] = frame.result + 1u;
        fpl_plugin_diag[DISPLAY_FRAME_STAGE] = frame.stage;
        report_frame_geometry(&frame);
        if (handled) {
            ++fpl_plugin_diag[DISPLAY_FRAME_APPLIED];
            fpl_plugin_diag[DISPLAY_FRAME_COMMITTED] = 1;
            fpl_plugin_diag[DISPLAY_FRAME_ZOOM] = runtime.controller.active.zoom;
        } else if (frame.stage >= FPL_DISPLAY_FRAME_LOCK && frame.stage <= FPL_DISPLAY_FRAME_UPDATE) {
            ++fpl_plugin_diag[DISPLAY_FRAME_LOCK_REJECTED + frame.stage - FPL_DISPLAY_FRAME_LOCK];
        }
    }
    return handled;
#endif
}

static uint32_t on_touch(const struct aux_resident_call *call)
{
    const bool observe = !atomic_load_explicit(&stopping, memory_order_acquire);
    if (observe)
        fpl_plugin_diag[DISPLAY_TOUCH_SEEN] = 1;
#ifdef FPL_DISPLAY_OBSERVE_ONLY
    (void)call;
    return 0;
#else
    if (!tap_enabled || !call || !call->args[0] || !call->args[1])
        return 0;
    uint8_t bytes[4];
    if (!runtime.controller.reader.read(runtime.controller.reader.context,
                                        0xc376082cu, bytes, sizeof bytes))
        return 0;
    const uint32_t rotated = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
                             (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
    if (rotated > 1)
        return 0;
    struct fpl_display_touch touch = {
        .record = (const uint8_t *)(uintptr_t)call->args[1], .size = 24,
        .rotated = rotated != 0,
        .timestamp_us = ((uint32_t (*)(void))(uintptr_t)0xc0029320u)(),
    };
    if (observe) {
        const unsigned contacts = fpl_preview_touch_contacts(touch.record, touch.size);
        if (contacts == 1)
            ++fpl_plugin_diag[DISPLAY_SINGLE_CONTACT_RECORDS];
    }
    const uint32_t handled = fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_TOUCH, &touch);
    if (observe && touch.rejected != FPL_TOUCH_READY)
        fpl_plugin_diag[DISPLAY_TOUCH_FILTERS] |= 1u << touch.rejected;
    if (observe && handled) {
        fpl_plugin_diag[DISPLAY_TOUCH_ACCEPTED] = 1;
    }
    return handled;
#endif
}

static void begin_report(struct fpl_display_menu_settings config)
{
    fpl_plugin_diag[DISPLAY_TOUCH_FILTERS] = 0;
    fpl_plugin_diag[DISPLAY_GEOMETRY_ACTION] = 0;
    for (unsigned i = DISPLAY_FRAME_SEEN; i < DISPLAY_SQUEEZE_MILLI; ++i)
        fpl_plugin_diag[i] = 0;
    fpl_plugin_diag[DISPLAY_SQUEEZE_MILLI] = config.squeeze_milli;
    fpl_plugin_diag[DISPLAY_FLAGS] = config.flags;
    for (unsigned i = DISPLAY_FRAME_STAGE; i < DISPLAY_REPORT_END; ++i)
        fpl_plugin_diag[i] = 0;
    render_enabled = config.squeeze_milli != 1000 || config.flags != 0;
    tap_enabled = (config.flags & 4u) != 0;
}

static void apply_menu_settings_on_frame(void)
{
    struct fpl_display_menu_settings config;
    uint32_t sequence;
    if (!fpl_display_menu_bridge_read(&menu_bridge, applied_menu_sequence,
                                      &sequence, &config))
        return;
    const struct fpl_display_settings settings = {
        .options = {config.squeeze_milli / 1000.0,
                    (config.flags & 1u) != 0, (config.flags & 2u) != 0},
        .tap_zoom_enabled = (config.flags & 4u) != 0,
    };
    if (fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_SETTINGS,
                                     (void *)&settings) &&
        fpl_display_menu_bridge_applied(&menu_bridge, sequence)) {
        applied_menu_sequence = sequence;
        render_enabled = config.squeeze_milli != 1000 || config.flags != 0;
        tap_enabled = (config.flags & 4u) != 0;
        fpl_plugin_diag[DISPLAY_SQUEEZE_MILLI] = config.squeeze_milli;
        fpl_plugin_diag[DISPLAY_FLAGS] = config.flags;
    }
}

/* Called by the native menu adapter on the serialized DrawMgr thread. It
 * only publishes a value; the picture callback applies it under display
 * synchronization on the next frame. */
int fpl_plugin_display_menu_select(void *context, uint32_t control, uint32_t selection)
{
    if (context != (void *)fpl_plugin_diag ||
        atomic_load_explicit(&stopping, memory_order_acquire) ||
        control > FPL_DISPLAY_MENU_TAP_ZOOM)
        return 0;
#if defined(FPL_DISPLAY_MENU_NATIVE) && !defined(FPL_DISPLAY_OBSERVE_ONLY)
    if (atomic_load_explicit(&slots_platform.task_active, memory_order_acquire))
        return fpl_display_slots_on_select(&slots_platform.slots,
            (enum fpl_display_menu_control)control, selection);
#endif
    return fpl_display_menu_bridge_select(&menu_bridge,
        (enum fpl_display_menu_control)control, selection);
}

#if defined(FPL_LUT_WINDOW_PROBE) || defined(FPL_LUT_RUNTIME)
#include "../usb/resident/aux/aux_task_window_snapshot.h"
#endif

#ifdef FPL_LUT_WINDOW_PROBE

static void sample_lut_window(void)
{
    if (fpl_plugin_diag[DISPLAY_FRAME_SELECTOR])
        return;
    uint32_t midr, l2;
    __asm__ volatile("mrc p15,0,%0,c0,c0,0" : "=r"(midr));
    __asm__ volatile("mrc p15,1,%0,c9,c0,2" : "=r"(l2));
    struct aux_task_window_result result = {0};
    uint32_t status = 1;
    if (midr == 0x410fc075u && !(l2 & 0x03000000u)) {
        const uint32_t mask = ((uint32_t (*)(void))(uintptr_t)0xc000ec14u)();
        status = 4;
        if ((mask & 0xdfu) == 0x13u &&
            !*(const volatile uint32_t *)(uintptr_t)0xc3033268u) {
            const uint32_t current = aux_task_window_current();
            status = current ? aux_task_window_validate(current, &result) : 5u;
        }
        ((void (*)(uint32_t))(uintptr_t)0xc000ec24u)(mask);
    }
    fpl_plugin_diag[DISPLAY_FRAME_FORMAT] = status;
    fpl_plugin_diag[DISPLAY_FRAME_MASKS] = result.yielded;
    fpl_plugin_diag[DISPLAY_FRAME_LAYER] = result.task;
    fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY] = result.status;
    __asm__ volatile("dmb ish" ::: "memory");
    fpl_plugin_diag[DISPLAY_FRAME_SELECTOR] = 0x31574c49u;  /* ILW1 */
}
#endif

#ifdef FPL_LUT_RUNTIME
#include "../lut/upstream_colshare.h"

#ifdef FPL_LUT_FROM_CARD
extern uint8_t fpl_jft[], fpl_jft_end[];
extern int fpl_lut_file_read(void *, const char *, void *, uint32_t);
static bool lut_recipe_loaded;

static void lut_load_recipe(void)
{
    /* The cold loader already uses a three-word native File object. */
    uint32_t object[3] = {0};
    const uint32_t bytes = (uint32_t)(fpl_jft_end - fpl_jft);
    lut_recipe_loaded = !fpl_upstream_cols_busy() &&
        fpl_lut_file_read(object, "\\fpSup\\LUTDATA\\ACTIVE.JFT", fpl_jft, bytes) == (int)bytes &&
        fpl_upstream_lvb_validate(fpl_jft, bytes);
}
#else
extern const uint8_t fpl_jft[], fpl_jft_end[];
#endif
static uint8_t lut_buffer[sizeof(struct fpl_upstream_lut_runtime) + 63];
static struct fpl_upstream_lut_runtime *lut_runtime;
static _Atomic bool lut_drained = true;
static bool lut_started, lut_guard_held;
static uint32_t lut_saved_mask;

static bool lut_enter_idle(void *context)
{
    if (lut_guard_held || !native_gui_owner(context))
        return false;
    uint32_t midr, l2;
    __asm__ volatile("mrc p15,0,%0,c0,c0,0" : "=r"(midr));
    __asm__ volatile("mrc p15,1,%0,c9,c0,2" : "=r"(l2));
    if (midr != 0x410fc075u || (l2 & 0x03000000u))
        return false;
    const uint32_t mask = ((uint32_t (*)(void))(uintptr_t)0xc000ec14u)();
    uint32_t current = 0;
    if ((mask & 0xdfu) == 0x13u && !*(const volatile uint32_t *)(uintptr_t)0xc3033268u)
        current = aux_task_window_current();
    struct aux_task_window_result window;
    if (!current || aux_task_window_validate(current, &window)) {
        ((void (*)(uint32_t))(uintptr_t)0xc000ec24u)(mask);
        return false;
    }
    lut_saved_mask = mask;
    lut_guard_held = true;
    return true;
}

static void lut_leave_idle(void *context)
{
    (void)context;
    lut_guard_held = false;
    ((void (*)(uint32_t))(uintptr_t)0xc000ec24u)(lut_saved_mask);
}

static const struct fpl_isp_table_api lut_api = {
    &native_menu, lut_enter_idle, lut_leave_idle, native_owned_range,
    native_read32, native_write32, native_publish,
};

static bool lut_start(void)
{
    if (lut_started)
        return true;
    if (lut_runtime->api && !fpl_upstream_lut_runtime_stop(lut_runtime))
        return false;
    atomic_store_explicit(&lut_drained, false, memory_order_release);
    lut_started = fpl_upstream_lut_runtime_start(lut_runtime, &lut_api, fpl_jft,
        (uint32_t)(fpl_jft_end - fpl_jft),
        (const struct lib_entry *)(const void *)(fpl_jft + 16),
        resident->api.journal, resident_menu_names[5]);
    return lut_started;
}

static bool lut_stop(void)
{
    if (lut_runtime->lut.bound)
        (void)fpl_upstream_lut_tick(&lut_runtime->lut);
    if (!fpl_upstream_lut_runtime_stop(lut_runtime))
        return false;
    lut_started = false;
    atomic_store_explicit(&lut_drained, true, memory_order_release);
    return true;
}
#endif

#ifdef FPL_INSTALL_LIVE_PAGES
static int live_pages_step(void)
{
    if (!native_gui_owner(NULL))
        return 1;
    extern uint32_t fpl_manager_release_pages(uint32_t *);
    extern uint32_t fpl_manager_sync_icon(const void *, uint32_t);
    uint32_t icon = resident_icon_query[0];
    if (icon < 0x80000000u)
        icon += 0x80000000u;
    if (atomic_load_explicit(&stopping, memory_order_acquire)) {
        for (unsigned i = 6; i; --i) {
            if (live_prepared_mask & (1u << (i - 1))) {
                const int result = fpl_lut_color_resources_restore(&live_resources[i - 1]);
                if (result)
                    return result;
            }
        }
        if (resident_icon_bytes)
            (void)fpl_manager_sync_icon((const void *)(uintptr_t)icon, 0);
        const int result = fpl_display_menu_native_stop_step(&native_menu);
        if (result)
            return result;
        if (!fpl_manager_release_pages(page_buffer_descriptor))
            return -1;
        live_buffer_address = 0;
        return 0;
    }
    if (!page_buffer_sampled)
        return 1;
    if (!live_buffer_address || live_rebuilt_mask != 0x3fu || !resident_icon_bytes)
        return -1;
    const int menu = fpl_display_menu_native_start_step(&native_menu);
    if (menu)
        return menu;
    const struct fpl_lut_color_resource_api api = {
        &native_menu, native_gui_owner, native_owned_range, native_read32, native_read8,
        native_write32, native_publish, native_unload, native_release_cache, NULL,
    };
    uint32_t offset = 0;
    for (unsigned i = 0; i < 6; ++i) {
        const struct fpl_lut_resource_page *page = &fpl_live_lut_pages[i];
        if (!(live_prepared_mask & (1u << i))) {
            if (!fpl_lut_resources_prepare_page(&live_resources[i], &api, native_menu.app,
                    live_buffer_address + offset, menu_pool(), menu_pool_bytes(), page))
                return -1;
            live_prepared_mask |= 1u << i;
        }
        offset += (page->page_bytes + 3u) & ~3u;
    }
    for (unsigned i = 0; i < 6; ++i) {
        if (!live_resources[i].installed) {
            const int result = fpl_lut_color_resources_preflight(&live_resources[i]);
            if (result)
                return result;
        }
    }
    for (unsigned i = 0; i < 6; ++i) {
        if (!live_resources[i].installed) {
            const int result = fpl_lut_color_resources_install(&live_resources[i]);
            if (result)
                return result;
        }
    }
    const uint32_t current = native_read32(NULL, native_menu.app + 0x84cu);
    if (current != live_last_layout) {
        live_last_layout = current;
        for (unsigned i = 0; i < 6; ++i) {
            if (current == live_resources[i].layout) {
                extern uint32_t fpl_manager_stock_icon(uint32_t *);
                extern uint32_t fpl_manager_set(const void *, uint32_t, uint32_t);
                uint32_t stock;
                if (!fpl_manager_stock_icon(&stock) ||
                    !fpl_manager_set((const void *)(uintptr_t)icon, 0, stock) ||
                    !fpl_manager_set((const void *)(uintptr_t)icon, 0, 26))
                    return -1;
                return 0;
            }
        }
    }
    const uint32_t synced = fpl_manager_sync_icon((const void *)(uintptr_t)icon, 1);
    fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY + 2] = synced;
    return synced ? 0 : -1;
}
#endif

static uint32_t on_gui(const struct aux_resident_call *call)
{
    if (!call || call->origin != FPL_DISPLAY_GUI_IDLE)
        return 0;
#ifdef FPL_LUT_RUNTIME
    if (!native_gui_owner(&native_menu))
        return 1;
#endif
    if (!atomic_load_explicit(&stopping, memory_order_acquire)) {
#ifdef FPL_LUT_WINDOW_PROBE
        if (native_gui_owner(NULL))
            sample_lut_window();
#endif
        fpl_plugin_diag[DISPLAY_MENU_INSTALL_STATE] = DISPLAY_MENU_VALID_EVENT;
        fpl_plugin_diag[DISPLAY_MENU_INSTALL_FLAGS] = 192u;
#ifdef FPL_ICON_STATE_PROBE
        extern uint32_t fpl_manager_stock_icon(uint32_t *);
        if (native_gui_owner(NULL)) {
            uint32_t value = 0xffffffffu;
            const uint32_t found = fpl_manager_stock_icon(&value);
            fpl_plugin_diag[DISPLAY_MENU_INSTALL_STATE] = 0x49434f00u | found;
            fpl_plugin_diag[DISPLAY_MENU_INSTALL_FLAGS] = value;
            fpl_plugin_diag[DISPLAY_TOUCH_FILTERS] = resident_icon_bytes;
#ifdef FPL_PAGE_BUFFER_PROBE
            extern uintptr_t fpl_manager_allocate_pages(uint32_t *, uint32_t);
            extern uint32_t fpl_manager_release_pages(uint32_t *);
            if (!page_buffer_sampled) {
                const uintptr_t address = fpl_manager_allocate_pages(page_buffer_descriptor,
                                                                    FPL_PAGE_BUFFER_PROBE);
#ifdef FPL_REBUILD_LIVE_PAGES
                uint32_t used = 0, rebuilt = 0;
                if (address >= 0x40000000u && address <= 0x80000000u - FPL_PAGE_BUFFER_PROBE) {
                    for (unsigned i = 0; i < sizeof fpl_live_lut_pages / sizeof fpl_live_lut_pages[0]; ++i) {
                        const struct fpl_lut_resource_page *page = &fpl_live_lut_pages[i];
                        if (page->page_bytes > FPL_PAGE_BUFFER_PROBE - used)
                            break;
                        uint8_t *output = (uint8_t *)(address + 0x80000000u + used);
                        if (!fpl_lut_build_resource_page(output, page->page_bytes, page->page_bytes,
                                (const uint8_t *)page->stock_address, page->stock_bytes,
                                page->edits, page->edit_count))
                            break;
                        rebuilt |= 1u << i;
                        used += (page->page_bytes + 3u) & ~3u;
                    }
                }
                fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY] = rebuilt;
                fpl_plugin_diag[DISPLAY_FRAME_GEOMETRY + 1] = used;
#endif
#ifdef FPL_INSTALL_LIVE_PAGES
                live_rebuilt_mask = rebuilt;
                live_buffer_address = (address >= 0x40000000u &&
                    address <= 0x80000000u - FPL_PAGE_BUFFER_PROBE) ? address + 0x80000000u : 0;
                const uint32_t released = 0;
#else
                const uint32_t released = fpl_manager_release_pages(page_buffer_descriptor);
#endif
                fpl_plugin_diag[DISPLAY_FRAME_SELECTOR] = 0x31465042u; /* BPF1 */
                fpl_plugin_diag[DISPLAY_FRAME_FORMAT] = FPL_PAGE_BUFFER_PROBE;
                fpl_plugin_diag[DISPLAY_FRAME_MASKS] = address;
                fpl_plugin_diag[DISPLAY_FRAME_LAYER] = released;
                page_buffer_sampled = true;
            }
#endif
#ifdef FPL_ICON_BIND_PROBE
            extern uint32_t fpl_manager_bind_resident_icon(const void *, uint32_t, uint32_t);
            if (found && resident_icon_bytes && resident_icon_bind_result == 0xffffffffu) {
                uint32_t address = resident_icon_query[0];
                if (address < 0x80000000u)
                    address += 0x80000000u;
                resident_icon_bind_result = fpl_manager_bind_resident_icon(
                    (const void *)(uintptr_t)address, resident_icon_bytes, value);
            }
            if (resident_icon_bind_result != 0xffffffffu)
                fpl_plugin_diag[DISPLAY_GEOMETRY_ACTION] = (256u + resident_icon_bind_result) << 8;
#ifdef FPL_ICON_IMAGE_PROBE
            extern uint32_t fpl_manager_load_resident_icons(const void *, uint32_t);
            if (!resident_icon_bind_result && resident_icon_image_result == 0xffffffffu) {
                uint32_t address = resident_icon_query[0];
                if (address < 0x80000000u)
                    address += 0x80000000u;
                resident_icon_image_result = fpl_manager_load_resident_icons(
                    (const void *)(uintptr_t)address, resident_icon_bytes);
            }
            if (resident_icon_image_result != 0xffffffffu)
                fpl_plugin_diag[DISPLAY_TOUCH_FILTERS] |= (resident_icon_image_result + 1u) << 16;
#endif
#endif
        }
#endif
    }
#ifdef FPL_DISPLAY_MENU_NATIVE
#ifdef FPL_INSTALL_LIVE_PAGES
    const int live_result = live_pages_step();
    uint32_t installed = 0;
    for (unsigned i = 0; i < 6; ++i)
        if (live_resources[i].installed)
            installed |= 1u << i;
    fpl_plugin_diag[DISPLAY_FRAME_SELECTOR] = 0x3147504cu; /* LPG1 */
    fpl_plugin_diag[DISPLAY_FRAME_FORMAT] = live_prepared_mask;
    fpl_plugin_diag[DISPLAY_FRAME_MASKS] = installed;
    fpl_plugin_diag[DISPLAY_FRAME_LAYER] = (uint32_t)live_result;
    return atomic_load_explicit(&stopping, memory_order_acquire) ? live_result != 0 : 1;
#endif
    if (atomic_load_explicit(&stopping, memory_order_acquire)) {
        const enum fpl_display_tools_tree tree = fpl_display_menu_tools_tree(&native_menu.resources);
        if (tree != FPL_TOOLS_TREE_UNOBSERVED)
            fpl_plugin_diag[DISPLAY_MENU_INSTALL_FLAGS] =
                (fpl_plugin_diag[DISPLAY_MENU_INSTALL_FLAGS] & 0x00ffffffu) |
                ((uint32_t)tree << 24);
        const int result = fpl_display_menu_native_stop_step(&native_menu);
#ifdef FPL_LUT_RUNTIME
        if (!result && !lut_stop())
            return 1;
#endif
        return result == 1;
    }
#ifndef FPL_DISPLAY_OBSERVE_ONLY
#ifdef FPL_DISPLAY_HDR_QUALITY
    if (atomic_load_explicit(&slots_platform.hdr_preference, memory_order_acquire) ==
        FPL_HDR_QUALITY_UNKNOWN) {
        fpl_plugin_diag[DISPLAY_MENU_INSTALL_STATE] = DISPLAY_MENU_DEFERRED;
        return 1;
    }
#endif
    {
        int result = 1;
#ifdef FPL_LUT_RUNTIME
#ifdef FPL_LUT_FROM_CARD
        if (!lut_recipe_loaded) {
            native_menu.registration_detail = 9u;
            result = -1;
        } else
#endif
        if (lut_start())
#endif
        {
#ifdef FPL_DISPLAY_HDR_QUALITY
            const bool pending = !native_menu.quality_pages_finished && !native_menu.fault;
            const uint32_t started = pending ? hdr_menu_tick() : 0;
            if (pending && !fpl_plugin_diag[HDR_FIRST_IDLE_TICK])
                fpl_plugin_diag[HDR_FIRST_IDLE_TICK] = started;
#endif
            result = fpl_display_menu_native_start_step(&native_menu);
#ifdef FPL_DISPLAY_HDR_QUALITY
            if (pending) {
                const uint32_t ended = hdr_menu_tick();
                fpl_plugin_diag[HDR_GUI_WORK_US] += ended - started;
                if (native_menu.quality_pages_installed && !fpl_plugin_diag[HDR_CORE_READY_TICK])
                    fpl_plugin_diag[HDR_CORE_READY_TICK] = ended;
                if (quality_pages.prepared == FPL_HDR_QUALITY_PAGES &&
                    quality_pages.pages[FPL_HDR_QUALITY_CORE_PAGES].installed &&
                    native_menu.quality_pages_finished && !native_menu.registration_detail)
                    fpl_plugin_diag[HDR_UI_READY_TICK] = ended;
            }
#endif
        }
        fpl_plugin_diag[DISPLAY_MENU_INSTALL_STATE] = result == 0 ? DISPLAY_MENU_INSTALLED :
            result == 1 ? DISPLAY_MENU_DEFERRED : DISPLAY_MENU_FAILED;
        uint32_t expected_subscriptions = tap_menu_name ? 7u : flip_menu_name ? 3u : 1u;
#ifdef FPL_DISPLAY_HDR_QUALITY
        expected_subscriptions |= 1u << FPL_DISPLAY_MENU_QUALITY_SLOT;
#endif
        fpl_plugin_diag[DISPLAY_MENU_INSTALL_FLAGS] =
            (native_menu.prepared ? 1u : 0u) |
            (native_menu.registered ? 2u : 0u) |
            (native_menu.subscribed == expected_subscriptions ? 4u : 0u) |
            (native_menu.installed || native_menu.resources.installed ? 8u : 0u) |
            (native_menu.fault || native_menu.resources.fault ? 16u : 0u) |
            (native_menu.resource_api.gui_owner(native_menu.resource_api.context) ? 32u : 0u) |
            192u | (native_menu.registration_detail << 8);
#ifdef FPL_LUT_RUNTIME
        extern volatile uint32_t fpl_lut_color_diagnostic[8];
        for (unsigned i = 0; i < 8; ++i)
            fpl_plugin_diag[DISPLAY_FRAME_FORMAT + i] = fpl_lut_color_diagnostic[i];
        fpl_plugin_diag[DISPLAY_FRAME_SELECTOR] = 0x3152434cu; /* LCR1 */
        if (lut_started && !fpl_upstream_lut_tick(&lut_runtime->lut))
            return 1;
        if (lut_started)
            return 1;  /* Maintain deferred restoration from later COLOR events. */
#endif
        return result == 1;
    }
#endif
#endif
    return 0;
}

static const uint32_t callbacks[FPL_RESIDENT_DISPLAY_CALLBACK_COUNT] = {
    (uint32_t)(uintptr_t)on_frame, (uint32_t)(uintptr_t)on_touch,
    (uint32_t)(uintptr_t)on_gui,
};
static uint32_t entries[FPL_RESIDENT_DISPLAY_CALLBACK_COUNT];

static int register_entries(void)
{
    return resident && resident->register_display &&
        ((int (*)(const FplLoaderApi *, const uint32_t *, uint32_t *))
          (uintptr_t)resident->register_display)(&resident->api, callbacks, entries);
}

static void stop(void *context)
{
    if (context != (void *)fpl_plugin_diag)
        return;
    atomic_store_explicit(&stopping, true, memory_order_release);
    (void)fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_STOP, &runtime);
#ifdef FPL_DISPLAY_MENU_NATIVE
    (void)request_gui(&resident->api);
#endif
    fpl_plugin_diag[1] = 2;
}

static int quiesce(void *context)
{
    if (context != (void *)fpl_plugin_diag ||
        !atomic_load_explicit(&stopping, memory_order_acquire) || !resident ||
        !resident->detach_display)
        return 0;
    if (!runtime.stopping)
        (void)fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_STOP, &runtime);
    if (!runtime.restored)
        return 0;
#ifdef FPL_DISPLAY_MENU_NATIVE
    if (!fpl_display_menu_native_quiesced(&native_menu))
        return 0;
#ifndef FPL_DISPLAY_OBSERVE_ONLY
    if (slots_platform.task_started &&
        !atomic_load_explicit(&slots_platform.task_exited, memory_order_acquire))
        return 0;
#endif
#ifdef FPL_LUT_RUNTIME
    if (!atomic_load_explicit(&lut_drained, memory_order_acquire))
        return 0;
#endif
#endif
    if (!display_detached) {
        const int detached = ((int (*)(const FplLoaderApi *))(uintptr_t)
                              resident->detach_display)(&resident->api);
        if (detached != 1)
            return 0;
        display_detached = true;
    }
    fpl_plugin_diag[1] = 3;
    return 1;
}

static int restart_config(void *context, const uint8_t *data, uint32_t bytes)
{
    if (context != (void *)fpl_plugin_diag ||
        !atomic_load_explicit(&stopping, memory_order_acquire) || !runtime.restored || !data ||
        bytes != sizeof(struct fpl_display_menu_settings) || !resident || !resident->register_display)
        return 0;
    struct fpl_display_menu_settings config;
    if (!fpl_display_menu_decode(&config, data, bytes))
        return 0;
#ifdef FPL_DISPLAY_MENU_FEATURES
    if ((config.squeeze_milli != 1000 && !(FPL_DISPLAY_MENU_FEATURES & (1u << FPL_DISPLAY_MENU_DESQUEEZE))) ||
        ((config.flags & 3u) && !(FPL_DISPLAY_MENU_FEATURES & (1u << FPL_DISPLAY_MENU_FLIP))) ||
        ((config.flags & 4u) && !(FPL_DISPLAY_MENU_FEATURES & (1u << FPL_DISPLAY_MENU_TAP_ZOOM))))
        return 0;
#endif

    runtime = (struct fpl_display_runtime){0};
    fpl_display_platform_bind(&runtime);
    fpl_display_menu_bridge_init(&menu_bridge, &config);
    applied_menu_sequence = 2u;
    begin_report(config);
    struct fpl_display_settings settings = {
        .options = {config.squeeze_milli / 1000.0,
                    (config.flags & 1u) != 0, (config.flags & 2u) != 0},
        .tap_zoom_enabled = (config.flags & 4u) != 0,
    };
    if (!fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_SETTINGS, &settings) ||
        !register_entries())
        return 0;
#ifdef FPL_DISPLAY_MENU_NATIVE
#ifdef FPL_DISPLAY_HDR_QUALITY
    begin_hdr_menu_timing();
#endif
    if (!setup_native_menu((void *)(uintptr_t)native_menu.api.module_base, native_menu.api.module_bytes))
        return 0;
#endif
#ifdef FPL_PAGE_BUFFER_PROBE
    page_buffer_sampled = false;
#ifdef FPL_INSTALL_LIVE_PAGES
    live_buffer_address = 0;
    live_prepared_mask = 0;
    live_rebuilt_mask = 0;
    live_last_layout = 0;
#endif
#endif
#ifdef FPL_LUT_FROM_CARD
    lut_load_recipe();
#endif
    display_detached = false;
#if defined(FPL_DISPLAY_MENU_NATIVE) && !defined(FPL_DISPLAY_OBSERVE_ONLY)
    slots_platform.task_started = false;
    atomic_store_explicit(&slots_platform.task_active, false, memory_order_release);
    atomic_store_explicit(&slots_platform.task_exited, false, memory_order_release);
#endif
    atomic_store_explicit(&stopping, false, memory_order_release);
    fpl_plugin_diag[1] = 1;
#ifdef FPL_DISPLAY_MENU_NATIVE
    (void)request_gui(&resident->api);
#endif
    return 1;
}

int fpl_plugin_init(FplLoaderApi *api, void *base, uint32_t size, uint32_t descriptor[4])
{
    (void)descriptor;
    if (!api || api->stop_fn || api->quiesce_fn)
        return 0;
#ifdef FPL_DISPLAY_HDR_QUALITY
    if (api->vtable != FPL_OWNED_TASK_HDR_MENU_MAGIC && api->vtable != FPL_OWNED_TASK_HDR_STRENGTH_MAGIC)
        return 0;
#else
    if (api->vtable != FPL_OWNED_TASK_API_MAGIC)
        return 0;
#endif
    resident = (FplOwnedTaskApi *)api;
    if (!resident->register_display || !resident->detach_display)
        return 0;
    display_detached = false;
    atomic_store_explicit(&stopping, false, memory_order_release);
#ifdef FPL_DISPLAY_MENU_NATIVE
    if (!resident->display_menu_name)
        return 0;
#ifdef FPL_DISPLAY_MENU_FEATURES
    const bool with_tap = FPL_DISPLAY_MENU_FEATURES & (1u << FPL_DISPLAY_MENU_TAP_ZOOM);
    const bool with_flip = FPL_DISPLAY_MENU_FEATURES & (1u << FPL_DISPLAY_MENU_FLIP);
#else
    const uint32_t page_bytes = menu_page_bytes();
    const bool with_tap = page_bytes == FPL_DISPLAY_WITH_TAP_PAGE_BYTES;
    const bool with_flip = with_tap || page_bytes == FPL_DISPLAY_WITH_FLIP_PAGE_BYTES;
#endif
#ifdef FPL_LUT_RUNTIME
    resident_menu_names[0] = FPL_RESIDENT_DISPLAY_LUT_RUNTIME;
#elif defined(FPL_DISPLAY_COLOR_RESOURCES)
    resident_menu_names[0] = FPL_RESIDENT_DISPLAY_COLOR_FILES;
#else
    if (with_tap)
        resident_menu_names[0] = FPL_RESIDENT_DISPLAY_TAP_NAME;
#endif
    const int found = ((int (*)(const FplLoaderApi *, const uint32_t *, uint32_t *))
        (uintptr_t)resident->register_display)(api, 0, resident_menu_names);
    if (!found || resident_menu_names[0] != (uintptr_t)resident->display_menu_name ||
        !resident_menu_names[2])
        return 0;
    request_gui = (int (*)(const FplLoaderApi *))(uintptr_t)resident_menu_names[2];
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    if (!resident_menu_names[4])
        return 0;
    resident_color_files = (int (*)(const FplLoaderApi *, uint32_t))(uintptr_t)resident_menu_names[4];
#endif
    if (with_flip) {
        if (!resident_menu_names[1])
            return 0;
        flip_menu_name = (const char *)(uintptr_t)resident_menu_names[1];
    }
    if (with_tap) {
        if (!resident_menu_names[3])
            return 0;
        tap_menu_name = (const char *)(uintptr_t)resident_menu_names[3];
    }
#ifdef FPL_LUT_RUNTIME
    if (!resident_menu_names[5] || resident_menu_names[5] > 8192 || !resident->api.journal)
        return 0;
    lut_runtime = (struct fpl_upstream_lut_runtime *)(((uintptr_t)lut_buffer + 63u) & ~63u);
#endif
#ifdef FPL_DISPLAY_HDR_QUALITY
    begin_hdr_menu_timing();
#endif
    if (!setup_native_menu(base, size))
        return 0;
#ifdef FPL_ICON_STATE_PROBE
    resident_icon_bytes = 0;
    resident_icon_query[0] = FPL_RESIDENT_DISPLAY_LUT_ICONS;
    const int icons_found = ((int (*)(const FplLoaderApi *, const uint32_t *, uint32_t *))
        (uintptr_t)resident->register_display)(api, 0, resident_icon_query);
    const uint32_t address = resident_icon_query[0], bytes = resident_icon_query[1];
    const bool resource_ram = (address >= 0x40000000u && address <= 0x80000000u - bytes) ||
                              (address >= 0xc3000000u && address <= 0xc8000000u - bytes);
    if (icons_found && resident_icon_query[2] == 1u && bytes >= 68u && bytes <= 4096u &&
        !(address & 3u) && resource_ram &&
        *(const uint32_t *)(uintptr_t)address == 0x53345446u &&
        *(const uint32_t *)(uintptr_t)(address + 64u) == bytes)
        resident_icon_bytes = bytes;
#endif
#else
    (void)base; (void)size;
#endif
    runtime = (struct fpl_display_runtime){0};
    fpl_display_platform_bind(&runtime);
    struct fpl_display_menu_settings config;
    fpl_display_menu_defaults(&config);
    fpl_display_menu_bridge_init(&menu_bridge, &config);
    applied_menu_sequence = 2u;
    begin_report(config);
#if defined(FPL_DISPLAY_MENU_NATIVE) && !defined(FPL_DISPLAY_OBSERVE_ONLY)
    {
        const uint32_t feature_mask =
#ifdef FPL_DISPLAY_MENU_FEATURES
            FPL_DISPLAY_MENU_FEATURES;
#else
            (1u << FPL_DISPLAY_MENU_DESQUEEZE) |
            (with_flip ? (1u << FPL_DISPLAY_MENU_FLIP) : 0u) |
            (with_tap ? (1u << FPL_DISPLAY_MENU_TAP_ZOOM) : 0u);
#endif
        fpl_display_slots_platform_init(&slots_platform, &menu_bridge, &native_menu,
                                        &stopping, feature_mask);
#ifdef FPL_DISPLAY_HDR_QUALITY
        if (api->vtable == FPL_OWNED_TASK_HDR_STRENGTH_MAGIC)
            slots_platform.hdr_strength = resident->hdr_menu->strength;
#endif
    }
#endif
    struct fpl_display_settings settings = {.options = {1.0, false, false}};
    if (!fpl_display_runtime_dispatch(&runtime, FPL_DISPLAY_SETTINGS, &settings) ||
        !register_entries())
        return 0;
    api->stop_ctx = (uint32_t)(uintptr_t)fpl_plugin_diag;
    api->stop_fn = (uint32_t)(uintptr_t)stop;
    api->quiesce_fn = (uint32_t)(uintptr_t)quiesce;
#ifdef FPL_LUT_FROM_CARD
    lut_load_recipe();
#endif
#if defined(FPL_DISPLAY_MENU_NATIVE) && !defined(FPL_DISPLAY_OBSERVE_ONLY)
    {
        if (fpl_display_slots_firmware_ok() && resident->start_owned_task) {
            int (*start_owned)(const FplLoaderApi *, uint32_t, uint32_t) =
                (int (*)(const FplLoaderApi *, uint32_t, uint32_t))(uintptr_t)
                resident->start_owned_task;
            atomic_store_explicit(&slots_platform.task_active, true, memory_order_release);
            const int tid = start_owned(&resident->api,
                (uint32_t)(uintptr_t)fpl_display_slots_task_entry,
                (uint32_t)(uintptr_t)&slots_platform);
            if (tid > 0)
                slots_platform.task_started = true;
            else
                atomic_store_explicit(&slots_platform.task_active, false, memory_order_release);
        }
#ifdef FPL_DISPLAY_HDR_QUALITY
        if (!slots_platform.task_started)
            atomic_store_explicit(&slots_platform.hdr_preference, FPL_HDR_CAPTURE_STOCK,
                                  memory_order_release);
#endif
    }
#endif
    fpl_plugin_diag[1] = 1;
#ifdef FPL_DISPLAY_MENU_NATIVE
    (void)request_gui(&resident->api);
#endif
    return 1;
}

int fpl_plugin_restart(void *context, const uint8_t *config, uint32_t bytes)
{
    return restart_config(context, config, bytes);
}
