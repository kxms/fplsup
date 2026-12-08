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

    for (unsigned i = 0; i < FPL_HDR_QUALITY_CORE_PAGES; ++i) {
        state->page = i;
        if (!fpl_lut_resources_prepare_extended_page(&state->pages[i], api, app,
                page_buffers[i], pool, profile, &resources[i], i ? &state->pages[0] : NULL))
            return false;
        if (i && (state->pages[i].reader != state->pages[0].reader ||
                  state->pages[i].index != state->pages[0].index))
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (state->pages[i].entry == state->pages[j].entry)
                return false;
    }
    state->prepared = FPL_HDR_QUALITY_CORE_PAGES;
    return true;
}

bool fpl_hdr_menu_pages_prepare_in_arena(
    struct fpl_hdr_menu_pages *state, const struct fpl_lut_color_resource_api *api, uint32_t app,
    uint32_t arena, uint32_t arena_bytes, uint32_t pool, const struct fpl_lut_shared_pool_profile *profile,
    const struct fpl_lut_resource_page resources[FPL_HDR_QUALITY_PAGES])
{
    if (!api || !api->owned_range || !resources || !arena || (arena & 3u) ||
        !arena_bytes || arena_bytes > UINT32_MAX - arena ||
        !api->owned_range(api->context, arena, arena_bytes))
        return false;

    uint32_t page_buffers[FPL_HDR_QUALITY_PAGES];
    uint64_t offset = 0;
    for (unsigned i = 0; i < FPL_HDR_QUALITY_PAGES; ++i) {
        const uint64_t page_bytes = resources[i].page_bytes;
        if (!page_bytes || page_bytes > arena_bytes - offset)
            return false;
        page_buffers[i] = arena + (uint32_t)offset;
        offset += (page_bytes + 3u) & ~UINT64_C(3);
        if (offset > arena_bytes)
            return false;
    }
    return fpl_hdr_menu_pages_prepare(state, api, app, page_buffers, pool, profile, resources);
}

int fpl_hdr_menu_pages_install(struct fpl_hdr_menu_pages *state)
{
    if (!state || state->prepared < FPL_HDR_QUALITY_CORE_PAGES || state->install_failed)
        return -1;
    state->phase = FPL_HDR_PAGES_PREFLIGHT;
    for (unsigned i = 0; i < FPL_HDR_QUALITY_CORE_PAGES; ++i) {
        if (!state->pages[i].installed) {
            state->page = i;
            int result = fpl_lut_color_resources_preflight(&state->pages[i]);
            if (result) {
                state->install_failed = result < 0;
                return result;
            }
        }
    }
    state->phase = FPL_HDR_PAGES_INSTALL;
    for (unsigned i = 0; i < FPL_HDR_QUALITY_CORE_PAGES; ++i) {
        if (!state->pages[i].installed) {
            state->page = i;
            int result = fpl_lut_color_resources_install(&state->pages[i]);
            if (result) {
                state->install_failed = result < 0;
                return result;
            }
        }
    }
    state->phase = FPL_HDR_PAGES_READY;
    state->core_installed = true;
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
    state->phase = FPL_HDR_PAGES_IDLE;
    state->page = 0;
    state->install_failed = false;
    state->core_installed = false;
    return 0;
}

int fpl_hdr_menu_pages_start(struct fpl_hdr_menu_pages *state, struct fpl_hdr_page_storage *storage,
                             const struct fpl_lut_color_resource_api *api, uint32_t app, uint32_t pool,
                             const struct fpl_lut_shared_pool_profile *profile,
                             const struct fpl_lut_resource_page resources[FPL_HDR_QUALITY_PAGES])
{
    if (!state || !storage || !storage->allocate || !storage->release || !storage->bytes ||
        !api || !api->gui_owner || !api->gui_owner(api->context))
        return -1;
    if (!storage->address) {
        state->phase = FPL_HDR_PAGES_ALLOCATE;
        if (state->prepared)
            return -1;
        storage->address = storage->allocate(storage->context, storage->bytes);
        if (!storage->address)
            return -1;
    }
    if (!state->prepared) {
        state->phase = FPL_HDR_PAGES_PREPARE;
        if (!fpl_hdr_menu_pages_prepare_in_arena(
                state, api, app, storage->address, storage->bytes, pool, profile, resources))
            return -1;
    }
    if (!state->core_installed) {
        const int result = fpl_hdr_menu_pages_install(state);
        if (result)
            return result;
    }
    struct fpl_lut_color_resources *view = &state->pages[FPL_HDR_QUALITY_CORE_PAGES];
    state->phase = FPL_HDR_PAGES_VIEW;
    state->page = FPL_HDR_QUALITY_CORE_PAGES;
    if (state->prepared == FPL_HDR_QUALITY_CORE_PAGES) {
        uint32_t offset = 0;
        for (unsigned i = 0; i < FPL_HDR_QUALITY_CORE_PAGES; ++i)
            offset += (resources[i].page_bytes + 3u) & ~3u;
        if (!fpl_lut_resources_prepare_extended_page(view, api, app, storage->address + offset,
                pool, profile, &resources[state->page], &state->pages[0]) ||
            view->reader != state->pages[0].reader || view->index != state->pages[0].index)
            return FPL_HDR_PAGES_VIEW_UNAVAILABLE;
        for (unsigned i = 0; i < FPL_HDR_QUALITY_CORE_PAGES; ++i)
            if (view->entry == state->pages[i].entry)
                return FPL_HDR_PAGES_VIEW_UNAVAILABLE;
        state->prepared = FPL_HDR_QUALITY_PAGES;
    }
    const int result = fpl_lut_color_resources_install(view);
    if (result == 1)
        return FPL_HDR_PAGES_CORE_READY;
    if (result < 0)
        return FPL_HDR_PAGES_VIEW_UNAVAILABLE;
    state->phase = FPL_HDR_PAGES_READY;
    return 0;
}

int fpl_hdr_menu_pages_stop(struct fpl_hdr_menu_pages *state, struct fpl_hdr_page_storage *storage)
{
    if (!storage || !storage->release)
        return -1;
    const int result = fpl_hdr_menu_pages_restore(state);
    if (result || !storage->address)
        return result;
    if (!storage->release(storage->context, storage->address))
        return -1;
    storage->address = 0;
    return 0;
}
