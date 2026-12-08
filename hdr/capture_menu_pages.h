#ifndef FPL_HDR_CAPTURE_MENU_PAGES_H
#define FPL_HDR_CAPTURE_MENU_PAGES_H

#include "../lut/color_menu_lifecycle.h"

enum { FPL_HDR_QUALITY_CORE_PAGES = 3, FPL_HDR_QUALITY_PAGES = 4 };
enum { FPL_HDR_PAGES_CORE_READY = 2, FPL_HDR_PAGES_VIEW_UNAVAILABLE = 3 };
enum fpl_hdr_menu_phase {
    FPL_HDR_PAGES_IDLE, FPL_HDR_PAGES_ALLOCATE, FPL_HDR_PAGES_PREPARE,
    FPL_HDR_PAGES_PREFLIGHT, FPL_HDR_PAGES_INSTALL, FPL_HDR_PAGES_READY, FPL_HDR_PAGES_VIEW,
};

struct fpl_hdr_menu_pages {
    struct fpl_lut_color_resources pages[FPL_HDR_QUALITY_PAGES];
    unsigned prepared;
    unsigned phase, page;
    bool install_failed, core_installed;
};

struct fpl_hdr_page_storage {
    void *context;
    uint32_t (*allocate)(void *, uint32_t bytes);
    bool (*release)(void *, uint32_t address);
    uint32_t address;
    uint32_t bytes;
};

/* The lease remains owned after a failed/deferred start. Stop restores all
 * installed pages before returning the allocation. */
int fpl_hdr_menu_pages_start(struct fpl_hdr_menu_pages *, struct fpl_hdr_page_storage *,
                             const struct fpl_lut_color_resource_api *, uint32_t app, uint32_t pool,
                             const struct fpl_lut_shared_pool_profile *,
                             const struct fpl_lut_resource_page resources[FPL_HDR_QUALITY_PAGES]);
int fpl_hdr_menu_pages_stop(struct fpl_hdr_menu_pages *, struct fpl_hdr_page_storage *);

/* Call on the current GUI owner, with its already-published shared pool and
 * nonoverlapping, module-owned page buffers. */
bool fpl_hdr_menu_pages_prepare(struct fpl_hdr_menu_pages *,
                               const struct fpl_lut_color_resource_api *, uint32_t app,
                               const uint32_t page_buffers[FPL_HDR_QUALITY_PAGES], uint32_t pool,
                               const struct fpl_lut_shared_pool_profile *,
                               const struct fpl_lut_resource_page resources[FPL_HDR_QUALITY_PAGES]);

/* Use one owned allocation for the aligned page buffers. */
bool fpl_hdr_menu_pages_prepare_in_arena(
    struct fpl_hdr_menu_pages *, const struct fpl_lut_color_resource_api *, uint32_t app,
    uint32_t arena, uint32_t arena_bytes, uint32_t pool,
    const struct fpl_lut_shared_pool_profile *,
    const struct fpl_lut_resource_page resources[FPL_HDR_QUALITY_PAGES]);

/* The owner keeps page buffers, pool and selection callback alive until
 * restore returns zero. A positive result means retry at the next safe GUI point. */
int fpl_hdr_menu_pages_install(struct fpl_hdr_menu_pages *);
int fpl_hdr_menu_pages_restore(struct fpl_hdr_menu_pages *);

#endif
