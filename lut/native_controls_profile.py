"""Opt-in fp L profile using an ISP mode which supports native adjustments."""

import struct
from pathlib import Path

from verify_fpsup_isp import CATALOGUE, FPL_DATA_BASE, MAIN_BASE, verify_catalogue, words


PROFILE = "native-controls"
# The physical RGBLMAT capture confirms that Teal and Orange uses key 10.
# Native Standard reports key 0, which short-circuits the ISP table lookup.
DONOR_GUI_ROW = 7
DONOR_ENUM = 6
DONOR_KEY = 10
DONOR_CURVE = 16


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"Pinned native controls adaptation did not match: {old[:80]!r}")
    return source.replace(old, new)


def verify_native_catalogue(main, data):
    catalogue = verify_catalogue(main, data)
    if words(main, 0xc2e50f34 + 8 * DONOR_GUI_ROW, 2) != (DONOR_ENUM, DONOR_GUI_ROW):
        raise ValueError("Unexpected stock donor GUI setting")
    records = {}
    for _, name, _, stride, has_off in CATALOGUE:
        item = catalogue[name]
        pointer = int(item["pointer"], 16)
        image, base = (data, FPL_DATA_BASE) if pointer >= FPL_DATA_BASE else (main, MAIN_BASE)
        start = pointer - base
        rows = [image[start + i * stride:start + (i + 1) * stride] for i in range(item["count"])]
        selected = [row for row in rows if struct.unpack_from("<I", row)[0] == DONOR_KEY]
        if name != "curve_adjustment" and len(selected) != int(has_off):
            raise ValueError(f"Unexpected donor lookup in {name}")
        if has_off:
            records[name] = selected[0]
    if struct.unpack_from("<I", records["curve_mode"], 4) != (DONOR_CURVE,):
        raise ValueError("Unexpected donor curve base")
    for index in range(DONOR_CURVE - 5, DONOR_CURVE + 6):
        key, at = words(main, 0xc09a6d44 + index * 8, 2)
        offset = at - MAIN_BASE
        if key != index or not 0 <= offset <= len(main) - 4096:
            raise ValueError("Unexpected donor contrast curve directory")
        curve = struct.unpack_from("<2048H", main, offset)
        if curve[-1] != 8190 or any(a > b for a, b in zip(curve, curve[1:])):
            raise ValueError("Unexpected donor contrast curve encoding")
        if index == DONOR_CURVE and curve[0] != 0:
            raise ValueError("The neutral curve must start at zero")


def adapt_colshare(data, *, carrier_enum=DONOR_ENUM, carrier_row=DONOR_GUI_ROW):
    source = data.decode()
    edits = (
        ('"   cmp     r1, #15\\n"', '"   cmp     r1, #16\\n"'),
        # Explicitly selecting the stock donor must clear an active LUT even when
        # the native enum stays the same. Quick Set keeps its stock resync.
        ('"2: mov     r2, #0\\n"',
         f'"2: cmp     r1, #{carrier_row}\\n"\n"   moveq   r2, #1\\n"\n"   movne   r2, #0\\n"'),
        ('"   cmp     r0, #15\\n"', f'"   cmp     r0, #{carrier_row}\\n"'),
        ('"   movhs   r0, #15\\n"', f'"   movhs   r0, #{carrier_row}\\n"'),
        ('"   cmp     r6, #0xC\\n"', f'"   cmp     r6, #{carrier_enum}\\n"'),
        ('"   cmp     r7, #0xC\\n"', f'"   cmp     r7, #{carrier_enum}\\n"'),
        ('"   add     r1, r3, #(\" S(O_GUITAB) \" + 15 * 8 + 4)\\n"',
         f'"   add     r1, r3, #(\" S(O_GUITAB) \" + {carrier_row} * 8 + 4)\\n"'),
        ('"   add     r2, r2, #15\\n"\n"   str     r2, [r1], #8\\n"\n"   mov     ip, #15\\n"',
         '"   cmp     r2, #0\\n"\n"   addne   r2, r2, #15\\n"\n'
         f'"   moveq   r2, #{carrier_row}\\n"\n"   str     r2, [r1]\\n"\n'
         f'"   add     r1, r1, #((16 - {carrier_row}) * 8)\\n"\n"   mov     ip, #{carrier_row}\\n"'),
        ('"   strne   ip, [r1], #8\\n"\n"   add     ip, ip, #1\\n"',
         f'"   strne   ip, [r1], #8\\n"\n"   cmp     ip, #{carrier_row}\\n"\n'
         '"   moveq   ip, #15\\n"\n"   add     ip, ip, #1\\n"'),
        ('"   sub     r2, r2, #15\\n"',
         f'"   cmp     r2, #{carrier_row}\\n"\n"   moveq   r2, #0\\n"\n"   subne   r2, r2, #15\\n"'),
        ('if (color_setting() == 0xCu)', f'if (color_setting() == {carrier_enum}u)'),
        ('    u32 first = 15u + active, at = 16u;\n'
         '    L->guitab[2u * 15u + 1u] = first;\n'
         '    for (u32 g = 15u; g < CS_GUI_N; g++) if (g != first) { L->guitab[2u * at + 1u] = g; at++; }',
         f'    u32 first = active ? 15u + active : {carrier_row}u, at = CS_STOCK;\n'
         f'    L->guitab[2u * {carrier_row}u + 1u] = first;\n'
         f'    if (active) L->guitab[2u * at++ + 1u] = {carrier_row}u;\n'
         '    for (u32 g = CS_STOCK; g < CS_GUI_N; g++)\n'
         '        if (g != first) L->guitab[2u * at++ + 1u] = g;'),
        ('L->guitab[2u * g] = 0xCu;', f'L->guitab[2u * g] = {carrier_enum}u;'),
        ('    u32 g = 15u + L->active;',
         '    /* With no LUT selected, let the stock GUI publish its own row. */\n'
         '    if (!L->active) { L->pushed = 0; return; }\n'
         '    u32 g = 15u + L->active;'),
    )
    for old, new in edits:
        source = replace_once(source, old, new)
    return source.encode()


def adapt_runtime(data):
    source = data.decode()
    source = replace_once(source, "#define LVB_OFF_BASE  82u",
                          f"#define LVB_DONOR {DONOR_KEY}u\n#define LVB_DONOR_BASE {DONOR_CURVE}u")
    if '"lvb_gs_stub:\\n"' in source:
        source = replace_once(source,
                              '"   ldr     ip, [r3, #0x12C]\\n"\n"   cmp     ip, #0xC\\n"',
                              f'"   ldr     ip, [r3, #0x12C]\\n"\n"   cmp     ip, #{DONOR_ENUM}\\n"')
        source = replace_once(source, '"   add     r1, r1, #24\\n"\n"   subs    r2, r2, #1\\n"',
                              '"   add     r1, r1, #24\\n"\n"   add     r3, r3, #0x3000\\n"\n'
                              '"   subs    r2, r2, #1\\n"')
    # Only the catalogue rows are redirected. DNG input colour space still
    # depends on the LUT's import metadata in the unmodified dng.c.
    for table in ("dst + i * LVB_REC", "S->ycm + i * LVB_R28", "S->ceq + i * LVB_R50"):
        end = f"{table}) == LVB_OFF"
        source = replace_once(source, end, end.replace("LVB_OFF", "LVB_DONOR"))
    source = replace_once(source, "    if (at == LVB_N50) return *why = 8, 0;",
                          "    if (at == LVB_N50) return *why = 8, 0;\n"
                          "    u32 anchor = LVB_N50;\n"
                          "    for (u32 i = 0; i < LVB_N50; i++)\n"
                          "        if (lvb_u32(S->ceq + i * LVB_R50) == LVB_OFF) anchor = i;\n"
                          "    if (anchor == LVB_N50) return *why = 8, 0;\n"
                          "    copy(S->ceq + at * LVB_R50 + 4u, S->ceq + anchor * LVB_R50 + 4u, 144u);")
    source = replace_once(source, "S->modes[2u * i] == LVB_OFF && S->modes[2u * i + 1u] == LVB_OFF_BASE",
                          "S->modes[2u * i] == LVB_DONOR && S->modes[2u * i + 1u] == LVB_DONOR_BASE")
    source = replace_once(source, "M->list48[LVB_N48] = LVB_OFF;", "M->list48[LVB_N48] = LVB_DONOR;")
    source = replace_once(source, "    u32 pad2[2];", "    u32 native_contrast, pad2;")
    source = replace_once(source, "static void lvb_tables(struct lvb_set *S) {",
                          '#include "native_lut_contrast.h"\n\nstatic void lvb_tables(struct lvb_set *S) {')
    source = replace_once(source, "    for (u32 k = 0; k < LVB_NTAB; k++) {\n        u16 *T = S->gs.ntab",
                          "    u32 tables = S->native_contrast ? S->gs.ntab : LVB_NTAB;\n"
                          "    for (u32 k = 0; k < tables; k++) {\n        u16 *T = S->gs.ntab")
    source = replace_once(source, "        if (T == &S->tone[0][0]) continue;",
                          "        if (S->native_contrast) {\n"
                          "            u8 *group = (u8 *)(S + 1) + k * LVB_CTR_GROUP;\n"
                          "            S->gs.tab[k] = (u32)(uintptr_t)group;\n"
                          "            u16 *neutral = (u16 *)(group + LVB_CTR_NEUTRAL * LVB_TABB);\n"
                          "            if (T == &S->tone[0][0]) {\n"
                          "                copy(neutral, T, LVB_TABB);\n"
                          "                continue;\n"
                          "            }\n"
                          "            T = neutral;\n"
                          "        }\n"
                          "        if (T == &S->tone[0][0]) continue;")
    source = replace_once(source, "    struct lvb_set *N = (struct lvb_set *)(void *)lut_borrow(s, a, sizeof(struct lvb_set) + LVB_EXTRA);\n"
                          "    if (N) { N->gs.ntab = LVB_NTAB; s->lvb.wide_sets++; return N; }\n"
                          "    if (library_busy()) return 0;                        /* recording: no second ask */\n"
                          "    N = (struct lvb_set *)(void *)lut_borrow(s, a, sizeof(struct lvb_set));\n"
                          "    if (N) { N->gs.ntab = 1u; s->lvb.narrow_sets++; }",
                          "    u32 base = sizeof(struct lvb_set) + LVB_CTR_MAP_BYTES;\n"
                          "    struct lvb_set *N = (struct lvb_set *)(void *)lut_borrow(s, a, base + LVB_NTAB * LVB_CTR_GROUP);\n"
                          "    if (N) {\n"
                          "        N->native_contrast = 1u; N->gs.ntab = LVB_NTAB;\n"
                          "        s->lvb.wide_sets++; return N;\n"
                          "    }\n"
                          "    if (library_busy()) return 0;\n"
                          "    N = (struct lvb_set *)(void *)lut_borrow(s, a, base + LVB_CTR_GROUP);\n"
                          "    if (N) { N->native_contrast = 1u; }\n"
                          "    else {\n"
                          "        if (library_busy()) return 0;\n"
                          "        N = (struct lvb_set *)(void *)lut_borrow(s, a, sizeof(struct lvb_set));\n"
                          "        if (N) N->native_contrast = 0u;\n"
                          "    }\n"
                          "    if (N) { N->gs.ntab = 1u; s->lvb.narrow_sets++; }")
    source = replace_once(source, "    for (u32 j = 0; j < 33u; j++) { slots[2u * j] = 0; slots[2u * j + 1u] = S->gs.tab[0] + (j % 3u) * (LVB_N * 2u); }",
                          "    lvb_native_contrast_tables(S);\n"
                          "    for (u32 j = 0; j < 33u; j++) {\n"
                          "        u32 slot = S->native_contrast ? j : j % 3u;\n"
                          "        slots[2u * j] = 0;\n"
                          "        slots[2u * j + 1u] = S->gs.tab[0] + slot * (LVB_N * 2u);\n"
                          "    }")
    source = replace_once(source, "        if (e[0] != LVB_Q9 || e[1] || e[2] || e[3] != LVB_Q9 || e[4] || e[5] || e[6] != LVB_Q9 || e[7] || e[8]) return 3;",
                          "        if (!g && (e[0] != LVB_Q9 || e[1] || e[2] || e[3] != LVB_Q9 ||\n"
                          "                   e[4] || e[5] || e[6] != LVB_Q9 || e[7] || e[8])) return 3;")
    source = replace_once(source, "if (mode == LVB_OFF && lvb_cur(s)) {            /* stock: base 82, OFF not three-channel */",
                          "if (mode == LVB_DONOR && lvb_cur(s)) {       /* retain the donor's native single-curve tag */")
    source = replace_once(source, "return c + LVB_OFF_BASE;", "return c + LVB_DONOR_BASE;")
    source = replace_once(source, "        if (!lvb_live_is(M->live + at, S->mat, S->shift) && !lvb_live_is(M->live + at, S->mat1, S->shift))\n"
                          "            continue;                                      /* set 2 or (v5, untied) set 1 */\n"
                          "        for (u32 k = 0; k < 9u; k++) M->live[at + k] = (k % 3u) ? 0u : (u32)LVB_Q9;",
                          "        u32 second = lvb_live_is(M->live + at, S->mat, S->shift);\n"
                          "        if (!second && !lvb_live_is(M->live + at, S->mat1, S->shift)) continue;\n"
                          "        u32 table = second ? LVB_T08 : LVB_T10, count = second ? LVB_N08 : LVB_N10;\n"
                          "        for (u32 row = 0; row < count; row++, table += LVB_REC) {\n"
                          "            if (lvb_rd(table) != LVB_DONOR) continue;\n"
                          "            const int16_t *stock = (const int16_t *)(uintptr_t)(table + 4u);\n"
                          "            for (u32 k = 0; k < 9u; k++) M->live[at + k] = (u32)stock[k] & 0x7ffu;\n"
                          "            break;\n"
                          "        }")
    source = replace_once(source, "static USED void lvb_ygam_post(u32 ctx) {",
                          '#include "native_standard_tone.h"\n\nstatic USED void lvb_ygam_post(u32 ctx) {')
    source = replace_once(source, "    for (u32 k = 0; k < 18u; k++) lvb_wr(base + 4u * k, S->ygam[k]);",
                          "    u32 native[18], composed[18];\n"
                          "    for (u32 k = 0; k < 18u; k++) native[k] = lvb_rd(base + 4u * k);\n"
                          "    const u32 *table = native_tone_compose(native, S->ygam, composed);\n"
                          "    for (u32 k = 0; k < 18u; k++) lvb_wr(base + 4u * k, table[k]);")
    return source.encode()


def native_headers():
    return {name: Path(__file__).with_name(name).read_bytes()
            for name in ("native_standard_tone.h", "native_lut_contrast.h")}
