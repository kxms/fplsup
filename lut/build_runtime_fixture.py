#!/usr/bin/env python3
"""Build a full LUT library image for offline replay with fpSup's packer."""

import argparse
import ast
from hashlib import sha256
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from build_manager_page import validate_resource
from prepare_upstream_runtime import ENTRY, INCLUDES, PinnedSources, REFERENCE_REVISIONS, UPSTREAM

FIXTURE_LAYOUTS = {
    UPSTREAM: (125, ()),
    REFERENCE_REVISIONS["0.1.10test"]: (131, ("fp_range.py", "jft.py", "native/conv.c")),
}


def verify_manager_contract(runtime, receipt, manager, blob, strings):
    validate_resource(manager)
    variables = struct.unpack_from("<I", manager, 28)[0]
    texts = struct.unpack_from("<I", manager, 48)[0]
    if strings + 44 * 4 > len(blob):
        raise ValueError("Truncated upstream LUT string table")
    path, = struct.unpack_from("<I", blob, strings + 43 * 4)
    if not blob.startswith(b"\\fpSup\\UI\\COLOR.BIN\0", path):
        raise ValueError("Unexpected manager path in the upstream LUT library")
    source = (runtime / "source").resolve()
    for name, expected in receipt["built_source_sha256"].items():
        if sha256((source / name).read_bytes()).hexdigest() != expected:
            raise ValueError(f"Staged runtime source changed: {name}")
    # Compare against the same enum definitions used by color_ui_init.
    translation_unit = (
        f'#include "{ENTRY}"\n'
        f'_Static_assert(MV_COUNT == {variables}, "LUT manager variable count differs");\n'
        f'_Static_assert(T_COUNT == {texts}, "LUT manager text count differs");\n'
    )
    command = ["clang", *receipt["compile_flags"], "-I", str(source)]
    for directory in INCLUDES:
        command.extend(("-I", str(source / directory)))
    subprocess.run([*command, "-fsyntax-only", "-x", "c", "-"],
                   input=translation_unit, text=True, check=True)


def read_runtime(runtime):
    receipt = json.loads((runtime / "port-boundary.json").read_text())
    revision = receipt["upstream_commit"]
    target = receipt["target"]
    if (revision not in FIXTURE_LAYOUTS or
            target not in {"fp-l-partial-offline", "upstream-fp502-reference"} or
            receipt.get("fp_l_ready") is not False):
        raise ValueError("Expected a supported offline runtime receipt")
    code = (runtime / f"{target}.bin").read_bytes()
    metadata = json.loads((runtime / "link.json").read_text())
    entry = metadata["exports"]["sup_entry"]
    # The offline linker has already resolved R_ARM_REL32 between sections
    # within the image. Both addresses move by the same delta on the camera.
    unresolved = [item for item in metadata["relocations"] if not (
        item["type"] == 3 and item["movable"] is True and
        0 <= item["target_offset"] < len(code) and
        0 <= item["offset"] <= len(code) - 4)]
    if (receipt["linked_sha256"] != sha256(code).hexdigest() or
            metadata["bytes"] != len(code) or unresolved or
            entry != receipt["entry_offset"] or not entry & 1 or entry >= len(code)):
        raise ValueError("Expected a matching position-independent Thumb runtime build")
    return receipt, code, entry


def verify_sup_header(blob, identifier):
    if len(blob) < 48:
        raise ValueError("Truncated upstream SUP header")
    fields = struct.unpack_from("<12I", blob)
    magic, header, file_bytes, block_bytes, entry, sup_id, _, svc, flags, dma, dma_bytes, name = fields
    if (magic != 0x34425346 or header != 48 or file_bytes != len(blob) or sup_id != identifier or
            not file_bytes <= block_bytes <= 0x01000000 or not 48 <= (entry & ~1) < file_bytes or
            not entry & 1 or not flags & 1 or svc > 7 or (dma_bytes and dma + dma_bytes > block_bytes) or
            (name and not 48 <= name < file_bytes)):
        raise ValueError("Unexpected upstream SUP header")
    return fields


def verify_fixture(runtime, blob, manager=None, *, runtime_info=None):
    receipt, code, entry = runtime_info if runtime_info is not None else read_runtime(runtime)
    string_count, _ = FIXTURE_LAYOUTS[receipt["upstream_commit"]]
    _, header, _, block_bytes, entry_off, _, _, _, _, dma, dma_bytes, _ = verify_sup_header(blob, 0x3454554c)
    if len(blob) < header + 56:
        raise ValueError("Truncated upstream LUT configuration")
    config = struct.unpack_from("<14I", blob, header)
    if (entry_off != header + 56 + entry or
            blob[header + 56:header + 56 + len(code)] != code or
            config[1] < len(blob) or config[2] != dma or dma_bytes != 8192 or
            not all(0 < config[index] < len(blob) for index in (5, 7, 10, 13)) or
            config[6] != string_count or not dma + dma_bytes <= config[11] < config[12] < block_bytes):
        raise ValueError("Unexpected upstream LUT library layout")
    if manager is not None:
        verify_manager_contract(runtime, receipt, manager, blob, config[5])
    return receipt


def build(checkout, runtime, output, manager=None, cube=None, *, named_cubes=(), saved_library=None):
    if saved_library is not None and not (cube is not None or named_cubes):
        raise ValueError("Supply the .cube files whose settings should be restored")
    receipt, code, entry = read_runtime(runtime)
    revision = receipt["upstream_commit"]
    _, extra_sources = FIXTURE_LAYOUTS[revision]
    upstream = PinnedSources(checkout, revision)

    with tempfile.TemporaryDirectory(prefix="lut-replay-data-") as work:
        root = Path(work)
        lut = root / "fpSup/lut"
        loader = root / "fpSup/loader-v4"
        lut.mkdir(parents=True)
        loader.mkdir()
        for directory, names in (
            (lut, ("build_sup.py", "cinemadng.py", "color.py", "cube.py",
                   "library.py", "cube_metadata.py", "import_ui.py", "checker_q20.bin") + extra_sources),
            (loader, ("names_v4.py",)),
        ):
            for name in names:
                path = directory / name
                relative = path.relative_to(root).as_posix()
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(upstream.read(relative))

        original = upstream.read("fpSup/loader-v4/build_v4.py").decode()
        packer = [ast.get_source_segment(original, node) for node in ast.parse(original).body
                  if isinstance(node, ast.FunctionDef) and node.name in {"_id", "make_sup"}]
        if len(packer) != 2:
            raise ValueError("Missing pinned Loader v4 packer")
        (loader / "build_v4.py").write_text(
            "import struct\n"
            "SL4_MAGIC, SL4_HEADER_LEN, SL_F_CACHED_OK = 0x34425346, 48, 1\n"
            + "\n\n".join(packer)
            + "\n"
        )
        (root / "runtime.blob").write_bytes(code)
        if saved_library is not None:
            (root / "saved-library.bin").write_bytes(saved_library)
        cube_dir = root / "cubes"
        cube_dir.mkdir()
        files = list(named_cubes)
        if cube is not None:
            files.insert(0, ("Replay.cube", cube))
        names = set()
        for name, content in files:
            if (Path(name).name != name or "\\" in name or
                    Path(name).suffix.lower() != ".cube" or name.casefold() in names):
                raise ValueError(f"Invalid or repeated fixture cube name: {name}")
            names.add(name.casefold())
            (cube_dir / name).write_bytes(content)
        subprocess.run(
            [sys.executable, "-c", """
from pathlib import Path
from types import SimpleNamespace
import sys
sys.path.insert(0, 'fpSup/lut')
import build_sup
import library
build_sup.B.compile_unit = lambda *_args: SimpleNamespace(
    code=Path('runtime.blob').read_bytes(), functions={'sup_entry': int(sys.argv[1])})
paths = sorted(Path('cubes').iterdir())
seed = library.import_cubes(library.blank(), paths) if paths else library.blank()
if len(seed['luts']) != len(paths):
    raise ValueError('Fixture cubes must have distinct upstream identities')
saved = Path('saved-library.bin')
collection = library.recover(seed, saved.read_bytes()) if saved.exists() else seed
blob, layout = build_sup.build_sup(collection=collection)
recovered = library.recover(seed, blob)
# Compare the upstream's serialized user layer too. The JSON model may
# omit default 100% strength while a saved catalog always stores it.
catalog = library.binary(recovered)
start = layout['library_offset']
if (library.summary(recovered) != library.summary(collection) or
        blob[start:start + len(catalog)] != catalog):
    raise ValueError('Packaged library settings failed the upstream round trip')
Path('library-replay.blob').write_bytes(blob)
""", str(entry)],
            cwd=root, check=True,
        )
        blob = (root / "library-replay.blob").read_bytes()

    verify_fixture(runtime, blob, manager, runtime_info=(receipt, code, entry))
    with output.open("xb") as file:
        file.write(blob)
    return len(blob)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("output", type=Path, help="New offline replay blob")
    parser.add_argument("--manager", type=Path, help="Validate the generated fp L FT4S resource")
    parser.add_argument("--cube", type=Path, help="Seed the library with this LUT as Replay.cube")
    parser.add_argument("--named-cube", type=Path, action="append", default=[],
                        help="Seed a LUT under its original filename. Repeat for multiple LUTs.")
    parser.add_argument("--saved-library", type=Path,
                        help="Restore settings for the supplied cubes from a copy of the old LUT BIN")
    args = parser.parse_args()
    try:
        size = build(args.checkout, args.runtime, args.output,
                     args.manager.read_bytes() if args.manager else None,
                     args.cube.read_bytes() if args.cube else None,
                     named_cubes=[(path.name, path.read_bytes()) for path in args.named_cube],
                     saved_library=args.saved_library.read_bytes() if args.saved_library else None)
    except subprocess.CalledProcessError:
        parser.exit(1, "Cannot build LUT fixture: upstream packaging or manager validation failed.\n")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Cannot build LUT fixture: {exc}\n")
    print(f"Built {size}-byte offline LUT library fixture with the pinned upstream packer.")
    if args.manager:
        print("The manager path and FT4S counts match the compiled upstream runtime.")
    if args.saved_library:
        print("Recovered settings for the supplied cubes and verified them from a fresh library.")


if __name__ == "__main__":
    main()
