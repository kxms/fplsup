#!/usr/bin/env python3
"""Compile the bundled fp L 3.02 USB resident for offline verification."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lut"))
from display.arm_link import link
from display.verify_bindings import FPL_HASH
from startup.fpl302_profile import BOOT, ECHO, restore_profile
from startup.accelerated_profile import PARKED_RECORD, PARKED_SOURCE
from lut.upstream_file_views import source_for
from lut.build_manager_page import validate_resource


SOURCES = (
    "fpl-usb-debug/transport.c", "fpl-usb-debug/upload.c", "fpl-usb-debug/plugin.c",
    "fpl-usb-debug/dng_task_retirement.c", "fpl-usb-debug/observer_lifetime.c",
    "fpl-usb-debug/observer_veneers.S", "fpl-device-hdr/loader_rebase.c",
    "fpl-usb-debug/native_io.c", "fpl-usb-debug/module.c", "fpl-usb-debug/gui_snapshot.c",
    "fpl-usb-lifecycle/usb_lifecycle.c", "fpl-usb-lifecycle/worker_entry.S",
    "fpl-device-hdr/loader_task.S", "fpl-device-hdr/runtime.c",
    "aux/aux_resident_gate.c", "aux/aux_resident_registry.c",
    "aux/aux_resident_hw_gate.c", "aux/aux_resident_hw_entry.S",
    "aux/aux_resident_extra_gates.c", "aux/aux_resident_extra_entries.S",
    "aux/aux_resident_context_gate.c", "aux/aux_resident_context_entry.S",
    "aux/aux_resident_install.c",
)
TEST_WORKER_SOURCES = ("fpl-usb-debug/test_engine.c", "fpl-usb-debug/test_worker.S")
DISPLAY_SOURCES = (
    "aux/aux_resident_display.c", "aux/aux_resident_display_entries.S",
    "aux/aux_resident_display_gates.c", "display/callback.S",
)
LUT_BOOT_SOURCE = "fpl-usb-debug/lut_boot.c"
LUT_BOOT_POLICY = "fpl-usb-debug/lut_boot_policy.c"
FLAGS = (
    "--target=armv7-none-eabi", "-mcpu=cortex-a7", "-marm", "-mfpu=none",
    "-mfloat-abi=soft", "-ffreestanding", "-fno-builtin", "-Os",
    "-DFPL_RESIDENT_AUX_GATES",
    "-DFPL_OBSERVER_LOCAL_CORE",
)
EXPECTED_IMAGE = "71c4dc57515b4a76c8cef02c96d1134d9bf56b7be7d9b907b1aa0be887004290"
BUILD_VERSION = "v5-cold-loader-timing-offline"


def verify_display_fallbacks(image, metadata):
    """Keep each ARM entry and its relocated stock continuation in ARM mode."""
    exports = metadata["exports"]
    fixups = {item["offset"]: item for item in metadata["relocations"]}
    for method in ("picture", "touch"):
        name = f"aux_resident_{method}"
        entry = exports[f"{name}_fallback"]
        stock = exports[f"{name}_original"]
        if (entry % 4 or stock % 4 or not 0 <= entry <= len(image) - 12 or
                not 0 <= stock <= len(image) - 16):
            raise ValueError(f"Invalid {method} fallback symbol alignment")
        move, load, branch = struct.unpack_from("<3I", image, entry)
        if (move, load, branch & 0xFFFFF000) != (0xE1A0C000, 0xE89C000F, 0xE59FF000):
            raise ValueError(f"Expected ARM argument restore and branch in {method} fallback")
        literal = entry + 16 + (branch & 0xFFF)
        fixup = fixups.get(literal)
        if (not 0 <= literal <= len(image) - 4 or not fixup or fixup["type"] != 2 or
                not fixup["movable"] or
                struct.unpack_from("<I", image, literal)[0] != metadata["base"] + stock):
            raise ValueError(f"Invalid stock continuation in {method} fallback")

    # The GUI idle hook restores registers and replays the stock move.
    # Validate the full veneer and both
    # relocated literals before producing a resident image.
    entry = metadata["exports"].get("aux_resident_gui_entry")
    dispatch = metadata["exports"].get("aux_resident_gui_call")
    gate = metadata["exports"].get("aux_resident_gui_gate")
    if (entry is None or dispatch is None or gate is None or entry % 4 or
            not 0 <= entry <= len(image) - 100):
        raise ValueError("Missing or invalid ARM GUI event veneer")
    expected = (
        0xE92D5FFF, 0xE10F4000, 0xE92D0030, 0xE1A0500D,
        0xE3CDD007, 0xE24DD018, 0xE3A00000, 0xE58D0000,
        0xE3A00000, 0xE58D0004, 0xE58D0008, 0xE58D000C,
        0xE59F0074, 0xE58D0010, 0xE58D0014, 0xE59F006C,
        0xE1A0100D,
    )
    words = struct.unpack_from(f"<{len(expected)}I", image, entry)
    if words != expected:
        raise ValueError("Unexpected ARM GUI event veneer prologue")
    branch = struct.unpack_from("<I", image, entry + 68)[0]
    if branch & 0xFF000000 != 0xEB000000:
        raise ValueError("GUI event veneer does not call its resident dispatcher")
    displacement = branch & 0x00FFFFFF
    if displacement & 0x00800000:
        displacement -= 0x01000000
    if entry + 76 + displacement * 4 != dispatch:
        raise ValueError("GUI event veneer calls the wrong dispatcher")
    for ldr_at, expected_ldr in ((entry + 48, 0xE59F0074),
                                 (entry + 60, 0xE59F006C)):
        ldr = struct.unpack_from("<I", image, ldr_at)[0]
        if ldr != expected_ldr:
            raise ValueError("GUI event veneer literal load changed")
        literal = ldr_at + 8 + (ldr & 0xFFF)
        if literal > len(image) - 4:
            raise ValueError("GUI event veneer literal is outside resident image")
        value = struct.unpack_from("<I", image, literal)[0]
        if ldr_at == entry + 48:
            if value != 0xC05255F0:
                raise ValueError("GUI event veneer uses an unexpected hook origin")
        else:
            fixup = fixups.get(literal)
            if (not fixup or fixup["type"] != 2 or not fixup["movable"] or
                    value != metadata["base"] + gate):
                raise ValueError("GUI event veneer gate literal is invalid")
    if struct.unpack_from("<4I", image, entry + 72) != (
            0xE1A0D005, 0xE8BD0030, 0xE12CF004, 0xE8BD5FFF):
        raise ValueError("GUI event veneer does not restore stack and flags")
    continuation = struct.unpack_from("<3I", image, entry + 88)
    if continuation != (0xE3A01000, 0xE51FF004, 0xC05255F4):
        raise ValueError("GUI idle veneer does not replay the stock instruction")


def owned_payload(image, metadata, stage, compiler, *, boot_record=None):
    """Wrap the linked resident in the existing owned-memory boot entry."""
    entry = metadata["exports"]["fpl_module_init"]
    diagnostic = metadata["exports"]["fpl_module_diag"]
    if (not image or len(image) % 4 or len(image) > 0x400000 or
            entry % 4 or not 0 <= entry < len(image) or
            diagnostic % 4 or not 0 <= diagnostic <= len(image) - 24):
        raise ValueError("Invalid resident image or entry")
    seen = set()
    fixups = bytearray()
    for fix in metadata["relocations"]:
        offset, kind = fix["offset"], fix["type"]
        if (offset % 4 or not 0 <= offset <= len(image) - 4 or offset in seen or
                kind not in (2, 3, 28, 29, 43, 44) or
                (not fix["movable"] and kind not in (2, 43, 44))):
            raise ValueError("Invalid owned-image relocation")
        seen.add(offset)
        if kind in (43, 44):
            word = struct.unpack_from("<I", image, offset)[0]
            if word & 0x0ff00000 != (0x03000000 if kind == 43 else 0x03400000):
                raise ValueError("Expected a MOVW/MOVT relocation")
        fixups.extend(struct.pack("<4I", offset, kind, fix["value"], int(fix["movable"])))
    launcher = stage / "loader_owned.o"
    boot_flags = () if boot_record is None else (f"-DFPL_BOOT_RECORD={boot_record:#x}",)
    subprocess.run([compiler, "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                    "-x", "assembler-with-cpp", *boot_flags, "-c", str(stage / "loader_owned.S"),
                    "-o", str(launcher)], check=True)
    code, code_metadata = link([launcher], relocations=True)
    if (code_metadata["exports"]["fpl_owned_boot"] != 0 or
            code_metadata["exports"]["fpl_owned_header"] != len(code) or
            any(fix["type"] not in (28, 29) or not fix["movable"]
                for fix in code_metadata["relocations"])):
        raise ValueError("Boot launcher contains a staging-dependent reference")
    header = struct.pack("<8I", 0x314c4844, metadata["base"], len(image), len(seen),
                         entry, 32, 32 + len(image), diagnostic)
    return code + header + image + fixups


def build(output, compiler="clang", display_hooks=False, color_hooks=False, file_views=None,
          icon_state=None, color_tile=None, *, lut_loader_services=None, lut_boot_handoff=False,
          lut_boot_preflight=False, lut_boot_trial=False, boot_record=None, include_test_worker=True,
          display_boot_image=None, hdr_boot_image=None, firmware=None, hdr_menu_asset=None,
          hdr_menu_icons=None, hdr_strength_menu=False):
    if lut_boot_preflight and lut_boot_trial:
        raise ValueError("Choose either the LUT preflight or the photo trial")
    if hdr_strength_menu and (not hdr_menu_asset or lut_boot_preflight):
        raise ValueError("HDR Strength requires the HDR quality menu and a normal fpSup boot")
    lut_boot_mode = 2 if lut_boot_trial else 3 if hdr_strength_menu else int(lut_boot_preflight)
    lut_boot_handoff = lut_boot_handoff or bool(lut_boot_mode)
    if lut_boot_handoff and (not display_hooks or lut_loader_services is None):
        raise ValueError("The offline LUT boot handoff requires display hooks and LUT loader services")
    if display_boot_image is not None:
        if not display_hooks or include_test_worker or not 32 <= len(display_boot_image) <= 32 + 524288 + 16 * 4096:
            raise ValueError("Card display boot requires display hooks and a release resident")
        magic, version, base, length, fixups = struct.unpack_from("<5I", display_boot_image)
        if (magic, version, base) != (0x314d5046, 2, 0x10000000) or length + 32 + fixups * 16 != len(display_boot_image):
            raise ValueError("Card display boot requires a complete FPM2 module")
    hdr_geometry = False
    if hdr_boot_image is not None:
        if include_test_worker or not 32 <= len(hdr_boot_image) <= 32 + 524288 + 16 * 4096:
            raise ValueError("Card HDR boot requires a valid FPM1 module in the release resident")
        magic, version, base, length, fixups = struct.unpack_from("<5I", hdr_boot_image)
        if (magic, version, base) != (0x314d5046, 1, 0x10000000) or length + 32 + fixups * 16 != len(hdr_boot_image):
            raise ValueError("Card HDR boot requires a complete FPM1 module")
        diag, = struct.unpack_from("<I", hdr_boot_image, 24)
        hdr_geometry = (diag <= length - 136 and
                        hdr_boot_image[32 + diag + 128:32 + diag + 136] == b"GEO1\x02\0\0\0")
        if hdr_geometry:
            if diag > length - (32 + 57) * 4 or firmware is None or hdr_menu_asset is None:
                raise ValueError("HDR geometry diagnostics require the fp L MAIN image and quality menu")
            for address, words in (
                (0xC039B170, (0xE92D44F0, 0xE1A07000, 0xE1A04001)),
                (0xC068FC84, (0xE285C004, 0xE08C0203, 0xFAEA37D7)),
                (0xC068FD30, (0xE08C3203, 0xE283002C, 0xFAEA3812)),
            ):
                if struct.unpack_from("<3I", firmware, address - 0xC0000000) != words:
                    raise ValueError(f"HDR geometry factory signature mismatch at {address:#x}")
    if hdr_menu_asset is not None:
        if not display_boot_image or not hdr_boot_image or not 16 <= len(hdr_menu_asset) <= 262144:
            raise ValueError("HDR menu resources require both release modules")
        if struct.unpack_from("<4s2I", hdr_menu_asset) != (b"HQR1", len(hdr_menu_asset), 4):
            raise ValueError("Invalid HDR menu data header")
    if (hdr_menu_asset is None) != (hdr_menu_icons is None):
        raise ValueError("Supply the HDR quality pages and image pack together")
    if hdr_menu_icons is not None and (not 20 <= len(hdr_menu_icons) <= 32768 or
                                      not hdr_menu_icons.startswith(b"NBR\0\x01\x05")):
        raise ValueError("Invalid HDR image pack")
    _, profile_journal = restore_profile(display_hooks, color_hooks, bool(file_views))
    output = output.resolve()
    if output.exists():
        raise ValueError("Choose a new output directory")
    source = Path(__file__).resolve().parent / "resident"
    inputs = {p.relative_to(source).as_posix(): p.read_bytes()
              for p in sorted(source.rglob("*")) if p.suffix in (".c", ".h", ".S")}
    stock_header = "fpl-usb-debug/boot_original.h"
    if firmware is not None:
        if sha256(firmware).hexdigest() != FPL_HASH:
            raise ValueError("Expected the exact fp L 3.02 MAIN image for the boot restore data")
        definitions = ["#include <stdint.h>"]
        for name, address, count in (("boot_original", BOOT, 102), ("echo_original", ECHO, 20)):
            words = struct.unpack_from(f"<{count}I", firmware, address - 0xc0000000)
            values = ",".join(f"{word:#010x}u" for word in words)
            definitions.append(f"static const uint32_t {name}[]={{" + values + "};")
        inputs[stock_header] = ("\n".join(definitions) + "\n").encode("ascii")
    if stock_header not in inputs:
        raise ValueError("Supply the local fp L 3.02 MAIN image with --firmware to generate boot restore data")
    if not include_test_worker:
        for name in (*TEST_WORKER_SOURCES, "fpl-usb-debug/test_engine.h"):
            inputs.pop(name, None)
    if not lut_boot_handoff:
        inputs.pop(LUT_BOOT_SOURCE, None)
        inputs.pop("fpl-usb-debug/lut_boot.h", None)
    if display_hooks:
        inputs["display/callback.S"] = (source.parents[1] / "display/callback.S").read_bytes()
    if display_boot_image is not None:
        inputs["display-boot.fpm"] = display_boot_image
        inputs["display-boot.S"] = (
            b'.section .rodata.fpl_display_boot,"a",%progbits\n.balign 4\n'
            b'.global fpl_card_display_image\nfpl_card_display_image:\n.incbin "display-boot.fpm"\n'
            b'.global fpl_card_display_image_end\nfpl_card_display_image_end:\n'
        )
    if hdr_boot_image is not None:
        inputs["hdr-boot.fpm"] = hdr_boot_image
        inputs["hdr-boot.S"] = (
            b'.section .rodata.fpl_hdr_boot,"a",%progbits\n.balign 4\n'
            b'.global fpl_card_hdr_image\nfpl_card_hdr_image:\n.incbin "hdr-boot.fpm"\n'
            b'.global fpl_card_hdr_image_end\nfpl_card_hdr_image_end:\n'
        )
    if hdr_menu_asset is not None:
        inputs["hdr-menu.hqr"] = hdr_menu_asset
        inputs["hdr-icons.nbr"] = hdr_menu_icons
        inputs["fpl-usb-debug/capture_modes.h"] = (source.parents[1] / "hdr/capture_modes.h").read_bytes()
        if hdr_strength_menu:
            inputs["fpl-usb-debug/strength.h"] = (source.parents[1] / "hdr/strength.h").read_bytes()
        inputs["hdr-menu.S"] = (
            b'.section .rodata.fpl_hdr_menu,"a",%progbits\n.balign 4\n'
            b'.global fpl_card_hdr_menu_asset\nfpl_card_hdr_menu_asset:\n.incbin "hdr-menu.hqr"\n'
            b'.global fpl_card_hdr_menu_asset_end\nfpl_card_hdr_menu_asset_end:\n'
            b'.balign 4\n.global fpl_card_hdr_icons\nfpl_card_hdr_icons:\n.incbin "hdr-icons.nbr"\n'
            b'.global fpl_card_hdr_icons_end\nfpl_card_hdr_icons_end:\n'
        )
    if icon_state is not None:
        if not display_hooks or not 68 <= len(icon_state) <= 4096:
            raise ValueError("Resident LUT icons require display hooks and a small FT4S state file")
        validate_resource(icon_state)
        header = struct.unpack_from("<13I", icon_state)
        kind, name, initial = struct.unpack_from("<3I", icon_state, header[8])
        if (header[7] != 1 or header[5] or kind or initial > 25 or
            icon_state[name:name + 15] != b"LV_FPL_LutIcon\0"):
            raise ValueError("Expected the generated single-variable LUT icon state")
        values = ",".join(str(byte) for byte in icon_state)
        inputs["fpl-usb-debug/live_icon_state.h"] = (
            "/* Generated resident-owned LUT icon resource. */\n"
            "static uint8_t fpl_live_icon_state[] __attribute__((aligned(64))) = {" +
            values + "};\n").encode("ascii")
    if file_views:
        checkout, firmware = file_views
        inputs["aux/fv_handler.S"] = source_for(checkout, firmware, resident=True, tile=color_tile)
    elif color_tile is not None:
        raise ValueError("A COLOR tile requires --fpsup-file-views")
    sources = SOURCES
    if include_test_worker:
        # Preserve the previous development image's input-object order.
        index = SOURCES.index("aux/aux_resident_gate.c")
        sources = SOURCES[:index] + TEST_WORKER_SOURCES + SOURCES[index:]
    if not set(sources) <= inputs.keys():
        raise ValueError("Missing resident sources")
    lut_service_object = None
    lut_service_entries = ("fpl_v4_service_init", "fpl_v4_bind_home",
                           "fpl_v4_load_home", "fpl_v4_start_lut_pair", "fpl_v4_load_lut_pair",
                           "fpl_v4_install_home_hooks", "fpl_v4_publish_home",
                           "fpl_v4_register_shutdown")
    if lut_loader_services is not None:
        if color_hooks or file_views or icon_state is not None:
            raise ValueError("The retained LUT loader uses its own COLOR resources")
        service_receipt = json.loads((lut_loader_services / "loader-services.json").read_bytes())
        lut_service_object = (lut_loader_services / "loader-services.o").read_bytes()
        if (service_receipt.get("advertised_version") != 0 or
                service_receipt.get("camera_ready") is not False or
                service_receipt.get("object_sha256") != sha256(lut_service_object).hexdigest()):
            raise ValueError("Expected a matching offline LUT service object and receipt")
        if lut_boot_handoff:
            lut_service_entries += ("fpl_v4_prepare_boot", "fpl_v4_finish_boot", "fpl_v4_discard_boot",
                                    "fpl_v4_preflight_manager", "fpl_v4_boot_region_ready")
            if hdr_strength_menu:
                lut_service_entries += ("fpl_v4_prepare_home_boot", "fpl_v4_finish_feature_boot")
            for name, key in (("fpl_v4_adapter.h", "adapter_header_sha256"),
                              ("sloader4.h", "service_header_sha256")):
                header = (lut_loader_services / name).read_bytes()
                if service_receipt.get(key) != sha256(header).hexdigest():
                    raise ValueError(f"Offline LUT service receipt does not match {name}")
                inputs[f"lut/{name}"] = header
            inputs[LUT_BOOT_POLICY] = (
                "#include <stdint.h>\n"
                f"const uint32_t fpl_lut_boot_mode = {lut_boot_mode}u;\n"
            ).encode("ascii")
    with tempfile.TemporaryDirectory() as work:
        stage = Path(work)
        for name, data in inputs.items():
            dest = stage / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        objects = []
        flags = (*FLAGS, f"-DFPL_AUX_JOURNAL_BYTES={profile_journal}")
        if include_test_worker:
            flags += ("-DFPL_CONTINUOUS_DEBUG=1",)
        if boot_record == PARKED_RECORD:
            flags += (f"-DFPL_BOOT_RECORD={PARKED_RECORD:#x}", f"-DFPL_BOOT_SOURCE={PARKED_SOURCE:#x}")
        if display_hooks:
            flags += ("-DFPL_RESIDENT_DISPLAY_HOOKS",)
        if display_boot_image is not None:
            flags += ("-DFPL_RESIDENT_DISPLAY_BOOT",)
            sources += ("display-boot.S",)
        if hdr_boot_image is not None:
            flags += ("-DFPL_RESIDENT_HDR_BOOT",)
            sources += ("hdr-boot.S",)
        if hdr_geometry:
            flags += ("-DFPL_RESIDENT_HDR_GEOMETRY",)
        if hdr_menu_asset is not None:
            flags += ("-DFPL_RESIDENT_HDR_MENU",)
            sources += ("hdr-menu.S",)
        if hdr_strength_menu:
            flags += ("-DFPL_RESIDENT_HDR_STRENGTH",)
        if icon_state is not None:
            flags += ("-DFPL_RESIDENT_LUT_ICONS",)
        sources += DISPLAY_SOURCES if display_hooks else ()
        includes = ("-I", str(stage / "aux"), "-I", str(stage / "fpl-usb-debug"))
        if lut_boot_handoff:
            flags += ("-DFPL_RESIDENT_LUT_BOOT",)
            includes += ("-I", str(stage / "lut"))
            sources += (LUT_BOOT_SOURCE, LUT_BOOT_POLICY)
        if file_views:
            flags += ("-DFPL_RESIDENT_COLOR_FILE_VIEWS",)
            sources += ("aux/fv_handler.S",)
        for name in sources:
            obj = stage / (Path(name).stem + ".o")
            subprocess.run([compiler, *flags, *includes, "-c", str(stage / name),
                            "-o", str(obj)], cwd=stage if name in ("display-boot.S", "hdr-boot.S", "hdr-menu.S") else None, check=True)
            objects.append(obj)
        if lut_service_object is not None:
            service = stage / "lut-loader-services.o"
            service.write_bytes(lut_service_object)
            objects.append(service)
        image, metadata = link(objects, relocations=True)
        if not include_test_worker and any(name.startswith("fpl_test_") for name in metadata["exports"]):
            raise ValueError("A continuous test worker was linked into the card")
        if lut_service_object is not None and any(
            not 0 <= metadata["exports"].get(name, -1) < len(image) for name in lut_service_entries
        ):
            raise ValueError("LUT service entry points did not link into the owned resident")
        if lut_boot_handoff:
            export = metadata["exports"].get("fpl_lut_boot_mode", -1)
            if (not 0 <= export <= len(image) - 4 or
                    struct.unpack_from("<I", image, export) != (lut_boot_mode,)):
                raise ValueError("The offline resident has an unexpected LUT boot mode")
        if display_hooks:
            verify_display_fallbacks(image, metadata)
        if display_boot_image is not None:
            start = metadata["exports"]["fpl_card_display_image"]
            end = metadata["exports"]["fpl_card_display_image_end"]
            if start % 4 or image[start:end] != display_boot_image:
                raise ValueError("The resident lost the embedded display boot module")
        if hdr_boot_image is not None:
            start = metadata["exports"]["fpl_card_hdr_image"]
            end = metadata["exports"]["fpl_card_hdr_image_end"]
            if start % 4 or image[start:end] != hdr_boot_image:
                raise ValueError("The resident lost the embedded HDR boot module")
        if hdr_menu_asset is not None:
            start = metadata["exports"]["fpl_card_hdr_menu_asset"]
            end = metadata["exports"]["fpl_card_hdr_menu_asset_end"]
            if start % 4 or image[start:end] != hdr_menu_asset:
                raise ValueError("The resident lost the separate HDR menu data")
            start = metadata["exports"]["fpl_card_hdr_icons"]
            end = metadata["exports"]["fpl_card_hdr_icons_end"]
            if start % 4 or image[start:end] != hdr_menu_icons:
                raise ValueError("The resident lost the HDR image pack")
        owned = owned_payload(image, metadata, stage, compiler, boot_record=boot_record)
        symbols = (json.dumps(metadata, indent=2) + "\n").encode("ascii")
        digest = sha256(image).hexdigest()
        receipt = {
            "model": "Sigma fp L", "firmware": "3.02",
            "component": "usb-resident-core", "compiler_flags": flags,
            "version": BUILD_VERSION + ("-display-hooks" if display_hooks else "") +
                       ("-hdr-boot" if hdr_boot_image is not None else "") +
                       ("-color-journal" if color_hooks else "") + ("-file-views" if file_views else "") +
                       ("-lut-boot-trial" if lut_boot_trial else "-lut-boot-preflight" if lut_boot_preflight else
                        "-lut-boot-handoff" if lut_boot_handoff else ""),
            "display_hooks": display_hooks,
            "continuous_test_worker": include_test_worker,
            "live_icon_state_sha256": sha256(icon_state).hexdigest() if icon_state is not None else None,
            "color_tile_sha256": sha256(color_tile).hexdigest() if color_tile is not None else None,
            "source_sha256": {name: sha256(data).hexdigest() for name, data in inputs.items()},
            "image_sha256": digest, "matches_v3_reference": digest == EXPECTED_IMAGE,
            "owned_payload_sha256": sha256(owned).hexdigest(),
            "link_metadata_sha256": sha256(symbols).hexdigest(),
            "camera_acceptance": "pending",
            "scope": "Resident and owned boot entry; requires the shared load chain",
        }
        if display_boot_image is not None:
            receipt["display_boot_sha256"] = sha256(display_boot_image).hexdigest()
        if hdr_geometry:
            receipt["hdr_geometry_diagnostic"] = True
        if hdr_strength_menu:
            receipt["hdr_strength_menu"] = True
        if hdr_boot_image is not None:
            receipt["hdr_boot_sha256"] = sha256(hdr_boot_image).hexdigest()
        if hdr_menu_asset is not None:
            receipt["hdr_menu_asset_sha256"] = sha256(hdr_menu_asset).hexdigest()
            receipt["hdr_menu_icons_sha256"] = sha256(hdr_menu_icons).hexdigest()
        if color_hooks:
            receipt["color_hooks"] = True
        if file_views:
            receipt["color_file_views"] = True
        if lut_service_object is not None:
            receipt["lut_loader_services"] = {
                "object_sha256": sha256(lut_service_object).hexdigest(),
                "entries": {name: metadata["exports"][name] for name in lut_service_entries},
                "boot_connected": lut_boot_handoff,
                "autostart": lut_boot_trial,
                "read_only_preflight": lut_boot_preflight,
            }
        output.mkdir()
        try:
            (output / "resident.bin").write_bytes(image)
            (output / "resident-owned.bin").write_bytes(owned)
            (output / "symbols.json").write_bytes(symbols)
            (output / "build.json").write_text(json.dumps(receipt, indent=2) + "\n")
            for obj in objects:
                shutil.copyfile(obj, output / obj.name)
        except OSError:
            shutil.rmtree(output)
            raise
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New local build directory")
    parser.add_argument("--compiler", default="clang")
    parser.add_argument("--firmware", type=Path, help="Local fp L 3.02 MAIN image for boot restore data")
    parser.add_argument("--display-hooks", action="store_true",
                        help="Build the optional resident display entry hooks")
    parser.add_argument("--hdr-boot", type=Path, metavar="FPM",
                        help="Embed an Ultra HDR FPM1 module to load automatically at boot (requires non-test build)")
    parser.add_argument("--color-hooks", action="store_true",
                        help="Include the experimental LUT restoration journal profile; requires --display-hooks")
    parser.add_argument("--fpsup-file-views", nargs=2, type=Path, metavar=("FPSUP", "MAIN"),
                        help="Build the upstream COLOR resource entry; requires --color-hooks")
    parser.add_argument("--live-icon-state", type=Path,
                        help="Retain the generated LUT icon state for the resident lifetime")
    parser.add_argument("--color-tile", type=Path, help="Use the generated LUT tile for the added COLOR row")
    parser.add_argument("--lut-loader-services", type=Path,
                        help="Link the offline LUT service object into the owned resident")
    parser.add_argument("--lut-boot-handoff", action="store_true",
                        help="Link the offline LUT task handoff with autostart disabled")
    parser.add_argument("--lut-boot-preflight", action="store_true",
                        help="Read and verify LUT resources and report the result without activating LUT")
    args = parser.parse_args()
    try:
        file_views = (args.fpsup_file_views[0], args.fpsup_file_views[1].read_bytes()) if args.fpsup_file_views else None
        receipt = build(args.output, args.compiler, args.display_hooks, args.color_hooks, file_views,
                        args.live_icon_state.read_bytes() if args.live_icon_state else None,
                        args.color_tile.read_bytes() if args.color_tile else None,
                        lut_loader_services=args.lut_loader_services, lut_boot_handoff=args.lut_boot_handoff,
                        lut_boot_preflight=args.lut_boot_preflight,
                        hdr_boot_image=args.hdr_boot.read_bytes() if args.hdr_boot else None,
                        include_test_worker=(args.hdr_boot is None),
                        firmware=args.firmware.read_bytes() if args.firmware else None)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build the USB resident: {exc}\n")
    print(f"Built resident.bin, SHA-256 {receipt['image_sha256']}")
    print("Matches the v3 reference:", receipt["matches_v3_reference"])


if __name__ == "__main__":
    main()
