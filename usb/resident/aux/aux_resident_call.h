#ifndef FPL_AUX_RESIDENT_CALL_H
#define FPL_AUX_RESIDENT_CALL_H

#include <stdint.h>

struct aux_resident_call { uint32_t args[4], origin, phase; };
enum { FPL_DISPLAY_GUI_IDLE = 0xc05255f0u };

#endif
