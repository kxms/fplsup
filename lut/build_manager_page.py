#!/usr/bin/env python3
"""Rebuild fpSup's LUT manager using the verified fp L menu donors."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import sys
import struct
import subprocess
import tempfile
from unittest.mock import patch

from import_jft import fnv1a
from prepare_upstream_runtime import PinnedSources, REFERENCE_REVISIONS
from verify_fpsup_isp import (FIRMWARE_SHA256, FP_HASH, MAIN_BASE, MANAGER_RESOURCES, MANAGER_UI_DATA,
                             verify_manager_descriptors, verify_manager_resources)


def validate_resource(data):
    """Validate the offsets consumed by fpSup fpsup_ui.c before publication."""
    if not 68 <= len(data) <= 0x1000000:
        raise ValueError("Invalid FT4S size")
    (magic, pack, pack_size, strings, n_strings, n_refs, refs, n_vars,
     variables, logo, logo_size, texts, n_texts, machine, size) = struct.unpack_from("<13I12sI", data)
    if magic != 0x53345446 or size != len(data) or not machine.split(b"\0", 1)[0] or b"\0" not in machine:
        raise ValueError("Invalid FT4S header")

    def span(at, count, stride, limit):
        if at & 3 or not 68 <= at <= limit or count > (limit - at) // stride:
            raise ValueError("FT4S table is outside its section")

    span(pack, pack_size, 1, size)
    if pack_size < 4:
        raise ValueError("Empty FT4S page pack")
    for at, count, stride in ((strings, n_strings, 4), (refs, n_refs, 8),
                               (variables, n_vars, 12), (texts, n_texts, 4)):
        span(at, count, stride, pack)
    if logo_size:
        span(logo, logo_size, 1, pack)
    elif logo:
        raise ValueError("FT4S logo offset has no data")
    string_limit = logo if logo_size else pack

    def string(at):
        if at < 68 or data.find(b"\0", at, string_limit) < 0:
            raise ValueError("Invalid FT4S string")

    for table, count in ((strings, n_strings), (texts, n_texts)):
        for index in range(count):
            string(struct.unpack_from("<I", data, table + 4 * index)[0])
    for index in range(n_refs):
        at, key = struct.unpack_from("<2I", data, refs + 8 * index)
        if at > pack_size - 4 or key >= n_strings:
            raise ValueError("Invalid FT4S page string reference")
    for index in range(n_vars):
        kind, name, value = struct.unpack_from("<3I", data, variables + 12 * index)
        if kind not in (0, 2):
            raise ValueError("Unsupported FT4S variable type")
        string(name)
        if kind == 2:
            string(value)


def stock_index(image, nbu, *, fp_l=False):
    """Decode the stock string pool and set table for the upstream page builder."""
    address = next((port if fp_l else fp) for name, fp, port in MANAGER_UI_DATA if name == "nbu_base")
    start = address - MAIN_BASE
    version, records = nbu.split_container(image[start:])
    if version != 0x01090000 or [r.tag for r in records] != [1, 0x10001, nbu.TERMINATOR]:
        raise ValueError("Unexpected stock NBU index format")
    pool, index, end = records
    if end.body or len(index.body) < 8:
        raise ValueError("Invalid NBU index bounds")
    _, count = index.words(2)
    row_size = 32
    if not count or len(index.body) != 8 + count * row_size:
        raise ValueError("Invalid NBU index count")
    rows = []
    for i in range(count):
        digest, offset, _, page = index.words(4, at=8 + i * row_size)
        name = nbu.string_at(pool.body, offset)
        if (not name or fnv1a(name.encode("ascii")) != digest or
                not end.offset + end.size <= page <= len(image) - start - 8):
            raise ValueError(f"Invalid NBU index row {i}")
        rows.append({"name": name, "address": address + page})
    rows.sort(key=lambda r: r["address"])
    for name, source, port, length in MANAGER_RESOURCES[:2]:
        offset = port if fp_l else source
        position = next(i for i, row in enumerate(rows) if row["name"] == name)
        if (rows[position]["address"] != MAIN_BASE + offset or position + 1 >= len(rows) or
                rows[position + 1]["address"] != MAIN_BASE + offset + length):
            raise ValueError(f"NBU index disagrees with the verified {name} donor")
    return image, MAIN_BASE, rows, (address + pool.offset + 8, len(pool.body))


def build(checkout, firmware):
    # Use MAIN for the donor and descriptor comparison. The upstream resource
    # parser separately reads segment 0 to resolve the stock English strings.
    if sha256(firmware).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("Expected the supported Sigma fp L 3.02 MAIN image")
    source = (checkout / "out/MAIN_c0000000.bin").read_bytes()
    if sha256(source).hexdigest() != FP_HASH:
        raise ValueError("Expected the supported Sigma fp 5.02 MAIN image in the fpSup checkout")
    verify_manager_resources(source, firmware)
    verify_manager_descriptors(source, firmware)
    upstream = str(checkout / "fpSup/lut")
    sys.path.insert(0, upstream)
    try:
        import color_ui
        import ft6_page
        import sl_b25_page
    finally:
        sys.path.remove(upstream)

    originals = {name: firmware[offset:offset + count]
                 for name, _, offset, count in MANAGER_RESOURCES}
    pool = originals.pop("string_pool")
    index = stock_index(source, ft6_page.N)
    donor_set = ft6_page.SL.set_bytes
    with patch.object(ft6_page.N, "load_sets", lambda: index):
        schema = sl_b25_page.load_schemas(source)
        baseline, _ = color_ui.data_file()
        with (patch.object(ft6_page, "stock_pool", lambda: (firmware, sl_b25_page.Pool(pool))),
              patch.object(ft6_page.SL, "set_bytes",
                           lambda name: originals[name] if name in originals else donor_set(name)),
              patch.object(sl_b25_page, "load_schemas", lambda _image: schema)):
            candidate, layout = color_ui.data_file()
    if candidate != baseline or not candidate.startswith(b"FT4S"):
        raise ValueError("The fp L resource build diverged from the upstream manager")
    validate_resource(candidate)
    return candidate, layout


def stage_manager(checkout, destination, version):
    """Stage the upstream page generators and their shared build inputs."""
    from build_fpl_upstream_loader import ARCHIVE_ASSETS, ARCHIVE_EXTRA_FILES, ARCHIVE_PYTHON_FILES

    upstream = PinnedSources(checkout, REFERENCE_REVISIONS[version])
    names = ("color_ui.py", "manager_page.py", "settings_y51.py", "settings_page.py",
             "cinemadng.py", "color.py")
    if version == "0.1.10test":
        names += ("fp_range.py",)
    paths = {f"fpSup/lut/{name}" for name in names}
    paths |= ARCHIVE_ASSETS | ARCHIVE_EXTRA_FILES | ARCHIVE_PYTHON_FILES
    for name in sorted(paths):
        path = destination / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(upstream.read(name))


def build_pinned(checkout, fp_l_main, output, version, *, fp_main=None, fp_seg0=None):
    """Run the pinned upstream generator in a fresh Python import context."""
    fp_main = fp_main or checkout / "out/MAIN_c0000000.bin"
    fp_seg0 = fp_seg0 or checkout / "out/seg0_c0000000.bin"
    for path in (fp_l_main, fp_main, fp_seg0):
        if not path.is_file():
            raise FileNotFoundError(f"Required stock firmware input is missing: {path}")
    with tempfile.TemporaryDirectory(prefix="fpl-lut-manager-") as directory:
        root = Path(directory)
        stage_manager(checkout, root, version)
        for name, source in (("seg0_c0000000.bin", fp_seg0), ("MAIN_c0000000.bin", fp_main)):
            path = root / "out" / name
            path.parent.mkdir(exist_ok=True)
            path.symlink_to(source.resolve())
        subprocess.run(
            [sys.executable, "-c", """
from pathlib import Path
import sys
from build_manager_page import build
data, layout = build(Path(sys.argv[1]), Path(sys.argv[2]).read_bytes())
with Path(sys.argv[3]).open("xb") as result:
    result.write(data)
print(f"Built {len(data)} bytes with {len(layout['pages'])} pages for offline use")
""", str(root), str(fp_l_main), str(output)],
            env={**os.environ, "PYTHONPATH": str(Path(__file__).resolve().parent)},
            cwd=root, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fpsup_checkout", type=Path, help="Pinned upstream source with its resource inputs")
    parser.add_argument("fp_l_main", type=Path, help="Stock fp L 3.02 MAIN image")
    parser.add_argument("output", type=Path, help="New FT4S output path")
    parser.add_argument("--reference-version", choices=REFERENCE_REVISIONS, default="0.1.0test")
    parser.add_argument("--fp-main", type=Path, help="Explicit stock fp 5.02 MAIN path")
    parser.add_argument("--fp-seg0", type=Path, help="Explicit fp 5.02 English resource segment path")
    args = parser.parse_args()
    try:
        if args.output.exists():
            raise ValueError("Choose a new output path")
        build_pinned(args.fpsup_checkout.resolve(), args.fp_l_main.resolve(), args.output.resolve(),
                     args.reference_version, fp_main=args.fp_main, fp_seg0=args.fp_seg0)
    except (ImportError, OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build the LUT manager resource: {exc}\n")
    print(f"SHA-256 {sha256(args.output.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    main()
