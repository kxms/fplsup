/* Included by lut4.c after library4.c. TLS and allocation are unnecessary in
 * the six adjustment getters. Only the UI owner selects and saves records. */
#define ADJ_MAGIC 0x3141444cu /* LDA1 */
#define ADJ_STOCK_RECORD 0xc00b0de8u
#define ADJ_DONOR 6u
#define ADJ_BLX_R3 0xe12fff33u
#include "per_lut_color_events.h"

#ifdef FPL_PER_LUT_TRACE
enum adj_trace_field {
    ADJ_T_MAGIC, ADJ_T_INSTALL, ADJ_T_SELECT, ADJ_T_KEY, ADJ_T_CLOSE,
    ADJ_T_BEGIN, ADJ_T_BEGIN_ACTIVE, ADJ_T_CONFIRMED, ADJ_T_ACCEPTED,
    ADJ_T_SITE, ADJ_T_VALUE, ADJ_T_ROUTE, ADJ_T_OVERRIDE, ADJ_T_WRITE,
    ADJ_T_SAVED, ADJ_T_BUSY,
};
#define adj_trace_set(s, f, v) ((s)->adjustments_trace[(f)] = (v))
#define adj_trace_add(s, f) (++(s)->adjustments_trace[(f)])
#else
#define adj_trace_set(s, f, v) ((void)0)
#define adj_trace_add(s, f) ((void)0)
#endif

static const u32 adj_confirmation_sites[] = {
    0xc0568b98u, 0xc0568bf0u, 0xc0568c48u, 0xc0569528u, 0xc0569580u,
    0xc05695d8u, 0xc056f180u, 0xc056f1e0u, 0xc056f240u
};

struct adj_values {
    int8_t contrast, sharpness, saturation;
    u8 reserved;
};

struct adj_entry {
    u8 id[32];
    struct adj_values values;
};

struct adj_file {
    u32 magic, generation, count, checksum;
    struct adj_entry entries[LIB_MAX];
};

/* The native record is eight bytes. Only offsets 1 through 3 are exposed. */
union adj_native_record {
    u32 words[2];
    volatile int8_t bytes[8];
};

struct lut_adjustments {
    struct adj_file file, readback;
    union adj_native_record working;
    struct adj_color_events events;
    u8 selected_id[32];
    volatile u32 active;
    u32 dirty, key, confirming;
    union adj_native_record confirm_fallback;
};

_Static_assert(sizeof(struct adj_values) == 4u, "adjustment bytes");
_Static_assert(sizeof(struct adj_entry) == 36u, "adjustment entry layout");
_Static_assert(sizeof(struct adj_file) <= 4096u, "adjustment file buffer");

static const char *adj_path(u32 generation) {
    return generation & 1u ? "\\fpSup\\LUTDATA\\ADJ1.BIN" : "\\fpSup\\LUTDATA\\ADJ0.BIN";
}

static u32 adj_checksum(const struct adj_file *file) {
    const u8 *p = (const u8 *)file;
    u32 hash = 2166136261u;
    for (u32 i = 0; i < sizeof(*file); i++)
        hash = (hash ^ ((12u <= i && i < 16u) ? 0u : p[i])) * 16777619u;
    return hash;
}

/* The firmware uses tenths of the displayed value. Each 0.2 step is two codes. */
static int adj_value_ok(int value) {
    return value >= -10 && value <= 10 && value % 2 == 0;
}

static int adj_valid(const struct adj_file *file, u32 slot) {
    if (file->magic != ADJ_MAGIC || !file->generation || (file->generation & 1u) != slot ||
        file->count > LIB_MAX || file->checksum != adj_checksum(file))
        return 0;
    for (u32 i = 0; i < file->count; i++) {
        const struct adj_entry *entry = &file->entries[i];
        if (entry->values.reserved || !adj_value_ok(entry->values.contrast) ||
            !adj_value_ok(entry->values.sharpness) || !adj_value_ok(entry->values.saturation))
            return 0;
        for (u32 j = 0; j < i; j++)
            if (library_same(entry->id, file->entries[j].id, sizeof entry->id))
                return 0;
    }
    return 1;
}

static void adj_load(struct lut4_state *s) {
    struct lut_adjustments *a = s->adjustments;
    a->file.magic = ADJ_MAGIC;
    for (u32 slot = 0; slot < 2u; slot++) {
        if (s->svc->file_read(s->svc, adj_path(slot), &a->readback, sizeof a->readback) ==
                (int)sizeof a->readback && adj_valid(&a->readback, slot) &&
            a->readback.generation > a->file.generation)
            copy(&a->file, &a->readback, sizeof a->file);
    }
}

static int adj_write_file(struct lut4_state *s, const char *path, const void *file, u32 bytes) {
    /* Same directory and file methods as the existing JFT cache writer. */
    u32 obj[4] = {0};
    FW(0xc0366b30u, void (*)(void *, u32))(obj, FW(0xc0408038u, u32 (*)(void))());
    FW(0xc0366bd8u, u32 (*)(void *, const char *, u32))(obj, "\\fpSup\\LUTDATA", 0);
    FW(0xc0366b58u, void (*)(void *, u32))(obj, 2);

    u8 *io = s->svc->uncached(s->svc, (u8 *)s->block + s->cfg->io_off);
    u8 *buf = io + 4096u;
    int ok = 0;
    copy(buf, file, bytes);
    FW(0xc03660a8u, void (*)(void *, u32))(io, 1);
    if (FW(0xc03661c8u, u32 (*)(void *, const char *, u32))(io, path, 7)) {
        ok = FW(0xc0366300u, u32 (*)(void *, const void *, u32))(io, buf, bytes) != 0;
        FW(0xc0366238u, void (*)(void *))(io);
    }
    FW(0xc03660e8u, void (*)(void *, u32))(io, 2);
    return ok;
}

static void adj_trace_write(struct lut4_state *s) {
#ifdef FPL_PER_LUT_TRACE
    if (!library_busy()) {
        adj_trace_set(s, ADJ_T_MAGIC, 0x31474441u);
        (void)adj_write_file(s, "\\fpSup\\LUTDATA\\ADJTRACE.BIN",
                             s->adjustments_trace, sizeof s->adjustments_trace);
    }
#else
    (void)s;
#endif
}

static void adj_flush(struct lut4_state *s) {
    struct lut_adjustments *a = s->adjustments;
    if (!a || !a->dirty || a->file.generation == ~0u)
        return;
    if (library_busy()) {
        adj_trace_add(s, ADJ_T_BUSY);
        return;
    }
    adj_trace_add(s, ADJ_T_WRITE);
    u32 generation = a->file.generation + 1u;
    a->file.generation = generation;
    a->file.checksum = adj_checksum(&a->file);
    const char *path = adj_path(generation);
    if (adj_write_file(s, path, &a->file, sizeof a->file) &&
        s->svc->file_read(s->svc, path, &a->readback, sizeof a->readback) == (int)sizeof a->readback &&
        library_same(&a->file, &a->readback, sizeof a->file)) {
        a->dirty = 0;
        adj_trace_add(s, ADJ_T_SAVED);
        return;
    }
    /* Keep retrying the same slot after an interrupted write. The preceding
     * generation in the other slot is still usable on the next boot. */
    a->file.generation--;
    a->file.checksum = adj_checksum(&a->file);
}

static u32 adj_index(const struct adj_file *file, const u8 id[32]) {
    for (u32 i = 0; i < file->count; i++)
        if (library_same(file->entries[i].id, id, 32u))
            return i;
    return LIB_NONE;
}

static int adj_in_library(const struct lut4_state *s, const u8 id[32]) {
    u32 count = s->library->h.count + s->library_hidden;
    for (u32 i = 0; i < count; i++)
        if (library_same(s->library->entries[i].sha, id, 32u))
            return 1;
    return 0;
}

static void adj_select(struct lut4_state *s, u32 key) {
    struct lut_adjustments *a = s->adjustments;
    adj_trace_add(s, ADJ_T_SELECT);
    adj_trace_set(s, ADJ_T_KEY, key);
    if (!a)
        return;
    if (!s->library || key >= s->library->h.count) {
        a->active = 0;
        return;
    }
    const u8 *id = s->library->entries[key].sha;
    if (a->active && library_same(a->selected_id, id, 32u)) {
        a->key = key;
        return;
    }
    a->active = 0;
    u32 i = adj_index(&a->file, id);
    u32 packed = 0;
    if (i != LIB_NONE) {
        const struct adj_values *v = &a->file.entries[i].values;
        packed = (u32)(u8)v->contrast << 8 | (u32)(u8)v->sharpness << 16 |
                 (u32)(u8)v->saturation << 24;
    }
    a->working.words[0] = packed;
    copy(a->selected_id, id, 32u);
    a->key = key;
    s->svc->publish(s->svc);
    a->active = 1;
}

static int adj_is_shown(const struct lut4_state *s) {
    const struct lut_adjustments *a = s->adjustments;
    if (!a || !a->active || !s->cols.attached)
        return 0;
    u32 sup, key;
    return s->cols.api->shown(s->cols.api, &sup, &key) &&
           sup == API_ID && key == a->key;
}

static USED u32 adj_confirm_begin(struct lut4_state *s, u8 id[32]) {
    adj_trace_add(s, ADJ_T_BEGIN);
    if (!adj_is_shown(s))
        return 0;
    adj_trace_add(s, ADJ_T_BEGIN_ACTIVE);
    struct lut_adjustments *a = s->adjustments;
    /* The native setter may refresh COLOR and withdraw its displayed row
     * before returning. Keep the identity from the moment of confirmation. */
    copy(id, a->selected_id, 32u);
    if (!a->confirming) {
        a->confirm_fallback.words[0] = a->working.words[0];
        a->confirm_fallback.words[1] = a->working.words[1];
    }
    a->confirming++;
    return 1u;
}

static USED void adj_confirmed(struct lut4_state *s, u32 site, int value, const u8 *id) {
    struct lut_adjustments *a = s->adjustments;
    adj_trace_add(s, ADJ_T_CONFIRMED);
    adj_trace_set(s, ADJ_T_SITE, site);
    adj_trace_set(s, ADJ_T_VALUE, (u32)value);
    if (!id || !a)
        return;
    a->confirming--;
    if (!s->library || !adj_value_ok(value))
        return;
    u32 channel;
    for (channel = 0; channel < sizeof adj_confirmation_sites / sizeof adj_confirmation_sites[0]; channel++)
        if (adj_confirmation_sites[channel] == site)
            break;
    if (channel == sizeof adj_confirmation_sites / sizeof adj_confirmation_sites[0])
        return;
    adj_trace_add(s, ADJ_T_ACCEPTED);
    channel %= 3u;
    if (a->active && library_same(a->selected_id, id, 32u))
        a->working.bytes[1u + channel] = (int8_t)value;

    u32 i = adj_index(&a->file, id);
    struct adj_values v = {0};
    if (i != LIB_NONE)
        v = a->file.entries[i].values;
    /* Commit just this field. The other live fields may contain previews. */
    ((int8_t *)&v)[channel] = (int8_t)value;
    if (i == LIB_NONE) {
        if (!value)
            return;
        i = a->file.count;
        if (i < LIB_MAX)
            a->file.count++;
        else {
            for (i = 0; i < LIB_MAX; i++)
                if (!adj_in_library(s, a->file.entries[i].id))
                    break;
            if (i == LIB_MAX)
                return;
        }
        copy(a->file.entries[i].id, id, 32u);
    } else if (library_same(&a->file.entries[i].values, &v, sizeof v)) {
        adj_flush(s);
        adj_trace_write(s);
        return;
    }
    a->file.entries[i].values = v;
    a->dirty = 1;
    adj_flush(s);
    adj_trace_write(s);
}

static void adj_color_closed(void *context) {
    struct lut4_state *s = context;
    struct lut_adjustments *a = s->adjustments;
    adj_trace_add(s, ADJ_T_CLOSE);
    adj_flush(s);
    a->active = 0;
    adj_select(s, s->library ? s->library->h.active : LIB_NONE);
    adj_trace_write(s);
}

/* Resolve only the three native contrast/sharpness/saturation call sites
 * in each accessor family. Stock bracket settings and explicit stock-mode
 * queries continue to use their original records. */
static USED void *adj_record(u32 mode, struct lut4_state *s, u32 current) {
    adj_trace_add(s, ADJ_T_ROUTE);
    struct lut_adjustments *a = s->adjustments;
    if (mode == ADJ_DONOR && a && (current || a->confirming)) {
        if (adj_is_shown(s)) {
            adj_trace_add(s, ADJ_T_OVERRIDE);
            return &a->working;
        }
        /* A scoped LUT confirmation must not write to native Teal if
         * its displayed row is transiently withdrawn by the setter. */
        if (a->confirming)
            return &a->confirm_fallback;
    }
    return FW(ADJ_STOCK_RECORD, void *(*)(u32))(mode);
}

__asm__(
"   .arm\n"
"adj_current_stub:\n"
"   mov r2, #1\n"
"   b adj_record_stub\n"
"adj_explicit_stub:\n"
"   movw r2, #0xffff\n"
"   cmp r5, r2\n"
"   moveq r2, #1\n"
"   movne r2, #0\n"
"adj_record_stub:\n"
"   mov r1, ip\n"
"   ldr r3, 1f\n"
"   adr ip, 1f\n"
"   add ip, ip, r3\n"
"   bx ip\n"
"1: .word adj_record - 1b\n"
/* The replaced stock call is BLX r3. Align the stack for the C callback
 * and preserve the original handler's arguments and result. */
"adj_confirm_stub:\n"
"   push {r4-r8, lr}\n"
"   mov r6, r1\n"
"   mov r4, sp\n"
"   mov r5, ip\n"
"   sub r8, lr, #4\n"
"   sub sp, sp, #32\n"    /* Selected LUT identity, valid through the native call. */
"   push {r0-r3}\n"
"   mov r7, sp\n"
"   bic sp, sp, #7\n"
"   mov r0, r5\n"
"   sub r1, r4, #32\n"
"   ldr r2, 1f\n"
"   adr ip, 1f\n"
"   add ip, ip, r2\n"
"   blx ip\n"
"   mov ip, r0\n"
"   mov sp, r7\n"
"   pop {r0-r3}\n"
"   mov r7, ip\n"
"   blx r3\n"
"   push {r0, r1}\n"
"   bic sp, sp, #7\n"
"   mov r0, r5\n"
"   mov r1, r8\n"
"   mov r2, r6\n"
"   cmp r7, #0\n"
"   moveq r3, #0\n"
"   subne r3, r4, #32\n"
"   ldr ip, 2f\n"
"   adr r7, 2f\n"
"   add ip, ip, r7\n"
"   blx ip\n"
"   sub sp, r4, #40\n"
"   pop {r0, r1}\n"
"   mov sp, r4\n"
"   pop {r4-r8, pc}\n"
"1: .word adj_confirm_begin - 1b\n"
"2: .word adj_confirmed - 2b\n"
"   .ltorg\n"
"   .thumb\n");
extern const u8 adj_current_stub[], adj_explicit_stub[], adj_confirm_stub[];

static u32 adj_arm_bl(u32 from, u32 to) {
    return 0xeb000000u | (((to - from - 8u) >> 2) & 0xffffffu);
}

__attribute__((noinline)) static void adj_install(struct lut4_state *s) {
    const struct sl_svc *svc = s->svc;
    const u32 getters[] = {0xc00b1fd0u, 0xc00b2020u, 0xc00b2068u, 0xc00b26acu, 0xc00b26e4u, 0xc00b271cu};
    const u32 starts[] = {(u32)(uintptr_t)adj_current_stub, (u32)(uintptr_t)adj_explicit_stub,
                          (u32)(uintptr_t)adj_confirm_stub};
    const u32 nget = sizeof getters / sizeof getters[0];
    const u32 nconfirm = sizeof adj_confirmation_sites / sizeof adj_confirmation_sites[0];
    adj_trace_set(s, ADJ_T_INSTALL, 1u);
    for (u32 i = 0; i < nget; i++)
        if (*(volatile const u32 *)(uintptr_t)getters[i] != adj_arm_bl(getters[i], ADJ_STOCK_RECORD))
            return;
    adj_trace_set(s, ADJ_T_INSTALL, 2u);
    for (u32 i = 0; i < nconfirm; i++)
        if (*(volatile const u32 *)(uintptr_t)adj_confirmation_sites[i] != ADJ_BLX_R3)
            return;

    adj_trace_set(s, ADJ_T_INSTALL, 3u);
    struct lut_adjustments *a = (void *)lut_borrow(s, &s->adjustments_area, sizeof(*a));
    if (!a)
        return;
    adj_trace_set(s, ADJ_T_INSTALL, 4u);
    u32 veneer = svc->cave_alloc(svc, 16u * 3u);
    if (!veneer || (veneer & 7u)) {
        lut_return(s, &s->adjustments_area);
        return;
    }
    adj_trace_set(s, ADJ_T_INSTALL, 5u);
    for (u32 i = 0; i < nget + nconfirm; i++) {
        u32 site = i < nget ? getters[i] : adj_confirmation_sites[i - nget];
        u32 stock = i < nget ? adj_arm_bl(site, ADJ_STOCK_RECORD) : ADJ_BLX_R3;
        if (svc->claim(svc, site, 4u, &stock, SL_EXCL) != SL_OK) {
            lut_return(s, &s->adjustments_area);
            return;
        }
    }
    u8 *bytes = (u8 *)a;
    for (u32 i = 0; i < sizeof(*a); i++)
        bytes[i] = 0;
    adj_trace_set(s, ADJ_T_INSTALL, 6u);
    s->adjustments = a;
    adj_load(s);
    a->events = (struct adj_color_events){ADJ_EVENTS_ID, adj_color_closed, s};
    if (svc->provide(svc, ADJ_EVENTS_ID, &a->events) != SL_OK) {
        s->adjustments = 0;
        lut_return(s, &s->adjustments_area);
        return;
    }
    for (u32 i = 0; i < 3u; i++) {
        volatile u32 *v = (volatile u32 *)(uintptr_t)(veneer + 16u * i);
        v[0] = 0xe59fc000u;         /* load the LUT owner into ip */
        v[1] = 0xe59ff000u;
        v[2] = (u32)(uintptr_t)s;
        v[3] = starts[i] & ~1u;
    }
    svc->publish(svc);
    for (u32 i = 0; i < nget; i++)
        *(volatile u32 *)(uintptr_t)getters[i] = adj_arm_bl(getters[i], veneer + (i < 3u ? 0u : 16u));
    for (u32 i = 0; i < nconfirm; i++)
        *(volatile u32 *)(uintptr_t)adj_confirmation_sites[i] = adj_arm_bl(adj_confirmation_sites[i], veneer + 32u);
    svc->publish(svc);
    adj_trace_set(s, ADJ_T_INSTALL, 7u);
}
