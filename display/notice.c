#include "notice.h"
#include <stdint.h>
#include <stddef.h>

static uint32_t word(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

static int ram_pointer(uintptr_t address, size_t size)
{
    return !(address & 3u) &&
           ((address >= 0x40000000u && address <= 0x80000000u - size) ||
            (address >= 0xc3000000u && address <= 0xc8000000u - size));
}

static int quiet(const char *format, ...)
{
    (void)format;
    return 0;
}

int fpl_display_notice(const char *text)
{
    if (!text)
        return 0;
    unsigned length = 0;
    while (length < 24 && text[length]) {
        if ((unsigned char)text[length] < 32 || (unsigned char)text[length] > 126)
            return 0;
        ++length;
    }
    if (!length || length == 24)
        return 0;
    /* These are the completed native singleton guards. Avoid running their
     * constructors from this optional notice. Publication uses native DMB. */
    if (word(0xc3824b6cu) != 1 || word(0xc3824b74u) != 1 || word(0xc3426d94u) != 1)
        return 0;
    __asm__ volatile("dmb sy" ::: "memory");
    if (word(0xc3824a5cu) != 0xc2e48ac4u || word(0xc3824ad4u) != 0xc2e48ad4u)
        return 0;

    void *const factory = (void *)(uintptr_t)0xc3824a58u;
    void *const buffer = ((void *(*)(void *, unsigned))(uintptr_t)0xc06969a8u)(factory, 1);
    if (buffer != (void *)(uintptr_t)0xc3824ad4u)
        return 0;
    void *const dispatcher = ((void *(*)(void *))(uintptr_t)0xc02e84f8u)
                              ((void *)(uintptr_t)0xc3426d70u);
    const uintptr_t dispatch_address = (uintptr_t)dispatcher;
    if (!ram_pointer(dispatch_address, 8))
        return 0;

    /* The text handler uses virtual method +12, the current draw surface.
     * The +16 method returns a different member of the three-buffer ring. */
    void *const drawn = ((void *(*)(void *))(uintptr_t)0xc071ee30u)(buffer);
    const uintptr_t descriptor = (uintptr_t)drawn;
    if (!ram_pointer(descriptor, 16) || !ram_pointer(word(descriptor + 8), 8) ||
        !ram_pointer(word(descriptor + 12), 12) || !word(descriptor + 4))
        return 0;

    struct { int (*print)(const char *, ...); } context = {quiet};
    const char *arguments[] = {text};
    ((void (*)(void *, int, const char *const *))(uintptr_t)0xc03e4838u)
        (&context, 1, arguments);
    if (((void *(*)(void *))(uintptr_t)0xc071ee30u)(buffer) != drawn)
        return 0;
    ((void (*)(void *))(uintptr_t)0xc071eec0u)(buffer);
    return ((int (*)(void *, void *, unsigned))(uintptr_t)0xc02ecaa0u)
        (dispatcher, drawn, 1) == 1;
}
