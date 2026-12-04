#include "upstream_colshare.h"

#include "upstream_lvb_port.h"
#include "upstream_cols_port.h"

typedef uint32_t u32;
typedef uint8_t u8;

static u32 rd(u32 address) { return *(const volatile u32 *)(uintptr_t)address; }
static void wr(u32 address, u32 value) { *(volatile u32 *)(uintptr_t)address = value; }

#include "upstream_cols_functions.h"

bool fpl_upstream_cols_recording(void) { return recording(); }
bool fpl_upstream_cols_busy(void) { return library_busy(); }

static const struct {
    u32 offset, stock, count, stride;
} fields[] = {
    {0x10, LVB_T10, LVB_N10, 24}, {0x08, LVB_T08, LVB_N08, 24},
    {0x28, LVB_T28, LVB_N28, 20}, {0x50, LVB_T50, LVB_N50, 292},
    {0x70, LVB_T70, LVB_N70, 8}, {0x48, LVB_T48, LVB_N48, 4},
};
enum { TABLES = sizeof fields / sizeof fields[0] };

static void publish(const struct sl_svc *services)
{
    services->api->publish(services->api->context);
}

bool fpl_upstream_cols_init(struct cols *state, struct sl_svc *services,
                           const struct fpl_isp_table_api *api)
{
    if (!state || state->svc || !services || !api || !api->enter_idle || !api->leave_idle ||
        !api->owns || !api->publish || !api->enter_idle(api->context))
        return false;
    bool valid = true;
    for (unsigned i = 0; i < 36; ++i)
        state->root_stock[i] = rd(ROOT + i * 4);
    for (unsigned i = 0; i < TABLES; ++i) {
        const u32 field = fields[i].offset / 4;
        valid &= state->root_stock[field] == fields[i].stock &&
                 state->root_stock[field + 1] == fields[i].count;
    }
    if (valid) {
        services->publish = publish;
        services->api = api;
        state->svc = services;
    }
    api->leave_idle(api->context);
    return valid;
}

static bool valid_record(const struct cols *state, const struct cols_rec *record)
{
    if (record->n != TABLES + 1 || record->w[TABLES].off != 0x4c ||
        record->w[TABLES]._r || record->w[TABLES].val != LVB_N48 + 1)
        return false;
    const struct fpl_isp_table_api *api = state->svc->api;
    for (unsigned i = 0; i < TABLES; ++i) {
        const u32 address = record->w[i].val;
        const u32 bytes = (fields[i].count + (fields[i].offset == 0x48)) * fields[i].stride;
        if (record->w[i].off != fields[i].offset || record->w[i]._r ||
            (address & 3u) || address < 0x40000000u || address > 0x80000000u - bytes ||
            !api->owns(api->context, address, bytes))
            return false;
    }
    return true;
}

static bool stock_holds(const struct cols *state)
{
    for (unsigned i = 0; i < TABLES; ++i) {
        const u32 offset = fields[i].offset;
        if (rd(ROOT + offset) != state->root_stock[offset / 4] ||
            rd(ROOT + offset + 4) != state->root_stock[offset / 4 + 1])
            return false;
    }
    return true;
}

static bool owned_or_stock(const struct cols *state)
{
    for (unsigned i = 0; i < state->current.n; ++i) {
        const u32 offset = state->current.w[i].off;
        const u32 value = rd(ROOT + offset);
        if (value != state->current.w[i].val && value != state->root_stock[offset / 4])
            return false;
    }
    return true;
}

static bool keys_cleared(void)
{
    return rd(KEY_MODE) == UINT32_MAX && rd(KEY_CTX0) == UINT32_MAX &&
           rd(KEY_CTX1) == UINT32_MAX;
}

bool fpl_upstream_cols_switch_locked(struct cols *state, const struct cols_rec *record)
{
    if (!state || !state->svc || (record && state->shown_rec))
        return false;
    const struct fpl_isp_table_api *api = state->svc->api;
    bool ok = false;
    if (record && valid_record(state, record) && stock_holds(state)) {
        state->current.n = record->n;
        for (unsigned i = 0; i < record->n; ++i) {
            state->current.w[i].off = record->w[i].off;
            state->current.w[i]._r = 0;
            state->current.w[i].val = record->w[i].val;
        }
        root_write(state, &state->current, 1);
        api->publish(api->context);
        ok = rec_holds(&state->current) && keys_cleared();
    } else if (!record && state->shown_rec && owned_or_stock(state)) {
        root_write(state, 0, 0);
        api->publish(api->context);
        ok = stock_holds(state) && keys_cleared();
        if (!ok)
            state->shown_rec = (u32)(uintptr_t)&state->current;
    } else if (!record && !state->shown_rec) {
        ok = stock_holds(state);
    }
    return ok;
}
