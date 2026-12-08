#include "color_menu_lifecycle.h"

#include "color_menu_page.h"

#define MAIN_BASE 0xc0000000u
#define MAIN_END 0xc2f06a00u
#define NBU 0xc18d01a0u
#define STOCK_POOL 0xc18d01b4u
#define STOCK_POOL_BYTES 176152u
#define COLOR_POOL_RESERVE 4096u
#define TOOLS_POOL_APPEND_BUDGET 4096u
#define STOCK_PAGE 0xc1d6e7e6u
#define UI_CACHE 0xc37b6d1cu
#define UI_PAGE_COUNT 221u
#define UI_ENTRY_BYTES 44u

static bool ram(uint32_t address, uint32_t bytes)
{
    return address >= 0xc3000000u && address <= 0xc8000000u - bytes;
}

static bool text_is(struct fpl_lut_color_resources *state, uint32_t address,
                    const char *expected)
{
    if (address < STOCK_POOL || address > STOCK_POOL + STOCK_POOL_BYTES - 40)
        return false;
    for (uint32_t i = 0; i < 40; ++i) {
        const uint8_t value = state->api.read8(state->api.context, address + i);
        if ((uint8_t)expected[i] != value)
            return false;
        if (!value)
            return true;
    }
    return false;
}

static int discover(struct fpl_lut_color_resources *state)
{
    const char *page_name = state->resource ? state->resource->name : "ColorButtonMenu";
    const uint32_t stock_page = state->resource ? state->resource->stock_address : STOCK_PAGE;
    const uint32_t count = state->api.read32(state->api.context, state->app + 0x80);
    const uint32_t screens = state->api.read32(state->api.context, state->app + 0x8c);
    if (count != UI_PAGE_COUNT || !ram(screens, count * 4))
        return -2;

    uint32_t found_layout = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t layout = state->api.read32(state->api.context, screens + i * 4);
        if (!ram(layout, 100) || state->api.read32(state->api.context, layout + 4) != state->app)
            return -3;
        if (text_is(state, state->api.read32(state->api.context, layout + 8), page_name)) {
            if (found_layout)
                return -4;
            found_layout = layout;
        }
    }
    if (!found_layout)
        return -5;

    const uint32_t reader = state->api.read32(state->api.context, found_layout + 0x24);
    if (!ram(reader, 0xb8) ||
        state->api.read32(state->api.context, reader + 0x24) != NBU ||
        state->api.read32(state->api.context, reader + 0xa8) != UI_PAGE_COUNT)
        return -6;
    const uint32_t index = state->api.read32(state->api.context, reader + 0xac);
    const uint32_t pool = state->api.read32(state->api.context, reader + 0x14);
    const uint32_t pool_bytes = state->api.read32(state->api.context, reader + 0x10);
    const bool stock_pool = pool == STOCK_POOL && pool_bytes == STOCK_POOL_BYTES;
    const bool shared_pool = state->shared_pool && pool == state->replacement_pool &&
                             pool_bytes == state->replacement_pool_bytes;
    if (!ram(index, UI_PAGE_COUNT * UI_ENTRY_BYTES) ||
        (!shared_pool && !stock_pool))
        return -7;

    uint32_t found_entry = UINT32_MAX;
    uint32_t stock_offset = 0;
    for (uint32_t i = 0; i < UI_PAGE_COUNT; ++i) {
        const uint32_t entry = index + i * UI_ENTRY_BYTES;
        if (text_is(state, state->api.read32(state->api.context, entry + 4), page_name)) {
            if (found_entry != UINT32_MAX)
                return -8;
            found_entry = entry;
            stock_offset = state->api.read32(state->api.context, entry + 8);
        }
    }
    if (found_entry == UINT32_MAX || stock_offset + NBU != stock_page)
        return -9;
    if (state->layout && (state->layout != found_layout || state->reader != reader ||
                         state->index != index || state->entry != found_entry))
        return -10;

    state->layout = found_layout;
    state->reader = reader;
    state->index = index;
    state->entry = found_entry;
    state->stock_offset = stock_offset;
    state->stock_pool = STOCK_POOL;
    state->stock_pool_bytes = STOCK_POOL_BYTES;
    return 0;
}

static int safe_to_replace(struct fpl_lut_color_resources *state)
{
    const uint32_t current = state->api.read32(state->api.context, state->app + 0x84c);
    const uint32_t held = state->api.read32(state->api.context, state->app + 0x848);
    const uint32_t busy = state->api.read8(state->api.context, UI_CACHE + 0x28);
    const uint32_t tree = state->api.read32(state->api.context, state->layout + 0xc);
    if (busy || current == state->layout || held == state->layout)
        return 1;
    if (tree && (!ram(tree, 16) || state->api.read32(state->api.context, tree + 0xc) != 1))
        return 1;
    return 0;
}

static int evict(struct fpl_lut_color_resources *state)
{
    if (state->api.read32(state->api.context, UI_CACHE + 4) == state->layout) {
        if (state->api.release_cache(state->api.context) ||
            state->api.read32(state->api.context, UI_CACHE + 4))
            return -1;
    }
    if (state->api.read32(state->api.context, state->layout + 0xc)) {
        if (state->api.unload_layout(state->api.context, state->layout) ||
            state->api.read32(state->api.context, state->layout + 0xc))
            return -1;
    }
    return 0;
}

static bool prepare(struct fpl_lut_color_resources *state,
                    const struct fpl_lut_color_resource_api *api,
                    uint32_t app, uint32_t page, uint32_t pool,
                    uint32_t pool_bytes, bool shared,
                    const struct fpl_lut_resource_page *resource,
                    const struct fpl_lut_shared_pool_profile *profile)
{
    const size_t page_bytes = resource ? resource->page_bytes : FPL_COLOR_PAGE_BYTES;
    const uint32_t pool_limit = STOCK_POOL_BYTES + COLOR_POOL_RESERVE +
                               (profile ? TOOLS_POOL_APPEND_BUDGET : 0u);
    const bool check_label = shared && (!profile || profile->color_label_present);
    if (profile && (!shared || (!resource && !profile->color_label_present) ||
                    pool_bytes != profile->bytes ||
                    pool_bytes < STOCK_POOL_BYTES + COLOR_POOL_RESERVE || ((pool | pool_bytes) & 3u)))
        return false;
    if (resource && (!resource->name || !resource->stock_bytes || !page_bytes ||
        resource->stock_address < MAIN_BASE || resource->stock_address >= MAIN_END ||
        resource->stock_bytes > MAIN_END - resource->stock_address ||
        !resource->edits || !resource->edit_count))
        return false;
    if (!state || !api || !api->gui_owner || !api->owned_range || !api->read32 ||
        !api->read8 || !api->write32 || !api->publish || !api->unload_layout ||
        !api->release_cache || !api->gui_owner(api->context) || !ram(app, 0x900) ||
        pool_bytes < FPL_COLOR_POOL_BYTES || pool_bytes > pool_limit ||
        page_bytes > UINT32_MAX || page > UINT32_MAX - page_bytes || pool > UINT32_MAX - pool_bytes ||
        !api->owned_range(api->context, page, page_bytes) ||
        !api->owned_range(api->context, pool, pool_bytes) ||
        (page < pool + pool_bytes && pool < page + page_bytes))
        return false;

    state->api.context = api->context;
    state->api.gui_owner = api->gui_owner;
    state->api.owned_range = api->owned_range;
    state->api.read32 = api->read32;
    state->api.read8 = api->read8;
    state->api.write32 = api->write32;
    state->api.publish = api->publish;
    state->api.unload_layout = api->unload_layout;
    state->api.release_cache = api->release_cache;
    state->app = app;
    state->layout = 0;
    state->reader = 0;
    state->index = 0;
    state->entry = 0;
    state->stock_offset = 0;
    state->stock_pool = 0;
    state->stock_pool_bytes = 0;
    state->replacement_page = page;
    state->replacement_pool = pool;
    state->replacement_pool_bytes = pool_bytes;
    state->installed = 0;
    state->fault = 0;
    state->shared_pool = shared;
    state->resource = resource;
    if (profile) {
        /* Verify the stock prefix before preparing any extended page. Tools
         * retains the existing LUT suffix, so its offsets are never rewritten. */
        for (uint32_t at = 0; at < STOCK_POOL_BYTES; at += 4u) {
            if (api->read32(api->context, pool + at) != api->read32(api->context, STOCK_POOL + at)) {
                state->fault = 1;
                return false;
            }
        }
    }
    if (check_label) {
        static const char label[] = "LUT";
        for (unsigned i = 0; i < sizeof label; ++i)
            if (api->read8(api->context, pool + STOCK_POOL_BYTES + i) != (uint8_t)label[i]) {
                state->fault = 1;
                return false;
            }
    }
    const bool built = resource ? fpl_lut_build_resource_page((uint8_t *)(uintptr_t)page,
        page_bytes, page_bytes, (const uint8_t *)resource->stock_address, resource->stock_bytes,
        resource->edits, resource->edit_count) :
        fpl_lut_color_build_page((uint8_t *)(uintptr_t)page, FPL_COLOR_PAGE_BYTES);
    if (!built ||
        (!shared && !fpl_lut_color_build_pool((uint8_t *)(uintptr_t)pool, pool_bytes))) {
        state->fault = 1;
        return false;
    }
    const int found = discover(state);
    state->fault = found < 0 ? (uint32_t)-found : 0;
    return !state->fault;
}

bool fpl_lut_color_resources_prepare(struct fpl_lut_color_resources *state,
                                     const struct fpl_lut_color_resource_api *api,
                                     uint32_t app, uint32_t page, uint32_t pool)
{
    return prepare(state, api, app, page, pool, FPL_COLOR_POOL_BYTES, false, 0, 0);
}

bool fpl_lut_color_resources_prepare_shared(struct fpl_lut_color_resources *state,
                                            const struct fpl_lut_color_resource_api *api,
                                            uint32_t app, uint32_t page, uint32_t pool,
                                            uint32_t pool_bytes)
{
    return prepare(state, api, app, page, pool, pool_bytes, true, 0, 0);
}

bool fpl_lut_color_resources_prepare_shared_profile(struct fpl_lut_color_resources *state,
                                                    const struct fpl_lut_color_resource_api *api,
                                                    uint32_t app, uint32_t page, uint32_t pool,
                                                    const struct fpl_lut_shared_pool_profile *profile)
{
    return profile && prepare(state, api, app, page, pool, profile->bytes, true, 0, profile);
}

bool fpl_lut_resources_prepare_page(struct fpl_lut_color_resources *state,
                                    const struct fpl_lut_color_resource_api *api,
                                    uint32_t app, uint32_t page, uint32_t pool,
                                    uint32_t pool_bytes,
                                    const struct fpl_lut_resource_page *resource)
{
    return resource && prepare(state, api, app, page, pool, pool_bytes, true, resource, 0);
}

bool fpl_lut_resources_prepare_extended_page(struct fpl_lut_color_resources *state,
                                              const struct fpl_lut_color_resource_api *api,
                                              uint32_t app, uint32_t page, uint32_t pool,
                                              const struct fpl_lut_shared_pool_profile *profile,
                                              const struct fpl_lut_resource_page *resource)
{
    return profile && resource &&
           prepare(state, api, app, page, pool, profile->bytes, true, resource, profile);
}

int fpl_lut_color_resources_preflight(struct fpl_lut_color_resources *state)
{
    if (!state || !state->layout || state->fault || state->installed ||
        !state->api.gui_owner(state->api.context) || discover(state))
        return -1;
    return safe_to_replace(state);
}

int fpl_lut_color_resources_install(struct fpl_lut_color_resources *state)
{
    const int ready = fpl_lut_color_resources_preflight(state);
    if (ready)
        return ready;
    if (state->shared_pool &&
        (state->api.read32(state->api.context, state->reader + 0x14) != state->replacement_pool ||
         state->api.read32(state->api.context, state->reader + 0x10) != state->replacement_pool_bytes))
        return -1;
    if (evict(state)) {
        state->fault = 1;
        return -1;
    }
    if (safe_to_replace(state))
        return 1;

    state->installed = 1;
    if (!state->shared_pool) {
        state->api.write32(state->api.context, state->reader + 0x14, state->replacement_pool);
        state->api.write32(state->api.context, state->reader + 0x10, state->replacement_pool_bytes);
        state->api.publish(state->api.context);
    }
    state->api.write32(state->api.context, state->entry + 8,
                       state->replacement_page - NBU);
    state->api.publish(state->api.context);
    if (state->api.read32(state->api.context, state->reader + 0x14) != state->replacement_pool ||
        state->api.read32(state->api.context, state->reader + 0x10) != state->replacement_pool_bytes ||
        state->api.read32(state->api.context, state->entry + 8) != state->replacement_page - NBU) {
        return -1;
    }
    return 0;
}

int fpl_lut_color_resources_restore(struct fpl_lut_color_resources *state)
{
    if (!state || state->fault || !state->api.gui_owner(state->api.context))
        return -1;
    if (!state->installed)
        return 0;
    const uint32_t page_offset = state->api.read32(state->api.context, state->entry + 8);
    const uint32_t pool = state->api.read32(state->api.context, state->reader + 0x14);
    const uint32_t pool_bytes = state->api.read32(state->api.context, state->reader + 0x10);
    if (state->shared_pool &&
        (pool != state->replacement_pool || pool_bytes != state->replacement_pool_bytes))
        return -1;
    if (state->api.read32(state->api.context, state->reader + 0xac) != state->index ||
        (page_offset != state->replacement_page - NBU && page_offset != state->stock_offset) ||
        (pool != state->replacement_pool && pool != state->stock_pool) ||
        (pool_bytes != state->replacement_pool_bytes && pool_bytes != state->stock_pool_bytes))
        return -1;
    int ready = safe_to_replace(state);
    if (ready)
        return ready;
    if (evict(state))
        return -1;
    if (safe_to_replace(state))
        return 1;

    state->api.write32(state->api.context, state->entry + 8, state->stock_offset);
    state->api.publish(state->api.context);
    if (!state->shared_pool) {
        state->api.write32(state->api.context, state->reader + 0xac, state->index);
        state->api.write32(state->api.context, state->reader + 0x14, state->stock_pool);
        state->api.write32(state->api.context, state->reader + 0x10, state->stock_pool_bytes);
        state->api.publish(state->api.context);
    }
    const uint32_t expected_pool = state->shared_pool ? state->replacement_pool : state->stock_pool;
    const uint32_t expected_bytes = state->shared_pool ? state->replacement_pool_bytes : state->stock_pool_bytes;
    if (state->api.read32(state->api.context, state->reader + 0x14) != expected_pool ||
        state->api.read32(state->api.context, state->reader + 0x10) != expected_bytes ||
        state->api.read32(state->api.context, state->entry + 8) != state->stock_offset)
        return -1;
    state->installed = 0;
    return 0;
}
