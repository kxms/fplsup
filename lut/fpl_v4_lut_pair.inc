/* Included in the Loader v4 service unit to reuse its owner registry. */
#include "colshare.h"

#define FPL_LUT_SUP_ID 0x3454554cu
#define FPL_V4_CACHE_LINE 64u
#define FPL_CAVE_ACTIVE 0x414c5046u
#define FPL_CAVE_RESTORED 0x524c5046u

/* Upstream rounds the first allocation to 8 bytes. Its alignment word
 * survives a soft power cycle and is outside every allocated veneer. */
_Static_assert((CAVE_ARENA & 7u) == 4u, "LUT veneer ownership word overlaps the allocator");

static int retained_path(const char *filename, char path[NAME_MAX + 8])
{
    if (!filename)
        return 0;
    u32 length = 0;
    while (length < NAME_MAX && filename[length]) {
        char ch = filename[length++];
        if (ch < ' ' || ch > '~' || ch == '/' || ch == '\\' || ch == ':')
            return 0;
    }
    if (length <= 4u || length == NAME_MAX || differs(filename + length - 4, ".BIN", 4))
        return 0;
    const char prefix[] = "\\fpSup\\";
    copy(path, prefix, sizeof prefix - 1);
    copy(path + sizeof prefix - 1, filename, length + 1);
    return 1;
}

static int retained_header_ok(const struct sl4_header *header, u32 bytes, u32 id)
{
    return header_ok(header, sizeof *header, bytes) && header->sup_id == id &&
        (header->flags & SL_F_CACHED_OK) && (header->entry_off & 1u);
}

static int retained_file_valid(const struct fpl_v4_retained_file *file, u32 id,
                               char path[NAME_MAX + 8], u32 *entry)
{
    if (!retained_path(file->filename, path) ||
        file->raw < 0x40000000u || file->raw >= 0x80000000u ||
        (file->raw & (FPL_V4_CACHE_LINE - 1u)) || file->block_bytes > 0x80000000u - file->raw ||
        file->file_bytes < SL4_HEADER_LEN || file->file_bytes > file->block_bytes)
        return 0;
    const struct sl4_header *header = (const void *)(uintptr_t)file->raw;
    if (!retained_header_ok(header, file->file_bytes, id) || header->block_size > file->block_bytes)
        return 0;
    *entry = cached(file->raw) + header->entry_off;
    return 1;
}

static int retained_admission(const struct state *st)
{
    if (!st || st->running || !st->jbase)
        return SL_BADARG;
    if (st->nsups > MAX_SUPS - 2)
        return SL_FULL;
    for (u32 i = 0; i < st->nsups; ++i)
        if (st->sups[i].id == COLS_ID || st->sups[i].id == FPL_LUT_SUP_ID)
            return SL_CONFLICT;
    if (svc_find(&st->svc, COLS_ID) || svc_find(&st->svc, FPL_LUT_SUP_ID))
        return SL_CONFLICT;
    return SL_OK;
}

int fpl_v4_start_lut_pair(struct sl_svc *svc, const struct fpl_v4_retained_file files[2],
                          uint32_t *retained_mask)
{
    if (!retained_mask)
        return SL_BADARG;
    *retained_mask = 0;
    struct state *st = (struct state *)svc;
    if (!st || svc->version != SL4_SVC_VERSION || !st->ui_home || !files)
        return SL_BADARG;
    int admission = retained_admission(st);
    if (admission != SL_OK)
        return admission;

    char paths[2][NAME_MAX + 8];
    u32 entry[2];
    if (!retained_file_valid(&files[0], COLS_ID, paths[0], &entry[0]) ||
        !retained_file_valid(&files[1], FPL_LUT_SUP_ID, paths[1], &entry[1]))
        return SL_BADARG;
    if (files[0].raw < files[1].raw + files[1].block_bytes &&
        files[1].raw < files[0].raw + files[0].block_bytes)
        return SL_CONFLICT;

    u32 first = st->nsups;
    int cols = fpl_v4_register_owner(svc, COLS_ID, files[0].raw, files[0].block_bytes,
                                    paths[0], files[0].filename, "COL-Share");
    if (cols < 0)
        return cols;
    int lut = fpl_v4_register_owner(svc, FPL_LUT_SUP_ID, files[1].raw, files[1].block_bytes,
                                   paths[1], files[1].filename, "LUT");
    if (lut < 0) {
        st->nsups = first;
        return lut;
    }
    publish();
    /* An entry may lend strings before returning a failure. Retain a block
     * from the moment its entry is attempted, including the release case. */
    *retained_mask = 1u;
    int result = fpl_v4_invoke_owner(svc, (u32)cols, entry[0]);
    uintptr_t api_address = (uintptr_t)svc_find(svc, COLS_ID);
    u32 base = cached(files[0].raw);
    if (result != SL_KEEP || api_address < base ||
        files[0].block_bytes < sizeof(struct cols_api) ||
        api_address - base > files[0].block_bytes - sizeof(struct cols_api) ||
        api_address % _Alignof(struct cols_api)) {
        st->nsups = (u32)lut;
        return result != SL_KEEP ? result : SL_BADARG;
    }
    const struct cols_api *api = (const struct cols_api *)api_address;
    if (api->magic != COLS_API_MAGIC || api->version != COLS_API_VERSION || !api->add) {
        st->nsups = (u32)lut;
        return SL_BADARG;
    }
    *retained_mask = 3u;
    result = fpl_v4_invoke_owner(svc, (u32)lut, entry[1]);
    return result == SL_KEEP && !svc_find(svc, FPL_LUT_SUP_ID) ? SL_BADARG : result;
}

static int read_owned_file(struct state *st, void *file_object, const char *path,
                           const void *header, u32 header_bytes, u32 file_bytes, u32 block_bytes,
                           u8 **buffer, void **allocation)
{
    if (header_bytes > file_bytes || file_bytes > block_bytes || block_bytes > MAX_BLOCK)
        return SL_BADARG;
    /* Same line ownership as upstream load_one. There is room for one
     * additional read byte even when the file fills its whole block. */
    u32 rounded = (block_bytes + FPL_V4_CACHE_LINE - 1u) & ~(FPL_V4_CACHE_LINE - 1u);
    u32 bytes = rounded + 2u * FPL_V4_CACHE_LINE;
    void *allocation_base = mem_get(st->heap, bytes);
    if (!allocation_base)
        return SL_FULL;
    *allocation = allocation_base;
    uintptr_t raw = (uintptr_t)allocation_base;
    if (raw < 0x40000000u || raw >= 0x80000000u || bytes > 0x80000000u - raw)
        return SL_BADARG;
    u32 aligned = (raw + FPL_V4_CACHE_LINE - 1u) & ~(FPL_V4_CACHE_LINE - 1u);
    u8 *data = (void *)(uintptr_t)aligned;
    u32 got = read_file_obj(file_object, path, data, file_bytes + 1u);
    if (got != file_bytes || differs(data, header, header_bytes))
        return SL_IO;
    zero(data + file_bytes, rounded - file_bytes);
    *buffer = data;
    return SL_OK;
}

static int read_retained_file(struct state *st, void *file_object, struct sl4_header *header,
                              const char *path, const char *name, u32 id,
                              struct fpl_v4_retained_file *file, void **allocation)
{
    if (read_file_obj(file_object, path, header, sizeof *header) != sizeof *header)
        return SL_IO;
    if (!retained_header_ok(header, header->file_len, id))
        return SL_BADARG;
    u8 *buffer;
    int result = read_owned_file(st, file_object, path, header, sizeof *header,
                                 header->file_len, header->block_size, &buffer, allocation);
    if (result == SL_OK)
        *file = (struct fpl_v4_retained_file){
            (u32)(uintptr_t)buffer, header->block_size, header->file_len, name,
        };
    return result;
}

static void drop_staged_pair(struct state *st, struct fpl_v4_staged_pair *stage, u32 retained)
{
    for (u32 i = 0; i < 2u; ++i)
        if (stage->allocations[i] && !(retained & (1u << i)))
            mem_free(st->heap, stage->allocations[i]);
    zero(stage, sizeof *stage);
}

void fpl_v4_discard_lut_pair(struct sl_svc *svc, struct fpl_v4_staged_pair *stage)
{
    if (svc && stage)
        drop_staged_pair((struct state *)svc, stage, 0);
}

int fpl_v4_stage_lut_pair(struct sl_svc *svc, const char *colshare, const char *lut,
                          struct fpl_v4_staged_pair *stage)
{
    struct state *st = (struct state *)svc;
    if (!stage || stage->allocations[0] || stage->allocations[1])
        return SL_BADARG;
    int result = retained_admission(st);
    if (result != SL_OK)
        return result;
    char paths[2][NAME_MAX + 8];
    if (!retained_path(colshare, paths[0]) || !retained_path(lut, paths[1]))
        return SL_BADARG;
    /* The native file object and first header read use heap storage, like
     * the upstream loader. Reuse the scratch allocation for both files. */
    u8 *scratch = mem_get(st->heap, 0x1000 + sizeof(struct sl4_header));
    if (!scratch)
        return SL_FULL;
    struct sl4_header *header = (void *)(scratch + 0x1000);
    result = read_retained_file(st, scratch, header, paths[0], colshare, COLS_ID,
                                &stage->files[0], &stage->allocations[0]);
    if (result == SL_OK)
        result = read_retained_file(st, scratch, header, paths[1], lut, FPL_LUT_SUP_ID,
                                    &stage->files[1], &stage->allocations[1]);
    mem_free(st->heap, scratch);
    if (result != SL_OK)
        drop_staged_pair(st, stage, 0);
    return result;
}

int fpl_v4_apply_lut_pair(struct sl_svc *svc, struct fpl_v4_staged_pair *stage)
{
    if (!svc || !stage || !stage->allocations[0] || !stage->allocations[1])
        return SL_BADARG;
    u32 retained = 0;
    int result = fpl_v4_start_lut_pair(svc, stage->files, &retained);
    drop_staged_pair((struct state *)svc, stage, retained);
    return result;
}

int fpl_v4_load_lut_pair(struct sl_svc *svc, const char *colshare, const char *lut)
{
    if (!svc || svc->version != SL4_SVC_VERSION)
        return SL_BADARG;
    struct fpl_v4_staged_pair stage = {0};
    int result = fpl_v4_stage_lut_pair(svc, colshare, lut, &stage);
    return result == SL_OK ? fpl_v4_apply_lut_pair(svc, &stage) : result;
}

static int home_span(u32 offset, u32 count, u32 stride, u32 limit)
{
    return !(offset & 3u) && offset >= sizeof(struct fpui_file) && offset <= limit &&
        count <= (limit - offset) / stride;
}

static int ft4s_header_valid(const struct fpui_file *h, const char *machine, u32 machine_bytes)
{
    return h->magic == FPUI_MAGIC && h->file_len >= sizeof *h && h->file_len <= MAX_BLOCK &&
        !differs(h->machine, machine, machine_bytes) &&
        home_span(h->pack_off, h->pack_len, 1, h->file_len) && h->pack_len >= 4 &&
        home_span(h->strs_off, h->n_str, 4, h->pack_off) &&
        home_span(h->refs_off, h->n_refs, 8, h->pack_off) &&
        home_span(h->vars_off, h->n_vars, 12, h->pack_off) &&
        home_span(h->texts_off, h->n_texts, 4, h->pack_off) &&
        (h->logo_len ? home_span(h->logo_off, h->logo_len, 1, h->pack_off) : h->logo_off == 0);
}

static int home_string_valid(const u8 *data, u32 offset, u32 limit)
{
    if (offset < sizeof(struct fpui_file))
        return 0;
    for (; offset < limit; ++offset)
        if (data[offset] == 0)
            return 1;
    return 0;
}

static int ft4s_contents_valid(const u8 *data, const struct fpui_file *h)
{
    u32 string_limit = h->logo_len ? h->logo_off : h->pack_off;
    const u32 *strings = (const void *)(data + h->strs_off);
    const u32 *refs = (const void *)(data + h->refs_off);
    const u32 *variables = (const void *)(data + h->vars_off);
    const u32 *texts = (const void *)(data + h->texts_off);
    for (u32 i = 0; i < h->n_str; ++i)
        if (!home_string_valid(data, strings[i], string_limit))
            return 0;
    for (u32 i = 0; i < h->n_refs; ++i)
        if (refs[2 * i] > h->pack_len - 4 || refs[2 * i + 1] >= h->n_str)
            return 0;
    for (u32 i = 0; i < h->n_vars; ++i) {
        const u32 *entry = variables + 3 * i;
        if ((entry[0] != 0 && entry[0] != FPUI_VAR_TEXT) ||
            !home_string_valid(data, entry[1], string_limit) ||
            (entry[0] == FPUI_VAR_TEXT && !home_string_valid(data, entry[2], string_limit)))
            return 0;
    }
    for (u32 i = 0; i < h->n_texts; ++i)
        if (!home_string_valid(data, texts[i], string_limit))
            return 0;
    return 1;
}

static int read_ft4s(struct state *st, const char *path, const char *machine, u32 machine_bytes,
                     u8 **data, u32 *bytes, void **allocation)
{
    u8 *scratch = mem_get(st->heap, 0x1000 + sizeof(struct fpui_file));
    if (!scratch)
        return SL_FULL;
    struct fpui_file *header = (void *)(scratch + 0x1000);
    int result = SL_IO;
    if (read_file_obj(scratch, path, header, sizeof *header) == sizeof *header) {
        result = SL_BADARG;
        if (ft4s_header_valid(header, machine, machine_bytes)) {
            result = read_owned_file(st, scratch, path, header, sizeof *header,
                                     header->file_len, header->file_len, data, allocation);
            if (result == SL_OK) {
                *bytes = header->file_len;
                if (!ft4s_contents_valid(*data, header))
                    result = SL_BADARG;
            }
        }
    }
    mem_free(st->heap, scratch);
    return result;
}

int fpl_v4_load_home(struct sl_svc *svc)
{
    struct state *st = (struct state *)svc;
    if (!st || st->running || !st->heap || st->ui_home)
        return SL_BADARG;
    const char machine[] = "TransFtTab";
    u8 *data;
    u32 bytes;
    void *allocation = 0;
    int result = read_ft4s(st, "\\fpSup\\UI\\FPSUP.BIN", machine, sizeof machine,
                           &data, &bytes, &allocation);
    if (result == SL_OK) {
        publish();
        result = fpl_v4_bind_home(svc, (void *)(uintptr_t)cached((u32)(uintptr_t)data), bytes);
    }
    if (result == SL_OK)
        st->fpl_home_allocation = allocation;
    else if (allocation)
        mem_free(st->heap, allocation);
    return result;
}

int fpl_v4_preflight_manager(struct sl_svc *svc)
{
    struct state *st = (struct state *)svc;
    if (!st || !st->heap || st->running)
        return SL_BADARG;
    const char machine[] = "TransColor";
    u8 *data;
    u32 bytes;
    void *allocation = 0;
    int result = read_ft4s(st, "\\fpSup\\UI\\COLOR.BIN", machine, sizeof machine,
                           &data, &bytes, &allocation);
    if (allocation)
        mem_free(st->heap, allocation);
    return result;
}

void fpl_v4_discard_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage)
{
    struct state *st = (struct state *)svc;
    if (!st)
        return;
    fpl_v4_discard_lut_pair(svc, stage);
    if (st->fpl_poff_registered || !st->fpl_boot_allocation)
        return;
    void *heap = st->heap;
    void *home = st->fpl_home_allocation;
    void *boot = st->fpl_boot_allocation;
    if (home)
        mem_free(heap, home);
    mem_free(heap, boot);
}

static int prepare_card_boot(struct sl_svc **service, struct fpl_v4_staged_pair *stage, int with_lut)
{
    if (!service || *service || !stage || stage->allocations[0] || stage->allocations[1])
        return SL_BADARG;
    void *heap = fpl_v4_firmware_heap();
    if (!heap)
        return SL_IO;
    u32 size = (fpl_v4_service_bytes() + FPL_V4_CACHE_LINE - 1u) & ~(FPL_V4_CACHE_LINE - 1u);
    u32 bytes = size + JOURNAL_BYTES + 2u * FPL_V4_CACHE_LINE;
    void *allocation = mem_get(heap, bytes);
    if (!allocation)
        return SL_FULL;
    uintptr_t raw = (uintptr_t)allocation;
    if (raw < 0x40000000u || raw >= 0x80000000u || bytes > 0x80000000u - raw) {
        mem_free(heap, allocation);
        return SL_BADARG;
    }
    u32 aligned = (raw + FPL_V4_CACHE_LINE - 1u) & ~(FPL_V4_CACHE_LINE - 1u);
    zero((void *)(uintptr_t)aligned, size + JOURNAL_BYTES);
    publish();
    u8 *owned = (void *)(uintptr_t)cached(aligned);
    struct sl_svc *svc = fpl_v4_service_init(owned, size, heap);
    if (!svc) {
        mem_free(heap, allocation);
        return SL_BADARG;
    }
    struct state *st = (struct state *)svc;
    st->fpl_boot_allocation = allocation;
    int result = fpl_v4_bind_journal(svc, owned + size, JOURNAL_BYTES);
#ifdef FPL_OPTIONAL_LUT
    /* Only an explicit off marker suppresses the LUT pair. A broken pair
     * must still fail the normal staging checks. */
    if (result == SL_OK && with_lut) {
        uint8_t flag[5];
        if (svc->file_read(svc, "\\FPLLUT.CFG", flag, sizeof flag) == 4 &&
            flag[0]=='O' && flag[1]=='F' && flag[2]=='F' && flag[3]=='1') {
            *service = svc;
            return SL_OK;
        }
    }
#endif
    if (result == SL_OK && with_lut)
        result = fpl_v4_stage_lut_pair(svc, "COL-Share_v0.0.1test.BIN", "LUT_v0.1.10test.BIN", stage);
    if (result == SL_OK)
        result = fpl_v4_load_home(svc);
    if (result == SL_OK)
        *service = svc;
    else
        fpl_v4_discard_boot(svc, stage);
    return result;
}

int fpl_v4_prepare_boot(struct sl_svc **service, struct fpl_v4_staged_pair *stage)
{
    return prepare_card_boot(service, stage, 1);
}

int fpl_v4_prepare_home_boot(struct sl_svc **service, struct fpl_v4_staged_pair *stage)
{
    return prepare_card_boot(service, stage, 0);
}

static int fpl_v4_stock_home_hooks(void)
{
    for (u32 i = 0; i < 4u; ++i)
        if (rd32(ui_site(i)) != ui_stock(i))
            return 0;
    return 1;
}

static void fpl_v4_restore_boot(void *object)
{
    struct state *st = (struct state *)((u8 *)object - offsetof(struct state, poff));
    fpl_v4_restore_journal(object);
    if (st->fpl_owns_cave && rd32(CAVE_ARENA) == FPL_CAVE_ACTIVE && fpl_v4_stock_home_hooks()) {
        st->fpl_owns_cave = 0;
        wr32(CAVE_ARENA, FPL_CAVE_RESTORED);
        publish();
    }
}

int fpl_v4_boot_region_ready(void)
{
    if (rd32(CAVE_ARENA) == FPL_CAVE_RESTORED) {
        u32 bump = rd32(CAVE_BUMP);
        if ((!bump || (bump >= CAVE_ARENA && bump <= CAVE_ARENA_END && !(bump & 7u))) &&
            fpl_v4_stock_home_hooks())
            return SL_OK;
        return SL_CONFLICT;
    }
    for (u32 at = CAVE_BUMP; at < CAVE_ARENA_END; at += sizeof(u32))
        if (rd32(at))
            return SL_CONFLICT;
    return SL_OK;
}

int fpl_v4_finish_features_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage,
                                int with_lut, const struct sl_row *rows, uint32_t row_count,
                                const void *strings, uint32_t string_bytes,
                                uint32_t (*start)(struct sl_svc *))
{
    struct state *st = (struct state *)svc;
#ifdef FPL_OPTIONAL_LUT
    const int tools_only = st && !st->ui_home && with_lut && !row_count && stage &&
                           !stage->allocations[0] && !stage->allocations[1];
    if (tools_only) with_lut = 0;
#else
    const int tools_only = 0;
#endif
    if (!st || !st->fpl_boot_allocation || (!st->ui_home && !tools_only) || st->svc.version ||
        !stage || (with_lut && (!stage->allocations[0] || !stage->allocations[1])) ||
        (!with_lut && !tools_only && (stage->allocations[0] || stage->allocations[1] || !row_count)) ||
        row_count > SL_PAGE_MAX || (row_count && (!rows || !strings || !string_bytes || string_bytes > 512u)))
        return SL_BADARG;
    /* Admit an empty arena or reuse ours after the upstream journal ran. */
    int result = fpl_v4_boot_region_ready();
    if (result != SL_OK)
        return result;
    result = fpl_v4_register_shutdown(svc);
    if (result != SL_OK)
        return result;
    st->fpl_owns_cave = 1;
    /* Without home hooks no veneer allocation will align the initial bump.
     * Reserve the marker and satisfy the warm restart alignment check. */
    wr32(CAVE_BUMP, tools_only ? ((CAVE_ARENA + 7u) & ~7u) : CAVE_ARENA);
    wr32(CAVE_ARENA, FPL_CAVE_ACTIVE);
    publish();
    if (tools_only) {
        svc->version = SL4_SVC_VERSION;
        return SL_OK;
    }
    result = fpl_v4_install_home_hooks(svc);
    if (result != SL_OK) {
        wr32(CAVE_BUMP, 0);
        return result;
    }
    svc->version = SL4_SVC_VERSION;
    if (with_lut)
        result = fpl_v4_apply_lut_pair(svc, stage);
    const uint32_t enabled = result == SL_OK && start ? start(svc) : ~0u;
    if (result == SL_OK && row_count && enabled) {
        /* The resident owns these built-in rows for the lifetime of the home page. */
        result = svc->borrow(svc, strings, (const u8 *)strings + string_bytes);
        if (result == SL_OK) {
            const u32 previous = st->cur;
            result = fpl_v4_enter_owner(svc, st->ui_sup);
            if (result == SL_OK) {
                for (uint32_t i = 0; i < row_count; ++i) {
                    if (start && (i >= 32 || !(enabled & (1u << i)))) continue;
                    const int index = svc->page_add(svc, rows + i);
                    if (index < 0) {
                        result = index;
                        break;
                    }
                }
                fpl_v4_leave_owner(svc);
                st->cur = previous;
            }
        }
    }
    if (result == SL_OK)
        result = fpl_v4_publish_home(svc);
    if (result != SL_OK)
        svc->version = 0;
    return result;
}

int fpl_v4_finish_feature_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage,
                                int with_lut, const struct sl_row *row,
                                const void *strings, uint32_t string_bytes)
{
    return fpl_v4_finish_features_boot(svc, stage, with_lut, row, row ? 1u : 0u,
                                       strings, string_bytes, 0);
}

int fpl_v4_finish_boot(struct sl_svc *svc, struct fpl_v4_staged_pair *stage)
{
    return fpl_v4_finish_feature_boot(svc, stage, 1, 0, 0, 0);
}
