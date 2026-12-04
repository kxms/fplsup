#ifndef FPL_DISPLAY_MENU_RESOURCES_H
#define FPL_DISPLAY_MENU_RESOURCES_H

#include <stdbool.h>
#include <stdint.h>

enum {
    FPL_DESQUEEZE_PAGE_BYTES = 203799,
    FPL_DISPLAY_WITH_FLIP_PAGE_BYTES = 212517,
    FPL_DISPLAY_WITH_TAP_PAGE_BYTES = 221956,
};

struct fpl_display_menu_resource_api {
    void *context;
    bool (*gui_owner)(void *);
    bool (*owned_range)(void *, uint32_t, uint32_t);
    uint32_t (*read32)(void *, uint32_t);
    uint8_t (*read8)(void *, uint32_t);
    void (*write32)(void *, uint32_t, uint32_t);
    void (*publish)(void *);
    int32_t (*unload_layout)(void *, uint32_t);
    int32_t (*release_cache)(void *);
};

struct fpl_display_menu_resources {
    struct fpl_display_menu_resource_api api;
    uint32_t app, layout, reader, index, entry, stock_offset;
    uint32_t stock_pool, stock_pool_bytes;
    uint32_t replacement_page, replacement_page_bytes;
    uint32_t replacement_pool, replacement_pool_bytes;
    bool installed, fault;
};

/* Return 0 on success, 1 while the page is active/busy, and -1 on mismatch. */
bool fpl_display_menu_resources_prepare(struct fpl_display_menu_resources *,
                                        const struct fpl_display_menu_resource_api *,
                                        uint32_t app, uint32_t module_base,
                                        uint32_t module_bytes, uint32_t page,
                                        uint32_t page_bytes, uint32_t pool,
                                        uint32_t pool_bytes);
int32_t fpl_display_menu_resources_preflight(struct fpl_display_menu_resources *);
int32_t fpl_display_menu_resources_install(struct fpl_display_menu_resources *);
int32_t fpl_display_menu_resources_restore_preflight(struct fpl_display_menu_resources *);
int32_t fpl_display_menu_resources_restore(struct fpl_display_menu_resources *);

enum fpl_display_tools_tree {
    FPL_TOOLS_TREE_UNOBSERVED, FPL_TOOLS_TREE_INVALID,
    FPL_TOOLS_TREE_ROW_ABSENT, FPL_TOOLS_TREE_ROW_PRESENT
};
enum fpl_display_tools_tree fpl_display_menu_tools_tree(
    const struct fpl_display_menu_resources *);

#endif
