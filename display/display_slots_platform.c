#include "display_slots_platform.h"
#ifdef FPL_DISPLAY_HDR_QUALITY
#include "../hdr/capture_modes.h"
#endif

enum {
    FPL_SETTINGS_OBJECT_FN = 0xC0055120u,
    FPL_CINEMA_MODE_FN = 0xC0055978u,
    FPL_SHOOTING_STYLE_FN = 0xC005F0A0u,
    FPL_DISPLAY_MODE_FN = 0xC005F1E0u,
    FPL_POST_INT_FN = 0xC0590078u,
    FPL_STATUS_OBJECT_FN = 0xC00178D8u,
    FPL_RELAYOUT_FN = 0xC02E8468u,
    FPL_DISPLAY_RES_FN = 0xC02E8EE8u,
    FPL_DISPLAY_REFRESH_FN = 0xC02E97B0u,
    FPL_EDITING_VTABLE_AT = 0xC376226Cu,
    FPL_EDITING_VTABLE = 0xC0CD62E8u,
    FPL_EDITING_CUSTOM_ADDR = 0xC376228Cu,
    FPL_FILE_MGR_FN = 0xC04408B8u,
    FPL_SD_VOLUME_FN = 0xC04408F8u,
    FPL_FILE_CTOR_FN = 0xC03660A8u,
    FPL_FILE_DTOR_FN = 0xC03660E8u,
    FPL_FILE_OPEN_FN = 0xC03661C8u,
    FPL_FILE_CLOSE_FN = 0xC0366238u,
    FPL_FILE_READ_FN = 0xC0366278u,
    FPL_FILE_WRITE_FN = 0xC0366300u,
    FPL_TASK_DELAY_FN = 0xC01F5244u,
    FPL_TASK_EXIT_FN = 0xC01F52D4u,
};

static const char cfg_path[] = "\\FPLDISP.CFG";
#ifdef FPL_DISPLAY_HDR_QUALITY
#include "../hdr/strength.h"
static const char hdr_cfg_path[] = "\\FPLHDR.CFG";
_Static_assert((unsigned)FPL_HDR_QUALITY_CFG_WORDS == (unsigned)FPL_DISPLAY_CFG_WORDS,
               "HDR preferences must fit the shared SD settings I/O");
_Static_assert((unsigned)FPL_HDR_STRENGTH_WORDS == (unsigned)FPL_DISPLAY_CFG_WORDS,
               "HDR strength must fit the shared SD settings I/O");
#endif
static _Alignas(8) uint32_t cfg_file_obj[64];
static _Alignas(8) uint32_t cfg_io_buf[FPL_DISPLAY_CFG_WORDS];
static uint32_t cfg_io_got;

static uint32_t read_u32(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

static bool valid_kernel_object(uintptr_t address)
{
    return address >= 0xC0000000u && address < 0xC8000000u && !(address & 3u);
}

static bool valid_ui_descriptor(uint32_t address)
{
    if (!address || (address & 3u))
        return false;
    return (address >= 0x40000000u && address <= 0x80000000u - 16u) ||
           (address >= 0xC3000000u && address <= 0xC8000000u - 16u);
}

bool fpl_display_slots_firmware_ok(void)
{
    return read_u32(FPL_SETTINGS_OBJECT_FN) == 0xE92D4070u &&
           read_u32(FPL_CINEMA_MODE_FN) == 0xE92D4030u &&
           read_u32(FPL_SHOOTING_STYLE_FN) == 0xE92D4030u &&
           read_u32(FPL_DISPLAY_MODE_FN) == 0xE92D4030u &&
           read_u32(FPL_POST_INT_FN) == 0xE92D4070u &&
           read_u32(FPL_STATUS_OBJECT_FN) == 0xE92D4010u &&
           read_u32(FPL_RELAYOUT_FN) == 0xE92D4010u &&
           read_u32(FPL_DISPLAY_RES_FN) == 0xE92D4010u &&
           read_u32(FPL_DISPLAY_REFRESH_FN) == 0xE92D4030u;
}

static uint32_t platform_read_set(void *context)
{
    (void)context;
    const uintptr_t settings = ((uintptr_t (*)(void))(uintptr_t)FPL_SETTINGS_OBJECT_FN)();
    if (!valid_kernel_object(settings))
        return FPL_DISPLAY_SLOT_NONE;
    const uint32_t cinema = ((uint32_t (*)(uintptr_t))(uintptr_t)FPL_CINEMA_MODE_FN)(settings);
    const uint32_t style = ((uint32_t (*)(uintptr_t))(uintptr_t)FPL_SHOOTING_STYLE_FN)(settings);
    return (cinema == 0u || style == 1u) ? 0u : 1u;
}

static uint32_t platform_read_live_custom(void *context)
{
    (void)context;
    const uintptr_t settings = ((uintptr_t (*)(void))(uintptr_t)FPL_SETTINGS_OBJECT_FN)();
    if (!valid_kernel_object(settings))
        return FPL_DISPLAY_SLOT_NONE;
    const uint32_t mode = ((uint32_t (*)(uintptr_t))(uintptr_t)FPL_DISPLAY_MODE_FN)(settings);
    return mode < FPL_DISPLAY_SLOT_CUSTOMS ? mode : FPL_DISPLAY_SLOT_NONE;
}

static uint32_t platform_read_editing_custom(void *context)
{
    const struct fpl_display_slots_platform *platform = context;
    if (!platform || !platform->native_menu)
        return FPL_DISPLAY_SLOT_NONE;
    const struct fpl_display_menu_native *menu = platform->native_menu;
    /* The stock handler survives page exits. Only accept a selection while
     * the installed Tools page owns the controls. */
    if (!menu->installed || menu->stopping || menu->fault || !menu->app ||
        !menu->resources.layout || read_u32(menu->app + 0x84cu) != menu->resources.layout)
        return FPL_DISPLAY_SLOT_NONE;

    const uint32_t editing = read_u32(FPL_EDITING_VTABLE_AT) == FPL_EDITING_VTABLE
        ? read_u32(FPL_EDITING_CUSTOM_ADDR) : FPL_EDITING_CUSTOM_UNSET;
    /* The shared Tools page can open before the handler fills its index.
     * The handler initializes it to 0xffff. Zero also occurs on this page
     * when the current DISP slot belongs to a different custom. */
    const uint32_t live = editing == FPL_EDITING_CUSTOM_UNSET || editing == 0u
        ? platform_read_live_custom(context) : FPL_DISPLAY_SLOT_NONE;
    return fpl_display_editing_custom(editing, live);
}

static bool platform_is_recording(void *context)
{
    (void)context;
    const uintptr_t status = ((uintptr_t (*)(void))(uintptr_t)FPL_STATUS_OBJECT_FN)();
    if (!valid_kernel_object(status))
        return true;
    return *(volatile const uint8_t *)(status + 0x9Cu) != 0u;
}

static bool platform_menu_ready(void *context)
{
    const struct fpl_display_slots_platform *platform = context;
    return platform && platform->native_menu &&
           platform->native_menu->installed &&
           !platform->native_menu->stopping &&
           !platform->native_menu->fault;
}

static bool control_to_binding_slot(enum fpl_display_menu_control control, unsigned *slot)
{
    /* Slot order in menu_native.c: 0 Desqueeze, 1 Screen Flip, 2 Tap to Zoom. */
    switch (control) {
    case FPL_DISPLAY_MENU_DESQUEEZE:
        *slot = 0u;
        return true;
    case FPL_DISPLAY_MENU_FLIP:
        *slot = 1u;
        return true;
    case FPL_DISPLAY_MENU_TAP_ZOOM:
        *slot = 2u;
        return true;
    default:
        return false;
    }
}

static bool platform_read_ui_value(void *context, enum fpl_display_menu_control control,
                                   uint32_t *value)
{
    const struct fpl_display_slots_platform *platform = context;
    unsigned slot = 0u;
    if (!platform || !platform->native_menu || !value ||
        !control_to_binding_slot(control, &slot))
        return false;
    if (!(platform->native_menu->subscribed & (1u << slot)))
        return false;
    const uint32_t descriptor = platform->native_menu->bindings[slot].descriptor;
    if (!valid_ui_descriptor(descriptor))
        return false;
    *value = read_u32(descriptor + 8u);
    return true;
}

static void platform_post_ui_value(void *context, enum fpl_display_menu_control control,
                                   uint32_t value)
{
    const struct fpl_display_slots_platform *platform = context;
    if (!platform || !platform->native_menu)
        return;
    const char *name = 0;
    switch (control) {
    case FPL_DISPLAY_MENU_DESQUEEZE:
        name = platform->native_menu->api.stable_desqueeze_name;
        break;
    case FPL_DISPLAY_MENU_FLIP:
        name = platform->native_menu->api.stable_flip_name;
        break;
    case FPL_DISPLAY_MENU_TAP_ZOOM:
        name = platform->native_menu->api.stable_tap_name;
        break;
    default:
        return;
    }
    if (name)
        ((void (*)(uint32_t, const char *, uint32_t))(uintptr_t)FPL_POST_INT_FN)(0u, name, value);
}

static bool platform_publish_live(void *context, const struct fpl_display_menu_settings *settings)
{
    struct fpl_display_slots_platform *platform = context;
    return platform && platform->bridge && fpl_display_menu_bridge_publish(platform->bridge, settings);
}

static bool platform_cfg_io(const char *path, uint32_t words[FPL_DISPLAY_CFG_WORDS], bool writing)
{
    const uintptr_t manager = ((uintptr_t (*)(void))(uintptr_t)FPL_FILE_MGR_FN)();
    if (!manager)
        return false;
    const uintptr_t volume = ((uintptr_t (*)(uintptr_t, uint32_t))(uintptr_t)FPL_SD_VOLUME_FN)(manager, 0u);
    if (!volume)
        return false;
    for (unsigned i = 0; i < sizeof cfg_file_obj / sizeof cfg_file_obj[0]; ++i)
        cfg_file_obj[i] = 0u;
    if (writing) {
        for (unsigned i = 0; i < FPL_DISPLAY_CFG_WORDS; ++i)
            cfg_io_buf[i] = words[i];
    } else {
        for (unsigned i = 0; i < FPL_DISPLAY_CFG_WORDS; ++i)
            cfg_io_buf[i] = 0u;
        cfg_io_got = 0u;
    }
    ((void (*)(void *, uintptr_t))(uintptr_t)FPL_FILE_CTOR_FN)(cfg_file_obj, volume);
    const uint32_t bytes = FPL_DISPLAY_CFG_WORDS * sizeof(uint32_t);
    uint32_t ok = ((uint32_t (*)(void *, const char *, uint32_t))(uintptr_t)FPL_FILE_OPEN_FN)(
        cfg_file_obj, path, writing ? 7u : 1u);
    if (ok) {
        if (writing) {
            ok = ((uint32_t (*)(void *, const void *, uint32_t))(uintptr_t)FPL_FILE_WRITE_FN)(
                cfg_file_obj, cfg_io_buf, bytes) != 0u;
        } else {
            ok = ((uint32_t (*)(void *, void *, uint32_t, uint32_t *))(uintptr_t)FPL_FILE_READ_FN)(
                cfg_file_obj, cfg_io_buf, bytes, &cfg_io_got) != 0u && cfg_io_got == bytes;
        }
        ((void (*)(void *))(uintptr_t)FPL_FILE_CLOSE_FN)(cfg_file_obj);
    }
    ((void (*)(void *, uint32_t))(uintptr_t)FPL_FILE_DTOR_FN)(cfg_file_obj, 2u);
    if (!writing && ok) {
        for (unsigned i = 0; i < FPL_DISPLAY_CFG_WORDS; ++i)
            words[i] = cfg_io_buf[i];
    }
    return ok != 0u;
}

static bool platform_read_config(void *context, uint32_t words[FPL_DISPLAY_CFG_WORDS])
{
    (void)context;
    return words && platform_cfg_io(cfg_path, words, false);
}

static bool platform_write_config(void *context, const uint32_t words[FPL_DISPLAY_CFG_WORDS])
{
    (void)context;
    if (!words)
        return false;
    uint32_t copy[FPL_DISPLAY_CFG_WORDS];
    for (unsigned i = 0; i < FPL_DISPLAY_CFG_WORDS; ++i)
        copy[i] = words[i];
    return platform_cfg_io(cfg_path, copy, true);
}

#ifdef FPL_DISPLAY_HDR_QUALITY
static void load_hdr_preference(struct fpl_display_slots_platform *platform)
{
    uint32_t words[FPL_HDR_QUALITY_CFG_WORDS];
    enum fpl_hdr_capture_mode mode = FPL_HDR_CAPTURE_STOCK;
    if (platform_cfg_io(hdr_cfg_path, words, false))
        (void)fpl_hdr_quality_cfg_decode(words, &mode);
    platform->hdr_saved = mode;
    atomic_store_explicit(&platform->hdr_preference, mode, memory_order_release);
}

static void save_hdr_preference(struct fpl_display_slots_platform *platform)
{
    const unsigned wanted = atomic_load_explicit(&platform->hdr_preference, memory_order_acquire);
    if (wanted > FPL_HDR_CAPTURE_JPEG || wanted == platform->hdr_saved)
        return;
    if (wanted != platform->hdr_last_attempted) {
        platform->hdr_last_attempted = wanted;
        platform->hdr_save_failures = 0u;
    }
    if (platform->hdr_save_failures >= FPL_DISPLAY_SAVE_MAX_FAILURES ||
        platform_is_recording(platform))
        return;

    uint32_t words[FPL_HDR_QUALITY_CFG_WORDS];
    enum fpl_hdr_capture_mode readback;
    fpl_hdr_quality_cfg_encode((enum fpl_hdr_capture_mode)wanted, words);
    if (platform_cfg_io(hdr_cfg_path, words, true) &&
        platform_cfg_io(hdr_cfg_path, words, false) &&
        fpl_hdr_quality_cfg_decode(words, &readback) && readback == wanted) {
        platform->hdr_saved = wanted;
        platform->hdr_save_failures = 0u;
    } else {
        platform->hdr_saved = FPL_HDR_QUALITY_UNKNOWN;
        ++platform->hdr_save_failures;
    }
}

static void load_saved_hdr_settings(struct fpl_display_slots_platform *platform)
{
    uint32_t words[FPL_HDR_STRENGTH_WORDS];
    unsigned strength, quality;
    if (platform->hdr_strength && platform_cfg_io(FPL_HDR_STRENGTH_PATH, words, false) &&
        fpl_hdr_settings_decode(words, &strength, &quality))
        platform->hdr_settings_saved = strength * FPL_HDR_JPEG_QUALITY_COUNT + quality;
}

static void save_hdr_settings(struct fpl_display_slots_platform *platform)
{
    if (!platform->hdr_strength)
        return;
    const unsigned strength = atomic_load_explicit(platform->hdr_strength, memory_order_acquire);
    const unsigned quality = platform->hdr_jpeg_quality ?
        atomic_load_explicit(platform->hdr_jpeg_quality, memory_order_acquire) : FPL_HDR_JPEG_FINE;
    const unsigned wanted = strength * FPL_HDR_JPEG_QUALITY_COUNT + quality;
    if (strength >= FPL_HDR_STRENGTH_COUNT || quality >= FPL_HDR_JPEG_QUALITY_COUNT ||
        wanted == platform->hdr_settings_saved)
        return;
    if (wanted != platform->hdr_settings_last_attempted) {
        platform->hdr_settings_last_attempted = wanted;
        platform->hdr_settings_save_failures = 0u;
    }
    if (platform->hdr_settings_save_failures >= FPL_DISPLAY_SAVE_MAX_FAILURES ||
        platform_is_recording(platform))
        return;

    uint32_t words[FPL_HDR_STRENGTH_WORDS];
    unsigned read_strength, read_quality;
    fpl_hdr_settings_encode(strength, quality, words);
    if (platform_cfg_io(FPL_HDR_STRENGTH_PATH, words, true) &&
        platform_cfg_io(FPL_HDR_STRENGTH_PATH, words, false) &&
        fpl_hdr_settings_decode(words, &read_strength, &read_quality) &&
        read_strength == strength && read_quality == quality) {
        platform->hdr_settings_saved = wanted;
        platform->hdr_settings_save_failures = 0u;
    } else {
        platform->hdr_settings_saved = UINT32_MAX;
        ++platform->hdr_settings_save_failures;
    }
}
#endif

static void platform_request_relayout(void *context)
{
    (void)context;
    const uintptr_t mgr = ((uintptr_t (*)(void))(uintptr_t)FPL_DISPLAY_RES_FN)();
    if (valid_kernel_object(mgr)) {
        static const uint8_t flags[3] = {1u, 0u, 0u};
        (void)((uint32_t (*)(uintptr_t, const uint8_t *))(uintptr_t)FPL_DISPLAY_REFRESH_FN)(mgr, flags);
    }
    ((void (*)(uint32_t))(uintptr_t)FPL_RELAYOUT_FN)(0u);
}

void fpl_display_slots_platform_init(struct fpl_display_slots_platform *platform,
                                     struct fpl_display_menu_bridge *bridge,
                                     struct fpl_display_menu_native *native_menu,
                                     const _Atomic bool *stopping,
                                     uint32_t feature_mask)
{
    if (!platform)
        return;
    *platform = (struct fpl_display_slots_platform){0};
    platform->bridge = bridge;
    platform->native_menu = native_menu;
    platform->stopping = stopping;
    atomic_init(&platform->task_active, false);
    atomic_init(&platform->task_exited, false);
#ifdef FPL_DISPLAY_HDR_QUALITY
    atomic_init(&platform->hdr_preference, FPL_HDR_QUALITY_UNKNOWN);
#endif
    const struct fpl_display_slots_ops ops = {
        .context = platform,
        .read_set = platform_read_set,
        .read_live_custom = platform_read_live_custom,
        .read_editing_custom = platform_read_editing_custom,
        .is_recording = platform_is_recording,
        .menu_ready = platform_menu_ready,
        .read_ui_value = platform_read_ui_value,
        .post_ui_value = platform_post_ui_value,
        .publish_live = platform_publish_live,
        .read_config = platform_read_config,
        .write_config = platform_write_config,
        .request_relayout = platform_request_relayout,
    };
    fpl_display_slots_init(&platform->slots, &ops, feature_mask);
}

void fpl_display_slots_task_entry(void *context)
{
    struct fpl_display_slots_platform *platform = context;
    if (!platform || !platform->stopping || !fpl_display_slots_firmware_ok()) {
        if (platform) {
#ifdef FPL_DISPLAY_HDR_QUALITY
            atomic_store_explicit(&platform->hdr_preference, FPL_HDR_CAPTURE_STOCK, memory_order_release);
#endif
            atomic_store_explicit(&platform->task_active, false, memory_order_release);
            atomic_store_explicit(&platform->task_exited, true, memory_order_release);
        }
        ((void (*)(void))(uintptr_t)FPL_TASK_EXIT_FN)();
        for (;;)
            ((int (*)(uint32_t))(uintptr_t)FPL_TASK_DELAY_FN)(100u);
    }
#ifdef FPL_DISPLAY_HDR_QUALITY
    load_hdr_preference(platform);
    load_saved_hdr_settings(platform);
#endif
    (void)fpl_display_slots_load(&platform->slots);
    while (!atomic_load_explicit(platform->stopping, memory_order_acquire)) {
#ifdef FPL_DISPLAY_HDR_QUALITY
        save_hdr_preference(platform);
        save_hdr_settings(platform);
#endif
        fpl_display_slots_poll(&platform->slots);
        (void)((int (*)(uint32_t))(uintptr_t)FPL_TASK_DELAY_FN)(25u);
    }
#ifdef FPL_DISPLAY_HDR_QUALITY
    save_hdr_preference(platform);
    save_hdr_settings(platform);
#endif
    atomic_store_explicit(&platform->task_exited, true, memory_order_release);
    ((void (*)(void))(uintptr_t)FPL_TASK_EXIT_FN)();
    for (;;)
        ((int (*)(uint32_t))(uintptr_t)FPL_TASK_DELAY_FN)(100u);
}
