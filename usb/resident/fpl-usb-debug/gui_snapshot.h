#ifndef FPL_USB_GUI_SNAPSHOT_H
#define FPL_USB_GUI_SNAPSHOT_H
#include <stdint.h>
typedef uint32_t(*fpl_debug_read32)(void*,uint32_t);
typedef uint8_t(*fpl_debug_read8)(void*,uint32_t);
/* Read-only observation. Never invokes the GUI accessor/lazy constructor. */
void fpl_gui_snapshot(fpl_debug_read32,fpl_debug_read8,void*,uint32_t[32]);
enum { FPL_GUI_PAGE_REPORT_WORDS = 36 };
void fpl_gui_page_report(fpl_debug_read32, fpl_debug_read8, void *,
                         uint32_t[FPL_GUI_PAGE_REPORT_WORDS]);
#endif
