#ifndef FPL_LUT_COLOR_MENU_LIFECYCLE_H
#define FPL_LUT_COLOR_MENU_LIFECYCLE_H

#include <stdbool.h>
#include <stdint.h>
#include "color_menu_page.h"

struct fpl_lut_color_resource_api {
    void *context;
    bool (*gui_owner)(void *context);
    bool (*owned_range)(void *context, uint32_t address, uint32_t bytes);
    uint32_t (*read32)(void *context, uint32_t address);
    uint8_t (*read8)(void *context, uint32_t address);
    void (*write32)(void *context, uint32_t address, uint32_t value);
    void (*publish)(void *context);
    int (*unload_layout)(void *context, uint32_t layout);
    int (*release_cache)(void *context);
    /* Optional bulk comparison for validated, word-aligned pool ranges. */
    bool (*pool_prefix_matches)(void *context, uint32_t pool, uint32_t stock, uint32_t bytes);
};

struct fpl_lut_color_resources {
    struct fpl_lut_color_resource_api api;
    uint32_t app, layout, reader, index, entry;
    uint32_t stock_offset, stock_pool, stock_pool_bytes;
    uint32_t replacement_page, replacement_pool, replacement_pool_bytes;
    uint32_t installed, fault;
    bool shared_pool, pool_prefix_verified;
    uint8_t wait_reason;
    const struct fpl_lut_resource_page *resource;
};

enum fpl_lut_page_wait_reason {
    FPL_LUT_PAGE_READY, FPL_LUT_PAGE_CACHE_BUSY, FPL_LUT_PAGE_CURRENT,
    FPL_LUT_PAGE_HELD, FPL_LUT_PAGE_TREE_RANGE, FPL_LUT_PAGE_TREE_REFERENCED,
};

/* Exact byte count of the pool already owned and published by the Tools menu.
 * A profile is supplied by the same build as the appended page resources. */
struct fpl_lut_shared_pool_profile {
    uint32_t bytes;
    bool color_label_present;
};

/* Buffers are module-owned and must remain live until restore succeeds. */
bool fpl_lut_color_resources_prepare(struct fpl_lut_color_resources *state,
                                     const struct fpl_lut_color_resource_api *api,
                                     uint32_t app, uint32_t page, uint32_t pool);
/* May prepare while the stock pool is active. Install requires the same
 * owner to publish the shared pool and retain it until COLOR is restored. */
bool fpl_lut_color_resources_prepare_shared(struct fpl_lut_color_resources *state,
                                            const struct fpl_lut_color_resource_api *api,
                                            uint32_t app, uint32_t page, uint32_t pool,
                                            uint32_t pool_bytes);

bool fpl_lut_color_resources_prepare_shared_profile(struct fpl_lut_color_resources *,
                                                    const struct fpl_lut_color_resource_api *,
                                                    uint32_t app, uint32_t page, uint32_t pool,
                                                    const struct fpl_lut_shared_pool_profile *);

/* Reuse the same GUI-owner lifecycle for an additional native page.
 * The descriptor, edit bytes and shared pool stay alive through restoration. */
bool fpl_lut_resources_prepare_page(struct fpl_lut_color_resources *state,
                                    const struct fpl_lut_color_resource_api *api,
                                    uint32_t app, uint32_t page, uint32_t pool,
                                    uint32_t pool_bytes,
                                    const struct fpl_lut_resource_page *resource);

/* verified_pool may refer to an earlier successful prepare using the same
 * immutable owner-published pool, with the same base, size and GUI app. */
bool fpl_lut_resources_prepare_extended_page(struct fpl_lut_color_resources *state,
                                              const struct fpl_lut_color_resource_api *api,
                                              uint32_t app, uint32_t page, uint32_t pool,
                                              const struct fpl_lut_shared_pool_profile *profile,
                                              const struct fpl_lut_resource_page *resource,
                                              const struct fpl_lut_color_resources *verified_pool);

/* Return 0 when ready/completed, 1 while the native UI still owns the page,
 * and -1 on an identity or cleanup failure. All calls require GUI ownership. */
int fpl_lut_color_resources_preflight(struct fpl_lut_color_resources *state);
int fpl_lut_color_resources_install(struct fpl_lut_color_resources *state);
int fpl_lut_color_resources_restore(struct fpl_lut_color_resources *state);

#endif
