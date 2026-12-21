#!/usr/bin/env python3
"""Build an offline fp L TOOLS page candidate for selected display controls.

The output is a pair of UI resources, not a firmware patch or installable card
package. A private-variable registry and resident resource adapter are still
required before camera use.
"""

import argparse
from collections import Counter
from hashlib import sha256
import importlib.util
import json
from pathlib import Path
import struct
from types import SimpleNamespace

from extract_menu_donor import (
    DONOR_BYTES, DONOR_SHA256, DONOR_START, MAIN_SHA256,
    PAGE_BYTES, PAGE_SHA256, PAGE_START, POOL_BYTES, POOL_SHA256, POOL_START,
)


FPSUP_BUILDER_SHA256 = "37780ff8d5ba8945d893b0d6767aa381e77a544eb0a53bdbc555ea5368ba0624"
FPL_SCHEMA_SHA256 = "5f6abf4e44be749b7b2c962b95839dffb49cf7da6ea6b8b7207df8218a0c64b5"
ROOT_ID = 5063
DONOR_PARENT_ID = 92
PARENT_ID = 101
TOOLS_END = 0x2B79ACE
SHARED_POOL_RESERVE_BYTES = 4096
TOOLS_ROW_Y = {"desqueeze": 324, "flip": 405, "zoom": 486}
DONOR_BASE = 0x2B5EB67
MODE_GROUP = 0x2B4DEDC
VISIBILITY_CLIP = 0x2B5EB8F
TAP_DONOR_START, TAP_DONOR_END = 0x2B753C8, 0x2B7774B
TAP_DONOR_SHA256 = "bed7be918cab92e0787fb4ec49c477f5fec15b03ba6db53d68eb2d809b9e0f96"
TAP_DONOR_ROOT, TAP_BASE, TAP_VISIBILITY = 7267, 0x2B753EC, 0x2B75414
TAP_OFF_TEXT = (0x2B75E58, 0x2B76C2A)
TAP_VARIABLE_FIELDS = (0x2B759B1, 0x2B762A1, 0x2B76557, 0x2B765EB)

PRIVATE_BINDINGS = {
    0x2B5F0EC: (40, "MV_DSPMODFIX_TimeCode", "MV_FPL_DisplayMode"),
    0x2B5F121: (36, "MV_DSPMODFIX_TimeCode", "MV_FPL_DisplayMode"),
    0x2B5F14E: (54, "MV_DSPMODFIX_TimeCode", "MV_FPL_DisplayMode"),
    0x2B5FBFB: (36, "MV_DSPMODFIX_TimeCode", "MV_FPL_DisplayMode"),
    0x2B5FC8F: (36, "MV_DSPMODFIX_TimeCode", "MV_FPL_DisplayMode"),
    0x2B6006F: (32, "1182", "Off"),
    0x2B60210: (32, "1183", "1.33x"),
    0x2B603AD: (32, "1184", "1.6x"),
    0x2B6054A: (32, "1185", "2x"),
    0x2B60687: (32, "1181", "Desqueeze"),
    0x2B6081E: (32, "1182", "Off"),
}
TEXT_ANIMATIONS = {
    0x2B6077C: {"1181": "Desqueeze", "1181_R1": "Desqueeze", "1181_R2": "Desqueeze"},
    0x2B6090F: {"1182": "Off", "1183": "1.33x", "1184_R1": "1.6x", "1185_R1": "2x"},
}
LITERAL_RECORDS = (0x2B6006F, 0x2B60210, 0x2B603AD, 0x2B6054A, 0x2B60687, 0x2B6081E)


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from(">I", data, offset)[0]


def pack_words(*values: int) -> bytes:
    return struct.pack(">" + "I" * len(values), *values)


def parse_records(data: bytes, base: int):
    cursor = 0
    while cursor < len(data):
        if cursor + 8 > len(data):
            raise ValueError("truncated UI record header")
        tag, size = struct.unpack_from(">II", data, cursor)
        if size < 8 or cursor + size > len(data):
            raise ValueError(f"invalid UI record extent at 0x{base + cursor:x}")
        yield SimpleNamespace(offset=base + cursor, tag=tag, data=data[cursor:cursor + size])
        cursor += size


def load_fpsup_builder(root: Path, with_tap: bool = False):
    path = root / "fpSup/lossless/menu/build_menu_candidate.py"
    data = path.read_bytes()
    if sha256(data).hexdigest() != FPSUP_BUILDER_SHA256:
        raise ValueError("fpSup menu remapper does not match the pinned source")
    spec = importlib.util.spec_from_file_location("fpl_pinned_fpsup_menu_remapper", path)
    if spec is None or spec.loader is None:
        raise ValueError("cannot load the pinned fpSup remapper")
    module = importlib.util.module_from_spec(spec)
    if with_tap:
        # These two scalar properties are present in the stock binary toggle's
        # typed schema. Keep fpSup's remapping for the rest of the record.
        anchor = b'"size", "text", "type"}'
        if data.count(anchor) != 1:
            raise ValueError("Cannot extend the pinned fpSup animated property list")
        data = data.replace(anchor, b'"size", "text", "type", "border-width", "do-fill"}')
        exec(compile(data, str(path), "exec"), module.__dict__)
    else:
        spec.loader.exec_module(module)
    return module, path


def parse_header(header: bytes, resolve):
    if u32(header, 0) != 0x10002 or u32(header, 4) != len(header):
        raise ValueError("unexpected native page allocation header")
    component_count = u32(header, 16)
    cursor = 20
    components = []
    for _ in range(component_count):
        name_offset, count = struct.unpack_from(">II", header, cursor)
        components.append([name_offset, count, resolve(name_offset)])
        cursor += 8

    groups_count = u32(header, cursor)
    groups_at = cursor + 4
    groups = [struct.unpack_from(">3I", header, groups_at + 12 * i)
              for i in range(groups_count)]
    cursor = groups_at + 12 * groups_count
    clips_count = u32(header, cursor)
    clips_at = cursor + 4
    clip_properties = [u32(header, clips_at + 4 * i) for i in range(clips_count)]
    cursor = clips_at + 4 * clips_count
    keys_count = u32(header, cursor)
    keys_at = cursor + 4
    property_keys = [u32(header, keys_at + 4 * i) for i in range(keys_count)]
    cursor = keys_at + 4 * keys_count
    trailing_count = u32(header, cursor)
    trailing_at = cursor + 4
    trailing = [u32(header, trailing_at + 4 * i) for i in range(trailing_count)]
    if trailing_at + 4 * trailing_count != len(header):
        raise ValueError("unparsed bytes remain in native page allocation header")
    return {"components": components, "groups": groups, "clip_properties": clip_properties,
            "property_keys": property_keys, "trailing": trailing,
            "groups_offset": groups_at, "clips_offset": clips_at,
            "keys_offset": keys_at, "trailing_offset": trailing_at}


def parse_clip_budgets(records, resolve):
    groups, clip_properties, property_keys = [], [], []
    for record in records:
        data = record.data
        if record.tag == 0x1000B:
            groups.append((u32(data, 8), u32(data, 12), u32(data, 16)))
        elif record.tag == 0x1000A:
            count = u32(data, 12)
            clip_properties.append(count)
            cursor = 28
            for _ in range(count):
                key_count, kind, _component, name, _dimension = struct.unpack_from(">5I", data, cursor)
                resolve(name)  # Require every property name to be a valid pool entry.
                property_keys.append(key_count)
                cursor += 20 + key_count * 10
            if cursor != len(data):
                raise ValueError(f"unparsed animation bytes at 0x{record.offset:x}")
    return groups, clip_properties, property_keys


def extend_header(header: bytes, parsed: dict, donor_records, donor_groups,
                  donor_clip_properties, donor_property_keys, group_index: int, rows: int) -> bytes:
    counts = Counter()
    for record in donor_records:
        if record.tag in (0x10004, 0x10005, 0x10006, 0x10009, 0x1000A, 0x1000E):
            counts[u32(record.data, 8)] += 1

    out = bytearray(header[:20])
    struct.pack_into(">I", out, 8, u32(header, 8) + sum(r.tag == 0x10003 for r in donor_records))
    for name_offset, old_count, name in parsed["components"]:
        increment = counts.pop(name_offset, 0)
        out.extend(pack_words(name_offset, old_count + increment))
    if counts:
        raise ValueError(f"donor uses components absent from page header: {dict(counts)}")

    groups = list(parsed["groups"])
    if not 0 <= group_index < len(groups):
        raise ValueError("mode group has no allocation slot")
    old = groups[group_index]
    if old[2] != 10:
        raise ValueError("STILL_CINE allocation does not match its ten clips")
    groups[group_index] = (old[0], old[1], old[2] + rows)
    groups.extend(donor_groups)
    out.extend(pack_words(len(groups)))
    for values in groups:
        out.extend(pack_words(*values))

    clips = parsed["clip_properties"] + list(donor_clip_properties)
    out.extend(pack_words(len(clips)))
    for value in clips:
        out.extend(pack_words(value))
    keys = parsed["property_keys"] + list(donor_property_keys)
    out.extend(pack_words(len(keys)))
    for value in keys:
        out.extend(pack_words(value))
    out.extend(pack_words(len(parsed["trailing"])))
    for value in parsed["trailing"]:
        out.extend(pack_words(value))
    struct.pack_into(">I", out, 4, len(out))
    return bytes(out)


def build(main: bytes, fpsup_root: Path, with_flip: bool = False,
          reserve_color_label: bool = False, with_tap: bool = False,
          with_desqueeze: bool = True, *,
          shared_pool: bool = False, photo_pool: bool = False) -> tuple[bytes, bytes, dict]:
    has_rows = with_desqueeze or with_flip or with_tap
    if not has_rows and not shared_pool:
        raise ValueError("Select at least one Tools row")
    if shared_pool and reserve_color_label:
        raise ValueError("Shared pool mode preserves the existing COLOR strings")
    if sha256(main).hexdigest() != MAIN_SHA256:
        raise ValueError("input is not the pinned fp L 3.02 MAIN image")
    page = main[PAGE_START:PAGE_START + PAGE_BYTES]
    donor_data = main[DONOR_START:DONOR_START + DONOR_BYTES]
    pool_data = main[POOL_START:POOL_START + POOL_BYTES]
    expected = ((page, PAGE_SHA256, "TOOLS page"), (donor_data, DONOR_SHA256, "donor"),
                (pool_data, POOL_SHA256, "string pool"))
    for data, digest, label in expected:
        if sha256(data).hexdigest() != digest:
            raise ValueError(f"pinned {label} hash mismatch")
    # HDR references the suffix of the full Tools pool by offset. Keep those
    # offsets stable even when only a subset of the display rows is installed.
    reserved = pool_data + bytes(SHARED_POOL_RESERVE_BYTES)
    if photo_pool:
        if not shared_pool:
            raise ValueError("Photo controls require the shared pool")
        reserved = build(main, fpsup_root, with_flip=True, with_tap=True, shared_pool=True)[1]
    if not has_rows:
        pool = reserved
        return page, pool, {
            "status": "OFFLINE_MENU_PAGE_CANDIDATE_NOT_DEPLOYABLE",
            "candidate": {"page_sha256": PAGE_SHA256, "string_pool_sha256": sha256(pool).hexdigest(),
                          "shared_pool_reserve_bytes": SHARED_POOL_RESERVE_BYTES, "rows": {}},
            "remaining_gates": ["camera menu rendering and selection test"],
        }

    remapper_module, remapper_path = load_fpsup_builder(fpsup_root, with_tap)
    pool = remapper_module.PrivatePool(pool_data)
    # COLOR uses a fixed offset immediately after the factory string pool.
    # Reserve it before assigning any display strings to the shared pool.
    if reserve_color_label and pool.intern("LUT") != POOL_BYTES:
        raise ValueError("COLOR label offset differs from the native page format")
    if shared_pool:
        pool.data.extend(bytes(POOL_BYTES + SHARED_POOL_RESERVE_BYTES - len(pool.data)))
    if photo_pool:
        for value in reserved[len(pool.data):].split(b"\0"):
            if value:
                pool.intern(value.decode("utf-8"))
        if bytes(pool.data) != reserved:
            raise ValueError("Photo string offsets changed")
    page_records = list(parse_records(page, PAGE_START))
    donor_records = [r for r in page_records if DONOR_START <= r.offset < DONOR_START + DONOR_BYTES]
    if not donor_records or donor_records[0].offset != DONOR_START or donor_records[-1].offset + len(donor_records[-1].data) != DONOR_START + DONOR_BYTES:
        raise ValueError("donor is not a complete native-record range")

    objects = {}
    for record in page_records:
        if record.tag == 0x10003:
            object_id, parent = u32(record.data, 20), u32(record.data, 24)
            objects[object_id] = {"parent": parent, "child_count": u32(record.data, 16),
                                  "address": record.offset}
    donor_objects = [r for r in donor_records if r.tag == 0x10003]
    donor_ids = [u32(r.data, 20) for r in donor_objects]
    if ROOT_ID not in donor_ids or len(set(donor_ids)) != len(donor_ids):
        raise ValueError("donor object namespace is incomplete or duplicated")
    if objects.get(ROOT_ID, {}).get("parent") != DONOR_PARENT_ID:
        raise ValueError("donor root no longer belongs to the first tab")

    schema_path = Path(__file__).with_name("ui_component_schema.json")
    schema_bytes = schema_path.read_bytes()
    if sha256(schema_bytes).hexdigest() != FPL_SCHEMA_SHA256:
        raise ValueError("fp L typed UI schema does not match the verified schema")
    schemas = json.loads(schema_bytes)
    profiles = []
    if with_desqueeze:
        profiles.append(("FPL_DisplayTools", TOOLS_ROW_Y["desqueeze"],
                         "MV_FPL_DisplayMode", "Desqueeze", ("Off", "1.33x", "1.6x", "2x")))
    if with_flip:
        profiles.append(("FPL_ScreenFlip", TOOLS_ROW_Y["flip"],
                         "MV_FPL_ScreenFlip", "Screen Flip", ("Off", "180", "Mirror", "180+Mirror")))

    tap_records = [r for r in page_records if TAP_DONOR_START <= r.offset < TAP_DONOR_END] if with_tap else []
    tap_ids = [u32(r.data, 20) for r in tap_records if r.tag == 0x10003]
    if with_tap and (sha256(main[TAP_DONOR_START:TAP_DONOR_END]).hexdigest() != TAP_DONOR_SHA256 or
                     not tap_records or tap_records[0].offset != TAP_DONOR_START or
                     tap_records[-1].offset + len(tap_records[-1].data) != TAP_DONOR_END or
                     len(set(tap_ids)) != len(tap_ids) or TAP_DONOR_ROOT not in tap_ids):
        raise ValueError("Pinned binary toggle donor is unavailable")

    namespace = set(objects)
    clones = []
    clip_budgets = []
    roots = {}
    clip_ids = {}
    cloned_records = []
    for row, y, variable, title, choices in profiles:
        alternatives = dict(zip(("Off", "1.33x", "1.6x", "2x"), choices))
        alternatives["Desqueeze"] = title
        fields = {
            offset: (field, stock, variable if stock == "MV_DSPMODFIX_TimeCode"
                     else alternatives[replacement])
            for offset, (field, stock, replacement) in PRIVATE_BINDINGS.items()
        }
        profile = {
            "start": DONOR_START,
            "pure_select": False,
            "geometry_clip": VISIBILITY_CLIP,
            "private_fields": fields,
            "literal_records": list(LITERAL_RECORDS),
            "text_animation_values": {
                offset: {stock: alternatives[replacement] for stock, replacement in labels.items()}
                for offset, labels in TEXT_ANIMATIONS.items()
            },
            "word_writes": {
                DONOR_START: [(24, DONOR_PARENT_ID, PARENT_ID, "move_display_row")],
                DONOR_BASE: [(36, 0x43CA8000, struct.unpack(">I", struct.pack(">f", y))[0],
                              "display_row_y")],
                VISIBILITY_CLIP: [(54, 0, 1, "visible_in_still"),
                                  (74, 0, 1, "visible_in_still_like")],
            },
        }
        mapping = remapper_module.allocate_ids(list(namespace), donor_ids)
        remapper = remapper_module.Remapper(pool, mapping, namespace, schemas, profile)
        for record in donor_records:
            transformed = bytearray(remapper.transform(record))
            if record.offset == DONOR_START:
                struct.pack_into(">I", transformed, 28, pool.intern(row))
            if record.offset == VISIBILITY_CLIP:
                if u32(transformed, 12) != 1 or u32(transformed, 24) != 2:
                    raise ValueError("unexpected Tools row mode clip")
                transformed.extend(pack_words(3, 1, 0, pool.intern("position"), 1))
                for frame, mode_y in ((0, y), (66, y + 81), (133, y + 81)):
                    transformed.extend(struct.pack(">BBIf", 0, 0, frame, mode_y))
                struct.pack_into(">I", transformed, 4, len(transformed))
                struct.pack_into(">I", transformed, 12, 2)
            clones.append(bytes(transformed))
            clip_budgets.append(SimpleNamespace(offset=record.offset, tag=record.tag,
                                                data=bytes(transformed)))
        if remapper.unresolved:
            raise ValueError(f"donor contains unresolved typed payloads: {remapper.unresolved[:3]}")
        roots[row] = mapping[ROOT_ID]
        clip_ids[row] = 2
        cloned_records.extend(donor_records)
        namespace.update(mapping.values())

    if with_tap:
        row, y, variable, title, choices = ("FPL_TapZoom", TOOLS_ROW_Y["zoom"],
                                            "MV_FPL_TapZoom", "Tap to Zoom", ("Off", "On"))
        tap_fields = {address: (40 if i < 2 else 36, "MV_DSPMODFIX_AudioMeter", variable)
                      for i, address in enumerate(TAP_VARIABLE_FIELDS)}
        tap_fields.update({0x2B75FD8: (32, "0081", "On"), 0x2B76F7A: (32, "0081", "On"),
                           0x2B7739A: (32, "1211", title)})
        tap_profile = {
            "start": TAP_DONOR_START, "pure_select": False, "geometry_clip": TAP_VISIBILITY,
            "private_fields": tap_fields, "literal_records": list(tap_fields)[-3:],
            "word_writes": {
                TAP_BASE: [(36, 0x43A20000, struct.unpack(">I", struct.pack(">f", y))[0], "display_row_y")],
                TAP_VISIBILITY: [(54, 0, 1, "visible_in_still"), (74, 0, 1, "visible_in_still_like")],
            },
        }
        mapping = remapper_module.allocate_ids(list(namespace), tap_ids)
        remapper = remapper_module.Remapper(pool, mapping, namespace, schemas, tap_profile)
        for record in tap_records:
            transformed = bytearray(remapper.transform(record))
            if record.offset == TAP_DONOR_START:
                struct.pack_into(">I", transformed, 28, pool.intern(row))
            if record.offset == TAP_VISIBILITY:
                if u32(transformed, 12) != 1 or u32(transformed, 24) != 1:
                    raise ValueError("Unexpected binary toggle mode clip")
                transformed.extend(pack_words(3, 1, 0, pool.intern("position"), 1))
                for frame, mode_y in ((0, y), (66, y + 81), (133, y + 81)):
                    transformed.extend(struct.pack(">BBIf", 0, 0, frame, mode_y))
                struct.pack_into(">I", transformed, 4, len(transformed))
                struct.pack_into(">I", transformed, 12, 2)
            if record.offset in TAP_OFF_TEXT:
                if len(transformed) != 48 or u32(transformed, 28) != 0x40000000:
                    raise ValueError("Unexpected native empty text component")
                transformed[32:32] = pack_words(pool.intern("Off")) + bytes(1)
                struct.pack_into(">I", transformed, 4, len(transformed))
                struct.pack_into(">I", transformed, 28, 0x40000001)
            clones.append(bytes(transformed))
            clip_budgets.append(SimpleNamespace(offset=record.offset, tag=record.tag, data=bytes(transformed)))
        if remapper.unresolved:
            raise ValueError(f"Toggle donor contains unresolved typed payloads: {remapper.unresolved[:3]}")
        profiles.append((row, y, variable, title, choices))
        roots[row] = mapping[TAP_DONOR_ROOT]
        clip_ids[row] = 1
        cloned_records.extend(tap_records)

    donor_groups, donor_clip_properties, donor_property_keys = parse_clip_budgets(clip_budgets, pool.resolve)
    nrows = len(profiles)
    header_record = page_records[0]
    header = parse_header(header_record.data, pool.resolve)
    mode_records = [r for r in page_records if r.offset == MODE_GROUP]
    if len(mode_records) != 1 or mode_records[0].tag != 0x1000B:
        raise ValueError("pinned STILL_CINE mode group is missing")
    mode_group_data = bytearray(mode_records[0].data)
    if pool.resolve(u32(mode_group_data, 20)) != "STILL_CINE":
        raise ValueError("mode group identity mismatch")
    group_index = sum(r.tag == 0x1000B for r in page_records[:page_records.index(mode_records[0])])
    state_count, transition_count, clip_count = (u32(mode_group_data, i) for i in (8, 12, 16))
    clips_at = 28 + 21 * state_count
    clip_pairs = [struct.unpack_from(">II", mode_group_data, clips_at + 8 * i)
                  for i in range(clip_count)]
    if transition_count != 0 or (ROOT_ID, 2) not in clip_pairs:
        raise ValueError("mode group donor reference differs from pinned evidence")
    if header["groups"][group_index] != (state_count, transition_count, clip_count):
        raise ValueError("mode group allocation entry does not match the resource")

    first_row = profiles[0][0]
    new_root = roots[first_row]
    new_mode_group = bytearray(mode_group_data)
    new_mode_group[clips_at + 8 * clip_count:clips_at + 8 * clip_count] = b"".join(
        pack_words(root, clip_ids[row]) for row, root in roots.items())
    struct.pack_into(">I", new_mode_group, 16, clip_count + nrows)
    struct.pack_into(">I", new_mode_group, 4, len(new_mode_group))

    new_page_header = extend_header(header_record.data, header, cloned_records,
        donor_groups, donor_clip_properties, donor_property_keys,
        group_index, nrows)
    replaced = {header_record.offset: new_page_header, MODE_GROUP: bytes(new_mode_group)}
    parent_record = next(r for r in page_records if r.tag == 0x10003 and
                         u32(r.data, 20) == PARENT_ID)
    if u32(parent_record.data, 16) != 5 or pool.resolve(u32(parent_record.data, 28)) != "3":
        raise ValueError("stock Tools tab identity or row count differs")
    anchor = next(r for r in page_records if r.offset == TOOLS_END)
    if anchor.tag != 0x10003 or u32(anchor.data, 20) != 37:
        raise ValueError("stock Tools tab end differs")
    new_parent = bytearray(parent_record.data)
    struct.pack_into(">I", new_parent, 16, 5 + nrows)
    replaced[parent_record.offset] = bytes(new_parent)

    parts = []
    for record in page_records:
        if record.offset == TOOLS_END:
            parts.extend(clones)
        parts.append(replaced.get(record.offset, record.data))
    candidate_page = b"".join(parts)
    candidate_pool = bytes(pool.data)

    # Reparse the result and verify the new object, parent, and mode connection.
    parsed_page = list(parse_records(candidate_page, 0))
    parsed_objects = {}
    for record in parsed_page:
        if record.tag == 0x10003:
            object_id = u32(record.data, 20)
            if object_id in parsed_objects:
                raise ValueError(f"duplicate object ID {object_id}")
            parsed_objects[object_id] = {"parent": u32(record.data, 24),
                                         "child_count": u32(record.data, 16)}
    if len(parsed_objects) != len(objects) + sum(r.tag == 0x10003 for r in cloned_records):
        raise ValueError("candidate object count differs from updated header")
    if parsed_objects[PARENT_ID]["child_count"] != 5 + nrows or any(
            parsed_objects[root]["parent"] != PARENT_ID for root in roots.values()):
        raise ValueError("candidate display rows are not connected to Tools")
    for row, y, *_ in profiles:
        clip = next(r.data for r in parsed_page if r.tag == 0x1000A and
                    u32(r.data, 20) == roots[row] and u32(r.data, 24) == clip_ids[row])
        position_track = 28 + 20 + 3 * 10
        count, kind, component, axis_name, axis = struct.unpack_from(
            ">5I", clip, position_track)
        if (count, kind, component, pool.resolve(axis_name), axis) != (
                3, 1, 0, "position", 1):
            raise ValueError("unexpected display row position track")
        positions = [struct.unpack_from(">If", clip, position_track + 22 + 10*i)
                     for i in range(count)]
        if positions != [(0, y), (66, y + 81), (133, y + 81)]:
            raise ValueError("display row positions differ from the mode layout")
    mode = next(r for r in parsed_page if r.tag == 0x1000B and
                pool.resolve(u32(r.data, 20)) == "STILL_CINE")
    nclips = u32(mode.data, 16)
    tail = [struct.unpack_from(">II", mode.data, 28 + 21 * u32(mode.data, 8) + 8 * i)
            for i in range(nclips - nrows, nclips)]
    if tail != [(root, clip_ids[row]) for row, root in roots.items()]:
        raise ValueError("a candidate display row is absent from the mode group")
    if u32(parsed_page[0].data, 8) != len(parsed_objects):
        raise ValueError("candidate allocation header object count mismatch")

    manifest = {
        "status": "OFFLINE_MENU_PAGE_CANDIDATE_NOT_DEPLOYABLE",
        "deployable": False,
        "camera_tested": False,
        "camera_accessed": False,
        "source": {"main_sha256": MAIN_SHA256, "page_sha256": PAGE_SHA256,
                   "donor_sha256": DONOR_SHA256},
        "upstream_dependency": {"project": "fpSup", "path": "fpSup/lossless/menu/build_menu_candidate.py",
                                "sha256": FPSUP_BUILDER_SHA256, "license": "GPL-3.0"},
        "candidate": {"page_length": len(candidate_page),
                      "page_sha256": sha256(candidate_page).hexdigest(),
                      "string_pool_length": len(candidate_pool),
                      "color_label_reserved": reserve_color_label,
                      "shared_pool_reserve_bytes": SHARED_POOL_RESERVE_BYTES if shared_pool else 0,
                      "string_pool_sha256": sha256(candidate_pool).hexdigest(),
                      "new_root_id": new_root, "parent_id": PARENT_ID,
                      "mode_group": "STILL_CINE", "visible_clip": 2,
                      "row_label": first_row, "initial_value": "Off",
                      "rows": {row: {"root_id": roots[row], "parent_id": PARENT_ID,
                                     "row_y_still": y, "row_y_cine": y + 81,
                                     "variable": variable, "labels": choices}
                               for row, y, variable, _, choices in profiles}},
        "structural_checks": {"typed_bindings_redirected": 5 * (nrows - with_tap) + 4 * with_tap,
                              "literal_labels_set": 6 * (nrows - with_tap) + 5 * with_tap,
                              "stock_string_pool_prefix_preserved": candidate_pool[:POOL_BYTES] == pool_data,
                              "unique_object_ids": len(parsed_objects) == len(objects) + sum(r.tag == 0x10003 for r in cloned_records),
                              "parent_and_mode_group_updated": True,
                              "typed_property_payloads_fully_decoded": not remapper.unresolved},
        "remaining_gates": ["private menu variable registration", "GUI selection delivery to resident",
                             "resource load/unload adapter", "camera menu rendering and selection test"],
    }
    return candidate_page, candidate_pool, manifest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("main", type=Path, help="verified fp L 3.02 MAIN image")
    parser.add_argument("fpsup_root", type=Path, help="local fpSup checkout with the pinned menu remapper")
    parser.add_argument("output", type=Path, help="new output directory")
    parser.add_argument("--with-flip", action="store_true", help="Add an offline Screen Flip row to Tools")
    parser.add_argument("--reserve-color-label", action="store_true",
                        help="Reserve the native COLOR label in the shared string pool")
    parser.add_argument("--with-tap", action="store_true", help="Add Tap to Zoom to Tools")
    parser.add_argument("--without-desqueeze", action="store_true", help="Omit Desqueeze from Tools")
    parser.add_argument("--shared-pool", action="store_true",
                        help="Reserve space to preserve any existing LUT string suffix")
    parser.add_argument("--photo-pool", action="store_true", help="Keep shared HDR string offsets")
    args = parser.parse_args()
    try:
        if args.output.exists():
            raise ValueError("output already exists; choose a new directory")
        page, pool, manifest = build(args.main.read_bytes(), args.fpsup_root,
                                     args.with_flip, args.reserve_color_label, args.with_tap,
                                     not args.without_desqueeze, shared_pool=args.shared_pool, photo_pool=args.photo_pool)
        if args.photo_pool:
            from menu_variants import encode
            selected = args.with_flip | ((not args.without_desqueeze) << 1) | (args.with_tap << 2)
            variants = {selected: page}
            main_data = args.main.read_bytes()
            for mask in range(8):
                if mask == selected or mask & ~selected:
                    continue
                variant, strings, _ = build(main_data, args.fpsup_root, with_flip=bool(mask & 1),
                    with_desqueeze=bool(mask & 2), with_tap=bool(mask & 4), shared_pool=True, photo_pool=True)
                if strings != pool:
                    raise ValueError("Tools subset changed shared string offsets")
                variants[mask] = variant
            edits = encode(page, variants)
            manifest["candidate"]["variants_sha256"] = sha256(edits).hexdigest()
        args.output.mkdir(parents=True)
        if args.photo_pool:
            (args.output / "tools-variants.bin").write_bytes(edits)
        (args.output / "tools-page.resource").write_bytes(page)
        (args.output / "ui-strings.resource").write_bytes(pool)
        (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    except (OSError, ValueError, struct.error, ImportError, StopIteration) as exc:
        parser.exit(1, f"Cannot build offline display menu candidate: {exc}\n")
    print(json.dumps({"status": manifest["status"], "output": str(args.output),
                      "page_sha256": manifest["candidate"]["page_sha256"],
                      "remaining_gates": len(manifest["remaining_gates"])}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
