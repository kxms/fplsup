#ifndef FPL_MENU_VARIANTS_H
#define FPL_MENU_VARIANTS_H
#include <stdint.h>
#include <stdbool.h>

static uint32_t tools_word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

/* The original allocation remains owned by the module. No shared string
 * offsets move. Run once, before registering or publishing the Tools page. */
static bool tools_compact(uint8_t *page, uint32_t capacity, const uint8_t *data,
                          uint32_t bytes, unsigned mask)
{
    if (mask >= 8 || bytes < 64) return false;
    uint32_t at = tools_word(data + mask*8);
    uint32_t size = tools_word(data + mask*8 + 4);
    if (at < 64 || at > bytes || !size || size > capacity) return false;
    if (size == capacity) return true;
    uint32_t pos = 0;
    while (pos < size) {
        if (bytes-at < 8) return false;
        uint32_t src = tools_word(data+at), n = tools_word(data+at+4);
        at += 8;
        if (!n || n > size-pos) return false;
        if (src == UINT32_MAX) {
            if (n > bytes-at) return false;
            for (unsigned i=0; i<n; i++) page[pos+i] = data[at+i];
            at += n;
        } else {
            if (src < pos || src > capacity-n) return false;
            if (src != pos)
                for (unsigned i=0; i<n; i++) page[pos+i] = page[src+i];
        }
        pos += n;
    }
    for (; pos<capacity; pos++) page[pos]=0;
    return true;
}
#endif
