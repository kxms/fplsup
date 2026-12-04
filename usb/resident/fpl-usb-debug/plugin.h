#ifndef FPL_USB_PLUGIN_H
#define FPL_USB_PLUGIN_H
#include "upload.h"
#include "../fpl-device-hdr/loader_api.h"
#include "../fpl-device-hdr/loader_rebase.h"
#include "owned_task_api.h"
#define FPL_PLUGIN_SLOTS 4
#define FPL_PLUGIN_RESTART_MAX 256u
#define FPL_PLUGIN_RESTART_MAGIC 0x31525046u /* FPR1 */
struct fpl_plugin_ops {void*ctx;void*(*allocate)(void*,uint32_t,uint32_t[4]);uint32_t(*address)(void*,void*);void(*publish)(void*);int(*init)(void*,uint32_t,FplLoaderApi*,void*,uint32_t,uint32_t[4]);void(*stop)(void*,uint32_t,uint32_t);int(*quiesce)(void*,uint32_t,uint32_t);int(*restart_config)(void*,uint32_t,uint32_t,const uint8_t*,uint32_t);};
/* Image release began but allocator verification failed. */
#define FPL_PLUGIN_QUARANTINED 6u
/* Task deleted, but image still owns a slot until release is verified. */
#define FPL_PLUGIN_RETIRING 7u

struct fpl_plugin_slot {union { FplLoaderApi api; FplOwnedTaskApi owned_task_api; };uint32_t desc[4],base,bytes,state,error,diag,restart,version,load_generation,retirement_task,observer_retirement_ready,observer_stop_readback;void*image;};
struct fpl_plugin_manager {struct fpl_plugin_ops ops;struct fpl_plugin_slot slots[FPL_PLUGIN_SLOTS];unsigned used;uint32_t shutdown_journal,load_generation;};
int fpl_plugin_load(struct fpl_plugin_manager*,const struct fpl_usb_staging*);
int fpl_plugin_load_image(struct fpl_plugin_manager *, const uint8_t *, uint32_t);
int fpl_plugin_restart(struct fpl_plugin_manager*,struct fpl_usb_staging*);
int fpl_plugin_stop(struct fpl_plugin_manager*);
int fpl_plugin_stop_step(struct fpl_plugin_manager*);
void fpl_plugin_status(struct fpl_plugin_manager*,uint32_t[4]);
#include "dng_slot_retirement.h"
int fpl_plugin_start_owned_task(struct fpl_plugin_manager *, const FplLoaderApi *,
                                uint32_t entry, uint32_t context,
                                int (*start)(uint32_t, uint32_t));
bool dng_retire_loader_top(struct fpl_plugin_manager *, uint32_t expected_base,
                           uint32_t expected_generation, uint32_t task, struct dng_retirement *,
                           const struct dng_retirement_ops *, void *context);
#endif
