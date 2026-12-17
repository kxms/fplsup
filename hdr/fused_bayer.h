#pragma once
#include <stdint.h>
struct fused_args {
    const uint8_t *raw;
    uint16_t *dst;
    const uint32_t *table;
    uint32_t fmt;
    uint32_t w, h, rw, rh, sw, sh, ox, oy;
};
uint32_t hdr_fused(void *ctx);
