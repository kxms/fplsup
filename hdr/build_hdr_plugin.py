#!/usr/bin/env python3
"""Build and validate fp L 3.02 FPM1 Ultra HDR plugins (probe and full modes)."""

import argparse
import json
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from display.arm_link import link
from usb.modules import validate_fpm

FPM_MAGIC = 0x314D5046
MAX_IMAGE_BYTES = 524288
MAX_FIXUPS = 4096

COMMON_FLAGS = (
    "--target=armv7-none-eabi",
    "-mcpu=cortex-a7",
    "-marm",
    "-std=c11",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-fno-jump-tables",
    "-Wall",
    "-Wextra",
    "-Werror",
)

SOFT_FLAGS = (*COMMON_FLAGS, "-Os", "-mfpu=none", "-mfloat-abi=soft")
NEON_FLAGS = (*COMMON_FLAGS, "-O2", "-mfpu=neon-vfpv4", "-mfloat-abi=softfp")


def verify_loader_rebase_compat(image: bytes, relocs: list) -> None:
    """Enforce exact checks from usb/resident/fpl-device-hdr/loader_rebase.c."""
    if len(relocs) > MAX_FIXUPS:
        raise ValueError(f"Too many relocations: {len(relocs)} > {MAX_FIXUPS}")
    seen = set()
    for item in relocs:
        offset = item["offset"]
        kind = item["type"]
        movable = item["movable"]
        if offset > len(image) - 4 or (offset & 3) or movable not in (True, False, 0, 1):
            raise ValueError(f"Invalid relocation offset/movable: {item}")
        if offset in seen:
            raise ValueError(f"Duplicate relocation offset {offset:#x}")
        seen.add(offset)
        word = struct.unpack_from("<I", image, offset)[0]
        if kind == 2:
            pass
        elif kind in (3, 28, 29):
            if not movable:
                raise ValueError(f"PC-relative relocation {kind} must be movable: {item}")
        elif kind == 43:
            if (word & 0x0FF00000) != 0x03000000:
                raise ValueError(f"Reloc 43 is not MOVW at {offset:#x}: {word:#010x}")
        elif kind == 44:
            if (word & 0x0FF00000) != 0x03400000:
                raise ValueError(f"Reloc 44 is not MOVT at {offset:#x}: {word:#010x}")
        else:
            raise ValueError(f"Unsupported relocation kind {kind}: {item}")


def check_no_aeabi_float_or_div(obj_path: Path, nm_bin: str) -> None:
    out = subprocess.check_output([nm_bin, "-u", str(obj_path)], text=True)
    bad = []
    for line in out.splitlines():
        sym = line.strip().split()[-1] if line.strip() else ""
        if sym.startswith("__aeabi_f") or sym.startswith("__aeabi_d") or "div" in sym:
            bad.append(sym)
    if bad:
        raise ValueError(f"{obj_path.name} has forbidden undefined helpers: {bad}")


def build_variant(name: str, out_dir: Path, probe_only: bool, compiler: str, nm_bin: str,
                  quality_modes: bool = False, geometry_diagnostic: bool = False) -> dict:
    hdr_dir = Path(__file__).resolve().parent
    obj_dir = out_dir / f"obj_{name}"
    obj_dir.mkdir(parents=True, exist_ok=True)

    objects = []

    # 1. Soft-float hook & runtime sources
    plugin_flags = SOFT_FLAGS + (("-DFPL_HDR_PROBE_ONLY",) if probe_only else ())
    if quality_modes:
        plugin_flags += ("-DFPL_HDR_QUALITY_MODES", "-DFPL_RESIDENT_DISPLAY_HOOKS")
        for src in ("capture_modes.c", "capture_identity.c"):
            obj = obj_dir / (Path(src).stem + ".o")
            subprocess.run([compiler, *SOFT_FLAGS, "-c", str(hdr_dir / src),
                            "-o", str(obj)], check=True)
            check_no_aeabi_float_or_div(obj, nm_bin)
            objects.append(obj)
    if geometry_diagnostic:
        if not quality_modes or probe_only:
            raise ValueError("Geometry diagnostics require the full HDR quality-mode module")
        plugin_flags += ("-DFPL_HDR_GEOMETRY_DIAG",)
        geometry_obj = obj_dir / "geometry_alignment.o"
        subprocess.run([compiler, *NEON_FLAGS, "-fno-math-errno", "-c",
                        str(hdr_dir / "geometry_alignment.c"), "-o", str(geometry_obj)], check=True)
        check_no_aeabi_float_or_div(geometry_obj, nm_bin)
        objects.append(geometry_obj)
    plugin_obj = obj_dir / "plugin_main.o"
    subprocess.run([compiler, *plugin_flags, "-c", str(hdr_dir / "plugin_main.c"),
                    "-o", str(plugin_obj)], check=True)
    check_no_aeabi_float_or_div(plugin_obj, nm_bin)
    objects.append(plugin_obj)

    runtime_obj = obj_dir / "runtime.o"
    subprocess.run([compiler, *SOFT_FLAGS, "-c",
                    str(ROOT / "usb/resident/fpl-device-hdr/runtime.c"),
                    "-o", str(runtime_obj)], check=True)
    objects.append(runtime_obj)

    # 2. VFP/NEON trampoline
    tramp_obj = obj_dir / "vfp_trampoline.o"
    subprocess.run([compiler, "--target=armv7-none-eabi", "-mcpu=cortex-a7", "-marm",
                    "-mfpu=neon-vfpv4", "-mfloat-abi=softfp", "-c",
                    str(hdr_dir / "vfp_trampoline.S"), "-o", str(tramp_obj)], check=True)
    objects.append(tramp_obj)

    # 3. NEON Ultra HDR core (linked into full mode; mux/gainmap still clean in both)
    if not probe_only:
        for src in ("uhdr_gainmap.c", "uhdr_jpeg_enc.c", "uhdr_mux.c"):
            obj = obj_dir / (Path(src).stem + ".o")
            subprocess.run([compiler, *NEON_FLAGS, "-c", str(hdr_dir / src),
                            "-o", str(obj)], check=True)
            check_no_aeabi_float_or_div(obj, nm_bin)
            objects.append(obj)

    image, metadata = link(objects, relocations=True)
    entry = metadata["exports"].get("fpl_plugin_init")
    diag_name = "fpl_plugin_geometry_diag" if geometry_diagnostic else "fpl_plugin_diag"
    diag = metadata["exports"].get(diag_name)
    if (not image or len(image) % 4 or len(image) > MAX_IMAGE_BYTES or
            entry is None or diag is None or entry % 4 or diag % 4 or
            diag > len(image) - 128):
        raise ValueError(f"Invalid layout for {name}: bytes={len(image)}, entry={entry}, diag={diag}")

    if geometry_diagnostic and image[diag + 128:diag + 136] != b"GEO1\x02\0\0\0":
        raise ValueError("Missing geometry diagnostic header")
    verify_loader_rebase_compat(image, metadata["relocations"])

    fixups = b"".join(
        struct.pack("<4I", item["offset"], item["type"], item["value"], int(item["movable"]))
        for item in metadata["relocations"]
    )
    header = struct.pack("<8I", FPM_MAGIC, 1, metadata["base"], len(image),
                         len(metadata["relocations"]), entry, diag, 0)
    payload = header + image + fixups
    validate_fpm(payload)

    fpm_path = out_dir / f"{name}.fpm"
    fpm_path.write_bytes(payload)
    (out_dir / f"{name}.symbols.json").write_text(json.dumps(metadata, indent=2) + "\n")

    return {
        "name": name,
        "fpm": str(fpm_path),
        "image_bytes": len(image),
        "total_bytes": len(payload),
        "relocations": len(metadata["relocations"]),
        "entry": hex(entry),
        "diag": hex(diag),
        "sha256": sha256(payload).hexdigest(),
        "quality_modes": quality_modes,
        "geometry_diagnostic": geometry_diagnostic,
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent / "build")
    parser.add_argument("--compiler", default="clang")
    parser.add_argument("--nm", default="/opt/homebrew/opt/llvm/bin/llvm-nm")
    parser.add_argument("--quality-modes", action="store_true",
                        help="Build the full HDR module for a resident with the quality menu binding")
    parser.add_argument("--geometry-diagnostic", action="store_true",
                        help="Align the 61 MP HDR and DNG+H gain maps and publish a diagnostic report")
    args = parser.parse_args()
    if args.geometry_diagnostic and not args.quality_modes:
        parser.error("--geometry-diagnostic requires --quality-modes")

    args.out.mkdir(parents=True, exist_ok=True)
    probe = build_variant("fpl_hdr_probe", args.out, True, args.compiler, args.nm)
    full = build_variant("fpl_hdr", args.out, False, args.compiler, args.nm,
                         args.quality_modes, args.geometry_diagnostic)
    print(json.dumps({"probe": probe, "uhdr": full}, indent=2))


if __name__ == "__main__":
    main()
