#ifndef FPL_COLOR_MENU_HOOKS_H
#define FPL_COLOR_MENU_HOOKS_H

#include <stdbool.h>
#include <stdint.h>

struct fpl_lut_color_hooks { bool armed; };

/* Call on the firmware owner core at an idle point. A failed installation can
 * retain ownership. Keep the image live until restore succeeds. */
bool fpl_lut_color_hooks_install(struct fpl_lut_color_hooks *state,
                                uint32_t journal_address, uint32_t journal_bytes);
bool fpl_lut_color_hooks_restore(struct fpl_lut_color_hooks *state);

bool fpl_lut_cknee_journal_matches(uint32_t journal_address, uint32_t journal_bytes);

struct fpl_lut_ygam_hook {
    uint32_t trampoline[5], target;
    bool armed;
};

/* The caller excludes native writer execution during both operations and
 * retains the trampoline and hook body until any native readers drain. */
bool fpl_lut_ygam_hook_install(struct fpl_lut_ygam_hook *state,
                               uint32_t journal_address, uint32_t journal_bytes,
                               uintptr_t (*prepare)(uintptr_t));
bool fpl_lut_ygam_hook_restore(struct fpl_lut_ygam_hook *state);

#endif
