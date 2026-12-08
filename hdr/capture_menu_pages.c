#include "capture_menu_pages.h"

bool fpl_hdr_menu_pages_prepare(struct fpl_hdr_menu_pages *state,
                                const struct fpl_lut_color_resource_api *api, uint32_t app,
                                const uint32_t page_buffers[FPL_HDR_QUALITY_PAGES], uint32_t pool,
                                const struct fpl_lut_shared_pool_profile *profile,
                                const struct fpl_lut_resource_page resources[FPL_HDR_QUALITY_PAGES])
{
    if (!state || !api || !page_buffers || !profile || !resources || state->prepared)
        return false;

    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i) {
        const uint64_t start = page_buffers[i];
        const uint64_t end = start + resources[i].page_bytes;
        if (!resources[i].page_bytes || end > UINT32_MAX)
            return false;
        for (unsigned j = 0; j < i; ++j) {
            const uint64_t previous = page_buffers[j];
            if (start < previous + resources[j].page_bytes && previous < end)
                return false;
        }
    }

    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i) {
        if (!fpl_lut_resources_prepare_extended_page(&state->pages[i], api, app,
                page_buffers[i], pool, profile, &resources[i]))
            return false;
        if (i && (state->pages[i].reader != state->pages[0].reader ||
                  state->pages[i].index != state->pages[0].index))
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (state->pages[i].entry == state->pages[j].entry)
                return false;
    }
    state->prepared = FPL_HDR_QUALITY_PAGES;
    return true;
}

int fpl_hdr_menu_pages_install(struct fpl_hdr_menu_pages *state)
{
    if (!state || state->prepared != FPL_HDR_QUALITY_PAGES || state->install_failed)
        return -1;
    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i) {
        if (!state->pages[i].installed) {
            int result = fpl_lut_color_resources_preflight(&state->pages[i]);
            if (result) {
                state->install_failed = result < 0;
                return result;
            }
        }
    }
    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i) {
        if (!state->pages[i].installed) {
            int result = fpl_lut_color_resources_install(&state->pages[i]);
            if (result) {
                state->install_failed = result < 0;
                return result;
            }
        }
    }
    return 0;
}

int fpl_hdr_menu_pages_restore(struct fpl_hdr_menu_pages *state)
{
    if (!state)
        return -1;
    for (unsigned i = state->prepared; i; --i) {
        if (state->pages[i - 1u].installed) {
            int result = fpl_lut_color_resources_restore(&state->pages[i - 1u]);
            if (result)
                return result;
        }
    }
    state->prepared = 0;
    state->install_failed = false;
    return 0;
}
