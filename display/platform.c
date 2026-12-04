#include "runtime.h"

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
