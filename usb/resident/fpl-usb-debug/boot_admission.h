#ifndef FPL_BOOT_ADMISSION_H
#define FPL_BOOT_ADMISSION_H
#include <stdbool.h>

struct fpl_boot_restore_gate { bool verified; };

/* Only the resident worker owns this latch. Verify stock restoration before
 * starting any extension, then retain that fact while waiting for USB detach.
 * The GUI extension intentionally reuses two words of the restored region. */
static inline bool fpl_boot_restore_admit(struct fpl_boot_restore_gate *gate,
                                          bool (*stock_matches)(void))
{
    if (!gate || !stock_matches)
        return false;
    if (gate->verified)
        return true;
    if (!stock_matches())
        return false;
    gate->verified = true;
    return true;
}
#endif
