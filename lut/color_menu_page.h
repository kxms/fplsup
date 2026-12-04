#ifndef FPL_LUT_COLOR_MENU_PAGE_H
#define FPL_LUT_COLOR_MENU_PAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { FPL_COLOR_PAGE_BYTES = 33513, FPL_COLOR_POOL_BYTES = 176168 };

struct color_page_edit {
    size_t offset;
    const uint8_t *before;
    size_t before_bytes;
    const uint8_t *after;
    size_t after_bytes;
};

struct fpl_lut_resource_page {
    const char *name;
    uintptr_t stock_address;
    size_t stock_bytes, page_bytes;
    const struct color_page_edit *edits;
    size_t edit_count;
};

/* Validate every edit and the resulting size before writing to the output. */
bool fpl_lut_build_resource_page(uint8_t *page, size_t capacity, size_t page_bytes,
                                 const uint8_t *stock, size_t stock_bytes,
                                 const struct color_page_edit *edits, size_t count);

/* Build into caller-owned buffers in 0xc4000000..0xc8000000, outside MAIN.
 * Keep them alive while any parsed page can refer to the replacement pool. */
bool fpl_lut_color_build_page(uint8_t *page, size_t bytes);
bool fpl_lut_color_build_pool(uint8_t *pool, size_t bytes);
const char *fpl_lut_color_localized_text(void *locale, const char *key);

#endif
