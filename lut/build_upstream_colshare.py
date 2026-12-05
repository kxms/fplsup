#!/usr/bin/env python3
"""Build the pinned upstream multi-row COLOR provider for offline fp L review."""

import argparse
import ast
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace

from build_fpl_upstream_loader import NBU_PARSER, replace_one, stage_home_nbu_index
from build_manager_page import stock_index
from prepare_upstream_runtime import PinnedSources, REFERENCE_REVISIONS, inventory
from upstream_file_views import (SIGNATURE, SOURCE as FILE_VIEW, SOURCE_SHA256,
                                 validate_color_tile)
from upstream_runtime_bindings import apply_bindings, verified_bindings
from verify_fpsup_isp import (MAIN_BASE, immediate, same_instructions, verify_colshare_color,
                              verify_manager_resources, words)

REVISION = REFERENCE_REVISIONS["0.1.10test"]
COLSHARE = "fpSup/colshare/colshare.c"
COL_UI = "fpSup/colshare/colshare_ui.py"
OPTIONS = "fpSup/uishare/ui/options.py"
FILES = (
    COLSHARE, COL_UI, OPTIONS, NBU_PARSER,
    "fpSup/colshare/colshare.h", "fpSup/colshare/build_colshare.py",
    "fpSup/fpsup-ui/fpui_stock.c",
    "fpSup/loader-v4/sloader4.h", "fpSup/loader-v4/build_v4.py", "fpSup/loader-v4/names_v4.py",
    "fpSup/fp_usb_shell/v3/build_v3.py", "fpSup/fp_usb_shell/cave.py", "fpSup/fp_usb_shell/armasm.py",
    "fpSup/uishare/ui/__init__.py", "fpSup/uishare/ui/fpui.py",
    "fpSup/lut/import_ui.py", "research/ui/tools/arm_text/elf_text.py",
)


def native_bindings(fp, fpl, colshare, bindings):
    def add(source, target, evidence):
        key = f"{source:#010x}"
        binding = {"target": f"{target:#010x}", "evidence": evidence}
        if key in bindings and bindings[key]["target"] != binding["target"]:
            raise ValueError(f"Conflicting COL-Share binding for {key}")
        bindings[key] = binding

    for name, site in colshare["sites"].items():
        add(site["fp"], site["fp_l"], "verify_colshare_color:" + name)
        add(site["fp_word"], site["fp_l_word"], "verify_colshare_color:stock word " + name)
    for source, target in colshare["functions"].items():
        add(source, target, "verify_colshare_color:stock routine")
    add(*colshare["enum_table"], "verify_colshare_color:complete stock enum table")
    add(0xc05818bc, colshare["sites"]["quick_settings"]["fp_l"] + 4,
        "verify_colshare_color:quick settings continuation")
    verify_manager_resources(fp, fpl)
    add(0xc18c0474, 0xc18d01b4, "verify_manager_resources:identical string pool")
    for source, target, label in (
        (0xc2df0168, 0xc2dffdb8, b"CM_COLFIX_ColorMode\0"),
        (0xc2df017c, 0xc2dffdcc, b"CM_COLAJ_ColorMode\0"),
        (0xc2df01a8, 0xc2dffdf8, b"CM_COLFIX_Effect\0"),
        (0xc2df0210, 0xc2dffe60, b"CM_COLAJ_Effect\0"),
    ):
        for image, address in ((fp, source), (fpl, target)):
            start = address - MAIN_BASE
            if image[start:start + len(label)] != label:
                raise ValueError("Unexpected COL-Share GUI variable name")
        add(source, target, "verify_colshare_color:stock publication variable")
    for address in (0xc000e91c, 0xc000eabc):
        if words(fp, address, 32) != words(fpl, address, 32):
            raise ValueError(f"Unexpected stock cache routine at {address:#010x}")
        add(address, address, "byte-identical stock cache routine")
    # The retained fp L COLOR selection module already uses this setting object.
    # Compare the stock configuration object constructors that establish its base.
    old, port = (words(image, getter, 42) for image, getter in
                 ((fp, 0xc0057ae8), (fpl, 0xc0055120)))
    if (not same_instructions(old, port) or
            any((body[2] & 0xfff0f000, body[3] & 0xfff0f000) != (0xe3004000, 0xe3404000)
                for body in (old, port))):
        raise ValueError("Unexpected stock configuration object constructor")
    bases = [immediate(body[2]) | immediate(body[3]) << 16 for body in (old, port)]
    if (bases[0] + 0x8a8, bases[1] + 0x8a8) != (0xc31acdc4, 0xc31ab9a8):
        raise ValueError("Unexpected COLOR setting object")
    add(0xc31acdc4, 0xc31ab9a8, "stock configuration object and existing fp L COLOR selection")


def resource_bindings(root, fp, fpl, files, bindings):
    nbu = SimpleNamespace(**runpy.run_path(str(root / NBU_PARSER)))
    spans = []
    for image, fp_l in ((fp, False), (fpl, True)):
        _, _, rows, _ = stock_index(image, nbu, fp_l=fp_l)
        index = next(i for i, row in enumerate(rows) if row["name"] == "ColorButtonMenu")
        start, end = rows[index]["address"], rows[index + 1]["address"]
        spans.append((start, end, image[start - MAIN_BASE:end - MAIN_BASE]))
    (start, end, old_page), (new_start, _, new_page) = spans
    if old_page != new_page:
        raise ValueError("Stock ColorButtonMenu page differs")
    delta = new_start - start

    def add(source, target, evidence):
        bindings[f"{source:#010x}"] = {"target": f"{target:#010x}", "evidence": evidence}

    for path, names in ((COL_UI, {"DONORS", "MORE_DONORS", "CSV", "LABEL_CLIP"}),
                        (OPTIONS, {"COLOR_ROW_MAX", "COLOR_TEXT_END", "RAWVIEW_EFFECT_END"})):
        found = set()
        for node in ast.parse(files[path].decode()).body:
            if not isinstance(node, ast.Assign):
                continue
            name = node.targets[0]
            if not isinstance(name, ast.Name) or name.id not in names:
                continue
            found.add(name.id)
            value = ast.literal_eval(node.value)
            if name.id in {"DONORS", "MORE_DONORS", "CSV"}:
                for label, address, size in value:
                    donor = fp[address - MAIN_BASE:address - MAIN_BASE + size]
                    if len(donor) != size or fpl.count(donor) != 1:
                        raise ValueError("No unique fp L donor for " + label)
                    add(address, MAIN_BASE + fpl.find(donor), "byte-identical stock resource " + label)
            else:
                for address in value if isinstance(value, list) else [value]:
                    if not start <= address < end:
                        raise ValueError("COL-Share edit is outside the stock COLOR page")
                    add(address, address + delta, "byte-identical ColorButtonMenu page")
        if found != names:
            raise ValueError("Pinned COL-Share resource operands changed")
    return {"fp": start, "fp_l": new_start, "bytes": len(old_page), "sha256": sha256(old_page).hexdigest()}


def build(checkout, fp, fpl, data, handler, output, *, native_controls=False,
          per_lut_adjustments=False, independent_mode=False):
    if output.exists():
        raise ValueError("Choose a new output directory")
    upstream = PinnedSources(checkout, REVISION)
    files = {name: upstream.read(name) for name in FILES}
    colshare = verify_colshare_color(fp, fpl)
    view = colshare["sites"]["file_view"]["fp_l"]
    if (sha256(handler).hexdigest() != SOURCE_SHA256 or
            fpl.find(SIGNATURE) != view - MAIN_BASE - 4):
        raise ValueError("Unexpected upstream file-view handler or fp L continuation")
    files[FILE_VIEW] = handler
    bindings = verified_bindings(fp, fpl, data, lut_0110=True)
    native_bindings(fp, fpl, colshare, bindings)
    with tempfile.TemporaryDirectory(prefix="fpl-colshare-") as directory:
        root = Path(directory)
        parser = root / NBU_PARSER
        parser.parent.mkdir(parents=True)
        parser.write_bytes(files[NBU_PARSER])
        page = resource_bindings(root, fp, fpl, files, bindings)
        mapped, changes = apply_bindings(files, bindings)
        mapped[FILE_VIEW] = replace_one(mapped[FILE_VIEW], b".word   0xC05E5BF1",
                                        f".word   {view + 5:#010x}".encode(), "file-view continuation")
        per_lut_adjustments = per_lut_adjustments or independent_mode
        native_controls = native_controls or per_lut_adjustments
        if native_controls:
            from native_controls_profile import PROFILE, adapt_colshare, verify_native_catalogue
            verify_native_catalogue(fpl, data)
            if independent_mode:
                from independent_mode_profile import CARRIER_ENUM, CARRIER_ROW, verify_independent_mode
                verify_independent_mode(fpl, data)
                mapped[COLSHARE] = adapt_colshare(mapped[COLSHARE], carrier_enum=CARRIER_ENUM,
                                                carrier_row=CARRIER_ROW)
            else:
                mapped[COLSHARE] = adapt_colshare(mapped[COLSHARE])
            if per_lut_adjustments:
                from per_lut_profile import PROFILE, adapt_per_lut_colshare
                adapt_per_lut_colshare(mapped, COLSHARE)
            if independent_mode:
                from independent_mode_profile import PROFILE, adapt_independent_colshare
                adapt_independent_colshare(mapped, COLSHARE)
        native = {name: mapped[name] for name in FILES if name.endswith((".h", ".c"))}
        original = {name: files[name] for name in native}
        constants = set(inventory(original)["firmware_constant_candidates"])
        unmapped = constants - {change["source"] for change in changes}
        if unmapped - {"0xc0000000", "0xc004f8df", "0xc072f6fc", "0xc0c0c0c0"}:
            raise ValueError("Unverified native COL-Share operands: " + ", ".join(sorted(unmapped)))
        for name, content in mapped.items():
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
        stage_home_nbu_index(root, fpl)
        (root / "out").mkdir()
        (root / "out/MAIN_c0000000.bin").write_bytes(fpl)
        # The local snapshot has the LUT tile generator. Reuse its XCI output
        # for the single generic COL tile where the Raw-View renderer is absent.
        child = '''
from pathlib import Path
import json
import struct
import sys
sys.path[:0] = ['fpSup/colshare', 'fpSup/lut']
import build_colshare
import import_ui
ui = build_colshare.CU
tile = import_ui.xci_literal(import_ui.label_tile('COL'))
ui.tiles = lambda: [tile]
blob, facts = build_colshare.build()
section = facts['section_offset']
magic, offset, size, icon_cap = struct.unpack_from('<4I', blob, section)
if magic != ui.MAGIC or offset < section or offset + size > len(blob) or len(tile) > icon_cap:
    raise ValueError('Invalid packed COL-Share resources')

read = lambda a, n: ui.O.at(ui.O.image(), a, n)
address, page_offset, page_size = ui.O.resource_set('ColorButtonMenu')
stock = read(address, page_size)
index = json.loads(ui.O.SETS.read_text())
pool = ui.fpui.Strings(read(int(index['pool']['base'], 16), index['pool']['size']))
pages = {'ColorButtonMenu': ui.fpui.PageCopy(stock, page_size, 1)}
redirect = ui.fpui.Files(read)
block = blob[offset:offset + size]
strings, ops, _ = ui.fpui.decode(block)
page_ops = [a for code, a in ops if code == ui.fpui.OP_PAGE]
hooks = [a for code, a in ops if code == ui.fpui.OP_HOOK_FV]
if len(page_ops) != 1 or page_ops[0][1:3] != [page_offset, page_size]:
    raise ValueError('COLOR page metadata does not name the stock page')
if len(hooks) != 1 or read(hooks[0][0], 4) != struct.pack('<I', hooks[0][1]):
    raise ValueError('File view stock guard differs from fp L')
ui.fpui.apply(block, pages, pool, redirect)
page = pages['ColorButtonMenu']
_, insert_at, budget = ui.label_clip()
if (page.deltas != [(insert_at, 12 * ui.KEY_BYTES)] or page.word(budget) != 28 or
        redirect.veneers != 1 or redirect.capacity != 64):
    raise ValueError('Decoded COLOR page has unexpected edits')
for index in range(12):
    label = ui.label_placeholder(index)
    pointer = struct.unpack_from('>I', page.data, insert_at + 6 + index * ui.KEY_BYTES)[0]
    if pool.text(pointer) != label:
        raise ValueError('Unexpected inserted COLOR label')
for stock_address in ui.O.COLOR_ROW_MAX + [ui.O.RAWVIEW_EFFECT_END]:
    field = ui.O.be_float_at(ui.O.image(), stock_address, 15) - address
    if page.word(field) != ui.fpui.int_to_f32(27):
        raise ValueError('Unexpected COLOR row limit')
facts['resource_checks'] = {'labels': 12, 'row_limits': 7, 'redirect_capacity': redirect.capacity}
Path('colshare-tile.xci').write_bytes(tile)
Path('colshare.blob').write_bytes(blob)
Path('colshare-facts.json').write_text(json.dumps(facts))
'''
        subprocess.run([sys.executable, "-B", "-c", child], cwd=root, check=True)
        blob = (root / "colshare.blob").read_bytes()
        facts = json.loads((root / "colshare-facts.json").read_text())
        validate_color_tile(fpl, (root / "colshare-tile.xci").read_bytes())
        magic, header, file_size, block_size, entry, identifier = struct.unpack_from("<6I", blob)
        if (magic != 0x34425346 or header != 48 or file_size != len(blob) or block_size < file_size or
                not entry & 1 or entry >= file_size or identifier != 0x534c4f43 or facts["max_rows"] != 12):
            raise ValueError("Unexpected upstream COL-Share component layout")
        receipt = {
            "upstream_commit": REVISION, "camera_ready": False,
            "source_sha256": {name: sha256(content).hexdigest() for name, content in files.items()},
            "source_bindings": changes, "native_sites": colshare["sites"], "color_page": page,
            "file_view_continue": f"{view + 5:#010x}", "tile_source": "fpSup/lut/import_ui.py",
            "native_lexical_constants_without_remapping": sorted(unmapped), "packed": facts,
        }
        if native_controls:
            receipt["color_profile"] = PROFILE
        output.mkdir(parents=True, exist_ok=False)
        (output / "colshare.blob").write_bytes(blob)
        (output / "colshare.json").write_text(json.dumps(receipt, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("fp_main", type=Path)
    parser.add_argument("fp_l_main", type=Path)
    parser.add_argument("fp_l_data", type=Path)
    parser.add_argument("file_view_source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--native-controls", action="store_true",
                        help="Expose the LUT rows through a non-OFF stock mode for the experimental LUT runtime")
    parser.add_argument("--per-lut-adjustments", action="store_true",
                        help="Pair with a LUT runtime that remembers each LUT's adjustments")
    parser.add_argument("--independent-mode", action="store_true",
                        help="Pair with the experimental dedicated ISP key build")
    args = parser.parse_args()
    try:
        build(args.checkout, args.fp_main.read_bytes(), args.fp_l_main.read_bytes(),
              args.fp_l_data.read_bytes(), args.file_view_source.read_bytes(), args.output,
              native_controls=args.native_controls, per_lut_adjustments=args.per_lut_adjustments,
              independent_mode=args.independent_mode)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build upstream COL-Share: {exc}\n")
    print("Built the pinned 12-row COL-Share component for offline inspection.")


if __name__ == "__main__":
    main()
