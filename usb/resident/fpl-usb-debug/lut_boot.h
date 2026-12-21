#ifndef FPL_RESIDENT_LUT_BOOT_H
#define FPL_RESIDENT_LUT_BOOT_H

#include <stdint.h>

/* Read all resources before handing the staged pair to the GUI task. */
int fpl_lut_boot_request(void);
uint32_t fpl_feature_policy(uint32_t id);
unsigned fpl_usb_choice(void);
void fpl_lut_boot_prepare(uint32_t journal, uint32_t core);
void fpl_lut_boot_task_failed(void);
int fpl_lut_boot_pending(uint32_t core);
int fpl_lut_boot_finished(void);
int fpl_lut_boot_active(void);
uint32_t fpl_lut_boot_gui(void *context);
void fpl_lut_boot_report(uint32_t out[12]);
#ifdef FPL_RESIDENT_ZOOM_MENU
void fpl_lut_boot_poll_zoom(void);
#endif

#endif
