#include "upstream_colshare.h"
#include "color_menu_native.h"

extern int fpl_sigseq_known_references_clear(uint32_t, uint32_t, void *,
                                             int (*)(void *, uint32_t, uint32_t *));

static bool enter_idle(const struct fpl_isp_table_api *api)
{
    if (fpl_upstream_cols_busy() || !api->enter_idle(api->context))
        return false;
    if (!fpl_upstream_cols_busy())
        return true;
    api->leave_idle(api->context);
    return false;
}

static bool apply_color(void *context, bool enabled)
{
    struct fpl_upstream_lut *lut = context;
    if (enabled && (lut->stopping || (lut->set.knee && !lut->knee_owned)))
        return false;
    const struct fpl_isp_table_api *api = lut->services.api;
    if (!enter_idle(api))
        return false;
    const struct lvb_set *set = enabled ? &lut->set : 0;
    bool ok = (!lut->knee_owned || fpl_upstream_lvb_knee_matches(&lut->memory)) &&
              fpl_upstream_cols_switch_locked(&lut->columns, set ? &set->crec : 0);
    if (ok && lut->knee_owned) {
        ok = fpl_upstream_lvb_knee_step(&lut->memory, set, &lut->services) >= 0;
        if (!ok && enabled)
            fpl_upstream_cols_switch_locked(&lut->columns, 0);
    }
    api->leave_idle(api->context);
    return ok;
}

bool fpl_upstream_lut_attach(struct fpl_upstream_lut *lut, const struct fpl_isp_table_api *api,
                             const uint8_t *jft, uint32_t bytes, const struct lib_entry *entry)
{
    const uint32_t address = (uint32_t)(uintptr_t)lut;
    if (address < 0x40000000u || address > 0x80000000u - sizeof *lut ||
        (address & 63u) || lut->bound || lut->columns.svc || !api || !api->owns ||
        !api->owns(api->context, address, sizeof *lut) || fpl_upstream_cols_busy() ||
        !fpl_upstream_cols_init(&lut->columns, &lut->services, api))
        return false;
    bool built = false;
    if (enter_idle(api)) {
        built = fpl_upstream_lvb_build(&lut->memory, &lut->set, jft, bytes, entry) == 0;
        api->leave_idle(api->context);
    }
    if (!built || !fpl_lut_color_menu_bind(apply_color, lut)) {
        lut->columns.svc = 0;
        return false;
    }
    fpl_upstream_lvb_ygam_set(&lut->set);
    lut->stopping = false;
    lut->bound = true;
    return true;
}

bool fpl_upstream_lut_enable_knee(struct fpl_upstream_lut *lut,
                                   uint32_t journal_address, uint32_t journal_bytes)
{
    if (!lut || !lut->bound || lut->knee_owned || lut->stopping || lut->columns.shown_rec ||
        !fpl_lut_cknee_journal_matches(journal_address, journal_bytes))
        return false;
    const struct fpl_isp_table_api *api = lut->services.api;
    if (!enter_idle(api))
        return false;
    lut->knee_owned = fpl_upstream_lvb_knee_matches(&lut->memory);
    api->leave_idle(api->context);
    return lut->knee_owned;
}

bool fpl_upstream_lut_tick(struct fpl_upstream_lut *lut)
{
    if (!lut || !lut->bound)
        return false;
    if (!lut->memory.kn.pend)
        return true;
    const struct fpl_isp_table_api *api = lut->services.api;
    if (!enter_idle(api))
        return false;
    bool ok = fpl_upstream_lvb_knee_step(&lut->memory, 0, &lut->services) == 1;
    api->leave_idle(api->context);
    return ok;
}

static int read_curve_reference(void *context, uint32_t address, uint32_t *value)
{
    (void)context;
    *value = *(volatile const uint32_t *)(uintptr_t)address;
    return 1;
}

static bool curve_references_clear(const struct fpl_upstream_lut *lut)
{
    const struct fpl_isp_table_api *api = lut->services.api;
    if (!enter_idle(api))
        return false;
    const bool clear = fpl_sigseq_known_references_clear(
        (uint32_t)(uintptr_t)lut->set.tone, sizeof lut->set.tone, 0, read_curve_reference);
    api->leave_idle(api->context);
    return clear;
}

bool fpl_upstream_lut_detach(struct fpl_upstream_lut *lut)
{
    if (!lut)
        return false;
    if (!lut->bound)
        return true;
    lut->stopping = true;
    if (!apply_color(lut, false) || lut->memory.kn.pend || !curve_references_clear(lut) ||
        !fpl_lut_color_menu_unbind())
        return false;
    fpl_upstream_lvb_ygam_set(0);
    lut->bound = false;
    lut->knee_owned = false;
    lut->columns.svc = 0;
    return true;
}

bool fpl_upstream_lut_runtime_start(struct fpl_upstream_lut_runtime *runtime,
                                    const struct fpl_isp_table_api *api,
                                    const uint8_t *jft, uint32_t bytes,
                                    const struct lib_entry *entry,
                                    uint32_t journal_address, uint32_t journal_bytes)
{
    const uint32_t address = (uint32_t)(uintptr_t)runtime;
    if (address < 0x40000000u || address > 0x80000000u - sizeof *runtime ||
        (address & 63u) || runtime->api || !api || !api->owns ||
        !api->owns(api->context, address, sizeof *runtime) ||
        !fpl_upstream_lut_attach(&runtime->lut, api, jft, bytes, entry))
        return false;

    runtime->api = api;
    bool ready = !runtime->lut.set.knee ||
                 fpl_upstream_lut_enable_knee(&runtime->lut, journal_address, journal_bytes);
    if (ready && enter_idle(api)) {
        ready = fpl_lut_ygam_hook_install(&runtime->ygam, journal_address, journal_bytes,
                                          fpl_upstream_lvb_ygam_entry) &&
                fpl_lut_color_hooks_install(&runtime->color, journal_address, journal_bytes);
        api->leave_idle(api->context);
    } else {
        ready = false;
    }
    if (!ready)
        fpl_upstream_lut_runtime_stop(runtime);
    return ready;
}

bool fpl_upstream_lut_runtime_stop(struct fpl_upstream_lut_runtime *runtime)
{
    if (!runtime)
        return false;
    const struct fpl_isp_table_api *api = runtime->api;
    if (!api)
        return true;
    if (!fpl_upstream_lut_detach(&runtime->lut))
        return false;
    if (runtime->color.armed || runtime->ygam.armed) {
        if (!enter_idle(api))
            return false;
        const bool restored = fpl_lut_color_hooks_restore(&runtime->color) &&
                              fpl_lut_ygam_hook_restore(&runtime->ygam);
        api->leave_idle(api->context);
        if (!restored)
            return false;
    }
    runtime->api = 0;
    return true;
}
