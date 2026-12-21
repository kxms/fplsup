#ifndef FPL_USB_POLICY_H
#define FPL_USB_POLICY_H
#include <stdint.h>
static inline int fpl_usb_opt_in(const uint8_t *data, int count)
{
    return count == 4 && data[0]=='D' && data[1]=='E' && data[2]=='V' && data[3]=='1';
}
#endif
