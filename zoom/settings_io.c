#include "settings.h"
#include <stddef.h>

/* Same card settings API as display_slots_platform.c, private worker storage. */
enum {
    FPL_FILE_MGR_FN = 0xC04408B8u,
    FPL_SD_VOLUME_FN = 0xC04408F8u,
    FPL_FILE_CTOR_FN = 0xC03660A8u,
    FPL_FILE_DTOR_FN = 0xC03660E8u,
    FPL_FILE_OPEN_FN = 0xC03661C8u,
    FPL_FILE_CLOSE_FN = 0xC0366238u,
    FPL_FILE_READ_FN = 0xC0366278u,
    FPL_FILE_WRITE_FN = 0xC0366300u,
};
static _Alignas(8) uint32_t cfg_file_obj[64];
static _Alignas(8) uint32_t cfg_io_buf[FPL_ZOOM_CFG_WORDS];
static uint32_t cfg_io_got;


static bool settings_file(const char *path, uint32_t words[FPL_ZOOM_CFG_WORDS], bool writing)
{
    const uintptr_t manager = ((uintptr_t (*)(void))(uintptr_t)FPL_FILE_MGR_FN)();
    if (!manager)
        return false;
    const uintptr_t volume = ((uintptr_t (*)(uintptr_t, uint32_t))(uintptr_t)FPL_SD_VOLUME_FN)(manager, 0u);
    if (!volume)
        return false;
    for (unsigned i = 0; i < sizeof cfg_file_obj / sizeof cfg_file_obj[0]; ++i)
        cfg_file_obj[i] = 0u;
    if (writing) {
        for (unsigned i = 0; i < FPL_ZOOM_CFG_WORDS; ++i)
            cfg_io_buf[i] = words[i];
    } else {
        for (unsigned i = 0; i < FPL_ZOOM_CFG_WORDS; ++i)
            cfg_io_buf[i] = 0u;
        cfg_io_got = 0u;
    }
    ((void (*)(void *, uintptr_t))(uintptr_t)FPL_FILE_CTOR_FN)(cfg_file_obj, volume);
    const uint32_t bytes = FPL_ZOOM_CFG_WORDS * sizeof(uint32_t);
    uint32_t ok = ((uint32_t (*)(void *, const char *, uint32_t))(uintptr_t)FPL_FILE_OPEN_FN)(
        cfg_file_obj, path, writing ? 7u : 1u);
    if (ok) {
        if (writing) {
            ok = ((uint32_t (*)(void *, const void *, uint32_t))(uintptr_t)FPL_FILE_WRITE_FN)(
                cfg_file_obj, cfg_io_buf, bytes) != 0u;
        } else {
            ok = ((uint32_t (*)(void *, void *, uint32_t, uint32_t *))(uintptr_t)FPL_FILE_READ_FN)(
                cfg_file_obj, cfg_io_buf, bytes, &cfg_io_got) != 0u && cfg_io_got == bytes;
        }
        ((void (*)(void *))(uintptr_t)FPL_FILE_CLOSE_FN)(cfg_file_obj);
    }
    ((void (*)(void *, uint32_t))(uintptr_t)FPL_FILE_DTOR_FN)(cfg_file_obj, 2u);
    if (!writing && ok) {
        for (unsigned i = 0; i < FPL_ZOOM_CFG_WORDS; ++i)
            words[i] = cfg_io_buf[i];
    }
    return ok != 0u;
}


bool fpl_zoom_settings_io(uint32_t words[FPL_ZOOM_CFG_WORDS], bool writing)
{
    return settings_file(FPL_ZOOM_CFG_PATH,words,writing);
}
