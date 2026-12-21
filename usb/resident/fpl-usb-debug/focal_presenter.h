#pragma once
#include "hybrid_zoom.h"

/* fp L 3.02 live-view presenter only. The callback's optical argument is the
 * event sample. Reading the current lens position here can mix two events. */
typedef bool (*FocalRatio)(uint32_t, uint32_t, uint32_t, uint32_t, uint16_t *);
typedef uint32_t (*FocalStock)(void *, uint32_t);
typedef uint32_t (*FocalSet)(void *, const char *, uint32_t);

static uint32_t focal_event(void *owner, uint32_t optical, const volatile uint32_t *lens,
                            FocalRatio ratio, FocalStock stock, FocalSet set)
{
    const uint32_t settings = atomic_load_explicit(&native_zoom.settings,memory_order_acquire);
    const uint32_t required = FPL_ZOOM_ENABLED | FPL_ZOOM_SHOW_COMBINED;
    if (ratio && (settings & required) == required &&
        atomic_load_explicit(&native_zoom.armed,memory_order_acquire) &&
        atomic_load_explicit(&native_zoom.presented,memory_order_acquire)) {
        uint32_t wide = lens[1], tele = lens[2], value;
        uint16_t target;
        if (wide && wide < tele && tele <= UINT16_MAX && optical >= wide && optical <= tele &&
            wide == lens[1] && tele == lens[2] &&
            ratio(optical,wide,tele,settings,&target) && target > FPL_HYBRID_ZOOM_ONE &&
            fpl_zoom_display_focal(optical,fpl_hybrid_zoom_native_percent(target),settings,&value)) {
            set(owner,"LV_FocalLengthType",0);
            return set(owner,"LV_FocalLength",value);
        }
    }
    return stock(owner,optical);
}

#ifndef FPL_FOCAL_HOST_TEST
static uint32_t focal_present(void *owner,uint32_t optical)
{
    uintptr_t policy = atomic_load_explicit(&focal_policy,memory_order_acquire);
    return focal_event(owner,optical,(const volatile uint32_t *)FPL_HYBRID_ZOOM_LENS_STATUS,
                       (FocalRatio)policy,(FocalStock)0xc059ad60u,(FocalSet)0xc0598e10u);
}

static void install_focal_presenter(void)
{
    volatile uint32_t *slot = (volatile uint32_t *)0xc2e058c4u;
    if (*slot != 0xc059ad60u || word(0xc059ad60u) != 0xe92d4070u) return;
    *slot = (uint32_t)(uintptr_t)focal_present;
    publish();
}
#endif
