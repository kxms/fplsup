#include "color_menu_hooks.h"

extern void fpl_lut_color_from_gui_entry(void), fpl_lut_color_to_gui_entry(void);
extern void fpl_lut_color_preview_entry(void);
extern void fpl_lut_color_commit_entry(void), fpl_lut_color_to_gui_adjustment_entry(void);

static const struct {
    uint32_t address, size, stock[2];
    void (*entry)(void);
} sites[] = {
    {0xc06be268u, 8, {0xe92d4070u, 0xe24dd004u}, fpl_lut_color_from_gui_entry},
    {0xc06be2b8u, 8, {0xe92d4070u, 0xe24dd004u}, fpl_lut_color_to_gui_entry},
    {0xc06be388u, 8, {0xe92d4070u, 0xe24dd004u}, fpl_lut_color_to_gui_adjustment_entry},
    {0xc06be338u, 8, {0xe92d4070u, 0xe24dd004u}, fpl_lut_color_preview_entry},
    {0xc007332cu, 8, {0xe15a0006u, 0x0a00000cu}, fpl_lut_color_commit_entry},
    {0xc0106a00u, 8, {0x4604b4f0u, 0xf641460du}, 0},
    {0xc0b6f7ccu, 4, {0}, 0},
    {0xc0b74f18u, 4, {0}, 0},
    {0xc0b757acu, 4, {0}, 0},
    {0xc0b6e790u, 8, {0xc0b6ec94u, 1}, 0},
    {0xc0b748a4u, 8, {0xc3425d78u, 1}, 0},
    {0xc0b7514cu, 8, {0xc3426120u, 1}, 0},
};
enum { YGAM_SITE = 5, COLOR_SITE_COUNT = YGAM_SITE, CKNEE_SITE = YGAM_SITE + 1,
       CKNEE_SITE_COUNT = 6, JUMP = 0xe51ff004u,
       THUMB_JUMP = 0xf000f8dfu };

static bool journal_matches(uint32_t address, uint32_t bytes, unsigned first, unsigned count)
{
    if ((address & 3u) || address < 0x40000000u || bytes < 4 || bytes > 8192 ||
        (bytes & 3u) || address > 0x80000000u - bytes)
        return false;
    const uint32_t *journal = (const uint32_t *)(uintptr_t)address;
    unsigned found = 0;
    for (uint32_t at = 0; at < bytes / 4;) {
        const uint32_t dest = journal[at++];
        if (!dest)
            return found == ((1u << count) - 1) << first;
        if (at == bytes / 4)
            return false;
        const uint32_t length = journal[at++];
        if (!length || (length & 3u) || length / 4 > bytes / 4 - at ||
            dest > UINT32_MAX - length)
            return false;
        for (unsigned i = first; i < first + count; ++i) {
            if (dest + length <= sites[i].address || dest >= sites[i].address + sites[i].size)
                continue;
            if (found != (1u << i) - (1u << first) || dest != sites[i].address ||
                length != sites[i].size || journal[at] != sites[i].stock[0] ||
                (length == 8 && journal[at + 1] != sites[i].stock[1]))
                return false;
            found |= 1u << i;
        }
        at += length / 4;
    }
    return false;
}

static volatile uint32_t *words(unsigned i)
{
    return (volatile uint32_t *)(uintptr_t)sites[i].address;
}

static bool publish_hooks(struct fpl_lut_color_hooks *state, bool install)
{
    const uint32_t mask = ((uint32_t (*)(void))(uintptr_t)0xc000ec14u)();
    bool ok = true;
    for (unsigned i = 0; i < COLOR_SITE_COUNT; ++i) {
        volatile const uint32_t *site = words(i);
        const uint32_t target = (uint32_t)(uintptr_t)sites[i].entry;
        if ((site[0] != sites[i].stock[0] && (install || site[0] != JUMP)) ||
            (site[1] != sites[i].stock[1] && (install || site[1] != target))) {
            ok = false;
            break;
        }
    }
    if (ok) {
        state->armed = true;
        for (unsigned i = 0; i < COLOR_SITE_COUNT; ++i) {
            volatile uint32_t *site = words(i);
            site[1] = install ? (uint32_t)(uintptr_t)sites[i].entry : sites[i].stock[1];
            site[0] = install ? JUMP : sites[i].stock[0];
        }
        ((void (*)(void))(uintptr_t)0xc000e91cu)();
        ((void (*)(void))(uintptr_t)0xc000eabcu)();
        for (unsigned i = 0; i < COLOR_SITE_COUNT; ++i) {
            volatile const uint32_t *site = words(i);
            ok &= site[0] == (install ? JUMP : sites[i].stock[0]) &&
                  site[1] == (install ? (uint32_t)(uintptr_t)sites[i].entry : sites[i].stock[1]);
        }
        if (ok)
            state->armed = install;
    }
    ((void (*)(uint32_t))(uintptr_t)0xc000ec24u)(mask);
    return ok;
}

bool fpl_lut_color_hooks_install(struct fpl_lut_color_hooks *state,
                                uint32_t journal_address, uint32_t journal_bytes)
{
    return state && !state->armed && journal_matches(journal_address, journal_bytes, 0, COLOR_SITE_COUNT) &&
           publish_hooks(state, true);
}

bool fpl_lut_color_hooks_restore(struct fpl_lut_color_hooks *state)
{
    return state && (!state->armed || publish_hooks(state, false));
}

bool fpl_lut_cknee_journal_matches(uint32_t journal_address, uint32_t journal_bytes)
{
    return journal_matches(journal_address, journal_bytes, CKNEE_SITE, CKNEE_SITE_COUNT);
}

static bool ygam_publish(struct fpl_lut_ygam_hook *state, bool install)
{
    const uint32_t mask = ((uint32_t (*)(void))(uintptr_t)0xc000ec14u)();
    volatile uint32_t *site = words(YGAM_SITE);
    const uint32_t *stock = sites[YGAM_SITE].stock;
    bool ok = (site[0] == stock[0] || (!install && site[0] == THUMB_JUMP)) &&
              (site[1] == stock[1] || (!install && site[1] == state->target));
    if (ok) {
        state->armed = true;
        site[1] = install ? state->target : stock[1];
        site[0] = install ? THUMB_JUMP : stock[0];
        ((void (*)(void))(uintptr_t)0xc000e91cu)();
        ((void (*)(void))(uintptr_t)0xc000eabcu)();
        ok = site[0] == (install ? THUMB_JUMP : stock[0]) &&
             site[1] == (install ? state->target : stock[1]);
        if (ok)
            state->armed = install;
    }
    ((void (*)(uint32_t))(uintptr_t)0xc000ec24u)(mask);
    return ok;
}

bool fpl_lut_ygam_hook_install(struct fpl_lut_ygam_hook *state,
                               uint32_t journal_address, uint32_t journal_bytes,
                               uintptr_t (*prepare)(uintptr_t))
{
    if (!state || !prepare || state->armed ||
        !journal_matches(journal_address, journal_bytes, YGAM_SITE, 1))
        return false;
    volatile const uint32_t *site = words(YGAM_SITE);
    const uint32_t *stock = sites[YGAM_SITE].stock;
    if (site[0] != stock[0] || site[1] != stock[1] || (site[2] & 0xffffu) != 0x2ca4u)
        return false;
    /* Eight bytes of entry patch span a Thumb MOVW. Replay it in full,
     * then pad to align the literal jump and resume at the following opcode. */
    state->trampoline[0] = stock[0];
    state->trampoline[1] = stock[1];
    state->trampoline[2] = 0xbf002ca4u;
    state->trampoline[3] = THUMB_JUMP;
    state->trampoline[4] = (sites[YGAM_SITE].address + 10u) | 1u;
    state->target = prepare((uintptr_t)state->trampoline | 1u);
    return (state->target & 1u) && ygam_publish(state, true);
}

bool fpl_lut_ygam_hook_restore(struct fpl_lut_ygam_hook *state)
{
    return state && (!state->armed || ygam_publish(state, false));
}
