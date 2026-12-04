#ifndef FPL_UPSTREAM_COLSHARE_H
#define FPL_UPSTREAM_COLSHARE_H

#include "fpsup_isp_tables.h"
#include "upstream_lvb.h"
#include "color_menu_hooks.h"

struct sl_svc {
    void (*publish)(const struct sl_svc *);
    const struct fpl_isp_table_api *api;
};

/* Zero initialize before first use. Slot reclamation must additionally wait
 * for native references into the LUT's buffers to drain. */
struct cols {
    const struct sl_svc *svc;
    uint32_t root_stock[36], shown_rec, shown;
    struct cols_rec current;
};

bool fpl_upstream_cols_recording(void);
bool fpl_upstream_cols_busy(void);
bool fpl_upstream_cols_init(struct cols *state, struct sl_svc *services,
                           const struct fpl_isp_table_api *api);
/* Caller holds the ISP idle guard. */
bool fpl_upstream_cols_switch_locked(struct cols *state, const struct cols_rec *record);

struct fpl_upstream_lut {
    struct lvb_set set;
    struct lvb_mem memory;
    struct cols columns;
    struct sl_svc services;
    bool bound, knee_owned, stopping;
};

/* Attach on the GUI owner before exposing the LUT row. The caller keeps api
 * and all buffers alive until detach and the native reference check succeed. */
bool fpl_upstream_lut_attach(struct fpl_upstream_lut *lut, const struct fpl_isp_table_api *api,
                             const uint8_t *jft, uint32_t bytes, const struct lib_entry *entry);
/* Invoke on the GUI owner after reserving the six CKNEE boot journal
 * fields. Keep the reservation and buffers while detach reports pending. */
bool fpl_upstream_lut_enable_knee(struct fpl_upstream_lut *lut,
                                   uint32_t journal_address, uint32_t journal_bytes);
/* Tick from the GUI owner even when a stock COLOR mode is selected. Once
 * detach succeeds, remove the YGAM hook and verify its readers have drained
 * before freeing the module. */
bool fpl_upstream_lut_tick(struct fpl_upstream_lut *lut);
bool fpl_upstream_lut_detach(struct fpl_upstream_lut *lut);

struct fpl_upstream_lut_runtime {
    struct fpl_upstream_lut lut;
    struct fpl_lut_color_hooks color;
    struct fpl_lut_ygam_hook ygam;
    const struct fpl_isp_table_api *api;
};

/* The GUI owner calls start before exposing the COLOR row and closes that
 * row before stop. The native guard must exclude concurrent hook execution.
 * A failed start may need a later stop before reclaiming module storage. */
bool fpl_upstream_lut_runtime_start(struct fpl_upstream_lut_runtime *runtime,
                                    const struct fpl_isp_table_api *api,
                                    const uint8_t *jft, uint32_t bytes,
                                    const struct lib_entry *entry,
                                    uint32_t journal_address, uint32_t journal_bytes);
bool fpl_upstream_lut_runtime_stop(struct fpl_upstream_lut_runtime *runtime);

#endif
