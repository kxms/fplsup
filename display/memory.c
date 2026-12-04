#include <stddef.h>

/* ARM EABI helpers needed by the preview core. Build without VFP so these
 * routines preserve the floating-point registers required by the EABI. */
void __aeabi_memcpy8(void *destination, const void *source, size_t size)
{
    unsigned char *output = destination;
    const unsigned char *input = source;
    for (size_t i = 0; i < size; ++i)
        output[i] = input[i];
}

void __aeabi_memclr(void *destination, size_t size)
{
    unsigned char *output = destination;
    for (size_t i = 0; i < size; ++i)
        output[i] = 0;
}

void __aeabi_memclr8(void *destination, size_t size)
{
    __aeabi_memclr(destination, size);
}

void __aeabi_memclr4(void *destination, size_t size)
{
    __aeabi_memclr(destination, size);
}
