#ifndef FPL_DISPLAY_HDR_QUALITY_PROFILE_H
#define FPL_DISPLAY_HDR_QUALITY_PROFILE_H

#include "../hdr/capture_menu_pages.h"
#include "../hdr/capture_modes.h"

/* Supplied by the same camera build as the expanded pool and quality pages. */
struct fpl_display_hdr_quality_profile {
    const char *resident_name;
    const struct fpl_lut_resource_page *pages;
    struct fpl_lut_shared_pool_profile pool;
    uint32_t page_bytes, jpeg_fine, dng_jpeg;
    void *capture_context;
    bool (*get_capture_quality)(void *, uintptr_t capture_request, uint32_t *);
    /* Zero means published, or detached and drained when source is null. */
    int (*bind_capture_source)(void *, const struct fpl_hdr_quality_source *);
};

extern const struct fpl_display_hdr_quality_profile fpl_display_hdr_quality_profile;

#endif
