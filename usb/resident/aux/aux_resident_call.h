#ifndef FPL_AUX_RESIDENT_CALL_H
#define FPL_AUX_RESIDENT_CALL_H

#include <stdint.h>

struct aux_resident_call { uint32_t args[4], origin, phase; };
enum { FPL_DISPLAY_GUI_IDLE = 0xc05255f0u, FPL_DISPLAY_NATIVE_RESTORE = 0xc02ec4f8u };
enum { FPL_DISPLAY_PICTURE = 1, FPL_DISPLAY_RESTORE_PICTURE = 2, FPL_DISPLAY_LCD_BEFORE = 3, FPL_DISPLAY_LCD_AFTER = 4 };

#endif
