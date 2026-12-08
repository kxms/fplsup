#include "menu_native.h"

#include "../hdr/capture_modes.h"
#include "../hdr/capture_menu_pages.h"

#include <stddef.h>

struct fpl_ui_descriptor {
    uint32_t type;
    const char *name;
    uint32_t value, index;
    void *list0, *list1, *subscription, *derived;
};

struct fpl_ui_definition { uint32_t type; const char *name; uint32_t value; };
struct fpl_ui_pair { int32_t (*callback)(struct fpl_ui_descriptor *, void *); void *context; };

enum { UI_LOOKUP = 0xc05d8c69u, UI_REGISTER = 0xc05d74e9u,
       UI_SUBSCRIBE = 0xc05d8cf9u, UI_UNSUBSCRIBE = 0xc05d8d11u };

/* fp L 3.02 app-variable methods also used by the earlier quality menu. */
enum { UI_PUBLISH = 0xc05d8959u, UI_DISPATCH = 0xc05d6171u, FACTORY_QUALITY_ROWS = 5u };
static const char factory_quality_name[] = "ST_ImageQuality";
static const char factory_quality_exclusion[] = "EXCL_ImageQuality";

extern int32_t fpl_display_menu_selected_veneer(struct fpl_ui_descriptor *, void *);

static uint32_t lookup(uint32_t app, const char *name, struct fpl_ui_descriptor **out)
{
    *out = 0;
    return ((uint32_t (*)(uint32_t, const char *, struct fpl_ui_descriptor **))
            (uintptr_t)UI_LOOKUP)(app, name, out);
}

static struct fpl_ui_descriptor *quality_variable(struct fpl_display_menu_native *state,
                                                   const char *name)
{
    struct fpl_ui_descriptor *descriptor = NULL;
    if (!state || !name || !state->app || !state->resource_api.gui_owner ||
        !state->resource_api.gui_owner(state->resource_api.context) ||
        lookup(state->app, name, &descriptor) || !descriptor || descriptor->type)
        return NULL;
    return descriptor;
}

static bool quality_editable(void *context)
{
    struct fpl_display_menu_native *state = context;
    if (!state || state->fault || state->stopping)
        return false;
    const struct fpl_ui_descriptor *exclusion =
        quality_variable(state, factory_quality_exclusion);
    return exclusion && exclusion->value == 0;
}

static int read_factory_quality(void *context, uint32_t *value)
{
    const struct fpl_ui_descriptor *descriptor = quality_variable(context, factory_quality_name);
    if (!value || !descriptor || descriptor->value >= FACTORY_QUALITY_ROWS)
        return -1;
    *value = descriptor->value;
    return 0;
}

static int publish_quality_variable(struct fpl_display_menu_native *state, const char *name,
                                     uint32_t value, struct fpl_ui_descriptor *descriptor)
{
    const struct fpl_ui_definition item = {0, name, value};
    void *const subscription = descriptor->subscription;
    const uint32_t status =
        ((uint32_t (*)(uint32_t, uint32_t, uint32_t, const struct fpl_ui_definition *))
         (uintptr_t)UI_PUBLISH)(state->app, 0, 1, &item);
    if (status || quality_variable(state, name) != descriptor ||
        descriptor->value != value || descriptor->subscription != subscription)
        return -1;
    return 0;
}

static int set_factory_quality(void *context, uint32_t value)
{
    struct fpl_display_menu_native *state = context;
    if (value >= FACTORY_QUALITY_ROWS || !quality_editable(state))
        return -1;
    struct fpl_ui_descriptor *descriptor = quality_variable(state, factory_quality_name);
    if (!descriptor || publish_quality_variable(state, factory_quality_name, value, descriptor))
        return -1;
    /* The original app dispatch also handles a setting with no local subscriber. */
    return ((uint32_t (*)(uint32_t, struct fpl_ui_descriptor *))
            (uintptr_t)UI_DISPATCH)(state->app, descriptor) ? -1 : 0;
}

static int publish_quality_row(void *context, uint32_t row)
{
    struct fpl_display_menu_native *state = context;
    if (!state || row >= FACTORY_QUALITY_ROWS + 2u)
        return -1;
    const char *name = state->api.stable_quality_name;
    struct fpl_ui_descriptor *descriptor = quality_variable(state, name);
    if (!descriptor ||
        (uintptr_t)descriptor != state->bindings[FPL_DISPLAY_MENU_QUALITY_SLOT].descriptor)
        return -1;
    /* Publish the canonical row without dispatching our own selection callback. */
    return publish_quality_variable(state, name, row, descriptor);
}

/* GUI-side settings access only. The exposure callback has its own source. */
static bool quality_ops(struct fpl_display_menu_native *state, struct fpl_hdr_quality_ops *ops)
{
    if (!state || !ops || !state->api.stable_quality_name || !state->resource_api.read32)
        return false;
    /* Match the fp L 3.02 menu methods before using the quality adapter. */
    void *const context = state->resource_api.context;
    uint32_t (*const read32)(void *, uint32_t) = state->resource_api.read32;
    if (read32(context, UI_LOOKUP & ~1u) != 0xb908b530u ||
        read32(context, (UI_LOOKUP & ~1u) + 4u) != 0xbd302006u ||
        read32(context, UI_PUBLISH & ~1u) != 0x0004b5f0u ||
        read32(context, (UI_PUBLISH & ~1u) + 4u) != 0xbf08b081u ||
        read32(context, UI_DISPATCH & ~1u) != 0x460db570u ||
        read32(context, (UI_DISPATCH & ~1u) + 4u) != 0x24006989u ||
        !quality_variable(state, factory_quality_name) ||
        !quality_variable(state, factory_quality_exclusion))
        return false;
    *ops = (struct fpl_hdr_quality_ops){
        state, quality_editable, read_factory_quality, set_factory_quality, publish_quality_row,
    };
    return true;
}

void fpl_display_menu_native_init(struct fpl_display_menu_native *state,
                                  const struct fpl_display_menu_native_api *api)
{
    if (!state || !api)
        return;
    uint8_t *bytes = (uint8_t *)state;
    for (size_t i = 0; i < sizeof *state; ++i)
        bytes[i] = 0;
    state->api.context = api->context;
    state->api.module_base = api->module_base;
    state->api.module_bytes = api->module_bytes;
    state->api.stable_desqueeze_name = api->stable_desqueeze_name;
    state->api.stable_flip_name = api->stable_flip_name;
    state->api.stable_tap_name = api->stable_tap_name;
    state->api.page = api->page;
    state->api.page_bytes = api->page_bytes;
    state->api.pool = api->pool;
    state->api.pool_bytes = api->pool_bytes;
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    state->api.color_page = api->color_page;
    state->api.set_color_files = api->set_color_files;
#endif
    state->api.select = api->select;
    state->api.quality_context = api->quality_context;
    state->api.quality_pages_start = api->quality_pages_start;
    state->api.quality_pages_stop = api->quality_pages_stop;
    state->api.stable_quality_name = api->stable_quality_name;
    state->api.quality_select = api->quality_select;
    state->api.quality_sync = api->quality_sync;
    state->resource_api.context = api->resource_api.context;
    state->resource_api.gui_owner = api->resource_api.gui_owner;
    state->resource_api.owned_range = api->resource_api.owned_range;
    state->resource_api.read32 = api->resource_api.read32;
    state->resource_api.read8 = api->resource_api.read8;
    state->resource_api.write32 = api->resource_api.write32;
    state->resource_api.publish = api->resource_api.publish;
    state->resource_api.unload_layout = api->resource_api.unload_layout;
    state->resource_api.release_cache = api->resource_api.release_cache;
}

/* Preserve the three Tools slots. Main and QS share the fourth binding. */
static const char *binding_name(const struct fpl_display_menu_native *state, unsigned slot)
{
    const char *names[] = {state->api.stable_desqueeze_name, state->api.stable_flip_name,
                           state->api.stable_tap_name, state->api.stable_quality_name};
    return names[slot];
}

static uint32_t binding_control(unsigned slot)
{
    static const uint32_t controls[] = {
        FPL_DISPLAY_MENU_DESQUEEZE, FPL_DISPLAY_MENU_FLIP, FPL_DISPLAY_MENU_TAP_ZOOM,
    };
    return controls[slot];
}

static int register_private(struct fpl_display_menu_native *state, unsigned slot)
{
    const char *name = binding_name(state, slot);
    const uint32_t bit = 1u << slot;
    const bool quality = slot == FPL_DISPLAY_MENU_QUALITY_SLOT;
    const uint32_t maximum = quality ? 6u :
                             (binding_control(slot) == FPL_DISPLAY_MENU_TAP_ZOOM ? 1u : 3u);
    struct fpl_ui_descriptor *descriptor = 0;
    uint32_t result = lookup(state->app, name, &descriptor);
    if (result) {
        state->registration_detail = 6u | ((result & 0xffffu) << 8);
        return -1;
    }
    /* The native lookup succeeds with a null descriptor for an absent name. */
    if (!descriptor) {
        const struct fpl_ui_definition definition = {0, name, 0};
        result = ((uint32_t (*)(uint32_t, uint32_t, const struct fpl_ui_definition *))
                  (uintptr_t)UI_REGISTER)(state->app, 1, &definition);
        if (result) {
            state->registration_detail = 1u | ((result & 0xffffu) << 8);
            return -1;
        }
        result = lookup(state->app, name, &descriptor);
        if (result) {
            state->registration_detail = 2u | ((result & 0xffffu) << 8);
            return -1;
        }
    }
    if (!descriptor || descriptor->type || descriptor->name != name ||
        descriptor->value > maximum || descriptor->subscription) {
        uint32_t fields = 0;
        if (descriptor) {
            fields = 1u | (descriptor->type ? 2u : 0u) |
                (descriptor->name != name ? 4u : 0u) |
                (descriptor->value > maximum ? 8u : 0u) |
                (descriptor->subscription ? 16u : 0u);
        }
        state->registration_detail = 3u | (fields << 8);
        return -1;
    }
    state->bindings[slot].descriptor = (uint32_t)(uintptr_t)descriptor;
    state->registered |= bit;
    struct fpl_ui_pair pair = {fpl_display_menu_selected_veneer, state};
    result = ((uint32_t (*)(uint32_t, const char *, const struct fpl_ui_pair *))
              (uintptr_t)UI_SUBSCRIBE)(state->app, name, &pair);
    struct fpl_ui_pair *installed_pair = descriptor->subscription;
    if (installed_pair && installed_pair->callback == fpl_display_menu_selected_veneer &&
        installed_pair->context == state) {
        state->bindings[slot].subscription = (uint32_t)(uintptr_t)installed_pair;
        state->subscribed |= bit;
    } else if (installed_pair) {
        state->foreign_subscriptions |= bit;
    }
    if (result || !(state->subscribed & bit)) {
        state->registration_detail = 4u | ((result & 0xffffu) << 8);
        return -1;
    }
    bool synced;
    if (quality) {
        struct fpl_hdr_quality_ops ops;
        synced = quality_ops(state, &ops) &&
                 state->api.quality_sync(state->api.quality_context, &ops) == 0;
        if (synced)
            state->quality_pages_started = true;
    } else {
        synced = state->api.select(state->api.context, binding_control(slot), descriptor->value) != 0;
    }
    if (!synced) {
        state->registration_detail = 5u;
        return -1;
    }
    return 0;
}

static int start_quality_pages(struct fpl_display_menu_native *state)
{
    if (!state->api.quality_pages_start || state->quality_pages_finished)
        return 0;
    /* The start step may have installed only some pages when the GUI defers. */
    state->quality_pages_started = true;
    const int result = state->api.quality_pages_start(state->api.quality_context, state->app,
                                                      state->api.pool(), state->api.pool_bytes());
    if (result == FPL_HDR_PAGES_CORE_READY) {
        state->quality_pages_installed = true;
        return 1;
    }
    if (result == 0 || result == FPL_HDR_PAGES_VIEW_UNAVAILABLE) {
        state->quality_pages_installed = true;
        state->quality_pages_finished = true;
        return 0;
    }
    if (result < 0)
        state->fault = 1;
    return result;
}

int fpl_display_menu_native_start_step(struct fpl_display_menu_native *state)
{
    if (!state || state->fault || state->stopping || !state->resource_api.gui_owner ||
        !state->resource_api.gui_owner(state->resource_api.context))
        return -1;
    const bool quality = state->api.quality_pages_start != 0;
    if (quality != (state->api.quality_pages_stop != 0) ||
        quality != (state->api.stable_quality_name != 0) ||
        quality != (state->api.quality_select != 0) ||
        quality != (state->api.quality_sync != 0))
        return -1;
    if (state->installed)
        return start_quality_pages(state);
    if (!state->prepared) {
        state->app = *(volatile const uint32_t *)(uintptr_t)0xc37b6b10u;
        if (!fpl_display_menu_resources_prepare(&state->resources, &state->resource_api,
                state->app, state->api.module_base, state->api.module_bytes,
                state->api.page(), state->api.page_bytes(),
                state->api.pool(), state->api.pool_bytes())) {
            state->fault = 1;
            return -1;
        }
        state->prepared = 1;
    }
    for (unsigned slot = 0; slot < FPL_DISPLAY_MENU_BINDINGS; ++slot) {
        if (binding_name(state, slot) && !(state->registered & (1u << slot)) &&
            register_private(state, slot)) {
            state->fault = 1;
            return -1;
        }
    }
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    if (!state->color_prepared) {
        const struct fpl_lut_color_resource_api color_api = {
            state->resource_api.context, state->resource_api.gui_owner,
            state->resource_api.owned_range, state->resource_api.read32,
            state->resource_api.read8, state->resource_api.write32,
            state->resource_api.publish, state->resource_api.unload_layout,
            state->resource_api.release_cache, NULL,
        };
        const uint32_t pool = state->api.pool();
        const uint32_t bytes = state->api.pool_bytes();
        const struct fpl_lut_shared_pool_profile profile = {bytes, true};
        const bool color_prepared = state->api.quality_pages_start ?
            fpl_lut_color_resources_prepare_shared_profile(&state->color_resources, &color_api,
                state->app, state->api.color_page, pool, &profile) :
            fpl_lut_color_resources_prepare_shared(&state->color_resources, &color_api,
                state->app, state->api.color_page, pool, bytes);
        if (!color_prepared) {
            state->registration_detail = 7u | (state->color_resources.fault << 8);
            state->fault = 1;
            return -1;
        }
        if (!state->api.set_color_files) {
            state->registration_detail = 8u;
            state->fault = 1;
            return -1;
        }
        state->color_prepared = 1;
    }
    int32_t result = fpl_lut_color_tools_install(&state->resources, &state->color_resources);
    if (!result) {
        if (state->api.set_color_files(state->api.context, 1))
            state->color_files_enabled = 1;
        else {
            state->registration_detail = 8u;
            result = -1;
        }
    }
#else
    const int32_t result = fpl_display_menu_resources_install(&state->resources);
#endif
    if (result < 0) {
        state->installed = state->resources.installed;
        state->fault = 1;
        return -1;
    }
    if (!result) {
        state->installed = 1;
        return start_quality_pages(state);
    }
    return result;
}

int32_t fpl_display_menu_selected_c(struct fpl_ui_descriptor *descriptor, void *context)
{
    struct fpl_display_menu_native *state = context;
    if (!state || !descriptor || state->stopping || state->fault ||
        !state->resource_api.gui_owner(state->resource_api.context))
        return -1;
    for (unsigned slot = 0; slot < FPL_DISPLAY_MENU_BINDINGS; ++slot) {
        if (!(state->subscribed & (1u << slot)) ||
            (uintptr_t)descriptor != state->bindings[slot].descriptor)
            continue;
        if (slot == FPL_DISPLAY_MENU_QUALITY_SLOT)
            return state->quality_pages_installed ?
                   state->api.quality_select(state->api.quality_context, descriptor->value) : -1;
        if (state->api.select(state->api.context, binding_control(slot), descriptor->value))
            return 0;
    }
    state->fault = 1;
    return -1;
}

int fpl_display_menu_native_stop_step(struct fpl_display_menu_native *state)
{
    if (!state)
        return -1;
    state->stopping = 1;
    if (!state->resource_api.gui_owner ||
        !state->resource_api.gui_owner(state->resource_api.context))
        return 1;
    if (state->foreign_subscriptions)
        return -1;
    if (state->quality_pages_started) {
        const int result = state->api.quality_pages_stop(state->api.quality_context);
        if (result)
            return result;
        state->quality_pages_started = false;
        state->quality_pages_installed = false;
        state->quality_pages_finished = false;
    }
    if (state->installed || state->resources.installed) {
#ifdef FPL_DISPLAY_COLOR_RESOURCES
        const int32_t result = state->color_prepared ?
            fpl_lut_color_tools_restore(&state->resources, &state->color_resources) :
            fpl_display_menu_resources_restore(&state->resources);
#else
        const int32_t result = fpl_display_menu_resources_restore(&state->resources);
#endif
        if (result)
            return result;
        state->installed = 0;
    }
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    if (state->color_files_enabled) {
        if (!state->api.set_color_files(state->api.context, 0))
            return -1;
        state->color_files_enabled = 0;
    }
#endif
    for (unsigned slot = 0; slot < FPL_DISPLAY_MENU_BINDINGS; ++slot) {
        const uint32_t bit = 1u << slot;
        if (!(state->subscribed & bit))
            continue;
        const char *name = binding_name(state, slot);
        struct fpl_ui_descriptor *descriptor =
            (struct fpl_ui_descriptor *)(uintptr_t)state->bindings[slot].descriptor;
        struct fpl_ui_pair *pair = descriptor ? descriptor->subscription : 0;
        if (!descriptor || descriptor->name != name ||
            descriptor->subscription != (void *)(uintptr_t)state->bindings[slot].subscription ||
            !pair || pair->callback != fpl_display_menu_selected_veneer ||
            pair->context != state ||
            ((uint32_t (*)(uint32_t, const char *))(uintptr_t)UI_UNSUBSCRIBE)(
                state->app, name) || descriptor->subscription)
            return -1;
        state->subscribed &= ~bit;
    }
    return 0;
}

int fpl_display_menu_native_quiesced(const struct fpl_display_menu_native *state)
{
#ifdef FPL_DISPLAY_COLOR_RESOURCES
    if (!state || state->color_resources.installed || state->color_files_enabled)
        return 0;
#endif
    return state && state->stopping && !state->installed && !state->resources.installed &&
           !state->quality_pages_started && !state->subscribed && !state->foreign_subscriptions;
}
