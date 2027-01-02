#include <stdatomic.h>
#include "lut_boot.h"
#include "aux_resident_install.h"
#include "fpl_v4_adapter.h"
#include "chain_service.h"
#include "features_v4.h"
#include "usb_policy.h"
static _Atomic unsigned usb_choice;
unsigned fpl_usb_choice(void) { return atomic_load_explicit(&usb_choice,memory_order_acquire); }

/* Keep the shared capture ABI, but register and persist only selected controls. */
#ifdef FPL_PHOTO_HDR_ONLY
#undef FPL_RESIDENT_ZOOM_MENU
#elif defined(FPL_PHOTO_HYBRID_ONLY)
#undef FPL_RESIDENT_HDR_STRENGTH
#endif

#if defined(FPL_RESIDENT_ZOOM_MENU) && defined(FPL_RESIDENT_HDR_STRENGTH)
/* One contiguous borrowed string arena for the shared fpSup page. */
static const struct {
    char group_title[2][24];
    char title[4][24];
    char off[4], on[3], x2[3], x3[3];
    char strength_title[sizeof "HDR Strength"];
    char quality_title[sizeof "HDR JPEG Quality"];
    char strength[3][sizeof "Bright"];
    char quality[3][sizeof "Normal"];
} photo_settings_text = {
    .group_title = {"HDR", "Hybrid Zoom (Photo)"},
    .title = {"Hybrid Zoom", "Maximum Zoom", "Effect at Wide Angle", "Focal Length Display"},
    .off = "Off", .on = "On", .x2 = "2x", .x3 = "3x",
    .strength_title = "HDR Strength", .quality_title = "HDR JPEG Quality",
    .strength = {"Mild", "Bright", "Strong"}, .quality = {"Fine", "Normal", "Basic"},
};
_Static_assert(sizeof photo_settings_text <= 512u, "Shared fpSup text arena");
#define zoom_text photo_settings_text
#define hdr_settings_text photo_settings_text
#endif

#ifdef FPL_RESIDENT_ZOOM_MENU
#include "native_still.h"
#include "settings.h"
extern struct fpl_native_zoom_shared native_zoom;
extern _Atomic uint32_t aux_resident_gui_pending;
static const uint32_t zoom_bits[] = {
    FPL_ZOOM_ENABLED, FPL_ZOOM_LIMIT_3X, FPL_ZOOM_KEEP_WIDE, FPL_ZOOM_SHOW_COMBINED,
};
static int zoom_get(void *arg)
{
    const unsigned index = (unsigned)(uintptr_t)arg;
    if (index >= 4u)
        return 0;
    const bool bit = !!(atomic_load_explicit(&native_zoom.settings, memory_order_acquire) & zoom_bits[index]);
    return index == 2u ? !bit : bit;
}
static int zoom_set(void *arg, int value)
{
    const unsigned index = (unsigned)(uintptr_t)arg;
    if (index >= 4u || (unsigned)value > 1u)
        return SL_BADARG;
    /* All setters run on the GUI owner. Publish all preferences in one word. */
    uint32_t settings = atomic_load_explicit(&native_zoom.settings, memory_order_relaxed);
    const bool bit = index == 2u ? !value : value;
    settings = (settings & ~zoom_bits[index]) | (bit ? zoom_bits[index] : 0u);
    atomic_store_explicit(&native_zoom.settings, settings, memory_order_release);
    atomic_store_explicit(&aux_resident_gui_pending, 1u, memory_order_release);
    return SL_OK;
}
#ifndef FPL_RESIDENT_HDR_STRENGTH
static const struct {
    char group_title[2][24];
    char title[4][24];
    char off[4], on[3], x2[3], x3[3];
} zoom_text = {
    .group_title = {"HDR", "Hybrid Zoom (Photo)"},
    .title = {"Hybrid Zoom", "Maximum Zoom", "Effect at Wide Angle", "Focal Length Display"},
    .off = "Off", .on = "On", .x2 = "2x", .x3 = "3x",
};
#endif
static const char *const zoom_on_off[] = {zoom_text.off, zoom_text.on};
static const char *const zoom_limits[] = {zoom_text.x2, zoom_text.x3};
static const struct sl_row zoom_rows[] = {
    {.kind = SL_ROW_LIST, .n_choices = 2, .title = zoom_text.title[0],
     .get = zoom_get, .set = zoom_set, .choices = zoom_on_off, .arg = (void *)0u},
    {.kind = SL_ROW_LIST, .n_choices = 2, .title = zoom_text.title[1],
     .get = zoom_get, .set = zoom_set, .choices = zoom_limits, .arg = (void *)1u},
    {.kind = SL_ROW_LIST, .n_choices = 2, .title = zoom_text.title[2],
     .get = zoom_get, .set = zoom_set, .choices = zoom_on_off, .arg = (void *)2u},
    {.kind = SL_ROW_LIST, .n_choices = 2, .title = zoom_text.title[3],
     .get = zoom_get, .set = zoom_set, .choices = zoom_on_off, .arg = (void *)3u},
};
static unsigned zoom_saved = FPL_ZOOM_DEFAULT, zoom_attempted = UINT32_MAX, zoom_failures;
static uint32_t zoom_changed_at;
#endif

#ifdef FPL_RESIDENT_HDR_STRENGTH
#include "strength.h"
extern atomic_uint fpl_hdr_strength_selected;
extern atomic_uint fpl_hdr_jpeg_quality_selected;

static int hdr_strength_get(void *unused)
{
    (void)unused;
    return (int)atomic_load_explicit(&fpl_hdr_strength_selected, memory_order_acquire);
}

static int hdr_strength_set(void *unused, int value)
{
    (void)unused;
    if ((unsigned)value >= FPL_HDR_STRENGTH_COUNT)
        return SL_BADARG;
    atomic_store_explicit(&fpl_hdr_strength_selected, (unsigned)value, memory_order_release);
    return SL_OK;
}

static int hdr_jpeg_quality_get(void *unused)
{
    (void)unused;
    return (int)atomic_load_explicit(&fpl_hdr_jpeg_quality_selected, memory_order_acquire);
}

static int hdr_jpeg_quality_set(void *unused, int value)
{
    (void)unused;
    if ((unsigned)value >= FPL_HDR_JPEG_QUALITY_COUNT)
        return SL_BADARG;
    atomic_store_explicit(&fpl_hdr_jpeg_quality_selected, (unsigned)value, memory_order_release);
    return SL_OK;
}

#ifndef FPL_RESIDENT_ZOOM_MENU
static const struct {
    char group_title[2][24];
    char strength_title[sizeof "HDR Strength"];
    char quality_title[sizeof "HDR JPEG Quality"];
    char strength[FPL_HDR_STRENGTH_COUNT][sizeof "Bright"];
    char quality[FPL_HDR_JPEG_QUALITY_COUNT][sizeof "Normal"];
} hdr_settings_text = {
    .group_title = {"HDR", "Hybrid Zoom (Photo)"},
    .strength_title = "HDR Strength",
    .quality_title = "HDR JPEG Quality",
    .strength = {"Mild", "Bright", "Strong"},
    .quality = {"Fine", "Normal", "Basic"},
};
#endif
static const char *const hdr_strength_labels[FPL_HDR_STRENGTH_COUNT] = {
    hdr_settings_text.strength[0], hdr_settings_text.strength[1], hdr_settings_text.strength[2],
};
static const char *const hdr_quality_labels[FPL_HDR_JPEG_QUALITY_COUNT] = {
    hdr_settings_text.quality[0], hdr_settings_text.quality[1], hdr_settings_text.quality[2],
};
_Static_assert(FPL_HDR_STRENGTH_COUNT == SL_LIST_MAX, "fpSup popup choice count");
_Static_assert(FPL_HDR_JPEG_QUALITY_COUNT == SL_LIST_MAX, "fpSup popup choice count");

static const struct sl_row hdr_settings_rows[] = {
    {
        .kind = SL_ROW_LIST,
        .n_choices = FPL_HDR_STRENGTH_COUNT,
        .title = hdr_settings_text.strength_title,
        .get = hdr_strength_get,
        .set = hdr_strength_set,
        .choices = hdr_strength_labels,
    },
    {
        .kind = SL_ROW_LIST,
        .n_choices = FPL_HDR_JPEG_QUALITY_COUNT,
        .title = hdr_settings_text.quality_title,
        .get = hdr_jpeg_quality_get,
        .set = hdr_jpeg_quality_set,
        .choices = hdr_quality_labels,
    },
};
#endif

#if defined(FPL_RESIDENT_ZOOM_MENU) || defined(FPL_RESIDENT_HDR_STRENGTH)
static int photo_group_open(void *arg);
static const struct sl_row photo_settings_rows[] = {
#ifdef FPL_RESIDENT_HDR_STRENGTH
    {.kind=SL_ROW_JUMP, .title=hdr_settings_text.group_title[0],
     .open=photo_group_open, .arg=(void *)1u},
#endif
#ifdef FPL_RESIDENT_ZOOM_MENU
    {.kind=SL_ROW_JUMP, .title=zoom_text.group_title[1],
     .open=photo_group_open, .arg=(void *)2u},
#endif
};

static uint32_t start_photo_features(struct sl_svc *svc)
{
    start_features(svc);
    uint32_t mask = 0;
    for (unsigned i = 0; i < sizeof photo_settings_rows / sizeof *photo_settings_rows; ++i) {
        uint32_t id = photo_settings_rows[i].arg == (void *)1u ? 0x34524448u : 0x5a425948u;
        if (fpl_feature_policy(id)) mask |= 1u << i;
    }
    return mask;
}
#endif

/* Supplied separately by the offline build. USB startup remains independent. */
extern const uint32_t fpl_lut_boot_mode;

enum boot_mode { BOOT_DISABLED, BOOT_PREFLIGHT, BOOT_LOAD, BOOT_HOME_ONLY };

enum boot_phase {
    BOOT_UNREQUESTED,
    BOOT_READING,
    BOOT_GUI_PENDING,
    BOOT_APPLYING,
    BOOT_ACTIVE,
    BOOT_FAILED,
    BOOT_PREFLIGHT_DONE,
    BOOT_INPUT_REJECTED,
    BOOT_GUI_INSTALL_FAILED,
};

static _Atomic uint32_t boot_phase;
/* Capture the LUT attempt before the display service can make its own attempt.
 * Do not publish addresses or memory contents. The boot_phase release publishes
 * the result. Only the failed phase has no ready timestamp. */
static uint32_t first_gui_failure;
static inline uint32_t gui_failure_report(uint32_t attempt, uint32_t error)
{
    const uint32_t count = attempt < 255u ? attempt : 255u;
    const uint32_t reason = error < 255u ? error : 255u;
    return 0x47490000u | (count << 8) | reason;
}
static struct sl_svc *service;
#if defined(FPL_RESIDENT_ZOOM_MENU) || defined(FPL_RESIDENT_HDR_STRENGTH)
static int photo_group_open(void *arg)
{
    switch ((unsigned)(uintptr_t)arg) {
#ifdef FPL_RESIDENT_HDR_STRENGTH
    case 1u: return fpl_v4_show_home_group(service, hdr_settings_rows, 2u);
#endif
#ifdef FPL_RESIDENT_ZOOM_MENU
    case 2u: return fpl_v4_show_home_group(service, zoom_rows, 4u);
#endif
    default: return SL_BADARG;
    }
}
#endif

static struct fpl_v4_staged_pair staged;
static uint32_t owner_core;
static _Atomic int read_result = INT32_MIN, manager_result = INT32_MIN, region_result = INT32_MIN;
static _Atomic uint32_t cols_bytes, lut_bytes;

int fpl_lut_boot_request(void)
{
    /* Only the USB service task requests a boot, after stock restoration. */
    if (fpl_lut_boot_mode == BOOT_DISABLED || fpl_lut_boot_mode > BOOT_HOME_ONLY ||
        atomic_load_explicit(&boot_phase, memory_order_relaxed) != BOOT_UNREQUESTED)
        return 0;
    atomic_store_explicit(&boot_phase, BOOT_READING, memory_order_release);
    return 1;
}

void fpl_lut_boot_task_failed(void)
{
    atomic_store_explicit(&boot_phase, BOOT_FAILED, memory_order_release);
}

/* The hook is at the head of the screen task's loop, which then waits without a
 * timeout. With a still picture nothing would start until a menu opens, so ask
 * for a redraw. Its event stays set until the task takes it. Without a screen
 * object the task has not started yet and meets the hook by itself; do not
 * construct the object here. */
static void wake_screen_task(void)
{
    /* Publish GUI_PENDING before looking, the starting task does the reverse. */
    atomic_thread_fence(memory_order_seq_cst);
    if (!(*(const volatile uint32_t *)0xc3782bbcu & 1u))
        return;
    const uint32_t screen = ((uint32_t (*)(void))0xc0523fb0u)();
    ((void (*)(uint32_t, uint32_t))0xc05244c0u)(screen, 2u);
    ((void (*)(uint32_t))0xc05244f8u)(screen);
}

void fpl_lut_boot_prepare(uint32_t journal, uint32_t core)
{
    if (atomic_load_explicit(&boot_phase, memory_order_acquire) != BOOT_READING)
        return;
    int region = fpl_v4_boot_region_ready();
    atomic_store_explicit(&region_result, region, memory_order_relaxed);
#if defined(FPL_RESIDENT_HDR_STRENGTH) || defined(FPL_RESIDENT_ZOOM_MENU)
    const int with_lut = fpl_lut_boot_mode != BOOT_HOME_ONLY;
    int result = with_lut ? fpl_v4_prepare_boot(&service, &staged) :
                            fpl_v4_prepare_home_boot(&service, &staged);
#else
    int result = fpl_v4_prepare_boot(&service, &staged);
    const int with_lut = staged.allocations[0] != 0;
#endif
    /* Register before the first Sup entry; the registry belongs to this boot. */
    if (result == SL_OK)
        result = fpl_publish_chains(service);
    uint8_t choice[5];
    int count = result==SL_OK ? service->file_read(service,"\\FPLUSB.CFG",choice,sizeof choice) : -1;
    atomic_store_explicit(&usb_choice,fpl_usb_opt_in(choice,count)?1u:2u,memory_order_release);
    if (result==SL_OK && fpl_lut_boot_mode!=BOOT_PREFLIGHT) stage_features(service);
    int manager = INT32_MIN;
    atomic_store_explicit(&read_result, result, memory_order_relaxed);
    if (result == SL_OK && with_lut) {
        atomic_store_explicit(&cols_bytes, staged.files[0].file_bytes, memory_order_relaxed);
        atomic_store_explicit(&lut_bytes, staged.files[1].file_bytes, memory_order_relaxed);
        manager = fpl_v4_preflight_manager(service);
        atomic_store_explicit(&manager_result, manager, memory_order_relaxed);
    }
#ifdef FPL_RESIDENT_HDR_STRENGTH
    if (result == SL_OK) {
        uint32_t words[FPL_HDR_STRENGTH_WORDS];
        unsigned strength, quality;
        if (service->file_read(service, FPL_HDR_STRENGTH_PATH, words, sizeof words) == (int)sizeof words &&
            fpl_hdr_settings_decode(words, &strength, &quality)) {
            atomic_store_explicit(&fpl_hdr_strength_selected, strength, memory_order_release);
            atomic_store_explicit(&fpl_hdr_jpeg_quality_selected, quality, memory_order_release);
        }
    }
#endif
#ifdef FPL_RESIDENT_ZOOM_MENU
    if (result == SL_OK) {
        uint32_t words[FPL_ZOOM_CFG_WORDS], saved;
        if (fpl_zoom_settings_io(words, false) && fpl_zoom_settings_decode(words, &saved)) {
            zoom_saved = saved;
        }
    }
#endif
    if (fpl_lut_boot_mode == BOOT_PREFLIGHT || result != SL_OK ||
        (with_lut && manager != SL_OK) || region != SL_OK) {
        fpl_v4_discard_boot(service, &staged);
        service = 0;
        atomic_store_explicit(&boot_phase, fpl_lut_boot_mode == BOOT_PREFLIGHT ? BOOT_PREFLIGHT_DONE :
                              BOOT_INPUT_REJECTED, memory_order_release);
        return;
    }
    if (!aux_resident_install(journal, FPL_AUX_JOURNAL_BYTES)) {
        first_gui_failure = gui_failure_report(aux_resident_install_diag[1],
                                               aux_resident_install_diag[2]);
        fpl_v4_discard_boot(service, &staged);
        service = 0;
        atomic_store_explicit(&boot_phase, BOOT_GUI_INSTALL_FAILED, memory_order_release);
        return;
    }
    owner_core = core;
    atomic_store_explicit(&boot_phase, BOOT_GUI_PENDING, memory_order_release);
    wake_screen_task();
}

static _Atomic int activation_result = INT32_MIN;
static _Atomic uint32_t activation_tick;

void fpl_lut_boot_report(uint32_t out[12])
{
    out[0] = 0x3154554cu;  /* LUT1 */
    out[1] = atomic_load_explicit(&boot_phase, memory_order_acquire);
    out[2] = fpl_lut_boot_mode;
    out[3] = (uint32_t)atomic_load_explicit(&read_result, memory_order_relaxed);
    out[4] = (uint32_t)atomic_load_explicit(&manager_result, memory_order_relaxed);
    out[5] = (uint32_t)atomic_load_explicit(&region_result, memory_order_relaxed);
    out[6] = atomic_load_explicit(&cols_bytes, memory_order_relaxed);
    out[7] = atomic_load_explicit(&lut_bytes, memory_order_relaxed);
    out[8] = 0x3254554cu;  /* LUT2 extension */
    out[9] = (uint32_t)atomic_load_explicit(&activation_result, memory_order_relaxed);
    out[10] = 0x3354554cu; /* LUT3 extension */
    out[11] = out[1] == BOOT_ACTIVE ? atomic_load_explicit(&activation_tick, memory_order_relaxed) :
              out[1] == BOOT_GUI_INSTALL_FAILED ? first_gui_failure : 0;
}

int fpl_lut_boot_pending(uint32_t core)
{
    return atomic_load_explicit(&boot_phase, memory_order_acquire) == BOOT_GUI_PENDING && core == owner_core;
}

int fpl_lut_boot_active(void)
{
    return atomic_load_explicit(&boot_phase, memory_order_acquire) == BOOT_ACTIVE;
}

int fpl_lut_boot_finished(void)
{
    /* This predicate gates the two dependent photo features. Do not
     * initialize against a discarded GUI service after an install failure.
     * Preserve standalone configurations and successful preflight. */
    if (fpl_lut_boot_mode == BOOT_DISABLED)
        return 1;
    const uint32_t phase = atomic_load_explicit(&boot_phase, memory_order_acquire);
    return phase == BOOT_ACTIVE ||
           (fpl_lut_boot_mode == BOOT_PREFLIGHT && phase == BOOT_PREFLIGHT_DONE);
}

uint32_t fpl_lut_boot_gui(void *context)
{
    (void)context;
    if (atomic_load_explicit(&boot_phase, memory_order_acquire) != BOOT_GUI_PENDING)
        return 0;
    /* The GUI task can reenter its idle callback during a native publication. */
    atomic_store_explicit(&boot_phase, BOOT_APPLYING, memory_order_release);
#if defined(FPL_RESIDENT_ZOOM_MENU) || defined(FPL_RESIDENT_HDR_STRENGTH)
#ifdef FPL_RESIDENT_ZOOM_MENU
    /* The card reader stages the preference only. Publish on the GUI owner
     * before the first menu getter. Persistence remains inactive until BOOT_ACTIVE. */
    atomic_store_explicit(&native_zoom.settings, zoom_saved, memory_order_release);
#endif
#if defined(FPL_RESIDENT_ZOOM_MENU) && defined(FPL_RESIDENT_HDR_STRENGTH)
#define PHOTO_TEXT photo_settings_text
#elif defined(FPL_RESIDENT_ZOOM_MENU)
#define PHOTO_TEXT zoom_text
#else
#define PHOTO_TEXT hdr_settings_text
#endif
    int result = fpl_v4_finish_features_boot(service, &staged, fpl_lut_boot_mode != BOOT_HOME_ONLY,
                        photo_settings_rows, sizeof photo_settings_rows / sizeof photo_settings_rows[0],
                        &PHOTO_TEXT, sizeof PHOTO_TEXT, start_photo_features);
#undef PHOTO_TEXT
#else
    int result = fpl_v4_finish_boot(service, &staged);
#endif
    atomic_store_explicit(&activation_result, result, memory_order_relaxed);
    if (result != SL_OK) {
        fpl_v4_discard_boot(service, &staged);
        service = 0;
        fpl_lut_boot_task_failed();
    } else {
#if !defined(FPL_RESIDENT_ZOOM_MENU) && !defined(FPL_RESIDENT_HDR_STRENGTH)
        start_features(service);
#endif
        atomic_store_explicit(&activation_tick, ((uint32_t (*)(void))0xc0029320u)(), memory_order_relaxed);
        atomic_store_explicit(&boot_phase, BOOT_ACTIVE, memory_order_release);
    }
    return 0;
}

#ifdef FPL_RESIDENT_ZOOM_MENU
/* Existing settings worker only. Never perform card I/O on the GUI owner. */
void fpl_lut_boot_poll_zoom(void)
{
    if (!fpl_lut_boot_active())
        return;
    const unsigned wanted = atomic_load_explicit(&native_zoom.settings, memory_order_acquire);
    if (!fpl_zoom_settings_valid(wanted) || wanted == zoom_saved)
        return;
    const uint32_t now = ((uint32_t (*)(void))0xc0029320u)();
    if (wanted != zoom_attempted) {
        zoom_attempted = wanted;
        zoom_changed_at = now;
        zoom_failures = 0u;
    }
    if (now - zoom_changed_at < 500000u || zoom_failures >= 3u ||
        atomic_load_explicit(&native_zoom.capture, memory_order_acquire) !=
        atomic_load_explicit(&native_zoom.completed, memory_order_acquire))
        return;
    uint32_t words[FPL_ZOOM_CFG_WORDS], checked;
    fpl_zoom_settings_encode(wanted, words);
    if (fpl_zoom_settings_io(words, true) && fpl_zoom_settings_io(words, false) &&
        fpl_zoom_settings_decode(words, &checked) && checked == wanted) {
        zoom_saved = wanted;
        zoom_failures = 0u;
    } else {
        zoom_saved = UINT32_MAX;
        ++zoom_failures;
        zoom_changed_at = now;
    }
}
#endif
