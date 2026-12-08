#!/usr/bin/env python3
"""Rebase the seven-choice fp L quality pages into an existing Tools string pool."""

import argparse
from collections import Counter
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
QUALITY_ASSET_MAGIC = b"HQR1"
ARCHIVE_START = 0x18D01A0
LUT_RESERVE = 4096
MAX_DISPLAY_POOL_BYTES = FACTORY_BYTES + LUT_RESERVE + 4096
SOURCE_PAGES = (
    "ui_main_extended.page", "ui_QS_Common_extended.page",
    "ui_QS_STILL_extended.page", "ui_LV_STILL_MEDIUM_extended.page",
)
FACTORY_PAGE_NAMES = ("B2_2", "QS_Common", "QS_STILL", "LV_STILL_MEDIUM")
HDR_LABELS = ("DNG+H", "HDR")
QS_STOCK_GROUP = "19_ST_ImageQuality"
QS_HDR_GROUP = "19_MV_fpL_HDRQuality"
HDR_QUALITY_VARIABLE = "MV_fpL_HDRQuality"
HDR_ICON_NAMES = {kind: tuple(f"fpl_hdr_{kind}_{suffix}" for suffix in ("dng", "jpeg"))
                  for kind in ("qs", "lv")}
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


def property_fields(record, start, layout):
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
            yield prop["name"], kind, start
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
            yield from (offset for _, kind, offset in
                        property_fields(record, PROPERTY_MASK_AT[tag], schema[name])
                        if kind in (11, 12, 13))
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
            if value not in interned:
                interned[value] = len(dst)
                dst.extend(value.encode("utf-8") + b"\0")
                dst.extend(b"\0" * (-len(dst) % 4))
            mapped[cursor] = (interned[value], value)
        cursor = old_pool.index(0, cursor) + 1
    for names in HDR_ICON_NAMES.values():
        for name in names:
            interned[name] = len(dst)
            dst.extend(name.encode("ascii") + b"\0")
            dst.extend(b"\0" * (-len(dst) % 4))
    if len(dst) > MAX_DISPLAY_POOL_BYTES:
        raise ValueError("Merged resources exceed the current Tools string pool budget")
    return bytes(dst), mapped, interned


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


def quality_image_keys(clip, pool, image_refs, live=False):
    """Extend the native image and keep the two HDR frames inside its rect."""
    cursor = 28
    payload = bytearray(clip[:cursor])
    found = False
    for _ in range(word(clip, 12)):
        count, kind, _, ref = struct.unpack_from(">4I", clip, cursor)
        end = cursor + 20 + 10 * count
        name = resolve(pool, ref)
        keys = [clip[at:at + 10] for at in range(cursor + 20, end, 10)]
        values = None
        if kind == 2 and name == "image":
            if found or [word(key, 2) for key in keys] != [0, 33, 66, 100, 133]:
                raise ValueError("The stock image quality track does not match its five native modes")
            values = image_refs
            found = True
        elif live and name in ("is-visible", "rect"):
            keys = [key for key in keys if word(key, 2) <= 133]
            if not keys or word(keys[0], 2) != 0:
                raise ValueError("The live-view quality geometry has no initial key")
            values = [word(next(key for key in reversed(keys) if word(key, 2) <= frame), 6)
                      for frame in (0, 66)]
        if values is not None:
            keys.extend(b"\1\0" + struct.pack(">II", frame, value)
                        for frame, value in zip((166, 200), values))
        payload += struct.pack(">I", len(keys)) + clip[cursor + 4:cursor + 20] + b"".join(keys)
        cursor = end
    if not found or cursor != len(clip):
        raise ValueError("Incomplete native HDR image animation")
    struct.pack_into(">I", payload, 4, len(payload))
    return payload


def finish_icon_page(rows, overlays, edits, pool):
    header = bytearray(rows[0][2])
    struct.pack_into(">I", header, 8, word(header, 8) - len(overlays))
    for i in range(word(header, 16)):
        offset = 20 + 8 * i
        if resolve(pool, word(header, offset)) in ("objectBase", "drawRect", "drawText", "animationClip"):
            struct.pack_into(">I", header, offset + 4, word(header, offset + 4) - len(overlays))
    edits[0] = header
    removed_children = Counter(word(r, 24) for _, tag, r in rows
                               if tag == 0x10003 and word(r, 20) in overlays)
    for base, tag, r in rows:
        if tag == 0x10003 and word(r, 20) in removed_children:
            obj = bytearray(r)
            struct.pack_into(">I", obj, 16, word(r, 16) - removed_children[word(r, 20)])
            edits[base] = obj
    return b"".join(edits.get(base, record) for base, tag, record in rows
                    if tag not in (0x10003, 0x10004, 0x10005, 0x1000A) or word(record, 20) not in overlays)


def bind_qs_labels(page, pool, schema, expected_groups, references):
    group_ref = references[QS_HDR_GROUP]
    quality_ref = references[HDR_QUALITY_VARIABLE]
    rows = list(records(page))
    objects = {word(r, 20): r for _, tag, r in rows if tag == 0x10003}
    clips = {(word(r, 20), word(r, 24)): r for _, tag, r in rows if tag == 0x1000a}
    patched = {}
    owners = set()
    image_tracks, overlays = set(), set()
    for base, tag, r in rows:
        if tag != 0x1000B or resolve(pool, word(r, 20)) not in (QS_STOCK_GROUP, QS_HDR_GROUP):
            continue
        if (word(r, 8), word(r, 12), word(r, 16)) != (1, 0, 6):
            raise ValueError("Expected the archived QS group with one HDR label overlay")
        owner = word(r, 24)
        parents = list(struct.iter_unpack(">II", r[49:97]))
        parent, _ = parents[1]
        overlay, overlay_clip = parents[-1]
        if (owner in owners or word(objects[overlay], 24) != parent or
                resolve(pool, word(objects[overlay], 28)) != f"FPL_HDRLabel_{parent}"):
            raise ValueError("QS label overlay does not belong to its quality tile")
        label = clips[(overlay, overlay_clip)]
        if (word(label, 28) != 7 or word(label, 118) != 7 or
                tuple(resolve(pool, word(label, 144 + i * 10)) for i in (5, 6)) != HDR_LABELS):
            raise ValueError("QS HDR label frames did not survive rebasing")
        owners.add(owner)
        image_tracks.add(parents[1])
        overlays.add(overlay)
        group = bytearray(r[:89] + r[97:])
        for offset, value in ((4, len(group)), (16, 5), (20, group_ref), (28, group_ref), (36, 233)):
            struct.pack_into(">I", group, offset, value)
        patched[base] = group
    if len(owners) != expected_groups or len(image_tracks) != expected_groups:
        raise ValueError("Unexpected number of QS quality tiles")

    events, animations, images = set(), set(), set()
    image_refs = tuple(references[name] for name in HDR_ICON_NAMES["qs"])
    for base, tag, r in rows:
        if tag == 0x1000A and (word(r, 20), word(r, 24)) in image_tracks:
            patched[base] = quality_image_keys(r, pool, image_refs)
            images.add((word(r, 20), word(r, 24)))
        elif tag in (0x10006, 0x10009):
            component = resolve(pool, word(r, 8))
            if component not in ("appVariableChangeEvent", "controlAnimation"):
                continue
            fields = {name: offset for name, _, offset in property_fields(r, PROPERTY_MASK_AT[tag], schema[component])}
            if component == "appVariableChangeEvent":
                owner = word(objects[word(r, 24)], 24)
                variable = fields.get("variable-name")
                if owner in owners and variable is not None and resolve(pool, word(r, variable)) in ("ST_ImageQuality", HDR_QUALITY_VARIABLE):
                    event = bytearray(r)
                    struct.pack_into(">I", event, variable, quality_ref)
                    patched[base] = event
                    events.add(owner)
            elif "animationset-owner" in fields and "animationset" in fields:
                owner = word(r, fields["animationset-owner"])
                if owner in owners and resolve(pool, word(r, fields["animationset"])) in (QS_STOCK_GROUP, QS_HDR_GROUP):
                    animation = bytearray(r)
                    for name, value in (("animationset", group_ref), ("interval", group_ref), ("apply-frame", quality_ref)):
                        struct.pack_into(">I", animation, fields[name], value)
                    patched[base] = animation
                    animations.add(owner)
    if events != owners or animations != owners or images != image_tracks:
        raise ValueError("QS label group, event, frame binding or image timeline is incomplete")
    # The donor already reserves seven keyframes per animation track.
    header = rows[0][2]
    cursor = 20 + 8 * word(header, 16)
    for width in (3, 1):
        cursor += 4 + 4 * width * word(header, cursor)
    count = word(header, cursor)
    if not count or any(word(header, cursor + 4 + i * 4) < 7 for i in range(count)):
        raise ValueError("QS donor has no seven-key animation capacity")
    return finish_icon_page(rows, overlays, patched, pool)


def bind_live_view_labels(page, pool, references):
    rows = list(records(page))
    image_tracks = {(25, 5), (9213, 5)}
    overlays, edited, images = set(), {}, set()
    image_refs = tuple(references[name] for name in HDR_ICON_NAMES["lv"])
    for base, tag, r in rows:
        if tag == 0x1000B and resolve(pool, word(r, 20)) == "ImageQuality":
            if (word(r, 8), word(r, 12), word(r, 16)) != (1, 0, 2):
                raise ValueError("Unexpected live-view quality group")
            if struct.unpack_from(">II", r, 49) not in image_tracks:
                raise ValueError("Live-view group does not control the stock quality image")
            overlays.add(word(r, 57))
            group = bytearray(r[:57] + r[65:])
            for offset, value in ((4, len(group)), (16, 1), (36, 233)):
                struct.pack_into(">I", group, offset, value)
            edited[base] = group
        if tag == 0x1000A and (word(r, 20), word(r, 24)) in image_tracks:
            edited[base] = quality_image_keys(r, pool, image_refs, live=True)
            images.add((word(r, 20), word(r, 24)))
    if len(overlays) != 2 or images != image_tracks:
        raise ValueError("Missing live-view quality image track")
    return finish_icon_page(rows, overlays, edited, pool)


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


def build_deltas(main_path, index_path, pages, output, manifest, pool_bytes):
    image = main_path.read_bytes()
    if digest(image) != MAIN_SHA256:
        raise ValueError("Expected the pinned fp L 3.02 MAIN resource source")
    index = sorted(json.loads(index_path.read_text()), key=lambda item: item["page_offset"])
    tables = ['#include "color_menu_page.h"', ""]
    descriptors = []
    identities = []
    asset = bytearray(struct.pack("<4s3I", QUALITY_ASSET_MAGIC, 0, len(pages), pool_bytes))
    for number, (filename, name) in enumerate(zip(SOURCE_PAGES, FACTORY_PAGE_NAMES)):
        position = next(i for i, item in enumerate(index) if item["name"] == name)
        start = ARCHIVE_START + index[position]["page_offset"]
        end = ARCHIVE_START + index[position + 1]["page_offset"]
        stock = image[start:end]
        edits = page_edits(stock, pages[filename])
        asset.extend(struct.pack("<3I", len(stock), len(pages[filename]), len(edits)))
        for offset, before, after in edits:
            asset.extend(struct.pack("<3I", offset, len(before), len(after)))
            asset.extend(before)
            asset.extend(after)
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
        identities.append(f'    {{"{name}", UINT32_C(0x{0xc0000000 + start:08x}), '
                          f'{len(stock)}u, {len(pages[filename])}u, NULL, {len(edits)}u}},')
    tables.extend(["", f"const struct fpl_lut_resource_page fpl_hdr_quality_pages[{len(pages)}] = {{",
                   *descriptors, "};", ""])
    (output / "quality-page-edits.c").write_text("\n".join(tables))
    struct.pack_into("<I", asset, 4, len(asset))
    (output / "quality-pages.hqr").write_bytes(asset)
    page_bytes = sum((len(page) + 3) & ~3 for page in pages.values())
    profile = ['#include "hdr_quality_profile.h"', "",
               "static const struct fpl_lut_resource_page pages[] = {",
               *identities, "};", "",
               "const struct fpl_display_hdr_quality_profile fpl_display_hdr_quality_profile = {",
               f"    pages, {{{pool_bytes}u, false}}, {page_bytes}u, {len(asset)}u,", "};", ""]
    (output / "quality-profile.c").write_text("\n".join(profile))
    return {"bytes": len(asset), "sha256": digest(asset),
            "edit_count": sum(record["checked_edits"] for record in manifest.values())}


def build(source_dir, existing_pool, output, main=None, page_index=None, *, qs_donor):
    old_pool = (source_dir / "ui_extended.pool").read_bytes()
    shared_pool = existing_pool.read_bytes()
    schema = json.loads(SCHEMA.read_text())
    pool, mapping, references = add_hdr_strings(old_pool, shared_pool)
    pages, manifest = {}, {}
    for name in SOURCE_PAGES:
        qs_page = name.startswith("ui_QS_")
        source = qs_donor if qs_page else source_dir
        original = (source / name).read_bytes()
        result, details = rebase_page(original, old_pool, pool, mapping, schema)
        if qs_page:
            result = bind_qs_labels(result, pool, schema, 1 if "Common" in name else 8, references)
        elif name.startswith("ui_LV_"):
            result = bind_live_view_labels(result, pool, references)
        pages[name] = result
        manifest[name] = {**details, "before_sha256": digest(original), "sha256": digest(result)}
    output.mkdir(parents=True, exist_ok=True)
    for name, data in pages.items():
        (output / name).write_bytes(data)
    (output / "ui-strings.resource").write_bytes(pool)
    sidecar = build_deltas(main, page_index, pages, output, manifest, len(pool)) if main else None
    (output / "manifest.json").write_text(json.dumps({
        "camera_install_ready": False,
        "existing_pool_bytes": len(shared_pool), "existing_pool_sha256": digest(shared_pool),
        "page_buffer_bytes": sum((len(page) + 3) & ~3 for page in pages.values()),
        "pool_bytes": len(pool), "pool_sha256": digest(pool), "pages": manifest, "sidecar": sidecar,
    }, indent=2) + "\n")
    print(f"Merged {len(pages)} quality pages; preserved {len(shared_pool)} bytes of the Tools/LUT pool")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source_dir", type=Path, help="Directory with the corrected seven-choice resources")
    parser.add_argument("existing_pool", type=Path, help="Current Tools ui-strings.resource")
    parser.add_argument("output", type=Path)
    parser.add_argument("--stock-main", type=Path, help="Local fp L 3.02 MAIN to derive guarded page edits")
    parser.add_argument("--page-index", type=Path, help="Local fp L 3.02 resource directory")
    parser.add_argument("--qs-donor", type=Path, required=True,
                        help="Archived QS pages with a single HDR overlay per quality tile")
    args = parser.parse_args()
    if bool(args.stock_main) != bool(args.page_index):
        parser.error("--stock-main and --page-index must be supplied together")
    build(args.source_dir, args.existing_pool, args.output, args.stock_main, args.page_index, qs_donor=args.qs_donor)
