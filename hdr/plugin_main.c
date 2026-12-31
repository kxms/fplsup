#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../usb/resident/fpl-device-hdr/loader_api.h"
#include "../usb/resident/fpl-usb-debug/owned_task_api.h"
#include "uhdr_gainmap.h"
#include "uhdr_jpeg_enc.h"
#include "uhdr_math.h"
#include "uhdr_mux.h"
#ifdef FPL_HDR_PHOTO_ZOOM
#include "photo_capture_plan.h"
#include "../features/policy.h"
#include "native_bayer_outputs.h"
#include "../zoom/native_still.h"
#endif
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
#include "capture_identity.h"
#include "still_output.h"
#include "capture_modes.h"
#endif

extern uint32_t fpl_hdr_call_preserving_vfp(uint32_t (*fn)(void *), void *ctx);
extern uint64_t fpl_hdr_writer_original(uint32_t save_obj, uint32_t arg1);

/* Resident diagnostic block read by host over USB (magic "FHMD") */
#ifdef FPL_HDR_GEOMETRY_DIAG
#include "../usb/resident/fpl-usb-debug/hdr_geometry_report.h"
#include "../display/hdr_quality_profile.h"
#include "geometry_alignment.h"
#include "geometry_control.h"
#include "fused_bayer.h"
static bool g_fused_grid;
#include "capture_geometry.h"
static struct fpl_hdr_capture_geometry g_source_geometry;
static bool g_bayer_pending;
struct fpl_hdr_geometry_diagnostics {
    volatile uint32_t native[32];
    struct fpl_hdr_geometry_report exposure;
} fpl_plugin_geometry_diag = {
    .native = {0x444d4846u,
#ifdef FPL_HDR_PHOTO_ZOOM
               [30] = 0x364d5a46u, /* FZM6: one HDR + photo zoom capture owner */
#endif
    },
    .exposure = {.magic = FPL_HDR_GEOMETRY_MAGIC, .version = FPL_HDR_GEOMETRY_VERSION},
};
#define fpl_plugin_diag fpl_plugin_geometry_diag.native
#ifdef FPL_HDR_PHOTO_ZOOM
#define GEOMETRY_EXTRA FPL_HDR_PHOTO_WINDOW_OBSERVERS
#define HDR_OBSERVER_ABI FPL_HDR_PHOTO_WINDOW_ABI
#else
#define GEOMETRY_EXTRA FPL_HDR_GEOMETRY_OBSERVERS
#define HDR_OBSERVER_ABI FPL_HDR_GEOMETRY_ABI
#endif
#else
volatile uint32_t fpl_plugin_diag[32] = {
    0x444d4846u,
};
#define GEOMETRY_EXTRA 0u
#define HDR_OBSERVER_ABI 5u
#endif

#ifdef FPL_HDR_PROBE_ONLY
/* 4 KB probe capture buffer ("PRB2"):
 *   [0]        = 0x50524232 ("PRB2")
 *   [1]        = event_count
 *   [2]        = captured mask (0x01=prod, 0x02=cons, 0x04=bayer, 0x08=enc_full, 0x10=writer_jpg)
 *   [3]        = producer origin LR
 *   [4..20]    = producer d[0..16]
 *   [21..36]   = 64 B at g_pending_cpu + 0
 *   [37..52]   = 64 B at g_pending_cpu + 0x2a2000
 *   [53..80]   = consumer d[0..27]
 *   [81..116]  = bayer_submit req[0..35]
 *   [117..132] = 64 B of 14-bit Bayer RAW
 *   [133..140] = encoder full-res img_desc[0..7]
 *   [141..156] = 64 B of encoder full-res YUV
 *   [157]      = writer .JPG node_cnt
 *   [158..165] = writer .JPG node lens[0..7]
 *   [166..173] = writer .JPG node ptrs[0..7]
 *   [174..193] = first 16 B (4 words) of writer nodes[0..4]
 *   [194..197] = last 16 B of writer node[0]
 *   [198..201] = last 16 B of writer node[last]
 *   [256..1023]= 128 events x 6 words {tag, tick_us, a0, a1, a2, a3}
 */
volatile uint32_t fpl_probe_capture[1024] = {0x50524232u};
#endif

/* Firmware helpers (SIGMA fp L v3.02) */
static inline uint32_t fw_irq_mask(void)
{
    return ((uint32_t (*)(void))(uintptr_t)0xc000ec14u)();
}

static inline void fw_irq_unmask(uint32_t mask)
{
    ((void (*)(uint32_t))(uintptr_t)0xc000ec24u)(mask);
}

static inline void fw_cache_publish(void)
{
    ((void (*)(void))(uintptr_t)0xc000e91cu)();
    ((void (*)(void))(uintptr_t)0xc000eabcu)();
}

static inline void fw_dcache_clean_inv(void)
{
    ((void (*)(void))(uintptr_t)0xc000e91cu)();
}

/* Standalone developer plugins retain profiling. The combined photo card
 * keeps the geometry ABI and capture checks but never publishes a shot trace. */
#ifndef FPL_HDR_PHOTO_ZOOM
#define FPL_HDR_TELEMETRY
#endif
#ifdef FPL_HDR_TELEMETRY
static inline uint32_t fw_micros(void)
{
    return ((uint32_t (*)(void))(uintptr_t)0xc0029320u)();
}
#endif

static inline void fw_sleep_ms(uint32_t ms)
{
    (void)((int (*)(uint32_t))(uintptr_t)0xc01f5244u)(ms);
}

static inline uint32_t fw_jpeg_handle_addr(uint32_t handle)
{
    return ((uint32_t (*)(uint32_t))(uintptr_t)0xc042b240u)(handle);
}

#ifndef FPL_HDR_PROBE_ONLY
static inline void *fw_alloc_class(uint32_t desc[4], uint32_t class_id, uint32_t bytes)
{
    desc[0] = 0u;
    desc[1] = 0u;
    desc[2] = 0u;
    desc[3] = 0u;
    ((void *(*)(uint32_t *, uint32_t, uint32_t, uint32_t, uint32_t))(uintptr_t)0xc001d740u)(
        desc, class_id, bytes, 64u, 0u);
    uint32_t addr = ((uint32_t (*)(uint32_t *))(uintptr_t)0xc001d7f0u)(desc);
    if (addr < 0x40000000u || addr >= 0x80000000u) {
        desc[0] = 0u;
        return NULL;
    }
    return (void *)(uintptr_t)addr;
}
static inline void fw_free(uint32_t desc[4])
{
    if (desc[0]) {
        ((void (*)(uint32_t *, uint32_t))(uintptr_t)0xc001d7a0u)(desc, 2u);
        desc[0] = 0u;
    }
}
#endif

struct hook_site {
    uint32_t addr;
    uint32_t stock0;
    uint32_t stock1;
    uint8_t is_thumb;
    uint8_t entry_idx;
};

#if   defined(FPL_HDR_PROBE_ONLY)
static const struct hook_site HOOK_SITES[] = {
    {0xc0148800u, 0x4df0e92du, 0x4604b081u, 1u, 0u},  /* producer */
    {0xc013ede8u, 0x4df0e92du, 0x4604b081u, 1u, 1u},  /* consumer */
    {0xc0164df8u, 0x4ff0e92du, 0xf248b086u, 1u, 2u},  /* stage2 */
    {0xc01f570cu, 0xe92d0010u, 0xe28d4004u, 0u, 3u},  /* wait */
    {0xc042ea78u, 0xe1a03000u, 0xe1a05003u, 0u, 6u},  /* encoder */
    {0xc0424768u, 0xe92d44f0u, 0xe24dd004u, 0u, 8u},  /* scope_plain */
    {0xc04247c8u, 0xe92d4cf0u, 0xe24dd004u, 0u, 9u},  /* scope_output */
    {0xc04276b0u, 0xe92d4070u, 0xe24ddf4fu, 0u, 10u}, /* still */
    {0xc0698a68u, 0xe92d4bf0u, 0xe24dd068u, 0u, 12u}, /* writer */
    {0xc04276ecu, 0xe1a0000du, 0xfaf6001eu, 0u, 13u}, /* bayer_submit */
};
#else
static const struct hook_site HOOK_SITES[] = {
    {0xc042ea78u, 0xe1a03000u, 0xe1a05003u, 0u, 6u},  /* encoder */
    {0xc0424768u, 0xe92d44f0u, 0xe24dd004u, 0u, 8u},  /* scope_plain */
    {0xc04247c8u, 0xe92d4cf0u, 0xe24dd004u, 0u, 9u},  /* scope_output */
    {0xc04276b0u, 0xe92d4070u, 0xe24ddf4fu, 0u, 10u}, /* still */
    {0xc0698a68u, 0xe92d4bf0u, 0xe24dd068u, 0u, 12u}, /* writer */
    {0xc04276ecu, 0xe1a0000du, 0xfaf6001eu, 0u, 13u}, /* bayer_submit */
#ifdef FPL_HDR_GEOMETRY_DIAG
    {0xc039b170u, 0xe92d44f0u, 0xe1a07000u, 0u, 14u}, /* still settings begin */
    {0xc068fc84u, 0xe285c004u, 0xe08c0203u, 0u, 15u}, /* original geometry A submission */
    {0xc068fd30u, 0xe08c3203u, 0xe283002cu, 0u, 16u}, /* original geometry B submission */
    {0xc042ea4cu, 0xe28d1008u, 0xe1a00004u, 0u, 17u}, /* primary JPEG target before stock quality selection */
    {0xc01a7760u, 0x1003f89du, 0x1128f884u, 1u, 18u}, /* resolved native Bayer input window */
#ifdef FPL_HDR_PHOTO_ZOOM
    {0xc01b55b8u, 0x10f0f8d5u, 0x00b0886au, 1u, 19u}, /* special engine, after native window calculation */
#endif
#endif
};
#endif
#define HOOK_SITE_COUNT ((unsigned)(sizeof(HOOK_SITES) / sizeof(HOOK_SITES[0])))

struct sg_node {
    struct sg_node *next;
    const void *data;
    uint32_t len;
};

static FplOwnedTaskApi *g_resident;
static uint32_t g_entries[FPL_RESIDENT_OBSERVER_ENTRIES + 1u + GEOMETRY_EXTRA];
static bool g_hooks_patched;
static bool g_observers_registered;
static bool g_stopping;

#ifndef FPL_HDR_PROBE_ONLY
/* Reusable DRAM workspace */
static uint32_t g_work_desc[4];
static uint8_t *g_work_buf;
static uint32_t g_work_bytes;
#endif

/* Per-shot state */
static _Atomic uint32_t g_wait_admit;
#if (defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY))
enum { FRAME_QUALITY_WORD = 0x0c / 4, FRAME_RAW_WORD = 0x4c / 4, FRAME_REGISTRY_WORD = 0x138 / 4 };
#endif
#if (defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY))
static _Atomic uint32_t g_scope_frame, g_scope_task;
#endif
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
static const struct fpl_hdr_shared_selection *g_shared_quality;
static const atomic_uint *g_shared_strength;
static const atomic_uint *g_shared_jpeg_quality;
static enum fpl_hdr_strength g_shot_strength;
static enum fpl_hdr_jpeg_quality g_shot_jpeg_quality;
static _Atomic uint32_t g_shot_quality;
static uint32_t g_shot_frame, g_shot_registry, g_shot_factory, g_expected_jpeg_bytes;

static bool captured_hdr_enabled(void)
{
    return atomic_load_explicit(&g_shot_quality, memory_order_acquire) != FPL_HDR_CAPTURE_STOCK;
}
#endif
#ifdef FPL_HDR_PHOTO_ZOOM
static struct fpl_native_zoom_shared *g_shared_zoom;
static struct fpl_photo_capture_flow g_photo_flow = {.finished = true};
#define g_photo_plan (g_photo_flow.plan)
static struct {
    uint32_t frame, registry, raw, task;
} g_photo;
static uint32_t g_photo_serial;
#endif
static uint32_t g_full_w;
static uint32_t g_full_h;
#ifdef FPL_HDR_PROBE_ONLY
static uint32_t g_pending_cpu;
static uint32_t g_pending_w;
static uint32_t g_pending_h;
static uint32_t g_pending_pitch;
static uint32_t g_pending_d0;
static uint32_t g_pending_d1;
static uint32_t g_pending_d2;
static uint32_t g_pending_d3;
static uint32_t g_pending_armed;
#else
static uint32_t g_scale;
#endif
static uint32_t g_hdr_active;
static uint32_t g_hdr_ready;
static uint32_t g_expected_jpeg_buf;
#ifdef FPL_HDR_TELEMETRY
static uint32_t g_hdr_us;
static uint32_t g_sdr_us;
static uint32_t g_fin_us;
static uint32_t g_enc_us;
static uint32_t g_gain_max_milli_ev;
#endif

#ifndef FPL_HDR_PROBE_ONLY
static uhdr_gm_ctx_t g_gm_ctx;
static uhdr_metadata_t g_gm_meta;
static uint32_t g_gm_jpg_desc[4];
static uint8_t *g_gm_jpg_buf;
static size_t g_gm_jpg_cap;
static uint32_t g_yuv_desc[4];
static uint8_t *g_yuv_buf;
static uint32_t g_yuv_bytes;
static uint32_t g_hires_active;
static uint32_t g_hires_w;
static uint32_t g_hires_h;
static uint32_t g_hires_white_sub;
static uhdr_mux_scratch_t g_mux_scratch;

static inline void *to_cached_dram(void *p)
{
    uintptr_t a = (uintptr_t)p;
    if (a >= 0x40000000u && a < 0x80000000u)
        a += 0x80000000u;
    return (void *)a;
}

static inline uint32_t (*to_cached_fn(uint32_t (*fn)(void *)))(void *)
{
    uintptr_t a = (uintptr_t)fn;
    if (a >= 0x40000000u && a < 0x80000000u)
        a += 0x80000000u;
    return (uint32_t (*)(void *))a;
}

static void free_work_buf(void)
{
    if (g_work_buf) {
        fw_dcache_clean_inv();
        fw_free(g_work_desc);
        g_work_buf = NULL;
        g_work_bytes = 0u;
    }
}

static void free_yuv_buf(void)
{
    if (g_yuv_buf) {
        fw_dcache_clean_inv();
        fw_free(g_yuv_desc);
        g_yuv_buf = NULL;
        g_yuv_bytes = 0u;
    }
}

static int fw_hw_resize_yuv422(uint32_t src_cpu, uint32_t src_w, uint32_t src_h,
                               uint32_t dst_cpu, uint32_t dst_w, uint32_t dst_h)
{
    uint8_t req[288];
    uhdr_memset(req, 0, sizeof(req));
    *(uint32_t *)(req + 0x00u) = (src_cpu - 0x40000000u) >> 2;
    *(uint32_t *)(req + 0x04u) = (dst_cpu - 0x40000000u) >> 2;
    *(uint32_t *)(req + 0x08u) = src_w;
    *(uint32_t *)(req + 0x0cu) = src_h;
    *(uint32_t *)(req + 0x10u) = src_w;
    *(uint32_t *)(req + 0x14u) = src_h;
    *(uint32_t *)(req + 0x20u) = dst_w;
    *(uint32_t *)(req + 0x24u) = dst_h;
    req[0x103] = 0u;
    if ((dst_h & 3u) == 0u)
        req[0x104] = 1u;

    int rc = ((int (*)(void *))(uintptr_t)0xc01b2509u)(req);
    uint32_t hw_err = *(const volatile uint32_t *)(req + 0x34u);
    return (rc == 0 && hw_err == 0u) ? 0 : -1;
}

static int fw_hw_jpeg_encode_yuv422(uint32_t yuv_cpu, uint32_t w, uint32_t h,
                                    uint32_t jpg_cpu, uint32_t jpg_cap,
                                    uint8_t quality, uint8_t ch, size_t *out_len)
{
    uint8_t cfg[20];
    uint32_t bufs[5];
    uint32_t dims[13];
    uint8_t ctrl[12];
    uint32_t result[8];
    uhdr_memset(cfg, 0, sizeof(cfg));
    uhdr_memset(bufs, 0, sizeof(bufs));
    uhdr_memset(dims, 0, sizeof(dims));
    uhdr_memset(ctrl, 0, sizeof(ctrl));
    uhdr_memset(result, 0, sizeof(result));

    cfg[8] = quality;
    bufs[0] = jpg_cpu;
    bufs[1] = yuv_cpu;
    dims[0] = w;
    dims[1] = h;
    dims[7] = jpg_cap;
    ctrl[4] = ch;

    int rc = ((int (*)(void *, void *, void *, void *, void *))(uintptr_t)0xc01a7109u)(
        cfg, bufs, dims, ctrl, result);
    if (rc != 0 || result[3] != 0u)
        return -1;
    uint32_t len = result[2];
    if (len < 64u || len > jpg_cap)
        return -1;

    fw_dcache_clean_inv();
    const uint8_t *jb = (const uint8_t *)(uintptr_t)jpg_cpu;
    if (jb[0] != 0xffu || jb[1] != 0xd8u)
        return -1;

    /* Hardware JPEG bitstream is DMA-padded up to 16 bytes; trim trailing 0x00 after EOI. */
    uint32_t min_len = (len > 16u) ? (len - 16u) : 2u;
    while (len > min_len && jb[len - 1u] == 0x00u)
        len--;
    if (len < 64u || jb[len - 2u] != 0xffu || jb[len - 1u] != 0xd9u)
        return -1;

    *out_len = (size_t)len;
    return 0;
}
#endif
static size_t g_gm_jpg_len;

static bool valid_dram_ptr(uint32_t addr, uint32_t min_bytes)
{
    return min_bytes <= 0x40000000u &&
           addr >= 0x40000000u &&
           addr - 0x40000000u <= 0x40000000u - min_bytes;
}

static bool valid_ram_ptr(uint32_t addr, uint32_t min_bytes)
{
    if (valid_dram_ptr(addr, min_bytes))
        return true;
    return min_bytes <= 0x05000000u &&
           addr >= 0xc3000000u &&
           addr - 0xc3000000u <= 0x05000000u - min_bytes;
}

#if (defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY))
static uint32_t capture_task(void)
{
    return ((uint32_t (*)(void))(uintptr_t)0xc0016b0cu)();
}

#endif

#ifdef FPL_HDR_PHOTO_ZOOM
static struct fpl_photo_bayer_output_layout g_photo_bayer_outputs;
/* These are the existing scope/Bayer/encoder events, with one exposure owner.
 * Never reread GUI selection after the scope has latched the capture. */
static void photo_scope(uint32_t registry, uint32_t source_descriptor, uint32_t caller)
{
    const uint32_t frame = fpl_hdr_frame_at_scope(caller, source_descriptor);
    if (g_stopping || !valid_ram_ptr(frame, 0x13cu) || (registry & 3u) ||
        !valid_ram_ptr(registry, 8u))
        return;
    const volatile uint32_t *native = (const volatile uint32_t *)(uintptr_t)frame;
    const uint32_t raw = native[FRAME_RAW_WORD] & 0x7fffffffu;
    const uint32_t factory = native[FRAME_QUALITY_WORD];
    if (native[FRAME_REGISTRY_WORD] != registry || (raw & 3u) ||
        !valid_dram_ptr(raw, 4u))
        return;
    if (!g_photo_flow.finished)
        return; /* Repeated scopes cannot replace an in-flight exposure. */
    const enum fpl_hdr_capture_mode mode = fpl_hdr_shared_selection_get(g_shared_quality, factory);
    if (mode != FPL_HDR_CAPTURE_STOCK && !fpl_hdr_curve_policy) return;
    if ((mode == FPL_HDR_CAPTURE_STOCK && !fpl_native_zoom_jpeg_quality(factory)) ||
        (mode == FPL_HDR_CAPTURE_JPEG && factory != FPL_302_JPEG_FINE) ||
        (mode == FPL_HDR_CAPTURE_WITH_DNG && factory != FPL_302_DNG_JPEG_FINE))
        return;
    const uint32_t task = capture_task();
    const uint32_t settings = atomic_load_explicit(&g_shared_zoom->settings, memory_order_acquire);
    uint32_t percent = atomic_load_explicit(&g_shared_zoom->presented, memory_order_acquire);
    if (!(settings & FPL_ZOOM_ENABLED) ||
        !atomic_load_explicit(&g_shared_zoom->armed, memory_order_acquire) ||
        !fpl_native_zoom_percent_valid(percent))
        percent = FPL_NATIVE_ZOOM_BASELINE;
    const enum fpl_hdr_jpeg_quality quality = mode == FPL_HDR_CAPTURE_STOCK ?
        (enum fpl_hdr_jpeg_quality)(factory - 2u) : g_shared_jpeg_quality ?
        atomic_load_explicit(g_shared_jpeg_quality, memory_order_acquire) : FPL_HDR_JPEG_FINE;
    const enum fpl_hdr_strength strength = g_shared_strength ?
        atomic_load_explicit(g_shared_strength, memory_order_acquire) : FPL_HDR_STRENGTH_MILD;
    if (!task || (unsigned)quality >= FPL_HDR_JPEG_QUALITY_COUNT ||
        (unsigned)strength >= FPL_HDR_STRENGTH_COUNT)
        return;
    if (++g_photo_serial > 0xffffu)
        g_photo_serial = 1u;
    const uint32_t ticket = g_photo_serial << 16 | percent;
    const struct fpl_photo_selection selected = {0u, 0u, percent, mode, quality, strength};
    if (!fpl_photo_flow_select(&g_photo_flow, ticket, ticket, &selected, factory))
        return;
    g_photo.frame = frame;
    g_photo.registry = registry;
    g_photo.raw = raw;
    g_photo.task = task;
    g_photo_bayer_outputs = (struct fpl_photo_bayer_output_layout){0};
    atomic_store_explicit(&g_scope_task, task, memory_order_relaxed);
    atomic_store_explicit(&g_scope_frame, frame, memory_order_release);
    atomic_store_explicit(&g_shared_zoom->capture, g_photo_flow.ticket, memory_order_release);
}

static void photo_abandon(void)
{
    if (g_photo_flow.ticket) {
        atomic_store_explicit(&g_shared_zoom->completed, g_photo_flow.ticket, memory_order_release);
        fpl_native_zoom_finish_resume(g_shared_zoom, g_photo_flow.ticket, 0u);
    }
    (void)fpl_photo_flow_finish(&g_photo_flow, g_photo_flow.exposure, false);
}

static bool photo_bayer(uint32_t address)
{
    const uint32_t task = capture_task();
    if (g_stopping || g_photo_flow.finished || !g_photo_flow.processing || (address & 3u) ||
        !valid_ram_ptr(address, FPL_NATIVE_ZOOM_REQUEST_BYTES))
        return false;
    if (task != g_photo.task)
        return false;
    const volatile uint32_t *request = (const volatile uint32_t *)(uintptr_t)address;
    if ((request[0] & 0x3fffffffu) != (g_photo.raw - 0x40000000u) >> 2)
        return false;
    const uint32_t width = request[0x2cu / 4u] & 0xffffu;
    const uint32_t height = request[0x2cu / 4u] >> 16;
    /* Only the old two full-canvas profiles have a measured two-output
     * path without a bound constructor. Other sizes require its identity. */
    const bool legacy = (width == 9520u && height == 6328u) || (width == 6240u && height == 4144u);
    if (!fpl_hdr_still_size(width, height) || (!legacy && !g_photo_bayer_outputs.ticket))
        return false;
    const uint32_t raw_size = request[0x30u / 4u];
    const uint16_t previous = (uint16_t)request[FPL_NATIVE_ZOOM_RATIO_WORD];
    const uint16_t percent = (uint16_t)g_photo_flow.ticket;
    const uint32_t rw = raw_size & 0xffffu, rh = raw_size >> 16;
    /* HDR+DNG can retain a full RAW while resampling a smaller JPEG. The
     * private native resolved-window observer supplies its actual crop later. */
    if (!fpl_hdr_sensor_size(rw, rh) || width > rw || height > rh)
        return false;
    if (request[33] > 2u || !fpl_photo_bayer_outputs_match(&g_photo_bayer_outputs,
        g_photo_flow.ticket, g_photo.frame, g_photo.raw, task,
        request[0x08u / 4u], request[0x0cu / 4u], request[0x64u / 4u] >> 16,
        width, height, request[0x34u / 4u], request[0x38u / 4u]))
        return false;
    if (previous != 100u && (!g_photo_flow.bayer || previous != percent))
        return false;
    if (!fpl_photo_flow_bayer(&g_photo_flow, g_photo_flow.exposure, width, height))
        return false;
    /* One percentage edit in the original request, before its original
     * window calculation. The HDR sampler never applies this percentage. */
    if (previous != percent)
        *(volatile uint16_t *)(uintptr_t)(address + 0x60u) = percent;
    return true;
}

enum photo_encoder_result { PHOTO_ENCODER_OTHER, PHOTO_ENCODER_ACCEPTED, PHOTO_ENCODER_REJECTED };

static enum photo_encoder_result photo_encoder(uint32_t native_stack, uint32_t yw, uint32_t yh,
                                                uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (g_photo_flow.finished || !g_photo_flow.bayer ||
        (native_stack & 3u) || !valid_ram_ptr(native_stack, 84u)) {
        return PHOTO_ENCODER_OTHER;
    }
    const volatile uint32_t *stack = (const volatile uint32_t *)(uintptr_t)native_stack;
    const volatile uint32_t *frame = (const volatile uint32_t *)(uintptr_t)g_photo.frame;
    const volatile uint32_t *owners = (const volatile uint32_t *)(uintptr_t)g_photo.registry;
    const struct fpl_photo_owner_identity expected = {
        g_photo.frame, g_photo.registry, g_photo.raw, g_photo_flow.factory_quality,
    };
    const struct fpl_photo_owner_identity current = {
        g_photo.frame, frame[FRAME_REGISTRY_WORD], frame[FRAME_RAW_WORD] & 0x7fffffffu,
        frame[FRAME_QUALITY_WORD],
    };
    /* The native JPEG manager may be initialized after the first scope. Its
     * registry stays attached to this same frame/RAW/file plan throughout. */
    if (stack[20] != 0xc0424af8u) {
        return PHOTO_ENCODER_OTHER;
    }
    if (!fpl_photo_owner_matches(&expected, &current, stack[15], owners[0], owners[1])) {
        return PHOTO_ENCODER_OTHER;
    }
    if (!fpl_photo_flow_bind_encoder(&g_photo_flow, g_photo_flow.exposure, &expected, &current,
                                     stack[15], owners[0], owners[1], capture_task(), yw, yh)) {
        return PHOTO_ENCODER_OTHER;
    }
    const bool accepted = fpl_photo_flow_encoded(&g_photo_flow, g_photo_flow.exposure,
                                                  yw, yh, x, y, w, h);
    atomic_store_explicit(&g_shared_zoom->completed, g_photo_flow.ticket, memory_order_release);
    return accepted ? PHOTO_ENCODER_ACCEPTED : PHOTO_ENCODER_REJECTED;
}
#endif

#ifdef FPL_HDR_GEOMETRY_DIAG
enum { FRAME_CONTEXT_WORD = 0x13c / 4, STILL_ISP_BANK = 1 };
static struct fpl_hdr_geometry_report g_geometry_pending, g_geometry_shot;
static uint32_t g_geometry_sequence;
static bool g_geometry_claimed;


static bool geometry_ready(void)
{
    return !g_stopping && atomic_load_explicit(&fpl_plugin_geometry_diag.exposure.phase,
                                               memory_order_acquire) != FPL_GEOMETRY_NOT_READY;
}

static bool geometry_mode_supported(uint32_t factory, enum fpl_hdr_capture_mode mode)
{
    return (factory == FPL_302_JPEG_FINE && mode == FPL_HDR_CAPTURE_JPEG) ||
           (factory == FPL_302_DNG_JPEG_FINE && mode == FPL_HDR_CAPTURE_WITH_DNG);
}

static void cb_geometry_begin(uint32_t frame, uint32_t context, uint32_t caller)
{
    switch (caller) {
    case 0xc037bab4u: case 0xc037bb24u: case 0xc037bbe4u:
    case 0xc037bca4u: case 0xc037bd00u: case 0xc037bd1cu:
        break;
    default:
        return;
    }
    if (!geometry_ready() || (frame & 3u) || !context || !valid_ram_ptr(frame, 0x140u))
        return;
    const volatile uint32_t *native = (const volatile uint32_t *)(uintptr_t)frame;
    uint32_t quality = native[FRAME_QUALITY_WORD];
    if (native[FRAME_CONTEXT_WORD] != context ||
        !geometry_mode_supported(quality, fpl_hdr_shared_selection_get(g_shared_quality, quality)))
        return;
    uint32_t task = capture_task();
    if (!task)
        return;
    g_geometry_pending = (struct fpl_hdr_geometry_report){
        .frame = frame, .context = context, .task = task, .factory_quality = quality
    };
#ifdef FPL_HDR_TELEMETRY
    g_geometry_pending.sequence[FPL_GEOMETRY_BEGIN] = ++g_geometry_sequence;
#endif
}

static void geometry_stock_submit(unsigned table, uint32_t packed, uint32_t bank, uint32_t request)
{
    struct fpl_hdr_geometry_report *pending = &g_geometry_pending;
    if (!geometry_ready() || !pending->context || bank != STILL_ISP_BANK || (request & 3u) ||
        !valid_ram_ptr(request, 0x1a0u) || capture_task() != pending->task)
        return;
    const volatile uint32_t *source = (const volatile uint32_t *)(uintptr_t)request;
    if (source[0x19cu / 4u] != pending->context)
        return;

    const unsigned words = table ? 13u : 11u;
    if ((packed & 3u) || !valid_ram_ptr(packed, words * 4u))
        return;

    /* The stock ISP bank keeps the last submission of each table. DNG+H can
     * submit both blocks more than once before the JPEG Bayer stage. */
    const volatile uint32_t *native = (const volatile uint32_t *)(uintptr_t)packed;
    uint32_t *copy = table ? pending->table_b : pending->table_a;
    for (unsigned i = 0; i < words; ++i)
        copy[i] = native[i];
#ifdef FPL_HDR_TELEMETRY
    pending->request[table] = request;
#endif
    pending->bank[table] = bank;
    pending->sequence[FPL_GEOMETRY_A + table] = ++g_geometry_sequence;
}

static void cb_geometry_a(uint32_t packed, uint32_t bank, uint32_t request)
{
    geometry_stock_submit(0, packed, bank, request);
}

static void cb_geometry_b(uint32_t packed, uint32_t bank, uint32_t request)
{
    geometry_stock_submit(1, packed, bank, request);
}

static void geometry_at_bayer(uint32_t raw_id, uint32_t raw_width, uint32_t raw_height)
{
    if (!geometry_ready() || g_geometry_claimed ||
        !geometry_mode_supported(g_shot_factory, atomic_load_explicit(&g_shot_quality, memory_order_acquire)) ||
        !valid_ram_ptr(g_shot_frame, 0x140u))
        return;
    const volatile uint32_t *frame = (const volatile uint32_t *)(uintptr_t)g_shot_frame;
    const uint32_t context = frame[FRAME_CONTEXT_WORD];
    const uint32_t task = capture_task();
    const struct fpl_hdr_geometry_report *pending = &g_geometry_pending;
    const bool matches = context && pending->frame == g_shot_frame && pending->context == context &&
                         pending->task == task && pending->factory_quality == g_shot_factory;
    if (matches)
        g_geometry_shot = *pending;
    else
        g_geometry_shot = (struct fpl_hdr_geometry_report){
            .frame = g_shot_frame, .context = context, .task = task, .factory_quality = g_shot_factory
        };
    /* Freeze the tables immediately before stock starts this JPEG's Bayer job. */
    g_geometry_pending.context = 0u;
    g_geometry_shot.raw_id = raw_id;
#ifdef FPL_HDR_TELEMETRY
    g_geometry_shot.raw_width = raw_width;
    g_geometry_shot.raw_height = raw_height;
    g_geometry_shot.jpeg_quality = (uint32_t)g_shot_jpeg_quality;
    g_geometry_shot.sequence[FPL_GEOMETRY_BAYER] = ++g_geometry_sequence;
#else
    (void)raw_width;
    (void)raw_height;
#endif
    g_geometry_claimed = true;
}

static uint32_t geometry_align_grid(void *context)
{
    const struct fpl_hdr_geometry_report *r = context;
    const uint16_t *input = to_cached_dram(g_work_buf);
    uint16_t *output = to_cached_dram(g_yuv_buf);
    return fpl_hdr_align_luminance_window(input, output,
                                          r->map_w, r->map_h, &g_source_geometry,
                                          r->table_a, r->table_b);
}

static bool geometry_prepare_gain(uint32_t jpeg, uint32_t w, uint32_t h, uint32_t mw, uint32_t mh,
                                  uint32_t x, uint32_t y, uint32_t cw, uint32_t ch,
                                  struct fpl_hdr_output *output)
{
    struct fpl_hdr_geometry_report *report = &g_geometry_shot;
    if (!geometry_ready() || !g_geometry_claimed || report->frame != g_shot_frame || report->jpeg_id)
    {
        return false;
    }
    report->jpeg_id = jpeg;
#ifdef FPL_HDR_TELEMETRY
    report->jpeg_w = w;
    report->jpeg_h = h;
#endif
    report->map_w = mw;
    report->map_h = mh;
#ifdef FPL_HDR_TELEMETRY
    report->crop[0] = x;
    report->crop[1] = y;
    report->crop[2] = cw;
    report->crop[3] = ch;
#endif
    if (!report->sequence[FPL_GEOMETRY_A] || !report->sequence[FPL_GEOMETRY_B] ||
        report->bank[0] != STILL_ISP_BANK || report->bank[1] != STILL_ISP_BANK) {
        return false;
    }

    report->alignment_status = FPL_HDR_ALIGNMENT_UNSUPPORTED;
    if (g_bayer_pending || report->source_read != 2u) {
        return false;
    }
    /* Both grids are aligned on the complete Bayer output. The JPEG crop
     * is applied once to both, after the ISP has resized the SDR canvas. */
    struct fpl_hdr_capture_geometry encoded = g_source_geometry;
    if (!fpl_hdr_capture_geometry_encoder(&encoded, w, h, x, y, cw, ch) ||
        !fpl_hdr_plan_output(output, w, h, x, y, cw, ch) ||
        output->grid_w != mw || output->grid_h != mh) {
        return false;
    }
    if (g_work_bytes != g_yuv_bytes || g_work_bytes != mw * mh * 2u) {
        return false;
    }

    if (g_fused_grid) {
        report->alignment_status = FPL_HDR_ALIGNMENT_APPLIED;
#ifdef FPL_HDR_TELEMETRY
        report->alignment_us = 0; /* Included in the Bayer stage. */
#endif
        return true;
    }

#ifdef FPL_HDR_TELEMETRY
    uint32_t start = fw_micros();
#endif
    fw_dcache_clean_inv();
    report->alignment_status = fpl_hdr_call_preserving_vfp(to_cached_fn(geometry_align_grid), report);
#ifdef FPL_HDR_TELEMETRY
    report->alignment_us = fw_micros() - start;
#endif
    if (report->alignment_status != FPL_HDR_ALIGNMENT_APPLIED)
        return report->alignment_status == FPL_HDR_ALIGNMENT_IDENTITY;

    /* The gain map and resized SDR image each need two bytes per pixel.
     * The second allocation temporarily holds the warped RAW grid. Swap the
     * owners so the hardware resize can overwrite the old unwarped grid. */
    uint8_t *unwarped = g_work_buf;
    g_work_buf = g_yuv_buf;
    g_yuv_buf = unwarped;
    for (unsigned i = 0; i < 4u; ++i) {
        uint32_t desc = g_work_desc[i];
        g_work_desc[i] = g_yuv_desc[i];
        g_yuv_desc[i] = desc;
    }
    return true;
}

#ifdef FPL_HDR_TELEMETRY
static uint32_t geometry_jpeg_number(const char *filename)
{
    const struct fpl_hdr_geometry_report *report = &g_geometry_shot;
    if (!geometry_ready() || !g_geometry_claimed || report->frame != g_shot_frame ||
        !report->sequence[FPL_GEOMETRY_GAIN] || report->jpeg_id != g_expected_jpeg_buf ||
        !filename || !valid_ram_ptr((uint32_t)(uintptr_t)filename, 256u))
        return UINT32_MAX;
    size_t length = 0;
    while (length < 256u && filename[length])
        ++length;
    if (length < 12u || length == 256u)
        return UINT32_MAX;
    const char *name = filename + length - 12u;
    if (name[0] != 'S' || name[1] != 'D' || name[2] != 'I' || name[3] != 'M')
        return UINT32_MAX;
    uint32_t number = 0;
    for (unsigned i = 4u; i < 8u; ++i) {
        if (name[i] < '0' || name[i] > '9')
            return UINT32_MAX;
        number = 10u * number + (uint32_t)(name[i] - '0');
    }
    return number;
}

static void geometry_jpeg_saved(uint32_t file_number)
{
    if (file_number == UINT32_MAX || !geometry_ready())
        return;
    struct fpl_hdr_geometry_report *report = &fpl_plugin_geometry_diag.exposure;
    g_geometry_shot.file_number = file_number;
    g_geometry_shot.sequence[FPL_GEOMETRY_WRITE] = ++g_geometry_sequence;
    const uint32_t sequence = atomic_load_explicit(&report->publication_sequence, memory_order_relaxed);
    atomic_store_explicit(&report->publication_sequence, sequence + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_seq_cst);
    size_t data_bytes = offsetof(struct fpl_hdr_geometry_report, publication_sequence) -
                        offsetof(struct fpl_hdr_geometry_report, frame);
    uhdr_memcpy(&report->frame, &g_geometry_shot.frame, data_bytes);
    atomic_store_explicit(&report->phase, FPL_GEOMETRY_SAVED, memory_order_relaxed);
    atomic_store_explicit(&report->publication_sequence, sequence + 2u, memory_order_release);
}
#endif
#endif

#ifdef FPL_HDR_PROBE_ONLY
static void probe_log(uint32_t tag, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    uint32_t idx = fpl_probe_capture[1];
    fpl_probe_capture[1] = idx + 1u;
    uint32_t slot = 256u + (idx & 127u) * 6u;
    fpl_probe_capture[slot + 0u] = tag;
    fpl_probe_capture[slot + 1u] = fw_micros();
    fpl_probe_capture[slot + 2u] = a0;
    fpl_probe_capture[slot + 3u] = a1;
    fpl_probe_capture[slot + 4u] = a2;
    fpl_probe_capture[slot + 5u] = a3;
}

static void probe_copy_bytes_to_words(volatile uint32_t *dst_words, uint32_t addr, unsigned word_count)
{
    if (!valid_ram_ptr(addr, word_count * 4u)) {
        for (unsigned i = 0u; i < word_count; ++i)
            dst_words[i] = 0u;
        return;
    }
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)addr;
    for (unsigned i = 0u; i < word_count; ++i) {
        uint32_t off = i * 4u;
        dst_words[i] = (uint32_t)p[off] | ((uint32_t)p[off + 1u] << 8) |
                       ((uint32_t)p[off + 2u] << 16) | ((uint32_t)p[off + 3u] << 24);
    }
}
#else
#define probe_log(tag, a0, a1, a2, a3) ((void)0)
#endif

static void reset_shot_state(void)
{
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
    atomic_store_explicit(&g_shot_quality, FPL_HDR_CAPTURE_STOCK, memory_order_release);
    g_shot_frame = g_shot_registry = g_shot_factory = g_expected_jpeg_bytes = 0u;
#endif
#ifdef FPL_HDR_PROBE_ONLY
    g_pending_armed = 0u;
#else
    free_work_buf();
    free_yuv_buf();
    g_hires_active = 0u;
#endif
    g_hdr_active = 0u;
    g_hdr_ready = 0u;
#ifdef FPL_HDR_GEOMETRY_DIAG
    g_geometry_claimed = false;
    g_bayer_pending = false;
    g_source_geometry = (struct fpl_hdr_capture_geometry){0};
#endif
    g_gm_jpg_len = 0u;
    g_expected_jpeg_buf = 0u;
#ifdef FPL_HDR_TELEMETRY
    g_hdr_us = 0u;
    g_sdr_us = 0u;
    g_fin_us = 0u;
    g_enc_us = 0u;
    g_gain_max_milli_ev = 0u;
#endif
}

#ifndef FPL_HDR_PROBE_ONLY
struct bayer_job {
    const uint8_t *raw;
    void *work_buf;
    uint32_t work_bytes;
    uint32_t raw_w;
    uint32_t raw_h;
    uint32_t out_w;
    uint32_t out_h;
    uint32_t ox;
    uint32_t oy;
    uint32_t raw_fmt;
    uint32_t scale;
};

static uint32_t vfp_read_bayer_raw(void *arg)
{
    struct bayer_job *j = (struct bayer_job *)arg;
    if (!j->work_buf || uhdr_gm_begin(&g_gm_ctx, j->out_w, j->out_h, j->scale,
                                        j->work_buf, j->work_bytes) != 0)
        return 0u;
    uint32_t black_level = (j->raw_fmt == 0u) ? 128u : 512u;
    uint32_t white_level = (j->raw_fmt == 0u) ? 4095u : 16383u;
    uhdr_gm_set_hdr_bayer_be(&g_gm_ctx, j->raw, j->raw_w, j->raw_h,
                             j->ox, j->oy, j->raw_fmt, black_level, white_level);
    g_hdr_active = 1u;
    return 1u;
}

struct hires_bayer_job {
    const uint8_t *raw;
    uint16_t *hdr_u16;
    uint32_t gm_w;
    uint32_t gm_h;
    uint32_t raw_w;
    uint32_t raw_h;
    uint32_t out_w;
    uint32_t out_h;
    uint32_t ox;
    uint32_t oy;
    uint32_t raw_fmt;
};
#ifdef FPL_HDR_GEOMETRY_DIAG
static struct hires_bayer_job g_bayer_job;
#endif

static uint32_t vfp_read_bayer_hires(void *arg)
{
    struct hires_bayer_job *j = (struct hires_bayer_job *)arg;
    uint32_t black_level = (j->raw_fmt == 0u) ? 128u : 512u;
    uhdr_hires_read_bayer_u16(j->hdr_u16, j->gm_w, j->gm_h,
                              j->raw, j->raw_w, j->raw_h,
                              j->out_w, j->out_h, j->ox, j->oy,
                              j->raw_fmt, black_level);
    return 1u;
}

#ifdef FPL_HDR_GEOMETRY_DIAG
/* The native helper has finished resolving margins, input dimensions and the
 * actual percentage window. It owns no source pixels. Read the existing RAW
 * while the stock Bayer call still owns it, before processing or release.
 * Allocation happened in cb_bayer_submit; this callback never allocates. */
#ifdef FPL_HDR_PHOTO_ZOOM
static bool read_native_source_window(struct fpl_hdr_capture_geometry *geometry,
                                      uint32_t object, uint32_t engine, uint32_t strip)
{
    const uint8_t *request = (const uint8_t *)(uintptr_t)object;
    if (!engine)
        return fpl_hdr_capture_geometry_native(geometry, request, 0xb8u);
    /* The native
     * calculator just returned on this same RAW-processing stack. Only the
     * first strip is sampled; subsequent strips cannot replace its record. */
    if (engine != 0xc31daf80u || strip != 0u || g_bayer_job.raw_fmt > 1u ||
        *(const volatile uint32_t *)(uintptr_t)(object + 0x8cu) != g_bayer_job.raw_fmt)
        return false;
    const volatile uint32_t *native = (const volatile uint32_t *)(uintptr_t)0xc31d8340u;
    uint32_t state[6];
    for (unsigned i = 0; i < 6u; ++i)
        state[i] = native[i];
    return fpl_hdr_capture_geometry_special(geometry, request, 0xb8u,
        (const uint8_t *)(uintptr_t)engine, 0x1e0u, state, strip);
}
#endif

static void cb_bayer_window(uint32_t object, uint32_t engine, uint32_t strip)
{
    struct fpl_hdr_capture_geometry geometry;
#ifndef FPL_HDR_PHOTO_ZOOM
    (void)engine; (void)strip;
#endif
#ifdef FPL_HDR_PHOTO_ZOOM
    if (g_stopping || g_photo_flow.finished || !g_photo_flow.bayer || (object & 3u) ||
        !valid_ram_ptr(object, 0xb8u)) {
        return;
    }
    if (capture_task() != g_photo.task) {
        return;
    }
    const volatile uint32_t *photo_native = (const volatile uint32_t *)(uintptr_t)object;
    const uint32_t photo_raw = 0x40000000u + ((photo_native[0] & 0x3fffffffu) << 2);
    if (photo_raw != g_photo.raw) {
        return;
    }
    if (!read_native_source_window(&geometry, object, engine, strip)) {
        return;
    }
    if (!fpl_photo_flow_resolved(&g_photo_flow, g_photo_flow.exposure, &geometry)) {
        return;
    }
#endif
    if (g_stopping || !g_bayer_pending || !g_hires_active || !g_hdr_active ||
        !g_geometry_claimed || (object & 3u) || !valid_ram_ptr(object, 0xb8u) ||
        capture_task() != g_geometry_shot.task) {
        return;
    }
    const volatile uint32_t *native = (const volatile uint32_t *)(uintptr_t)object;
    const uint32_t raw = 0x40000000u + ((native[0] & 0x3fffffffu) << 2);
    if (raw != g_geometry_shot.raw_id) {
        return;
    }
#ifndef FPL_HDR_PHOTO_ZOOM
    if (!fpl_hdr_capture_geometry_native(&geometry, (const uint8_t *)(uintptr_t)object, 0xb8u))
        return;
#endif
    if (geometry.raw_width != g_bayer_job.raw_w || geometry.raw_height != g_bayer_job.raw_h ||
        geometry.yuv_width != g_full_w || geometry.yuv_height != g_full_h) {
        return;
    }
    g_bayer_pending = false;
    g_source_geometry = geometry;
#ifdef FPL_HDR_TELEMETRY
    g_geometry_shot.source_crop[0] = geometry.source_x;
    g_geometry_shot.source_crop[1] = geometry.source_y;
    g_geometry_shot.source_crop[2] = geometry.source_width;
    g_geometry_shot.source_crop[3] = geometry.source_height;
    g_geometry_shot.source_percent = geometry.crop_percent;
    g_geometry_shot.source_rows = 1u << ((native[0x7cu / 4u]) & 0xffffu);
    g_geometry_shot.source_sequence = ++g_geometry_sequence;
#endif
    g_geometry_shot.source_read = 1u;
    g_bayer_job.out_w = geometry.source_width;
    g_bayer_job.out_h = geometry.source_height;
    g_bayer_job.ox = geometry.source_x;
    g_bayer_job.oy = geometry.source_y;
#ifdef FPL_HDR_TELEMETRY
    const uint32_t started = fw_micros();
#endif
    fw_dcache_clean_inv();
    /* Sample the distortion-corrected grid while the native RAW is owned.
     * Keep the two-pass path if the fused sampler cannot use this profile. */
    const struct hires_bayer_job *j = &g_bayer_job;
    const struct fpl_hdr_geometry_report *r = &g_geometry_shot;
    g_fused_grid = false;
    if (r->frame == g_shot_frame && r->sequence[FPL_GEOMETRY_A] && r->sequence[FPL_GEOMETRY_B] &&
        r->bank[0] == STILL_ISP_BANK && r->bank[1] == STILL_ISP_BANK &&
        fpl_hdr_decode_forward_control(r->table_a[0], NULL) &&
        fpl_hdr_capture_geometry_valid(&geometry) &&
        j->gm_w == g_hires_w && j->gm_h == g_hires_h &&
        g_work_buf && g_work_bytes >= j->gm_w * j->gm_h * 2u) {
        struct fused_args args = {j->raw, j->hdr_u16, r->table_b, j->raw_fmt,
                                  j->gm_w, j->gm_h, j->raw_w, j->raw_h,
                                  j->out_w, j->out_h, j->ox, j->oy};
        g_fused_grid = fpl_hdr_call_preserving_vfp(to_cached_fn(hdr_fused), &args) != 0;
    }
    if (g_fused_grid || fpl_hdr_call_preserving_vfp(to_cached_fn(vfp_read_bayer_hires), &g_bayer_job))
        g_geometry_shot.source_read = 2u;
#ifdef FPL_HDR_TELEMETRY
    g_hdr_us = fw_micros() - started;
    fpl_plugin_diag[24] = g_hdr_us;
#endif
}
#ifdef FPL_HDR_PHOTO_ZOOM
static void cb_bayer_window_special(uint32_t object, uint32_t engine, uint32_t strip)
{
    if (strip == 0u)
        cb_bayer_window(object, engine, strip);
}
#endif

#endif

struct hires_yuyv_job {
    uint16_t *hdr_u16;
    uint8_t *yuv_inout;
    uint32_t gm_w;
    uint32_t gm_h;
    uint32_t white_sub;
    enum fpl_hdr_strength strength;
};

static uint32_t vfp_build_hires_yuyv(void *arg)
{
    struct hires_yuyv_job *hj = (struct hires_yuyv_job *)arg;
    uhdr_hires_build_yuyv_with_strength(hj->hdr_u16, hj->yuv_inout, hj->gm_w, hj->gm_h,
                                       hj->white_sub, hj->strength, &g_gm_meta);
#ifdef FPL_HDR_TELEMETRY
    g_gain_max_milli_ev = uhdr_gm_meta_max_milli_ev(&g_gm_meta);
#endif
    return 1u;
}

struct encoder_job {
    const uint8_t *yuv;
    uint8_t *gm_jpg_out;
    uint32_t total_w;
    uint32_t total_h;
    uint32_t crop_x;
    uint32_t crop_y;
    uint32_t crop_w;
    uint32_t crop_h;
    uint32_t is_isp_scaled;
};

static uint32_t vfp_build_gainmap(void *arg)
{
    struct encoder_job *e = (struct encoder_job *)arg;
#ifdef FPL_HDR_TELEMETRY
    uint32_t t0 = fw_micros();
#endif
    if (e->is_isp_scaled) {
        uhdr_gm_set_sdr_yuv422_cropped_scaled(&g_gm_ctx, e->yuv, e->total_w * 2u,
                                              e->crop_x, e->crop_y,
                                              e->crop_w, e->crop_h, 0);
    } else {
        uhdr_gm_set_sdr_yuv422(&g_gm_ctx, e->yuv, e->total_w, e->total_h,
                               e->total_w * 2u, 0);
    }
#ifdef FPL_HDR_TELEMETRY
    uint32_t t1 = fw_micros();
#endif
    uhdr_gm_finalize(&g_gm_ctx, &g_gm_meta);
#ifdef FPL_HDR_TELEMETRY
    uint32_t t2 = fw_micros();
#endif
    size_t out_len = 0;
    int rc = uhdr_jpeg_encode_gray8(g_gm_ctx.gm_u8, g_gm_ctx.gm_w, g_gm_ctx.gm_h,
                                    g_gm_ctx.gm_w, 92, e->gm_jpg_out, g_gm_jpg_cap,
                                    &out_len);
#ifdef FPL_HDR_TELEMETRY
    uint32_t t3 = fw_micros();
    g_sdr_us = t1 - t0;
    g_fin_us = t2 - t1;
    g_enc_us = t3 - t2;
#endif
    if (rc != 0 || out_len < 64u)
        return 0u;
    g_gm_jpg_len = out_len;
#ifdef FPL_HDR_TELEMETRY
    g_gain_max_milli_ev = uhdr_gm_meta_max_milli_ev(&g_gm_meta);
#endif
    return 1u;
}

struct mux_job {
    size_t total_bytes;
    size_t split_off;
    size_t gm_len;
};

static uint32_t vfp_build_mux_meta(void *arg)
{
    struct mux_job *mj = (struct mux_job *)arg;
    return uhdr_mux_build_meta_blocks(mj->total_bytes, mj->split_off, mj->gm_len,
                                      &g_gm_meta, &g_mux_scratch) == 0 ? 1u : 0u;
}
#endif

static void cb_producer(uint32_t desc_addr, uint32_t is_get, uint32_t bank_or_origin)
{
#ifdef FPL_HDR_PROBE_ONLY
    fpl_plugin_diag[7]++;
    if (g_stopping || is_get != 0u || !valid_ram_ptr(desc_addr, 64u))
        return;

    const volatile uint32_t *d = (const volatile uint32_t *)(uintptr_t)desc_addr;
    uint32_t d0 = d[0], d1 = d[1], d2 = d[2], d3 = d[3];
    uint32_t w = (d0 >> 4) & 0x3fffu;
    uint32_t pitch = d1 & 0x3fffu;
    uint32_t h = d2 & 0x3fffu;
    uint32_t dma_word = d3 & 0x3fffffffu;
    uint32_t cpu = 0x40000000u + (dma_word << 2);

    fpl_plugin_diag[12] = cpu;
    fpl_plugin_diag[13] = w | (h << 16);
    fpl_plugin_diag[14] = pitch | ((d0 & 0xfu) << 16);
    fpl_plugin_diag[15] = d3;

    probe_log(5u, d0, d1, d2, d3);

    if ((fpl_probe_capture[2] & 1u) == 0u && (d2 & 0x3fffu) >= 512u && valid_dram_ptr(cpu, 256u)) {
        for (unsigned i = 0u; i < 17u; ++i)
            fpl_probe_capture[4u + i] = d[i];
        fpl_probe_capture[3] = bank_or_origin;
        g_pending_cpu = cpu;
        g_pending_w = w;
        g_pending_h = h;
        g_pending_pitch = pitch ? pitch : (w * 2u);
        g_pending_d0 = d0;
        g_pending_d1 = d1;
        g_pending_d2 = d2;
        g_pending_d3 = d3;
        g_pending_armed = 1u;
    }
#else
    (void)desc_addr;
    (void)is_get;
    (void)bank_or_origin;
#endif
}

static void cb_consumer(uint32_t desc_addr, uint32_t is_get, uint32_t bank)
{
    (void)bank;
#ifdef FPL_HDR_PROBE_ONLY
    if (!g_stopping && is_get == 0u && !(fpl_probe_capture[2] & 2u) &&
        valid_ram_ptr(desc_addr, 112u)) {
        const volatile uint32_t *d = (const volatile uint32_t *)(uintptr_t)desc_addr;
        for (unsigned i = 0u; i < 28u; ++i)
            fpl_probe_capture[53u + i] = d[i];
        fpl_probe_capture[2] |= 2u;
        probe_log(9u, d[0], d[3], d[4], d[10]);
    }
#else
    (void)desc_addr;
    (void)is_get;
#endif
}

static void cb_stage2(uint32_t ctx, uint32_t params, uint32_t unused)
{
    (void)ctx; (void)unused;
#ifdef FPL_HDR_PROBE_ONLY
    fpl_plugin_diag[6]++;
    if (valid_ram_ptr(params, 0x30u)) {
        const volatile uint32_t *p32 = (const volatile uint32_t *)(uintptr_t)params;
        uint16_t pw = *(const volatile uint16_t *)(uintptr_t)(params + 0x0au);
        uint16_t ph = *(const volatile uint16_t *)(uintptr_t)(params + 0x20u);
        if (pw >= 160u && ph >= 120u) {
            g_full_w = pw;
            g_full_h = ph;
        }
        probe_log(4u, p32[0], p32[2], p32[4], p32[8]);
    }
#else
    (void)params;
#endif
}

static void cb_wait(uint32_t origin, uint32_t status, uint32_t unused)
{
    (void)unused;
#ifdef FPL_HDR_PROBE_ONLY
    fpl_plugin_diag[8]++;
    probe_log(6u, origin, status, g_pending_armed, g_pending_cpu);
    if (g_stopping || status != 0u)
        return;
    if (origin != 0xc016567bu && origin != 0xc0165695u && origin != 0xc01656d3u)
        return;
    if (!g_pending_armed)
        return;
    if (origin != 0xc0165695u && origin != 0xc016567bu)
        return;
    g_pending_armed = 0u;
    if (!(fpl_probe_capture[2] & 1u) && valid_dram_ptr(g_pending_cpu, 64u)) {
        fw_dcache_clean_inv();
        probe_copy_bytes_to_words(&fpl_probe_capture[21], g_pending_cpu, 16u);
        if (valid_dram_ptr(g_pending_cpu + 0x2a2000u, 64u))
            probe_copy_bytes_to_words(&fpl_probe_capture[37], g_pending_cpu + 0x2a2000u, 16u);
        fpl_probe_capture[2] |= 1u;
    }
#else
    (void)origin;
    (void)status;
#endif
}

static void cb_resize(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
static void cb_transfer(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }

#ifndef FPL_HDR_PROBE_ONLY
static void run_encoder_gainmap(uint32_t yuv_cpu, uint32_t total_w, uint32_t total_h,
                                uint32_t crop_x, uint32_t crop_y,
                                uint32_t crop_w, uint32_t crop_h, uint32_t is_isp_scaled)
{
    fw_dcache_clean_inv();
    struct encoder_job ej = {
        .yuv = (const uint8_t *)to_cached_dram((void *)(uintptr_t)yuv_cpu),
        .gm_jpg_out = (uint8_t *)to_cached_dram(g_gm_jpg_buf),
        .total_w = total_w,
        .total_h = total_h,
        .crop_x = crop_x,
        .crop_y = crop_y,
        .crop_w = crop_w,
        .crop_h = crop_h,
        .is_isp_scaled = is_isp_scaled,
    };
    uint32_t ok = fpl_hdr_call_preserving_vfp(to_cached_fn(vfp_build_gainmap), &ej);
    free_work_buf();
    g_hdr_active = 0u;
    if (ok) {
        g_hdr_ready = 1u;
#ifdef FPL_HDR_TELEMETRY
        fpl_plugin_diag[24] = g_hdr_us;
        fpl_plugin_diag[25] = g_sdr_us;
        fpl_plugin_diag[26] = g_fin_us;
        fpl_plugin_diag[27] = g_enc_us;
        fpl_plugin_diag[28] = (uint32_t)g_gm_jpg_len;
        fpl_plugin_diag[29] = g_gain_max_milli_ev;
#endif
    }
}
#endif

static void cb_encoder(uint32_t r4_obj, uint32_t r0_status, uint32_t native_stack)
{
    (void)native_stack;
    fpl_plugin_diag[9]++;
    if (g_stopping || r0_status != 0u || !valid_ram_ptr(r4_obj, 0x28u)) {
        return;
    }

    const volatile uint32_t *jpeg_obj = (const volatile uint32_t *)(uintptr_t)r4_obj;
    uint32_t img_desc_addr = jpeg_obj[0];
    if (!valid_ram_ptr(img_desc_addr, 0x24u)) {
        return;
    }

    const volatile uint32_t *img_desc = (const volatile uint32_t *)(uintptr_t)img_desc_addr;
    uint32_t total_w = img_desc[0];
    uint32_t total_h = img_desc[1];
    uint32_t crop_x  = img_desc[2];
    uint32_t crop_y  = img_desc[3];
    uint32_t crop_w  = img_desc[4];
    uint32_t crop_h  = img_desc[5];
#ifdef FPL_HDR_PHOTO_ZOOM
    const enum photo_encoder_result photo_result =
        photo_encoder(native_stack, total_w, total_h, crop_x, crop_y, crop_w, crop_h);
    if (photo_result != PHOTO_ENCODER_ACCEPTED) {
        if (photo_result == PHOTO_ENCODER_REJECTED) {
            fpl_plugin_diag[2] |= 0x80000000u;
            reset_shot_state(); /* Native JPEG and its already applied crop survive. */
        }
        return;
    }
    if (!g_photo_plan.build_gainmap) {
        /* The stock codec and file writer remain untouched. Do not even
         * resolve its YUV allocation or enter the HDR workspace path. */
        fpl_plugin_diag[16] = total_w | total_h << 16;
        fpl_plugin_diag[17] = crop_w | crop_h << 16;
        return;
    }
#endif
    uint32_t jpeg_buf = jpeg_obj[3];
    uint32_t yuv_handle = img_desc[7];
    uint32_t yuv_cpu = yuv_handle ? fw_jpeg_handle_addr(yuv_handle) : 0u;
    (void)crop_x;
    (void)crop_y;

    fpl_plugin_diag[16] = total_w | (total_h << 16);
    fpl_plugin_diag[17] = crop_w | (crop_h << 16);
    fpl_plugin_diag[18] = yuv_cpu;
    fpl_plugin_diag[19] = jpeg_buf;

    probe_log(7u, total_w | (total_h << 16), crop_w | (crop_h << 16), yuv_cpu, jpeg_buf);

#ifdef FPL_HDR_PROBE_ONLY
    if (total_w >= 4000u && !(fpl_probe_capture[2] & 8u)) {
        for (unsigned i = 0u; i < 8u; ++i)
            fpl_probe_capture[133u + i] = img_desc[i];
        if (valid_dram_ptr(yuv_cpu, 4096u)) {
            fw_dcache_clean_inv();
            uint32_t off = (total_h / 2u) * total_w * 2u + total_w;
            if (total_w > 12000u || total_h > 9000u || !valid_dram_ptr(yuv_cpu + off, 64u))
                off = 0u;
            probe_copy_bytes_to_words(&fpl_probe_capture[141], (yuv_cpu + off) & ~3u, 16u);
        }
        fpl_probe_capture[2] |= 8u;
    }
#else
    if (g_hdr_active && !g_hdr_ready && g_work_buf && g_gm_jpg_buf &&
        valid_dram_ptr(yuv_cpu, 64u) && total_w >= 160u && total_h >= 120u) {
#ifdef FPL_HDR_QUALITY_MODES
        if ((native_stack & 3u) || !valid_ram_ptr(native_stack, 84u)) {
            return;
        }
        const volatile uint32_t *stack = (const volatile uint32_t *)(uintptr_t)native_stack;
        const volatile uint32_t *registry = (const volatile uint32_t *)(uintptr_t)g_shot_registry;
        const uint32_t encoded_bytes = stack[1];
        const uint32_t manager = stack[15];
        /* The stock manager calls the encoder from this one verified site.
         * The caller's saved r4 and lr follow the 60-byte encoder stack. */
        if (!registry || !g_hires_active || total_w != g_full_w || total_h != g_full_h ||
            encoded_bytes <= 2u || !valid_dram_ptr(jpeg_buf, encoded_bytes) ||
            stack[20] != 0xc0424af8u || !manager ||
            (manager != registry[0] && manager != registry[1])) {
            return;
        }
        g_expected_jpeg_bytes = encoded_bytes;
#endif
        if (g_hires_active && total_w == g_full_w && total_h == g_full_h) {
            g_expected_jpeg_buf = jpeg_buf;
            uint32_t hw_w = g_hires_w;
            uint32_t hw_h = g_hires_h;
            uint32_t yuv_need = hw_w * hw_h * 2u;
            free_yuv_buf();
            static const uint32_t cls[4] = {9u, 11u, 10u, 0u};
            void *yb = NULL;
            for (unsigned i = 0u; i < 4u && !yb; ++i)
                yb = fw_alloc_class(g_yuv_desc, cls[i], yuv_need);
            if (!yb) {
                reset_shot_state();
                return;
            }
            g_yuv_buf = (uint8_t *)yb;
            g_yuv_bytes = yuv_need;
#ifdef FPL_HDR_GEOMETRY_DIAG
            struct fpl_hdr_output output;
            if (!valid_dram_ptr(yuv_cpu, total_w * total_h * 2u) ||
                !geometry_prepare_gain(jpeg_buf, total_w, total_h, hw_w, hw_h,
                                       crop_x, crop_y, crop_w, crop_h, &output)) {
                reset_shot_state();
                return;
            }
#endif

#ifdef FPL_HDR_TELEMETRY
            uint32_t t0 = fw_micros();
#endif
            fw_dcache_clean_inv();
            int res_rc = fw_hw_resize_yuv422(yuv_cpu, total_w, total_h,
                                             (uint32_t)(uintptr_t)g_yuv_buf, hw_w, hw_h);
#ifdef FPL_HDR_TELEMETRY
            uint32_t t1 = fw_micros();
#endif
            if (res_rc != 0) {
                reset_shot_state();
                return;
            }

            fw_dcache_clean_inv();
#ifdef FPL_HDR_GEOMETRY_DIAG
            if (!fpl_hdr_crop_grids(&output, to_cached_dram(g_work_buf),
                                    to_cached_dram(g_yuv_buf), g_work_bytes / 2u)) {
                reset_shot_state();
                return;
            }
            hw_w = output.map_w;
            hw_h = output.map_h;
            g_geometry_shot.map_w = hw_w;
            g_geometry_shot.map_h = hw_h;
#endif
            struct hires_yuyv_job hj = {
                .hdr_u16 = (uint16_t *)to_cached_dram(g_work_buf),
                .yuv_inout = (uint8_t *)to_cached_dram(g_yuv_buf),
                .gm_w = hw_w,
                .gm_h = hw_h,
                .white_sub = g_hires_white_sub,
#ifdef FPL_HDR_QUALITY_MODES
                .strength = g_shot_strength,
#endif
            };
#if defined(FPL_HDR_GEOMETRY_DIAG) && defined(FPL_HDR_TELEMETRY)
            if (g_geometry_claimed && g_geometry_shot.jpeg_id == jpeg_buf)
                g_geometry_shot.sequence[FPL_GEOMETRY_GAIN] = ++g_geometry_sequence;
#endif
            const uint32_t gain_rc = fpl_hdr_call_preserving_vfp(to_cached_fn(vfp_build_hires_yuyv), &hj);
            if (!gain_rc) {
                reset_shot_state();
                return;
            }
#ifdef FPL_HDR_TELEMETRY
            uint32_t t2 = fw_micros();
#endif
            free_work_buf();
            g_hires_active = 0u;
            g_hdr_active = 0u;

            uint8_t ch = *(const volatile uint8_t *)(uintptr_t)(r4_obj + 0x25u);
            if (ch > 3u) ch = 0u;
            fw_dcache_clean_inv();
            int jpg_rc = fw_hw_jpeg_encode_yuv422((uint32_t)(uintptr_t)g_yuv_buf, hw_w, hw_h,
                                                  (uint32_t)(uintptr_t)g_gm_jpg_buf,
                                                  (uint32_t)g_gm_jpg_cap, 90u, ch,
                                                  &g_gm_jpg_len);
#ifdef FPL_HDR_TELEMETRY
            uint32_t t3 = fw_micros();
#endif
            free_yuv_buf();

#ifdef FPL_HDR_TELEMETRY
            g_sdr_us = t1 - t0;
            g_fin_us = t2 - t1;
            g_enc_us = t3 - t2;
            fpl_plugin_diag[24] = g_hdr_us;
            fpl_plugin_diag[25] = g_sdr_us;
            fpl_plugin_diag[26] = g_fin_us;
            fpl_plugin_diag[27] = g_enc_us;
#endif
            if (jpg_rc == 0 && g_gm_jpg_len >= 64u) {
                g_hdr_ready = 1u;
#ifdef FPL_HDR_TELEMETRY
                fpl_plugin_diag[28] = (uint32_t)g_gm_jpg_len;
                fpl_plugin_diag[29] = g_gain_max_milli_ev;
#endif
            }
        } else if (total_w == g_full_w && total_h == g_full_h) {
            g_expected_jpeg_buf = jpeg_buf;
            if (total_w > 1280u)
                return; /* Wait for ISP hardware-resized 640x480 preview buffer */
            run_encoder_gainmap(yuv_cpu, total_w, total_h, 0u, 0u, total_w, total_h, 0u);
        } else if (!g_hires_active && total_w >= 320u && total_h >= 240u && total_w < g_full_w &&
                   crop_w >= 160u && crop_h >= 120u &&
                   crop_x + crop_w <= total_w && crop_y + crop_h <= total_h &&
                   valid_dram_ptr(yuv_cpu, total_w * total_h * 2u)) {
            run_encoder_gainmap(yuv_cpu, total_w, total_h, crop_x, crop_y, crop_w, crop_h, 1u);
        }
    }
#endif
}

static void cb_index(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
}

#ifdef FPL_HDR_GEOMETRY_DIAG
static uint32_t stock_jpeg_target(uint32_t w, uint32_t h, unsigned divisor)
{
    const uint32_t request[7] = {w, h, 0u, 0u, divisor, 0u, 0u};
    return ((uint32_t (*)(const uint32_t *))(uintptr_t)0xc02de848u)(request);
}

static void cb_jpeg_quality(uint32_t object, uint32_t native_stack, uint32_t unused)
{
    (void)unused;
    if (g_stopping || !g_hdr_active || !g_hires_active || g_hdr_ready ||
        g_shot_jpeg_quality == FPL_HDR_JPEG_FINE || (object & 3u) || (native_stack & 3u) ||
        !valid_ram_ptr(object, 0x28u) || !valid_ram_ptr(native_stack, 84u))
        return;
    const unsigned divisor = fpl_hdr_jpeg_divisor(g_shot_jpeg_quality);
    volatile uint32_t *stack = (volatile uint32_t *)(uintptr_t)native_stack;
    const volatile uint32_t *registry = (const volatile uint32_t *)(uintptr_t)g_shot_registry;
    if (!divisor || !registry || stack[20] != 0xc0424af8u || !stack[15] ||
        (stack[15] != registry[0] && stack[15] != registry[1]))
        return;

    const volatile uint32_t *jpeg = (const volatile uint32_t *)(uintptr_t)object;
    const uint32_t descriptor = jpeg[0];
    if ((descriptor & 3u) || !valid_ram_ptr(descriptor, 0x24u))
        return;
    const volatile uint32_t *image = (const volatile uint32_t *)(uintptr_t)descriptor;
    const uint32_t w = image[4], h = image[5];
    struct fpl_hdr_output output;
    if (image[0] != g_full_w || image[1] != g_full_h ||
        !fpl_hdr_plan_output(&output, g_full_w, g_full_h, image[2], image[3], w, h))
        return;
    /* The stock constructor used Fine to allocate the file buffer. Set only
     * the smaller target in this encoder invocation's local parameter block. */
    const uint32_t fine = stack[11];
    const unsigned fine_divisor = fpl_hdr_jpeg_divisor(FPL_HDR_JPEG_FINE);
    if (!fine || (fine != stock_jpeg_target(w, h, fine_divisor) &&
                  fine != stock_jpeg_target(g_full_w, g_full_h, fine_divisor)))
        return;
    const uint32_t target = stock_jpeg_target(w, h, divisor);
    if (target && target < fine) {
        stack[11] = target;
#ifdef FPL_HDR_PHOTO_ZOOM
        if (g_photo_flow.bayer && g_photo.frame == g_shot_frame)
            (void)fpl_photo_flow_quality_verified(&g_photo_flow, g_photo_flow.exposure,
                                                   g_shot_jpeg_quality);
#endif
#ifdef FPL_HDR_TELEMETRY
        if (g_geometry_claimed && g_geometry_shot.frame == g_shot_frame)
            g_geometry_shot.jpeg_target_bytes = target;
#endif
    }

}
#endif

static int cb_scope(uint32_t a, uint32_t b, uint32_t lr, uint32_t sp_ptr)
{
    (void)a; (void)b; (void)lr; (void)sp_ptr;
    fpl_plugin_diag[3]++;
#ifdef FPL_HDR_PHOTO_ZOOM
    photo_scope(a, b, lr);
    atomic_store_explicit(&g_wait_admit, 1u, memory_order_release);
    return 1;
#else
    probe_log(1u, a, b, lr, 0u);
#if (defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY))
    uint32_t frame = fpl_hdr_frame_at_scope(lr, b);
    if (!valid_ram_ptr(frame, 0x13cu) || (a & 3u) || !valid_ram_ptr(a, 8u) ||
        ((const volatile uint32_t *)(uintptr_t)frame)[FRAME_REGISTRY_WORD] != a)
        frame = 0;
    atomic_store_explicit(&g_scope_task, frame ? capture_task() : 0u, memory_order_relaxed);
    atomic_store_explicit(&g_scope_frame, frame, memory_order_release);
#endif
    atomic_store_explicit(&g_wait_admit, 1u, memory_order_release);
    return 1;
#endif
}

static void cb_still(uint32_t a, uint32_t b, uint32_t lr, uint32_t r4)
{
    (void)a; (void)b; (void)lr; (void)r4;
    fpl_plugin_diag[4]++;
    probe_log(2u, a, b, lr, r4);
#ifdef FPL_HDR_PHOTO_ZOOM
    const uint32_t selected_frame = atomic_load_explicit(&g_scope_frame, memory_order_acquire);
    const uint32_t observed_task = capture_task();
    const unsigned rejected = g_photo_flow.finished ? 2u : g_photo_flow.processing ? 3u :
                              selected_frame != g_photo.frame ? 4u :
                              !observed_task ? 8u : 0u;
    /* Scope registration may run on a different native task. Bind the
     * processing worker only after validating this same frame/RAW/file plan. */
    if (rejected) {
        return;
    }
#endif
    reset_shot_state();
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
    const uint32_t frame = atomic_load_explicit(&g_scope_frame, memory_order_acquire);
#ifdef FPL_HDR_PHOTO_ZOOM
    const uint32_t task = observed_task;
#else
    const uint32_t task = atomic_load_explicit(&g_scope_task, memory_order_relaxed);
#endif
    atomic_store_explicit(&g_scope_frame, 0u, memory_order_release);
    if (frame && task && task == capture_task()) {
        const uint32_t registry = ((const volatile uint32_t *)(uintptr_t)frame)[FRAME_REGISTRY_WORD];
        if (!(registry & 3u) && valid_ram_ptr(registry, 8u)) {
            g_shot_frame = frame;
            g_shot_registry = registry;
        }
    }
    const uint32_t quality = g_shot_frame ?
        ((const volatile uint32_t *)(uintptr_t)g_shot_frame)[FRAME_QUALITY_WORD] : FPL_HDR_QUALITY_UNKNOWN;
    g_shot_factory = quality;
#ifdef FPL_HDR_PHOTO_ZOOM
    const struct fpl_photo_owner_identity expected = {
        g_photo.frame, g_photo.registry, g_photo.raw, g_photo_flow.factory_quality,
    };
    const struct fpl_photo_owner_identity current = {
        g_shot_frame, g_shot_registry,
        g_shot_frame ? ((const volatile uint32_t *)(uintptr_t)g_shot_frame)[FRAME_RAW_WORD] &
                       0x7fffffffu : 0u,
        quality,
    };
    if (!fpl_photo_processing_identity_matches(&expected, &current, task)) {
        fpl_plugin_diag[2] = 0x50480006u;
        photo_abandon();
        return;
    }
    if (!fpl_photo_flow_process(&g_photo_flow, g_photo_flow.exposure)) {
        fpl_plugin_diag[2] = 0x50480007u;
        return;
    }
    g_photo.task = task;
    atomic_store_explicit(&g_scope_task, task, memory_order_relaxed);
    /* Both constructor layouts retain the same source/frame identity.
     * Read scalars only: no native call or waiting in the capture callback. */
    uint32_t source = 0u, table = 0u, outputs = 0u, width = 0u, height = 0u;
    if (!(a & 3u) && valid_ram_ptr(a, 0x80u)) {
        const volatile uint32_t *job = (const volatile uint32_t *)(uintptr_t)a;
        source = job[0]; table = job[0x7cu / 4u]; outputs = job[0x6cu / 4u];
        width = job[0x14u / 4u]; height = job[0x18u / 4u];
    }
    (void)fpl_photo_bayer_output_bind(&g_photo_bayer_outputs,
        g_photo_flow.ticket, g_photo.frame, g_photo.raw, task,
        lr, source, table, outputs, width, height);
    const enum fpl_hdr_capture_mode mode = g_photo_flow.selection.mode;
    g_shot_strength = g_photo_flow.selection.strength;
    g_shot_jpeg_quality = g_photo_flow.selection.hdr_quality;
#else
    const enum fpl_hdr_capture_mode mode = fpl_hdr_shared_selection_get(g_shared_quality, quality);
    g_shot_strength = g_shared_strength ?
        atomic_load_explicit(g_shared_strength, memory_order_acquire) : FPL_HDR_STRENGTH_MILD;
    g_shot_jpeg_quality = g_shared_jpeg_quality ?
        atomic_load_explicit(g_shared_jpeg_quality, memory_order_acquire) : FPL_HDR_JPEG_FINE;
#endif
    fpl_plugin_diag[2] = FPL_HDR_QUALITY_DIAG_TAG | ((quality & 0xffu) << 8) | (uint32_t)mode;
    atomic_store_explicit(&g_shot_quality, mode, memory_order_release);
#endif
}

static void cb_still_result(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    (void)a; (void)b; (void)c; (void)d;
}

#ifndef FPL_HDR_PROBE_ONLY
static int is_jpg_filename(const char *path)
{
    if (!path) return 0;
    size_t len = 0;
    while (len < 256u && path[len]) len++;
    if (len < 4u) return 0;
    char c0 = path[len - 4u], c1 = path[len - 3u], c2 = path[len - 2u], c3 = path[len - 1u];
    if (c0 != '.') return 0;
    if ((c1 == 'J' || c1 == 'j') && (c2 == 'P' || c2 == 'p') && (c3 == 'G' || c3 == 'g'))
        return 1;
    return 0;
}
#endif

static uint64_t original_writer(uint32_t save_obj, uint32_t arg1, uint32_t caller, bool hdr_muxed)
{
#ifdef FPL_HDR_PHOTO_ZOOM
    bool matching = false;
    const uint32_t ticket = g_photo_flow.ticket;
    if (!g_photo_flow.finished && valid_ram_ptr(save_obj, 4u)) {
        const uint32_t name = *(const volatile uint32_t *)(uintptr_t)save_obj;
        if (valid_ram_ptr(name, 256u) && is_jpg_filename((const char *)(uintptr_t)name) &&
            fpl_hdr_frame_at_jpeg_writer(caller, name) == g_photo.frame)
            matching = true;
    }
#else
    (void)caller; (void)hdr_muxed;
#endif
    const uint64_t result = fpl_hdr_writer_original(save_obj, arg1);
#ifdef FPL_HDR_PHOTO_ZOOM
    if (matching && ticket == g_photo_flow.ticket) {
        if (g_photo_flow.bayer)
            atomic_store_explicit(&g_shared_zoom->completed, ticket, memory_order_release);
        else
            photo_abandon();
        (void)fpl_photo_flow_finish(&g_photo_flow, g_photo_flow.exposure, hdr_muxed);
    }
#endif
    return result;
}

static uint64_t cb_writer(uint32_t save_obj, uint32_t arg1, uint32_t caller)
{
    (void)caller;
    fpl_plugin_diag[10]++;
    if (g_stopping || !valid_ram_ptr(save_obj, 0x90u))
        return original_writer(save_obj, arg1, caller, false);
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
    if (!captured_hdr_enabled())
        return original_writer(save_obj, arg1, caller, false);
#endif

    uint32_t fname_addr = *(const volatile uint32_t *)(uintptr_t)save_obj;
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
    const uint32_t frame = fpl_hdr_frame_at_jpeg_writer(caller, fname_addr);
    if (!frame || frame != g_shot_frame || !g_hdr_ready)
        return original_writer(save_obj, arg1, caller, false);
    const volatile uint32_t *saved = (const volatile uint32_t *)(uintptr_t)frame;
    if (saved[FRAME_REGISTRY_WORD] != g_shot_registry || saved[FRAME_QUALITY_WORD] != g_shot_factory)
        return original_writer(save_obj, arg1, caller, false);
#endif
    const char *fname = valid_ram_ptr(fname_addr, 4u) ? (const char *)(uintptr_t)fname_addr : NULL;
    struct sg_node *volatile *sg_head_ptr = (struct sg_node *volatile *)(uintptr_t)(save_obj + 0x8cu);
    struct sg_node *orig_head = *sg_head_ptr;

    uint32_t node_cnt = 0u, total_bytes = 0u, head_magic = 0u;
    struct sg_node *nodes_in[8];
    for (struct sg_node *n = orig_head;
         n && valid_ram_ptr((uint32_t)(uintptr_t)n, sizeof(*n)) && node_cnt < 8u;
         n = n->next) {
        if (n->len > 0u) {
            if (node_cnt == 0u && valid_dram_ptr((uint32_t)(uintptr_t)n->data, 4u)) {
                const uint8_t *p = (const uint8_t *)n->data;
                head_magic = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                             ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
            }
            nodes_in[node_cnt++] = n;
            total_bytes += n->len;
        }
    }
    fpl_plugin_diag[20] = node_cnt;
    fpl_plugin_diag[21] = total_bytes;
    fpl_plugin_diag[22] = head_magic;
    uint32_t tail = 0u;
    if (fname) {
        size_t fl = 0;
        while (fl < 256u && fname[fl]) fl++;
        for (size_t k = (fl >= 4u ? fl - 4u : 0u); k < fl; ++k)
            tail = (tail << 8) | (uint8_t)fname[k];
        fpl_plugin_diag[23] = tail;
    }
    probe_log(8u, node_cnt, total_bytes, head_magic, tail);

#ifdef FPL_HDR_PROBE_ONLY
    if (!(fpl_probe_capture[2] & 0x10u) && (head_magic & 0xffffu) == 0xd8ffu &&
        total_bytes > 1000000u) {
        fw_dcache_clean_inv();
        fpl_probe_capture[157] = node_cnt;
        for (unsigned i = 0u; i < 8u; ++i) {
            if (i < node_cnt) {
                fpl_probe_capture[158u + i] = nodes_in[i]->len;
                fpl_probe_capture[166u + i] = (uint32_t)(uintptr_t)nodes_in[i]->data;
            } else {
                fpl_probe_capture[158u + i] = 0u;
                fpl_probe_capture[166u + i] = 0u;
            }
        }
        for (unsigned k = 0u; k < 5u; ++k) {
            if (k < node_cnt && nodes_in[k]->len >= 16u) {
                probe_copy_bytes_to_words(&fpl_probe_capture[174u + k * 4u],
                                          (uint32_t)(uintptr_t)nodes_in[k]->data, 4u);
            } else {
                for (unsigned j = 0u; j < 4u; ++j)
                    fpl_probe_capture[174u + k * 4u + j] = 0u;
            }
        }
        if (node_cnt >= 1u && nodes_in[0]->len >= 16u) {
            uint32_t n0_tail = (uint32_t)(uintptr_t)nodes_in[0]->data + nodes_in[0]->len - 16u;
            probe_copy_bytes_to_words(&fpl_probe_capture[194], n0_tail, 4u);
        }
        if (node_cnt >= 1u && nodes_in[node_cnt - 1u]->len >= 16u) {
            struct sg_node *last = nodes_in[node_cnt - 1u];
            uint32_t last_tail = (uint32_t)(uintptr_t)last->data + last->len - 16u;
            probe_copy_bytes_to_words(&fpl_probe_capture[198], last_tail, 4u);
        }
        fpl_probe_capture[2] |= 0x10u;
    }
#else
#ifdef FPL_HDR_QUALITY_MODES
    if (!node_cnt || !fpl_hdr_jpeg_segment_matches(g_expected_jpeg_buf, g_expected_jpeg_bytes,
            (uint32_t)(uintptr_t)nodes_in[node_cnt - 1u]->data, nodes_in[node_cnt - 1u]->len))
        return original_writer(save_obj, arg1, caller, false);
#endif
    if (g_hdr_ready && g_gm_jpg_len >= 64u && is_jpg_filename(fname) &&
        node_cnt >= 1u && node_cnt <= 8u && (head_magic & 0xffffu) == 0xd8ffu
#ifndef FPL_HDR_QUALITY_MODES
        && total_bytes > 1000000u
#endif
        ) {
        struct sg_node *last = nodes_in[node_cnt - 1u];
        uint32_t last_addr = (uint32_t)(uintptr_t)last->data;
        if (last->len >= 2u && valid_ram_ptr(last_addr, last->len)) {
            fw_dcache_clean_inv();
            const uint8_t *lp = (const uint8_t *)last->data;
            if (lp[last->len - 2u] == 0xffu && lp[last->len - 1u] == 0xd9u) {
                uint32_t insert_idx = 0u;
                size_t prefix_len = 0u;
                for (uint32_t k = 0u; k < node_cnt; ++k) {
                    const uint8_t *kp = (const uint8_t *)nodes_in[k]->data;
                    uint32_t kaddr = (uint32_t)(uintptr_t)kp;
                    if (k >= 1u && nodes_in[k]->len >= 2u && valid_ram_ptr(kaddr, 2u) &&
                        kp[0] == 0xffu &&
                        (kp[1] == 0xdbu || kp[1] == 0xc0u || kp[1] == 0xc4u)) {
                        insert_idx = k;
                        break;
                    }
                    prefix_len += nodes_in[k]->len;
                }

                struct sg_node spliced[12];
                uint32_t out_n = 0u;
                if (insert_idx > 0u) {
                    struct mux_job mj = {total_bytes, prefix_len, g_gm_jpg_len};
                    if (fpl_hdr_call_preserving_vfp(vfp_build_mux_meta, &mj)) {
                        for (uint32_t k = 0u; k < insert_idx && out_n < 8u; ++k)
                            spliced[out_n++] = (struct sg_node){NULL, nodes_in[k]->data, nodes_in[k]->len};
                        spliced[out_n++] = (struct sg_node){NULL, g_mux_scratch.primary_meta,
                                                            (uint32_t)g_mux_scratch.primary_meta_len};
                        for (uint32_t k = insert_idx; k < node_cnt && out_n < 10u; ++k)
                            spliced[out_n++] = (struct sg_node){NULL, nodes_in[k]->data, nodes_in[k]->len};
                        spliced[out_n++] = (struct sg_node){NULL, g_mux_scratch.gm_meta,
                                                            (uint32_t)g_mux_scratch.gm_meta_len};
                        spliced[out_n++] = (struct sg_node){NULL, g_gm_jpg_buf + 2u,
                                                            (uint32_t)(g_gm_jpg_len - 2u)};
                    }
                } else {
                    const uint8_t *n0_data = (const uint8_t *)nodes_in[0]->data;
                    uint32_t n0_len = nodes_in[0]->len;
                    size_t split_off = uhdr_mux_find_insert_offset(n0_data, n0_len);
                    struct mux_job mj = {total_bytes, split_off, g_gm_jpg_len};
                    if (split_off >= 2u && split_off <= n0_len &&
                        fpl_hdr_call_preserving_vfp(vfp_build_mux_meta, &mj)) {
                        if (split_off == n0_len) {
                            spliced[out_n++] = (struct sg_node){NULL, n0_data, n0_len};
                            spliced[out_n++] = (struct sg_node){NULL, g_mux_scratch.primary_meta,
                                                                (uint32_t)g_mux_scratch.primary_meta_len};
                        } else {
                            spliced[out_n++] = (struct sg_node){NULL, n0_data, (uint32_t)split_off};
                            spliced[out_n++] = (struct sg_node){NULL, g_mux_scratch.primary_meta,
                                                                (uint32_t)g_mux_scratch.primary_meta_len};
                            spliced[out_n++] = (struct sg_node){NULL, n0_data + split_off,
                                                                n0_len - (uint32_t)split_off};
                        }
                        for (uint32_t k = 1u; k < node_cnt && out_n < 10u; ++k)
                            spliced[out_n++] = (struct sg_node){NULL, nodes_in[k]->data, nodes_in[k]->len};
                        spliced[out_n++] = (struct sg_node){NULL, g_mux_scratch.gm_meta,
                                                            (uint32_t)g_mux_scratch.gm_meta_len};
                        spliced[out_n++] = (struct sg_node){NULL, g_gm_jpg_buf + 2u,
                                                            (uint32_t)(g_gm_jpg_len - 2u)};
                    }
                }

                if (out_n > 0u && out_n <= 12u) {
                    for (uint32_t k = 0u; k + 1u < out_n; ++k)
                        spliced[k].next = &spliced[k + 1u];
                    spliced[out_n - 1u].next = NULL;

#if defined(FPL_HDR_GEOMETRY_DIAG) && defined(FPL_HDR_TELEMETRY)
                    uint32_t geometry_file_number = geometry_jpeg_number(fname);
#endif
                    *sg_head_ptr = &spliced[0];
                    fw_dcache_clean_inv();
                    uint64_t res = original_writer(save_obj, arg1, caller, true);
                    *sg_head_ptr = orig_head;
#if defined(FPL_HDR_GEOMETRY_DIAG) && defined(FPL_HDR_TELEMETRY)
                    geometry_jpeg_saved(geometry_file_number);
#endif
                    fpl_plugin_diag[11]++;
                    reset_shot_state();
                    return res;
                }
            }
        }
    }
    if (!g_hdr_ready && g_hdr_active && is_jpg_filename(fname))
        reset_shot_state();
#endif
    return original_writer(save_obj, arg1, caller, false);
}

static int cb_wait_admission(void)
{
    return !g_stopping && atomic_load_explicit(&g_wait_admit, memory_order_acquire) != 0u;
}

static void cb_bayer_submit(uint32_t req, uint32_t u1, uint32_t u2)
{
    (void)u1; (void)u2;
    fpl_plugin_diag[5]++;
#ifdef FPL_HDR_PHOTO_ZOOM
    if (!photo_bayer(req))
        return;
#endif
    probe_log(3u, req, 0u, 0u, 0u);
#ifdef FPL_HDR_PROBE_ONLY
    if (!g_stopping && !(fpl_probe_capture[2] & 4u) && valid_ram_ptr(req, 144u)) {
        const volatile uint32_t *r = (const volatile uint32_t *)(uintptr_t)req;
        for (unsigned i = 0u; i < 36u; ++i)
            fpl_probe_capture[81u + i] = r[i];
        uint32_t raw_cpu = 0x40000000u + ((r[0] & 0x3fffffffu) << 2);
        uint32_t sample_addr = valid_dram_ptr(raw_cpu + 0x00100000u, 64u)
                               ? (raw_cpu + 0x00100000u) : raw_cpu;
        if (valid_dram_ptr(sample_addr, 64u)) {
            fw_dcache_clean_inv();
            probe_copy_bytes_to_words(&fpl_probe_capture[117], sample_addr, 16u);
        }
        fpl_probe_capture[2] |= 4u;
    }
#else
#ifdef FPL_HDR_QUALITY_MODES
    if (!captured_hdr_enabled() || g_hdr_active || g_hdr_ready)
        return;
#endif
    if (!g_stopping && g_gm_jpg_buf && valid_ram_ptr(req, 144u)) {
        const volatile uint32_t *r = (const volatile uint32_t *)(uintptr_t)req;
        uint32_t raw_cpu = 0x40000000u + ((r[0] & 0x3fffffffu) << 2);
        uint32_t out_w = r[11] & 0xffffu;
        uint32_t out_h = r[11] >> 16;
        uint32_t raw_w = r[12] & 0xffffu;
        uint32_t raw_h = r[12] >> 16;
        uint32_t raw_fmt = r[33];
#ifdef FPL_HDR_QUALITY_MODES
        const volatile uint32_t *owner = (const volatile uint32_t *)(uintptr_t)g_shot_frame;
        const uint32_t source = owner ? owner[FRAME_RAW_WORD] : 0u;
        if (!fpl_hdr_still_size(out_w, out_h) || !valid_dram_ptr(raw_cpu, 1u) ||
            (source != raw_cpu && source != raw_cpu + 0x80000000u))
            return;
#ifndef FPL_HDR_GEOMETRY_DIAG
        if (out_w != 9520u)
            return;
#endif
#endif
        if (out_w >= 160u && out_h >= 120u && raw_w >= out_w && raw_h >= out_h && raw_fmt <= 2u) {
            uint32_t stride = (raw_fmt == 1u) ? ((raw_w * 7u) >> 2)
                            : (raw_fmt == 0u ? ((raw_w * 3u) >> 1) : (raw_w << 1));
            if (raw_h <= 0x40000000u / stride && valid_dram_ptr(raw_cpu, stride * raw_h)) {
                free_work_buf();
                free_yuv_buf();
                g_hires_active = 0u;

                uint32_t ox = ((raw_w - out_w) / 2u) & ~3u;
                uint32_t oy = ((raw_h - out_h) / 2u) & ~1u;
                g_full_w = out_w;
                g_full_h = out_h;
                fpl_plugin_diag[12] = raw_cpu;
                fpl_plugin_diag[13] = out_w | (out_h << 16);
                fpl_plugin_diag[14] = raw_w | (raw_fmt << 16);
                fpl_plugin_diag[15] = raw_h;

                /* The v4 capture path sizes the sampling grid from the actual canvas. */
                static const uint32_t cls[4] = {9u, 11u, 10u, 0u};
                void *wb = NULL;
                uint32_t hw_w = 0u, hw_h = 0u;
#ifdef FPL_HDR_GEOMETRY_DIAG
                if (fpl_hdr_still_size(out_w, out_h)) {
#else
                if (out_w >= 1920u && out_h >= 1024u) {
#endif
#ifdef FPL_HDR_QUALITY_MODES
                    fpl_hdr_still_map_size(out_w, out_h, &hw_w, &hw_h);
#else
                    hw_w = (out_w >= 4800u) ? ((out_w / 4u + 8u) & ~15u) : ((out_w / 2u + 8u) & ~15u);
                    hw_h = (out_w >= 4800u) ? ((out_h / 4u + 4u) & ~7u)  : ((out_h / 2u + 4u) & ~7u);
#endif
                    size_t need_hi = ((size_t)hw_w * (size_t)hw_h * 2u + 63u) & ~(size_t)63u;
                    for (unsigned i = 0u; i < 4u && !wb; ++i)
                        wb = fw_alloc_class(g_work_desc, cls[i], (uint32_t)need_hi);
                    if (wb) {
                        g_work_buf = (uint8_t *)wb;
                        g_work_bytes = (uint32_t)need_hi;
                        g_hires_w = hw_w;
                        g_hires_h = hw_h;
                        g_hires_white_sub = (raw_fmt == 0u) ? (4095u - 128u) : (16383u - 512u);
                        g_hires_active = 1u;
                        g_hdr_active = 1u;
#ifndef FPL_HDR_PHOTO_ZOOM
                        fpl_plugin_diag[30] = (uint32_t)(uintptr_t)g_work_buf;
#endif
                        fpl_plugin_diag[31] = g_work_bytes;

#ifdef FPL_HDR_TELEMETRY
                        uint32_t t0 = fw_micros();
#endif
                        fw_dcache_clean_inv();
                        struct hires_bayer_job hbj = {
                            .raw = (const uint8_t *)to_cached_dram((void *)(uintptr_t)raw_cpu),
                            .hdr_u16 = (uint16_t *)to_cached_dram(g_work_buf),
                            .gm_w = hw_w,
                            .gm_h = hw_h,
                            .raw_w = raw_w,
                            .raw_h = raw_h,
                            .out_w = out_w,
                            .out_h = out_h,
                            .ox = ox,
                            .oy = oy,
                            .raw_fmt = raw_fmt,
                        };
#ifdef FPL_HDR_GEOMETRY_DIAG
                        geometry_at_bayer(raw_cpu, raw_w, raw_h);
                        g_bayer_job = hbj;
                        g_bayer_pending = g_geometry_claimed;
#else
                        fpl_hdr_call_preserving_vfp(to_cached_fn(vfp_read_bayer_hires), &hbj);
                        g_hdr_us = fw_micros() - t0;
                        fpl_plugin_diag[24] = g_hdr_us;
#endif
#ifdef FPL_HDR_TELEMETRY
                        (void)t0;
#endif
                        return;
                    }
                }

#ifdef FPL_HDR_QUALITY_MODES
                return;
#endif
                uint32_t sc = (out_w >= 7000u) ? 32u : ((out_w >= 3000u) ? 16u : 8u);
                size_t need = (uhdr_gm_workspace_bytes(out_w, out_h, sc) + 63u) & ~(size_t)63u;
                for (unsigned i = 0u; i < 4u && !wb; ++i)
                    wb = fw_alloc_class(g_work_desc, cls[i], (uint32_t)need);
                if (!wb && sc != 32u) {
                    sc = 32u;
                    need = (uhdr_gm_workspace_bytes(out_w, out_h, sc) + 63u) & ~(size_t)63u;
                    for (unsigned i = 0u; i < 4u && !wb; ++i)
                        wb = fw_alloc_class(g_work_desc, cls[i], (uint32_t)need);
                }
                if (!wb)
                    return;

                g_work_buf = (uint8_t *)wb;
                g_work_bytes = (uint32_t)need;
                g_scale = sc;
#ifndef FPL_HDR_PHOTO_ZOOM
                fpl_plugin_diag[30] = (uint32_t)(uintptr_t)g_work_buf;
#endif
                fpl_plugin_diag[31] = g_work_bytes;

#ifdef FPL_HDR_TELEMETRY
                uint32_t t0 = fw_micros();
#endif
                fw_dcache_clean_inv();
                struct bayer_job bj = {
                    .raw = (const uint8_t *)to_cached_dram((void *)(uintptr_t)raw_cpu),
                    .work_buf = to_cached_dram(g_work_buf),
                    .work_bytes = g_work_bytes,
                    .raw_w = raw_w,
                    .raw_h = raw_h,
                    .out_w = out_w,
                    .out_h = out_h,
                    .ox = ox,
                    .oy = oy,
                    .raw_fmt = raw_fmt,
                    .scale = sc,
                };
                if (!fpl_hdr_call_preserving_vfp(to_cached_fn(vfp_read_bayer_raw), &bj)) {
                    g_hdr_active = 0u;
                    free_work_buf();
                }
#ifdef FPL_HDR_TELEMETRY
                g_hdr_us = fw_micros() - t0;
                fpl_plugin_diag[24] = g_hdr_us;
#endif
            }
        }
    }
#endif
}

static int cb_wait_admission(void);
static void cb_bayer_submit(uint32_t req, uint32_t u1, uint32_t u2);

static const uint32_t g_callbacks[FPL_RESIDENT_OBSERVER_CALLBACKS + 1u + GEOMETRY_EXTRA] = {
    (uint32_t)(uintptr_t)cb_producer,
    (uint32_t)(uintptr_t)cb_consumer,
    (uint32_t)(uintptr_t)cb_stage2,
    (uint32_t)(uintptr_t)cb_wait,
    (uint32_t)(uintptr_t)cb_resize,
    (uint32_t)(uintptr_t)cb_transfer,
    (uint32_t)(uintptr_t)cb_encoder,
    (uint32_t)(uintptr_t)cb_index,
    (uint32_t)(uintptr_t)cb_scope,
    (uint32_t)(uintptr_t)cb_still,
    (uint32_t)(uintptr_t)cb_still_result,
    (uint32_t)(uintptr_t)cb_writer,
    (uint32_t)(uintptr_t)cb_wait_admission,
    (uint32_t)(uintptr_t)cb_bayer_submit,
#ifdef FPL_HDR_GEOMETRY_DIAG
    (uint32_t)(uintptr_t)cb_geometry_begin,
    (uint32_t)(uintptr_t)cb_geometry_a,
    (uint32_t)(uintptr_t)cb_geometry_b,
    (uint32_t)(uintptr_t)cb_jpeg_quality,
    (uint32_t)(uintptr_t)cb_bayer_window,
#ifdef FPL_HDR_PHOTO_ZOOM
    (uint32_t)(uintptr_t)cb_bayer_window_special,
#endif
#endif
};

/* Verify under IRQ/FIQ mask that no suspended task's saved PC lies inside
 * any 8-byte patch site before overwriting instructions. */
static bool task_window_clear_for_sites(void)
{
    uint32_t current = *(const volatile uint32_t *)(uintptr_t)0xc3000098u;
    if (current < 0xc3000838u + 132u || current > 0xc3000838u + 500u * 132u ||
        ((current - 0xc3000838u) % 132u) != 0u ||
        *(const volatile uint8_t *)(uintptr_t)(current + 0x23u) != 1u) {
        fpl_plugin_diag[24] = 1u;
        fpl_plugin_diag[25] = current;
        return false;
    }

    for (unsigned id = 1u; id <= 500u; ++id) {
        uint32_t taddr = 0xc3000838u + id * 132u;
        const volatile uint32_t *t = (const volatile uint32_t *)(uintptr_t)taddr;
        uint8_t state = *(const volatile uint8_t *)(uintptr_t)(taddr + 0x23u);
        if (!state || taddr == current || state == 8u)
            continue;
        if (state != 1u && state != 2u) {
            fpl_plugin_diag[24] = 2u;
            fpl_plugin_diag[25] = id;
            fpl_plugin_diag[26] = state;
            return false;
        }
        uint32_t sp = t[30];
        if ((sp & 3u) || sp < 0xc39e0000u || sp > 0xc3b50000u - 208u) {
            fpl_plugin_diag[24] = 3u;
            fpl_plugin_diag[25] = id;
            fpl_plugin_diag[26] = sp;
            return false;
        }
        uint32_t pc = ((const volatile uint32_t *)(uintptr_t)sp)[51] & ~1u;
        for (unsigned k = 0u; k < HOOK_SITE_COUNT; ++k) {
            if (pc >= HOOK_SITES[k].addr && pc < HOOK_SITES[k].addr + 8u) {
                fpl_plugin_diag[24] = 4u;
                fpl_plugin_diag[25] = id;
                fpl_plugin_diag[26] = sp;
                fpl_plugin_diag[27] = pc;
                return false;
            }
        }
    }
    return true;
}

static int install_hooks(void)
{
    for (unsigned attempt = 0u; attempt < 20u; ++attempt) {
        uint32_t mask = fw_irq_mask();
        if ((mask & 0xdfu) != 0x13u || *(const volatile uint32_t *)(uintptr_t)0xc3033268u) {
            fpl_plugin_diag[24] = 5u;
            fpl_plugin_diag[25] = mask;
            fpl_plugin_diag[26] = *(const volatile uint32_t *)(uintptr_t)0xc3033268u;
            fw_irq_unmask(mask);
            return -2;
        }
        if (!task_window_clear_for_sites()) {
            fw_irq_unmask(mask);
            fw_sleep_ms(5u);
            continue;
        }
        for (unsigned i = 0u; i < HOOK_SITE_COUNT; ++i) {
            const volatile uint32_t *p = (const volatile uint32_t *)(uintptr_t)HOOK_SITES[i].addr;
            if (p[0] != HOOK_SITES[i].stock0 || p[1] != HOOK_SITES[i].stock1) {
                fpl_plugin_diag[24] = i;
                fpl_plugin_diag[25] = p[0];
                fpl_plugin_diag[26] = p[1];
                fw_irq_unmask(mask);
                return -1;
            }
        }
        for (unsigned i = 0u; i < HOOK_SITE_COUNT; ++i) {
            volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)HOOK_SITES[i].addr;
            p[1] = g_entries[HOOK_SITES[i].entry_idx];
            p[0] = HOOK_SITES[i].is_thumb ? 0xf000f8dfu : 0xe51ff004u;
        }
        fw_cache_publish();
        g_hooks_patched = true;
        fw_irq_unmask(mask);
        return 0;
    }
    return -3;
}

static bool restore_hooks(void)
{
    if (!g_hooks_patched)
        return true;
    uint32_t mask = fw_irq_mask();
    if (!task_window_clear_for_sites()) {
        fw_irq_unmask(mask);
        return false;
    }
    for (unsigned i = 0u; i < HOOK_SITE_COUNT; ++i) {
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)HOOK_SITES[i].addr;
        p[0] = HOOK_SITES[i].stock0;
        p[1] = HOOK_SITES[i].stock1;
    }
    fw_cache_publish();
    g_hooks_patched = false;
    fw_irq_unmask(mask);
    return true;
}

static void plugin_stop(void *ctx)
{
    (void)ctx;
    g_stopping = true;
#if defined(FPL_HDR_PHOTO_ZOOM)
    if (g_shared_zoom)
        atomic_store_explicit(&g_shared_zoom->armed, 0u, memory_order_release);
#endif
    atomic_store_explicit(&g_wait_admit, 0u, memory_order_release);
    fpl_plugin_diag[1] = 2u;
    (void)restore_hooks();
}

static int plugin_quiesce(void *ctx)
{
    (void)ctx;
    if (!restore_hooks())
        return 0;
    if (g_observers_registered && g_resident && g_resident->detach_observers) {
        int (*detach)(const FplLoaderApi *) =
            (int (*)(const FplLoaderApi *))(uintptr_t)g_resident->detach_observers;
        if (!detach(&g_resident->api))
            return 0;
        g_observers_registered = false;
    }
#ifndef FPL_HDR_PROBE_ONLY
    free_work_buf();
    free_yuv_buf();
    if (g_gm_jpg_buf) {
        fw_free(g_gm_jpg_desc);
        g_gm_jpg_buf = NULL;
        g_gm_jpg_cap = 0u;
    }
#endif
    fpl_plugin_diag[1] = 3u;
    return 1;
}

int fpl_plugin_init(FplLoaderApi *api, void *base, uint32_t size, uint32_t descriptor[4])
{
    (void)base; (void)size; (void)descriptor;
    if (!api || api->stop_fn || api->quiesce_fn)
        return 0;
#if defined(FPL_HDR_QUALITY_MODES) && !defined(FPL_HDR_PROBE_ONLY)
#ifdef FPL_HDR_PHOTO_ZOOM
    if (api->vtable != FPL_OWNED_TASK_HDR_PHOTO_ZOOM_MAGIC && api->vtable != FPL_HDR_V4_MAGIC)
        return 0;
#else
    if (api->vtable != FPL_OWNED_TASK_HDR_MENU_MAGIC && api->vtable != FPL_OWNED_TASK_HDR_STRENGTH_MAGIC &&
        api->vtable != FPL_OWNED_TASK_HDR_SETTINGS_MAGIC)
        return 0;
#endif
    const FplHdrMenuData *menu = ((const FplOwnedTaskApi *)api)->hdr_menu;
    if (!menu || !menu->selection)
        return 0;
    g_shared_quality = menu->selection;
    if (api->vtable == FPL_OWNED_TASK_HDR_STRENGTH_MAGIC || api->vtable == FPL_OWNED_TASK_HDR_SETTINGS_MAGIC ||
        api->vtable == FPL_OWNED_TASK_HDR_PHOTO_ZOOM_MAGIC || api->vtable == FPL_HDR_V4_MAGIC)
        g_shared_strength = menu->strength;
    if (api->vtable == FPL_OWNED_TASK_HDR_SETTINGS_MAGIC ||
        api->vtable == FPL_OWNED_TASK_HDR_PHOTO_ZOOM_MAGIC || api->vtable == FPL_HDR_V4_MAGIC)
        g_shared_jpeg_quality = menu->jpeg_quality;
#ifdef FPL_HDR_PHOTO_ZOOM
    if (api->vtable == FPL_HDR_V4_MAGIC)
        fpl_hdr_curve_policy = (fpl_hdr_fn)(uintptr_t)menu->curve_policy;
    g_shared_zoom = ((const FplOwnedTaskApi *)api)->native_zoom;
    if (!g_shared_zoom || !g_shared_strength || !g_shared_jpeg_quality)
        return 0;
#endif
#else
    if (api->vtable != FPL_OWNED_TASK_API_MAGIC)
        return 0;
#endif

    g_resident = (FplOwnedTaskApi *)api;
    api->stop_ctx = (uint32_t)(uintptr_t)fpl_plugin_diag;
    api->stop_fn = (uint32_t)(uintptr_t)plugin_stop;
    api->quiesce_fn = (uint32_t)(uintptr_t)plugin_quiesce;

    if (!g_resident->register_observers || !g_resident->detach_observers) {
        fpl_plugin_diag[1] = 0xeeu;
        fpl_plugin_diag[2] = 1u;
        return 1;
    }

    int (*reg)(const FplLoaderApi *, uint32_t, const uint32_t *, uint32_t *) =
        (int (*)(const FplLoaderApi *, uint32_t, const uint32_t *, uint32_t *))
        (uintptr_t)g_resident->register_observers;

    if (!reg(api, HDR_OBSERVER_ABI, g_callbacks, g_entries)) {
        fpl_plugin_diag[1] = 0xeeu;
        fpl_plugin_diag[2] = 3u;
        return 1;
    }
    g_observers_registered = true;

#ifndef FPL_HDR_PROBE_ONLY
    g_gm_jpg_cap = 524288u;
    g_gm_jpg_buf = (uint8_t *)fw_alloc_class(g_gm_jpg_desc, 0u, (uint32_t)g_gm_jpg_cap);
    if (!g_gm_jpg_buf) {
        g_gm_jpg_cap = 262144u;
        g_gm_jpg_buf = (uint8_t *)fw_alloc_class(g_gm_jpg_desc, 0u, (uint32_t)g_gm_jpg_cap);
    }
    if (!g_gm_jpg_buf) {
        g_gm_jpg_cap = 0u;
        fpl_plugin_diag[1] = 0xeeu;
        fpl_plugin_diag[2] = 2u;
        return 1;
    }
#ifndef FPL_HDR_PHOTO_ZOOM
    fpl_plugin_diag[30] = (uint32_t)(uintptr_t)g_gm_jpg_buf;
#endif
    fpl_plugin_diag[31] = (uint32_t)g_gm_jpg_cap;
#endif

    int hook_rc = install_hooks();
    if (hook_rc != 0) {
        fpl_plugin_diag[1] = 0xeeu;
        fpl_plugin_diag[2] = (uint32_t)(10 - hook_rc);
        return 1;
    }

    fpl_plugin_diag[1] = 1u;
    fpl_plugin_diag[2] = 0u;
#if defined(FPL_HDR_PHOTO_ZOOM)
    atomic_store_explicit(&g_shared_zoom->armed, 1u, memory_order_release);
#endif
#ifdef FPL_HDR_GEOMETRY_DIAG
    atomic_store_explicit(&fpl_plugin_geometry_diag.exposure.phase, FPL_GEOMETRY_READY,
                          memory_order_release);
#endif
    return 1;
}
