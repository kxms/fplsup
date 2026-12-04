#include "fpsup_isp_tables.h"

#define FPL_ISP_ROOT 0xc2f28eccu
#define FPL_CURVE_DIRECTORY 0xc09a6d44u
enum { CURVE_SLOTS = 33, CURVE_BYTES = 4096, OFF_KEY = 36 };

static const struct {
    uint32_t root_offset, stock_pointer, count, stride;
} tables[FPL_ISP_TABLE_COUNT] = {
    [FPL_ISP_MATRIX_2] = {0x08, 0xc0b6f990u, 35, 24},
    [FPL_ISP_MATRIX_1] = {0x10, 0xc0b6fcd8u, 34, 24},
    [FPL_ISP_YCMAT] = {0x28, 0xc2f29950u, 35, 20},
    [FPL_ISP_MULTIPLIER] = {0x48, 0xc0b707b4u, 12, 4},
    [FPL_ISP_CEQ] = {0x50, 0xc0b707e4u, 36, 292},
    [FPL_ISP_CURVE_MODE] = {0x70, 0xc0b73338u, 36, 8},
};

static uint32_t alternate_count(unsigned slot)
{
    return tables[slot].count + (slot == FPL_ISP_MULTIPLIER);
}

bool fpl_isp_tables_prepare(struct fpl_isp_tables *state, const struct fpl_isp_table_api *api,
                            const uint32_t replacement[FPL_ISP_TABLE_COUNT])
{
    if (!state || state->active || !api || !replacement || !api->enter_idle || !api->leave_idle ||
        !api->owns || !api->read32 || !api->write32 || !api->publish)
        return false;
    for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i) {
        const uint32_t address = replacement[i];
        const uint32_t size = alternate_count(i) * tables[i].stride;
        if ((address & 3) || address < 0xc4000000u || address > 0xe0000000u - size ||
            !api->owns(api->context, address, size))
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (address < replacement[j] + alternate_count(j) * tables[j].stride &&
                replacement[j] < address + size)
                return false;
    }
    state->api = *api;
    for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i)
        state->replacement[i] = replacement[i];
    state->curve_slots = state->rgb_curves = 0;
    state->prepared = true;
    return true;
}

static bool valid_words(const struct fpl_isp_tables *state, bool enable)
{
    const struct fpl_isp_table_api *api = &state->api;
    for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i) {
        const uint32_t target = FPL_ISP_ROOT + tables[i].root_offset;
        const uint32_t pointer = api->read32(api->context, target);
        const uint32_t count = api->read32(api->context, target + 4);
        if ((pointer != tables[i].stock_pointer && (enable || pointer != state->replacement[i])) ||
            (count != tables[i].count && (enable || count != alternate_count(i))))
            return false;
    }
    return true;
}

static bool overlaps(uint32_t a, uint32_t a_size, uint32_t b, uint32_t b_size)
{
    return a < b + b_size && b < a + a_size;
}

bool fpl_isp_tables_finalize(struct fpl_isp_tables *state, const struct fpl_isp_table_api *api,
                             const uint32_t replacement[FPL_ISP_TABLE_COUNT],
                             uint32_t curve_slots, uint32_t rgb_curves)
{
    if (!fpl_isp_tables_prepare(state, api, replacement))
        return false;
    state->prepared = false;
    const uint32_t slots_size = CURVE_SLOTS * 8, rgb_size = CURVE_BYTES * 3;
    void *context = api->context;
    if (((curve_slots - FPL_CURVE_DIRECTORY) & 7u) || (rgb_curves & 63u) ||
        curve_slots < 0xc4000000u || curve_slots > 0xe0000000u - slots_size ||
        rgb_curves < 0xc4000000u || rgb_curves > 0xe0000000u - rgb_size ||
        !api->owns(context, curve_slots, slots_size) || !api->owns(context, rgb_curves, rgb_size) ||
        overlaps(curve_slots, slots_size, rgb_curves, rgb_size))
        return false;
    for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i) {
        const uint32_t size = alternate_count(i) * tables[i].stride;
        if (overlaps(replacement[i], size, curve_slots, slots_size) ||
            overlaps(replacement[i], size, rgb_curves, rgb_size))
            return false;
    }
    if (!api->enter_idle(context))
        return false;
    const uint32_t ycmat = replacement[FPL_ISP_YCMAT];
    const uint32_t stock_ycmat = tables[FPL_ISP_YCMAT].stock_pointer;
    const uint32_t off_row = (tables[FPL_ISP_YCMAT].count - 1) * tables[FPL_ISP_YCMAT].stride;
    const uint32_t mode = replacement[FPL_ISP_CURVE_MODE] +
                          (tables[FPL_ISP_CURVE_MODE].count - 1) * tables[FPL_ISP_CURVE_MODE].stride;
    bool valid = valid_words(state, true) &&
                 api->read32(context, ycmat + off_row) == OFF_KEY &&
                 api->read32(context, stock_ycmat + off_row) == OFF_KEY &&
                 api->read32(context, mode) == OFF_KEY;
    if (valid) {
        for (uint32_t at = 0; at < off_row + 20; at += 4) {
            /* Seven fitted halfwords follow the key. Retain the final
             * halfword from the live record as well as the other rows. */
            if (at > off_row && at < off_row + 16)
                continue;
            uint32_t value = api->read32(context, stock_ycmat + at);
            if (at == off_row + 16)
                value = (value & 0xffff0000u) | (api->read32(context, ycmat + at) & 0xffffu);
            api->write32(context, ycmat + at, value);
            valid &= api->read32(context, ycmat + at) == value;
        }
        const uint32_t base = ((curve_slots - FPL_CURVE_DIRECTORY) >> 3) + 15;
        api->write32(context, mode + 4, base);
        valid &= api->read32(context, mode + 4) == base;
        for (unsigned i = 0; i < CURVE_SLOTS; ++i) {
            const uint32_t at = curve_slots + i * 8;
            const uint32_t rgb = rgb_curves + (i % 3) * CURVE_BYTES;
            api->write32(context, at, 0);
            api->write32(context, at + 4, rgb);
            valid &= api->read32(context, at) == 0 && api->read32(context, at + 4) == rgb;
        }
        api->publish(context);
    }
    api->leave_idle(context);
    if (valid) {
        state->curve_slots = curve_slots;
        state->rgb_curves = rgb_curves;
    }
    state->prepared = valid;
    return valid;
}

bool fpl_isp_tables_make_catalogue(const struct fpl_isp_tables *state, uint32_t destination)
{
    if (!state || !state->prepared || state->active || !state->curve_slots ||
        !state->rgb_curves || (destination & 3u) || destination < 0xc4000000u ||
        destination > 0xe0000000u - FPL_ISP_CATALOGUE_BYTES)
        return false;
    const struct fpl_isp_table_api *api = &state->api;
    void *context = api->context;
    if (!api->owns(context, destination, FPL_ISP_CATALOGUE_BYTES) ||
        overlaps(destination, FPL_ISP_CATALOGUE_BYTES, state->curve_slots, CURVE_SLOTS * 8) ||
        overlaps(destination, FPL_ISP_CATALOGUE_BYTES, state->rgb_curves, 3 * CURVE_BYTES))
        return false;
    for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i)
        if (overlaps(destination, FPL_ISP_CATALOGUE_BYTES, state->replacement[i],
                     alternate_count(i) * tables[i].stride))
            return false;
    if (!api->enter_idle(context))
        return false;
    bool valid = valid_words(state, true);
    if (valid) {
        uint32_t snapshot[FPL_ISP_CATALOGUE_BYTES / 4];
        for (unsigned i = 0; i < sizeof snapshot / sizeof snapshot[0]; ++i)
            snapshot[i] = api->read32(context, FPL_ISP_ROOT + i * 4);
        for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i) {
            const unsigned field = tables[i].root_offset / 4;
            snapshot[field] = state->replacement[i];
            snapshot[field + 1] = alternate_count(i);
        }
        for (unsigned i = 0; i < sizeof snapshot / sizeof snapshot[0]; ++i)
            api->write32(context, destination + i * 4, snapshot[i]);
        api->publish(context);
        for (unsigned i = 0; i < sizeof snapshot / sizeof snapshot[0]; ++i)
            valid &= api->read32(context, destination + i * 4) == snapshot[i];
    }
    api->leave_idle(context);
    return valid;
}

static bool write_tables(const struct fpl_isp_tables *state, bool enable)
{
    const struct fpl_isp_table_api *api = &state->api;
    api->publish(api->context);
    for (unsigned n = 0; n < FPL_ISP_TABLE_COUNT; ++n) {
        const unsigned i = enable ? n : FPL_ISP_TABLE_COUNT - 1 - n;
        const uint32_t target = FPL_ISP_ROOT + tables[i].root_offset;
        if (!enable && i == FPL_ISP_MULTIPLIER) {
            api->write32(api->context, target + 4, tables[i].count);
            if (api->read32(api->context, target + 4) != tables[i].count)
                continue;
        }
        api->write32(api->context, target,
                     enable ? state->replacement[i] : tables[i].stock_pointer);
        if (enable && i == FPL_ISP_MULTIPLIER &&
            api->read32(api->context, target) == state->replacement[i])
            api->write32(api->context, target + 4, alternate_count(i));
    }
    static const uint32_t keys[] = {0xc3415c34u, 0xc2f28bacu, 0xc2f28bb0u};
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; ++i)
        api->write32(api->context, keys[i], UINT32_MAX);
    api->publish(api->context);
    bool verified = true;
    for (unsigned i = 0; i < FPL_ISP_TABLE_COUNT; ++i) {
        const uint32_t target = FPL_ISP_ROOT + tables[i].root_offset;
        verified &= api->read32(api->context, target) ==
                    (enable ? state->replacement[i] : tables[i].stock_pointer);
        verified &= api->read32(api->context, target + 4) ==
                    (enable ? alternate_count(i) : tables[i].count);
    }
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; ++i)
        verified &= api->read32(api->context, keys[i]) == UINT32_MAX;
    return verified;
}

bool fpl_isp_tables_switch(struct fpl_isp_tables *state, bool enable)
{
    if (!state || !state->prepared)
        return false;
    if (!enable && !state->active)
        return true;
    const struct fpl_isp_table_api *api = &state->api;
    if (!api->enter_idle(api->context))
        return false;
    bool verified = false;
    if (!(enable && state->active) && valid_words(state, enable)) {
        state->active = true;
        verified = write_tables(state, enable);
        if (verified)
            state->active = enable;
        else if (enable && valid_words(state, false) && write_tables(state, false))
            state->active = false;
    }
    api->leave_idle(api->context);
    return verified;
}
