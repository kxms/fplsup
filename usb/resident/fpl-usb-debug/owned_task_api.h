#ifndef FPL_OWNED_TASK_API_H
#define FPL_OWNED_TASK_API_H
#include <stdatomic.h>
#define FPL_OWNED_TASK_API_MAGIC 0x314b5354u
#define FPL_OWNED_TASK_ZOOM_62K_MAGIC 0x354b5354u
#define FPL_OWNED_TASK_HDR_MENU_MAGIC 0x334b5354u
#define FPL_OWNED_TASK_HDR_STRENGTH_MAGIC 0x344b5354u
#define FPL_OWNED_TASK_HDR_SETTINGS_MAGIC 0x364b5354u
#define FPL_OWNED_TASK_HDR_PHOTO_ZOOM_MAGIC 0x374b5354u
#define FPL_HDR_V4_MAGIC 0x384b5354u
#define FPL_RESIDENT_OBSERVER_ABI 3u
#define FPL_RESIDENT_OBSERVER_ENTRIES 13u
#define FPL_RESIDENT_OBSERVER_CALLBACKS 13u
#define FPL_RESIDENT_DISPLAY_ABI 0x44535031u
#define FPL_RESIDENT_DISPLAY_CALLBACK_COUNT 3u
#define FPL_RESIDENT_DISPLAY_TAP_NAME 0x31504154u
#define FPL_RESIDENT_DISPLAY_COLOR_FILES 0x31564c43u
#define FPL_RESIDENT_DISPLAY_LUT_RUNTIME 0x3154554cu
#define FPL_RESIDENT_DISPLAY_LUT_ICONS 0x314e4349u
#define FPL_HDR_MENU_TIMING_MAGIC 0x31544d48u /* HMT1 */
#define FPL_HDR_MENU_TIMING_WORDS 6u

struct fpl_hdr_shared_selection;
struct fpl_native_zoom_shared;
typedef struct {
    struct fpl_hdr_shared_selection *selection;
    const uint8_t *asset;
    uint32_t asset_bytes;
    const char *menu_name;
    uint32_t (*allocate_pages)(uint32_t bytes);
    int (*release_pages)(uint32_t address);
    int (*register_icons)(uint32_t app);
    atomic_uint *strength;
    atomic_uint *jpeg_quality;
    uint32_t curve_policy;
} FplHdrMenuData;

typedef struct {
    FplLoaderApi api;
    uint32_t start_owned_task, register_observers, detach_observers;
    /* Appended to preserve every existing API field offset. */
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
    uint32_t register_display, detach_display;
    /* Stable menu key storage survives reclamation of a display plugin image. */
    const char *display_menu_name;
#endif
    const FplHdrMenuData *hdr_menu;
#ifdef FPL_NATIVE_ZOOM_SHARED_API
    struct fpl_native_zoom_shared *native_zoom;
#endif
} FplOwnedTaskApi;
#endif
