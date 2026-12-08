#include "lut_boot.h"
#include "aux_resident_install.h"
#include "fpl_v4_adapter.h"
#include <stdatomic.h>

/* Supplied separately by the offline build. USB startup remains independent. */
extern const uint32_t fpl_lut_boot_mode;

enum boot_mode { BOOT_DISABLED, BOOT_PREFLIGHT, BOOT_LOAD };

enum boot_phase {
    BOOT_UNREQUESTED,
    BOOT_READING,
    BOOT_GUI_PENDING,
    BOOT_APPLYING,
    BOOT_ACTIVE,
    BOOT_FAILED,
    BOOT_PREFLIGHT_DONE,
    BOOT_INPUT_REJECTED,
    BOOT_GUI_INSTALL_FAILED,
};

static _Atomic uint32_t boot_phase;
static struct sl_svc *service;
static struct fpl_v4_staged_pair staged;
static uint32_t owner_core;
static _Atomic int read_result = INT32_MIN, manager_result = INT32_MIN, region_result = INT32_MIN;
static _Atomic uint32_t cols_bytes, lut_bytes;

int fpl_lut_boot_request(void)
{
    /* Only the USB service task requests a boot, after stock restoration. */
    if (fpl_lut_boot_mode == BOOT_DISABLED || fpl_lut_boot_mode > BOOT_LOAD ||
        atomic_load_explicit(&boot_phase, memory_order_relaxed) != BOOT_UNREQUESTED)
        return 0;
    atomic_store_explicit(&boot_phase, BOOT_READING, memory_order_release);
    return 1;
}

void fpl_lut_boot_task_failed(void)
{
    atomic_store_explicit(&boot_phase, BOOT_FAILED, memory_order_release);
}

void fpl_lut_boot_prepare(uint32_t journal, uint32_t core)
{
    if (atomic_load_explicit(&boot_phase, memory_order_acquire) != BOOT_READING)
        return;
    int region = fpl_v4_boot_region_ready();
    atomic_store_explicit(&region_result, region, memory_order_relaxed);
    int result = fpl_v4_prepare_boot(&service, &staged);
    int manager = INT32_MIN;
    atomic_store_explicit(&read_result, result, memory_order_relaxed);
    if (result == SL_OK) {
        atomic_store_explicit(&cols_bytes, staged.files[0].file_bytes, memory_order_relaxed);
        atomic_store_explicit(&lut_bytes, staged.files[1].file_bytes, memory_order_relaxed);
        manager = fpl_v4_preflight_manager(service);
        atomic_store_explicit(&manager_result, manager, memory_order_relaxed);
    }
    if (fpl_lut_boot_mode == BOOT_PREFLIGHT || result != SL_OK || manager != SL_OK || region != SL_OK) {
        fpl_v4_discard_boot(service, &staged);
        service = 0;
        atomic_store_explicit(&boot_phase, fpl_lut_boot_mode == BOOT_PREFLIGHT ? BOOT_PREFLIGHT_DONE :
                              BOOT_INPUT_REJECTED, memory_order_release);
        return;
    }
    if (!aux_resident_install(journal, FPL_AUX_JOURNAL_BYTES)) {
        fpl_v4_discard_boot(service, &staged);
        service = 0;
        atomic_store_explicit(&boot_phase, BOOT_GUI_INSTALL_FAILED, memory_order_release);
        return;
    }
    owner_core = core;
    atomic_store_explicit(&boot_phase, BOOT_GUI_PENDING, memory_order_release);
}

static _Atomic int activation_result = INT32_MIN;
static _Atomic uint32_t activation_tick;

void fpl_lut_boot_report(uint32_t out[12])
{
    out[0] = 0x3154554cu;  /* LUT1 */
    out[1] = atomic_load_explicit(&boot_phase, memory_order_acquire);
    out[2] = fpl_lut_boot_mode;
    out[3] = (uint32_t)atomic_load_explicit(&read_result, memory_order_relaxed);
    out[4] = (uint32_t)atomic_load_explicit(&manager_result, memory_order_relaxed);
    out[5] = (uint32_t)atomic_load_explicit(&region_result, memory_order_relaxed);
    out[6] = atomic_load_explicit(&cols_bytes, memory_order_relaxed);
    out[7] = atomic_load_explicit(&lut_bytes, memory_order_relaxed);
    out[8] = 0x3254554cu;  /* LUT2 extension */
    out[9] = (uint32_t)atomic_load_explicit(&activation_result, memory_order_relaxed);
    out[10] = 0x3354554cu; /* LUT3 extension */
    out[11] = out[1] == BOOT_ACTIVE ? atomic_load_explicit(&activation_tick, memory_order_relaxed) : 0;
}

int fpl_lut_boot_pending(uint32_t core)
{
    return atomic_load_explicit(&boot_phase, memory_order_acquire) == BOOT_GUI_PENDING && core == owner_core;
}

int fpl_lut_boot_active(void)
{
    return atomic_load_explicit(&boot_phase, memory_order_acquire) == BOOT_ACTIVE;
}

int fpl_lut_boot_finished(void)
{
    return fpl_lut_boot_mode == BOOT_DISABLED ||
           atomic_load_explicit(&boot_phase, memory_order_acquire) >= BOOT_ACTIVE;
}

uint32_t fpl_lut_boot_gui(void *context)
{
    (void)context;
    if (atomic_load_explicit(&boot_phase, memory_order_acquire) != BOOT_GUI_PENDING)
        return 0;
    /* The GUI task can reenter its idle callback during a native publication. */
    atomic_store_explicit(&boot_phase, BOOT_APPLYING, memory_order_release);
    int result = fpl_v4_finish_boot(service, &staged);
    atomic_store_explicit(&activation_result, result, memory_order_relaxed);
    if (result != SL_OK) {
        fpl_v4_discard_boot(service, &staged);
        service = 0;
        fpl_lut_boot_task_failed();
    } else {
        atomic_store_explicit(&activation_tick, ((uint32_t (*)(void))0xc0029320u)(), memory_order_relaxed);
        atomic_store_explicit(&boot_phase, BOOT_ACTIVE, memory_order_release);
    }
    return 0;
}
