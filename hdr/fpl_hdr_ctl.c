#define _POSIX_C_SOURCE 200809L
#include <libusb.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "capture_modes.h"

enum {
    CMD_PING        = 0,
    CMD_READ_WINDOW = 7,
    CMD_WINDOWS     = 9,
    CMD_BEGIN       = 10,
    CMD_CHUNK       = 11,
    CMD_SEAL        = 12,
    CMD_ABORT       = 13,
    CMD_LOAD        = 15,
    CMD_STOP        = 16,
    CMD_STATUS      = 17,
    CMD_READ_MODULE = 19,
    CMD_IDENTITY    = 63,
    CMD_RETIRE      = 64
};

enum {
    FRAME_SMALL      = 64,
    FRAME_LARGE      = 1024,
    HDR_BYTES        = 20,
    USB_TIMEOUT_MS   = 2000,
    FPM_MAGIC        = 0x314d5046u,
    FPM_MAX_BYTES    = 524288u,
    STAGING_MAX      = 2097152u,
    DIAG_MAGIC       = 0x444d4846u
};

static uint32_t crc32_ieee(const uint8_t *buf, size_t len)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (unsigned b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return ~crc;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint8_t *read_file_bytes(const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_len = (size_t)sz;
    return buf;
}

static int validate_fpm(const uint8_t *data, size_t len, uint32_t *out_diag_off)
{
    if (!data || len < 32u || len > STAGING_MAX || (len & 3u)) {
        fprintf(stderr, "Invalid FPM length: %zu\n", len);
        return -1;
    }
    uint32_t magic   = rd32(data + 0);
    uint32_t version = rd32(data + 4);
    uint32_t oldbase = rd32(data + 8);
    uint32_t img_sz  = rd32(data + 12);
    uint32_t fixups  = rd32(data + 16);
    uint32_t entry   = rd32(data + 20);
    uint32_t diag    = rd32(data + 24);
    uint32_t restart = rd32(data + 28);

    if (magic != FPM_MAGIC || (version != 1u && version != 2u) || oldbase != 0x10000000u ||
        img_sz < 128u || img_sz > FPM_MAX_BYTES || (img_sz & 3u) || fixups > 4096u ||
        len != 32u + img_sz + fixups * 16u ||
        entry >= img_sz || (entry & 3u) || diag > img_sz - 128u || (diag & 3u) ||
        (version == 2u && (!restart || restart >= img_sz || (restart & 3u) || restart == entry))) {
        fprintf(stderr, "Invalid FPM header (magic=%#x ver=%u img=%u fixups=%u)\n",
                magic, version, img_sz, fixups);
        return -1;
    }
    if (rd32(data + 32u + diag) != DIAG_MAGIC) {
        fprintf(stderr, "Missing FHMD diagnostic magic at diag offset %#x\n", diag);
        return -1;
    }
    if (out_diag_off)
        *out_diag_off = diag;
    return 0;
}

static int usb_exchange(libusb_device_handle *h, uint8_t cmd,
                        const uint8_t *req, size_t req_len,
                        uint8_t *rep, size_t rep_cap, size_t *out_rep_len)
{
    int wire = (cmd == CMD_CHUNK || cmd == CMD_READ_MODULE) ? FRAME_LARGE : FRAME_SMALL;
    if (req_len > (size_t)(wire - HDR_BYTES))
        return -1;

    struct timespec ts = {0};
    timespec_get(&ts, TIME_UTC);
    uint32_t seq = (uint32_t)ts.tv_sec ^ ((uint32_t)ts.tv_nsec << 3);

    uint8_t frame[FRAME_LARGE] = {0};
    memcpy(frame, "FPSH", 4);
    frame[4] = (wire == FRAME_LARGE) ? 2 : 1;
    frame[5] = cmd;
    wr16(frame + 6, 0);
    wr32(frame + 8, seq);
    wr16(frame + 12, (uint16_t)req_len);
    wr16(frame + 14, 0);
    if (req_len > 0)
        memcpy(frame + HDR_BYTES, req, req_len);
    wr32(frame + 16, crc32_ieee(frame, (size_t)wire));

    int xfer = 0;
    int r = libusb_bulk_transfer(h, 0x01, frame, wire, &xfer, USB_TIMEOUT_MS);
    if (r != 0 || xfer != wire) {
        fprintf(stderr, "USB OUT cmd %u failed: %s (%d/%d)\n",
                cmd, r ? libusb_error_name(r) : "short", xfer, wire);
        return -1;
    }

    uint8_t in[FRAME_LARGE] = {0};
    xfer = 0;
    r = libusb_bulk_transfer(h, 0x82, in, wire, &xfer, USB_TIMEOUT_MS);
    if (r != 0 || xfer != wire) {
        fprintf(stderr, "USB IN cmd %u failed: %s (%d/%d)\n",
                cmd, r ? libusb_error_name(r) : "short", xfer, wire);
        return -1;
    }

    uint32_t got_crc = rd32(in + 16);
    wr32(in + 16, 0);
    if (memcmp(in, "FPSH", 4) != 0 || in[4] != frame[4] || in[5] != cmd ||
        rd16(in + 6) != 0 || rd32(in + 8) != seq ||
        crc32_ieee(in, (size_t)wire) != got_crc) {
        fprintf(stderr, "USB reply framing/CRC mismatch on cmd %u\n", cmd);
        return -1;
    }
    uint16_t status = rd16(in + 14);
    uint16_t sz = rd16(in + 12);
    if (status != 0 || sz > (uint16_t)(wire - HDR_BYTES)) {
        fprintf(stderr, "Camera rejected cmd %u (status=%u)\n", cmd, status);
        return -1;
    }
    if (rep && sz > 0) {
        size_t copy = sz < rep_cap ? sz : rep_cap;
        memcpy(rep, in + HDR_BYTES, copy);
    }
    if (out_rep_len)
        *out_rep_len = sz;
    return 0;
}

static int get_status(libusb_device_handle *h, uint8_t cmd, uint32_t out[4])
{
    uint8_t rep[16];
    size_t n = 0;
    if (usb_exchange(h, cmd, NULL, 0, rep, sizeof(rep), &n) != 0 || n != 16u)
        return -1;
    for (int i = 0; i < 4; ++i)
        out[i] = rd32(rep + i * 4);
    return 0;
}

static const char *slot_state_name(uint32_t st)
{
    static const char *const names[] = {
        "empty", "loading", "running", "stopping",
        "stopped", "failed", "quarantined", "retiring"
    };
    return st < (sizeof(names) / sizeof(names[0])) ? names[st] : "unknown";
}

static int upload_data(libusb_device_handle *h, const uint8_t *data, size_t len)
{
    uint32_t crc = crc32_ieee(data, len);
    uint8_t req[8], rep[16];
    size_t n = 0;
    wr32(req + 0, (uint32_t)len);
    wr32(req + 4, crc);
    if (usb_exchange(h, CMD_BEGIN, req, 8, rep, sizeof(rep), &n) != 0 ||
        n != 4u || rd32(rep) != 0x31475055u) {
        fprintf(stderr, "CMD_BEGIN failed\n");
        return -1;
    }

    for (size_t off = 0; off < len; off += 1000u) {
        size_t part = len - off;
        if (part > 1000u) part = 1000u;
        uint8_t creq[1004];
        wr32(creq, (uint32_t)off);
        memcpy(creq + 4, data + off, part);
        if (usb_exchange(h, CMD_CHUNK, creq, 4u + part, rep, sizeof(rep), &n) != 0 ||
            n != 4u || rd32(rep) != (uint32_t)(off + part)) {
            (void)usb_exchange(h, CMD_ABORT, NULL, 0, NULL, 0, NULL);
            return -1;
        }
    }

    for (;;) {
        if (usb_exchange(h, CMD_SEAL, NULL, 0, rep, sizeof(rep), &n) != 0 || n != 12u) {
            (void)usb_exchange(h, CMD_ABORT, NULL, 0, NULL, 0, NULL);
            return -1;
        }
        uint32_t checked = rd32(rep + 0);
        uint32_t got_crc = rd32(rep + 4);
        uint32_t state = rd32(rep + 8);
        if (state == 2u && checked == len) {
            if (got_crc != crc) {
                fprintf(stderr, "Camera upload CRC mismatch\n");
                return -1;
            }
            return 0;
        }
        if (state != 4u || checked >= len) {
            fprintf(stderr, "Upload seal failed (state=%u checked=%u)\n", state, checked);
            (void)usb_exchange(h, CMD_ABORT, NULL, 0, NULL, 0, NULL);
            return -1;
        }
    }
}

static int cmd_load(libusb_device_handle *h, const char *path)
{
    size_t len = 0;
    uint8_t *data = read_file_bytes(path, &len);
    if (!data) return -1;
    if (validate_fpm(data, len, NULL) != 0) { free(data); return -1; }

    uint32_t st[4];
    if (get_status(h, CMD_STATUS, st) != 0) { free(data); return -1; }
    if (st[0] >= 4u || (st[0] && st[1] != 4u)) {
        fprintf(stderr, "Camera slot not ready (used=%u state=%s). Run --stop-and-reclaim first.\n",
                st[0], slot_state_name(st[1]));
        free(data);
        return -1;
    }

    int rc = upload_data(h, data, len);
    free(data);
    if (rc != 0) return -1;

    uint32_t res[4];
    if (get_status(h, CMD_LOAD, res) != 0) return -1;
    printf("loaded: slots-used=%u state=%s base=0x%08x err=%u\n",
           res[0], slot_state_name(res[1]), res[2], res[3]);
    return (res[1] == 2u && res[3] == 0u) ? 0 : -1;
}

static int cmd_stop_and_reclaim(libusb_device_handle *h)
{
    for (int iter = 0; iter < 60; ++iter) {
        uint32_t st[4];
        if (get_status(h, CMD_STATUS, st) != 0) return -1;
        if (st[0] == 0u) {
            printf("reclaimed: slots-used=0 state=empty\n");
            return 0;
        }
        if (st[1] == 4u) {
            uint32_t id[4];
            if (get_status(h, CMD_IDENTITY, id) != 0 || !id[3]) return -1;
            uint8_t req[8], rep[16];
            size_t n = 0;
            wr32(req + 0, id[2]);
            wr32(req + 4, id[3]);
            if (usb_exchange(h, CMD_RETIRE, req, 8, rep, sizeof(rep), &n) != 0 || n != 16u)
                return -1;
            uint32_t after[4];
            if (get_status(h, CMD_STATUS, after) != 0) return -1;
            printf("reclaimed: slots-used=%u state=%s\n", after[0], slot_state_name(after[1]));
            return (after[0] == st[0] - 1u) ? 0 : -1;
        }
        (void)usb_exchange(h, CMD_STOP, NULL, 0, NULL, 0, NULL);
        const struct timespec pause = {0, 100000000};
        nanosleep(&pause, NULL);
    }
    fprintf(stderr, "Timed out stopping/reclaiming slot\n");
    return -1;
}

static int read_window_span(libusb_device_handle *h, uint32_t base, uint8_t *dst, uint32_t bytes)
{
    for (uint32_t off = 0; off < bytes;) {
        uint32_t chunk = bytes - off;
        if (chunk > 36u) chunk = 36u;
        uint8_t req[8], rep[44];
        size_t n = 0;
        wr32(req + 0, base + off);
        wr32(req + 4, chunk);
        if (usb_exchange(h, CMD_READ_WINDOW, req, 8, rep, sizeof(rep), &n) != 0 ||
            n != 8u + chunk)
            return -1;
        memcpy(dst + off, rep + 8, chunk);
        off += chunk;
    }
    return 0;
}

static int cmd_diag(libusb_device_handle *h, const char *path)
{
    size_t len = 0;
    uint32_t diag_off = 0;
    uint8_t *data = read_file_bytes(path, &len);
    if (!data) return -1;
    if (validate_fpm(data, len, &diag_off) != 0) { free(data); return -1; }
    free(data);

    uint32_t st[4];
    if (get_status(h, CMD_STATUS, st) != 0) return -1;
    if (!st[0]) {
        fprintf(stderr, "No plugin loaded\n");
        return -1;
    }

    uint8_t raw[128] = {0};
    if (st[1] == 4u) {
        uint8_t req[8], rep[256];
        size_t n = 0;
        wr32(req + 0, diag_off);
        wr32(req + 4, 128u);
        if (usb_exchange(h, CMD_READ_MODULE, req, 8, rep, sizeof(rep), &n) != 0 || n != 136u)
            return -1;
        memcpy(raw, rep + 8, 128u);
    } else {
        uint8_t snap[48];
        size_t n = 0;
        if (usb_exchange(h, CMD_WINDOWS, NULL, 0, snap, sizeof(snap), &n) != 0 || n < 44u)
            return -1;
        uint32_t cnt = rd32(snap + 4);
        if (cnt != 4u || rd32(snap + 12 + 3 * 8 + 4) != 656u) {
            fprintf(stderr, "Running module diag window unavailable (stop module first)\n");
            return -1;
        }
        uint32_t win3_base = rd32(snap + 12 + 3 * 8);
        if (read_window_span(h, win3_base + 132u * 4u, raw, 128u) != 0)
            return -1;
    }

    uint32_t d[32];
    for (int i = 0; i < 32; ++i)
        d[i] = rd32(raw + i * 4);
    if (d[0] != DIAG_MAGIC) {
        fprintf(stderr, "Unexpected diag magic: 0x%08x\n", d[0]);
        return -1;
    }

    if ((d[2] & 0xffff0000u) == FPL_HDR_QUALITY_DIAG_TAG) {
        printf("diag: status=%u\n", d[1]);
        const uint32_t factory_quality = (d[2] >> 8) & 0xffu;
        if (factory_quality == FPL_HDR_QUALITY_UNKNOWN)
            printf("capture: sequence=%u factory_quality=unknown hdr_mode=%u\n", d[4], d[2] & 0xffu);
        else
            printf("capture: sequence=%u factory_quality=%u hdr_mode=%u\n",
                   d[4], factory_quality, d[2] & 0xffu);
    } else {
        printf("diag: status=%u err=%u\n", d[1], d[2]);
    }
    printf("hooks: scope=%u still=%u bayer=%u stage2=%u producer=%u wait=%u encoder=%u writer=%u uhdr_muxed=%u\n",
           d[3], d[4], d[5], d[6], d[7], d[8], d[9], d[10], d[11]);
    printf("producer: cpu=0x%08x w=%u h=%u pitch=%u fmt=%u d3=0x%08x\n",
           d[12], d[13] & 0xffffu, d[13] >> 16, d[14] & 0xffffu, d[14] >> 16, d[15]);
    printf("encoder: total=%ux%u crop=%ux%u yuv=0x%08x jpeg=0x%08x\n",
           d[16] & 0xffffu, d[16] >> 16, d[17] & 0xffffu, d[17] >> 16, d[18], d[19]);
    printf("writer: nodes=%u total_bytes=%u head_magic=0x%08x tail_tag=0x%08x\n",
           d[20], d[21], d[22], d[23]);
    printf("timing_us: hdr=%u sdr=%u finalize=%u jpeg_enc=%u | gm_jpg=%u B | gain_max=%.3f EV\n",
           d[24], d[25], d[26], d[27], d[28], (double)d[29] / 1000.0);
    printf("work_buf: addr=0x%08x bytes=%u\n", d[30], d[31]);
    return 0;
}

static int parse_symbol_offset(const char *json_path, const char *sym, uint32_t *out_off)
{
    size_t len = 0;
    uint8_t *buf = read_file_bytes(json_path, &len);
    if (!buf) return -1;
    char *txt = malloc(len + 1u);
    if (!txt) { free(buf); return -1; }
    memcpy(txt, buf, len);
    txt[len] = '\0';
    free(buf);

    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", sym);
    const char *p = strstr(txt, pat);
    if (!p) { free(txt); return -1; }
    p = strchr(p, ':');
    if (!p) { free(txt); return -1; }
    unsigned long val = strtoul(p + 1, NULL, 0);
    *out_off = (uint32_t)val;
    free(txt);
    return 0;
}

static int cmd_dump_probe(libusb_device_handle *h, const char *sym_json)
{
    uint32_t off = 0;
    if (parse_symbol_offset(sym_json, "fpl_probe_capture", &off) != 0) {
        fprintf(stderr, "Cannot find fpl_probe_capture in %s\n", sym_json);
        return -1;
    }
    uint32_t st[4];
    if (get_status(h, CMD_STATUS, st) != 0 || !st[0]) {
        fprintf(stderr, "No plugin loaded\n");
        return -1;
    }
    if (st[1] != 4u) {
        for (int i = 0; i < 40; ++i) {
            (void)usb_exchange(h, CMD_STOP, NULL, 0, NULL, 0, NULL);
            if (get_status(h, CMD_STATUS, st) == 0 && st[1] == 4u)
                break;
            const struct timespec pause = {0, 100000000};
            nanosleep(&pause, NULL);
        }
        if (st[1] != 4u) {
            fprintf(stderr, "Could not stop plugin for probe readback (state=%s)\n",
                    slot_state_name(st[1]));
            return -1;
        }
    }

    uint8_t raw[4096];
    for (uint32_t pos = 0; pos < 4096u;) {
        uint32_t chunk = 4096u - pos;
        if (chunk > 512u) chunk = 512u;
        uint8_t req[8], rep[600];
        size_t n = 0;
        wr32(req + 0, off + pos);
        wr32(req + 4, chunk);
        if (usb_exchange(h, CMD_READ_MODULE, req, 8, rep, sizeof(rep), &n) != 0 ||
            n != 8u + chunk) {
            fprintf(stderr, "CMD_READ_MODULE failed at +%u\n", pos);
            return -1;
        }
        memcpy(raw + pos, rep + 8, chunk);
        pos += chunk;
    }

    uint32_t w[1024];
    for (int i = 0; i < 1024; ++i)
        w[i] = rd32(raw + i * 4);
    if (w[0] == 0x50524231u) {
        printf("PRB1 events=%u hdr_sample=%u yuv_sample=%u\n", w[1], w[2], w[3]);
        printf("stage2_params: %08x %08x %08x %08x %08x %08x %08x %08x\n",
               w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11]);
        printf("encoder_desc:  total=%ux%u crop=%ux%u@(%u,%u) [6]=%08x yuv_hdl=%08x\n",
               w[12], w[13], w[16], w[17], w[14], w[15], w[18], w[19]);
        printf("writer_lens:   %u %u %u %u %u %u %u %u\n",
               w[20], w[21], w[22], w[23], w[24], w[25], w[26], w[27]);
        if (w[2]) {
            printf("hdr_sample_meta: cpu=0x%08x w=%u h=%u pitch=%u d0..3=%08x %08x %08x %08x\n",
                   w[28], w[29], w[30], w[31], w[32], w[33], w[34], w[35]);
            printf("hdr_bytes[0..63]:");
            for (int i = 0; i < 16; ++i) printf(" %08x", w[36 + i]);
            printf("\n");
        }
        if (w[3]) {
            printf("yuv_bytes[0..63]:");
            for (int i = 0; i < 16; ++i) printf(" %08x", w[100 + i]);
            printf("\n");
        }
        uint32_t total = w[1] < 128u ? w[1] : 128u;
        uint32_t start = w[1] > 128u ? (w[1] - 128u) : 0u;
        static const char *const tags[] = {
            "?", "scope", "still", "bayer", "stage2", "producer", "wait", "encoder", "writer"
        };
        for (uint32_t idx = start; idx < w[1] && idx < start + total; ++idx) {
            uint32_t s = 164u + (idx & 127u) * 6u;
            uint32_t t = w[s + 0u];
            const char *tname = (t < 9u) ? tags[t] : "?";
            printf("  ev[%3u] t=%10uus %-8s %08x %08x %08x %08x\n",
                   idx, w[s + 1u], tname, w[s + 2u], w[s + 3u], w[s + 4u], w[s + 5u]);
        }
        return 0;
    }
    if (w[0] != 0x50524232u) {
        fprintf(stderr, "Unexpected probe magic: 0x%08x\n", w[0]);
        return -1;
    }

    uint32_t mask = w[2];
    printf("PRB2 events=%u mask=0x%02x prod_lr=0x%08x\n", w[1], mask, w[3]);
    if (mask & 0x01u) {
        printf("producer d[0..16]:");
        for (int i = 0; i < 17; ++i) printf(" %08x", w[4 + i]);
        printf("\nprod_bytes[+0]:     ");
        for (int i = 0; i < 16; ++i) printf(" %08x", w[21 + i]);
        printf("\nprod_bytes[+2a2000]:");
        for (int i = 0; i < 16; ++i) printf(" %08x", w[37 + i]);
        printf("\n");
    }
    if (mask & 0x02u) {
        printf("consumer d[0..27]:");
        for (int i = 0; i < 28; ++i) printf("%s%08x", (i % 8 == 0) ? "\n  " : " ", w[53 + i]);
        printf("\n");
    }
    if (mask & 0x04u) {
        uint32_t raw_cpu = 0x40000000u + ((w[81] & 0x3fffffffu) << 2);
        uint32_t yuv_cpu = 0x40000000u + ((w[84] & 0x3fffffffu) << 2);
        uint32_t scr_cpu = 0x40000000u + ((w[114] & 0x3fffffffu) << 2);
        printf("bayer_decoded: raw=0x%08x yuv=0x%08x scr=0x%08x out=%ux%u raw=%ux%u crop=%ux%u\n",
               raw_cpu, yuv_cpu, scr_cpu,
               w[93] & 0xffffu, w[93] >> 16,
               w[97] & 0xffffu, w[97] >> 16,
               w[92] & 0xffffu, w[92] >> 16);
        printf("bayer_req[0..35]:");
        for (int i = 0; i < 36; ++i) printf("%s%08x", (i % 9 == 0) ? "\n  " : " ", w[81 + i]);
        printf("\nraw_bytes[0..63]:");
        for (int i = 0; i < 16; ++i) printf(" %08x", w[117 + i]);
        printf("\n");
    }
    if (mask & 0x08u) {
        printf("encoder_full: total=%ux%u crop=%ux%u@(%u,%u) [6]=%08x yuv_hdl=%08x\n",
               w[133], w[134], w[137], w[138], w[135], w[136], w[139], w[140]);
        printf("yuv_full[0..63]:");
        for (int i = 0; i < 16; ++i) printf(" %08x", w[141 + i]);
        printf("\n");
    }
    if (mask & 0x10u) {
        uint32_t ncnt = w[157];
        printf("writer_jpg nodes=%u\n", ncnt);
        for (uint32_t k = 0; k < ncnt && k < 8u; ++k) {
            printf("  node[%u] len=%u ptr=0x%08x", k, w[158u + k], w[166u + k]);
            if (k < 5u) {
                printf(" head:");
                const uint8_t *hp = raw + (174u + k * 4u) * 4u;
                for (int b = 0; b < 16; ++b) printf(" %02x", hp[b]);
            }
            printf("\n");
        }
        printf("  node0_tail:");
        const uint8_t *t0 = raw + 194u * 4u;
        for (int b = 0; b < 16; ++b) printf(" %02x", t0[b]);
        printf("\n  last_tail: ");
        const uint8_t *tl = raw + 198u * 4u;
        for (int b = 0; b < 16; ++b) printf(" %02x", tl[b]);
        printf("\n");
    }

    uint32_t total = w[1] < 64u ? w[1] : 64u;
    uint32_t start = w[1] > 64u ? (w[1] - 64u) : 0u;
    static const char *const tags[] = {
        "?", "scope", "still", "bayer", "stage2", "producer", "wait", "encoder", "writer", "consumer"
    };
    for (uint32_t idx = start; idx < w[1] && idx < start + total; ++idx) {
        uint32_t s = 256u + (idx & 127u) * 6u;
        uint32_t t = w[s + 0u];
        const char *tname = (t < 10u) ? tags[t] : "?";
        printf("  ev[%3u] t=%10uus %-8s %08x %08x %08x %08x\n",
               idx, w[s + 1u], tname, w[s + 2u], w[s + 3u], w[s + 4u], w[s + 5u]);
    }
    return 0;
}

static int cmd_read_mem(libusb_device_handle *h, uint32_t addr, uint32_t len)
{
    if (!len || len > 256u) {
        fprintf(stderr, "Length must be 1..256\n");
        return -1;
    }
    uint8_t buf[256];
    if (read_window_span(h, addr, buf, len) != 0) {
        fprintf(stderr, "CMD_READ_WINDOW failed at 0x%08x\n", addr);
        return -1;
    }
    printf("0x%08x:", addr);
    for (uint32_t off = 0; off + 4u <= len; off += 4u)
        printf(" 0x%08x", rd32(buf + off));
    for (uint32_t off = len & ~3u; off < len; ++off)
        printf(" %02x", buf[off]);
    printf("\n");
    return 0;
}

static libusb_device_handle *open_fpl(libusb_context **ctx_out)
{
    libusb_context *ctx = NULL;
    if (libusb_init(&ctx) != 0) return NULL;
    libusb_device **devs = NULL;
    ssize_t cnt = libusb_get_device_list(ctx, &devs);
    libusb_device_handle *handle = NULL;
    for (ssize_t i = 0; i < cnt; ++i) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(devs[i], &desc) == 0 &&
            desc.idVendor == 0x1003 && desc.idProduct == 0xc442) {
            if (libusb_open(devs[i], &handle) != 0)
                handle = NULL;
            break;
        }
    }
    if (devs) libusb_free_device_list(devs, 1);
    if (!handle || libusb_claim_interface(handle, 0) != 0) {
        if (handle) libusb_close(handle);
        libusb_exit(ctx);
        fprintf(stderr, "Cannot open/claim SIGMA fp L USB module interface\n");
        return NULL;
    }
    *ctx_out = ctx;
    return handle;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--validate-fpm") == 0) {
        size_t len = 0;
        uint32_t diag = 0;
        uint8_t *data = read_file_bytes(argv[2], &len);
        if (!data) return 1;
        int rc = validate_fpm(data, len, &diag);
        if (rc == 0)
            printf("valid FPM: %s (%zu bytes, img=%u, fixups=%u, diag=0x%x)\n",
                   argv[2], len, rd32(data + 12), rd32(data + 16), diag);
        free(data);
        return rc == 0 ? 0 : 1;
    }

    int mode = 0;
    const char *path = NULL;
    uint32_t mem_addr = 0, mem_len = 0;
    if (argc == 2 && strcmp(argv[1], "--status") == 0) mode = 1;
    else if (argc == 3 && strcmp(argv[1], "--load") == 0) { mode = 2; path = argv[2]; }
    else if (argc == 2 && strcmp(argv[1], "--stop-and-reclaim") == 0) mode = 3;
    else if (argc == 3 && strcmp(argv[1], "--diag") == 0) { mode = 4; path = argv[2]; }
    else if (argc == 3 && strcmp(argv[1], "--dump-probe") == 0) { mode = 5; path = argv[2]; }
    else if (argc == 4 && strcmp(argv[1], "--read-mem") == 0) {
        mode = 6;
        mem_addr = (uint32_t)strtoul(argv[2], NULL, 0);
        mem_len  = (uint32_t)strtoul(argv[3], NULL, 0);
    } else {
        fprintf(stderr,
                "Usage:\n"
                "  fpl_hdr_ctl --validate-fpm <file.fpm>\n"
                "  fpl_hdr_ctl --status\n"
                "  fpl_hdr_ctl --load <file.fpm>\n"
                "  fpl_hdr_ctl --stop-and-reclaim\n"
                "  fpl_hdr_ctl --diag <file.fpm>\n"
                "  fpl_hdr_ctl --dump-probe <symbols.json>\n"
                "  fpl_hdr_ctl --read-mem <addr> <len>\n");
        return 2;
    }

    libusb_context *ctx = NULL;
    libusb_device_handle *h = open_fpl(&ctx);
    if (!h) return 1;

    int rc = -1;
    if (mode == 1) {
        uint32_t st[4];
        rc = get_status(h, CMD_STATUS, st);
        if (rc == 0)
            printf("slots-used=%u top-state=%s base=0x%08x err=%u\n",
                   st[0], slot_state_name(st[1]), st[2], st[3]);
    } else if (mode == 2) {
        rc = cmd_load(h, path);
    } else if (mode == 3) {
        rc = cmd_stop_and_reclaim(h);
    } else if (mode == 4) {
        rc = cmd_diag(h, path);
    } else if (mode == 5) {
        rc = cmd_dump_probe(h, path);
    } else if (mode == 6) {
        rc = cmd_read_mem(h, mem_addr, mem_len);
    }

    libusb_release_interface(h, 0);
    libusb_close(h);
    libusb_exit(ctx);
    return rc == 0 ? 0 : 1;
}
