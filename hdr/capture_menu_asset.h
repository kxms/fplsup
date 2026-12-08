#ifndef FPL_HDR_CAPTURE_MENU_ASSET_H
#define FPL_HDR_CAPTURE_MENU_ASSET_H

#include "capture_menu_pages.h"

/* The build supplies the exact stock-page identities. The sidecar contains
 * only guarded edit data. Keep its storage live until the pages are restored. */
bool fpl_hdr_menu_asset_read(const uint8_t *data, size_t bytes, uint32_t pool_bytes,
                             const struct fpl_lut_resource_page stock[FPL_HDR_QUALITY_PAGES],
                             struct fpl_lut_resource_page pages[FPL_HDR_QUALITY_PAGES],
                             struct color_page_edit *edits, size_t edit_capacity);

#endif
