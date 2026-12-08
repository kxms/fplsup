#ifndef FPL_DISPLAY_MENU_NATIVE_H
#define FPL_DISPLAY_MENU_NATIVE_H

#include "menu_resources.h"
#include "menu_settings.h"
#ifdef FPL_DISPLAY_COLOR_RESOURCES
#include "../lut/color_tools_lifecycle.h"
#endif

struct fpl_display_menu_native;
struct fpl_hdr_quality_ops;

enum { FPL_DISPLAY_MENU_QUALITY_SLOT = 3, FPL_DISPLAY_MENU_BINDINGS = 4 };

struct fpl_display_menu_native_api {
    struct fpl_display_menu_resource_api resource_api;
    void *context;
    uint32_t module_base, module_bytes;
    const char *stable_desqueeze_name, *stable_flip_name, *stable_tap_name;
    uint32_t (*page)(void);
    uint32_t (*page_bytes)(void);
    uint32_t (*pool)(void);
    uint32_t (*pool_bytes)(void);
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    uint32_t color_page;
    int (*set_color_files)(void *, uint32_t);
#endif
    int (*select)(void *, uint32_t, uint32_t);
    /* Optional same-owner quality page client. Start runs only after the
     * shared pool is active; stop restores its pages before Tools. The
     * variable name has the same resident lifetime as the Tools names. */
    void *quality_context;
    int (*quality_pages_start)(void *, uint32_t app, uint32_t pool, uint32_t pool_bytes);
    int (*quality_pages_stop)(void *);
    const char *stable_quality_name;
    int (*quality_select)(void *, uint32_t row);
    int (*quality_sync)(void *, const struct fpl_hdr_quality_ops *);
};

struct fpl_display_menu_native {
    struct fpl_display_menu_resource_api resource_api;
    struct fpl_display_menu_resources resources;
    struct fpl_display_menu_native_api api;
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    struct fpl_lut_color_resources color_resources;
    uint32_t color_prepared, color_files_enabled;
#endif
    uint32_t app;
    struct { uint32_t descriptor, subscription; } bindings[FPL_DISPLAY_MENU_BINDINGS];
    uint32_t foreign_subscriptions;
    uint32_t prepared, registered, subscribed, installed, stopping, fault;
    uint32_t registration_detail;
    bool quality_pages_started, quality_pages_installed, quality_pages_finished;
};

void fpl_display_menu_native_init(struct fpl_display_menu_native *,
                                  const struct fpl_display_menu_native_api *);
/* GUI-owner only. Returns 0 ready, 1 deferred, -1 failed. */
int fpl_display_menu_native_start_step(struct fpl_display_menu_native *);
/* GUI-owner only. Restores resources before detaching the variable callback. */
int fpl_display_menu_native_stop_step(struct fpl_display_menu_native *);
int fpl_display_menu_native_quiesced(const struct fpl_display_menu_native *);

#endif
