#ifndef FPL_FPSUP_ISP_TABLES_H
#define FPL_FPSUP_ISP_TABLES_H

#include <stdbool.h>
#include <stdint.h>

enum fpl_isp_table {
    FPL_ISP_MATRIX_2, FPL_ISP_MATRIX_1, FPL_ISP_YCMAT, FPL_ISP_MULTIPLIER,
    FPL_ISP_CEQ, FPL_ISP_CURVE_MODE, FPL_ISP_TABLE_COUNT
};
enum { FPL_ISP_CATALOGUE_BYTES = 0x90 };

struct fpl_isp_table_api {
    void *context;
    /* Must exclude native table readers as well as concurrent LUT changes.
     * Return false when the caller cannot establish that condition. */
    bool (*enter_idle)(void *context);
    void (*leave_idle)(void *context);
    bool (*owns)(void *context, uint32_t address, uint32_t bytes);
    uint32_t (*read32)(void *context, uint32_t address);
    void (*write32)(void *context, uint32_t address, uint32_t value);
    void (*publish)(void *context);
};

struct fpl_isp_tables {
    struct fpl_isp_table_api api;
    uint32_t replacement[FPL_ISP_TABLE_COUNT];
    uint32_t curve_slots, rgb_curves;
    bool prepared, active;
};

bool fpl_isp_tables_prepare(struct fpl_isp_tables *state, const struct fpl_isp_table_api *api,
                            const uint32_t replacement[FPL_ISP_TABLE_COUNT]);
/* Prepare the generated copies in an unpublished, module-owned buffer set.
 * Use the live stock YCMAT bytes around the fitted coefficients. */
bool fpl_isp_tables_finalize(struct fpl_isp_tables *state, const struct fpl_isp_table_api *api,
                             const uint32_t replacement[FPL_ISP_TABLE_COUNT],
                             uint32_t curve_slots, uint32_t rgb_curves);
/* Build an immutable catalogue in unpublished module storage. The caller
 * owns admission to the actual consumer and keeps every buffer live. */
bool fpl_isp_tables_make_catalogue(const struct fpl_isp_tables *state, uint32_t destination);
bool fpl_isp_tables_switch(struct fpl_isp_tables *state, bool enable);
/* Initialize state to zero before prepare. A false result with active set
 * keeps replacement buffers pinned until recovery can be verified.
 * A successful restore permits the loader to proceed to its separate
 * reference-drain check before it frees the tables and RGB curve buffers. */

#endif
