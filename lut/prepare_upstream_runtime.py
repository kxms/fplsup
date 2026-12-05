#!/usr/bin/env python3
"""Compile the complete pinned fp LUT runtime and inventory its port boundary.

The object is an offline fp 5.02 reference, NOT an fp L camera module.
No algorithms, firmware addresses or loader service layouts are rewritten.
"""

import argparse
from collections import defaultdict
from hashlib import sha1, sha256
import json
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import sys

from import_jft import JFIT_REFERENCES, UPSTREAM

ENTRY = "fpSup/lut/native/lut4.c"
INCLUDES = ("fpSup/lut/native", "fpSup/loader-v4", "fpSup/fpsup-ui", "fpSup/colshare")
REFERENCE_REVISIONS = {
    "0.1.0test": UPSTREAM,
    "0.1.10test": JFIT_REFERENCES[8],
}


def git(checkout, *args):
    return subprocess.check_output(["git", "-C", str(checkout), *args])


class PinnedSources:
    """Read a pinned Git tree or a verified source snapshot."""

    def __init__(self, root, revision):
        self.root = root.resolve()
        self.revision = revision
        self.files = None
        manifest = self.root / "source-manifest.json"
        if manifest.is_symlink():
            raise ValueError("Source manifest cannot be a symlink")
        if manifest.is_file():
            receipt = json.loads(manifest.read_bytes())
            files = receipt.get("files")
            if receipt.get("commit") != revision or not isinstance(files, dict) or not files:
                raise ValueError("Source snapshot does not match the requested upstream commit")
            self.files = files

    def paths(self):
        if self.files is not None:
            return set(self.files)
        names = git(self.root, "ls-tree", "-r", "--name-only", "-z", self.revision)
        return set(names.decode().rstrip("\0").split("\0"))

    def read(self, name):
        relative = PurePosixPath(name)
        if (not relative.parts or relative.is_absolute() or ".." in relative.parts or
                relative.as_posix() != name or "\\" in name):
            raise ValueError(f"Invalid upstream source path: {name}")
        if self.files is None:
            return git(self.root, "show", f"{self.revision}:{name}")
        if name not in self.files:
            raise ValueError(f"Source is absent from the snapshot: {name}")
        path = self.root
        for part in relative.parts:
            path = path / part
            if path.is_symlink():
                raise ValueError(f"Source path cannot be a symlink: {name}")
        if not path.is_file():
            raise ValueError(f"Snapshot source is not a regular file: {name}")
        record = self.files[name]
        data = path.read_bytes()
        blob = sha1(f"blob {len(data)}\0".encode() + data).hexdigest()
        if (len(data) != record["bytes"] or sha256(data).hexdigest() != record["sha256"] or
                blob != record["git_blob"]):
            raise ValueError(f"Snapshot source differs from its recorded hashes: {name}")
        return data


def sources(checkout, revision=UPSTREAM):
    """Resolve quoted includes using the pinned sources."""
    upstream = PinnedSources(checkout, revision)
    tracked = upstream.paths()
    result = {}

    def visit(path):
        if path in result:
            return
        data = upstream.read(path)
        result[path] = data
        for name in re.findall(rb'^\s*#include\s+"([^"\n]+)"', data, re.M):
            name = name.decode("ascii")
            candidates = [str(PurePosixPath(path).parent / name)]
            candidates += [str(PurePosixPath(root) / name) for root in INCLUDES]
            found = next((candidate for candidate in candidates if candidate in tracked), None)
            if found is None:
                raise ValueError(f"Unresolved upstream include {name} in {path}")
            visit(found)

    visit(ENTRY)
    return result


def inventory(files):
    refs, services = defaultdict(list), defaultdict(set)
    for path, data in sorted(files.items()):
        # Preserve line numbers while excluding comments. Values are candidates,
        # not proof that a constant is a firmware address or reachable at runtime.
        text = re.sub(r'/\*.*?\*/|//[^\n]*',
                      lambda match: "\n" * match[0].count("\n"),
                      data.decode(), flags=re.S)
        for number, line in enumerate(text.splitlines(), 1):
            for value in sorted(set(re.findall(r'\b0[xX][cC][0-9a-fA-F]{7}(?![0-9a-fA-F])', line))):
                refs[f"0x{int(value, 16):08x}"].append({"file": path, "line": number})
            for name in re.findall(r'\bsvc\s*->\s*([A-Za-z_]\w*)', line):
                services[name].add(path)
    return {"firmware_constant_candidates": dict(sorted(refs.items())),
            "loader_services": {key: sorted(value) for key, value in sorted(services.items())},
            "inventory_limits": "Lexical source inventory, including inactive branches; constants may be masks. "
                                "No fp L mapping, reachability or ABI compatibility is established."}


def service_contract(stage, output, members):
    """Ask the target compiler for both layouts; do not copy host offsets."""
    current = Path(__file__).resolve().parents[1] / "usb/resident/fpl-device-hdr/loader_api.h"
    names = sorted(members)
    if not all(re.fullmatch(r'[A-Za-z_]\w*', name) for name in names):
        raise ValueError("Invalid service member name")
    fields = ",\n".join(f"offsetof(struct sl_svc, {name}), sizeof(((struct sl_svc *)0)->{name})"
                           for name in names)
    source = output / "service-contract.c"
    source.write_text('#include <stddef.h>\n#include <stdint.h>\n' +
                      f'#include "{(stage / "fpSup/loader-v4/sloader4.h").resolve()}"\n' +
                      f'#include "{current}"\n' +
                      'const uint32_t service_layout[] = {sizeof(struct sl_svc), SL4_SVC_VERSION,\n' +
                      fields + '};\nconst uint32_t current_layout[] = {sizeof(FplLoaderApi)};\n')
    obj = output / "service-contract.o"
    subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                    "-mfloat-abi=soft", "-mfpu=none", "-Os", "-ffreestanding",
                    "-c", str(source), "-o", str(obj)], check=True)
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "display"))
    try:
        from arm_link import link
        image, metadata = link([obj])
    finally:
        sys.path.pop(0)
    values = struct.unpack_from("<" + "I" * (2 + 2 * len(names)), image,
                                metadata["exports"]["service_layout"])
    size, = struct.unpack_from("<I", image, metadata["exports"]["current_layout"])
    return {"upstream_service_bytes": values[0], "upstream_service_version": values[1],
            "current_loader_api_bytes": size, "adapter_required": True,
            "required_members": {name: {"offset": values[2 + 2 * i], "bytes": values[3 + 2 * i]}
                                 for i, name in enumerate(names)},
            "current_header_sha256": sha256(current.read_bytes()).hexdigest(),
            "limits": "Target-compiler layout only; no service implementation or runtime compatibility claim."}


def build(checkout, output, fp=None, fpl=None, data=None, *, version="0.1.0test",
          still_offline=False, native_controls=False, per_lut_adjustments=False,
          per_lut_trace=False, independent_mode=False):
    if output.exists():
        raise ValueError("Choose a new output directory")
    revision = REFERENCE_REVISIONS[version]
    latest = version == "0.1.10test"
    files = sources(checkout, revision)
    original_files = files
    changes = []
    gain_references = []
    if (fp is None) != (fpl is None):
        raise ValueError("Supply both stock MAIN images for verified partial adaptation")
    if data is not None and fp is None:
        raise ValueError("DATA verification requires both stock MAIN images")
    if still_offline and (not latest or fp is None):
        raise ValueError("The still-only offline build requires LUT 0.1.10test and both stock MAIN images")
    per_lut_adjustments = per_lut_adjustments or independent_mode
    native_controls = native_controls or per_lut_adjustments
    if per_lut_trace and not per_lut_adjustments:
        raise ValueError("Adjustment tracing requires the per-LUT profile")
    if native_controls and (not latest or fp is None or data is None):
        raise ValueError("The native-controls profile requires LUT 0.1.10test and both MAIN images plus fp L DATA")
    if fp is not None:
        from upstream_runtime_bindings import verified_bindings, apply_bindings
        bindings = verified_bindings(fp, fpl, data, lut_0110=latest)
        files, changes = apply_bindings(files, bindings)
    if latest:
        from upstream_runtime_bindings import (GAIN_SOURCE, apply_verified_gain_assembly,
                                               exclude_movie_gain_assembly, gain_assembly_sources)
        if still_offline:
            files[GAIN_SOURCE], gain_references = exclude_movie_gain_assembly(files[GAIN_SOURCE])
        elif fp is None:
            gain_references = gain_assembly_sources(files[GAIN_SOURCE])
        else:
            files[GAIN_SOURCE], gain_references = apply_verified_gain_assembly(files[GAIN_SOURCE], bindings)
    if native_controls:
        from native_controls_profile import PROFILE, adapt_runtime, native_headers, verify_native_catalogue
        verify_native_catalogue(fpl, data)
        files[GAIN_SOURCE] = adapt_runtime(files[GAIN_SOURCE])
        for name, content in native_headers().items():
            files[str(PurePosixPath(GAIN_SOURCE).with_name(name))] = content
        if per_lut_adjustments:
            from per_lut_profile import PROFILE, adapt_per_lut, verify_adjustment_scales
            verify_adjustment_scales(fpl)
            adapt_per_lut(files)
            if per_lut_trace:
                PROFILE = "native-controls-per-lut-diagnostic"
        if independent_mode:
            from independent_mode_profile import PROFILE, adapt_independent_runtime, verify_independent_mode
            verify_independent_mode(fpl, data)
            adapt_independent_runtime(files)
    prefix = "fp-l-partial-offline" if fp is not None else "upstream-fp502-reference"
    output.mkdir(parents=True)
    stage = output / "source"
    for path, content in files.items():
        target = stage / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    obj = output / (prefix + ".o")
    command = ["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-mthumb",
               "-mfloat-abi=softfp", "-mfpu=vfpv3-d16", "-fno-math-errno", "-mno-movt",
               "-O2", "-mstackrealign", "-fno-jump-tables", "-fropi", "-fno-addrsig",
               "-ffreestanding", "-fno-builtin", "-std=c11"]
    if still_offline:
        # fpSup's own mode for omitting the CinemaDNG gain rule.
        command.append("-DLUT_BISECT=4")
    if per_lut_trace:
        command.append("-DFPL_PER_LUT_TRACE")
    for root in INCLUDES:
        command += ["-I", str(stage / root)]
    command += ["-c", str(stage / ENTRY), "-o", str(obj)]
    subprocess.run(command, check=True)
    # Reuse the project's existing integer-only EABI helpers. Keep these
    # separate from the unchanged upstream source and its VFP conversion code.
    helper = Path(__file__).resolve().parents[1] / "display/memory.c"
    helper_obj = output / "memory.o"
    subprocess.run(["clang", "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                    "-mfloat-abi=soft", "-mfpu=none", "-Os", "-ffreestanding",
                    "-fno-builtin", "-c", str(helper), "-o", str(helper_obj)], check=True)
    sys.path.insert(0, str(helper.parent))
    try:
        from arm_link import link, read_object
        image, metadata = link([obj, helper_obj], relocations=True)
        parsed = read_object(obj)
    finally:
        sys.path.pop(0)
    if "sup_entry" not in metadata["exports"]:
        raise ValueError("The complete runtime entry is missing")
    modes = {}
    for symbols in parsed["symbols"].values():
        for name, value, info, owner in symbols:
            if name in ("sup_entry", "conv_task") and owner:
                if info & 15 != 2 or not value & 1:
                    raise ValueError("Upstream C entry must remain Thumb: " + name)
                modes[name] = {"mode": "Thumb", "section": parsed["names"][owner],
                               "section_offset": value & ~1}
    if set(modes) != {"sup_entry", "conv_task"} or not metadata["exports"]["sup_entry"] & 1:
        raise ValueError("Missing Thumb entry or conversion worker")
    if still_offline:
        gain_symbols = {"lvb_gs_stub", "lvb_dg_stub", "lvb_gain_install"}
        if any(name in gain_symbols for symbols in parsed["symbols"].values()
               for name, *_ in symbols):
            raise ValueError("Still-only build still contains a CinemaDNG gain entry")
    (output / (prefix + ".bin")).write_bytes(image)
    (output / "link.json").write_text(json.dumps(metadata, indent=2) + "\n")
    receipt = {"upstream_commit": revision, "upstream_lut_version": version, "target": prefix,
               "fp_l_ready": False,
               "source_changes": [change for change in changes if change["source"] != change["target"]],
               "binding_occurrences": changes,
               "source_sha256": {path: sha256(data).hexdigest() for path, data in sorted(original_files.items())},
               "built_source_sha256": {path: sha256(data).hexdigest() for path, data in sorted(files.items())},
               "object_bytes": obj.stat().st_size, "object_sha256": sha256(obj.read_bytes()).hexdigest(),
               "linked_bytes": len(image), "linked_sha256": sha256(image).hexdigest(),
               "entry_offset": metadata["exports"]["sup_entry"],
               "instruction_modes": modes,
               "compiler": subprocess.check_output(["clang", "--version"]).decode().splitlines()[0],
               "compile_flags": command[1:command.index("-I")],
               "local_support": {"display/memory.c": sha256(helper.read_bytes()).hexdigest()},
               "unresolved_symbols": [],
               "firmware_sha256": {key: sha256(value).hexdigest() for key, value in
                                   (("fp_main", fp), ("fp_l_main", fpl), ("fp_l_data", data))
                                   if value is not None},
               "remaining_requirements": [
                   "Resolve remaining firmware references with evidence",
                   "Verify embedded stock instruction words and firmware structure offsets",
                   "Connect the Loader v4 service ABI and permanent resource ownership",
                   "Integrate native manager resources and GUI events",
                   "Replay complete runtime and perform camera acceptance",
               ],
               **inventory(original_files)}
    mapped = {change["source"] for change in changes}
    if native_controls:
        receipt["color_profile"] = PROFILE
    receipt["unmapped_constant_candidates"] = sorted(set(receipt["firmware_constant_candidates"]) - mapped)
    receipt["verified_constant_candidates"] = len(mapped & set(receipt["firmware_constant_candidates"]))
    receipt["verified_instruction_guard_values"] = len({change["source"] for change in changes
        if change["evidence"].endswith(":stock instruction guard")})
    if latest:
        receipt["cinemadng_gain_rule"] = "disabled" if still_offline else "upstream"
        if still_offline:
            receipt["excluded_gain_assembly_addresses"] = gain_references
        else:
            receipt["mapped_gain_assembly_addresses"] = [entry for entry in gain_references if "target" in entry]
            receipt["unmapped_gain_assembly_addresses"] = [entry for entry in gain_references if "target" not in entry]
    if changes:
        receipt["inventory_limits"] = (
            "Only binding_occurrences have reused firmware evidence; all other constants remain candidates. "
            "The loader service ABI and complete runtime remain unverified. Not a camera package.")
    receipt["loader_contract"] = service_contract(stage, output, receipt["loader_services"])
    (output / "port-boundary.json").write_text(json.dumps(receipt, indent=2) + "\n")
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--fp-main", type=Path)
    parser.add_argument("--fp-l-main", type=Path)
    parser.add_argument("--fp-l-data", type=Path)
    parser.add_argument("--reference-version", choices=REFERENCE_REVISIONS, default="0.1.0test")
    parser.add_argument("--still-offline", action="store_true",
                        help="Use upstream's disabled CinemaDNG gain rule for the offline photo build")
    parser.add_argument("--native-controls", action="store_true",
                        help="Build the experimental non-OFF LUT profile")
    parser.add_argument("--per-lut-adjustments", action="store_true",
                        help="Remember contrast, sharpness and saturation for each LUT")
    parser.add_argument("--per-lut-trace", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--independent-mode", action="store_true",
                        help="Build the experimental dedicated ISP key for offline replay")
    args = parser.parse_args()
    try:
        receipt = build(args.checkout, args.output,
                        args.fp_main.read_bytes() if args.fp_main else None,
                        args.fp_l_main.read_bytes() if args.fp_l_main else None,
                        args.fp_l_data.read_bytes() if args.fp_l_data else None,
                        version=args.reference_version, still_offline=args.still_offline,
                        native_controls=args.native_controls, per_lut_adjustments=args.per_lut_adjustments,
                        per_lut_trace=args.per_lut_trace, independent_mode=args.independent_mode)
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot prepare upstream runtime: {exc}\n")
    print(f"Compiled and linked {len(receipt['source_sha256'])} pinned upstream files; "
          f"{receipt['linked_bytes']} linked bytes; "
          f"{len(receipt['firmware_constant_candidates'])} constant candidates, "
          f"{len(receipt['loader_services'])} loader service members; "
          f"{len(receipt['binding_occurrences'])} verified binding occurrences. Offline only.")


if __name__ == "__main__":
    main()
