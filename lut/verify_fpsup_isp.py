#!/usr/bin/env python3
"""Check fpSup ISP and LUT manager firmware dependencies in fp L 3.02."""

import argparse
import array
from hashlib import sha256
import json
from pathlib import Path
import struct
import sys

from build_color_menu import FIRMWARE_SHA256, MAIN_BASE, verify_native_calls

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from display.verify_bindings import FP_HASH, match_call, same_instructions


FP_GETTER = 0xc02d5df0
FPL_GETTER = 0xc02d7e00
FPL_ROOT = 0xc2f28ecc
FPL_DATA_BASE = 0xc2f06a00
FPL_CURVE_DIRECTORY = 0xc09a6d44
FPL_CURVE_DESCRIPTOR = FPL_CURVE_DIRECTORY - 8
FPL_CURVE_CONTEXT_KEYS = (0xc2f28bac, 0xc2f28bb0)
FPL_CURVE_MODE_KEY = 0xc3415c34
FPL_DATA_SHA256 = "758daa9204c91763eb1298eea515b5bae97c2798e8ca9416329383e41a0790a8"
FPL_YGAM_WRITER = 0xc0106a00
FPL_YGAM_CONTEXTS = 0xc07d1aa4
FPL_YGAM_CALLS = (0xc02c1880, 0xc02c3eb0, 0xc02c5150)
FPL_CKNEE_APPLY = 0xc00fda28
OFF_KEY = 36
CATALOGUE = (
    # Root offset, name, stock count, record stride, stock OFF row present.
    (0x08, "matrix_2", 35, 24, True),
    (0x10, "matrix_1", 34, 24, True),
    (0x28, "ycmat", 35, 20, True),
    (0x48, "curve_multiplier_keys", 12, 4, False),
    (0x50, "ceq", 36, 292, True),
    (0x70, "curve_mode", 36, 8, True),
    (0x78, "curve_adjustment", 11, 8, False),
)
DIRECT_CALLS = (
    ("makernote_124", 0xc02c5450, 0xc02c70c8),
    ("makernote_129", 0xc02c55b4, 0xc02c722c),
    ("isp_request", 0xc02cf324, 0xc02d104c),
)
LOOKUPS = (
    ("contrast", 0xc02d25e8, 0xc02d4628),
    ("ycmat", 0xc02d2818, 0xc02d4858),
)
MANAGER_RESOURCES = (
    # Offsets within the two MAIN files, then length.
    ("MainY5", 0x217cdee, 0x218cb2e, 115535),
    ("Y5_1", 0x2c51342, 0x2c61082, 123104),
    ("string_pool", 0x18c0474, 0x18d01b4, 176152),
)
# Descriptor blocks used by fpSup's two LUT manager page generators.
MANAGER_DESCRIPTOR_DELTA = 0xfc50
MANAGER_DESCRIPTORS = (
    ("objectBase", 0xc2dff5f4, 13),
    ("drawable_layout", 0xc2dffbf4, 1),
    ("drawable_rect", 0xc2dffc00, 1),
    ("appVariableEvent", 0xc2e000a0, 6),
    ("appVariableChangeEvent", 0xc2e001b0, 8),
    ("controlAnimation", 0xc2e0108c, 9),
    ("controlAppState", 0xc2e0122c, 8),
    ("controlAppVariable", 0xc2e01340, 8),
    ("controlFocus", 0xc2e01474, 5),
    ("controlTimer", 0xc2e015c0, 2),
    ("changePropertyByControl", 0xc2e0177c, 6),
    ("controlValue", 0xc2e027c8, 5),
    ("controlValueEvent", 0xc2e02944, 12),
    ("focusEvent", 0xc2e02cac, 1),
    ("keyEvent", 0xc2e02d14, 5),
    ("screenEvent", 0xc2e02e10, 1),
    ("timerEvent", 0xc2e02f14, 2),
    ("drawImage", 0xc2e031e0, 7),
    ("drawRect", 0xc2e033e0, 9),
    ("drawText", 0xc2e035ac, 30),
    ("drawScrollbar", 0xc2e03a50, 8),
)
# Firmware entry points referenced by fpSup's fpsup_ui.c.
MANAGER_UI_ENTRIES = (
    ("load_pack", 0xc05e84d9, 0xc05e46b9),
    ("register_variable", 0xc05db309, 0xc05d74e9),
    ("lookup_variable", 0xc05dca89, 0xc05d8c69),
    ("watch_variable", 0xc0560fb0, 0xc055d0c8),
    ("post_int", 0xc0593f30, 0xc0590078),
    ("post_text", 0xc0593fe0, 0xc0590128),
    ("screen_manager", 0xc054dd38, 0xc054a1e0),
    ("allocate", 0xc001d740, 0xc001d740),
    ("allocation_address", 0xc001d7f0, 0xc001d7f0),
    ("release_allocation", 0xc001d7a0, 0xc001d7a0),
    ("resolve_string", 0xc05e5b59, 0xc05e1d39),
    ("owns_string", 0xc05e61c9, 0xc05e23a9),
    ("string_remaining", 0xc05e61e1, 0xc05e23c1),
)

# Loader v4's page-id hook is at the fp call site immediately before the
# shared MainY5 resolver. The resolver body is byte-identical in fp L, but
# MainY5 moved; find the whole call-site context rather than reusing an offset.
LOADER_HOME_GUI_SITE = 0xc056461c
LOADER_HOME_GUI_NEXT = 0xc0564638

# Complete native resource/model wrappers used by color_ui.c. Exact spans
# include each wrapper's return or tail call, not the following function.
MANAGER_MODEL_ENTRIES = (
    ("interface", 0xc05d8359, 0xc05d4539, 0x50),
    ("notify", 0xc05d83a9, 0xc05d4589, 0xf0),
    ("load", 0xc05d8b79, 0xc05d4d59, 0x10),
    ("loaded", 0xc05d8bd9, 0xc05d4db9, 0x20),
    ("instance", 0xc05d8bf9, 0xc05d4dd9, 0x20),
    ("find", 0xc05e0321, 0xc05dc501, 0x20),
    ("rows", 0xc05f4861, 0xc05f0a41, 0x18),
    ("current", 0xc05f4879, 0xc05f0a59, 0x18),
    ("string", 0xc05f4929, 0xc05f0b09, 0x18),
    ("insert", 0xc05f4941, 0xc05f0b21, 0x18),
    ("delete", 0xc05f4959, 0xc05f0b39, 0x18),
)


def verify_manager_model_entries(fp, fpl):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    result = {}
    for name, source, target, size in MANAGER_MODEL_ENTRIES:
        signature = fp[(source & ~1) - MAIN_BASE:(source & ~1) - MAIN_BASE + size]
        hits = []
        at = fpl.find(signature)
        while at >= 0:
            if not at & 1:
                hits.append(MAIN_BASE + at + 1)
            at = fpl.find(signature, at + 1)
        if hits != [target]:
            raise ValueError(f"Expected unique byte-identical menu model wrapper: {name}")
        result[name] = {"address": f"{target:#010x}", "bytes": size,
                        "sha256": sha256(signature).hexdigest()}
    return result


CONVERSION_SUPPORT_ENTRIES = (
    ("heap", 0xc001cf78, 0xc001cf78, 0x5c),
    ("allocate", 0xc001d038, 0xc001d038, 0x1b0),
    ("free", 0xc001d2b8, 0xc001d2b8, 0x114),
    ("app_state", 0xc055d470, 0xc0559588, 0x90),
)


def verify_conversion_support(fp, fpl):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    result = {}
    for name, source, target, size in CONVERSION_SUPPORT_ENTRIES:
        original, port = words(fp, source, size // 4), words(fpl, target, size // 4)
        if name == "app_state":
            # All instructions and relative GUI calls are identical except
            # the call to the same absolute memset entry from a moved caller.
            if (original[:7] + original[8:] != port[:7] + port[8:] or
                    not calls(fp, source + 0x1c, 0xc0015058) or
                    not calls(fpl, target + 0x1c, 0xc0015058)):
                raise ValueError("Unexpected GUI app-state enqueue wrapper")
        else:
            # Same allocator functions and call graph. Only MOVW/MOVT
            # immediates differ (heap bookkeeping and assertion strings).
            for old, new in zip(original, port):
                if old == new:
                    continue
                if (old & 0x0ff00000 not in (0x03000000, 0x03400000) or
                        (old ^ new) & 0xfff0f000):
                    raise ValueError("Unexpected conversion allocator instructions: " + name)
        result[name] = {"address": f"{target:#010x}", "bytes": size,
                        "sha256": sha256(fpl[target - MAIN_BASE:target - MAIN_BASE + size]).hexdigest()}
    return result


DNG_WRITERS = (("matrix", 0xc02c4a50, 0xc02c6780, 0x2e8),
               ("huesat", 0xc02c4d40, 0xc02c6a70, 0x140),
               ("tone", 0xc02c4e80, 0xc02c6bb0, 0x68))
DNG_WRITER_SITES = (
    (0xc02c6920, 0xc02c8cd0, "matrix"), (0xc02c6940, 0xc02c8d00, "huesat"),
    (0xc02c6950, 0xc02c8d10, "tone"), (0xc02c7620, 0xc02c9b08, "matrix"),
    (0xc02c7640, 0xc02c9b84, "huesat"), (0xc02c7650, 0xc02c9b94, "tone"),
)


def verify_dng_writers(fp, fpl):
    """Check writer layouts, all direct BL callers and stock guard words."""
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    functions, sites, tables = {}, [], []
    for name, source, target, size in DNG_WRITERS:
        if not same_instructions(words(fp, source, size // 4), words(fpl, target, size // 4)):
            raise ValueError("Unexpected DNG writer layout: " + name)
        functions[name] = {"source": source, "target": target}
    # The six sites must be the complete set of direct ARM BL callers of
    # these writers; nearby repeated argument sequences are not identities.
    for image, column, function_key in ((fp, 0, "source"), (fpl, 1, "target")):
        targets = {value[function_key] for value in functions.values()}
        found = set()
        data = array.array("I")
        data.frombytes(image[:len(image) // 4 * 4])
        if sys.byteorder != "little":
            data.byteswap()
        for index, value in enumerate(data):
            if value & 0xff000000 != 0xeb000000:
                continue
            offset = value & 0xffffff
            if offset & 0x800000:
                offset -= 0x1000000
            at = MAIN_BASE + 4 * index
            if (at + 8 + 4 * offset) & 0xffffffff in targets:
                found.add(at)
        if found != {row[column] for row in DNG_WRITER_SITES}:
            raise ValueError("Unexpected set of direct DNG writer callers")
    for source, target, name in DNG_WRITER_SITES:
        function = functions[name]
        if not calls(fp, source, function["source"]) or not calls(fpl, target, function["target"]):
            raise ValueError("Unexpected DNG call-site target")
        sites.append({"source": source, "target": target,
                      "source_word": words(fp, source, 1)[0], "target_word": words(fpl, target, 1)[0]})
    for offset, source_table, target_table in ((0x194, 0xc096fd74, 0xc09a4ec4),
                                               (0x248, 0xc096fce4, 0xc09a4e34)):
        for image, base, table in ((fp, 0xc02c4a50, source_table), (fpl, 0xc02c6780, target_table)):
            low, high = words(image, base + offset, 2)
            if (low & 0xfff0f000 != 0xe3002000 or high & 0xfff0f000 != 0xe3402000 or
                    immediate(low) | immediate(high) << 16 != table):
                raise ValueError("Unexpected DNG OFF matrix pointer")
        tables.append({"source": source_table, "target": target_table,
                       "source_pointer": 0xc02c4a50 + offset, "target_pointer": 0xc02c6780 + offset})
    return {"functions": functions, "sites": sites, "tables": tables,
            "limits": "Static code/layout evidence; no DNG capture or calibration accuracy claim."}


MAKERNOTE_PROTECTION_SITES = (
    ("124", 0xc02c5450, 0xc02c70c8, 0xc02d5df0, 0xc02d7e00, 0xeb004266),
    ("129", 0xc02c55b4, 0xc02c722c, 0xc02d5df0, 0xc02d7e00, 0xeb00420d),
    ("12D", 0xc02c5e18, 0xc02c7a90, 0xc02d2f40, 0xc02d4f80, 0xeb003448),
    ("34", 0xc02cc1a0, 0xc02ce008, 0xc02d3a90, 0xc02d5ad0, 0xeb001e3a),
)


def verify_makernote_protection(fp, fpl):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    if root_at(fp, FP_GETTER) != 0xc2f1a064 or root_at(fpl, FPL_GETTER) != FPL_ROOT:
        raise ValueError("Unexpected MakerNote root getter")
    # Full tone lookup through its return; its contrast and mode helpers
    # must resolve to the verified fp L functions, not just match a prologue.
    if not same_instructions(words(fp, 0xc02d2f40, 35), words(fpl, 0xc02d4f80, 35)):
        raise ValueError("Unexpected MakerNote tone lookup layout")
    for image, base, contrast, mode in ((fp, 0xc02d2f40, 0xc02d25e8, 0xc02cf490),
                                         (fpl, 0xc02d4f80, 0xc02d4628, 0xc02d11b8)):
        if not calls(image, base + 0x64, contrast) or not calls(image, base + 0x74, mode):
            raise ValueError("Unexpected MakerNote tone lookup helpers")
    # Getter and adjacent setter establish the two 61-word parameter blocks.
    if words(fp, 0xc02d3a90, 20) != words(fpl, 0xc02d5ad0, 20):
        raise ValueError("Unexpected MakerNote live parameter layout")
    sites = []
    for name, source, target, old_fn, new_fn, stock in MAKERNOTE_PROTECTION_SITES:
        if (words(fp, source, 1) != (stock,) or not calls(fp, source, old_fn) or
                not calls(fpl, target, new_fn)):
            raise ValueError("Unexpected MakerNote protection call: " + name)
        sites.append({"name": name, "source": source, "target": target,
                      "source_word": stock, "target_word": words(fpl, target, 1)[0]})
    return {"sites": sites, "tone_lookup": 0xc02d4f80, "live_parameters": 0xc02d5ad0}


def words(firmware, address, count):
    return struct.unpack_from(f"<{count}I", firmware, address - MAIN_BASE)


def immediate(instruction):
    return ((instruction >> 4) & 0xf000) | (instruction & 0xfff)


def root_at(firmware, getter):
    low, high, move, ret, save, low_r4, high_r4, offset, add, setup = words(firmware, getter, 10)
    if (low & 0xfff0f000, high & 0xfff0f000, move, ret) != (
            0xe300c000, 0xe340c000, 0xe1a0000c, 0xe12fff1e):
        raise ValueError(f"Unexpected ISP root getter at {getter:#x}")
    root = immediate(low) | (immediate(high) << 16)
    if ((save, low_r4 & 0xfff0f000, high_r4 & 0xfff0f000, offset, add, setup) !=
            (0xe92d4170, 0xe3004000, 0xe3404000, 0xe3005a84, 0xe0855004, 0xe2846d35) or
            (immediate(low_r4) | (immediate(high_r4) << 16)) != root):
        raise ValueError(f"ISP initializer disagrees with the getter at {getter:#x}")
    return root


def calls(firmware, address, target):
    instruction, = words(firmware, address, 1)
    displacement = ((instruction & 0xffffff) ^ 0x800000) - 0x800000
    return instruction >> 24 == 0xeb and address + 8 + 4 * displacement == target


def verify_curve_directory(firmware):
    if words(firmware, FPL_CURVE_DESCRIPTOR, 2) != (FPL_CURVE_DIRECTORY, 452):
        raise ValueError("Unexpected fp L curve directory descriptor")
    if words(firmware, FPL_CURVE_DIRECTORY, 4) != (0, 0xc09a7b64, 1, 0xc09a8b64):
        raise ValueError("Unexpected fp L curve directory record layout")
    if words(firmware, FPL_CURVE_DIRECTORY + 82 * 8, 2) != (82, 0xc09f9b64):
        raise ValueError("Unexpected fp L OFF curve directory record")
    if (words(firmware, 0xc02d4bd0, 2) != (0xe08c1181, 0xe5911004) or
            words(firmware, 0xc02d4a64, 3) != (0xe3083bac, 0xe34c32f2, 0xe7930105) or
            words(firmware, 0xc02d11b8, 4) != (0xe305cc30, 0xe34cc341, 0xe59c2004, 0xe1510002)):
        raise ValueError("Unexpected fp L curve stride or cache key lookup")
    return {
        "table": f"{FPL_CURVE_DIRECTORY:#010x}", "count": 452, "stride": 8,
        "context_keys": [f"{address:#010x}" for address in FPL_CURVE_CONTEXT_KEYS],
        "mode_key": f"{FPL_CURVE_MODE_KEY:#010x}",
    }


def verify_catalogue_consumers(firmware):
    context_init = 0xc02c3698
    if (not calls(firmware, context_init + 0x14, 0xc0013090) or
            not calls(firmware, context_init + 0x24, 0xc02c2400) or
            not calls(firmware, context_init + 0x38, 0xc00131e4) or
            words(firmware, context_init + 0x40, 2) != (0xe1a00004, 0xe8bd8030)):
        raise ValueError("Unexpected fp L color context initializer")
    for context_call, lookup_call, lookup in ((0xc02c70d0, 0xc02c70dc, 0xc02d46b0),
                                               (0xc02c7234, 0xc02c7240, 0xc02d4858)):
        if not calls(firmware, context_call, context_init) or not calls(firmware, lookup_call, lookup):
            raise ValueError("Unexpected fp L catalogue lookup after context initialization")
    return {"context_initializer": f"{context_init:#010x}",
            "lookups_after_initializer_returns": ["0xc02c70dc", "0xc02c7240"]}


def verify_fp_l_ygam_writer(firmware):
    contexts = (0, 0x30000)
    if (words(firmware, FPL_YGAM_WRITER, 1) != (0x4604b4f0,) or
            words(firmware, FPL_YGAM_CONTEXTS, 2) != contexts or
            words(firmware, 0xc02c1880, 1) != (0xfaf9145e,)):
        raise ValueError("Unexpected fp L YGAM prologue, context offsets or still-develop call")
    for site in FPL_YGAM_CALLS:
        instruction, = words(firmware, site, 1)
        displacement = ((instruction & 0xffffff) ^ 0x800000) - 0x800000
        target = site + 8 + displacement * 4 + ((instruction >> 24) & 1) * 2
        if (instruction >> 25 != 0x7d or target != FPL_YGAM_WRITER or
                words(firmware, site - 8, 2) != (0xe5d410f8, 0xe28d0048) or
                not calls(firmware, site - 48, 0xc02c3698) or
                not calls(firmware, site - 36, 0xc02d4508) or
                not calls(firmware, site - 24, 0xc02c3698) or
                not calls(firmware, site - 12, 0xc02d3cc0)):
            raise ValueError(f"Unexpected YGAM descriptor construction at {site:#x}")
    return {"thumb_writer": f"{FPL_YGAM_WRITER:#010x}", "context_offsets": f"{FPL_YGAM_CONTEXTS:#010x}",
            "shadow_by_context": [f"{0x30212140 + offset:#010x}" for offset in contexts],
            "still_develop_call": "0xc02c1880",
            "descriptor_calls": [f"{site:#010x}" for site in FPL_YGAM_CALLS]}


def verify_ygam_writer(fp, fpl):
    fp_writer, fp_contexts = 0xc010a160, 0xc07d4360
    fp_code, port_code = (image[address - MAIN_BASE:address - MAIN_BASE + 0x1ce]
                          for image, address in ((fp, fp_writer), (fpl, FPL_YGAM_WRITER)))
    if (fp_code[:6] != bytes.fromhex("f0b404460d46") or fp_code[-2:] != bytes.fromhex("7047") or
            fp_code[6:10] != bytes.fromhex("44f2603c") or port_code[6:10] != bytes.fromhex("41f6a42c") or
            fp_code[:6] + fp_code[10:] != port_code[:6] + port_code[10:] or
            words(fp, fp_contexts, 2) != (0, 0x30000)):
        raise ValueError("Unexpected stock YGAM writer instructions")
    return verify_fp_l_ygam_writer(fpl)


FP_CKNEE = (
    ("acq", 0xc0b38b84, 0xc0b39078, 0xc0b39b04),
    ("monitor", 0xc0b3f094, 0xc3424e48, 0xc0b3f6c0),
    ("movie", 0xc0b3f8f4, 0xc34251f0, 0xc0b3fef8),
)
FPL_CKNEE = (
    ("acq", 0xc0b6e790, 0xc0b6ec94, 0xc0b6f7cc),
    ("monitor", 0xc0b748a4, 0xc3425d78, 0xc0b74f18),
    ("movie", 0xc0b7514c, 0xc3426120, 0xc0b757ac),
)
FPL_CLOCK_MS = 0xc0029560


def verify_cknee_tables(image, layout):
    for role, field, record, control in layout:
        if (words(image, field, 6) != (record, 1, record + 16, 1, record + 24, 1) or
                words(image, field + 0xc8, 2) != (control - (0x1f * 8 + 4), 0x4f) or
                words(image, control - 12, 8) != (0x1e, 0, 0x1f, 0, 0x20, 0, 0x21, 0x100)):
            raise ValueError(f"Unexpected {role} CKNEE table or descriptor layout")
        if role == "acq" and words(image, record, 4) != (100, 0, 0, 0):
            raise ValueError("Unexpected acquisition CKNEE stock record")


def verify_cknee(fp, fpl):
    verify_cknee_tables(fp, FP_CKNEE)
    verify_cknee_tables(fpl, FPL_CKNEE)

    def thumb(image, address, size):
        offset = address - MAIN_BASE
        return image[offset:offset + size]

    if thumb(fp, 0xc010c6c8, 0x86) != thumb(fpl, 0xc0108f68, 0x86):
        raise ValueError("The CKNEE record decoder differs")
    fp_writer = thumb(fp, 0xc010c7c8, 0x74)
    port_writer = thumb(fpl, 0xc0109068, 0x74)
    if (fp_writer[6:10] != bytes.fromhex("44f2603c") or
            port_writer[6:10] != bytes.fromhex("41f6a42c") or
            fp_writer[:6] + fp_writer[10:] != port_writer[:6] + port_writer[10:]):
        raise ValueError("The CKNEE shadow writer differs")

    wrapper = thumb(fpl, FPL_CKNEE_APPLY, 0x34)
    stock_wrapper = thumb(fp, 0xc0101188, 0x34)
    if (wrapper[:0x12] != stock_wrapper[:0x12] or wrapper[0x16:] != stock_wrapper[0x16:] or
            wrapper[0x12:0x16] != bytes.fromhex("17f70eeb")):
        raise ValueError("Unexpected fp L CKNEE decoder and writer wrapper")
    fp_clock, port_clock = 0xc002b920, FPL_CLOCK_MS
    a, b = words(fp, fp_clock, 7), words(fpl, port_clock, 7)
    if (a[:1] + a[3:] != b[:1] + b[3:] or
            a[1:3] != (0xe30acbd4, 0xe34cc2ef) or b[1:3] != (0xe309c414, 0xe34cc2f0)):
        raise ValueError("Unexpected CKNEE hold timer wrapper")
    return {"apply_thumb": f"{FPL_CKNEE_APPLY:#010x}", "clock_ms": f"{port_clock:#010x}",
            **{role: {"table_field": f"{field:#010x}", "stock_record": f"{record:#010x}",
                      "descriptor_control": f"{control:#010x}"}
               for role, field, record, control in FPL_CKNEE}}


FP_RECORDING = (0xc347d1d4, 0xc3476609, 0xc347e08f)
FPL_RECORDING = (0xc347dfe8, 0xc347741d, 0xc347eea3)


def verify_recording(firmware, fp_l=True):
    if fp_l:
        selector, getter = 0xc0353030, 0xc035a9f8
        owners = (0xc03590b8, 0xc0340f20, 0xc035b4e8)
        flag_writers = (0xc0340f08, 0xc035b350)
        expected = FPL_RECORDING
    else:
        selector, getter = 0xc0352e18, 0xc035a7e0
        owners = (0xc0358ea0, 0xc0340d08, 0xc035b2d0)
        flag_writers = (0xc0340cf0, 0xc035b138)
        expected = FP_RECORDING
    if (not calls(firmware, selector + 8, owners[0]) or
            not calls(firmware, selector + 12, getter) or
            words(firmware, selector + 16, 3) != (0xe3500021, 0x03a01001, 0x13a01000) or
            words(firmware, getter, 4) != (0xe1a0c000, 0xe59c1014, 0xe1a00001, 0xe12fff1e) or
            tuple(words(firmware, at, 1)[0] for at in flag_writers) != (0xe5c4103d, 0xe5c41157)):
        raise ValueError("Unexpected stock movie recording selector or flag writes")
    for owner, field, offset in zip(owners, expected, (0x14, 0x3d, 0x157)):
        push, low, high = words(firmware, owner, 3)
        if (push, low & 0xfff0f000, high & 0xfff0f000) != (0xe92d4010, 0xe3004000, 0xe3404000):
            raise ValueError("Unexpected movie recording object getter")
        if (immediate(low) | immediate(high) << 16) + offset != field:
            raise ValueError("Unexpected native recording field address")
    return {"selector": f"{expected[0]:#010x}", "selector_value": 0x21,
            "flags": [f"{address:#010x}" for address in expected[1:]]}


FP_LIBRARY_BUSY = (0xc358e140, 0xc35a952c)
FPL_LIBRARY_BUSY = (0xc358ef80, 0xc35aa36c)


def verify_library_busy(firmware, fp_l=True):
    word_owner, byte_owner, byte_reader = ((0xc03968b0, 0xc03a9b88, 0xc03a9c68) if fp_l else
                                          (0xc0396698, 0xc03a9970, 0xc03a9a50))
    expected = FPL_LIBRARY_BUSY if fp_l else FP_LIBRARY_BUSY
    word_code = words(firmware, word_owner, 6)
    byte_code = words(firmware, byte_owner, 4)
    if (word_code[0] != 0xe92d4030 or word_code[1] & 0xfff0f000 != 0xe3004000 or
            word_code[2:] != (0xe1a05000, 0xe34c4358, 0xe5940000, 0xe3500000) or
            byte_code[0] != 0xe92d4010 or byte_code[1] & 0xfff0f000 != 0xe3004000 or
            byte_code[2:] != (0xe34c435a, 0xe30005f4) or
            words(firmware, byte_reader + 24, 2) != (0xe5dc35f0, 0xe3530000)):
        raise ValueError("Unexpected native LUT library busy readers")
    word = immediate(word_code[1]) | immediate(word_code[3]) << 16
    byte = (immediate(byte_code[1]) | immediate(byte_code[2]) << 16) + 0x5f0
    if (word, byte) != expected:
        raise ValueError("Unexpected LUT library busy field addresses")
    return {"word": f"{word:#010x}", "byte": f"{byte:#010x}"}


# The fixed read/write/seek/directory ABI from fpSup's loader-v4. The fp L
# read-only sequence uses the SD volume resolver from the cold loader.
FILE_ROUTINES = (
    ("constructor", 0xc0365e90, 0x40), ("destructor", 0xc0365ed0, 0x28),
    ("open", 0xc0365fb0, 0x70), ("read", 0xc0366060, 0x78), ("close", 0xc0366020, 0x40),
    ("seek", 0xc03661e0, 0x40), ("directory_constructor", 0xc0366918, 0x40),
    ("write", 0xc03660e8, 0x7c), ("directory_make", 0xc03669c0, 0x34),
    ("directory_open", 0xc0366990, 0x40), ("directory_next", 0xc03669f8, 0x40),
    ("directory_destructor", 0xc0366940, 0x40),
)
FP_L_FILE_DELTA = 0x218
FP_L_FILE_MANAGER, FP_L_SD_VOLUME = 0xc04408b8, 0xc04408f8

TASK_WRAPPERS = (
    ("create", 0xc0016a58, 0x80010100),
    ("start", 0xc0016bc0, 0x80030200),
    ("sleep", 0xc01f8d00, 0x80130100),
    ("wake", 0xc01f8ed4, 0x80140100),
)


def verify_task_wrappers(fp, fpl):
    """Match complete syscall veneers, including their service selectors."""
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    result = {}
    for name, source, selector in TASK_WRAPPERS:
        original = words(fp, source, 9)
        if (original[:4] != (0xe92d0010, 0xe28d4004, 0xe92d4000, 0xe59fc00c) or
                original[5:] != (0xe8bd4000, 0xe8bd0010, 0xe12fff1e, selector) or
                not calls(fp, source + 16, 0xc00011d0)):
            raise ValueError(f"Unexpected stock task syscall wrapper: {name}")
        prefix = struct.pack("<4I", *original[:4])
        candidates = []
        at = fpl.find(prefix)
        while at >= 0:
            if at % 4 == 0 and at + 36 <= len(fpl):
                address = MAIN_BASE + at
                if (words(fpl, address + 20, 4) == original[5:] and
                        calls(fpl, address + 16, 0xc00011d0)):
                    candidates.append(address)
            at = fpl.find(prefix, at + 1)
        if len(candidates) != 1:
            raise ValueError(f"Expected a unique task syscall wrapper: {name}")
        result[name] = {"address": f"{candidates[0]:#010x}", "selector": f"{selector:#010x}"}
    return result


def verify_file_routines(fp, fpl):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    found = {}
    for name, address, length in FILE_ROUTINES:
        port = address + FP_L_FILE_DELTA
        if not same_instructions(words(fp, address, length // 4), words(fpl, port, length // 4)):
            raise ValueError(f"Unexpected fp L file routine: {name}")
        found[name] = f"{port:#010x}"
    # Full write wrapper: the same locking helpers and assertion target,
    # rather than accepting arbitrary branch destinations through the mask.
    for offset, target in ((0x2c, 0xc0011100), (0x3c, 0xc0010298), (0x68, 0xc00102d0)):
        if not calls(fp, 0xc03660e8 + offset, target) or not calls(fpl, 0xc0366300 + offset, target):
            raise ValueError("Unexpected file-write wrapper helper")
    if words(fp, 0xc03669c0, 13) != words(fpl, 0xc0366bd8, 13):
        raise ValueError("Unexpected mkdir virtual-call wrapper")
    if (words(fpl, FP_L_FILE_MANAGER, 4) != (0xe92d4010, 0xe30046b0, 0xe34c4376, 0xe2840070) or
            words(fpl, FP_L_SD_VOLUME, 4) != (0xe92d44f0, 0xe1a07000, 0xe1a0a001, 0xe3a04000)):
        raise ValueError("Unexpected fp L SD volume resolver")
    return {**found, "manager": f"{FP_L_FILE_MANAGER:#010x}", "sd_volume": f"{FP_L_SD_VOLUME:#010x}"}


def verify_directory_volume(fp, fpl):
    """Trace each stock shell mkdir handler to its volume and directory ABI."""
    verify_file_routines(fp, fpl)
    layouts = ((fp, 0xc03e2d00, 0xc0407e20, 0xc2f20884, 0),
               (fpl, 0xc03e2f18, 0xc0408038, 0xc2f307e8, FP_L_FILE_DELTA))
    if not same_instructions(words(fp, layouts[0][1], 25), words(fpl, layouts[1][1], 25)):
        raise ValueError("Unexpected native shell mkdir handler")
    result = {}
    for name, (image, caller, getter, field, delta) in zip(("fp", "fp_l"), layouts):
        code = words(image, getter, 4)
        if (code[0] & 0xfff0f000 != 0xe300c000 or code[1] & 0xfff0f000 != 0xe340c000 or
                code[2:] != (0xe59c0000, 0xe12fff1e) or
                immediate(code[0]) | immediate(code[1]) << 16 != field):
            raise ValueError("Unexpected native directory volume getter")
        for offset, target in ((0x30, getter), (0x3c, 0xc0366918 + delta),
                                (0x4c, 0xc03669c0 + delta), (0x58, 0xc0366940 + delta)):
            if not calls(image, caller + offset, target):
                raise ValueError("Unexpected native mkdir call chain")
        result[name] = {"getter": f"{getter:#010x}", "field": f"{field:#010x}",
                        "caller": f"{caller:#010x}"}
    return result


def verify_manager_resources(fp, fpl):
    resources = {}
    for name, source, target, length in MANAGER_RESOURCES:
        original = fp[source:source + length]
        port = fpl[target:target + length]
        if len(original) != length or original != port:
            raise ValueError(f"fp L LUT manager donor differs from fp 5.02: {name}")
        resources[name] = {
            "fp_main_offset": f"{source:#010x}",
            "fp_l_main_offset": f"{target:#010x}",
            "bytes": length,
            "sha256": sha256(port).hexdigest(),
        }
    return resources


def verify_manager_descriptors(fp, fpl):
    def field_name(image, pointer):
        start = pointer - MAIN_BASE
        if 0 <= start < len(image):
            end = image.find(b"\0", start, start + 128)
            if end > start:
                return image[start:end]
        raise ValueError("Invalid LUT manager property name pointer")

    result = {}
    for name, source, count in MANAGER_DESCRIPTORS:
        target = source + MANAGER_DESCRIPTOR_DELTA
        for index in range(count):
            kind, pointer, default = words(fp, source + index * 12, 3)
            port_kind, port_pointer, port_default = words(fpl, target + index * 12, 3)
            relocated_default = (
                MAIN_BASE <= default < MAIN_BASE + len(fp)
                and MAIN_BASE <= port_default < MAIN_BASE + len(fpl)
                and port_default == default + MANAGER_DESCRIPTOR_DELTA
            )
            if (kind != port_kind or field_name(fp, pointer) != field_name(fpl, port_pointer)
                    or (default != port_default and not relocated_default)):
                raise ValueError(f"Unexpected fp L LUT manager descriptor: {name}, field {index}")
        result[name] = {"fp_l_address": f"{target:#010x}", "fields": count}
    return result


def verify_manager_ui_entries(fp, fpl):
    result = {}
    for name, source, target in MANAGER_UI_ENTRIES:
        if source & 1:
            start = (source & ~1) - MAIN_BASE
            end = (target & ~1) - MAIN_BASE
            matched = fp[start:start + 64] == fpl[end:end + 64]
        else:
            matched = same_instructions(words(fp, source, 32), words(fpl, target, 32))
        if not matched:
            raise ValueError(f"Unexpected fp L manager UI entry: {name}")
        result[name] = f"{target:#010x}"
    return result


def verify_colshare_color(fp, fpl):
    """Validate the native selection, conversion and menu methods COL-Share uses."""
    verify_native_calls(fpl)
    sites = {}
    functions = {}
    for name, source, target, next_fp, next_fpl in (
        ("color_key", 0xc0568950, 0xc0564a68, 0xc06c0718, 0xc06be268),
        ("color_menu", 0xc056d028, 0xc0569140, 0xc06c0718, 0xc06be268),
        ("quick_settings", 0xc05818b8, 0xc057d9d0, 0xc06c0718, 0xc06be268),
        ("preview", 0xc05689a8, 0xc0564ac0, 0xc06c07e8, 0xc06be338),
        ("fixed_color", 0xc0595734, 0xc059187c, 0xc06c0768, 0xc06be2b8),
        ("live_color", 0xc059da1c, 0xc0599b64, 0xc06c0768, 0xc06be2b8),
        ("apply_effect", 0xc0568a3c, 0xc0564b54, 0xc06c0d20, 0xc06be870),
        ("adjustment_effect", 0xc0595908, 0xc0591a50, 0xc06c0d70, 0xc06be8c0),
        ("fixed_effect", 0xc05957b0, 0xc05918f8, 0xc06c0d70, 0xc06be8c0),
    ):
        if (not calls(fp, source, next_fp) or not calls(fpl, target, next_fpl) or
                not same_instructions(words(fp, source - 12, 11), words(fpl, target - 12, 11))):
            raise ValueError("Unexpected stock COL-Share call: " + name)
        sites[name] = (source, target)
        functions[next_fp] = next_fpl
    for name, address_pair, label in (
        ("adjustment_effect", (0xc0595908, 0xc0591a50), b"CM_COLAJ_Effect\0"),
        ("fixed_effect", (0xc05957b0, 0xc05918f8), b"CM_COLFIX_Effect\0"),
    ):
        for image, address in zip((fp, fpl), address_pair, strict=True):
            low, _, high = words(image, address + 12, 3)
            offset = (immediate(low) | immediate(high) << 16) - MAIN_BASE
            if image[offset:offset + len(label)] != label:
                raise ValueError("Unexpected COL-Share publication variable: " + name)

    source, target = 0xc0075cf4, 0xc007332c
    if (words(fp, source, 1) != (0xe15a0006,) or
            not same_instructions(words(fp, source - 12, 11), words(fpl, target - 12, 11))):
        raise ValueError("Unexpected stock COLOR commit")
    sites["color_commit"] = (source, target)

    table, port = 0xc2e412bc, 0xc2e50f34
    if words(fp, table, 32) != words(fpl, port, 32):
        raise ValueError("Unexpected stock sixteen-row COLOR conversion table")
    for image, entry, address in ((fp, 0xc06c07cc, table), (fpl, 0xc06be31c, port)):
        low, high, store, count = words(image, entry, 4)
        if ((low & 0xfff0f000, high & 0xfff0f000, store, count) !=
                (0xe3002000, 0xe3402000, 0xe58c2000, 0xe3a02010) or
                (immediate(low) | immediate(high) << 16) != address):
            raise ValueError(f"Unexpected stock COLOR getter at {entry:#010x}")
    sites.update(table_low=(0xc06c07cc, 0xc06be31c),
                 table_high=(0xc06c07d0, 0xc06be320),
                 table_count=(0xc06c07d8, 0xc06be328))

    for index, (method, port_method) in enumerate(((0xc05687e0, 0xc05648f8), (0xc0568888, 0xc05649a0))):
        source_slot, target_slot = 0xc0d119fc + 4 * index, 0xc0d21738 + 4 * index
        if words(fp, source_slot, 1) != (method,) or words(fpl, target_slot, 1) != (port_method,):
            raise ValueError("Unexpected ColorButtonMenu virtual method")
        sites[("menu_open", "menu_close")[index]] = (source_slot, target_slot)
        functions[method] = port_method
    for source, target in functions.items():
        if not same_instructions(words(fp, source, 40), words(fpl, target, 40)):
            raise ValueError(f"Unexpected stock COL-Share routine at {target:#010x}")

    def window(image, address, before, after):
        return image[address - MAIN_BASE - before:address - MAIN_BASE + after]

    for name, source, target, before, after, stock in (
        ("effect_range", 0xc1d6ed48, 0xc1d7ea88, 32, 32, 0x00004041),
        ("file_view", 0xc05e5bec, 0xc05e1dcc, 4, 8, 0x60681840),
        ("effect_glyph", 0xc05e2200, 0xc05de3e0, 32, 36, 0xfcdaf7f4),
    ):
        context = window(fp, source, before, after)
        if (words(fp, source, 1) != (stock,) or fpl.count(context) != 1 or
                window(fpl, target, before, after) != context):
            raise ValueError("Unexpected unique stock COL-Share context: " + name)
        sites[name] = (source, target)
    # The same Thumb BL displacement reaches the same glyph routine after relocation.
    glyph = window(fp, 0xc05d6bb8, 0, 128)
    if window(fpl, 0xc05d2d98, 0, len(glyph)) != glyph:
        raise ValueError("Unexpected relocated COLOR glyph routine")
    return {
        "sites": {name: {"fp": source, "fp_l": target, "fp_word": words(fp, source, 1)[0],
                         "fp_l_word": words(fpl, target, 1)[0]} for name, (source, target) in sites.items()},
        "functions": functions,
        "enum_table": (table, port),
    }


def verify_loader_boot_entries(fp, fpl):
    """Check the boot clock and power-off journal registration used by Loader v4."""
    result = {}
    for name, source, target in (
        ("tick_us", 0xc002b6e0, 0xc0029320),
        ("power_off_manager", 0xc0023a98, 0xc00239b8),
        ("power_off_register", 0xc0024118, 0xc0024038),
    ):
        if not same_instructions(words(fp, source, 40), words(fpl, target, 40)):
            raise ValueError("Unexpected fp L Loader v4 boot routine: " + name)
        result[name] = (source, target)
    return result


def verify_lut_gain_settings(fp, fpl):
    """Check the settings banks and movie field selection used by the gain stub."""
    banks = []
    for image, getter, selector, readers in (
        (fp, 0xc008acf0, 0xc00897e8,
         ((0xc07463b8, 0xc00b5fb8), (0xc0746374, 0xc00b5bb0), (0xc0746378, 0xc00b5bd8))),
        (fpl, 0xc00882f0, 0xc0086e78,
         ((0xc0743b10, 0xc00b2628), (0xc0743984, 0xc00b15d8), (0xc0743954, 0xc00b13e8))),
    ):
        low, high, ret = words(image, getter + 0x40, 3)
        select = words(image, selector, 25)
        expected = (
            0xe92d4130, 0xe24dd008, 0xe1a04000, 0xe3001000, 0xe3401001,
            0xe0811004, 0xe1a0000d, 0xeb000000, 0xe3008000, 0xe7d81004,
            0xe3510000, 0x0a000003, 0xe3005000, 0xe0855004, 0xea000002,
            0xe320f000, 0xe3005000, 0xe0855004, 0xe1a0000d, 0xe3a01002,
            0xeb000000, 0xe1a01005, 0xe1a00001, 0xe28dd008, 0xe8bd8130,
        )
        if ((low & 0xfff0f000, high & 0xfff0f000, ret) !=
                (0xe3000000, 0xe3400000, 0xe49df004) or
                not same_instructions(expected, select) or
                (select[4], select[11], select[14]) != (0xe3401001, 0x0a000003, 0xea000002)):
            raise ValueError("Unexpected stock settings base or bank selector")
        base = immediate(low) | immediate(high) << 16
        banks.append(tuple(base + immediate(select[index]) for index in (8, 16, 12)))
        for slot, entry in readers:
            if words(image, slot, 1) != (entry,) or not calls(image, entry + 12, getter):
                raise ValueError("Unexpected stock settings field reader")
        color = readers[0][1]
        if (not calls(image, color + 16, selector) or
                words(image, color + 20, 4) != (0xe1a02000, 0xe2822f4b, 0xe1a00002, 0xe8bd8030)):
            raise ValueError("Unexpected stock color field at bank + 0x12c")

    for offset, entry, port in ((0x784, 0xc00b5bb0, 0xc00b15d8), (0x788, 0xc00b5bd8, 0xc00b13e8)):
        if (not calls(fp, entry + 16, 0xc00897e8) or
                words(fp, entry + 20, 5) !=
                (0xe1a02000, 0xe3009000 | offset, 0xe0822009, 0xe1a00002, 0xe8bd8230)):
            raise ValueError("Unexpected fp movie field offset")
        body = words(fpl, port + 16, 19)
        if (body[:7] != (0xe1a04000, 0xe3018f64, 0xe3408001, 0xe7980004,
                         0xe3500000, 0x1a000005, 0xe1a00004) or
                not calls(fpl, port + 44, 0xc0086e78) or
                body[8:13] != (0xe1a02000, 0xe3009000 | (offset - 0x180), 0xe0822009,
                               0xea000004, 0xe1a00004) or
                not calls(fpl, port + 68, 0xc0086e78) or
                body[14:] != (0xe1a02000, 0xe3009000 | offset, 0xe0822009,
                              0xe1a00002, 0xe8bd8370)):
            raise ValueError("Unexpected fp L movie field and alternate offset selection")
    return dict(zip(*banks, strict=True)), base + 0x18f64


def verify_pq_last_command(fp, fpl):
    """Derive the last-command field from the stock PQ object and dispatcher."""
    result = []
    for image, getter, caller, dispatch in (
        (fp, 0xc02b9768, 0xc02b8e50, 0xc02b97a8),
        (fpl, 0xc02bb0a0, 0xc02ba788, 0xc02bb0e0),
    ):
        get_object = words(image, getter, 16)
        expected_getter = (
            0xe92d4010, 0xe3004000, 0xe3404000, 0xe2840fef,
            0xeb000000, 0xe3500000, 0x0a000006, 0xe1a00004,
            0xebffff50, 0xe3000000, 0xe3400000, 0xeb000000,
            0xe2840fef, 0xeb000000, 0xe1a00004, 0xe8bd8010,
        )
        if (not same_instructions(expected_getter, get_object) or
                (get_object[6], get_object[8]) != (expected_getter[6], expected_getter[8])):
            raise ValueError("Unexpected stock PQ object getter")
        # The wrapper passes the getter's r0 and the command in r1. The
        # dispatcher keeps those in r4 and r6 through both command updates.
        if (not calls(image, caller, getter) or not calls(image, caller + 20, dispatch) or
                words(image, caller + 4, 4) != (0xe1a01004, 0xe1a03006, 0xe1a02005, 0xe58d7000) or
                words(image, dispatch, 8) != (0xe92d49f0, 0xe24ddfd6, 0xe1a04000, 0xe1a06001,
                                              0xe1a05002, 0xe1a0b003, 0xe59d7374, 0xe1a0c006)):
            raise ValueError("Unexpected stock PQ command dispatch")
        updates = (0xe5846358, 0xe584635c)
        if words(image, dispatch + 0x70, 2) != updates or words(image, dispatch + 0xbc4, 2) != updates:
            raise ValueError("Unexpected stock PQ command stores")
        base = immediate(get_object[1]) | immediate(get_object[2]) << 16
        result.append(base + (updates[0] & 0xfff))
    if tuple(result) != (0xc3413cf4, 0xc341479c):
        raise ValueError("Unexpected stock PQ last-command field")
    return tuple(result)


def verify_lut_0110_entries(fp, fpl):
    """Verify the UI and gain references added since LUT 0.1.0test."""
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected stock fp 5.02 and fp L 3.02 MAIN images")
    result = {}

    def segment(image, address, size):
        return image[address - MAIN_BASE:address - MAIN_BASE + size]

    for name, source, target, size in (
        ("language_stale", 0xc05de6b1, 0xc05da891, 0x40),
        ("gui_busy", 0xc05dccb9, 0xc05d8e99, 0x34),
    ):
        body = segment(fp, source & ~1, size)
        if fpl.find(body) != (target & ~1) - MAIN_BASE or fpl.count(body) != 1:
            raise ValueError(f"Expected one byte-identical {name} routine")
        result[name] = (source, target)

    # The complete language-apply routine differs only in four MOVW
    # operands for callbacks within the same relocated GUI code region.
    source, target = 0xc05de5b9, 0xc05da799
    before = bytearray(segment(fp, source & ~1, 0xf8))
    after = segment(fpl, target & ~1, 0xf8)
    for offset, old, new, upper in (
        (0x26, 0xe511, 0xa6f1, 0x2a),
        (0x8a, 0xe521, 0xa701, 0x8e),
        (0xba, 0xe551, 0xa731, 0xc0),
        (0xd0, 0xe519, 0xa6f9, 0xd4),
    ):
        def movw_r1(immediate):
            return struct.pack("<2H", 0xf240 | ((immediate >> 1) & 0x0400) | (immediate >> 12),
                               0x0100 | ((immediate << 4) & 0x7000) | (immediate & 0xff))

        if (before[offset:offset + 4] != movw_r1(old) or
                after[offset:offset + 4] != movw_r1(new) or
                before[upper:upper + 4] != struct.pack("<2H", 0xf2cc, 0x015d) or
                segment(fp, 0xc05d0000 | (old & ~1), 6) !=
                segment(fpl, 0xc05d0000 | (new & ~1), 6)):
            raise ValueError("Unexpected language apply callback relocation")
        before[offset:offset + 4] = movw_r1(new)
    if before != after or after[-2:] != b"\x70\xbd":
        raise ValueError("Unexpected full language apply routine")
    result["language_apply"] = (source, target)

    source, target = 0xc01f89c4, 0xc01f5244
    veneer = words(fp, source, 9)
    port = words(fpl, target, 9)
    if (veneer[:4] != (0xe92d0010, 0xe28d4004, 0xe92d4000, 0xe59fc00c) or
            veneer[5:] != (0xe8bd4000, 0xe8bd0010, 0xe12fff1e, 0x80460100) or
            veneer[:4] + veneer[5:] != port[:4] + port[5:] or
            not calls(fp, source + 16, 0xc00011d0) or
            not calls(fpl, target + 16, 0xc00011d0)):
        raise ValueError("Unexpected task delay veneer")
    result["task_delay"] = (source, target)

    for name, source, target, stock in (
        ("gain_state_site", 0xc0313244, 0xc03172dc, 0xe595200c),
        ("raw_correction_site", 0xc032f728, 0xc032f940, 0xe59c6000),
    ):
        if (match_call(fp, fpl, source) != target or
                words(fp, source, 1) != (stock,) or words(fpl, target, 1) != (stock,)):
            raise ValueError(f"Unexpected stock instruction or context: {name}")
        result[name] = (source, target)
    result["pq_last_command"] = verify_pq_last_command(fp, fpl)
    return result


def verify_loader_home_gui(fp, fpl):
    """Map the pinned Loader v4 FT_* page-name resolver hook to fp L."""
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    site, resolver = LOADER_HOME_GUI_SITE, LOADER_HOME_GUI_NEXT
    if words(fp, site, 1)[0] != 0xeb000005:
        raise ValueError("Unexpected fp Loader v4 GUI call site")
    # The 32-byte call window includes both the branch and following stock
    # instructions. This is stronger than matching a short function prologue.
    context = fp[site - MAIN_BASE - 16:site - MAIN_BASE + 16]
    if len(context) != 32:
        raise ValueError("Loader v4 GUI call context is out of range")
    hits = []
    at = fpl.find(context)
    while at >= 0:
        if at >= 16 and at + len(context) <= len(fpl):
            target_site = MAIN_BASE + at + 16
            if words(fpl, target_site, 1)[0] == 0xeb000005:
                hits.append(target_site)
        at = fpl.find(context, at + 1)
    if len(hits) != 1:
        raise ValueError("Expected one byte-identical fp L Loader v4 GUI call context")
    target_site = hits[0]
    target_resolver = target_site + (resolver - site)
    resolver_body = fp[resolver - MAIN_BASE:resolver - MAIN_BASE + 32]
    if (len(resolver_body) != 32 or
            fpl[target_resolver - MAIN_BASE:target_resolver - MAIN_BASE + 32] != resolver_body):
        raise ValueError("fp L Loader v4 page-name resolver body differs")
    occurrences = []
    at = fpl.find(resolver_body)
    while at >= 0:
        occurrences.append(MAIN_BASE + at)
        at = fpl.find(resolver_body, at + 1)
    if occurrences != [target_resolver]:
        raise ValueError("Expected the Loader v4 page-name resolver at the mapped call target")
    return {
        "gui_site": {"address": f"{target_site:#010x}", "source": f"{site:#010x}",
                     "context_bytes": len(context), "context_sha256": sha256(context).hexdigest()},
        "gui_next": {"address": f"{target_resolver:#010x}", "source": f"{resolver:#010x}",
                     "signature_bytes": len(resolver_body),
                     "signature_sha256": sha256(resolver_body).hexdigest()},
    }


def verify_loader_home_hooks(fp, fpl):
    """Return fp L hook addresses and exact stock words required by upstream UI install."""
    gui = verify_loader_home_gui(fp, fpl)
    entries = verify_manager_ui_entries(fp, fpl)
    hooks = {
        "gui": (int(gui["gui_site"]["source"], 16),
                int(gui["gui_site"]["address"], 16)),
        "resolve": (0xc05e5b58, int(entries["resolve_string"], 16) & ~1),
        "owns": (0xc05e61c8, int(entries["owns_string"], 16) & ~1),
        "remaining": (0xc05e61e0, int(entries["string_remaining"], 16) & ~1),
    }
    result = {}
    for name, (source, target) in hooks.items():
        source_word = words(fp, source, 1)[0]
        target_word = words(fpl, target, 1)[0]
        if source_word != target_word:
            raise ValueError(f"Loader v4 stock hook instruction differs: {name}")
        result[name] = {"source": f"{source:#010x}", "address": f"{target:#010x}",
                        "stock_word": f"{target_word:#010x}"}
    return result


# The fp L GUI pointer and reader base are used by the existing display menu
# and the resident GUI snapshot. Keep the full LUT build on the same values.
MANAGER_UI_DATA = (
    ("gui_object", 0xc37b7048, 0xc37b6b10),
    ("nbu_base", 0xc18c0460, 0xc18d01a0),
)


def verify_manager_ui_data(fp, fpl):
    if sha256(fp).hexdigest() != FP_HASH or sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported fp and fp L MAIN images")
    _, source, target = MANAGER_UI_DATA[1]
    original = fp[source - MAIN_BASE:source - MAIN_BASE + 40]
    port = fpl[target - MAIN_BASE:target - MAIN_BASE + 40]
    if len(original) != 40 or original[:4] != b"NBU\0" or original != port:
        raise ValueError("Unexpected LUT manager NBU header")
    return {name: target for name, _, target in MANAGER_UI_DATA}


def verify(fp, fpl):
    if sha256(fpl).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported Sigma fp L 3.02 MAIN image")
    verify_recording(fp, fp_l=False)
    verify_library_busy(fp, fp_l=False)
    roots = (root_at(fp, FP_GETTER), root_at(fpl, FPL_GETTER))
    if roots != (0xc2f1a064, FPL_ROOT):
        raise ValueError("Unexpected fpSup or fp L ISP root")
    for role, original, port in DIRECT_CALLS:
        if not calls(fp, original, FP_GETTER) or not calls(fpl, port, FPL_GETTER):
            raise ValueError(f"The {role} call does not reach its ISP root getter")
    for role, original, port in LOOKUPS:
        if words(fp, original, 10) != words(fpl, port, 10):
            raise ValueError(f"The {role} lookup prologue does not match")
    return {
        "fp_root": f"{roots[0]:#010x}", "fp_l_root": f"{roots[1]:#010x}",
        "fp_l_getter": f"{FPL_GETTER:#010x}",
        "fp_l_direct_calls": {role: f"{port:#010x}" for role, _, port in DIRECT_CALLS},
        "fp_l_lookups": {role: f"{port:#010x}" for role, _, port in LOOKUPS},
        "fp_l_curve_directory": verify_curve_directory(fpl),
        "fp_l_catalogue_consumers": verify_catalogue_consumers(fpl),
        "fp_l_ygam": verify_ygam_writer(fp, fpl),
        "fp_l_cknee": verify_cknee(fp, fpl),
        "fp_l_recording": verify_recording(fpl),
        "fp_l_library_busy": verify_library_busy(fpl),
        "fp_l_library_file_routines": verify_file_routines(fp, fpl),
        "fp_l_manager_resources": verify_manager_resources(fp, fpl),
        "fp_l_manager_descriptors": verify_manager_descriptors(fp, fpl),
        "fp_l_manager_ui_entries": verify_manager_ui_entries(fp, fpl),
        "fp_l_manager_model_entries": verify_manager_model_entries(fp, fpl),
        "fp_l_conversion_support": verify_conversion_support(fp, fpl),
        "verification": "stock firmware code only",
    }


def verify_catalogue(main, data, snapshot=None):
    if sha256(data).hexdigest() != FPL_DATA_SHA256:
        raise ValueError("Expected the supported Sigma fp L 3.02 DATA image")
    if snapshot is not None and (len(snapshot) != 128 or snapshot[:4] != b"FHMD" or
                                 snapshot[8:16] != b"ISP1" + bytes(4)):
        raise ValueError("Expected a stable read-only ISP catalogue snapshot")
    result = {}
    for i, (offset, name, expected_count, stride, has_off) in enumerate(CATALOGUE):
        start = FPL_ROOT - FPL_DATA_BASE + offset
        pointer, count = struct.unpack_from("<2I", data, start)
        if count != expected_count or pointer & 3:
            raise ValueError(f"Unexpected stock table shape for {name}")
        if snapshot is not None and struct.unpack_from("<2I", snapshot, 16 + i * 8) != (pointer, count):
            raise ValueError(f"Live table differs from stock for {name}")
        image, base = (data, FPL_DATA_BASE) if pointer >= FPL_DATA_BASE else (main, MAIN_BASE)
        start = pointer - base
        if start < 0 or count * stride > len(image) - start:
            raise ValueError(f"Table span is outside the local images: {name}")
        off_rows = [n for n in range(count) if struct.unpack_from("<I", image, start + n * stride)[0] == OFF_KEY]
        if len(off_rows) != int(has_off):
            raise ValueError(f"Unexpected OFF slot for {name}")
        record = {"pointer": f"{pointer:#010x}", "count": count, "stride": stride}
        if has_off:
            row = start + off_rows[0] * stride
            if offset in (0x08, 0x10) and struct.unpack_from("<9h", image, row + 4) != (512, 0, 0) * 3:
                raise ValueError(f"Expected an identity OFF matrix in {name}")
            if offset == 0x70 and struct.unpack_from("<I", image, row + 4) != (82,):
                raise ValueError("Unexpected stock OFF curve base")
            record["off_row"] = off_rows[0]
        result[name] = record
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fp_main", type=Path, help="Local stock Sigma fp 5.02 MAIN image")
    parser.add_argument("fp_l_main", type=Path, help="Local stock Sigma fp L 3.02 MAIN image")
    parser.add_argument("--fp-l-data", type=Path, help="Local stock fp L 3.02 DATA image for table verification")
    parser.add_argument("--snapshot", type=Path, help="Optional 128-byte stable read-only ISP snapshot")
    args = parser.parse_args()
    if args.snapshot and not args.fp_l_data:
        parser.error("--snapshot requires --fp-l-data")
    try:
        main = args.fp_l_main.read_bytes()
        fp = args.fp_main.read_bytes()
        result = verify(fp, main)
        result["fp_l_colshare_color"] = verify_colshare_color(fp, main)
        if args.fp_l_data:
            result["fp_l_catalogue"] = verify_catalogue(
                main, args.fp_l_data.read_bytes(), args.snapshot.read_bytes() if args.snapshot else None)
            result["verification"] = ("stock firmware code and live catalogue descriptors" if args.snapshot
                                      else "stock firmware code and initial catalogue")
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(1, f"Cannot verify the ISP adapter: {exc}\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
