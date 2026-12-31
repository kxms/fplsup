#!/usr/bin/env python3
"""Compile upstream file, owner, registry and page services for offline fp L use.

The partial service table deliberately advertises version zero. It must not
be passed to a complete LUT runtime until the remaining services exist.
"""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess

from build_upstream_lvb import upstream_functions, FILE_PATH, FILE_SHA256
from build_manager_runtime import SOURCES
from import_jft import UPSTREAM
from prepare_upstream_runtime import PinnedSources
from upstream_runtime_bindings import verified_bindings, apply_bindings
from verify_fpsup_isp import (verify_file_routines, verify_conversion_support,
                              verify_manager_ui_entries, verify_loader_home_hooks,
                              verify_loader_boot_entries)

FUNCTIONS = ("static void zero(", "static void copy(", "static int differs(", "static char upper(", "static int ncmp(",
             "static void publish(", "static void svc_publish(",
             "static void logrec(", "static int journal(", "static int overlaps(",
             "static int header_ok(",
             "static int svc_claim(", "static int svc_claim_res(", "static u32 svc_chain_next(",
             "static u32 svc_cave_alloc(", "static const char *svc_holder(",
             "static const char *svc_self(", "static void svc_log(",
             "static void undo_current(",
             "static void *svc_uncached(", "static const char *svc_self_path(",
             "static u32 read_file_obj(", "static int svc_file_is(", "static int svc_file_read(",
             "static int svc_provide(", "static void *svc_find(", "static int row_before(",
             "static u32 slen(", "static int listed(", "static int svc_sups_list(",
             "static int svc_disabled_get(", "static int svc_disabled_set(",
             "static int svc_page_add(", "static void svc_page_refresh(",
             "static u32 svc_page_count(", "static const struct sl_row *svc_page_row(")
ADAPTER_HEADER_PATH = Path(__file__).with_name("fpl_v4_adapter.h")
ADAPTER_HEADER = ADAPTER_HEADER_PATH.read_text(encoding="ascii")
LUT_PAIR_SOURCE = Path(__file__).with_name("fpl_v4_lut_pair.inc")


def build(checkout, fp, fpl, output, *, optional_lut=False):
    if output.exists():
        raise ValueError("Choose a new output directory")
    file_entries = verify_file_routines(fp, fpl)
    verify_conversion_support(fp, fpl)
    verify_manager_ui_entries(fp, fpl)
    for offset in (0xe91c, 0xeabc):
        original_code = fp[offset:offset + 128]
        if len(original_code) != 128 or original_code != fpl[offset:offset + 128]:
            raise ValueError("The fp L cache service does not match the upstream entry")
    upstream = PinnedSources(checkout, UPSTREAM)
    original = upstream.read(FILE_PATH)
    if sha256(original).hexdigest() != FILE_SHA256:
        raise ValueError("Unexpected pinned loader implementation")
    header_path = "fpSup/loader-v4/sloader4.h"
    header = upstream.read(header_path)
    if sha256(header).hexdigest() != SOURCES[header_path]:
        raise ValueError("Unexpected pinned service header")
    text = original.decode()
    structures = text[text.index("struct cand {"):text.index("/* --- helpers")]
    structures, replaced = re.subn(r"(?ms)^struct strings \{.*?^\};\n", "", structures)
    if replaced != 1:
        raise ValueError("Expected one upstream strings definition before the loader helpers")
    structures = structures.replace(
        "    u32 ui_sup;",
        "    struct fpl_home_group photo[2];\n"
        "    u32 fpl_home_install, fpl_poff_registered, fpl_owns_cave;\n"
        "    void *fpl_home_allocation, *fpl_boot_allocation;\n    u32 ui_sup;", 1)
    functions = upstream_functions(checkout, FILE_PATH, FILE_SHA256, FUNCTIONS)
    # Keep the menu offsets consumed by existing feature BINs. Four more
    # owners and 21 more services occupy exactly 14 private log records.
    # Store those records after the UI fields so all 96 remain usable.
    structures = structures.replace("struct logrec log[MAX_LOG];", "struct logrec log[INLINE_LOG];")
    structures = structures.replace("    char ui_pager[8];",
                                    "    char ui_pager[8];\n    struct logrec log_tail[MAX_LOG - INLINE_LOG];")
    if functions.count("&st->log[st->nlog]") != 1:
        raise ValueError("Unexpected upstream log writer")
    functions = functions.replace("&st->log[st->nlog]",
                                  "st->nlog < INLINE_LOG ? &st->log[st->nlog] : &st->log_tail[st->nlog - INLINE_LOG]")
    cave_path = "fpSup/fp_usb_shell/cave.py"
    cave_source = upstream.read(cave_path)
    cave_text = cave_source.decode()
    cave_values = {}
    for key in ("CAVE_BUMP", "CAVE_ARENA", "CAVE_ARENA_END"):
        found = re.search(rf"^{key} = (0x[0-9A-Fa-f]+)$", cave_text, re.M)
        if not found:
            raise ValueError(f"Pinned upstream cave.py is missing {key}")
        cave_values[key] = int(found.group(1), 16)
    if tuple(cave_values[k] for k in ("CAVE_BUMP", "CAVE_ARENA", "CAVE_ARENA_END")) != (
            0xC072E060, 0xC072E064, 0xC072EFB4):
        raise ValueError("Unexpected pinned upstream cave map")
    cave_start = cave_values["CAVE_BUMP"] - 0xc0000000
    cave_end = cave_values["CAVE_ARENA_END"] - 0xc0000000
    if any(fpl[cave_start:cave_end]) or fpl[cave_start:cave_end] != fp[cave_start:cave_end]:
        raise ValueError("Expected the same unused veneer region in both firmware images")
    home_path = "fpSup/loader-v4/fpsup_home.c"
    home = upstream.read(home_path)
    if sha256(home).hexdigest() != SOURCES[home_path]:
        raise ValueError("Unexpected pinned home/borrow implementation")
    # Preserve the complete upstream home implementation as a separately
    # staged source file. Only numeric firmware addresses with existing fp L
    # evidence may change; the page callbacks and their control flow stay
    # byte-for-byte upstream.
    bindings = verified_bindings(fp, fpl)
    home_hooks = verify_loader_home_hooks(fp, fpl)
    boot_entries = verify_loader_boot_entries(fp, fpl)
    ui_path = "fpSup/fpsup-ui/fpsup_ui.c"
    ui = upstream.read(ui_path)
    if sha256(ui).hexdigest() != SOURCES[ui_path]:
        raise ValueError("Unexpected pinned UI helpers")
    mapped_upstream, upstream_changes = apply_bindings(
        {FILE_PATH: original, home_path: home, ui_path: ui}, bindings)
    loader_fpl = mapped_upstream[FILE_PATH]
    home_fpl = mapped_upstream[home_path]
    ui_fpl = mapped_upstream[ui_path]
    home_changes = [change for change in upstream_changes if change["file"] == home_path]
    expected_home_sites = {0xC056461C, 0xC0564638, 0xC05E5B58, 0xC05E61C8, 0xC05E61E0}
    changed_home_sites = {int(change["source"], 16) for change in home_changes}
    if not expected_home_sites <= changed_home_sites:
        raise ValueError("The complete upstream home source lacks a verified fp L hook mapping")
    shared_helpers = upstream_functions(checkout, FILE_PATH, FILE_SHA256,
                                        ("static u32 cached(", "static char *make_path("))
    prefix = '#include <stddef.h>\n#include "fpl_v4_adapter.h"\n#include "home_groups.h"\n'
    prefix += 'typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;\n'
    prefix += '#define MAX_SUPS 36u\n#define MAX_CLAIMS 768u\n#define MAX_LOG 96u\n'
    prefix += '#define INLINE_LOG 82u\n#define MAX_SERVICES 37u\n#define NAME_MAX 40u\n#define MAX_BLOCK 0x01000000u\n'
    prefix += '#define POFF_WORDS 3u\n#define DRIVE_SD 1u\n'
    prefix += '#define JOURNAL_BYTES 0x8000u\n#define DS_MAX 30u\n'
    prefix += '#define DS_MAGIC 0x53445346u\n'
    prefix += '#define L_SUP 13u\n#define L_CONFLICT 16u\n#define L_REPAIRED 12u\n'
    prefix += '#define L_UI 0x32u\n#define S_PATH 0u\n'
    poff_mgr, poff_add = (boot_entries[name][1] for name in ("power_off_manager", "power_off_register"))
    prefix += f'#define poff_mgr() FW({poff_mgr:#010x}u,void *(*)(void))()\n'
    prefix += f'#define poff_add(m,o,f) FW({poff_add:#010x}u,u32 (*)(void *,void *,u32))(m,o,f)\n'
    for key, value in cave_values.items():
        prefix += f'#define {key} 0x{value:08X}u\n'
    prefix += '#define FW(a,t) ((t)(uintptr_t)(a))\n'
    for macro in ("dcache", "icache"):
        prefix += next(line for line in text.splitlines() if line.startswith(f"#define {macro}()")) + "\n"
    prefix += '#define mem_heap(c) FW(0xc001cf78u,void *(*)(u32))(c)\n'
    prefix += '#define mem_get(h,n) FW(0xc001d038u,void *(*)(void *,u32,u32,u32,u32))(h,n,0,0,0)\n'
    prefix += '#define mem_free(h,p) FW(0xc001d2b8u,void (*)(void *,void *))(h,p)\n'
    for macro, name, signature, args in (
        ("f_ctor(o,v)", "constructor", "void (*)(void *,u32)", "o,v"),
        ("f_open(o,p)", "open", "u32 (*)(void *,const char *,u32)", "o,p,1"),
        ("f_read(o,b,n,a)", "read", "void (*)(void *,void *,u32,u32 *)", "o,b,n,a"),
        ("f_close(o)", "close", "void (*)(void *)", "o"),
        ("f_dtor(o)", "destructor", "void (*)(void *,u32)", "o,2"),
    ):
        prefix += f'#define {macro} FW({file_entries[name]}u,{signature})({args})\n'
    prefix += f'#define f_create(o,p) FW({file_entries["open"]}u,u32 (*)(void *,const char *,u32))(o,p,7)\n'
    prefix += f'#define f_write(o,b,n) FW({file_entries["write"]}u,u32 (*)(void *,const void *,u32))(o,b,n)\n'
    bridge = """
/* UI, COL-Share and LUT owners are separate from the SD feature slots. */
_Static_assert(MAX_SUPS >= 32 + 3 && MAX_SERVICES >= 32 + 3, "insufficient v4 capacity");
_Static_assert(offsetof(struct state, nrows) == 0x4a34 &&
               offsetof(struct state, rows) == 0x4a38 &&
               offsetof(struct state, ui_home) == 0x4d64 &&
               offsetof(struct state, ui_page) == 0x4d68, "feature menu layout changed");
void *fpl_v4_firmware_heap(void) { return mem_heap(0); }
u32 fpl_v4_service_bytes(void) { return sizeof(struct state); }
int fpl_v4_register_owner(struct sl_svc *svc,u32 id,u32 raw,u32 bytes,const char *path,
                          const char *name,const char *display) {
    if (!svc || !id || !path || !name || !name[0] || !bytes || (raw & 63u) ||
        raw < 0x40000000u || raw >= 0x80000000u || bytes > 0x80000000u - raw)
        return SL_BADARG;
    struct state *st = (struct state *)svc;
    if (st->running)
        return SL_BADARG;
    u32 length = 0;
    while (length < sizeof st->sups[0].path && path[length])
        ++length;
    if (!length || length == sizeof st->sups[0].path)
        return SL_BADARG;
    u32 name_length = 0;
    while (name_length < sizeof st->sups[0].name && name[name_length])
        ++name_length;
    if (!name_length || name_length == sizeof st->sups[0].name)
        return SL_BADARG;
    u32 display_length = 0;
    if (display)
        while (display_length < sizeof st->sups[0].disp && display[display_length])
            ++display_length;
    if (display_length == sizeof st->sups[0].disp)
        return SL_BADARG;
    for (u32 i = 0; i < st->nsups; ++i) {
        const struct sup *other = st->sups + i;
        if (other->id == id || (raw < other->ublock + other->size && other->ublock < raw + bytes))
            return SL_CONFLICT;
    }
    if (st->nsups == MAX_SUPS)
        return SL_FULL;
    struct sup *owner = st->sups + st->nsups;
    zero(owner, sizeof *owner);
    for (u32 i = 0; i <= name_length; ++i)
        owner->name[i] = name[i];
    for (u32 i = 0; i < display_length; ++i)
        owner->disp[i] = display[i];
    owner->disp[display_length] = 0;
    owner->id = id;
    owner->ublock = raw;
    owner->block = (void *)(uintptr_t)cached(raw);
    owner->size = bytes;
    owner->state = SL_KEEP;
    for (u32 i = 0; i <= length; ++i)
        owner->path[i] = path[i];
    return (int)st->nsups++;
}
int fpl_v4_enter_owner(struct sl_svc *svc,u32 index) {
    struct state *st = (struct state *)svc;
    if (!st || !st->jbase)
        return SL_BADARG;
    u32 bump = *(volatile u32 *)(uintptr_t)CAVE_BUMP;
    if (bump < CAVE_ARENA || bump > CAVE_ARENA_END || st->running ||
        index >= st->nsups || st->sups[index].state != SL_KEEP)
        return SL_BADARG;
    st->cur = index;
    st->running = 1;
    return SL_OK;
}
void fpl_v4_leave_owner(struct sl_svc *svc) {
    struct state *st = (struct state *)svc;
    if (st)
        st->running = 0;
}
/* Invoke the pinned upstream entry ABI against resident-owned service state.
 * SL_KEEP retains this owner until power-off, matching Loader v4. A failed
 * entry rolls back claims and registrations. Borrowed GUI storage may still
 * require the code block to stay resident. */
int fpl_v4_invoke_owner(struct sl_svc *svc,u32 index,u32 entry) {
    struct state *st = (struct state *)svc;
    if (!st || !entry || fpl_v4_enter_owner(svc,index) != SL_OK)
        return SL_BADARG;
    struct sup *owner = st->sups + index;
    u32 base = (u32)(uintptr_t)owner->block;
    const struct sl4_header *header = (const struct sl4_header *)owner->block;
    if (!owner->block || !owner->path[0] ||
        owner->size < SL4_HEADER_LEN ||
        !header_ok(header, sizeof *header, header->file_len) ||
        header->sup_id != owner->id || header->block_size > owner->size ||
        !(header->flags & SL_F_CACHED_OK) || st->svc.version < header->min_svc ||
        entry < base || entry - base != header->entry_off) {
        st->running = 0;
        return SL_BADARG;
    }
    owner->version = header->version;
    st->jmark = (u32)(uintptr_t)st->jcur;
    st->cmark = st->nclaims;
    const u32 service_mark = st->nserv;
    int result = ((int (*)(void *,const struct sl_svc *,const char *))(uintptr_t)entry)(
        owner->block, &st->svc, owner->path);
    st->running = 0;
    if (result == SL_KEEP) {
        owner->state = SL_KEEP;
        owner->status = SL_S_LOADED;
        return SL_KEEP;
    }
    undo_current(st);
    st->nserv = service_mark;
    owner->block = 0;
    owner->state = SL_RELEASE;
    owner->status = SL_S_RELEASED;
    return SL_RELEASE;
}
/* The resident loader owns the journal lifetime; bind its writable storage
 * before admitting modules. This avoids a second, untracked allocation. */
int fpl_v4_bind_journal(struct sl_svc *svc, void *journal, u32 bytes) {
    struct state *st = (struct state *)svc;
    if (!st || !journal || ((uintptr_t)journal & 3u) ||
        bytes < JOURNAL_BYTES || (bytes & 3u) || st->running || st->jbase)
        return SL_BADARG;
    st->jbase = journal;
    st->jcur = st->jbase;
    st->jend = st->jbase + bytes / 4u;
    st->jbase[0] = 0;
    return SL_OK;
}
extern void fpl_v4_restore_journal(void *object);
static void fpl_v4_restore_boot(void *object);
int fpl_v4_register_shutdown(struct sl_svc *svc) {
    struct state *st = (struct state *)svc;
    if (!st || !st->jbase || st->running)
        return SL_BADARG;
    st->poff[0] = (u32)(uintptr_t)st->poff - 8u;
    st->poff[1] = (u32)(uintptr_t)&fpl_v4_restore_boot;
    st->poff[2] = (u32)(uintptr_t)st->jbase;
    publish();
    for (u32 list = 0; list < 2u; ++list) {
        if (st->fpl_poff_registered & (1u << list))
            continue;
        void *manager = poff_mgr();
        if (!manager || !poff_add(manager, st->poff, list))
            return SL_IO;
        st->fpl_poff_registered |= 1u << list;
    }
    return SL_OK;
}
/* Bind loader-owned file/list/string storage before exposing SupManager writes. */
int fpl_v4_bind_disabled_state(struct sl_svc *svc, u8 *file, u32 file_len,
                               u32 *disabled, const struct strings *strings) {
    struct state *st = (struct state *)svc;
    const char dir[] = "\\\\fpSup";
    const char self[] = "LOADER.BIN";
    uintptr_t file_at = (uintptr_t)file, dis_at = (uintptr_t)disabled;
    if (!st || !file || file_len < 64u || file_len > MAX_BLOCK || !disabled ||
        !strings || !strings->dir || !strings->self || st->running || st->file ||
        ((uintptr_t)disabled & 3u) || file_len > UINTPTR_MAX - file_at ||
        dis_at < file_at || dis_at > file_at + file_len ||
        file_at + file_len - dis_at < 8u + 4u * DS_MAX ||
        disabled[0] != DS_MAGIC || disabled[1] > DS_MAX ||
        differs(strings->dir, dir, sizeof dir) || differs(strings->self, self, sizeof self))
        return SL_BADARG;
    st->file = file; st->file_len = file_len; st->dis = disabled; st->str = strings;
    return SL_OK;
}
/* The host supplies a retained, writable FT4S on the GUI thread. */
int fpl_v4_bind_home(struct sl_svc *svc, void *home, u32 bytes) {
    struct state *st = (struct state *)svc;
    if (!st || st->ui_home || bytes < sizeof(struct fpui_file))
        return SL_BADARG;
    const struct fpui_file *h = fpui_file(home);
    if (!h || h->file_len != bytes || bytes > 0x01000000u)
        return SL_BADARG;
    if ((h->vars_off & 3u) || h->vars_off < sizeof *h || h->vars_off > bytes ||
        h->n_vars <= V_GO || h->n_vars > (bytes - h->vars_off) / 12u ||
        (h->texts_off & 3u) || h->texts_off < sizeof *h || h->texts_off > bytes ||
        h->n_texts <= T_GO || h->n_texts > (bytes - h->texts_off) / 4u)
        return SL_BADARG;
    const u8 *base = home;
    const u32 *var = (const u32 *)(base + h->vars_off) + 3u * V_GO;
    const u32 text = ((const u32 *)(base + h->texts_off))[T_GO];
    const char name[] = "FT_Go";
    const char slot[] = "FT_GO__________________________";
    _Static_assert(sizeof slot == SL_GO_MAX, "FT4S page request slot size changed");
    if (var[0] || var[2] || var[1] < sizeof *h || var[1] > bytes - sizeof name ||
        text < sizeof *h || text > bytes - sizeof slot ||
        (text < h->vars_off + 12u * h->n_vars && h->vars_off < text + sizeof slot) ||
        (text < h->texts_off + 4u * h->n_texts && h->texts_off < text + sizeof slot) ||
        differs(base + var[1], name, sizeof name) || differs(base + text, slot, sizeof slot))
        return SL_BADARG;
    st->ui_home = home;
    *(char *)fpui_text(home, T_GO) = 0;
    return SL_OK;
}
/* Reuse upstream's installer. Make sure its repair-on-claim path cannot
 * overwrite an entry owned by another active resident. */
int fpl_v4_install_home_hooks(struct sl_svc *svc) {
    struct state *st = (struct state *)svc;
    if (!st || st->running || !st->jbase || !st->ui_home || st->fpl_poff_registered != 3u ||
        st->ui_sup != MAX_SUPS || ui_state())
        return SL_BADARG;
    if (st->nsups > MAX_SUPS - 3u || st->nclaims > MAX_CLAIMS - 4u || st->jend - st->jcur < 13)
        return SL_FULL;
    const u32 bump = rd32(CAVE_BUMP);
    if (bump < CAVE_ARENA || bump >= CAVE_ARENA_END ||
        ((bump + 7u) & ~7u) > CAVE_ARENA_END - 32u)
        return SL_FULL;
    for (u32 i = 0; i < 4u; ++i)
        if (rd32(ui_site(i)) != ui_stock(i))
            return SL_CONFLICT;
    const struct strings paths = {
        "\\\\fpSup", "LOADER.BIN", 0, 0, "\\\\fpSup\\\\UI\\\\FPSUP.BIN",
    };
    u8 scratch[NAME_MAX + 8u];
    u32 first = st->nsups, previous = st->cur;
    const u32 *journal_before = st->jcur;
    ui_early(st, scratch, &paths);
    if (st->ui_sup != first) {
        /* ui_early may already have journaled a claim or reserved veneers. */
        if (st->jcur != journal_before)
            undo_current(st);
        st->nsups = first;
        st->cur = previous;
        wr32(CAVE_BUMP, bump);
        wr32((uintptr_t)&ft4_st, 0);
        return SL_CONFLICT;
    }
    st->cur = previous;
    return SL_OK;
}
int fpl_v4_publish_home(struct sl_svc *svc) {
    struct state *st = (struct state *)svc;
    if (!st || st != ui_state() || st->running || st->ui_sup >= st->nsups ||
        !st->ui_home || st->fpl_home_install)
        return SL_BADARG;
    u8 *home = st->ui_home;
    const struct fpui_file *header = fpui_file(home);
    if (!header || (header->n_vars != V_GO + 1u && header->n_vars != PHOTO_VARS) || header->n_texts != T_COUNT)
        return SL_BADARG;
    /* A partially installed page may lend strings. Keep its storage and
     * refuse a second installation even when the native call fails. */
    st->fpl_home_install = 1u;
    home_initial(st, home);
    u32 result = fpui_install(svc, home);
    if (result)
        return -(int)(0x100u + result);
    home_subscribe(home);
    if (header->n_vars == PHOTO_VARS) photo_subscribe(home);
    st->fpl_home_install = 2u;
    return SL_OK;
}
/* Adapt upstream home_key's open branch to a row index from the resident host.
 * The host dispatches on the GUI thread with its retained FT4S resource. */
int fpl_v4_open_row(struct sl_svc *svc, u32 index) {
    struct state *st = (struct state *)svc;
    if (!st || st->ui_going || !st->ui_home)
        return SL_BADARG;
    const struct sl_row *row = svc_page_row(svc, index);
    if (!row || (row->kind != SL_ROW_JUMP && row->kind != SL_ROW_ACTION) || !row->open)
        return SL_BADARG;
    char *request = (char *)fpui_text(st->ui_home, T_GO);
    if (!request || *request || !fpui_var(st->ui_home, V_GO))
        return SL_BADARG;
    st->ui_going = 1;
    int result = row->open(row->arg);
    st->ui_going = 0;
    if (result != SL_OK)
        *request = 0;
    else if (*request) {
        if (++st->ui_goseq == 0)
            ++st->ui_goseq;
        fpui_set(st->ui_home, V_GO, st->ui_goseq);
    }
    return result;
}
int fpl_v4_show_home_group(struct sl_svc *svc, const struct sl_row *rows, u32 count) {
    struct state *st = (struct state *)svc;
    if (!st || !st->ui_home || st->fpl_home_install != 2u || !st->ui_going ||
        (count != 2u && count != 4u) || !rows)
        return SL_BADARG;
    const struct fpui_file *header = fpui_file(st->ui_home);
    if (!header || header->n_vars != PHOTO_VARS) return SL_BADARG;
    u32 zoom = count == 4u;
    if (!fpl_home_group_select(&st->photo[zoom], rows, count)) return SL_BADARG;
    for (u32 k=0; k<count; ++k) photo_slot(st, k+2u*zoom);
    return svc_ui_go(svc, zoom ? "FT_Zoom" : "FT_HDR");
}
/* Upstream home_go clears T_GO when the destination resets FT_Go to zero. */
void fpl_v4_page_entered(struct sl_svc *svc, u32 go_value) {
    struct state *st = (struct state *)svc;
    if (!st || st->ui_going || !st->ui_home || go_value)
        return;
    char *request = (char *)fpui_text(st->ui_home, T_GO);
    if (request)
        *request = 0;
}
u32 fpl_v4_string_owns(u32 reader,u32 pointer) { return str_owns_c(reader,pointer); }
u32 fpl_v4_string_remaining(u32 reader,u32 pointer) { return str_remain_c(reader,pointer); }
struct sl_svc *fpl_v4_service_init(void *area,u32 bytes,void *heap) {
    if(!area || !heap || ((uintptr_t)area&7u) || bytes<sizeof(struct state))return 0;
    struct state *st=area;zero(st,sizeof *st);st->heap=heap;
    st->ui_sup=MAX_SUPS;
    /* The boot host still owns native admission and version publication. */
    st->svc.uncached=svc_uncached;st->svc.self_path=svc_self_path;
    st->svc.claim=svc_claim;st->svc.claim_res=svc_claim_res;
    st->svc.chain_next=svc_chain_next;st->svc.cave_alloc=svc_cave_alloc;
    st->svc.publish=svc_publish;st->svc.log=svc_log;st->svc.holder=svc_holder;
    st->svc.self=svc_self;
    st->svc.file_is=svc_file_is;st->svc.file_read=svc_file_read;
    st->svc.provide=svc_provide;st->svc.find=svc_find;
    st->svc.page_add=svc_page_add;st->svc.page_refresh=svc_page_refresh;
    st->svc.page_count=svc_page_count;st->svc.page_row=svc_page_row;
    st->svc.sups_list=svc_sups_list;st->svc.disabled_get=svc_disabled_get;
    st->svc.disabled_set=svc_disabled_set;
    st->svc.borrow=svc_borrow;st->svc.ui_go=svc_ui_go;
    return &st->svc;
}
"""
    output.mkdir(parents=True)
    (output / "sloader4.h").write_bytes(header)
    colshare_path = "fpSup/colshare/colshare.h"
    colshare_header = upstream.read(colshare_path)
    (output / "colshare.h").write_bytes(colshare_header)
    pair = LUT_PAIR_SOURCE.read_bytes()
    (output / LUT_PAIR_SOURCE.name).write_bytes(pair)
    adapter_header = ADAPTER_HEADER.encode("ascii")
    (output / "fpl_v4_adapter.h").write_bytes(adapter_header)
    (output / "fpsup_ui.c").write_bytes(ui_fpl)
    (output / "fpsup_home_fpl.c").write_bytes(home_fpl)
    (output / "fpsup_home.c").write_bytes(home_fpl)
    stock_names = {"gui": "STOCK_GUI", "resolve": "STOCK_RES",
                   "owns": "STOCK_OWN", "remaining": "STOCK_REM"}
    hook_config = "/* Exact fp L 3.02 addresses and stock words for pinned fpSup fpsup_home.c. */\n"
    for name, macro in stock_names.items():
        hook_config += f'#define {macro} {home_hooks[name]["stock_word"]}u\n'
        hook_config += f'#define FPL_HOME_{name.upper()}_SITE {home_hooks[name]["address"]}u\n'
    (output / "fpsup_home_fpl_config.h").write_text(hook_config, encoding="ascii")
    (output / "sloader4_fpl.c").write_bytes(loader_fpl)
    loader_object = output / "sloader4-home-fpl.o"
    loader_flags = [
        "clang", "--target=armv7a-none-eabi", "-mcpu=cortex-a9", "-mthumb",
        "-mfloat-abi=soft", "-mfpu=none", "-mstackrealign", "-ffreestanding",
        "-fno-builtin", "-nostdlib", "-fno-jump-tables", "-fropi", "-fno-addrsig",
        "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
        "-DFPSUP_UI=1", "-DCAVE_BUMP=0xC072E060u", "-DCAVE_ARENA=0xC072E064u",
        "-DCAVE_ARENA_END=0xC072EFB4u", "-DLOAD_DONE_US=0xC072F6F8u", "-include",
        str(output / "fpsup_home_fpl_config.h"), "-I", str(output), "-c",
        str(output / "sloader4_fpl.c"), "-o", str(loader_object),
    ]
    subprocess.run(loader_flags, check=True)
    resident_home = home_fpl.decode()
    resident_edits = (
        ('"str_res:\\n"', '".global fpl_v4_string_resolve\\n"\n'
                           '    "fpl_v4_string_resolve:\\n"\n    "str_res:\\n"'),
        ('"str_head:\\n"', '".global str_head\\n"\n    "str_head:\\n"'),
        ("static void home_dirty(struct state *st, u32 row)\n{\n    if (!st->ui_home) return;",
         "static void home_dirty(struct state *st, u32 row)\n{\n"
         "    if (!st->ui_home || st->fpl_home_install != 2u) return;"),
    )
    for original_text, adapted in resident_edits:
        if resident_home.count(original_text) != 1:
            raise ValueError("Unexpected pinned home resident adapter anchor")
        resident_home = resident_home.replace(original_text, adapted, 1)
    # Reuse exactly the stock row renderer with a separate variable bank.
    start = resident_home.index('static void home_slot(')
    slot = resident_home[start:resident_home.index('static void home_hint(', start)]
    photo = slot.replace('home_slot(', 'photo_slot(').replace('home_row(st, k)', 'photo_row(st, k)').replace('vi(', 'photo_vi(')
    resident_home += """
#define PHOTO_VARS (V_GO + 2u + HOME_SLOTS * G_COUNT)
static u32 photo_vi(u32 g, u32 k) { return V_GO + 2u + g * HOME_SLOTS + k; }
static const struct sl_row *photo_row(struct state *st, u32 k) {
    const struct fpl_home_group *group = &st->photo[k >= 2u];
    u32 index = k < 2u ? k : k - 2u;
    return index < group->count ? group->rows + index : 0;
}
""" + photo + """
static u32 photo_choice(uintptr_t desc, u32 k) {
    struct state *st = ui_state();
    if (!st || !st->ui_home || k >= HOME_SLOTS) return 0;
    const struct sl_row *r = photo_row(st,k);
    u32 v = fpui_value(desc);
    if (v != 255u && r) {
        if (v < home_choices(r)) r->set(r->arg,(int)v);
        photo_slot(st,k);
        fpui_set(st->ui_home,photo_vi(G_CHOICE,k),255u);
    }
    return 0;
}
"""
    for k in range(6):
        resident_home += f'static u32 photo_choice{k}(uintptr_t d) {{return photo_choice(d,{k});}}\n'
    resident_home += 'static void photo_subscribe(const u8 *b) {\n'
    for k in range(6):
        resident_home += f'    fpui_watch(b,photo_vi(G_CHOICE,{k}),&photo_choice{k});\n'
    resident_home += '}\n'
    (output / "fpsup_home_resident.c").write_text(resident_home)
    group_header = Path(__file__).with_name('home_groups.h').read_bytes()
    (output / 'home_groups.h').write_bytes(group_header)
    shutdown_path = "fpSup/loader-v4/sloader4_entry.S"
    shutdown_source = upstream.read(shutdown_path)
    startup_assembly = shutdown_source.decode()
    start = startup_assembly.index("\nunhook:\n")
    end = startup_assembly.index("\n.align 2\nstrs:", start)
    shutdown, count = re.subn(r"(?ms)^#ifdef POFF_HOOK\n.*?^#endif\n", "",
                              startup_assembly[start:end])
    if count != 1:
        raise ValueError("Unexpected pinned shutdown callback shape")
    shutdown = shutdown.replace("unhook:", "fpl_v4_restore_journal:", 1)
    shutdown = (".syntax unified\n.text\n.arm\n.balign 4\n"
                ".equ F_DCACHE, 0xc000e91c\n.equ F_ICACHE, 0xc000eabc\n"
                ".global fpl_v4_restore_journal\n" + shutdown + "\n")
    (output / "loader-services.c").write_text(
        prefix + '#define FPSUP_UI 1\n' + structures +
        'static void home_dirty(struct state *st, u32 row);\n' + functions + shared_helpers +
        '#include "fpsup_home_fpl_config.h"\n#include "fpsup_home_resident.c"\n' +
        '__asm__(' + json.dumps(shutdown) + ');\n' +
        bridge + '\n#include "fpl_v4_lut_pair.inc"\n')
    subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                    "-mfloat-abi=soft", "-mfpu=none", "-mstackrealign", "-Os", "-ffreestanding", "-fno-builtin",
                    *(["-DFPL_OPTIONAL_LUT"] if optional_lut else []),
                    "-c", str(output / "loader-services.c"), "-o", str(output / "loader-services.o")], check=True)
    manifest = {"feature_limit": 32, "optional_lut": optional_lut, "upstream_commit": UPSTREAM, "source_sha256": FILE_SHA256,
                "reused_functions": list(FUNCTIONS) + ["static u32 cached(", "static char *make_path("],
                "advertised_version": 0, "camera_ready": False,
                "additional_source_sha256": {home_path: SOURCES[home_path], ui_path: SOURCES[ui_path],
                                             cave_path: sha256(cave_source).hexdigest(),
                                             colshare_path: sha256(colshare_header).hexdigest(),
                                             shutdown_path: sha256(shutdown_source).hexdigest(),
                                             "lut/fpl_v4_adapter.h": sha256(adapter_header).hexdigest(),
                                             "lut/home_groups.h": sha256(group_header).hexdigest(),
                                             "lut/fpl_v4_lut_pair.inc": sha256(pair).hexdigest()},
                "mapped_upstream_home": {
                    "output": "fpsup_home_fpl.c",
                    "config_header": "fpsup_home_fpl_config.h",
                    "source_sha256": SOURCES[home_path],
                    "mapped_sha256": sha256(home_fpl).hexdigest(),
                    "mapped_occurrences": home_changes,
                    "verified_hook_sites": home_hooks,
                    "preserved_upstream_callbacks": True,
                    "retained_child_row_views": True,
                    "compiled_into_service_object": True,
                    "resident_source": "fpsup_home_resident.c",
                    "resident_sha256": sha256(resident_home.encode()).hexdigest(),
                    "camera_ready": False,
                },
                "complete_upstream_loader_reference": {
                    "source": FILE_PATH,
                    "source_sha256": FILE_SHA256,
                    "mapped_sha256": sha256(loader_fpl).hexdigest(),
                    "mapped_occurrences": [change for change in upstream_changes
                                           if change["file"] == FILE_PATH],
                    "object": loader_object.name,
                    "object_sha256": sha256(loader_object.read_bytes()).hexdigest(),
                    "compiled_with_upstream_home_and_ui": True,
                    "linked_into_resident_or_card_package": False,
                    "camera_ready": False,
                    "compile_flags": loader_flags[1:loader_flags.index("-c")],
                },
                "reused_upstream_string_helpers": {
                    "resolve": "fpsup_home.c:str_res -> fpl_v4_string_resolve",
                    "owns": "fpsup_home.c:str_owns_c -> fpl_v4_string_owns",
                    "remaining": "fpsup_home.c:str_remain_c -> fpl_v4_string_remaining",
                },
                # Every current sl_svc function used by the pinned runtime has
                # an implementation, but those functions are not callable by
                # a live SUP until the resident host binds the hooks below.
                "missing_services": [],
                "missing_host_hooks": [
                    "invoke fpl_v4_register_shutdown and fpl_v4_install_home_hooks from the loader-owned GUI bootstrap",
                    "call fpl_v4_load_home and fpl_v4_publish_home at their corresponding startup stages",
                    "call fpl_v4_load_lut_pair from loader-owned startup outside reclaimable FPL plugin slots",
                    "bind persistent disabled-list storage and its LOADER.BIN identity",
                    "if same-boot LUT Sup unload is required, adapt fp L UI_UNSUBSCRIBE, unload_layout, and release_cache to track and tear down every upstream watcher, NBR layout, and image before releasing borrowed owner storage; pinned fpSup helpers do not expose this teardown",
                    "provide the resident-owned manager page host and transition path before ordinary Sups load",
                ],
                "implemented_upstream_services": list(FUNCTIONS),
                "implemented_fpl_owner_adapter": ["fpl_v4_firmware_heap", "fpl_v4_register_owner", "fpl_v4_enter_owner",
                                                   "fpl_v4_leave_owner", "fpl_v4_invoke_owner",
                                                   "fpl_v4_start_lut_pair", "fpl_v4_load_lut_pair",
                                                   "fpl_v4_load_home", "fpl_v4_install_home_hooks",
                                                   "fpl_v4_publish_home", "fpl_v4_register_shutdown",
                                                   "fpl_v4_prepare_boot", "fpl_v4_finish_boot", "fpl_v4_discard_boot",
                                                   "fpl_v4_finish_features_boot",
                                                   "fpl_v4_preflight_manager", "fpl_v4_boot_region_ready"],
                "owner_registration_metadata": ["sup_id", "raw_block", "block_size", "path",
                                                "filename", "display_name"],
                "requires_before_admission": ["bind a writable 32 KiB journal owned by the resident loader",
                                              "initialize the shared fpSup cave bump once per boot"],
                "remaining_integration": ["see missing_host_hooks; service version remains zero until all are bound"],
                "object_sha256": sha256((output / "loader-services.o").read_bytes()).hexdigest()}
    manifest["adapter_header_sha256"] = sha256(adapter_header).hexdigest()
    manifest["service_header_sha256"] = sha256(header).hexdigest()
    (output / "loader-services.json").write_text(json.dumps(manifest, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("fp_main", type=Path)
    parser.add_argument("fp_l_main", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--optional-lut", action="store_true", help="Allow ordinary cards to disable LUT with FPLLUT.CFG")
    args = parser.parse_args()
    try:
        build(args.checkout, args.fp_main.read_bytes(), args.fp_l_main.read_bytes(), args.output, optional_lut=args.optional_lut)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build partial loader services: {exc}\n")
    print("Compiled upstream service component; service version remains zero (not camera ready).")


if __name__ == "__main__":
    main()
