"""Experimental fp L ISP profile with a dedicated request key."""

from pathlib import Path, PurePosixPath
import struct

from native_controls_profile import replace_once
from verify_fpsup_isp import FPL_DATA_BASE, FPL_ROOT, MAIN_BASE, verify_catalogue, words


PROFILE = "independent-lut-offline"
ISP_KEY = 0x28
CARRIER_ENUM = 0
CARRIER_ROW = 0
COLS_HEADER = "fpSup/colshare/colshare.h"
NATIVE_DIR = PurePosixPath("fpSup/lut/native")
EXTRA_TABLES = {
    0x18: (0xc0b70008, 36, 24),
    0x20: (0xc0b70368, 34, 24),
    0x30: (0xc2f29c0c, 35, 20),
    0x88: (0xc0b73508, 14, 8),
}
ROOT_STRIDES = (8, 24, 24, 24, 24, 20, 20, 20, 4, 4, 292, 292, 100, 8, 8, 8, 8, 8)


def verify_independent_mode(main, data):
    verify_catalogue(main, data)
    if words(main, 0xc2e50f34, 2) != (CARRIER_ENUM, CARRIER_ROW):
        raise ValueError("Unexpected stock Standard COLOR row")
    root = FPL_ROOT - FPL_DATA_BASE
    for index, stride in enumerate(ROOT_STRIDES):
        offset = index * 8
        pointer, count = struct.unpack_from("<II", data, root + offset)
        if offset in EXTRA_TABLES and (pointer, count, stride) != EXTRA_TABLES[offset]:
            raise ValueError(f"Unexpected alternate ISP root pair {offset:#x}")
        image, base = (data, FPL_DATA_BASE) if pointer >= FPL_DATA_BASE else (main, MAIN_BASE)
        start = pointer - base
        if not 0 <= start < start + count * stride <= len(image):
            raise ValueError(f"Unexpected ISP root pair span {offset:#x}")
        if any(struct.unpack_from("<I", image, start + j * stride)[0] == ISP_KEY
               for j in range(count)):
            raise ValueError(f"Dedicated key already appears in ISP table {offset:#x}")
    if words(main, 0xc02d1230, 7) != (
        0xe5d100e0, 0xe3500000, 0x05910118, 0x13a00022, 0x00810100, 0x05900030, 0xe12fff1e
    ):
        raise ValueError("Unexpected shared ISP key reader")
    if words(main, 0xc02d4a54, 4) != (0xe0821100, 0xe792c100, 0xe591b030, 0xe58d3018):
        raise ValueError("Unexpected monitor and JPEG tone key reader")


def expand_colshare_contract(files):
    source = files[COLS_HEADER].decode()
    source = replace_once(source, "#define COLS_REC_MAX     12u", "#define COLS_REC_MAX     20u")
    extra = " || ".join(f"(o) == {word:#04x}u" for pair in EXTRA_TABLES for word in (pair, pair + 4))
    source = replace_once(source, "(o) == 0x70u || (o) == 0x74u)",
                          f"(o) == 0x70u || (o) == 0x74u || \\\n                          {extra})")
    files[COLS_HEADER] = source.encode()


def adapt_independent_colshare(files, path):
    expand_colshare_contract(files)
    source = files[path].decode()
    source = replace_once(source, "#define CS_NROOT 6u", "#define CS_NROOT 10u")
    source = replace_once(source, "    default: o = 0x70u;", "    case 5: o = 0x70u;")
    end = "*count = 36u; break;\n    }\n    return o;"
    extra = "".join(f"    case {i}: o = {offset:#04x}u; *table = {ptr:#010x}u; *count = {count}u; break;\n"
                    for i, (offset, (ptr, count, _)) in enumerate(EXTRA_TABLES.items(), 6))
    source = replace_once(source, end, "*count = 36u; break;\n" + extra + "    }\n    return o;")
    source = replace_once(source, "static void keys(void) { wr(KEY_MODE,",
                          'static void keys(void) { __asm__ volatile("dmb ish" ::: "memory"); wr(KEY_MODE,')
    source = replace_once(source, '"   mvn     ip, #0\\n"                       /* the PQ caches',
                          '"   dmb     ish\\n"\n'
                          '"   mvn     ip, #0\\n"                       /* the PQ caches')
    source = replace_once(source,
                          "    else { k->rec[i].key = k->rec[k->nrec - 1u].key; k->rec[i].rec = k->rec[k->nrec - 1u].rec; k->nrec--; }",
                          """    else {
        /* A deferred cursor can leave a different row's record in use. */
        u32 shown = row_of(L, sup, key);
        if (L->shown == shown && L->shown_rec == (u32)(uintptr_t)k->rec[i].rec && !L->down)
            root_write(L, 0, 0);
        k->rec[i] = k->rec[--k->nrec];
    }""")
    files[path] = source.encode()


def adapt_independent_runtime(files):
    expand_colshare_contract(files)
    name = str(NATIVE_DIR / "lvb.c")
    source = files[name].decode()
    for stock, grown in (
        ("modes[2u * LVB_N70]", "modes[2u * (LVB_N70 + 1u)]"),
        ("mat10[LVB_N10 * LVB_REC], mat08[LVB_N08 * LVB_REC]",
         "mat10[(LVB_N10 + 1u) * LVB_REC], mat08[(LVB_N08 + 1u) * LVB_REC]"),
        ("ycm[LVB_N28 * LVB_R28]", "ycm[(LVB_N28 + 1u) * LVB_R28]"),
        ("ceq[LVB_N50 * LVB_R50]", "ceq[(LVB_N50 + 1u) * LVB_R50]"),
    ):
        source = replace_once(source, stock, grown)
    source = replace_once(source, "    u32 native_contrast, pad2;",
                          """    u32 native_contrast, pad2;
    u8 alternate08[37u * LVB_REC], alternate10[35u * LVB_REC];
    u8 alternate_ycm[36u * LVB_R28];
    u32 blend[15u * 2u];
    u8 independent_pad[8];""")
    source = replace_once(source, "static int lvb_build(struct lvb_mem *M, struct lvb_set *S) {",
                          '#include "native_independent_mode.h"\n\n'
                          "static int lvb_build(struct lvb_mem *M, struct lvb_set *S) {")
    source = replace_once(source,
                          "    M->list48[LVB_N48] = LVB_DONOR;\n"
                          "    lvb_rec(&S->crec, (u32)(uintptr_t)S->mat10, (u32)(uintptr_t)S->mat08, S->jft ? (u32)(uintptr_t)S->ycm : LVB_T28,\n"
                          "            S->jft ? (u32)(uintptr_t)S->ceq : LVB_T50, (u32)(uintptr_t)S->modes, (u32)(uintptr_t)M->list48, LVB_N48 + 1u);\n"
                          "    return 0;",
                          "    return independent_record(M, S);")
    source = replace_once(source, "    s->lvb.ready = 1;", "    if (!independent_install(svc)) return 11;\n    s->lvb.ready = 1;")
    # The setting bank uses a legal neutral Standard token; only ISP requests see 0x28.
    if '"lvb_gs_stub:\\n"' in source:
        source = replace_once(source, '"   cmp     ip, #6\\n"', '"   cmp     ip, #0\\n"')
    source = replace_once(source, "if (mode == LVB_DONOR && lvb_cur(s))",
                          "if ((mode == LVB_PRIVATE_KEY || mode == 0u) && lvb_cur(s))")
    files[name] = keep_displayed_lut(source).encode()
    header = str(NATIVE_DIR / "native_per_lut.h")
    adapt_independent_adjustments(files, header)
    header = Path(__file__).with_name("native_independent_mode.h")
    files[str(NATIVE_DIR / header.name)] = header.read_bytes()


def keep_displayed_lut(source):
    source = replace_once(source, "    struct lvb_gain gn;",
                          "    struct lvb_gain gn;\n    struct lvb_set *volatile publishing;")
    tail = "    return V && V->ok && p08 == (u32)(uintptr_t)V->mat08 ? V : 0;"
    source = replace_once(source, tail,
                          """    if (V && V->ok && p08 == (u32)(uintptr_t)V->mat08) return V;
    struct lvb_mem *M = lvb_mem(s);
    struct lvb_set *next = M ? M->publishing : 0;
    return next && next->ok && p08 == (u32)(uintptr_t)next->mat08 ? next : 0;""")
    source = replace_once(source,
                          "    lvb_stockrec(&M->stock);\n    const struct cols_api *api = L->api;\n    for (u32 k = 0; k < L->nrecd; k++)",
                          """    const struct cols_api *api = L->api;
    if (row && (!keep || !independent_publish(s, M, keep, active))) {
        if (N) { lut_return(s, &nb); s->lvb.set_returns++; }
        s->lvb.installed = 0;
        s->lvb.result = err ? err : 0x700u;
        return;
    }
    for (u32 k = 0; k < L->nrecd; k++)""")
    source = replace_once(source, "api->set_record(api, API_ID, L->map[jj], keep && jj + 1u == row ? &keep->crec : &M->stock);",
                          "if (jj + 1u != row) api->set_record(api, API_ID, L->map[jj], 0);")
    source = replace_once(source, "    if (N && N == keep) s->b_set = nb;\n    s->lvb.keyed = 1;",
                          "    if (N && N == keep) s->b_set = nb;\n    independent_finish(s, M);\n    s->lvb.keyed = 1;")
    source = replace_once(source,
                          "                s->svc->publish(s->svc);                  /* the tables reach memory before the ISP is told */\n"
                          "                api->set_record(api, API_ID, key, &N->crec);   /* the cursor's row (active in COL-Share): shown now */",
                          """                if (!independent_publish(s, M, N, key)) {
                    s->lvb.preview_fail++;
                    lut_return(s, &nb);
                    N = 0;
                }""")
    source = replace_once(source,
                          """    if (V) {                                              /* the old preview: stock record first, then back */
        u32 vk = V->key[0];
        if (lc_row_of(s, vk)) api->set_record(api, API_ID, vk, &M->stock);
        lut_return(s, &s->b_prev); s->lvb.set_returns++;
    }
    if (N) s->b_prev = nb;""",
                          """    if (V && lvb_cur(s) != V) {
        /* The replacement is visible or the user explicitly selected stock. */
        if (!N || V->key[0] != key) api->set_record(api, API_ID, V->key[0], 0);
        lut_return(s, &s->b_prev); s->lvb.set_returns++;
    }
    if (N) s->b_prev = nb;
    independent_finish(s, M);""")
    return source


def adapt_independent_adjustments(files, header):
    runtime = str(NATIVE_DIR / "lut4.c")
    client = str(NATIVE_DIR / "cols.c")
    source = files[runtime].decode()
    source = replace_once(source, "    struct lut_area adjustments_area;",
                          """    struct lut_area adjustments_area;
    u32 adjustments_waiting;
    u32 adjustments_next[2];
    volatile u32 adjustments_next_matrix;""")
    files[runtime] = source.encode()
    source = files[header].decode()
    source = replace_once(source, "#define ADJ_DONOR 6u", "#define ADJ_DONOR 0u")
    source = replace_once(source, "static int adj_is_shown(",
                          """static u32 adj_shown_key(struct lut4_state *s) {
    u32 sup, key;
    return s->cols.attached && s->cols.api->shown(s->cols.api, &sup, &key) &&
           sup == API_ID ? key : LIB_NONE;
}

static void adj_follow_display(struct lut4_state *s, u32 requested) {
    u32 shown = adj_shown_key(s);
    adj_select(s, shown);
    s->adjustments_waiting = requested != shown;
}

static int adj_is_shown(""")
    source = replace_once(source, "    if (!adj_is_shown(s))\n        return 0;",
                          "    if (s->adjustments_waiting || !adj_is_shown(s))\n        return 0;")
    source = replace_once(source, "    adj_select(s, s->library ? s->library->h.active : LIB_NONE);",
                          "    adj_follow_display(s, s->library ? s->library->h.active : LIB_NONE);")
    source = replace_once(source,
                          """    u32 i = adj_index(&a->file, id);
    u32 packed = 0;
    if (i != LIB_NONE) {
        const struct adj_values *v = &a->file.entries[i].values;
        packed = (u32)(u8)v->contrast << 8 | (u32)(u8)v->sharpness << 16 |
                 (u32)(u8)v->saturation << 24;
    }
    a->working.words[0] = packed;""",
                          "    a->working.words[0] = adj_packed(a, id);")
    source = replace_once(source, "static void adj_select(",
                          """static u32 adj_packed(const struct lut_adjustments *a, const u8 *id) {
    u32 i = adj_index(&a->file, id);
    if (i == LIB_NONE) return 0;
    const struct adj_values *v = &a->file.entries[i].values;
    return (u32)(u8)v->contrast << 8 | (u32)(u8)v->sharpness << 16 |
           (u32)(u8)v->saturation << 24;
}

static void adj_prepare_display(struct lut4_state *s, u32 key, u32 matrix) {
    struct lut_adjustments *a = s->adjustments;
    if (!a || !s->library || key >= s->library->h.count) return;
    const u8 *id = s->library->entries[key].sha;
    s->adjustments_next[0] = a->active && library_same(id, a->selected_id, 32u)
                            ? a->working.words[0] : adj_packed(a, id);
    s->adjustments_next[1] = 0;
    __asm__ volatile("dmb ish" ::: "memory");
    s->adjustments_next_matrix = matrix;
}

static void adj_select(""")
    source = replace_once(source, "    if (mode == ADJ_DONOR && a && (current || a->confirming)) {",
                          """    if (mode == ADJ_DONOR && a && (current || a->confirming)) {
        u32 next = s->adjustments_next_matrix;
        if (next && next == *(volatile const u32 *)(uintptr_t)0xc2f28ed4u)
            return s->adjustments_next;""")
    files[header] = source.encode()
    source = files[client].decode()
    source = replace_once(source, "    adj_select(s, s->library ? s->library->h.active : LIB_NONE);\n    u32 n = 0, over = 0;",
                          "    u32 n = 0, over = 0;")
    source = replace_once(source,
                          """    adj_flush(s);
    if (s->library && want != s->library->h.active) library_pick(s, want);
    adj_select(s, s->library ? s->library->h.active : LIB_NONE);""",
                          """    adj_flush(s);
    if (s->library && want != s->library->h.active) {
        u32 before = s->library->h.active;
        int saved = library_pick(s, want) == OK;
        if (want != LIB_NONE && (!saved || adj_shown_key(s) != want)) {
            if (saved) library_pick(s, before);
            else s->cols.api->changed(s->cols.api, API_ID);
        }
    }
    adj_follow_display(s, s->library ? s->library->h.active : LIB_NONE);""")
    source = replace_once(source,
                          """    adj_select(arg, key);
    lvb_preview(arg, key);""",
                          """    struct lut4_state *s = arg;
    s->adjustments_waiting = key != adj_shown_key(s);
    lvb_preview(s, key);
    adj_follow_display(s, key);""")
    source = replace_once(source,
                          """    adj_select(s, s->library ? s->library->h.active : LIB_NONE);
    lvb_refresh(s);""",
                          """    lvb_refresh(s);
    adj_follow_display(s, s->library ? s->library->h.active : LIB_NONE);""")
    files[client] = source.encode()
