#pragma once
/* fp L 3.02: MenuItemFactory_w91c1 + 0x4a0, native hidden pair result.
 * Leave the ISO item and the native special shutter values untouched. */
typedef uint32_t (*ExposureRead)(void **);
__attribute__((noinline)) static void exposure_limit_500(uint32_t *out, void *factory)
{
    ((void (*)(uint32_t *, void *))(uintptr_t)0xc007c928u)(out, factory);
    if (out[0] != 30 || out[1] != 1)
        return;
    /* The public getters access only the factory pointer at offset zero. */
    if (((ExposureRead)(uintptr_t)0xc0055978u)(&factory) != 0)
        return;
    if (((ExposureRead)(uintptr_t)0xc0055a10u)(&factory) != 1)
        return;
    uint32_t iso = ((ExposureRead)(uintptr_t)0xc0056190u)(&factory);
    if (iso >= 100 && iso <= 102400)
        out[0] = 500;
}
static void install_exposure_limits(void)
{
    if (word(0xc0737658u) != 0xc007c928u || word(0xc031c660u) != 0xe30a2300u ||
        word(0xc031c664u) != 0xe34121e1u || word(0xc0214290u) != 0xe30913e0u ||
        word(0xc0214294u) != 0xe3401004u || word(0xc0910c98u) != 0x493e0u)
        return;
    *(volatile uint32_t *)(uintptr_t)0xc031c660u = 0xe3062500u;
    *(volatile uint32_t *)(uintptr_t)0xc031c664u = 0xe3412dcdu;
    *(volatile uint32_t *)(uintptr_t)0xc0214290u = 0xe30a1120u;
    *(volatile uint32_t *)(uintptr_t)0xc0214294u = 0xe3401007u;
    *(volatile uint32_t *)(uintptr_t)0xc0910c98u = 0x7a120u;
    *(volatile uint32_t *)(uintptr_t)0xc0737658u = (uint32_t)(uintptr_t)exposure_limit_500;
    publish();
}
