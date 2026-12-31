#!/usr/bin/env python3
"""Build and validate fp L 3.02 FPM1 Ultra HDR plugins (probe and full modes)."""

import argparse
import json
from hashlib import sha256
from pathlib import Path
import re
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


def verify_photo_flow_callbacks(plugin_object: Path, objdump: Path, preprocessed: str) -> dict:
    """Check the real compiled adapters, without executing camera code."""
    assembly = subprocess.check_output([str(objdump), "-dr", "--triple=armv7-none-eabi",
                                        "--mcpu=cortex-a7", str(plugin_object)], text=True)
    expected = {
        "cb_scope": "fpl_photo_flow_select",
        "cb_still": "fpl_photo_flow_process",
        "cb_bayer_submit": "fpl_photo_flow_bayer",
        "cb_bayer_window": "fpl_photo_flow_resolved",
        "cb_jpeg_quality": "fpl_photo_flow_quality_verified",
        "cb_encoder": "fpl_photo_flow_encoded",
        "original_writer": "fpl_photo_flow_finish",
    }
    calls, counts, current = {}, {}, None
    for line in assembly.splitlines():
        label = re.match(r"^[0-9a-f]+ <([^>]+)>:$", line)
        if label:
            current = label[1]
            calls[current], counts[current] = [], 0
        elif current:
            relocation = re.match(r"\s*[0-9a-f]+:\s+R_ARM_(?:CALL|JUMP24)\s+(\S+)", line)
            if relocation:
                calls[current].append(relocation[1])
            elif re.match(r"\s*[0-9a-f]+:\s+[0-9a-f]{8}\s+\S", line):
                counts[current] += 1
    for adapter, pure_state in expected.items():
        if pure_state not in calls.get(adapter, []):
            raise ValueError(f"The real {adapter} no longer calls {pure_state}")
    if "fpl_photo_owner_matches" not in calls.get("cb_encoder", []):
        raise ValueError("The actual encoder no longer validates the same frame/RAW/registry")
    if "fpl_photo_processing_identity_matches" not in calls.get("cb_still", []):
        raise ValueError("The processing task handoff no longer validates the exposure identity")
    if "fpl_photo_flow_bind_encoder" not in calls.get("cb_encoder", []):
        raise ValueError("The main JPEG worker must be bound through the photo identity contract")
    for required in ("fpl_hdr_capture_geometry_special", "fpl_hdr_call_preserving_vfp"):
        if required not in calls.get("cb_bayer_window", []):
            raise ValueError(f"The native window adapter no longer calls {required}")
    hook_body = preprocessed.split("static const struct hook_site HOOK_SITES[] = {", 1)[1].split("};", 1)[0]
    sites = {int(value, 16) for value in re.findall(r"\{(0x[0-9a-f]+)u,", hook_body)}
    previous_hdr_sites = {0xc042ea78, 0xc0424768, 0xc04247c8, 0xc04276b0, 0xc0698a68,
                          0xc04276ec, 0xc039b170, 0xc068fc84, 0xc068fd30, 0xc042ea4c, 0xc01a7760, 0xc01b55b8}
    if sites != previous_hdr_sites:
        raise ValueError("Combined capture changed the audited HDR/window observer-site set")
    return {
        "real_adapter_to_tested_state": expected,
        "processing_owner_check": "same frame/RAW/registry/file plan, then bind native processing task",
        "encoder_owner_check": "fpl_photo_owner_matches (late native manager initialization allowed)",
        "existing_observer_sites": [hex(site) for site in sorted(sites)],
        "static_instruction_counts": {name: counts[name] for name in expected},
        "instruction_count_scope": "function size, not runtime latency or a loop bound",
        "second_capture_module": False,
        "arm_or_ram_replay": False,
    }


def build_variant(name: str, out_dir: Path, probe_only: bool, compiler: str, nm_bin: str,
                  quality_modes: bool = False, geometry_diagnostic: bool = False,
                  photo_zoom: bool = False) -> dict:
    hdr_dir = Path(__file__).resolve().parent
    obj_dir = out_dir / f"obj_{name}"
    obj_dir.mkdir(parents=True, exist_ok=True)

    objects = []

    # 1. Soft-float hook & runtime sources
    plugin_flags = SOFT_FLAGS + (("-DFPL_HDR_PROBE_ONLY",) if probe_only else ())
    if photo_zoom:
        if probe_only or not quality_modes or not geometry_diagnostic:
            raise ValueError("Photo zoom requires one full HDR quality/geometry owner")
        plugin_flags += ("-DFPL_HDR_PHOTO_ZOOM", "-DFPL_NATIVE_ZOOM_SHARED_API")
    if quality_modes:
        plugin_flags += ("-DFPL_HDR_QUALITY_MODES", "-DFPL_RESIDENT_DISPLAY_HOOKS")
        for src in ("capture_modes.c", "capture_identity.c", "capture_geometry.c", "still_output.c",
                    *(("photo_capture_plan.c",) if photo_zoom else ())):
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
        fused_obj = obj_dir / "fused_bayer.o"
        subprocess.run([compiler, *NEON_FLAGS, "-fno-math-errno", "-c",
                        str(hdr_dir / "fused_bayer.c"), "-o", str(fused_obj)], check=True)
        check_no_aeabi_float_or_div(fused_obj, nm_bin)
        objects.append(fused_obj)
    plugin_obj = obj_dir / "plugin_main.o"
    subprocess.run([compiler, *plugin_flags, "-c", str(hdr_dir / "plugin_main.c"),
                    "-o", str(plugin_obj)], check=True)
    check_no_aeabi_float_or_div(plugin_obj, nm_bin)
    combined_contract = None
    if photo_zoom:
        preprocessed = subprocess.check_output(
            [compiler, *plugin_flags, "-E", "-P", str(hdr_dir / "plugin_main.c")], text=True)
        combined_contract = verify_photo_flow_callbacks(plugin_obj,
            Path(nm_bin).with_name("llvm-objdump"), preprocessed)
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
            subprocess.run([compiler, *NEON_FLAGS, *(("-DFPL_EXTERNAL_FEATURES",) if photo_zoom else ()), "-c", str(hdr_dir / src),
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

    if geometry_diagnostic and image[diag + 128:diag + 136] != b"GEO1\x04\0\0\0":
        raise ValueError("Missing geometry diagnostic header")
    if photo_zoom and struct.unpack_from("<I", image, diag + 120)[0] != 0x364d5a46:
        raise ValueError("Missing single-owner photo/HDR diagnostic identity")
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

    report = {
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
        "photo_zoom": photo_zoom,
        **({"combined_capture_contract": combined_contract} if combined_contract else {}),
    }
    (out_dir / f"{name}.build.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent / "build")
    parser.add_argument("--compiler", default="clang")
    parser.add_argument("--nm", default="/opt/homebrew/opt/llvm/bin/llvm-nm")
    parser.add_argument("--quality-modes", action="store_true",
                        help="Build the full HDR module for a resident with the quality menu binding")
    parser.add_argument("--geometry-diagnostic", action="store_true",
                        help="Align HDR and DNG+H gain maps and report the native JPEG settings")
    parser.add_argument("--photo-zoom", action="store_true",
                        help="Combine photo hybrid zoom with HDR in one quality/geometry owner")
    args = parser.parse_args()
    if args.geometry_diagnostic and not args.quality_modes:
        parser.error("--geometry-diagnostic requires --quality-modes")
    if args.photo_zoom and (not args.quality_modes or not args.geometry_diagnostic):
        parser.error("--photo-zoom requires --quality-modes --geometry-diagnostic")

    args.out.mkdir(parents=True, exist_ok=True)
    probe = None if args.photo_zoom else build_variant("fpl_hdr_probe", args.out, True, args.compiler, args.nm)
    full = build_variant("fpl_hdr", args.out, False, args.compiler, args.nm,
                         args.quality_modes, args.geometry_diagnostic, photo_zoom=args.photo_zoom)
    print(json.dumps({"probe": probe, "uhdr": full}, indent=2))


if __name__ == "__main__":
    main()
