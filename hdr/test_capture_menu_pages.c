#include "capture_menu_pages.h"

#include <assert.h>
#include <stdio.h>

static unsigned next_entry, installs, restore_count;
static unsigned busy_preflight, busy_install, busy_restore;
static unsigned failed_install, failed_prepare;
static unsigned restore_order[FPL_HDR_QUALITY_PAGES];
static uint32_t page_addresses[FPL_HDR_QUALITY_PAGES];
static unsigned allocations, releases;
static bool allocation_fails, release_fails, owns_gui = true;

static bool gui_owner(void *context)
{
    (void)context;
    return owns_gui;
}

static bool owns_arena(void *context, uint32_t address, uint32_t bytes)
{
    (void)context;
    return address == 64 && bytes <= 128;
}

static uint32_t allocate_arena(void *context, uint32_t bytes)
{
    (void)context;
    assert(bytes == 128);
    ++allocations;
    return allocation_fails ? 0 : 64;
}

static bool release_arena(void *context, uint32_t address)
{
    (void)context;
    assert(address == 64);
    ++releases;
    return !release_fails;
}

bool fpl_lut_resources_prepare_extended_page(struct fpl_lut_color_resources *state,
                                             const struct fpl_lut_color_resource_api *api,
                                             uint32_t app, uint32_t page, uint32_t pool,
                                             const struct fpl_lut_shared_pool_profile *profile,
                                             const struct fpl_lut_resource_page *resource,
                                             const struct fpl_lut_color_resources *verified_pool)
{
    (void)api;
    (void)app;
    assert(page && pool && profile->bytes && resource->page_bytes);
    assert((!next_entry && !verified_pool) ||
           (next_entry && verified_pool && verified_pool->entry == 1));
    page_addresses[next_entry] = page;
    state->reader = 1;
    state->index = 2;
    state->entry = ++next_entry;
    return state->entry != failed_prepare;
}

int fpl_lut_color_resources_preflight(struct fpl_lut_color_resources *state)
{
    return state->entry == busy_preflight ? 1 : 0;
}

int fpl_lut_color_resources_install(struct fpl_lut_color_resources *state)
{
    if (state->entry == busy_install)
        return 1;
    assert(!state->installed);
    state->installed = 1;
    ++installs;
    return state->entry == failed_install ? -1 : 0;
}

int fpl_lut_color_resources_restore(struct fpl_lut_color_resources *state)
{
    if (state->entry == busy_restore)
        return 1;
    assert(state->installed);
    restore_order[restore_count++] = state->entry;
    state->installed = 0;
    return 0;
}

int main(void)
{
    struct fpl_hdr_menu_pages state = {0};
    struct fpl_lut_color_resource_api api = {.gui_owner = gui_owner, .owned_range = owns_arena};
    struct fpl_lut_shared_pool_profile profile = {180872, false};
    struct fpl_lut_resource_page pages[FPL_HDR_QUALITY_PAGES] = {
        {.page_bytes = 32}, {.page_bytes = 32}, {.page_bytes = 32}, {.page_bytes = 32},
    };
    const uint32_t overlap[] = {64, 80, 128, 160};
    const uint32_t buffers[] = {64, 96, 128, 160};
    assert(!fpl_hdr_menu_pages_prepare(&state, &api, 1, overlap, 1024, &profile, pages));
    assert(next_entry == 0);
    assert(fpl_hdr_menu_pages_prepare(&state, &api, 1, buffers, 1024, &profile, pages));

    busy_preflight = 3;
    assert(fpl_hdr_menu_pages_install(&state) == 1 && installs == 0);
    assert(state.phase == FPL_HDR_PAGES_PREFLIGHT && state.page == 2);
    busy_preflight = 0;
    busy_install = 3;
    assert(fpl_hdr_menu_pages_install(&state) == 1 && installs == 2);
    assert(state.phase == FPL_HDR_PAGES_INSTALL && state.page == 2);
    busy_install = 0;
    assert(fpl_hdr_menu_pages_install(&state) == 0 && installs == FPL_HDR_QUALITY_CORE_PAGES);
    assert(state.phase == FPL_HDR_PAGES_READY);

    busy_restore = 2;
    assert(fpl_hdr_menu_pages_restore(&state) == 1);
    assert(state.prepared == FPL_HDR_QUALITY_CORE_PAGES && restore_count == 1);
    busy_restore = 0;
    assert(fpl_hdr_menu_pages_restore(&state) == 0 && state.prepared == 0);
    assert(restore_count == FPL_HDR_QUALITY_CORE_PAGES);
    for (unsigned i = 0; i < restore_count; ++i)
        assert(restore_order[i] == FPL_HDR_QUALITY_CORE_PAGES - i);

    next_entry = installs = restore_count = 0;
    failed_install = 2;
    assert(fpl_hdr_menu_pages_prepare(&state, &api, 1, buffers, 1024, &profile, pages));
    assert(fpl_hdr_menu_pages_install(&state) == -1 && installs == 2);
    assert(fpl_hdr_menu_pages_install(&state) == -1 && installs == 2);
    assert(fpl_hdr_menu_pages_restore(&state) == 0);
    assert(restore_count == 2 && restore_order[0] == 2 && restore_order[1] == 1);

    next_entry = 0;
    pages[1].page_bytes = 29;
    assert(!fpl_hdr_menu_pages_prepare_in_arena(&state, &api, 1, 64, 127, 1024, &profile, pages));
    assert(!fpl_hdr_menu_pages_prepare_in_arena(&state, &api, 1, 66, 128, 1024, &profile, pages));
    assert(!fpl_hdr_menu_pages_prepare_in_arena(&state, &api, 1, 68, 128, 1024, &profile, pages));
    assert(next_entry == 0);
    assert(fpl_hdr_menu_pages_prepare_in_arena(&state, &api, 1, 64, 128, 1024, &profile, pages));
    for (unsigned i = 0; i < FPL_HDR_QUALITY_CORE_PAGES; ++i)
        assert(page_addresses[i] == buffers[i]);
    assert(fpl_hdr_menu_pages_restore(&state) == 0);

    struct fpl_hdr_page_storage storage = {.allocate = allocate_arena, .release = release_arena, .bytes = 128};
    next_entry = installs = restore_count = failed_install = 0;
    owns_gui = false;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) == -1);
    assert(!allocations && !storage.address);
    owns_gui = true;
    allocation_fails = true;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) == -1);
    assert(allocations == 1 && !storage.address && !state.prepared);
    allocation_fails = false;
    busy_preflight = 3;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) == 1);
    assert(allocations == 2 && storage.address == 64 && installs == 0);
    busy_preflight = 0;
    busy_install = 4;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) == FPL_HDR_PAGES_CORE_READY);
    assert(allocations == 2 && installs == FPL_HDR_QUALITY_CORE_PAGES && state.core_installed);
    busy_install = 0;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) == 0);
    assert(allocations == 2 && installs == FPL_HDR_QUALITY_PAGES);
    busy_restore = 3;
    assert(fpl_hdr_menu_pages_stop(&state, &storage) == 1);
    assert(storage.address == 64 && releases == 0 && restore_count == 1);
    busy_restore = 0;
    release_fails = true;
    assert(fpl_hdr_menu_pages_stop(&state, &storage) == -1 && storage.address == 64);
    assert(releases == 1 && restore_count == FPL_HDR_QUALITY_PAGES);
    release_fails = false;
    assert(fpl_hdr_menu_pages_stop(&state, &storage) == 0);
    assert(releases == 2 && !storage.address);
    assert(fpl_hdr_menu_pages_stop(&state, &storage) == 0 && releases == 2);

    next_entry = installs = restore_count = 0;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) == 0);
    assert(installs == FPL_HDR_QUALITY_PAGES && state.phase == FPL_HDR_PAGES_READY);
    assert(fpl_hdr_menu_pages_stop(&state, &storage) == 0);

    next_entry = installs = restore_count = 0;
    failed_prepare = FPL_HDR_QUALITY_PAGES;
    assert(fpl_hdr_menu_pages_start(&state, &storage, &api, 1, 1024, &profile, pages) ==
           FPL_HDR_PAGES_VIEW_UNAVAILABLE);
    assert(installs == FPL_HDR_QUALITY_CORE_PAGES && state.core_installed);
    assert(fpl_hdr_menu_pages_stop(&state, &storage) == 0);
    puts("HDR quality pages: owned storage, alignment, overlap, deferral and restore passed");
    return 0;
}
