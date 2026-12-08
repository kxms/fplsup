#include "uhdr_gainmap.h"
#include "uhdr_jpeg_enc.h"
#include "uhdr_math.h"
#include "uhdr_mux.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
}

static uint8_t linear_to_srgb_u8(float lin)
{
    if (lin <= 0.0f) return 0;
    if (lin >= 1.0f) return 255;
    float s = (lin <= 0.0031308f) ? (12.92f * lin)
                                  : (1.055f * powf(lin, 1.0f / 2.4f) - 0.055f);
    int v = (int)(s * 255.0f + 0.5f);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)v;
}

static int test_math(void)
{
    float max_err = 0.0f;
    for (int i = 1; i <= 64000; ++i) {
        float x = (float)i * 0.001f;
        float e = fabsf(uhdr_fast_log2f(x) - log2f(x));
        if (e > max_err) max_err = e;
    }
    printf("[test_math] uhdr_fast_log2f max_err = %.3e\n", max_err);
    if (max_err > 1e-5f) return -1;

    if (fabsf(UHDR_SRGB_EOTF_LUT[0] - 0.0f) > 1e-6f ||
        fabsf(UHDR_SRGB_EOTF_LUT[255] - 1.0f) > 1e-6f)
        return -1;
    return 0;
}

static int test_jpeg_enc(void)
{
    const uint32_t w = 123, h = 77;
    uint8_t gray[123 * 77];
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
            gray[y * w + x] = (uint8_t)((x * 255u) / (w - 1u));

    uint8_t jpg[65536];
    size_t jpg_len = 0;
    if (uhdr_jpeg_encode_gray8(gray, w, h, w, 92, jpg, sizeof(jpg), &jpg_len) != 0)
        return -1;
    if (jpg_len < 100 || jpg[0] != 0xff || jpg[1] != 0xd8 ||
        jpg[jpg_len - 2] != 0xff || jpg[jpg_len - 1] != 0xd9)
        return -1;
    printf("[test_jpeg_enc] 123x77 gray JPEG encoded -> %zu bytes\n", jpg_len);
    return 0;
}

/* Minimal valid 1x1 baseline JPEG for mux scatter-vs-contiguous byte test */
static const uint8_t TINY_PRIMARY_JPEG[] = {
    0xff,0xd8, 0xff,0xe0, 0x00,0x10, 'J','F','I','F',0, 1,1, 0, 0,1, 0,1, 0,0,
    0xff,0xdb, 0x00,0x43, 0x00,
    1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
    1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
    0xff,0xc0, 0x00,0x0b, 8, 0,1, 0,1, 1, 1,0x11,0,
    0xff,0xc4, 0x00,0x14, 0x00, 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,
    0xff,0xc4, 0x00,0x14, 0x10, 1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0, 0,
    0xff,0xda, 0x00,0x08, 1, 1,0x00, 0,63,0,
    0x00, 0xff,0xd9
};

static int test_mux_scatter(void)
{
    uint8_t gm_gray[64 * 64];
    memset(gm_gray, 128, sizeof(gm_gray));
    uint8_t gm_jpg[4096];
    size_t gm_len = 0;
    if (uhdr_jpeg_encode_gray8(gm_gray, 64, 64, 64, 90, gm_jpg, sizeof(gm_jpg), &gm_len) != 0)
        return -1;

    uhdr_metadata_t meta = {0.0f, 2.5f, 1.0f, 1.0f / 64.0f, 1.0f / 64.0f, 0.0f, 2.5f};
    uint8_t contig[16384];
    size_t contig_len = 0;
    if (uhdr_mux_contiguous(TINY_PRIMARY_JPEG, sizeof(TINY_PRIMARY_JPEG),
                            gm_jpg, gm_len, &meta, contig, sizeof(contig), &contig_len) != 0)
        return -1;

    uhdr_mux_scratch_t scratch;
    uhdr_scatter_plan_t plan;
    if (uhdr_mux_prepare_scatter(TINY_PRIMARY_JPEG, sizeof(TINY_PRIMARY_JPEG),
                                 gm_jpg, gm_len, &meta, &scratch, &plan) != 0)
        return -1;

    if (plan.total_bytes != contig_len || plan.num_chunks != 5)
        return -1;
    size_t off = 0;
    for (size_t i = 0; i < plan.num_chunks; ++i) {
        if (memcmp(contig + off, plan.chunks[i], plan.lengths[i]) != 0)
            return -1;
        off += plan.lengths[i];
    }
    printf("[test_mux_scatter] 5-chunk scatter == contiguous (%zu bytes)\n", contig_len);
    return 0;
}

static int bench_61mp(void)
{
    const uint32_t W = 9520, H = 6328, SCALE = 8;
    size_t ws_bytes = uhdr_gm_workspace_bytes(W, H, SCALE);
    void *ws = malloc(ws_bytes);
    uint16_t *hdr_stripe = malloc((size_t)W * 64u * sizeof(uint16_t));
    uint8_t *sdr_yuv = malloc((size_t)W * H * 2u);
    uint8_t *gm_jpg = malloc(2u * 1024u * 1024u);
    if (!ws || !hdr_stripe || !sdr_yuv || !gm_jpg)
        return -1;

    /* Synthesize 61 MP YUYV SDR + 14-bit ISP highlight scene:
     *   top half: dark-to-midtone gradient + 18% gray patch
     *   bottom half: smooth highlight ramp from 0.2 to 8.0 linear (clipped in SDR at 1.0) */
    for (uint32_t y = 0; y < H; ++y) {
        uint8_t *row = sdr_yuv + (size_t)y * W * 2u;
        float t = (float)y / (float)(H - 1u);
        float lin = (y < H / 2u) ? (0.02f + 0.32f * t) : (0.18f + 7.82f * ((float)(y - H / 2u) / (float)(H / 2u)));
        uint8_t y8 = linear_to_srgb_u8(lin);
        for (uint32_t x = 0; x < W; x += 2u) {
            row[x * 2u + 0u] = y8;
            row[x * 2u + 1u] = 128;
            row[x * 2u + 2u] = y8;
            row[x * 2u + 3u] = 128;
        }
    }

    uhdr_gm_ctx_t gm;
    if (uhdr_gm_begin(&gm, W, H, SCALE, ws, ws_bytes) != 0)
        return -1;

    double t0 = now_ms();
    for (uint32_t y0 = 0; y0 < H; y0 += 64u) {
        uint32_t sh = (y0 + 64u <= H) ? 64u : (H - y0);
        for (uint32_t sy = 0; sy < sh; ++sy) {
            uint32_t y = y0 + sy;
            float t = (float)y / (float)(H - 1u);
            float lin = (y < H / 2u) ? (0.02f + 0.32f * t) : (0.18f + 7.82f * ((float)(y - H / 2u) / (float)(H / 2u)));
            /* Camera 14-bit ISP linear: midtone 0.18 maps to ~512/16383 (3 EV headroom below 14-bit white) */
            uint16_t raw = (uint16_t)fminf(16383.0f, 512.0f + lin * 2000.0f);
            uint16_t *r = hdr_stripe + (size_t)sy * W;
            for (uint32_t x = 0; x < W; ++x)
                r[x] = raw;
        }
        uhdr_gm_add_hdr_stripe_u16_luma(&gm, 0, y0, W, sh, hdr_stripe, W, 512u, 16383u);
    }
    double t1 = now_ms();
    uhdr_gm_set_sdr_yuv422(&gm, sdr_yuv, W, H, W * 2u, 0);
    double t2 = now_ms();
    uhdr_metadata_t meta;
    uhdr_gm_finalize(&gm, &meta);
    double t3 = now_ms();
    size_t gm_jpg_len = 0;
    if (uhdr_jpeg_encode_gray8(gm.gm_u8, gm.gm_w, gm.gm_h, gm.gm_w, 92,
                               gm_jpg, 2u * 1024u * 1024u, &gm_jpg_len) != 0)
        return -1;
    double t4 = now_ms();

    uhdr_mux_scratch_t scratch;
    uhdr_scatter_plan_t plan;
    if (uhdr_mux_prepare_scatter(TINY_PRIMARY_JPEG, sizeof(TINY_PRIMARY_JPEG),
                                 gm_jpg, gm_jpg_len, &meta, &scratch, &plan) != 0)
        return -1;
    double t5 = now_ms();

    printf("[bench_61mp] %ux%u -> gainmap %ux%u (ws=%.2f MB, gm_jpg=%zu B, gain_max=%.3f EV)\n",
           W, H, gm.gm_w, gm.gm_h, (double)ws_bytes / (1024.0 * 1024.0),
           gm_jpg_len, meta.gain_map_max);
    printf("  hdr_stripes=%.2f ms, sdr_yuv422=%.2f ms, finalize=%.2f ms, jpeg_enc=%.2f ms, mux=%.2f ms, TOTAL=%.2f ms\n",
           t1 - t0, t2 - t1, t3 - t2, t4 - t3, t5 - t4, t5 - t0);

    /* Verify midtones stay near 0 and highlights ramp smoothly */
    uint8_t mid_val = gm.gm_u8[(gm.gm_h / 4u) * gm.gm_w + gm.gm_w / 2u];
    uint8_t hi_val  = gm.gm_u8[(gm.gm_h - 4u) * gm.gm_w + gm.gm_w / 2u];
    printf("  midtone gm=%u, peak highlight gm=%u\n", mid_val, hi_val);
    if (mid_val > 5u || hi_val < 220u)
        return -1;

    free(gm_jpg);
    free(sdr_yuv);
    free(hdr_stripe);
    free(ws);
    return 0;
}

static int test_bayer_be14_prb2(void)
{
    /* Live PRB2 raw_bytes[0..63] from fp L (0x6d000c00 + 0x100000), row stride 16688 (9536px).
     * Byte offset 0x100000 = row 62 * 16688 + 13920; col=7956 starts at +3 (group 1989). */
    static const uint32_t live_words[16] = {
        0x13028535u, 0x37c14aacu, 0x24141145u, 0x04261155u,
        0x4d7813e9u, 0x99453291u, 0x714f4412u, 0x12ee842du,
        0x32815748u, 0x18134405u, 0x052a7153u, 0x549c110cu,
        0x0b452111u, 0xb14e6013u, 0x143cc546u, 0x28615378u,
    };
    const uint32_t raw_w = 9536u, raw_h = 2u;
    const uint32_t stride = (raw_w * 7u) >> 2;
    uint8_t *raw = calloc(raw_h, stride);
    size_t ws_bytes = uhdr_gm_workspace_bytes(16u, 2u, 8u);
    void *ws = malloc(ws_bytes);
    if (!raw || !ws) return -1;

    uint8_t bytes64[64];
    for (int i = 0; i < 16; ++i) {
        bytes64[i * 4 + 0] = (uint8_t)(live_words[i] & 0xffu);
        bytes64[i * 4 + 1] = (uint8_t)((live_words[i] >> 8) & 0xffu);
        bytes64[i * 4 + 2] = (uint8_t)((live_words[i] >> 16) & 0xffu);
        bytes64[i * 4 + 3] = (uint8_t)((live_words[i] >> 24) & 0xffu);
    }
    /* Place bytes64 at offset 13920 of row 0 and row 1; col=7956..7963 is at bytes 13923..13936 (in [3..16]). */
    memcpy(raw + 13920u, bytes64, 64u);
    memcpy(raw + stride + 13920u, bytes64, 64u);

    uhdr_gm_ctx_t gm;
    if (uhdr_gm_begin(&gm, 8u, 2u, 8u, ws, ws_bytes) != 0) return -1;
    uhdr_gm_set_hdr_bayer_be(&gm, raw, raw_w, raw_h, 7956u, 0u, 1u, 512u, 16383u);

    /* Expected 8 pixels from col=7956..7963 (verified BE shift=10 starting at col=7955):
     * 1259, 1196, 1245, 1297, 1289, 1361, 1176, 1257 -> black_sub (512): avg = 748.0 ADU */
    const uint32_t exp_px[8] = {1259u, 1196u, 1245u, 1297u, 1289u, 1361u, 1176u, 1257u};
    uint32_t exp_sum = 0u;
    for (int i = 0; i < 8; ++i) exp_sum += (exp_px[i] - 512u) * 2u;
    float exp_val = (float)exp_sum / 15871.0f; /* area=16, avg/16 * 16 = sum */
    float got_val = gm.hdr_lin[0];
    printf("[test_bayer_be14_prb2] live col=7956..7963 avg=%.1f ADU, got=%.6f exp=%.6f\n",
           (double)exp_sum / 16.0, got_val, exp_val);
    /* Also check uhdr_hires_read_bayer_u16 across both (rx0 & 3 == 0) and (rx0 & 3 == 2) */
    uint16_t hires_q[2] = {0u, 0u};
    uhdr_hires_read_bayer_u16(hires_q, 2u, 1u, raw, raw_w, raw_h, 4u, 2u, 7956u, 0u, 1u, 512u);
    uint16_t exp_q0 = (uint16_t)(((exp_px[0] - 512u) * 2u + (exp_px[1] - 512u) * 2u + 2u) >> 2);
    uint16_t exp_q1 = (uint16_t)(((exp_px[2] - 512u) * 2u + (exp_px[3] - 512u) * 2u + 2u) >> 2);
    free(ws);
    free(raw);
    if (fabsf(got_val - exp_val) > 1e-5f || hires_q[0] != exp_q0 || hires_q[1] != exp_q1)
        return -1;
    return 0;
}

static int bench_61mp_bayer_be_scale(uint32_t scale)
{
    const uint32_t RAW_W = 9536u, RAW_H = 6344u;
    const uint32_t W = 9520u, H = 6328u, SCALE = scale;
    const uint32_t stride = (RAW_W * 7u) >> 2;
    size_t ws_bytes = uhdr_gm_workspace_bytes(W, H, SCALE);
    void *ws = malloc(ws_bytes);
    uint8_t *raw = calloc((size_t)RAW_H, stride);
    uint8_t *sdr_yuv = malloc((size_t)W * H * 2u);
    uint8_t *gm_jpg = malloc(2u * 1024u * 1024u);
    if (!ws || !raw || !sdr_yuv || !gm_jpg) return -1;

    /* Fill RAW row pairs (center rows of 8x8 blocks) with 14-bit BE pattern matching live fp L sensor headroom:
     * midtone (0.18 lin) ~ 872 ADU, highlight ramp up to 8.0 lin (clipped in SDR at 1.0) -> 16383 ADU */
    for (uint32_t y = 0; y < RAW_H; ++y) {
        float t = (y < RAW_H / 2u) ? 0.18f : (0.18f + 7.82f * (float)(y - RAW_H / 2u) / (float)(RAW_H / 2u));
        uint16_t adu = (uint16_t)fminf(16383.0f, 512.0f + t * 2000.0f);
        uint8_t *row = raw + (size_t)y * stride;
        /* Pack 4 identical 14-bit BE pixels on rows needed by s=8 (y%8 in {2,3}) & s=16 (y%16 in {14,15}) */
        if ((y & 2u) == 2u) {
            uint8_t b0 = (uint8_t)(adu >> 6);
            uint8_t b1 = (uint8_t)(((adu & 0x3fu) << 2) | (adu >> 12));
            uint8_t b2 = (uint8_t)((adu >> 4) & 0xffu);
            uint8_t b3 = (uint8_t)(((adu & 0x0fu) << 4) | (adu >> 10));
            uint8_t b4 = (uint8_t)((adu >> 2) & 0xffu);
            uint8_t b5 = (uint8_t)(((adu & 0x03u) << 6) | (adu >> 8));
            uint8_t b6 = (uint8_t)(adu & 0xffu);
            for (uint32_t g = 0; g < RAW_W / 4u; ++g) {
                uint8_t *p = row + (size_t)g * 7u;
                p[0] = b0; p[1] = b1; p[2] = b2; p[3] = b3; p[4] = b4; p[5] = b5; p[6] = b6;
            }
        }
    }
    for (uint32_t y = 0; y < H; ++y) {
        float lin = (y < H / 2u) ? 0.18f : (0.18f + 7.82f * (float)(y - H / 2u) / (float)(H / 2u));
        uint8_t y8 = linear_to_srgb_u8(lin);
        uint8_t *row = sdr_yuv + (size_t)y * W * 2u;
        for (uint32_t x = 0; x < W; x += 2u) {
            row[x * 2u + 0u] = y8; row[x * 2u + 1u] = 128u;
            row[x * 2u + 2u] = y8; row[x * 2u + 3u] = 128u;
        }
    }

    uhdr_gm_ctx_t gm;
    if (uhdr_gm_begin(&gm, W, H, SCALE, ws, ws_bytes) != 0)
        return -1;
    double t0 = now_ms();
    uhdr_gm_set_hdr_bayer_be(&gm, raw, RAW_W, RAW_H, 8u, 8u, 1u, 512u, 16383u);
    double t1 = now_ms();
    uhdr_gm_set_sdr_yuv422(&gm, sdr_yuv, W, H, W * 2u, 0);
    double t2 = now_ms();
    uhdr_metadata_t meta;
    uhdr_gm_finalize(&gm, &meta);
    double t3 = now_ms();
    size_t gm_jpg_len = 0;
    if (uhdr_jpeg_encode_gray8(gm.gm_u8, gm.gm_w, gm.gm_h, gm.gm_w, 92,
                               gm_jpg, 2u * 1024u * 1024u, &gm_jpg_len) != 0)
        return -1;
    double t4 = now_ms();

    printf("[bench_61mp_bayer_be s=%u] %ux%u -> %ux%u (ws=%.2f MB, bayer=%.2f ms, yuv422=%.2f ms, fin=%.2f ms, enc=%.2f ms, TOT=%.2f ms, gain_max=%.3f EV)\n",
           SCALE, RAW_W, RAW_H, gm.gm_w, gm.gm_h, (double)ws_bytes / (1024.0 * 1024.0),
           t1 - t0, t2 - t1, t3 - t2, t4 - t3, t4 - t0, meta.gain_map_max);
    uint8_t mid = gm.gm_u8[(gm.gm_h / 4u) * gm.gm_w + gm.gm_w / 2u];
    uint8_t hi  = gm.gm_u8[(gm.gm_h - 4u) * gm.gm_w + gm.gm_w / 2u];
    printf("  bayer mid=%u hi=%u\n", mid, hi);
    free(gm_jpg); free(sdr_yuv); free(raw); free(ws);
    if (mid > 5u || hi < 200u) return -1;
    return 0;
}

static int test_mux_5node_fpl(void)
{
    const uint32_t W = 256u, H = 256u;
    uint8_t *prim_gray = malloc(W * H);
    uint8_t *prim_jpg = malloc(131072u);
    if (!prim_gray || !prim_jpg) return -1;
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 0; x < W; ++x)
            prim_gray[y * W + x] = (uint8_t)((y * 255u) / (H - 1u));
    size_t prim_jpg_len = 0;
    if (uhdr_jpeg_encode_gray8(prim_gray, W, H, W, 92, prim_jpg, 131072u, &prim_jpg_len) != 0)
        return -1;

    /* Simulate fp L 5-node scatter layout:
     *   node0..2: SOI (2B) + APP1 EXIF across 3 nodes (total APP1 payload = 60+100+80 = 240 B)
     *   node3: APP3 MakerNote (32 B)
     *   node4: FF DB ... FF D9 from prim_jpg + 2 */
    uint8_t node0[64], node1[100], node2[80], node3[32];
    memset(node0, 0x00, sizeof(node0));
    memset(node1, 0x11, sizeof(node1));
    memset(node2, 0x22, sizeof(node2));
    memset(node3, 0x33, sizeof(node3));
    uint16_t app1_seg_len = (uint16_t)((sizeof(node0) - 4u) + sizeof(node1) + sizeof(node2));
    node0[0] = 0xffu; node0[1] = 0xd8u;
    node0[2] = 0xffu; node0[3] = 0xe1u;
    node0[4] = (uint8_t)(app1_seg_len >> 8);
    node0[5] = (uint8_t)(app1_seg_len & 0xffu);
    memcpy(node0 + 6, "Exif\0\0II*\0\x08\0\0\0\0\0\0\0", 18);

    uint16_t app3_seg_len = (uint16_t)(sizeof(node3) - 2u);
    node3[0] = 0xffu; node3[1] = 0xe3u;
    node3[2] = (uint8_t)(app3_seg_len >> 8);
    node3[3] = (uint8_t)(app3_seg_len & 0xffu);
    memcpy(node3 + 4, "SIGMA_MKN", 9);

    const uint8_t *node4 = prim_jpg + 2u;
    uint32_t node4_len = (uint32_t)(prim_jpg_len - 2u);

    const uint8_t *nodes[5] = {node0, node1, node2, node3, node4};
    uint32_t lens[5] = {sizeof(node0), sizeof(node1), sizeof(node2), sizeof(node3), node4_len};

    size_t orig_total = 0;
    for (int i = 0; i < 5; ++i) orig_total += lens[i];
    uint8_t *orig_flat = malloc(orig_total);
    size_t p = 0;
    for (int i = 0; i < 5; ++i) { memcpy(orig_flat + p, nodes[i], lens[i]); p += lens[i]; }

    uint8_t gm_gray[32 * 32];
    for (uint32_t y = 0; y < 32u; ++y)
        for (uint32_t x = 0; x < 32u; ++x)
            gm_gray[y * 32u + x] = (uint8_t)((y * 255u) / 31u);
    uint8_t gm_jpg[4096];
    size_t gm_len = 0;
    if (uhdr_jpeg_encode_gray8(gm_gray, 32u, 32u, 32u, 92, gm_jpg, sizeof(gm_jpg), &gm_len) != 0)
        return -1;
    uhdr_metadata_t meta = {0.0f, 3.0f, 1.0f, 1.0f / 64.0f, 1.0f / 64.0f, 0.0f, 3.0f};

    /* Replicate cb_writer 5-node splice */
    size_t prefix_len = lens[0] + lens[1] + lens[2] + lens[3];
    uhdr_mux_scratch_t scratch;
    if (uhdr_mux_build_meta_blocks(orig_total, prefix_len, gm_len, &meta, &scratch) != 0)
        return -1;

    uint8_t *spliced_flat = malloc(orig_total + scratch.primary_meta_len + scratch.gm_meta_len + gm_len);
    size_t sp = 0;
    for (int i = 0; i < 4; ++i) { memcpy(spliced_flat + sp, nodes[i], lens[i]); sp += lens[i]; }
    memcpy(spliced_flat + sp, scratch.primary_meta, scratch.primary_meta_len); sp += scratch.primary_meta_len;
    memcpy(spliced_flat + sp, node4, node4_len); sp += node4_len;
    memcpy(spliced_flat + sp, scratch.gm_meta, scratch.gm_meta_len); sp += scratch.gm_meta_len;
    memcpy(spliced_flat + sp, gm_jpg + 2u, gm_len - 2u); sp += (gm_len - 2u);

    uint8_t *contig = malloc(sp + 4096u);
    size_t contig_len = 0;
    if (uhdr_mux_contiguous(orig_flat, orig_total, gm_jpg, gm_len, &meta, contig, sp + 4096u, &contig_len) != 0)
        return -1;

    if (sp != contig_len) {
        fprintf(stderr, "5-node splice length mismatch vs contiguous (sp=%zu contig=%zu)\n", sp, contig_len);
        return -1;
    }
    if (memcmp(spliced_flat, orig_flat, prefix_len) != 0 ||
        memcmp(spliced_flat + prefix_len, scratch.primary_meta, scratch.primary_meta_len) != 0 ||
        memcmp(spliced_flat + prefix_len + scratch.primary_meta_len, node4, node4_len) != 0 ||
        memcmp(spliced_flat + orig_total + scratch.primary_meta_len, scratch.gm_meta, scratch.gm_meta_len) != 0 ||
        memcmp(spliced_flat + orig_total + scratch.primary_meta_len + scratch.gm_meta_len, gm_jpg + 2u, gm_len - 2u) != 0) {
        fprintf(stderr, "5-node splice segment layout verification failed\n");
        return -1;
    }

    FILE *f = fopen("/tmp/test_uhdr_5node.jpg", "wb");
    if (!f) return -1;
    fwrite(spliced_flat, 1, sp, f);
    fclose(f);
    printf("[test_mux_5node_fpl] 5-node fp L layout splice (%zu bytes, APP1+APP3 intact) -> /tmp/test_uhdr_5node.jpg\n", sp);

    free(contig); free(spliced_flat); free(orig_flat); free(prim_jpg); free(prim_gray);
    return 0;
}

static int run_apl_scene(uint32_t w, uint32_t h, float frac_spec, float frac_bright,
                         uhdr_metadata_t *out_meta, uint8_t *out_hi_gm)
{
    const uint32_t scale = 8u;
    size_t ws_bytes = uhdr_gm_workspace_bytes(w, h, scale);
    void *ws = malloc(ws_bytes);
    uint8_t *sdr_rgb = malloc((size_t)w * h * 3u);
    uint16_t *hdr_luma = malloc((size_t)w * h * sizeof(uint16_t));
    if (!ws || !sdr_rgb || !hdr_luma) {
        free(ws);
        free(sdr_rgb);
        free(hdr_luma);
        return -1;
    }

    uint32_t y_spec = (uint32_t)((1.0f - frac_spec) * (float)h);
    uint32_t y_bright = (uint32_t)((1.0f - frac_spec - frac_bright) * (float)h);
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t sdr_u8;
        uint16_t hdr_u16;
        if (y >= y_spec) {
            sdr_u8 = 255u;
            hdr_u16 = 16383u;
        } else if (y >= y_bright) {
            sdr_u8 = 180u;
            hdr_u16 = 2500u;
        } else {
            sdr_u8 = 105u; /* ~0.14 linear (< 0.178 threshold) */
            hdr_u16 = 287u; /* ~0.14 / 8.0 * 16383 -> ratio 1.0 after anchoring */
        }
        uint8_t *rgb_row = sdr_rgb + (size_t)y * w * 3u;
        uint16_t *hdr_row = hdr_luma + (size_t)y * w;
        for (uint32_t x = 0; x < w; ++x) {
            rgb_row[x * 3u + 0u] = sdr_u8;
            rgb_row[x * 3u + 1u] = sdr_u8;
            rgb_row[x * 3u + 2u] = sdr_u8;
            hdr_row[x] = hdr_u16;
        }
    }

    uhdr_gm_ctx_t gm;
    if (uhdr_gm_begin(&gm, w, h, scale, ws, ws_bytes) != 0)
        return -1;
    uhdr_gm_add_hdr_stripe_u16_luma(&gm, 0u, 0u, w, h, hdr_luma, w, 0u, 16383u);
    uhdr_gm_set_sdr_rgb8(&gm, sdr_rgb, w, h, w * 3u);
    uhdr_gm_finalize(&gm, out_meta);
    *out_hi_gm = gm.gm_u8[(gm.gm_h - 1u) * gm.gm_w + gm.gm_w / 2u];

    free(ws);
    free(sdr_rgb);
    free(hdr_luma);
    return 0;
}

static int test_bf_apl_limiter(void)
{
    uhdr_metadata_t meta_low, meta_high;
    uint8_t hi_low = 0u, hi_high = 0u;

    /* Low-APL scene: 4% clipped highlight, 10% bright unclipped, 86% midtones -> cap ~2.31 EV */
    if (run_apl_scene(640u, 480u, 0.04f, 0.10f, &meta_low, &hi_low) != 0)
        return -1;
    /* High-APL scene: 35% clipped highlight, 25% bright unclipped, 40% midtones -> cap ~0.63 EV */
    if (run_apl_scene(640u, 480u, 0.35f, 0.25f, &meta_high, &hi_high) != 0)
        return -1;

    printf("[test_bf_apl_limiter] low_apl=%.3f EV (hi=%u), high_apl=%.3f EV (hi=%u)\n",
           meta_low.gain_map_max, hi_low, meta_high.gain_map_max, hi_high);

    if (meta_low.gain_map_max < 2.00f || meta_low.gain_map_max > 2.61f || hi_low < 230u)
        return -1;
    if (meta_high.gain_map_max < 0.50f || meta_high.gain_map_max >= 1.20f || hi_high < 230u)
        return -1;
    return 0;
}

static int test_isp_sdr_cropped_scaled(void)
{
    const uint32_t RAW_W = 9536u, RAW_H = 6344u;
    const uint32_t W = 9520u, H = 6328u, SCALE = 32u;
    const uint32_t PREV_W = 640u, PREV_H = 480u, CROP_X = 0u, CROP_Y = 28u, CROP_W = 640u, CROP_H = 424u;
    const uint32_t stride = (RAW_W * 7u) >> 2;
    size_t ws_bytes = uhdr_gm_workspace_bytes(W, H, SCALE);
    void *ws = malloc(ws_bytes);
    uint8_t *raw = calloc((size_t)RAW_H, stride);
    uint8_t *prev_yuv = malloc((size_t)PREV_W * PREV_H * 2u);
    uint8_t *gm_jpg = malloc(512u * 1024u);
    if (!ws || !raw || !prev_yuv || !gm_jpg) return -1;

    /* Canyon-like scene with 20% center-bottom highlight ramp so BF APL allows ~2 EV */
    for (uint32_t y = 0; y < RAW_H; ++y) {
        if ((y & 2u) != 2u) continue;
        uint8_t *row = raw + (size_t)y * stride;
        for (uint32_t g = 0; g < RAW_W / 4u; ++g) {
            uint32_t x = g * 4u;
            float xf = (float)x / (float)RAW_W;
            float lin = (y >= RAW_H * 70u / 100u && fabsf(xf - 0.5f) <= 0.20f)
                        ? (0.20f + 7.80f * (float)(y - RAW_H * 70u / 100u) / (float)(RAW_H * 30u / 100u))
                        : 0.14f;
            uint16_t adu = (uint16_t)fminf(16383.0f, 512.0f + lin * 2000.0f);
            uint8_t *p = row + (size_t)g * 7u;
            p[0] = (uint8_t)(adu >> 6);
            p[1] = (uint8_t)(((adu & 0x3fu) << 2) | (adu >> 12));
            p[2] = (uint8_t)((adu >> 4) & 0xffu);
            p[3] = (uint8_t)(((adu & 0x0fu) << 4) | (adu >> 10));
            p[4] = (uint8_t)((adu >> 2) & 0xffu);
            p[5] = (uint8_t)(((adu & 0x03u) << 6) | (adu >> 8));
            p[6] = (uint8_t)(adu & 0xffu);
        }
    }

    for (uint32_t py = 0; py < PREV_H; ++py) {
        uint8_t *row = prev_yuv + (size_t)py * PREV_W * 2u;
        for (uint32_t px = 0; px < PREV_W; px += 2u) {
            uint8_t y8 = 0u;
            if (py >= CROP_Y && py < CROP_Y + CROP_H) {
                float yf = (float)(py - CROP_Y) / (float)CROP_H;
                float xf = (float)px / (float)CROP_W;
                float lin = (yf >= 0.70f && fabsf(xf - 0.5f) <= 0.20f)
                            ? (0.20f + 7.80f * (yf - 0.70f) / 0.30f)
                            : 0.14f;
                y8 = linear_to_srgb_u8(lin);
            }
            row[px * 2u + 0u] = y8; row[px * 2u + 1u] = 128u;
            row[px * 2u + 2u] = y8; row[px * 2u + 3u] = 128u;
        }
    }

    uhdr_gm_ctx_t gm;
    if (uhdr_gm_begin(&gm, W, H, SCALE, ws, ws_bytes) != 0)
        return -1;
    double t0 = now_ms();
    uhdr_gm_set_hdr_bayer_be(&gm, raw, RAW_W, RAW_H, 8u, 8u, 1u, 512u, 16383u);
    double t1 = now_ms();
    uhdr_gm_set_sdr_yuv422_cropped_scaled(&gm, prev_yuv, PREV_W * 2u, CROP_X, CROP_Y, CROP_W, CROP_H, 0);
    double t2 = now_ms();
    uhdr_metadata_t meta;
    uhdr_gm_finalize(&gm, &meta);
    double t3 = now_ms();
    size_t gm_jpg_len = 0;
    if (uhdr_jpeg_encode_gray8(gm.gm_u8, gm.gm_w, gm.gm_h, gm.gm_w, 92,
                               gm_jpg, 512u * 1024u, &gm_jpg_len) != 0)
        return -1;
    double t4 = now_ms();

    uint8_t mid = gm.gm_u8[(gm.gm_h / 4u) * gm.gm_w + gm.gm_w / 2u];
    uint8_t hi  = gm.gm_u8[(gm.gm_h - 3u) * gm.gm_w + gm.gm_w / 2u];
    printf("[test_isp_sdr_cropped_scaled] %ux%u -> %ux%u (ws=%.2f MB, bayer=%.2f ms, isp_sdr=%.2f ms, fin=%.2f ms, enc=%.2f ms, TOT=%.2f ms, gm_jpg=%zu B, gain_max=%.3f EV, mid=%u, hi=%u)\n",
           RAW_W, RAW_H, gm.gm_w, gm.gm_h, (double)ws_bytes / (1024.0 * 1024.0),
           t1 - t0, t2 - t1, t3 - t2, t4 - t3, t4 - t0, gm_jpg_len, meta.gain_map_max, mid, hi);

    free(gm_jpg); free(prev_yuv); free(raw); free(ws);
    if (mid > 5u || hi < 240u || meta.gain_map_max < 0.50f || meta.gain_map_max > 2.61f)
        return -1;
    return 0;
}

static int test_hires_2384_bf_parity(void)
{
    const uint32_t RAW_W = 9536u, RAW_H = 6344u;
    const uint32_t W = 9520u, H = 6328u;
    const uint32_t GM_W = 2384u, GM_H = 1584u;
    const uint32_t stride = (RAW_W * 7u) >> 2;
    size_t n = (size_t)GM_W * (size_t)GM_H;
    uint16_t *hdr_u16 = malloc(n * sizeof(uint16_t));
    uint8_t *raw = calloc((size_t)RAW_H, stride);
    uint8_t *yuv_inout = malloc(n * 2u);
    if (!hdr_u16 || !raw || !yuv_inout) return -1;

    /* Canyon-framed highlight ramp across all rows so both (rx0&3)==0 and (rx0&3)==2 execute */
    for (uint32_t y = 0; y < RAW_H; y += 2u) {
        uint8_t *row = raw + (size_t)y * stride;
        uint8_t *row1 = row + stride;
        float yf = (float)y / (float)RAW_H;
        for (uint32_t g = 0; g < RAW_W / 4u; ++g) {
            uint32_t x = g * 4u;
            float xf = (float)x / (float)RAW_W;
            float lin = (yf >= 0.50f && fabsf(xf - 0.5f) <= 0.14f)
                        ? (0.25f + 7.75f * ((yf - 0.50f) / 0.50f) * ((yf - 0.50f) / 0.50f))
                        : 0.14f;
            uint16_t adu = (uint16_t)fminf(16383.0f, 512.0f + lin * 1900.0f);
            uint8_t b0 = (uint8_t)(adu >> 6);
            uint8_t b1 = (uint8_t)(((adu & 0x3fu) << 2) | (adu >> 12));
            uint8_t b2 = (uint8_t)((adu >> 4) & 0xffu);
            uint8_t b3 = (uint8_t)(((adu & 0x0fu) << 4) | (adu >> 10));
            uint8_t b4 = (uint8_t)((adu >> 2) & 0xffu);
            uint8_t b5 = (uint8_t)(((adu & 0x03u) << 6) | (adu >> 8));
            uint8_t b6 = (uint8_t)(adu & 0xffu);
            uint8_t *p = row + (size_t)g * 7u;
            uint8_t *q = row1 + (size_t)g * 7u;
            p[0] = q[0] = b0; p[1] = q[1] = b1; p[2] = q[2] = b2; p[3] = q[3] = b3;
            p[4] = q[4] = b4; p[5] = q[5] = b5; p[6] = q[6] = b6;
        }
    }

    for (uint32_t by = 0; by < GM_H; ++by) {
        float yf = (float)by / (float)(GM_H - 1u);
        uint8_t *row = yuv_inout + (size_t)by * GM_W * 2u;
        for (uint32_t bx = 0; bx < GM_W; bx += 2u) {
            float xf = (float)bx / (float)(GM_W - 1u);
            float lin = (yf >= 0.50f && fabsf(xf - 0.5f) <= 0.14f)
                        ? (0.25f + 7.75f * ((yf - 0.50f) / 0.50f) * ((yf - 0.50f) / 0.50f))
                        : 0.14f;
            uint8_t y8 = linear_to_srgb_u8(lin);
            row[bx * 2u + 0u] = y8; row[bx * 2u + 1u] = 128u;
            row[bx * 2u + 2u] = y8; row[bx * 2u + 3u] = 128u;
        }
    }

    uhdr_metadata_t meta;
    double t0 = now_ms();
    uhdr_hires_read_bayer_u16(hdr_u16, GM_W, GM_H, raw, RAW_W, RAW_H, W, H, 8u, 8u, 1u, 512u);
    double t1 = now_ms();
    uhdr_hires_build_yuyv_inplace(hdr_u16, yuv_inout, GM_W, GM_H, 16383u - 512u, &meta);
    double t2 = now_ms();

    uint8_t mid = yuv_inout[((GM_H / 4u) * GM_W + GM_W / 2u) * 2u];
    uint8_t hi  = yuv_inout[((GM_H - 4u) * GM_W + GM_W / 2u) * 2u];
    for (size_t k = 0; k < n; ++k) {
        if (yuv_inout[k * 2u + 1u] != 128u) {
            fprintf(stderr, "non-neutral chroma at %zu: %u\n", k, yuv_inout[k * 2u + 1u]);
            return -1;
        }
    }
    for (uint32_t by = GM_H / 2u + 8u; by + 4u < GM_H; ++by) {
        uint8_t a = yuv_inout[(by * GM_W + GM_W / 2u) * 2u];
        uint8_t b = yuv_inout[((by + 1u) * GM_W + GM_W / 2u) * 2u];
        if (b + 1u < a) {
            fprintf(stderr, "hires ramp non-monotone at y=%u: %u -> %u\n", by, a, b);
            return -1;
        }
    }

    printf("[test_hires_2384_bf_parity] %ux%u (3.78 MP, ws=15.1 MB, bayer=%.2f ms, build_yuyv=%.2f ms, TOT=%.2f ms, gain_max=%.3f EV, mid=%u, hi=%u)\n",
           GM_W, GM_H, t1 - t0, t2 - t1, t2 - t0, meta.gain_map_max, mid, hi);

    free(yuv_inout); free(raw); free(hdr_u16);
    if (mid > 5u || hi < 240u || meta.gain_map_max < 1.50f || meta.gain_map_max > 2.61f)
        return -1;
    return 0;
}

static int test_hires_spike_damping(void)
{
    const uint32_t W = 64u, H = 32u;
    const size_t n = (size_t)W * (size_t)H;
    uint16_t *hdr_u16 = calloc(n, sizeof(uint16_t));
    uint8_t *yuv_inout = malloc(n * 2u);
    if (!hdr_u16 || !yuv_inout) return -1;

    /* Dark/midtone background with a bright band on the bottom half and a single 1-px spike */
    for (uint32_t y = 0; y < H; ++y) {
        uint8_t y8 = (y >= H - 4u) ? 190u : 110u;
        uint16_t h16 = (y >= H - 4u) ? 15800u : 2200u;
        for (uint32_t x = 0; x < W; ++x) {
            size_t idx = (size_t)y * W + x;
            hdr_u16[idx] = h16;
            yuv_inout[idx * 2u + 0u] = y8;
            yuv_inout[idx * 2u + 1u] = 128u;
        }
    }
    /* Isolated 1-px highlight spike at (32, 8) */
    size_t sp = 8u * W + 32u;
    hdr_u16[sp] = 15800u;
    yuv_inout[sp * 2u] = 190u;

    uhdr_metadata_t meta;
    uhdr_hires_build_yuyv_inplace(hdr_u16, yuv_inout, W, H, 16383u - 512u, &meta);

    uint8_t peak = yuv_inout[sp * 2u];
    uint8_t far3 = yuv_inout[(8u * W + 35u) * 2u];
    uint8_t hi   = yuv_inout[((H - 2u) * W + 32u) * 2u];
    printf("[test_hires_spike_damping] 1px spike=%u (<=42), +/-3px=%u (==0), plateau=%u\n",
           peak, far3, hi);

    free(yuv_inout);
    free(hdr_u16);
    if (peak > 42u || far3 != 0u || hi < 240u)
        return -1;
    return 0;
}

static int test_hires_strength(void)
{
    enum { WIDTH = 64, HEIGHT = 64, PIXELS = WIDTH * HEIGHT };
    const struct {
        uint16_t shadow;
        uint8_t light;
        float expected[FPL_HDR_STRENGTH_COUNT];
    } scenes[] = {
        {150, 198, {2.45f, 3.30f, 4.00f}},    /* Scene limit and both hard ceilings. */
        {2200, 190, {1.09375f, 1.640625f, 2.1875f}}, /* Scale without hitting the cap. */
    };
    uint16_t hdr[PIXELS];
    uint8_t yuyv[2 * PIXELS], mild[2 * PIXELS];
    for (unsigned scene = 0; scene < sizeof scenes / sizeof scenes[0]; ++scene) {
        for (unsigned strength = 0; strength < FPL_HDR_STRENGTH_COUNT; ++strength) {
            for (unsigned i = 0; i < PIXELS; ++i) {
                const int bright = i >= PIXELS * 3 / 4;
                hdr[i] = bright ? 15800u : scenes[scene].shadow;
                yuyv[2 * i] = bright ? scenes[scene].light : 110u;
                yuyv[2 * i + 1] = 128u;
            }
            uhdr_metadata_t meta;
            uhdr_hires_build_yuyv_with_strength(hdr, yuyv, WIDTH, HEIGHT, 15871u,
                                               (enum fpl_hdr_strength)strength, &meta);
            if (fabsf(meta.gain_map_max - scenes[scene].expected[strength]) > 1e-5f ||
                meta.hdr_capacity_max != meta.gain_map_max || yuyv[0] != 0u)
                return -1;
            if (strength == FPL_HDR_STRENGTH_MILD)
                memcpy(mild, yuyv, sizeof mild);
            else if (memcmp(mild, yuyv, sizeof mild))
                return -1;
        }
    }
    printf("[test_hires_strength] scene limits, metadata-only scaling and dark pixels passed\n");
    return 0;
}

int main(void)
{
    if (test_math() != 0) { fprintf(stderr, "FAIL: test_math\n"); return 1; }
    if (test_jpeg_enc() != 0) { fprintf(stderr, "FAIL: test_jpeg_enc\n"); return 1; }
    if (test_mux_scatter() != 0) { fprintf(stderr, "FAIL: test_mux_scatter\n"); return 1; }
    if (test_bayer_be14_prb2() != 0) { fprintf(stderr, "FAIL: test_bayer_be14_prb2\n"); return 1; }
    if (test_mux_5node_fpl() != 0) { fprintf(stderr, "FAIL: test_mux_5node_fpl\n"); return 1; }
    if (test_bf_apl_limiter() != 0) { fprintf(stderr, "FAIL: test_bf_apl_limiter\n"); return 1; }
    if (test_isp_sdr_cropped_scaled() != 0) { fprintf(stderr, "FAIL: test_isp_sdr_cropped_scaled\n"); return 1; }
    if (test_hires_2384_bf_parity() != 0) { fprintf(stderr, "FAIL: test_hires_2384_bf_parity\n"); return 1; }
    if (test_hires_spike_damping() != 0) { fprintf(stderr, "FAIL: test_hires_spike_damping\n"); return 1; }
    if (test_hires_strength() != 0) { fprintf(stderr, "FAIL: test_hires_strength\n"); return 1; }
    if (bench_61mp() != 0) { fprintf(stderr, "FAIL: bench_61mp\n"); return 1; }
    if (bench_61mp_bayer_be_scale(8u) != 0) { fprintf(stderr, "FAIL: bench_61mp_bayer_be s=8\n"); return 1; }
    if (bench_61mp_bayer_be_scale(16u) != 0) { fprintf(stderr, "FAIL: bench_61mp_bayer_be s=16\n"); return 1; }
    if (bench_61mp_bayer_be_scale(32u) != 0) { fprintf(stderr, "FAIL: bench_61mp_bayer_be s=32\n"); return 1; }
    printf("ALL HOST C TESTS PASSED\n");
    return 0;
}
