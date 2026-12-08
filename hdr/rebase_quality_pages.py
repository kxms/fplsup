#!/usr/bin/env python3
"""Rebase the seven-choice fp L quality pages into an existing Tools string pool."""

import argparse
from difflib import SequenceMatcher
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import sys


FACTORY_BYTES = 176152
FACTORY_SHA256 = "0bf7d16ac102bd7d11be7cd0d21176be77783f67ff48ad1de8932b7874a119a2"
MAIN_SHA256 = "fb8c20968e01ff9d8edf5f3e3f681c7341958048a004e717092c75e11106d4b9"
ARCHIVE_START = 0x18D01A0
LUT_RESERVE = 4096
MAX_DISPLAY_POOL_BYTES = FACTORY_BYTES + LUT_RESERVE + 4096
SOURCE_PAGES = (
    "ui_main_extended.page", "ui_QS_Common_extended.page",
    "ui_QS_STILL_extended.page", "ui_LV_STILL_MEDIUM_extended.page",
)
FACTORY_PAGE_NAMES = ("B2_2", "QS_Common", "QS_STILL", "LV_STILL_MEDIUM")
HDR_LABELS = ("HDR+DNG", "HDR")
PROPERTY_MASK_AT = {0x10004: 28, 0x10005: 28, 0x10006: 32, 0x10009: 32, 0x1000E: 28}
PROPERTY_BYTES = (4, 4, 4, 4, 16, 16, 8, 12, 16, 4, 4, 5, 4, 4, 4)
SCHEMA = Path(__file__).resolve().parents[1] / "display" / "ui_component_schema.json"

sys.path.insert(0, str(SCHEMA.parents[1] / "lut"))
from build_color_menu import page_edit_table


def word(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def digest(data):
    return sha256(data).hexdigest()


def resolve(pool, offset):
    if offset >= len(pool) or (offset and pool[offset - 1] != 0):
        raise ValueError(f"Bad string offset {offset}")
    end = pool.index(0, offset)
    return bytes(pool[offset:end]).decode("utf-8")


def records(page):
    offset = 0
    while offset < len(page):
        tag, size = struct.unpack_from(">II", page, offset)
        if size < 8 or size > len(page) - offset:
            raise ValueError(f"Invalid record extent at {offset}")
        yield offset, tag, page[offset:offset + size]
        offset += size


def typed_properties(record, start, layout):
    if word(record, 12) != len(layout):
        raise ValueError("Property count does not match the fp L schema")
    mask = 0
    for index, prop in enumerate(layout):
        if index % 32 == 0:
            mask = word(record, start)
            if mask >> min(32, len(layout) - index):
                raise ValueError("Property mask exceeds schema")
            start += 4
        if mask & (1 << (index % 32)):
            kind = prop["kind"]
            if kind in (11, 12, 13):
                yield start
            start += PROPERTY_BYTES[kind]
    if start != len(record):
        raise ValueError("Typed body does not consume the full record")


def string_fields(tag, record, pool, schema):
    if tag == 0x10002:
        yield from (20 + i * 8 for i in range(word(record, 16)))
    elif tag == 0x10003:
        yield 28
    elif tag in PROPERTY_MASK_AT:
        yield 8
        yield 20 if tag == 0x10006 else 16
        name = resolve(pool, word(record, 8))
        if name in schema:
            yield from typed_properties(record, PROPERTY_MASK_AT[tag], schema[name])
    elif tag == 0x1000A:
        yield 8
        yield 16
        cursor = 28
        for _ in range(word(record, 12)):
            count, kind = struct.unpack_from(">II", record, cursor)
            yield cursor + 12
            if kind == 2:
                yield from (cursor + 26 + i * 10 for i in range(count))
            cursor += 20 + 10 * count
        if cursor != len(record):
            raise ValueError("Animation clip extent does not match its key count")
    elif tag == 0x1000B:
        states, transitions, clips = struct.unpack_from(">III", record, 8)
        if transitions:
            return  # A suffix reference in an unknown transition fails closed below.
        yield 20
        yield from (28 + i * 21 for i in range(states))
        tail = 28 + 21 * states + 8 * clips
        if tail + 8 != len(record):
            raise ValueError("Animation group extent does not match its states and clips")
        yield tail


def add_hdr_strings(old_pool, shared_pool):
    for src in (old_pool, shared_pool):
        if digest(src[:FACTORY_BYTES]) != FACTORY_SHA256:
            raise ValueError("Input does not preserve the fp L 3.02 factory string prefix")
    if len(shared_pool) < FACTORY_BYTES + LUT_RESERVE or len(shared_pool) % 4:
        raise ValueError("Expected the current Tools pool with its aligned LUT reserve")
    dst = bytearray(shared_pool)
    mapped, interned = {}, {}
    cursor = FACTORY_BYTES
    while cursor < len(old_pool):
        value = resolve(old_pool, cursor)
        if value:
            if value == "DNG+H":
                value = "HDR+DNG"
            if value not in interned:
                interned[value] = len(dst)
                dst.extend(value.encode("utf-8") + b"\0")
                dst.extend(b"\0" * (-len(dst) % 4))
            mapped[cursor] = (interned[value], value)
        cursor = old_pool.index(0, cursor) + 1
    if len(dst) > MAX_DISPLAY_POOL_BYTES:
        raise ValueError("Merged resources exceed the current Tools string pool budget")
    return bytes(dst), mapped


def rebase_page(page, old_pool, new_pool, mapping, schema):
    out = bytearray(page)
    # Scan for every exact extension reference as well as decoding typed fields.
    # An unclassified hit is an error, never rewritten on the value alone.
    search = re.compile(b"(?=(" + b"|".join(re.escape(struct.pack(">I", k)) for k in mapping) + b"))")
    rewritten = 0
    variable_bindings = 0
    for base, tag, record in records(page):
        matches = {m.start() for m in search.finditer(record, 8)}
        if not matches:
            continue
        untyped = matches - set(string_fields(tag, record, old_pool, schema))
        if untyped:
            raise ValueError(f"Unclassified old string references in {tag:#x} at {base}: {sorted(untyped)}")
        for offset in matches:
            replacement, text = mapping[word(record, offset)]
            struct.pack_into(">I", out, base + offset, replacement)
            if resolve(new_pool, word(out, base + offset)) != text:
                raise ValueError("Remapped string readback failed")
            rewritten += 1
            variable_bindings += text == "MV_fpL_HDRQuality"
    if not rewritten or not variable_bindings:
        raise ValueError("Page does not carry the retained quality control bindings")
    mode_labels = dict.fromkeys(HDR_LABELS, 0)
    for _, tag, record in records(out):
        for field in string_fields(tag, record, new_pool, schema):
            reference = word(record, field)
            if reference == 0xffffffff:
                continue
            text = resolve(new_pool, reference)
            if text in mode_labels:
                mode_labels[text] += 1
    if not all(mode_labels.values()):
        raise ValueError("Page does not carry both HDR labels")
    return bytes(out), {"string_refs": rewritten, "quality_bindings": variable_bindings,
                        "mode_labels": mode_labels}


def trim_edit(start, before, after):
    prefix = 0
    limit = min(len(before), len(after))
    while prefix < limit and before[prefix] == after[prefix]:
        prefix += 1
    suffix = 0
    while suffix < limit - prefix and before[-1 - suffix] == after[-1 - suffix]:
        suffix += 1
    return start + prefix, before[prefix:len(before) - suffix], after[prefix:len(after) - suffix]


def changed_records(stock, candidate):
    src = [record for _, _, record in records(stock)]
    dst = [record for _, _, record in records(candidate)]
    offsets = [offset for offset, _, _ in records(stock)] + [len(stock)]
    for op, a, b, c, d in SequenceMatcher(None, src, dst, autojunk=False).get_opcodes():
        if op != "equal":
            yield offsets[a], stock[offsets[a]:offsets[b]], b"".join(dst[c:d])


def page_edits(stock, candidate):
    """Build guarded edits over records; identical records need no payload."""
    edits = []
    for start, before, after in changed_records(stock, candidate):
        if start == 0 and before[:4] == after[:4] == b"\0\x01\0\x02" and \
                word(before, 4) == len(before) and word(after, 4) == len(after):
            # Large page headers are arrays of 32-bit values. Keep identical runs in stock.
            a = [x[0] for x in struct.iter_unpack(">I", before)]
            b = [x[0] for x in struct.iter_unpack(">I", after)]
            for op, i, j, k, l in SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
                if op != "equal":
                    edits.append(trim_edit(4 * i, before[4 * i:4 * j], after[4 * k:4 * l]))
        else:
            edits.append(trim_edit(start, before, after))

    # Replay the same ordered, non-overlapping before/after contract as the current resource builder.
    cursor = 0
    reconstructed = bytearray()
    for start, before, after in edits:
        if start < cursor or stock[start:start + len(before)] != before:
            raise ValueError("Page edit failed its source guard")
        reconstructed.extend(stock[cursor:start])
        reconstructed.extend(after)
        cursor = start + len(before)
    reconstructed.extend(stock[cursor:])
    if reconstructed != candidate:
        raise ValueError("Page edit replay did not reconstruct the candidate")
    return edits


def build_deltas(main_path, index_path, pages, output, manifest):
    image = main_path.read_bytes()
    if digest(image) != MAIN_SHA256:
        raise ValueError("Expected the pinned fp L 3.02 MAIN resource source")
    index = sorted(json.loads(index_path.read_text()), key=lambda item: item["page_offset"])
    tables = ['#include "color_menu_page.h"', ""]
    descriptors = []
    for number, (filename, name) in enumerate(zip(SOURCE_PAGES, FACTORY_PAGE_NAMES)):
        position = next(i for i, item in enumerate(index) if item["name"] == name)
        start = ARCHIVE_START + index[position]["page_offset"]
        end = ARCHIVE_START + index[position + 1]["page_offset"]
        stock = image[start:end]
        edits = page_edits(stock, pages[filename])
        path = output / Path(filename).with_suffix(".edits.json")
        path.write_text(json.dumps({
            "factory_page": name, "stock_bytes": len(stock), "stock_sha256": digest(stock),
            "candidate_bytes": len(pages[filename]), "candidate_sha256": digest(pages[filename]),
            "edits": [{"offset": offset, "before": before.hex(), "after": after.hex()}
                      for offset, before, after in edits],
        }, indent=2) + "\n")
        manifest[filename]["checked_edits"] = len(edits)
        manifest[filename]["edit_data_bytes"] = sum(len(before) + len(after) for _, before, after in edits)
        symbol = f"fpl_hdr_quality_edits_{number}"
        tables.extend(page_edit_table(edits, symbol))
        descriptors.append(f'    {{"{name}", UINT32_C(0x{0xc0000000 + start:08x}), '
                           f'{len(stock)}u, {len(pages[filename])}u, {symbol}, {len(edits)}u}},')
    tables.extend(["", "const struct fpl_lut_resource_page fpl_hdr_quality_pages[4] = {",
                   *descriptors, "};", ""])
    (output / "quality-page-edits.c").write_text("\n".join(tables))


def build(source_dir, existing_pool, output, main=None, page_index=None):
    old_pool = (source_dir / "ui_extended.pool").read_bytes()
    shared_pool = existing_pool.read_bytes()
    schema = json.loads(SCHEMA.read_text())
    pool, mapping = add_hdr_strings(old_pool, shared_pool)
    pages, manifest = {}, {}
    for name in SOURCE_PAGES:
        original = (source_dir / name).read_bytes()
        result, details = rebase_page(original, old_pool, pool, mapping, schema)
        pages[name] = result
        manifest[name] = {**details, "before_sha256": digest(original), "sha256": digest(result)}
    output.mkdir(parents=True, exist_ok=True)
    for name, data in pages.items():
        (output / name).write_bytes(data)
    (output / "ui-strings.resource").write_bytes(pool)
    if main and page_index:
        build_deltas(main, page_index, pages, output, manifest)
    (output / "manifest.json").write_text(json.dumps({
        "camera_install_ready": False,
        "existing_pool_bytes": len(shared_pool), "existing_pool_sha256": digest(shared_pool),
        "page_buffer_bytes": sum((len(page) + 3) & ~3 for page in pages.values()),
        "pool_bytes": len(pool), "pool_sha256": digest(pool), "pages": manifest,
    }, indent=2) + "\n")
    print(f"Merged {len(pages)} quality pages; preserved {len(shared_pool)} bytes of the Tools/LUT pool")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source_dir", type=Path, help="Directory with the corrected seven-choice resources")
    parser.add_argument("existing_pool", type=Path, help="Current Tools ui-strings.resource")
    parser.add_argument("output", type=Path)
    parser.add_argument("--stock-main", type=Path, help="Local fp L 3.02 MAIN to derive guarded page edits")
    parser.add_argument("--page-index", type=Path, help="Local fp L 3.02 resource directory")
    args = parser.parse_args()
    if bool(args.stock_main) != bool(args.page_index):
        parser.error("--stock-main and --page-index must be supplied together")
    build(args.source_dir, args.existing_pool, args.output, args.stock_main, args.page_index)
