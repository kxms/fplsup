#define _POSIX_C_SOURCE 200809L
#include <libusb.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "resident/fpl-usb-debug/boot_timing.h"

enum camera_mode { MODE_OTHER, MODE_PTP, MODE_MODULE };
enum usb_query { DESCRIBE, PING, SLOT_STATUS, STOP_MODULE, RECLAIM, STOP_AND_RECLAIM,
                 BOOT_TIMING, LUT_BOOT_REPORT };
enum usb_command {
    CMD_PING = 0, CMD_STOP_MODULE = 16, CMD_SLOTS = 17, CMD_JOB_STATUS = 21,
    CMD_IDENTITY = 63, CMD_RETIRE = 64, CMD_READ_WINDOW = 7, CMD_WINDOWS = 9
};
enum { FRAME_BYTES = 64, LARGE_FRAME_BYTES = 1024, CRC_OFFSET = 16,
       PAYLOAD_OFFSET = 20, USB_TIMEOUT_MS = 1500 };
enum { SLOT_REPLY_BYTES = 16, SLOT_RUNNING = 2, SLOT_STOPPING = 3,
       SLOT_STOPPED = 4, SLOT_RETIRING = 7 };

static uint32_t frame_crc(const uint8_t *frame, size_t size)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= frame[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? UINT32_C(0xedb88320) : 0);
    }
    return ~crc;
}

static void put_word(uint8_t *bytes, uint32_t word)
{
    for (unsigned i = 0; i < 4; ++i)
        bytes[i] = (uint8_t)(word >> (8 * i));
}

static uint32_t get_word(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 |
           (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static int describe_slots(const uint8_t *payload)
{
    static const char *const states[] = {
        "empty", "loading", "running", "stopping", "stopped",
        "failed", "quarantined", "retiring"
    };
    uint32_t used = get_word(payload);
    uint32_t state = get_word(payload + 4);
    if (used > 4 || state >= sizeof states / sizeof states[0] || (used == 0) != (state == 0)) {
        fputs("Invalid camera slot status\n", stderr);
        return 1;
    }
    printf("slots-used=%u top-state=%s\n", (unsigned)used, states[state]);
    return 0;
}

static int exchange(libusb_device_handle *handle, enum usb_command command,
                    const uint8_t *request, size_t request_size,
                    uint8_t *reply, size_t reply_size)
{
    struct timespec now = {0};
    timespec_get(&now, TIME_UTC);
    int wire = command == CMD_JOB_STATUS ? LARGE_FRAME_BYTES : FRAME_BYTES;
    uint8_t frame[LARGE_FRAME_BYTES] = {'F', 'P', 'S', 'H', wire == LARGE_FRAME_BYTES ? 2 : 1};
    frame[5] = (uint8_t)command;
    frame[12] = (uint8_t)request_size;
    put_word(frame + 8, (uint32_t)now.tv_sec ^ (uint32_t)now.tv_nsec);
    uint8_t header[12];
    memcpy(header, frame, sizeof header);
    if (request_size)
        memcpy(frame + PAYLOAD_OFFSET, request, request_size);
    put_word(frame + CRC_OFFSET, frame_crc(frame, (size_t)wire));

    const unsigned char endpoints[] = {0x01, 0x82};
    for (unsigned i = 0; i < sizeof endpoints; ++i) {
        int transferred = 0;
        int result = libusb_bulk_transfer(handle, endpoints[i], frame, wire,
                                          &transferred, USB_TIMEOUT_MS);
        if (result != 0 || transferred != wire) {
            fprintf(stderr, "%s USB transfer failed: %s (%d/%d bytes)\n",
                    i ? "Incoming" : "Outgoing",
                    result ? libusb_error_name(result) : "short transfer", transferred, wire);
            return 1;
        }
    }

    uint8_t actual_crc[4], expected_crc[4];
    memcpy(actual_crc, frame + CRC_OFFSET, sizeof actual_crc);
    memset(frame + CRC_OFFSET, 0, sizeof actual_crc);
    put_word(expected_crc, frame_crc(frame, (size_t)wire));
    if (memcmp(frame, header, sizeof header) != 0 ||
        memcmp(actual_crc, expected_crc, sizeof actual_crc) != 0) {
        fputs("Invalid camera reply\n", stderr);
        return 1;
    }
    unsigned status = frame[14] | (unsigned)frame[15] << 8;
    if (status || frame[13] || frame[12] != reply_size) {
        fprintf(stderr, "Camera rejected request or returned an unexpected length (status %u)\n",
                status);
        return 1;
    }
    memcpy(reply, frame + PAYLOAD_OFFSET, reply_size);
    return 0;
}

static int describe_boot_timing(const uint8_t diagnostic[128])
{
    uint32_t flags = get_word(diagnostic + 64), phases = flags & 255u;
    if (get_word(diagnostic) != UINT32_C(0x444d4846)) {
        fputs("Not a USB resident diagnostic window\n", stderr);
        return 1;
    }
    if (!flags) {
        puts("boot-timing-unavailable: resident has no phase timestamps");
        return 1;
    }
    if ((flags & UINT32_C(0xffffff00)) != FPL_BOOT_TIMING_TAG ||
        (phases != 1 && phases != 3 && phases != 7 && phases != 15)) {
        fputs("Unknown or inconsistent boot timing record\n", stderr);
        return 1;
    }
    unsigned count = 0;
    for (uint32_t remaining = phases; remaining; remaining >>= 1)
        ++count;
    printf("boot-timing-phases=%u\n", count);
    const unsigned slots[] = {10, 11, 12, 15};
    const char *const ticks[] = {"resident-init", "script-restored", "usb-patched", "first-reply"};
    const char *const names[] = {"resident-init-to-script-restored-ms",
                                 "script-restored-to-usb-patched-ms", "usb-patched-to-first-reply-ms"};
    for (unsigned i = 0; i < count; ++i)
        printf("%s-tick-us=%" PRIu32 "\n", ticks[i], get_word(diagnostic + 4 * slots[i]));
    for (unsigned i = 1; i < count; ++i) {
        uint32_t elapsed = get_word(diagnostic + 4 * slots[i]) -
                           get_word(diagnostic + 4 * slots[i - 1]);
        printf("%s=%.3f\n", names[i - 1], elapsed / 1000.0);
    }
    puts("scope: resident initialization onward; excludes earlier AutoRun and BIN loading");
    return 0;
}

static int read_diagnostic(libusb_device_handle *handle, unsigned start, uint8_t *data,
                           unsigned size, uint32_t *window_size)
{
    uint8_t directory[44];
    if (exchange(handle, CMD_WINDOWS, NULL, 0, directory, sizeof directory))
        return 1;
    uint32_t span = get_word(directory + 16);
    if (memcmp(directory, "DIA1", 4) != 0 || get_word(directory + 4) != 4 ||
        !get_word(directory + 8) || span > 4096 || start > span || size > span - start) {
        fputs("Unsupported USB diagnostic directory\n", stderr);
        return 1;
    }
    uint32_t base = get_word(directory + 12);
    if (base < UINT32_C(0x40000000) || base > UINT32_C(0x80000000) - span || (base & 3u)) {
        fputs("Invalid USB diagnostic window\n", stderr);
        return 1;
    }
    if (window_size)
        *window_size = span;
    for (unsigned offset = 0; offset < size;) {
        unsigned bytes = size - offset;
        if (bytes > 36)
            bytes = 36;
        uint8_t request[8], reply[44];
        put_word(request, base + start + offset);
        put_word(request + 4, bytes);
        if (exchange(handle, CMD_READ_WINDOW, request, sizeof request, reply, 8 + bytes))
            return 1;
        if (get_word(reply) != base + start + offset || get_word(reply + 4) != bytes) {
            fputs("USB diagnostic read belongs to a different range\n", stderr);
            return 1;
        }
        memcpy(data + offset, reply + 8, bytes);
        offset += bytes;
    }
    return 0;
}

static int read_boot_timing(libusb_device_handle *handle)
{
    uint8_t diagnostic[128];
    if (read_diagnostic(handle, 0, diagnostic, sizeof diagnostic, NULL))
        return 1;
    return describe_boot_timing(diagnostic);
}

static int read_lut_boot_report(libusb_device_handle *handle)
{
    uint8_t report[32];
    uint32_t span;
    if (read_diagnostic(handle, 160, report, sizeof report, &span))
        return 1;
    const char *const states[] = {"unrequested", "reading", "gui-pending", "applying",
                                  "active", "failed", "preflight-done", "input-rejected", "gui-install-failed"};
    const char *const modes[] = {"disabled", "read-only-preflight", "apply"};
    uint32_t phase = get_word(report + 4), mode = get_word(report + 8);
    if (memcmp(report, "LUT1", 4) != 0 || phase >= sizeof states / sizeof *states ||
        mode >= sizeof modes / sizeof *modes) {
        fputs("Invalid LUT boot report\n", stderr);
        return 1;
    }
    int32_t resources = (int32_t)get_word(report + 12), manager = (int32_t)get_word(report + 16);
    int32_t region = (int32_t)get_word(report + 20);
    uint32_t cols = get_word(report + 24), lut = get_word(report + 28);
    printf("phase=%s mode=%s\n", states[phase], modes[mode]);
    printf("resources=%" PRId32 " manager=%" PRId32 " region=%" PRId32 "\n", resources, manager, region);
    printf("colshare-bytes=%" PRIu32 " lut-bytes=%" PRIu32 "\n", cols, lut);
    printf("preflight-passed=%s\n", mode == 1 && phase == 6 && !resources && !manager && !region && cols && lut
                                  ? "yes" : "no");
    if (span >= 200) {
        uint8_t activation[8];
        if (read_diagnostic(handle, 192, activation, sizeof activation, NULL))
            return 1;
        if (memcmp(activation, "LUT2", 4) != 0) {
            fputs("Invalid LUT activation report\n", stderr);
            return 1;
        }
        printf("activation-result=%" PRId32 "\n", (int32_t)get_word(activation + 4));
    }
    if (span == 216) {
        uint8_t timing[16];
        if (read_diagnostic(handle, 200, timing, sizeof timing, NULL))
            return 1;
        uint32_t source = get_word(timing + 12);
        const char *const sources[] = {"legacy-autorun", "card-autorun", "warm-handoff", "settings-bootstrap"};
        if (memcmp(timing, "LUT3", 4) != 0 || source >= sizeof sources / sizeof *sources) {
            fputs("Invalid LUT startup timing report\n", stderr);
            return 1;
        }
        printf("startup-source=%s loader-entry-tick-us=%" PRIu32 "\n", sources[source], get_word(timing + 8));
        if (phase == 4)
            printf("lut-ready-tick-us=%" PRIu32 "\n", get_word(timing + 4));
    }
    return 0;
}

static bool valid_identity(const uint8_t identity[SLOT_REPLY_BYTES])
{
    uint32_t used = get_word(identity);
    uint32_t state = get_word(identity + 4);
    uint32_t base = get_word(identity + 8);
    uint32_t generation = get_word(identity + 12);
    if (used == 0)
        return state == 0 && base == 0 && generation == 0;
    return used <= 4 && state >= 1 && state <= SLOT_RETIRING && generation != 0;
}

static bool acquisition_finished(libusb_device_handle *handle)
{
    uint8_t reply[44];
    if (exchange(handle, CMD_JOB_STATUS, NULL, 0, reply, sizeof reply))
        return false;
    uint32_t state = get_word(reply + 8);
    return get_word(reply) != 0 && (state == 0 || state == 3 || state == 5 || state == 6);
}

static bool same_slot(const uint8_t *a, const uint8_t *b)
{
    return get_word(a) == get_word(b) && memcmp(a + 8, b + 8, 8) == 0;
}

static bool stopped(uint32_t state)
{
    return state == SLOT_STOPPED || state == SLOT_RETIRING;
}

static int stop_module(libusb_device_handle *handle, uint8_t current[SLOT_REPLY_BYTES])
{
    uint8_t expected[SLOT_REPLY_BYTES];
    if (exchange(handle, CMD_IDENTITY, NULL, 0, expected, sizeof expected))
        return 1;
    if (!valid_identity(expected) || !get_word(expected)) {
        fputs("No legacy module identity to stop\n", stderr);
        return 1;
    }

    memcpy(current, expected, SLOT_REPLY_BYTES);
    for (unsigned step = 0; step < 8; ++step) {
        uint32_t state = get_word(current + 4);
        if (stopped(state))
            return 0;
        if ((state != SLOT_RUNNING && state != SLOT_STOPPING) || !acquisition_finished(handle)) {
            fputs("Cannot stop the slot while its state or acquisition status is unsafe\n", stderr);
            return 1;
        }
        uint8_t reply[SLOT_REPLY_BYTES];
        if (exchange(handle, CMD_STOP_MODULE, NULL, 0, reply, sizeof reply) ||
            exchange(handle, CMD_IDENTITY, NULL, 0, current, SLOT_REPLY_BYTES)) {
            fputs("Stop outcome is uncertain. Query --slots before trying again.\n", stderr);
            return 1;
        }
        if (!valid_identity(current) || !same_slot(current, expected) ||
            get_word(current) != get_word(reply) || get_word(current + 8) != get_word(reply + 8)) {
            fputs("Slot changed during the stop request\n", stderr);
            return 1;
        }
        state = get_word(current + 4);
        uint32_t reported = get_word(reply + 4);
        if (stopped(state) && (stopped(reported) || reported == SLOT_STOPPING))
            return 0;
        if (state != SLOT_STOPPING || reported != SLOT_STOPPING) {
            fputs("Camera did not confirm that the module is stopping\n", stderr);
            return 1;
        }
        const struct timespec pause = {0, 50000000};
        nanosleep(&pause, NULL);
    }
    fputs("Module is still stopping. Query --slots before trying again.\n", stderr);
    return 1;
}

static int reclaim_slot(libusb_device_handle *handle, const uint8_t *expected)
{
    uint8_t before[SLOT_REPLY_BYTES], receipt[SLOT_REPLY_BYTES], after[SLOT_REPLY_BYTES];
    if (exchange(handle, CMD_IDENTITY, NULL, 0, before, sizeof before))
        return 1;
    uint32_t used = get_word(before);
    uint32_t state = get_word(before + 4);
    uint32_t base = get_word(before + 8);
    if (expected && !same_slot(before, expected)) {
        fputs("The stopped slot is no longer the top slot. Query --slots.\n", stderr);
        return 1;
    }
    if (!valid_identity(before) || !used || !stopped(state) ||
        base < 0x40000000u || base >= 0x80000000u || (base & 3)) {
        fputs("The top slot is not eligible for reclaim\n", stderr);
        return 1;
    }

    /* The resident service checks both identity words before releasing the slot. */
    if (exchange(handle, CMD_RETIRE, before + 8, 8, receipt, sizeof receipt) ||
        !valid_identity(receipt) || get_word(receipt) != used - 1 ||
        exchange(handle, CMD_IDENTITY, NULL, 0, after, sizeof after) ||
        memcmp(receipt, after, sizeof receipt) != 0) {
        fputs("Reclaim could not be confirmed. Query --slots before trying again.\n", stderr);
        return 1;
    }
    return describe_slots(after);
}

static int transfer_query(libusb_device_handle *handle, enum usb_query query)
{
    uint8_t reply[SLOT_REPLY_BYTES];
    if (query == BOOT_TIMING)
        return read_boot_timing(handle);
    if (query == LUT_BOOT_REPORT)
        return read_lut_boot_report(handle);
    if (query == RECLAIM)
        return reclaim_slot(handle, NULL);
    if (query == STOP_MODULE || query == STOP_AND_RECLAIM) {
        if (stop_module(handle, reply))
            return 1;
        return query == STOP_AND_RECLAIM ? reclaim_slot(handle, reply) : describe_slots(reply);
    }
    if (query == SLOT_STATUS) {
        if (exchange(handle, CMD_SLOTS, NULL, 0, reply, sizeof reply))
            return 1;
        return describe_slots(reply);
    }
    if (exchange(handle, CMD_PING, NULL, 0, reply, 4))
        return 1;
    if (memcmp(reply, "PONG", 4) != 0) {
        fputs("Invalid camera ping reply\n", stderr);
        return 1;
    }
    return 0;
}

static int query_camera(libusb_device *camera, enum usb_query query)
{
    libusb_device_handle *handle;
    int result = libusb_open(camera, &handle);
    if (result != 0) {
        fprintf(stderr, "Cannot open camera: %s\n", libusb_error_name(result));
        return 1;
    }
    result = libusb_claim_interface(handle, 0);
    if (result != 0) {
        fprintf(stderr, "Cannot claim module interface: %s\n", libusb_error_name(result));
        libusb_close(handle);
        return 1;
    }
    int failed = transfer_query(handle, query);
    result = libusb_release_interface(handle, 0);
    libusb_close(handle);
    if (result != 0) {
        fprintf(stderr, "Cannot release module interface: %s\n", libusb_error_name(result));
        return 1;
    }
    if (failed)
        return 1;
    if (query == PING)
        puts("service-ready");
    return 0;
}

static bool has_module_endpoints(const struct libusb_interface_descriptor *interface)
{
    bool out = false, in = false;
    for (unsigned i = 0; i < interface->bNumEndpoints; ++i) {
        const struct libusb_endpoint_descriptor *endpoint = &interface->endpoint[i];
        if ((endpoint->bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) != LIBUSB_TRANSFER_TYPE_BULK)
            continue;
        out |= endpoint->bEndpointAddress == 0x01;
        in |= endpoint->bEndpointAddress == 0x82;
    }
    return out && in;
}

static enum camera_mode camera_mode(const struct libusb_config_descriptor *config)
{
    enum camera_mode mode = MODE_OTHER;
    for (unsigned i = 0; i < config->bNumInterfaces; ++i) {
        const struct libusb_interface *interface = &config->interface[i];
        for (int j = 0; j < interface->num_altsetting; ++j) {
            const struct libusb_interface_descriptor *setting = &interface->altsetting[j];
            if (setting->bInterfaceNumber != 0 || setting->bAlternateSetting != 0)
                continue;
            if (setting->bInterfaceClass == LIBUSB_CLASS_VENDOR_SPEC &&
                setting->bInterfaceSubClass == 255 && setting->bInterfaceProtocol == 255 &&
                has_module_endpoints(setting))
                return MODE_MODULE;
            if (setting->bInterfaceClass == LIBUSB_CLASS_IMAGE &&
                setting->bInterfaceSubClass == 1 && setting->bInterfaceProtocol == 1)
                mode = MODE_PTP;
        }
    }
    return mode;
}

static int report_camera(libusb_device **devices, ssize_t count, enum usb_query query)
{
    libusb_device *camera = NULL;
    for (ssize_t i = 0; i < count; ++i) {
        struct libusb_device_descriptor descriptor;
        if (libusb_get_device_descriptor(devices[i], &descriptor) != 0 ||
            descriptor.idVendor != 0x1003 || descriptor.idProduct != 0xc442)
            continue;
        if (camera) {
            puts("multiple-cameras");
            return 1;
        }
        camera = devices[i];
    }
    if (!camera) {
        puts("disconnected");
        return 1;
    }

    struct libusb_config_descriptor *config;
    int result = libusb_get_active_config_descriptor(camera, &config);
    if (result != 0) {
        fprintf(stderr, "Cannot inspect active USB configuration: %s\n",
                libusb_error_name(result));
        return 1;
    }
    enum camera_mode mode = camera_mode(config);
    libusb_free_config_descriptor(config);
    if (query != DESCRIBE && mode == MODE_MODULE)
        return query_camera(camera, query);
    switch (mode) {
    case MODE_MODULE:
        puts("module-interface");
        return 0;
    case MODE_PTP:
        puts("photo-transfer");
        return query == DESCRIBE ? 0 : 1;
    default:
        puts("other-interface");
        return query == DESCRIBE ? 0 : 1;
    }
}

int main(int argc, char **argv)
{
    enum usb_query query = DESCRIBE;
    if (argc == 2 && strcmp(argv[1], "--ping") == 0)
        query = PING;
    else if (argc == 2 && strcmp(argv[1], "--slots") == 0)
        query = SLOT_STATUS;
    else if (argc == 2 && strcmp(argv[1], "--stop-module") == 0)
        query = STOP_MODULE;
    else if (argc == 2 && strcmp(argv[1], "--reclaim") == 0)
        query = RECLAIM;
    else if (argc == 2 && strcmp(argv[1], "--stop-and-reclaim") == 0)
        query = STOP_AND_RECLAIM;
    else if (argc == 2 && strcmp(argv[1], "--boot-timing") == 0)
        query = BOOT_TIMING;
    else if (argc == 2 && strcmp(argv[1], "--lut-boot-report") == 0)
        query = LUT_BOOT_REPORT;
    else if (argc != 1) {
        fputs("Usage: fpl-usb-status [--ping | --slots | --stop-module | --reclaim | --stop-and-reclaim | --boot-timing | --lut-boot-report]\n", stderr);
        return 2;
    }
    libusb_context *context = NULL;
    int result = libusb_init(&context);
    if (result != 0) {
        fprintf(stderr, "Cannot initialize libusb: %s\n", libusb_error_name(result));
        return 1;
    }
    libusb_device **devices;
    ssize_t count = libusb_get_device_list(context, &devices);
    if (count < 0) {
        fprintf(stderr, "Cannot enumerate USB: %s\n", libusb_error_name((int)count));
        result = 1;
    } else {
        result = report_camera(devices, count, query);
        libusb_free_device_list(devices, 1);
    }
    libusb_exit(context);
    return result;
}
