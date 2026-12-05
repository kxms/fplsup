#include "menu_resources.h"

#include <stddef.h>

#ifndef FPL_DISPLAY_SHARED_POOL_RESERVE
#define FPL_DISPLAY_SHARED_POOL_RESERVE 0u
#endif

enum {
    NBU_BASE = 0xc18d01a0u,
    STOCK_POOL = 0xc18d01b4u,
    STOCK_POOL_BYTES = 176152u,
    STOCK_PAGE = 0xc2b4b7e9u,
    STOCK_PAGE_BYTES = 195081u,
    PAGE_COUNT = 221u,
    MAX_PAGES = 256u,
    INDEX_ENTRY_BYTES = 44u,
    UI_CACHE = 0xc37b6d1cu,
};

static bool ram(uint32_t address, uint32_t bytes)
{
    return bytes && bytes <= 0x05000000u &&
           address >= 0xc3000000u && address <= 0xc8000000u - bytes;
}

/* The native object child vector starts at object + 0x50. Its count and
 * backing-array pointer are the fields read by the stock child accessor. */
static bool find_child(const struct fpl_display_menu_resources *state,
                       uint32_t parent, uint32_t id, uint32_t *child)
{
    *child = 0;
    if ((parent & 3u) || !ram(parent, 0x64u))
        return false;
    const struct fpl_display_menu_resource_api *api = &state->api;
    const uint32_t count = api->read32(api->context, parent + 0x54u);
    if (!count)
        return true;
    const uint32_t children = api->read32(api->context, parent + 0x60u);
    if (count > 64u || (children & 3u) || !ram(children, count * 4u))
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t node = api->read32(api->context, children + i * 4u);
        if ((node & 3u) || !ram(node, 0x20u))
            return false;
        if (api->read32(api->context, node + 0x18u) == id) {
            if (api->read32(api->context, node + 0x1cu) != parent || *child)
                return false;
            *child = node;
        }
    }
    return true;
}

enum fpl_display_tools_tree fpl_display_menu_tools_tree(
    const struct fpl_display_menu_resources *state)
{
    if (!state || !state->installed || !state->api.gui_owner(state->api.context))
        return FPL_TOOLS_TREE_UNOBSERVED;
    const struct fpl_display_menu_resource_api *api = &state->api;
    if (api->read32(api->context, state->app + 0x84cu) != state->layout)
        return FPL_TOOLS_TREE_UNOBSERVED;
    const uint32_t root = api->read32(api->context, state->layout + 0x0cu);
    uint32_t tabs, tools, stock_row, new_row;
    if (!find_child(state, root, 83u, &tabs) || !tabs ||
        !find_child(state, tabs, 101u, &tools) || !tools ||
        !find_child(state, tools, 103u, &stock_row) || !stock_row ||
        !find_child(state, tools, 35080u, &new_row))
        return FPL_TOOLS_TREE_INVALID;
    return new_row ? FPL_TOOLS_TREE_ROW_PRESENT : FPL_TOOLS_TREE_ROW_ABSENT;
}

static bool tools_name(const struct fpl_display_menu_resource_api *api, uint32_t address)
{
    static const char name[] = "Y2_5_1";
    if (!ram(address, sizeof name) &&
        !(address >= STOCK_POOL && address <= STOCK_POOL + STOCK_POOL_BYTES - sizeof name))
        return false;
    for (uint32_t i = 0; i < sizeof name; ++i)
        if (api->read8(api->context, address + i) != (uint8_t)name[i])
            return false;
    return true;
}

static bool original_pool(const struct fpl_display_menu_resource_api *api,
                          uint32_t pool, uint32_t bytes)
{
    if (pool == STOCK_POOL)
        return bytes == STOCK_POOL_BYTES;
    if ((pool & 3u) || bytes < STOCK_POOL_BYTES ||
        bytes > STOCK_POOL_BYTES + FPL_DISPLAY_SHARED_POOL_RESERVE || !ram(pool, bytes))
        return false;
    for (uint32_t i = 0; i < STOCK_POOL_BYTES; i += 4)
        if (api->read32(api->context, pool + i) != api->read32(api->context, STOCK_POOL + i))
            return false;
    return true;
}

static bool original_page(const struct fpl_display_menu_resource_api *api, uint32_t offset)
{
    if (offset == STOCK_PAGE - NBU_BASE)
        return true;
    const uint32_t address = NBU_BASE + offset;
    if (address < NBU_BASE || !ram(address, STOCK_PAGE_BYTES))
        return false;
    for (uint32_t i = 0; i < STOCK_PAGE_BYTES; ++i)
        if (api->read8(api->context, address + i) != api->read8(api->context, STOCK_PAGE + i))
            return false;
    return true;
}

static int32_t discover(struct fpl_display_menu_resources *state)
{
    const struct fpl_display_menu_resource_api *api = &state->api;
    const uint32_t count = api->read32(api->context, state->app + 0x80u);
    const uint32_t capacity = api->read32(api->context, state->app + 0x84u);
    const uint32_t screens = api->read32(api->context, state->app + 0x8cu);
    if (count < PAGE_COUNT || count > MAX_PAGES || count > capacity ||
        (screens & 3u) || !ram(screens, count * 4u))
        return -1;

    uint32_t found_layout = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t layout = api->read32(api->context, screens + i * 4u);
        if ((layout & 3u) || !ram(layout, 0x28u) ||
            api->read32(api->context, layout + 4u) != state->app)
            continue;
        if (tools_name(api, api->read32(api->context, layout + 8u))) {
            if (found_layout)
                return -1;
            found_layout = layout;
        }
    }
    if (!found_layout)
        return -1;

    const uint32_t reader = api->read32(api->context, found_layout + 0x24u);
    if ((reader & 3u) || !ram(reader, 0xb0u) ||
        api->read32(api->context, reader + 8u) != state->app ||
        api->read32(api->context, reader + 0x24u) != NBU_BASE)
        return -1;
    const uint32_t index_count = api->read32(api->context, reader + 0xa8u);
    const uint32_t index = api->read32(api->context, reader + 0xacu);
    if (index_count < PAGE_COUNT || index_count > MAX_PAGES || (index & 3u) ||
        !ram(index, index_count * INDEX_ENTRY_BYTES))
        return -1;
    const uint32_t pool = api->read32(api->context, reader + 0x14u);
    const uint32_t pool_bytes = api->read32(api->context, reader + 0x10u);

    uint32_t found_entry = 0;
    uint32_t current_offset = 0;
    for (uint32_t i = 0; i < index_count; ++i) {
        const uint32_t entry = index + i * INDEX_ENTRY_BYTES;
        if (tools_name(api, api->read32(api->context, entry + 4u))) {
            if (found_entry)
                return -1;
            found_entry = entry;
            current_offset = api->read32(api->context, entry + 8u);
        }
    }
    if (!found_entry)
        return -1;
    if (state->installed) {
        if (found_layout != state->layout || reader != state->reader ||
            index != state->index || found_entry != state->entry ||
            (pool != state->stock_pool && pool != state->replacement_pool) ||
            (pool_bytes != state->stock_pool_bytes && pool_bytes != state->replacement_pool_bytes) ||
            (current_offset != state->replacement_page - NBU_BASE &&
             current_offset != state->stock_offset))
            return -1;
    } else {
        if (pool == state->replacement_pool ||
            current_offset == state->replacement_page - NBU_BASE ||
            !original_pool(api, pool, pool_bytes) || !original_page(api, current_offset))
            return -1;
        state->stock_offset = current_offset;
        state->stock_pool = pool;
        state->stock_pool_bytes = pool_bytes;
    }

    state->layout = found_layout;
    state->reader = reader;
    state->index = index;
    state->entry = found_entry;
    return 0;
}

static int32_t safe_to_replace(struct fpl_display_menu_resources *state)
{
    const uint32_t current = state->api.read32(state->api.context, state->app + 0x84cu);
    const uint32_t held = state->api.read32(state->api.context, state->app + 0x848u);
    const uint32_t busy = state->api.read8(state->api.context, UI_CACHE + 0x28u);
    const uint32_t tree = state->api.read32(state->api.context, state->layout + 0x0cu);
    if (busy || current == state->layout || held == state->layout)
        return 1;
    if (tree && (!ram(tree, 16u) || state->api.read32(state->api.context, tree + 0x0cu) != 1u))
        return 1;
    return 0;
}

static int32_t evict(struct fpl_display_menu_resources *state)
{
    if (state->api.read32(state->api.context, UI_CACHE + 4u) == state->layout) {
        if (state->api.release_cache(state->api.context) ||
            state->api.read32(state->api.context, UI_CACHE + 4u))
            return -1;
    }
    if (state->api.read32(state->api.context, state->layout + 0x0cu)) {
        if (state->api.unload_layout(state->api.context, state->layout) ||
            state->api.read32(state->api.context, state->layout + 0x0cu))
            return -1;
    }
    return 0;
}

bool fpl_display_menu_resources_prepare(struct fpl_display_menu_resources *state,
                                        const struct fpl_display_menu_resource_api *api,
                                        uint32_t app, uint32_t module_base,
                                        uint32_t module_bytes, uint32_t page,
                                        uint32_t page_bytes, uint32_t pool,
                                        uint32_t pool_bytes)
{
    if (!state || !api || !api->gui_owner || !api->owned_range || !api->read32 ||
        !api->read8 || !api->write32 || !api->publish || !api->unload_layout ||
        !api->release_cache || !ram(app, 0x900u) ||
#ifdef FPL_SELECTED_TOOLS_PAGE_BYTES
        page_bytes != FPL_SELECTED_TOOLS_PAGE_BYTES ||
#else
        (page_bytes != FPL_DESQUEEZE_PAGE_BYTES && page_bytes != FPL_DISPLAY_WITH_FLIP_PAGE_BYTES &&
         page_bytes != FPL_DISPLAY_WITH_TAP_PAGE_BYTES) ||
#endif
        (pool & 3u) || pool_bytes < STOCK_POOL_BYTES + FPL_DISPLAY_SHARED_POOL_RESERVE ||
        pool_bytes > STOCK_POOL_BYTES + FPL_DISPLAY_SHARED_POOL_RESERVE + 4096u ||
        page > UINT32_MAX - page_bytes || pool > UINT32_MAX - pool_bytes ||
        !api->owned_range(api->context, page, page_bytes) ||
        !api->owned_range(api->context, pool, pool_bytes) ||
        (page < pool + pool_bytes && pool < page + page_bytes) ||
        !module_bytes || module_base > UINT32_MAX - module_bytes ||
        page < module_base || page + page_bytes > module_base + module_bytes ||
        pool < module_base || pool + pool_bytes > module_base + module_bytes)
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
    state->layout = state->reader = state->index = state->entry = 0;
    state->stock_offset = 0;
    state->stock_pool = state->stock_pool_bytes = 0;
    state->replacement_page = page;
    state->replacement_page_bytes = page_bytes;
    state->replacement_pool = pool;
    state->replacement_pool_bytes = pool_bytes;
    state->installed = false;
    state->fault = false;
    return discover(state) == 0;
}

int32_t fpl_display_menu_resources_preflight(struct fpl_display_menu_resources *state)
{
    if (!state || state->fault || state->installed ||
        !state->api.gui_owner(state->api.context) || discover(state))
        return -1;
    return safe_to_replace(state);
}

static void preserve_shared_strings(const struct fpl_display_menu_resources *state)
{
    const struct fpl_display_menu_resource_api *api = &state->api;
    /* Keep extension offsets unchanged for pages already registered by LUT. */
    for (uint32_t at = STOCK_POOL_BYTES; at < state->stock_pool_bytes; at += 4) {
        uint32_t value = 0;
        for (uint32_t byte = 0; byte < 4 && at + byte < state->stock_pool_bytes; ++byte)
            value |= (uint32_t)api->read8(api->context, state->stock_pool + at + byte) << (8 * byte);
        api->write32(api->context, state->replacement_pool + at, value);
    }
}

int32_t fpl_display_menu_resources_install(struct fpl_display_menu_resources *state)
{
    if (!state || state->fault || state->installed ||
        !state->api.gui_owner(state->api.context) || discover(state))
        return -1;
    int32_t ready = safe_to_replace(state);
    if (ready)
        return ready;
    if (evict(state)) {
        state->fault = true;
        return -1;
    }
    if (safe_to_replace(state))
        return 1;

    preserve_shared_strings(state);
    state->installed = true;
    state->api.write32(state->api.context, state->reader + 0x14u, state->replacement_pool);
    state->api.write32(state->api.context, state->reader + 0x10u, state->replacement_pool_bytes);
    state->api.publish(state->api.context);
    state->api.write32(state->api.context, state->entry + 8u,
                       state->replacement_page - NBU_BASE);
    state->api.publish(state->api.context);
    if (state->api.read32(state->api.context, state->reader + 0x14u) != state->replacement_pool ||
        state->api.read32(state->api.context, state->reader + 0x10u) != state->replacement_pool_bytes ||
        state->api.read32(state->api.context, state->entry + 8u) != state->replacement_page - NBU_BASE) {
        state->fault = true;
        return -1;
    }
    return 0;
}

int32_t fpl_display_menu_resources_restore_preflight(struct fpl_display_menu_resources *state)
{
    if (!state || !state->api.gui_owner(state->api.context) || discover(state))
        return -1;
    if (!state->installed)
        return 0;
    return safe_to_replace(state);
}

int32_t fpl_display_menu_resources_restore(struct fpl_display_menu_resources *state)
{
    if (!state || !state->api.gui_owner(state->api.context) || discover(state))
        return -1;
    if (!state->installed)
        return 0;
    const int32_t ready = fpl_display_menu_resources_restore_preflight(state);
    if (ready)
        return ready;
    if (evict(state))
        return -1;
    if (safe_to_replace(state))
        return 1;

    state->api.write32(state->api.context, state->entry + 8u, state->stock_offset);
    state->api.publish(state->api.context);
    state->api.write32(state->api.context, state->reader + 0x14u, state->stock_pool);
    state->api.write32(state->api.context, state->reader + 0x10u, state->stock_pool_bytes);
    state->api.publish(state->api.context);
    if (state->api.read32(state->api.context, state->reader + 0xacu) != state->index ||
        state->api.read32(state->api.context, state->reader + 0x14u) != state->stock_pool ||
        state->api.read32(state->api.context, state->reader + 0x10u) != state->stock_pool_bytes ||
        state->api.read32(state->api.context, state->entry + 8u) != state->stock_offset) {
        state->fault = true;
        return -1;
    }
    state->installed = false;
    return 0;
}
