#import <CoreGraphics/CoreGraphics.h>
#import <CoreImage/CoreImage.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uhdr_gainmap.h"
#include "uhdr_jpeg_enc.h"
#include "uhdr_mux.h"

static uint8_t lin_to_srgb(float lin)
{
    if (lin <= 0.0f) return 0;
    if (lin >= 1.0f) return 255;
    float s = (lin <= 0.0031308f) ? (12.92f * lin)
                                  : (1.055f * powf(lin, 1.0f / 2.4f) - 0.055f);
    int v = (int)(s * 255.0f + 0.5f);
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static NSData *encode_sdr_jpeg(const uint8_t *rgb, uint32_t w, uint32_t h)
{
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGDataProviderRef prov = CGDataProviderCreateWithData(NULL, rgb, (size_t)w * h * 3u, NULL);
    CGImageRef img = CGImageCreate(w, h, 8, 24, (size_t)w * 3u, cs,
                                   kCGBitmapByteOrderDefault | kCGImageAlphaNone,
                                   prov, NULL, false, kCGRenderingIntentDefault);
    NSMutableData *out = [NSMutableData data];
    CGImageDestinationRef dst = CGImageDestinationCreateWithData(
        (__bridge CFMutableDataRef)out, CFSTR("public.jpeg"), 1, NULL);

    /* Include realistic EXIF Make/Model so uhdr_mux tests Exif APP1 preservation */
    NSDictionary *tiff = @{
        (NSString *)kCGImagePropertyTIFFMake : @"SIGMA",
        (NSString *)kCGImagePropertyTIFFModel : @"SIGMA fp L",
    };
    NSDictionary *props = @{
        (NSString *)kCGImageDestinationLossyCompressionQuality : @0.92,
        (NSString *)kCGImagePropertyTIFFDictionary : tiff,
    };
    CGImageDestinationAddImage(dst, img, (__bridge CFDictionaryRef)props);
    bool ok = CGImageDestinationFinalize(dst);
    CFRelease(dst);
    CGImageRelease(img);
    CGDataProviderRelease(prov);
    CGColorSpaceRelease(cs);
    return ok ? out : nil;
}

/* Synthesize linear HDR/SDR canyon-window test pixel (central sunlit highlight ramp
 * framed by dark/midtone sides so BF APL limiter allows ~2.0 EV HDR headroom):
 *   yf in [0.00, 0.50): dark shadows (left) / 15% gray card (right)
 *   yf in [0.50, 1.00], |xf - 0.5| <= 0.14: smooth highlight ramp (0.50 -> 8.0 linear)
 *   yf in [0.50, 1.00], |xf - 0.5| >  0.14: shaded canyon walls (0.04 / 0.15 linear)
 */
static inline void synth_scene_pixel(float xf, float yf, float *r_out, float *g_out, float *b_out)
{
    if (yf >= 0.50f && fabsf(xf - 0.5f) <= 0.12f) {
        float t = (yf - 0.50f) / 0.50f;
        float peak = 0.30f + 7.70f * t * t * t;
        *r_out = peak;
        *g_out = peak * (0.97f - 0.05f * xf);
        *b_out = peak * (0.90f - 0.10f * xf);
    } else {
        float base = (xf < 0.5f) ? 0.03f : 0.15f;
        *r_out = *g_out = *b_out = base;
    }
}

static int run_scene(uint32_t w, uint32_t h, uint32_t scale, const char *out_path)
{
    printf("\n=== Validating %ux%u (scale=%u) -> %s ===\n", w, h, scale, out_path);
    uint8_t *sdr_rgb = malloc((size_t)w * h * 3u);
    uint16_t *hdr_stripe = malloc((size_t)w * 64u * 3u * sizeof(uint16_t));
    size_t ws_bytes = uhdr_gm_workspace_bytes(w, h, scale);
    void *ws = malloc(ws_bytes);
    size_t gm_jpg_cap = 2u * 1024u * 1024u;
    uint8_t *gm_jpg = malloc(gm_jpg_cap);
    if (!sdr_rgb || !hdr_stripe || !ws || !gm_jpg)
        return -1;

    for (uint32_t y = 0; y < h; ++y) {
        float yf = (float)y / (float)(h - 1u);
        uint8_t *row = sdr_rgb + (size_t)y * w * 3u;
        for (uint32_t x = 0; x < w; ++x) {
            float xf = (float)x / (float)(w - 1u);
            float r_lin, g_lin, b_lin;
            synth_scene_pixel(xf, yf, &r_lin, &g_lin, &b_lin);
            /* Soft highlight shoulder compression in SDR (Reinhard-like above 0.75) */
            float sdr_r = (r_lin <= 0.75f) ? r_lin : (0.75f + 0.25f * (r_lin - 0.75f) / (0.25f + (r_lin - 0.75f)));
            float sdr_g = (g_lin <= 0.75f) ? g_lin : (0.75f + 0.25f * (g_lin - 0.75f) / (0.25f + (g_lin - 0.75f)));
            float sdr_b = (b_lin <= 0.75f) ? b_lin : (0.75f + 0.25f * (b_lin - 0.75f) / (0.25f + (b_lin - 0.75f)));

            row[x * 3u + 0u] = lin_to_srgb(sdr_r);
            row[x * 3u + 1u] = lin_to_srgb(sdr_g);
            row[x * 3u + 2u] = lin_to_srgb(sdr_b);
        }
    }

    NSData *sdr_data = encode_sdr_jpeg(sdr_rgb, w, h);
    if (!sdr_data) {
        fprintf(stderr, "Failed to encode SDR JPEG\n");
        return -1;
    }

    uhdr_gm_ctx_t gm;
    if (uhdr_gm_begin(&gm, w, h, scale, ws, ws_bytes) != 0)
        return -1;

    /* Stream 64-line 14-bit RGB HDR stripes (white=16383, black=512, 1.0 linear = 1900 + 512) */
    for (uint32_t y0 = 0; y0 < h; y0 += 64u) {
        uint32_t sh = (y0 + 64u <= h) ? 64u : (h - y0);
        for (uint32_t sy = 0; sy < sh; ++sy) {
            uint32_t y = y0 + sy;
            float yf = (float)y / (float)(h - 1u);
            uint16_t *hrow = hdr_stripe + (size_t)sy * w * 3u;
            for (uint32_t x = 0; x < w; ++x) {
                float xf = (float)x / (float)(w - 1u);
                float r_lin, g_lin, b_lin;
                synth_scene_pixel(xf, yf, &r_lin, &g_lin, &b_lin);
                float rv = 512.0f + r_lin * 1900.0f;
                float gv = 512.0f + g_lin * 1900.0f;
                float bv = 512.0f + b_lin * 1900.0f;
                hrow[x * 3u + 0u] = (uint16_t)(rv > 16383.0f ? 16383.0f : rv);
                hrow[x * 3u + 1u] = (uint16_t)(gv > 16383.0f ? 16383.0f : gv);
                hrow[x * 3u + 2u] = (uint16_t)(bv > 16383.0f ? 16383.0f : bv);
            }
        }
        uhdr_gm_add_hdr_stripe_u16_rgb(&gm, 0, y0, w, sh, hdr_stripe, w, 512u, 16383u);
    }

    uhdr_gm_set_sdr_rgb8(&gm, sdr_rgb, w, h, w * 3u);

    uhdr_metadata_t meta;
    uhdr_gm_finalize(&gm, &meta);

    size_t gm_jpg_len = 0;
    if (uhdr_jpeg_encode_gray8(gm.gm_u8, gm.gm_w, gm.gm_h, gm.gm_w, 92,
                               gm_jpg, gm_jpg_cap, &gm_jpg_len) != 0)
        return -1;

    size_t out_cap = sdr_data.length + gm_jpg_len + 4096u;
    uint8_t *uhdr_buf = malloc(out_cap);
    size_t uhdr_len = 0;
    if (uhdr_mux_contiguous(sdr_data.bytes, sdr_data.length, gm_jpg, gm_jpg_len,
                            &meta, uhdr_buf, out_cap, &uhdr_len) != 0)
        return -1;

    FILE *f = fopen(out_path, "wb");
    if (!f) return -1;
    fwrite(uhdr_buf, 1, uhdr_len, f);
    fclose(f);

    printf("Wrote Ultra HDR JPEG: %zu bytes (primary=%lu B, gm=%zu B, gain_max=%.3f EV)\n",
           uhdr_len, (unsigned long)sdr_data.length, gm_jpg_len, meta.gain_map_max);

    /* Check smoothness on the gain map highlight ramp (x = gm_w/2, y = gm_h/2 .. gm_h-3) */
    uint32_t max_jump = 0;
    for (uint32_t y = gm.gm_h / 2u + 4u; y + 1u < gm.gm_h - 3u; ++y) {
        int a = gm.gm_u8[(size_t)y * gm.gm_w + gm.gm_w / 2u];
        int b = gm.gm_u8[(size_t)(y + 1u) * gm.gm_w + gm.gm_w / 2u];
        int diff = abs(b - a);
        if ((uint32_t)diff > max_jump) max_jump = (uint32_t)diff;
        if (b + 1 < a) {
            fprintf(stderr, "Gain map ramp non-monotone at y=%u: %d -> %d\n", y, a, b);
            return -1;
        }
    }
    uint8_t gm_gray18 = gm.gm_u8[(size_t)(gm.gm_h / 8u) * gm.gm_w + (gm.gm_w * 3u / 4u)];
    uint8_t gm_peak = gm.gm_u8[(size_t)(gm.gm_h - 4u) * gm.gm_w + gm.gm_w / 2u];
    printf("Gain map check: midtone(18%%)=%u, peak=%u, max_row_step=%u\n",
           gm_gray18, gm_peak, max_jump);
    if (gm_gray18 > 4u || gm_peak < 210u || max_jump > 4u)
        return -1;

    /* Validate with Apple ImageIO + CoreImage */
    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:out_path]];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL);
    if (!src) {
        fprintf(stderr, "CGImageSourceCreateWithURL failed\n");
        return -1;
    }

    CFDictionaryRef isoAux = CGImageSourceCopyAuxiliaryDataInfoAtIndex(
        src, 0, kCGImageAuxiliaryDataTypeISOGainMap);
    CFDictionaryRef hdrAux = CGImageSourceCopyAuxiliaryDataInfoAtIndex(
        src, 0, kCGImageAuxiliaryDataTypeHDRGainMap);
    printf("ImageIO Aux: ISOGainMap=%s, HDRGainMap=%s\n",
           isoAux ? "PRESENT" : "null", hdrAux ? "PRESENT" : "null");
    if (!isoAux) {
        fprintf(stderr, "FAILED: Apple ImageIO did not recognize ISOGainMap\n");
        CFRelease(src);
        return -1;
    }
    if (isoAux) {
        NSDictionary *d = (__bridge NSDictionary *)isoAux;
        NSDictionary *auxDesc = d[(__bridge NSString *)kCGImageAuxiliaryDataInfoDataDescription];
        NSLog(@"ISOGainMap description: %@", auxDesc);
        CFRelease(isoAux);
    }
    if (hdrAux) CFRelease(hdrAux);

    /* Verify CoreImage applies the gain map into linear HDR > 1.0 */
    CIImage *ciSdr = [CIImage imageWithContentsOfURL:url options:@{kCIImageExpandToHDR : @NO}];
    CIImage *ciHdr = [CIImage imageWithContentsOfURL:url options:@{kCIImageExpandToHDR : @YES}];
    CIImage *ciGm  = [CIImage imageWithContentsOfURL:url options:@{kCIImageAuxiliaryHDRGainMap : @YES}];
    if (!ciSdr || !ciHdr || !ciGm) {
        fprintf(stderr, "CIImage load failed (sdr=%s hdr=%s gm=%s)\n",
                ciSdr ? "ok" : "null", ciHdr ? "ok" : "null", ciGm ? "ok" : "null");
        CFRelease(src);
        return -1;
    }

    CIContext *ciCtx = [CIContext contextWithOptions:@{kCIContextWorkingFormat : @(kCIFormatRGBAf)}];
    CGColorSpaceRef linCs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);

    float mid_px[4] = {0}, hi_px[4] = {0}, sdr_hi[4] = {0};
    CGRect midRect = CGRectMake(w * 3.0 / 4.0, h * 7.0 / 8.0, 1, 1); /* CIImage y=0 is bottom! */
    CGRect hiRect  = CGRectMake(w / 2.0, 4, 1, 1);
    /* Wait: verify both top (18% gray = y_top=0.125 -> y_ci=0.875) and bottom (peak = y_top=0.99 -> y_ci=4) */
    [ciCtx render:ciHdr toBitmap:mid_px rowBytes:16 bounds:midRect format:kCIFormatRGBAf colorSpace:linCs];
    [ciCtx render:ciHdr toBitmap:hi_px  rowBytes:16 bounds:hiRect  format:kCIFormatRGBAf colorSpace:linCs];
    [ciCtx render:ciSdr toBitmap:sdr_hi rowBytes:16 bounds:hiRect  format:kCIFormatRGBAf colorSpace:linCs];

    printf("CoreImage HDR render: midtone_R=%.3f, peak_SDR_R=%.3f -> peak_HDR_R=%.3f (boost=%.2fx)\n",
           mid_px[0], sdr_hi[0], hi_px[0], hi_px[0] / fmaxf(sdr_hi[0], 1e-4f));

    CGColorSpaceRelease(linCs);
    CFRelease(src);

    if (isnan(hi_px[0]) || hi_px[0] < 3.0f || mid_px[0] > 0.25f) {
        fprintf(stderr, "CoreImage HDR reconstruction check failed!\n");
        return -1;
    }

    if (w == 1920 && h == 1280) {
        /* Test exact fp L 5-node scatter layout:
         * split sdr_data before first DQT/SOF0 into APP1(nodes 0..2) + APP3(node 3) + bitstream(node 4) */
        const uint8_t *sd = (const uint8_t *)sdr_data.bytes;
        size_t slen = sdr_data.length;
        size_t sof_off = uhdr_mux_find_insert_offset(sd, slen);
        size_t a3_len = 32u;
        size_t prefix_len = sof_off + a3_len;
        size_t body_len = slen - sof_off;
        size_t total_orig = prefix_len + body_len;

        uhdr_mux_scratch_t sc;
        if (uhdr_mux_build_meta_blocks(total_orig, prefix_len, gm_jpg_len, &meta, &sc) != 0)
            return -1;

        size_t total5 = total_orig + sc.primary_meta_len + sc.gm_meta_len + (gm_jpg_len - 2u);
        uint8_t *buf5 = malloc(total5);
        uint8_t app3[32] = {0xffu, 0xe3u, 0x00u, 0x1eu, 'S','I','G','M','A','_','M','K','N'};
        size_t q = 0;
        memcpy(buf5 + q, sd, sof_off); q += sof_off;
        memcpy(buf5 + q, app3, a3_len); q += a3_len;
        memcpy(buf5 + q, sc.primary_meta, sc.primary_meta_len); q += sc.primary_meta_len;
        memcpy(buf5 + q, sd + sof_off, body_len); q += body_len;
        memcpy(buf5 + q, sc.gm_meta, sc.gm_meta_len); q += sc.gm_meta_len;
        memcpy(buf5 + q, gm_jpg + 2u, gm_jpg_len - 2u); q += (gm_jpg_len - 2u);

        FILE *f5 = fopen("/tmp/test_uhdr_5node.jpg", "wb");
        if (!f5) return -1;
        fwrite(buf5, 1, q, f5);
        fclose(f5);
        free(buf5);
        printf("Wrote 3-channel fp L 5-node splice: %zu bytes -> /tmp/test_uhdr_5node.jpg\n", q);
    }

    free(uhdr_buf);
    free(gm_jpg);
    free(ws);
    free(hdr_stripe);
    free(sdr_rgb);
    return 0;
}

static int validate_file(const char *path)
{
    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
    CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)url, NULL);
    if (!src) {
        fprintf(stderr, "CGImageSourceCreateWithURL failed for %s\n", path);
        return -1;
    }
    CFDictionaryRef isoAux = CGImageSourceCopyAuxiliaryDataInfoAtIndex(
        src, 0, kCGImageAuxiliaryDataTypeISOGainMap);
    CFDictionaryRef hdrAux = CGImageSourceCopyAuxiliaryDataInfoAtIndex(
        src, 0, kCGImageAuxiliaryDataTypeHDRGainMap);
    printf("External ImageIO check (%s): ISOGainMap=%s, HDRGainMap=%s\n",
           path, isoAux ? "PRESENT" : "null", hdrAux ? "PRESENT" : "null");
    if (!isoAux) {
        fprintf(stderr, "FAILED: Apple ImageIO did not recognize ISOGainMap in %s\n", path);
        if (hdrAux) CFRelease(hdrAux);
        CFRelease(src);
        return -1;
    }
    NSDictionary *d = (__bridge NSDictionary *)isoAux;
    NSLog(@"ISOGainMap description: %@", d[(__bridge NSString *)kCGImageAuxiliaryDataInfoDataDescription]);
    CFRelease(isoAux);
    if (hdrAux) CFRelease(hdrAux);

    CIImage *ciSdr = [CIImage imageWithContentsOfURL:url options:@{kCIImageExpandToHDR : @NO}];
    CIImage *ciHdr = [CIImage imageWithContentsOfURL:url options:@{kCIImageExpandToHDR : @YES}];
    CIImage *ciGm  = [CIImage imageWithContentsOfURL:url options:@{kCIImageAuxiliaryHDRGainMap : @YES}];
    CFRelease(src);
    if (!ciSdr || !ciHdr || !ciGm) {
        fprintf(stderr, "CIImage load failed (sdr=%s hdr=%s gm=%s)\n",
                ciSdr ? "ok" : "null", ciHdr ? "ok" : "null", ciGm ? "ok" : "null");
        return -1;
    }
    printf("CoreImage load ok: extent=%.0fx%.0f gm=%.0fx%.0f\n",
           ciHdr.extent.size.width, ciHdr.extent.size.height,
           ciGm.extent.size.width, ciGm.extent.size.height);
    return 0;
}

static int verify_hires_3ch_gainmap(const char *out_path)
{
    const uint32_t w = 9520u, h = 6328u, gm_w = 2384u, gm_h = 1584u;
    printf("\n=== Validating hires 3ch YCbCr %ux%u (4K/BF parity) -> %s ===\n", gm_w, gm_h, out_path);

    uint8_t *sdr_rgb = malloc((size_t)w * h * 3u);
    uint8_t *gm_sdr_rgb = malloc((size_t)gm_w * gm_h * 3u);
    uint16_t *hdr_u16 = malloc((size_t)gm_w * gm_h * sizeof(uint16_t));
    uint8_t *yuv_inout = malloc((size_t)gm_w * gm_h * 2u);
    if (!sdr_rgb || !gm_sdr_rgb || !hdr_u16 || !yuv_inout) return -1;

    for (uint32_t y = 0; y < h; ++y) {
        float yf = (float)y / (float)(h - 1u);
        uint8_t *row = sdr_rgb + (size_t)y * w * 3u;
        for (uint32_t x = 0; x < w; ++x) {
            float xf = (float)x / (float)(w - 1u);
            float rl, gl, bl;
            synth_scene_pixel(xf, yf, &rl, &gl, &bl);
            float sr = (rl <= 0.75f) ? rl : (0.75f + 0.25f * (rl - 0.75f) / (0.25f + (rl - 0.75f)));
            float sg = (gl <= 0.75f) ? gl : (0.75f + 0.25f * (gl - 0.75f) / (0.25f + (gl - 0.75f)));
            float sb = (bl <= 0.75f) ? bl : (0.75f + 0.25f * (bl - 0.75f) / (0.25f + (bl - 0.75f)));
            row[x * 3u + 0u] = lin_to_srgb(sr);
            row[x * 3u + 1u] = lin_to_srgb(sg);
            row[x * 3u + 2u] = lin_to_srgb(sb);
        }
    }
    NSData *primary_data = encode_sdr_jpeg(sdr_rgb, w, h);
    free(sdr_rgb);
    if (!primary_data) return -1;

    for (uint32_t by = 0; by < gm_h; ++by) {
        float yf = ((float)by + 0.5f) / (float)gm_h;
        uint8_t *yrow = yuv_inout + (size_t)by * gm_w * 2u;
        for (uint32_t bx = 0; bx < gm_w; ++bx) {
            float xf = ((float)bx + 0.5f) / (float)gm_w;
            float rl, gl, bl;
            synth_scene_pixel(xf, yf, &rl, &gl, &bl);
            float sr = (rl <= 0.75f) ? rl : (0.75f + 0.25f * (rl - 0.75f) / (0.25f + (rl - 0.75f)));
            float sg = (gl <= 0.75f) ? gl : (0.75f + 0.25f * (gl - 0.75f) / (0.25f + (gl - 0.75f)));
            float sb = (bl <= 0.75f) ? bl : (0.75f + 0.25f * (bl - 0.75f) / (0.25f + (bl - 0.75f)));
            float sy = 0.299f * sr + 0.587f * sg + 0.114f * sb;
            float hl = 0.2126f * rl + 0.7152f * gl + 0.0722f * bl;
            float mx = rl > gl ? rl : gl;
            if (bl > mx) mx = bl;
            float hluma = 0.85f * hl + 0.15f * mx;
            float v = hluma * 1900.0f;
            if (v > 15871.0f) v = 15871.0f;
            hdr_u16[(size_t)by * gm_w + bx] = (uint16_t)(v + 0.5f);
            yrow[bx * 2u + 0u] = lin_to_srgb(sy <= 1.0f ? sy : 1.0f);
            yrow[bx * 2u + 1u] = 128u;
        }
    }

    uhdr_metadata_t meta;
    uhdr_hires_build_yuyv_inplace(hdr_u16, yuv_inout, gm_w, gm_h, 15871u, &meta);
    for (size_t k = 0; k < (size_t)gm_w * gm_h; ++k) {
        uint8_t gv = yuv_inout[k * 2u];
        gm_sdr_rgb[k * 3u + 0u] = gv;
        gm_sdr_rgb[k * 3u + 1u] = gv;
        gm_sdr_rgb[k * 3u + 2u] = gv;
    }
    NSData *gm_data = encode_sdr_jpeg(gm_sdr_rgb, gm_w, gm_h);
    free(gm_sdr_rgb);
    free(hdr_u16);
    free(yuv_inout);
    if (!gm_data) return -1;

    size_t out_cap = primary_data.length + gm_data.length + 4096u;
    uint8_t *uhdr_buf = malloc(out_cap);
    size_t uhdr_len = 0;
    if (uhdr_mux_contiguous(primary_data.bytes, primary_data.length,
                            gm_data.bytes, gm_data.length, &meta,
                            uhdr_buf, out_cap, &uhdr_len) != 0)
        return -1;
    FILE *f = fopen(out_path, "wb");
    if (!f) return -1;
    fwrite(uhdr_buf, 1, uhdr_len, f);
    fclose(f);
    free(uhdr_buf);
    printf("Wrote hires 3ch Ultra HDR JPEG: %zu B (gm=%lu B, gain_max=%.3f EV)\n",
           uhdr_len, (unsigned long)gm_data.length, meta.gain_map_max);

    if (validate_file(out_path) != 0)
        return -1;

    NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:out_path]];
    CIImage *ciHdr = [CIImage imageWithContentsOfURL:url options:@{kCIImageExpandToHDR : @YES}];
    CIContext *ciCtx = [CIContext contextWithOptions:nil];
    CGColorSpaceRef linCs = CGColorSpaceCreateWithName(kCGColorSpaceExtendedLinearSRGB);
    float mid_px[4] = {0}, hi_px[4] = {0};
    [ciCtx render:ciHdr toBitmap:mid_px rowBytes:16 bounds:CGRectMake(w * 3.0 / 4.0, h * 7.0 / 8.0, 1, 1) format:kCIFormatRGBAf colorSpace:linCs];
    [ciCtx render:ciHdr toBitmap:hi_px  rowBytes:16 bounds:CGRectMake(w / 2.0, 4, 1, 1) format:kCIFormatRGBAf colorSpace:linCs];
    CGColorSpaceRelease(linCs);
    printf("CoreImage hires 3ch HDR render: midtone_R=%.3f, peak_HDR_R=%.3f\n", mid_px[0], hi_px[0]);
    if (isnan(hi_px[0]) || hi_px[0] < 3.0f || mid_px[0] > 0.25f)
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (argc > 1) {
            for (int i = 1; i < argc; ++i) {
                if (validate_file(argv[i]) != 0)
                    return 1;
            }
            printf("\nEXTERNAL FILE MACOS IMAGEIO / COREIMAGE VALIDATION PASSED\n");
            return 0;
        }
        if (run_scene(1920, 1280, 4, "/Users/willy/.gemini/antigravity/brain/1d4886e1-c9a3-43e5-809a-d796539fb5a0/scratch/test_1920_uhdr.jpg") != 0)
            return 1;
        if (run_scene(9520, 6328, 8, "/Users/willy/.gemini/antigravity/brain/1d4886e1-c9a3-43e5-809a-d796539fb5a0/scratch/test_61mp_uhdr.jpg") != 0)
            return 1;
        if (verify_hires_3ch_gainmap("/Users/willy/.gemini/antigravity/brain/1d4886e1-c9a3-43e5-809a-d796539fb5a0/scratch/test_hires_3ch_uhdr.jpg") != 0)
            return 1;
        printf("\nALL MACOS IMAGEIO / COREIMAGE HDR VALIDATIONS PASSED\n");
    }
    return 0;
}
