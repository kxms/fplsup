#ifndef FPL_OWNED_TASK_API_H
#define FPL_OWNED_TASK_API_H
#define FPL_OWNED_TASK_API_MAGIC 0x314b5354u
#define FPL_RESIDENT_OBSERVER_ABI 3u
#define FPL_RESIDENT_OBSERVER_ENTRIES 13u
#define FPL_RESIDENT_OBSERVER_CALLBACKS 13u
#define FPL_RESIDENT_DISPLAY_ABI 0x44535031u
#define FPL_RESIDENT_DISPLAY_CALLBACK_COUNT 3u
#define FPL_RESIDENT_DISPLAY_TAP_NAME 0x31504154u
#define FPL_RESIDENT_DISPLAY_COLOR_FILES 0x31564c43u
#define FPL_RESIDENT_DISPLAY_LUT_RUNTIME 0x3154554cu
#define FPL_RESIDENT_DISPLAY_LUT_ICONS 0x314e4349u
typedef struct {
    FplLoaderApi api;
    uint32_t start_owned_task, register_observers, detach_observers;
    /* Appended to preserve every existing API field offset. */
#ifdef FPL_RESIDENT_DISPLAY_HOOKS
    uint32_t register_display, detach_display;
    /* Stable menu key storage survives reclamation of a display plugin image. */
    const char *display_menu_name;
#endif
} FplOwnedTaskApi;
#endif
