#ifndef FPL_DISPLAY_NATIVE_BACKEND_H
#define FPL_DISPLAY_NATIVE_BACKEND_H

#include "preview.h"

#define FPL_DISPLAY_LAYER_DIRECTIONS UINT32_C(0x30190044)
#define FPL_DISPLAY_TOUCH_ROTATION UINT32_C(0xc376082c)
#define FPL_DISPLAY_TOUCH_CLASS UINT32_C(0xc0cce65c)

/* This adapter operates on the current held frame. The owner fills the
 * descriptor, hardware layer and generation before frame dispatch and
 * supplies native configuration synchronization and bounded memory I/O. */
struct fpl_display_native_backend {
    void *context;
    bool (*begin)(void *context);
    void (*end)(void *context);
    bool (*read)(void *context, uint32_t address, void *data, size_t size);
    bool (*write)(void *context, uint32_t address, const void *data, size_t size);
    uint8_t *descriptor;
    size_t descriptor_size;
    uint32_t generation;
    unsigned hardware_layer;
};

/* Fill the generic backend with native frame/register operations. */
void fpl_display_native_backend_bind(struct fpl_display_native_backend *native,
                                     struct fpl_preview_backend *backend);

#endif
