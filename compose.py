#!/usr/bin/env python3
"""Create a deterministic SD-card ZIP from explicitly selected fp L components."""

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import stat
import sys
import zipfile

MODEL = "Sigma fp L"
FIRMWARE = "3.02"
MANIFEST = "fpl-package.json"
ID = re.compile(r"[a-z][a-z0-9-]*")
DIGEST = re.compile(r"[a-f0-9]{64}")


def member_name(name):
    path = PurePosixPath(name)
    if (not path.parts or path.is_absolute() or path.as_posix() != name
            or "\\" in name or ":" in name or ".." in path.parts
            or any(ord(ch) < 32 for ch in name)
            or path.parts[0].casefold() in {"dcim", MANIFEST}):
        raise ValueError(f"Invalid SD-card path: {name!r}")
    return path


def read_component(manifest_path):
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    if data["model"] != MODEL or data["firmware"] != FIRMWARE:
        raise ValueError(f"{manifest_path.name}: expected {MODEL} {FIRMWARE}")
    name = data["id"]
    if not ID.fullmatch(name) or not isinstance(data["version"], str) or not data["version"]:
        raise ValueError(f"{manifest_path.name}: invalid component identity")
    dependencies = data.get("requires", [])
    if not isinstance(dependencies, list) or any(
            not isinstance(dep, str) or not ID.fullmatch(dep) for dep in dependencies):
        raise ValueError(f"{name}: invalid dependencies")
    source_hashes = data.get("source_sha256", {})
    verify_source_hashes({name: {"source_sha256": source_hashes}})
    if not data["files"]:
        raise ValueError(f"{name}: missing files")
    directory = manifest_path.parent.resolve()
    files = {}
    for filename, digest in data["files"].items():
        member = member_name(filename)
        path = (directory / member).resolve(strict=True)
        if not path.is_relative_to(directory) or not path.is_file():
            raise ValueError(f"{name}: invalid source file {filename}")
        content = path.read_bytes()
        if not DIGEST.fullmatch(digest) or hashlib.sha256(content).hexdigest() != digest:
            raise ValueError(f"{name}: SHA-256 mismatch for {filename}")
        files[filename] = (digest, content)
    return name, data["version"], dependencies, files, source_hashes


def verify_source_hashes(components):
    for name, component in components.items():
        hashes = component.get("source_sha256", {})
        if not isinstance(hashes, dict):
            raise ValueError(f"{name}: invalid source_sha256 receipt")
        for source, digest in hashes.items():
            if (not isinstance(source, str) or not source or "\\" in source or ":" in source
                    or ".." in PurePosixPath(source).parts or PurePosixPath(source).is_absolute()
                    or any(ord(ch) < 32 for ch in source) or not isinstance(digest, str)
                    or not DIGEST.fullmatch(digest)):
                raise ValueError(f"{name}: invalid source receipt entry {source!r}")


def check_path_layout(paths):
    for filename in paths:
        if any(parent.as_posix() in paths for parent in PurePosixPath(filename).parents):
            raise ValueError(f"File/directory conflict: {paths[filename]}")


def verify_package(package):
    with zipfile.ZipFile(package) as archive:
        entries = {}
        paths = {}
        for entry in archive.infolist():
            name = entry.orig_filename
            mode = stat.S_IFMT(entry.external_attr >> 16)
            if name != entry.filename or mode not in (0, stat.S_IFREG):
                raise ValueError(f"Invalid ZIP entry: {name!r}")
            if name != MANIFEST:
                member_name(name)
            if name.casefold() in paths:
                raise ValueError(f"Duplicate ZIP entry: {name!r}")
            paths[name.casefold()] = name
            entries[name] = entry
        check_path_layout(paths)
        if MANIFEST not in entries:
            raise ValueError(f"Missing {MANIFEST}")
        receipt = json.loads(archive.read(entries.pop(MANIFEST)))
        if (receipt["model"], receipt["firmware"]) != (MODEL, FIRMWARE):
            raise ValueError(f"Expected {MODEL} {FIRMWARE}")
        components = receipt["components"]
        if not isinstance(components, dict) or not components:
            raise ValueError("Missing package components")
        for name, component in components.items():
            version, requires = component["version"], component["requires"]
            if not ID.fullmatch(name) or not isinstance(version, str) or not version:
                raise ValueError(f"Invalid package component: {name}")
            if not isinstance(requires, list) or any(dep not in components for dep in requires):
                raise ValueError(f"Missing or invalid dependencies for {name}")
        verify_source_hashes(components)
        files = receipt["files"]
        if not isinstance(files, dict) or not files or set(files) != entries.keys():
            raise ValueError("ZIP files differ from package manifest")
        for name, expected in files.items():
            with archive.open(entries[name]) as stream:
                digest = hashlib.sha256()
                while chunk := stream.read(65536):
                    digest.update(chunk)
                if digest.hexdigest() != expected:
                    raise ValueError(f"SHA-256 mismatch for {name}")
        if "fast_startup" in receipt:
            startup = receipt["fast_startup"]
            autorun = startup["autorun"]
            if (autorun.casefold() != "autorun.txt" or autorun not in files or
                    not DIGEST.fullmatch(startup["base_sha256"]) or
                    startup.get("firmware_sha256") != _fast_start_firmware_sha256() or
                    startup["delay_ms"] not in (0, 1000) or startup["base_sha256"] == files[autorun]):
                raise ValueError("Invalid fast startup receipt")
        return receipt


def verify_startup_pair(standard_package, fast_package):
    standard = verify_package(standard_package)
    fast = verify_package(fast_package)
    startup = fast.get("fast_startup")
    if "fast_startup" in standard or startup is None:
        raise ValueError("Expected a standard package and a fast package")
    autorun = startup["autorun"]
    expected = {**fast["files"], autorun: startup["base_sha256"]}
    if standard["files"] != expected or standard["components"] != fast["components"]:
        raise ValueError("Packages differ beyond the startup script")
    with zipfile.ZipFile(standard_package) as archive:
        standard_script = archive.read(autorun)
    with zipfile.ZipFile(fast_package) as archive:
        fast_script = archive.read(autorun)
    from startup.prepare_fast_autorun import transform
    try:
        expected_script = transform(standard_script.decode("ascii"),
                                    delay_ms=startup["delay_ms"]).encode("ascii")
    except (UnicodeError, ValueError) as exc:
        raise ValueError(f"Cannot reproduce fast startup AutoRun.txt: {exc}") from exc
    if fast_script != expected_script:
        raise ValueError("Fast startup AutoRun.txt does not match the reviewed transformation")
    return fast


def compose(manifests, output, *, fast_start_firmware=None):
    components = {}
    files = {}
    paths = {}
    for manifest in manifests:
        name, version, dependencies, additions, source_hashes = read_component(manifest)
        if name in components:
            raise ValueError(f"Duplicate component {name}")
        components[name] = {"version": version, "requires": dependencies}
        if source_hashes:
            components[name]["source_sha256"] = source_hashes
        for filename, value in additions.items():
            key = filename.casefold()
            if key in paths and (paths[key] != filename or files[filename] != value):
                raise ValueError(f"Conflicting SD-card path: {filename}")
            paths[key] = filename
            files[filename] = value
    for name, data in components.items():
        missing = sorted(set(data["requires"]) - components.keys())
        if missing:
            raise ValueError(f"{name} requires {', '.join(missing)}")
    check_path_layout(paths)
    receipt = {"model": MODEL, "firmware": FIRMWARE, "components": components,
               "files": {name: digest for name, (digest, _) in files.items()}}
    entries = {name: content for name, (_, content) in files.items()}
    if fast_start_firmware is not None:
        apply_fast_start(receipt, entries, fast_start_firmware)
    write_package(output, receipt, entries)


def apply_fast_start(receipt, entries, firmware, *, delay_ms=1000):
    from startup.prepare_fast_autorun import prepare

    autorun = next((name for name in entries if name.casefold() == "autorun.txt"), None)
    if autorun is None:
        raise ValueError("Fast startup needs a component with a root AutoRun.txt")
    firmware_bytes = firmware.read_bytes()
    script = prepare(entries[autorun].decode("ascii"), firmware_bytes,
                     delay_ms=delay_ms).encode("ascii")
    receipt["fast_startup"] = {"autorun": autorun, "base_sha256": receipt["files"][autorun],
                               "delay_ms": delay_ms,
                               "firmware_sha256": hashlib.sha256(firmware_bytes).hexdigest()}
    receipt["files"][autorun] = hashlib.sha256(script).hexdigest()
    entries[autorun] = script


def _fast_start_firmware_sha256():
    from startup.prepare_fast_autorun import FP_L_MAIN_SHA256

    return FP_L_MAIN_SHA256


def write_package(output, receipt, entries):
    entries = {**entries, MANIFEST: (json.dumps(receipt, sort_keys=True, indent=2) + "\n").encode()}
    with zipfile.ZipFile(output, "x", compression=zipfile.ZIP_DEFLATED) as archive:
        for name, content in sorted(entries.items()):
            archive.writestr(zipfile.ZipInfo(name), content, compress_type=zipfile.ZIP_DEFLATED)


def build_fast_variant(standard, output, firmware, *, delay_ms=1000):
    with standard.open("rb") as source:
        receipt = verify_package(source)
        if "fast_startup" in receipt:
            raise ValueError("Expected the standard package as the source")
        with zipfile.ZipFile(source) as archive:
            entries = {name: archive.read(name) for name in receipt["files"]}
    for name, content in entries.items():
        if hashlib.sha256(content).hexdigest() != receipt["files"][name]:
            raise ValueError(f"Source package changed while reading {name}")
    apply_fast_start(receipt, entries, firmware, delay_ms=delay_ms)
    write_package(output, receipt, entries)
    verify_startup_pair(standard, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--output", type=Path)
    mode.add_argument("--verify", type=Path, metavar="ZIP")
    parser.add_argument("--against", type=Path, metavar="STANDARD_ZIP",
                        help="With --verify, compare a fast package to its standard package")
    parser.add_argument("--fast-start", type=Path, metavar="FIRMWARE_MAIN",
                        help="Build the optional 1000 ms startup variant with a local fp L 3.02 MAIN image")
    parser.add_argument("components", metavar="COMPONENT.json", type=Path, nargs="*")
    parser.add_argument("--fast-from", type=Path, metavar="STANDARD_ZIP",
                        help="Reuse a verified standard package instead of component manifests")
    args = parser.parse_args()
    if args.verify and (args.components or args.fast_start or args.fast_from):
        parser.error("--verify accepts only the optional --against argument")
    if args.fast_from and (args.components or not args.fast_start):
        parser.error("--fast-from requires --fast-start and replaces component manifests")
    if args.output and (not (args.components or args.fast_from) or args.against):
        parser.error("--output requires component manifests or --fast-from and does not accept --against")
    try:
        if args.verify:
            if args.against:
                receipt = verify_startup_pair(args.against, args.verify)
                print("Startup pair verified: same components and files except AutoRun.txt")
            else:
                receipt = verify_package(args.verify)
                print(f"Verified {MODEL} {FIRMWARE} package ({len(receipt['files'])} files)")
        elif args.fast_from:
            build_fast_variant(args.fast_from, args.output, args.fast_start)
        else:
            compose(args.components, args.output, fast_start_firmware=args.fast_start)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, RuntimeError,
            zipfile.BadZipFile) as exc:
        print(f"Package error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
