#ifndef FPL_NATIVE_STILL_H
#define FPL_NATIVE_STILL_H

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include "settings.h"

#define FPL_NATIVE_ZOOM_DIAG 0x314d5a46u /* FZM1 */
#define FPL_NATIVE_ZOOM_62K_DIAG 0x334d5a46u /* FZM3 */
#define FPL_NATIVE_ZOOM_62K_LIVE_DIAG 0x354d5a46u /* FZM5: two photo sizes, native JPEG qualities */
#define FPL_NATIVE_ZOOM_62K_DISPLAY_DIAG 0x4c4d5a46u /* FZML */
#define FPL_NATIVE_ZOOM_RESUME_REPORT 0x31525a46u /* FZR1 */

enum fpl_native_zoom_resume_result {
    FPL_ZOOM_RESUME_UNSEEN, FPL_ZOOM_RESUME_DISABLED, FPL_ZOOM_RESUME_OTHER_DISPATCH,
    FPL_ZOOM_RESUME_NO_RATIO, FPL_ZOOM_RESUME_GEOMETRY, FPL_ZOOM_RESUME_APPLIED,
};

enum {
    FPL_NATIVE_ZOOM_BASELINE = 100,
    FPL_NATIVE_ZOOM_SAMPLE = 138,
    FPL_NATIVE_ZOOM_RATIO_WORD = 0x60 / 4,
    FPL_NATIVE_ZOOM_REQUEST_BYTES = 0x100,
    FPL_NATIVE_ZOOM_62K_WIDTH = 6240,
    FPL_NATIVE_ZOOM_62K_HEIGHT = 4144,
    FPL_NATIVE_ZOOM_62K_RAW_WIDTH = 6256,
    FPL_NATIVE_ZOOM_62K_RAW_HEIGHT = 4160,
};

/* StillSigProcess supplies a 16-bit ratio in percent at 0x60. The driver
 * copies it to 0x64 in its local request before calculating the window.
 * Match the full-size Fine request observed in the 1x camera baseline. */
static inline bool fpl_native_zoom_full_matches(const volatile uint32_t *request)
{
    return request[0x2c / 4] == (9520u | (6328u << 16)) &&
           request[0x30 / 4] == (9536u | (6344u << 16)) &&
           request[0x08 / 4] != 0u && request[0x0c / 4] != 0u &&
           (request[0x64 / 4] >> 16) == 0u &&
           (request[0x44 / 4] >> 16) == 9536u &&
           (request[0x48 / 4] & 0xffffu) == 6342u &&
           request[0x88 / 4] == 0x2061u &&
           (request[FPL_NATIVE_ZOOM_RATIO_WORD] & 0xffffu) == FPL_NATIVE_ZOOM_BASELINE;
}

/* Full-frame input, with measured active height and default edge trims.
 * Only the ratio halfword in this stack-owned request is changed. */
static inline bool fpl_native_zoom_62k_matches(const volatile uint32_t *request)
{
    return request[0x2c / 4] == (6240u | (4144u << 16)) &&
           request[0x30 / 4] == (6256u | (4160u << 16)) &&
           request[0x08 / 4] != 0u && request[0x0c / 4] != 0u &&
           request[0x3c / 4] == 0u &&
           (request[0x44 / 4] >> 16) == 6256u &&
           request[0x48 / 4] == 4158u &&
           (request[0x4c / 4] & 0xffffu) == 1u &&
           (request[0x64 / 4] >> 16) == 0u &&
           (request[0x7c / 4] & 0xffffu) == 0u &&
           request[0x88 / 4] == 0x2061u &&
           (uint16_t)request[FPL_NATIVE_ZOOM_RATIO_WORD] == FPL_NATIVE_ZOOM_BASELINE;
}

static inline __attribute__((always_inline)) bool fpl_native_zoom_jpeg_quality(uint32_t quality)
{
    return quality >= 2u && quality <= 4u; /* Fine, Normal, Basic; native file plan stays intact. */
}

static inline bool fpl_native_zoom_photo_profile(uint32_t mode, uint32_t size, uint32_t quality,
                                                uint32_t aspect, uint32_t crop)
{
    return mode == 0u && size <= 1u && fpl_native_zoom_jpeg_quality(quality) &&
           aspect == 2u && crop == FPL_NATIVE_ZOOM_BASELINE;
}

static inline bool fpl_native_zoom_photo_hdr_profile(uint32_t mode, uint32_t size, uint32_t quality,
                                                    uint32_t aspect, uint32_t crop, bool hdr_with_dng)
{
    const bool supported_quality = fpl_native_zoom_jpeg_quality(quality) ||
                                   (hdr_with_dng && quality == 0u);
    return mode == 0u && size <= 1u && supported_quality &&
           aspect == 2u && crop == FPL_NATIVE_ZOOM_BASELINE;
}

static inline __attribute__((always_inline)) bool fpl_native_zoom_photo_matches(const volatile uint32_t *request)
{
    return fpl_native_zoom_62k_matches(request) || fpl_native_zoom_full_matches(request);
}

/* Resident-owned for the lifetime of both modules. One writer per field.
 * Capture tickets carry the percent in the low half and a shot serial above. */
struct fpl_native_zoom_shared {
    _Atomic uint32_t armed;
    _Atomic uint32_t presented;
    _Atomic uint32_t capture;
    _Atomic uint32_t completed;
    _Atomic uint32_t resumed;
    _Atomic uint32_t resumed_origin;
    /* Appended after the original FZM4 capture-module ABI. */
    _Atomic uint32_t first_native_resume;
    _Atomic uint32_t native_resume_count;
    _Atomic uint32_t native_resume_result;
    _Atomic uint32_t lcd_sequence;
    _Atomic uint32_t lcd_capture, lcd_origin, lcd_before_size, lcd_before_origin;
    _Atomic uint32_t lcd_after_size, lcd_after_origin, lcd_result, lcd_return;
    _Atomic uint32_t lcd_first_capture, lcd_first_origin, lcd_first_before, lcd_first_after;
    /* Versioned configurable-photo build; appended after every tested field. */
    _Atomic uint32_t settings;
};

static inline bool fpl_native_zoom_percent_valid(uint32_t percent)
{
    return percent >= 100u && percent <= 300u;
}

static inline uint32_t fpl_native_zoom_pending(const struct fpl_native_zoom_shared *shared)
{
    const uint32_t capture = atomic_load_explicit(&shared->capture, memory_order_acquire);
    return capture != atomic_load_explicit(&shared->resumed, memory_order_relaxed) ? capture : 0;
}

static inline void fpl_native_zoom_finish_resume(struct fpl_native_zoom_shared *shared,
                                                uint32_t ticket, uint32_t origin)
{
    atomic_store_explicit(&shared->resumed_origin, origin, memory_order_relaxed);
    atomic_store_explicit(&shared->resumed, ticket, memory_order_release);
}

#endif
