#ifndef FPL_V4_ADAPTER_H
#define FPL_V4_ADAPTER_H
#include <stdint.h>
#include "sloader4.h"

/* This table shape is retained from pinned fpSup loader-v4/sloader4.c. */
struct strings {
    const char *dir;
    const char *self;
    const char *logname;
    uint32_t splash;
    const char *ui;
};
_Static_assert(sizeof(struct strings) == 20u, "fpSup loader-v4 strings ABI changed");
_Static_assert(__builtin_offsetof(struct strings, splash) == 12u,
               "fpSup loader-v4 splash offset changed");
_Static_assert(__builtin_offsetof(struct strings, ui) == 16u,
               "fpSup loader-v4 UI path offset changed");

void *fpl_v4_firmware_heap(void);
uint32_t fpl_v4_service_bytes(void);
struct sl_svc *fpl_v4_service_init(void *area, uint32_t bytes, void *heap);
int fpl_v4_register_owner(struct sl_svc *svc, uint32_t id, uint32_t raw,
                          uint32_t bytes, const char *path, const char *name,
                          const char *display);
int fpl_v4_enter_owner(struct sl_svc *svc, uint32_t index);
void fpl_v4_leave_owner(struct sl_svc *svc);
int fpl_v4_invoke_owner(struct sl_svc *svc, uint32_t index, uint32_t entry);

struct fpl_v4_retained_file {
    uint32_t raw, block_bytes, file_bytes;
    const char *filename;
};
struct fpl_v4_staged_pair {
    struct fpl_v4_retained_file files[2];
    void *allocations[2];
};

/* COL-Share first, then LUT. Both blocks must already hold the complete file
 * with a zeroed tail and be owned by the host. The returned mask reports
 * which blocks may still be referenced and must live until power-off. */
int fpl_v4_start_lut_pair(struct sl_svc *svc, const struct fpl_v4_retained_file files[2],
                          uint32_t *retained_mask);
/* Load the pair from the native SD volume using the same owner lifetime. */
int fpl_v4_load_lut_pair(struct sl_svc *svc, const char *colshare, const char *lut);
/* Read before the GUI handoff. Apply or discard consumes the staged pair. */
int fpl_v4_stage_lut_pair(struct sl_svc *svc, const char *colshare, const char *lut,
                          struct fpl_v4_staged_pair *stage);
int fpl_v4_apply_lut_pair(struct sl_svc *svc, struct fpl_v4_staged_pair *stage);
void fpl_v4_discard_lut_pair(struct sl_svc *svc, struct fpl_v4_staged_pair *stage);

int fpl_v4_bind_journal(struct sl_svc *svc, void *journal, uint32_t bytes);
/* The state and its journal are retained once either native list accepts it. */
int fpl_v4_register_shutdown(struct sl_svc *svc);
int fpl_v4_bind_disabled_state(struct sl_svc *svc, uint8_t *file, uint32_t file_len,
                               uint32_t *disabled, const struct strings *strings);
int fpl_v4_bind_home(struct sl_svc *svc, void *home, uint32_t bytes);
/* Read and bind the retained home resource before installing native UI hooks. */
int fpl_v4_load_home(struct sl_svc *svc);
/* Run on the GUI owner after the host registers shutdown restoration. */
int fpl_v4_install_home_hooks(struct sl_svc *svc);
/* Register the preloaded page and its upstream watches after the SUPs load. */
int fpl_v4_publish_home(struct sl_svc *svc);
/* Boots the service registry with its retained storage and prepared card data. */
int fpl_v4_prepare_boot(struct sl_svc **service, struct fpl_v4_staged_pair *stage);
int fpl_v4_prepare_home_boot(struct sl_svc **service, struct fpl_v4_staged_pair *stage);
int fpl_v4_preflight_manager(struct sl_svc *svc);
int fpl_v4_boot_region_ready(void);
/* Finish on the GUI owner. Discard on failure, including before apply. */
int fpl_v4_finish_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage);
int fpl_v4_finish_feature_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage,
                                int with_lut, const struct sl_row *row,
                                const void *strings, uint32_t string_bytes);
int fpl_v4_finish_features_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage,
                                int with_lut, const struct sl_row *rows, uint32_t row_count,
                                const void *strings, uint32_t string_bytes,
                                uint32_t (*start)(struct sl_svc *));
void fpl_v4_discard_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage);
int fpl_v4_open_row(struct sl_svc *svc, uint32_t index);
/* Open the native photo settings page. MENU uses its Return transition. */
int fpl_v4_show_home_group(struct sl_svc *svc, const struct sl_row *rows, uint32_t count);
void fpl_v4_page_entered(struct sl_svc *svc, uint32_t go_value);
uint32_t fpl_v4_string_owns(uint32_t reader, uint32_t pointer);
uint32_t fpl_v4_string_remaining(uint32_t reader, uint32_t pointer);
/* Exact upstream str_res register contract: r0=reader, r1=string ID. */
uint32_t fpl_v4_string_resolve(uint32_t reader, uint32_t string_id);

#endif
