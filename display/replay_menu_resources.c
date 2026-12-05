#include "menu_resources.h"
#include "../usb/resident/fpl-usb-debug/gui_snapshot.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum {
    APP = 0xc4000000u,
    ARENA_BYTES = 0x10000u,
    SCREENS = APP + 0x1000u,
    LAYOUTS = APP + 0x2000u,
    READER = APP + 0x6000u,
    INDEX = APP + 0x7000u,
    STOCK_POOL = 0xc18d01b4u,
    STOCK_POOL_BYTES = 176152u,
    NBU = 0xc18d01a0u,
    STOCK_PAGE = 0xc2b4b7e9u,
    STOCK_PAGE_BYTES = 195081u,
    RELOCATED_PAGE = 0xc6100000u,
    PAGE = 0xc5000000u,
    POOL = 0xc5040000u,
    MODULE_BYTES = 0x80000u,
    UI_CACHE = 0xc37b6d1cu,
    APP_GLOBAL = 0xc37b6b10u,
    SHARED_POOL = 0xc6000000u,
    SHARED_RESERVE = 4096u,
    CANDIDATE_POOL_BYTES = STOCK_POOL_BYTES + SHARED_RESERVE + 100u,
};

static uint8_t arena[ARENA_BYTES];
static uint8_t pool[STOCK_POOL_BYTES];
static uint8_t shared_pool[STOCK_POOL_BYTES + SHARED_RESERVE];
static uint8_t candidate_pool[CANDIDATE_POOL_BYTES];
static uint8_t stock_page[STOCK_PAGE_BYTES];
static uint8_t relocated_page[STOCK_PAGE_BYTES];
static uint8_t cache[0x100];
static uint32_t target_entry;
static int drop_page_write;
static int unloads, cache_releases;

static void *mapped(uint32_t address, uint32_t bytes)
{
    if (address >= APP && bytes <= ARENA_BYTES && address - APP <= ARENA_BYTES - bytes)
        return arena + (address - APP);
    if (address >= STOCK_POOL && bytes <= STOCK_POOL_BYTES &&
        address - STOCK_POOL <= STOCK_POOL_BYTES - bytes)
        return pool + (address - STOCK_POOL);
    if (address >= SHARED_POOL && bytes <= sizeof shared_pool &&
        address - SHARED_POOL <= sizeof shared_pool - bytes)
        return shared_pool + (address - SHARED_POOL);
    if (address >= POOL && bytes <= sizeof candidate_pool &&
        address - POOL <= sizeof candidate_pool - bytes)
        return candidate_pool + (address - POOL);
    if (address >= STOCK_PAGE && bytes <= sizeof stock_page &&
        address - STOCK_PAGE <= sizeof stock_page - bytes)
        return stock_page + (address - STOCK_PAGE);
    if (address >= RELOCATED_PAGE && bytes <= sizeof relocated_page &&
        address - RELOCATED_PAGE <= sizeof relocated_page - bytes)
        return relocated_page + (address - RELOCATED_PAGE);
    if (address >= UI_CACHE && bytes <= sizeof cache && address - UI_CACHE <= sizeof cache - bytes)
        return cache + (address - UI_CACHE);
    return 0;
}

static uint32_t read32(void *context, uint32_t address)
{
    (void)context;
    if (address == APP_GLOBAL)
        return APP;
    uint32_t value = 0;
    void *source = mapped(address, sizeof value);
    if (source)
        memcpy(&value, source, sizeof value);
    return value;
}

static uint8_t read8(void *context, uint32_t address)
{
    (void)context;
    uint8_t *source = mapped(address, 1);
    return source ? *source : 0;
}

static void write32(void *context, uint32_t address, uint32_t value)
{
    (void)context;
    if (drop_page_write && address == target_entry + 8u) {
        drop_page_write = 0;
        return;
    }
    void *target = mapped(address, sizeof value);
    assert(target);
    memcpy(target, &value, sizeof value);
}

static bool gui_owner(void *context) { (void)context; return true; }
static bool owned_range(void *context, uint32_t address, uint32_t bytes)
{
    (void)context;
    return bytes && address >= PAGE && address - PAGE <= MODULE_BYTES &&
           bytes <= MODULE_BYTES - (address - PAGE);
}
static void publish(void *context) { (void)context; }
static int32_t unload(void *context, uint32_t layout)
{ (void)context; (void)layout; ++unloads; return 0; }
static int32_t release_cache(void *context)
{ (void)context; ++cache_releases; memset(cache, 0, sizeof cache); return 0; }

static void put32(uint32_t address, uint32_t value)
{ memcpy(mapped(address, sizeof value), &value, sizeof value); }

static void initialize_fixture(void)
{
    memset(arena, 0, sizeof arena);
    memset(pool, 0, sizeof pool);
    memset(candidate_pool, 0, sizeof candidate_pool);
    memset(cache, 0, sizeof cache);
    memcpy(pool, "Y2_5_1", sizeof "Y2_5_1");
    memcpy(pool + 16, "OtherPage", sizeof "OtherPage");
    put32(APP + 0x80u, 221u);
    put32(APP + 0x84u, 256u);
    put32(APP + 0x8cu, SCREENS);
    put32(APP + 0x84cu, 0u);
    put32(APP + 0x848u, 0u);
    for (uint32_t i = 0; i < 221u; ++i) {
        const uint32_t layout = LAYOUTS + i * 0x40u;
        put32(SCREENS + i * 4u, layout);
        put32(layout + 4u, APP);
        put32(layout + 8u, STOCK_POOL + (i == 5 ? 0u : 16u));
        if (i == 5)
            put32(layout + 0x24u, READER);
    }
    put32(READER + 0x24u, NBU);
    put32(READER + 8u, APP);
    put32(READER + 0xa8u, 221u);
    put32(READER + 0xacu, INDEX);
    put32(READER + 0x14u, STOCK_POOL);
    put32(READER + 0x10u, STOCK_POOL_BYTES);
    for (uint32_t i = 0; i < 221u; ++i) {
        const uint32_t entry = INDEX + i * 44u;
        put32(entry + 4u, STOCK_POOL + (i == 5 ? 0u : 16u));
        put32(entry + 8u, 0u);
    }
    target_entry = INDEX + 5u * 44u;
    put32(target_entry + 8u, STOCK_PAGE - NBU);
}

int main(void)
{
    initialize_fixture();
    struct fpl_display_menu_resource_api api = {
        0, gui_owner, owned_range, read32, read8, write32, publish, unload, release_cache,
    };
    struct fpl_display_menu_resources state;
    assert(fpl_display_menu_resources_prepare(&state, &api, APP, PAGE, MODULE_BYTES,
                                              PAGE, FPL_DESQUEEZE_PAGE_BYTES, POOL, CANDIDATE_POOL_BYTES));
    assert(fpl_display_menu_resources_preflight(&state) == 0);

    put32(APP + 0x84cu, LAYOUTS + 5u * 0x40u);
    assert(fpl_display_menu_resources_install(&state) == 1);
    put32(APP + 0x84cu, 0u);
    cache[0x28] = 1;
    assert(fpl_display_menu_resources_install(&state) == 1);
    cache[0x28] = 0;
    put32(UI_CACHE + 4u, LAYOUTS + 5u * 0x40u);
    assert(fpl_display_menu_resources_install(&state) == 0);
    assert(read32(0, READER + 0x14u) == POOL);
    assert(read32(0, READER + 0x10u) == CANDIDATE_POOL_BYTES);
    assert(read32(0, target_entry + 8u) == PAGE - NBU);
    assert(cache_releases == 1 && unloads == 0);

    put32(APP + 0x848u, LAYOUTS + 5u * 0x40u);
    const int32_t deferred_restore = fpl_display_menu_resources_restore(&state);
    if (deferred_restore != 1)
        fprintf(stderr, "expected held-page defer; got %ld, index=%08x reader-index=%08x entry=%08x pool=%08x bytes=%u\n",
                (long)deferred_restore, state.index, read32(0, READER + 0xacu),
                read32(0, target_entry + 8u), read32(0, READER + 0x14u),
                read32(0, READER + 0x10u));
    assert(deferred_restore == 1);
    put32(APP + 0x848u, 0u);
    assert(fpl_display_menu_resources_restore(&state) == 0);
    assert(read32(0, READER + 0x14u) == STOCK_POOL);
    assert(read32(0, READER + 0x10u) == STOCK_POOL_BYTES);
    assert(read32(0, target_entry + 8u) == STOCK_PAGE - NBU);
    assert(!state.installed);

    initialize_fixture();
    assert(fpl_display_menu_resources_prepare(&state, &api, APP, PAGE, MODULE_BYTES,
                                              PAGE, FPL_DESQUEEZE_PAGE_BYTES, POOL, CANDIDATE_POOL_BYTES));
    target_entry = INDEX + 5u * 44u;
    drop_page_write = 1;
    assert(fpl_display_menu_resources_install(&state) == -1);
    assert(state.fault && state.installed);
    assert(fpl_display_menu_resources_restore(&state) == 0);
    assert(read32(0, READER + 0x14u) == STOCK_POOL);
    assert(read32(0, READER + 0x10u) == STOCK_POOL_BYTES);
    assert(read32(0, target_entry + 8u) == STOCK_PAGE - NBU);
    initialize_fixture();
    const uint32_t tools_layout = LAYOUTS + 5u * 0x40u;
    uint32_t report[FPL_GUI_PAGE_REPORT_WORDS];
    put32(APP + 0x84cu, tools_layout);
    fpl_gui_page_report(read32, read8, 0, report);
    assert(report[2] == 0 && report[7] == 221 && report[32] == 1);

    /* LUT adds screens independently of the native reader's own index. */
    put32(APP + 0x80u, 224u);
    put32(SCREENS + 221u * 4u, LAYOUTS + 221u * 0x40u);
    put32(LAYOUTS + 221u * 0x40u + 4u, APP);
    put32(LAYOUTS + 221u * 0x40u + 8u, SHARED_POOL + STOCK_POOL_BYTES);
    memcpy(shared_pool, pool, STOCK_POOL_BYTES);
    static const char suffix[] = "FT_LUTMGR\0LUT";
    memcpy(shared_pool + STOCK_POOL_BYTES, suffix, sizeof suffix);
    put32(tools_layout + 8u, SHARED_POOL);
    put32(READER + 0x14u, SHARED_POOL);
    put32(READER + 0x10u, STOCK_POOL_BYTES + sizeof suffix);
    fpl_gui_page_report(read32, read8, 0, report);
    assert(report[2] == 0 && report[7] == 224 && report[16] == 221 && report[32] == 1);

    put32(APP + 0x84cu, 0);
    stock_page[STOCK_PAGE_BYTES - 1] = 0x88;
    memcpy(relocated_page, stock_page, sizeof relocated_page);
    put32(target_entry + 8u, RELOCATED_PAGE - NBU);
    relocated_page[STOCK_PAGE_BYTES - 1] ^= 1u;
    assert(!fpl_display_menu_resources_prepare(&state, &api, APP, PAGE, MODULE_BYTES,
                                               PAGE, FPL_DESQUEEZE_PAGE_BYTES, POOL, CANDIDATE_POOL_BYTES));
    relocated_page[STOCK_PAGE_BYTES - 1] ^= 1u;
    memcpy(candidate_pool, pool, STOCK_POOL_BYTES);
    candidate_pool[STOCK_POOL_BYTES + SHARED_RESERVE] = 0x90;
    assert(fpl_display_menu_resources_prepare(&state, &api, APP, PAGE, MODULE_BYTES,
                                              PAGE, FPL_DESQUEEZE_PAGE_BYTES, POOL, CANDIDATE_POOL_BYTES));
    assert(fpl_display_menu_resources_install(&state) == 0);
    assert(memcmp(candidate_pool + STOCK_POOL_BYTES, suffix, sizeof suffix) == 0);
    assert(candidate_pool[STOCK_POOL_BYTES + SHARED_RESERVE] == 0x90);
    assert(fpl_display_menu_resources_restore(&state) == 0);
    assert(read32(0, READER + 0x14u) == SHARED_POOL);
    assert(read32(0, READER + 0x10u) == STOCK_POOL_BYTES + sizeof suffix);
    assert(read32(0, target_entry + 8u) == RELOCATED_PAGE - NBU);

    shared_pool[31] ^= 1u;
    assert(fpl_display_menu_resources_preflight(&state) == -1);
    shared_pool[31] ^= 1u;
    put32(target_entry + 8u, 0);
    assert(fpl_display_menu_resources_preflight(&state) == -1);
    put32(target_entry + 8u, STOCK_PAGE - NBU);
    put32(APP + 0x84u, 221u);
    fpl_gui_snapshot(read32, read8, 0, report);
    assert(report[2] == 2);
    assert(fpl_display_menu_resources_preflight(&state) == -1);
    puts("Stock and LUT GUI discovery, shared strings, menu rollback, and invalid resource rejection passed.");
    return 0;
}
