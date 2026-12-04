#ifndef FPL_BOOT_TIMING_H
#define FPL_BOOT_TIMING_H
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>

#define FPL_BOOT_TIMING_TAG 0x42540100u
enum fpl_boot_phase { FPL_BOOT_INIT, FPL_BOOT_RESTORED, FPL_BOOT_USB_PATCHED, FPL_BOOT_FIRST_REPLY };

/* Initializer records phase 0 before starting the service task. Only that
 * service task records subsequent phases. No atomic read-modify-write loop. */
static inline bool fpl_boot_timing_mark(_Atomic uint32_t diagnostic[32],
                                       unsigned phase, uint32_t tick_us)
{
    static const unsigned slots[4] = {10, 11, 12, 15};
    if (!diagnostic || phase >= 4)
        return false;
    const uint32_t flags = atomic_load_explicit(&diagnostic[16], memory_order_acquire);
    const uint32_t previous = (1u << phase) - 1;
    if ((phase == 0 ? flags != 0 :
         (flags & 0xffffff00u) != FPL_BOOT_TIMING_TAG || (flags & previous) != previous) ||
        (flags & (1u << phase)))
        return false;
    atomic_store_explicit(&diagnostic[slots[phase]], tick_us, memory_order_relaxed);
    atomic_store_explicit(&diagnostic[16], FPL_BOOT_TIMING_TAG | previous | (1u << phase),
                          memory_order_release);
    return true;
}
#endif
