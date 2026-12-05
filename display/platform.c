#include "runtime.h"

#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
enum { STATUS_LAYER_DIRECTIONS = 0x300000u };
static const uintptr_t status_origin_registers[] = {0x30190264u, 0x30190268u, 0x3019026cu};
/* fp L 3.02 stock driver's mode-7 output for the verified 1024x682
 * full-frame ARGB4444 descriptor with orientation 3. */
static const uint32_t status_rotated_origins[] = {0x000a8000u, 0x000aa7ffu, 0x000aa7ffu};

static uint32_t status_display_word(uintptr_t address)
{
    return *(volatile const uint32_t *)address;
}

bool fpl_display_status_origin_ready(void)
{
    return ((status_display_word(0x301902c0u) >> 24) & 15u) == 7u &&
           status_display_word(0x30190260u) == 512u &&
           status_display_word(0x30190280u) == 0x2b03ffu &&
           status_display_word(0x30190284u) == 0x602aau &&
           status_display_word(0x30190288u) == 0x10000400u &&
           status_display_word(0x3019028cu) == 0x10000400u;
}

static bool update_status_origins(uint32_t next)
{
    const uint32_t current = status_display_word(0x30190044u);
    const uint32_t from = current & STATUS_LAYER_DIRECTIONS;
    const uint32_t to = next & STATUS_LAYER_DIRECTIONS;
    if (from == to)
        return true;
    /* Both 180-degree modes reverse the picture vertically and use the
     * same status-layer origin. Horizontal Mirror changes only bit 12. */
    const uint32_t layer_mask = 0x332000u;
    const uint32_t rotated_status = 0x302000u;
    if ((current & layer_mask) != rotated_status && (next & layer_mask) != rotated_status)
        return true;
    if ((from && from != STATUS_LAYER_DIRECTIONS) || (to && to != STATUS_LAYER_DIRECTIONS))
        return false;
    const bool enable = to != 0;
    if (enable && !fpl_display_status_origin_ready())
        return true;
    uint32_t before[3];
    for (unsigned i = 0; i < 3; ++i) {
        before[i] = status_display_word(status_origin_registers[i]);
        if ((enable && before[i]) ||
            (!enable && before[i] && before[i] != status_rotated_origins[i]))
            return false;
    }
    for (unsigned i = 0; i < 3; ++i)
        *(volatile uint32_t *)status_origin_registers[i] = enable ? status_rotated_origins[i] : 0;
    __asm__ volatile("dmb sy" ::: "memory");
    for (unsigned i = 0; i < 3; ++i) {
        if (status_display_word(status_origin_registers[i]) != (enable ? status_rotated_origins[i] : 0)) {
            for (unsigned rollback = 0; rollback < 3; ++rollback)
                *(volatile uint32_t *)status_origin_registers[rollback] = before[rollback];
            __asm__ volatile("dmb sy" ::: "memory");
            return false;
        }
    }
    return true;
}
#endif

static bool read_platform(void *context, uint32_t address, void *data, size_t size)
{
    (void)context;
    if (!data || !size || size > UINT32_MAX || address > UINT32_MAX - size)
        return false;
    uint8_t *output = data;
    if (address >= 0x30190000u && address < 0x30190300u) {
        if ((address & 3u) || (size != 4 && size != 8) || address + size > 0x30190300u)
            return false;
        for (size_t i = 0; i < size; i += 4) {
            const uint32_t value = *(volatile const uint32_t *)(uintptr_t)(address + i);
            for (unsigned byte = 0; byte < 4; ++byte)
                output[i + byte] = (uint8_t)(value >> (8 * byte));
        }
        return true;
    }
    if (address < 0xc0000000u || address + size > 0xc8000000u)
        return false;
    const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)address;
    for (size_t i = 0; i < size; ++i)
        output[i] = source[i];
    return true;
}

static bool write_platform(void *context, uint32_t address, const void *data, size_t size)
{
    (void)context;
    if (!data || size != 4 || (address != 0x30190044u && address != 0xc376082cu))
        return false;
    const uint8_t *bytes = data;
    const uint32_t value = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
                           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
#ifdef FPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU
    if (address == 0x30190044u && !update_status_origins(value))
        return false;
#endif
    *(volatile uint32_t *)(uintptr_t)address = value;
    __asm__ volatile("dmb sy" ::: "memory");
    return true;
}

static int32_t wait_platform(uint32_t semaphore, int32_t timeout)
{
    if (!semaphore || timeout != 0)
        return -1;
    return ((int32_t (*)(uint32_t, int32_t))(uintptr_t)0xc0016b54u)(semaphore, 0);
}

static int32_t signal_platform(uint32_t semaphore)
{
    if (!semaphore)
        return -1;
    return ((int32_t (*)(uint32_t))(uintptr_t)0xc0016be4u)(semaphore);
}

void fpl_display_platform_bind(struct fpl_display_runtime *runtime)
{
    if (!runtime)
        return;
    runtime->controller.reader = (struct fpl_preview_reader){NULL, read_platform};
    runtime->io_context = NULL;
    runtime->write = write_platform;
    runtime->wait = wait_platform;
    runtime->signal = signal_platform;
}
