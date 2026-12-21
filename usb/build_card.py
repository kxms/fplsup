#!/usr/bin/env python3
"""Build fp L 3.02 USB standard/fast card packages from bundled source."""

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
from compose import apply_fast_start, MODEL, FIRMWARE, build_fast_variant, verify_package, verify_startup_pair, write_package
from display.arm_link import link
from display.verify_bindings import FPL_HASH, verify_display_methods
from startup.accelerated_profile import (AUTORUN_CALL, AUTORUN_ENTRY, AUTORUN_STOCK, INSTANT_ENTRY_OFFSET,
                                         AUTORUN_LINE, AUTORUN_POP, AUTORUN_TABLE,
                                         COMBINED_WARM_ENTRY,
                                         LEGACY_SETTINGS_LOADER_BYTES, LEGACY_SETTINGS_LOADER_CHECKSUM,
                                         LEGACY_SETTINGS_LOADER_MAGIC,
                                         PARKED_END, PARKED_LOADER, PARKED_PAYLOAD, PARKED_RECORD,
                                         PARKED_RECORD_BYTES, PARKED_SOURCE, SETTINGS_STORE, SETTINGS_STORE_BYTES,
                                         STORE_BOOTSTRAP, STORE_FINISH, STORE_HELPER_BYTES, arm_branch,
                                         verify_combined_warm_span, verify_combined_handoff,
                                         verify_parked_profile, verify_settings_profile)
from startup.fpl302_profile import BOOT, ECHO, SLOT, restore_profile
from build_resident import build as build_resident, BUILD_VERSION


EXPECTED_FILES = {
    "AutoRun.txt": "488e57d50f8e104d37032e373924a2eeff37c71319b4d164a3423f738f1d0dc2",
    "fpSup.BIN": "fc6d2237e080f1e39543d4267dff2acfc99f38824f239bfcf06db05dd1be7ac1",
}


def assemble(source, defines, compiler):
    with tempfile.TemporaryDirectory() as directory:
        obj = Path(directory) / "loader.o"
        subprocess.run([compiler, "--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
                        "-x", "assembler-with-cpp", *("-D" + value for value in defines),
                        "-c", str(source), "-o", str(obj)], check=True)
        code, metadata = link([obj], relocations=True)
        if any(fix["type"] not in (28, 29) or not fix["movable"]
               for fix in metadata["relocations"]):
            raise ValueError("Shared loader contains a non-relative reference")
        return code


def make_card(firmware, owned, shared, compiler, display_hooks=False, color_hooks=False, file_views=False,
              *, instant_start=False, settings_fast_start=False, lcd_restore=False, hdr_geometry=False,
              extended_exposure=False):
    combined = instant_start and settings_fast_start
    parked = instant_start or settings_fast_start
    if sha256(firmware).hexdigest() != FPL_HASH:
        raise ValueError("Expected the exact fp L 3.02 MAIN image")
    if display_hooks:
        verify_display_methods(firmware)
    if settings_fast_start:
        verify_settings_profile(firmware)
    elif instant_start:
        verify_parked_profile(firmware)
    if combined:
        verify_combined_warm_span(firmware)

    def stock(address, size):
        offset = address - 0xc0000000
        if address % 4 or not size or size % 4 or offset < 0 or offset + size > len(firmware):
            raise ValueError("Invalid stock restoration span")
        return firmware[offset:offset + size]

    restore_sites, journal_bytes = restore_profile(display_hooks, color_hooks, file_views, lcd_restore,
                                                   hdr_geometry=hdr_geometry, extended_exposure=extended_exposure)
    occupied = []
    for address, size in restore_sites:
        stock(address, size)
        if any(address < end and address + size > start for start, end in occupied):
            raise ValueError("Overlapping stock restoration spans")
        occupied.append((address, address + size))
    if restore_sites[-3:] != ((BOOT, 408), (ECHO, 80), (SLOT, 4)):
        raise ValueError("Borrowed loader restore order changed")
    if journal_bytes != 4 + sum(8 + size for _, size in restore_sites):
        raise ValueError("Resident restoration journal differs from the card layout")
    if instant_start and any(AUTORUN_CALL < end and AUTORUN_CALL + 4 > start for start, end in occupied):
        raise ValueError("Warm AutoRun handoff overlaps a boot journal entry")
    stage2_flags = ["FPL302_COLD", "LH_RESTORE", "FPL_AUX_RESTORE_SYNC", "FPL_PACKAGE_STOCK_BACKUPS"]
    if display_hooks:
        stage2_flags.append("FPL_DISPLAY_GUI_IDLE")
    if parked:
        stage2_flags += ["FPL_PARKED_BOOT", f"FPL_BOOT_RECORD={PARKED_RECORD:#x}"]
    if instant_start:
        instant_entry = COMBINED_WARM_ENTRY if combined else PARKED_LOADER + INSTANT_ENTRY_OFFSET
        stage2_flags += ["LOADER_HOOK",
                         f"FPL_AUTORUN_CALL={AUTORUN_CALL:#x}", f"FPL_AUTORUN_STOCK={AUTORUN_STOCK:#x}",
                         f"LH_ENTRY_AT={instant_entry:#x}", "LH_ENTRY_WORD=0xe92d4013",
                         f"LH_BL={arm_branch(AUTORUN_CALL, instant_entry, link=True):#x}"]
    payload_name = ("FPLBOTH.BIN" if combined else "FPLFAST.BIN" if settings_fast_start else
                    PARKED_PAYLOAD if instant_start else "fpSup.BIN")
    loader_at = PARKED_LOADER if parked else BOOT

    def build_loader(capacity):
        flags = ["FPL302_COLD", f"BOOT_BASE={loader_at:#x}", f"READ_CAP={capacity}",
                 f'BIN_PATH="\\\\{payload_name}"']
        if parked:
            flags.append(f"FPL_BOOT_RECORD={PARKED_RECORD:#x}")
        if instant_start and not combined:
            flags += [f"FPL_INSTANT_OFFSET={INSTANT_ENTRY_OFFSET:#x}", f"FPL_AUTORUN_ENTRY={AUTORUN_ENTRY:#x}",
                      f"FPL_BOOT_SOURCE={PARKED_SOURCE:#x}"]
        if settings_fast_start:
            flags.append("FPL_FAST_GUARD")
        return assemble(shared / "loader.S", flags, compiler)

    if settings_fast_start:
        stage_max_bytes = len(owned) + sum(size for _, size in restore_sites) + 8 * (len(restore_sites) + 3) + 0x2000
        # Keep the tested saved-loader identity when a test/feature subset gets
        # smaller. Changing READ_CAP also changes its stored magic/checksum;
        # the current settings store intentionally refuses unknown owners.
        capacity = max(0x100000 if combined else 0x1000, 1 << (stage_max_bytes - 1).bit_length())
        if capacity > 0x400000:
            raise ValueError("Card exceeds the staging memory budget")
        loader = build_loader(capacity)
        if not loader or len(loader) > SETTINGS_STORE_BYTES - 4 or len(loader) % 4:
            raise ValueError("Cold loader exceeds its saved settings span")
        magic = int.from_bytes(sha256(loader).digest()[:4], "big")
        if not magic:
            raise ValueError("Invalid settings loader identity")
        checksum = 0x811C9DC5
        for (word,) in struct.iter_unpack("<I", loader):
            checksum = ((checksum ^ word) * 0x01000193) & 0xffffffff
        helper = shared / "fast_fpl302.S"
        echo_flags = [f"FPL_ECHO_SLOT={SLOT:#x}", f"FPL_ECHO_STOCK={ECHO:#x}"]
        binding_flags = [f"FPL_AUTORUN_TABLE={AUTORUN_TABLE:#x}", f"FPL_AUTORUN_LINE={AUTORUN_LINE:#x}"]
        settings_flags = [*echo_flags, f"FPL_SETTINGS_STORE={SETTINGS_STORE:#x}", f"FPL_STORE_MAGIC={magic:#x}",
                          f"FPL_STORE_LEN={len(loader)}", f"FPL_STORE_CHECK={checksum:#x}",
                          f"FPL_PARKED_LOADER={PARKED_LOADER:#x}", f"FPL_BOOT_SOURCE={PARKED_SOURCE:#x}",
                          f"FPL_BOOT_RECORD={PARKED_RECORD:#x}"]
        bootstrap = assemble(helper, settings_flags, compiler)
        finish = assemble(helper, [*echo_flags, *binding_flags, "FPL_FAST_FINISH",
                                   f"FPL_AUTORUN_POP={AUTORUN_POP:#x}"], compiler)
        clear_settings = assemble(helper, [*settings_flags, "FPL_FAST_CLEAR"], compiler)
        if any(len(code) > STORE_HELPER_BYTES for code in (bootstrap, finish, clear_settings)):
            raise ValueError("Cold settings helper exceeds its verified span")
        stage2_flags += [*binding_flags, "STORE_PROVISION", "ARM_ABORT",
                         f"STORE={SETTINGS_STORE:#x}", f"STORE_MAGIC={magic:#x}", f"STORE_LEN={len(loader)}",
                         f"LOADER_BASE={PARKED_LOADER:#x}", f"ABORT_AT={STORE_FINISH:#x}",
                         f"ECHO_SLOT={SLOT:#x}", f"FPL_BOOT_SOURCE={PARKED_SOURCE:#x}"]
        if combined and len(loader) == LEGACY_SETTINGS_LOADER_BYTES:
            stage2_flags += [f"FPL_LEGACY_STORE_MAGIC={LEGACY_SETTINGS_LOADER_MAGIC:#x}",
                             f"FPL_LEGACY_STORE_CHECK={LEGACY_SETTINGS_LOADER_CHECKSUM:#x}"]
    if combined:
        stub = assemble(shared / "instant_fpl302.S",
                        [f"BOOT_BASE={PARKED_LOADER:#x}", f"FPL_WARM_STUB_AT={instant_entry:#x}",
                         f"FPL_BOOT_RECORD={PARKED_RECORD:#x}", f"FPL_BOOT_SOURCE={PARKED_SOURCE:#x}",
                         f"FPL_AUTORUN_ENTRY={AUTORUN_ENTRY:#x}", "FPL_WARM_FRESH_RESULT"], compiler)
        if loader_at + len(loader) != instant_entry or len(stub) != PARKED_END - instant_entry:
            raise ValueError("Combined warm entry exceeds its parked span")
        verify_combined_handoff(loader, stub)
        stage2_flags.append(f"FPL_WARM_SECTION={instant_entry:#x}")
    stage2 = assemble(shared / "stage2.S", stage2_flags, compiler)
    sections = [(0, stage2), (0, owned)]
    sections.extend((address, stock(address, size)) for address, size in restore_sites)
    if settings_fast_start:
        sections.append((STORE_FINISH, finish))
    if combined:
        sections.append((instant_entry, stub))
    expected_backups = {(address,size):stock(address,size) for address,size in restore_sites}
    exemptions = {STORE_FINISH} if settings_fast_start else set()
    if combined: exemptions.add(instant_entry)
    for address,content in sections:
        if not address or address in exemptions: continue
        if expected_backups.get((address,len(content))) != content:
            raise ValueError("Journal source is not a declared stock backup")
    if not owned or any(len(data) % 4 for _, data in sections):
        raise ValueError("Card sections must be nonempty and word aligned")
    data_start = 16 + 8 * len(sections)
    entry = data_start + len(stage2)
    blob = (struct.pack("<4I", 0x4e494256, len(sections), entry,
                        sum(len(data) for _, data in sections)) +
            b"".join(struct.pack("<2I", address, len(data)) for address, data in sections) +
            b"".join(data for _, data in sections))
    if not settings_fast_start:
        capacity = max(0x1000, 1 << (len(blob) - 1).bit_length())
        loader = build_loader(capacity)
    if not len(blob) <= capacity <= 0x400000:
        raise ValueError("Card exceeds the staging memory budget")
    blob += bytes(capacity - len(blob))
    if instant_start:
        if not combined:
            stub = loader[INSTANT_ENTRY_OFFSET:]
        if (len(loader) > PARKED_END - PARKED_LOADER or len(stub) < 8 or
                struct.unpack_from("<I", stub)[0] != 0xe92d4013 or
                struct.unpack_from("<I", stub, len(stub) - 4)[0] !=
                arm_branch(instant_entry + len(stub) - 4, AUTORUN_ENTRY, link=False)):
            raise ValueError("Unexpected fp L warm loader layout or fallback")
    elif not settings_fast_start and len(loader) > 408:
        raise ValueError("Shared loader exceeds the borrowed boot span")
    echo = (struct.pack("<8I", 0xe92d4010, 0xe1a0400d, 0xe3cdd007, 0xe30ac090,
                        0xe34cc03f, 0xe12fff3c, 0xe1a0d004, 0xe8bd8010) +
            struct.pack("<12I", 0x32424846, *([0] * 11)))

    def put(lines, address, data):
        for offset in range(0, len(data), 4):
            word = struct.unpack_from("<I", data, offset)[0]
            lines.append(f"mem set 0x{address + offset:08X} 0x{word:08X}")

    def publish(lines):
        lines.append("echo")
        put(lines, SLOT, struct.pack("<I", 0xc000eabc))
        lines.append("echo")
        put(lines, SLOT, stock(SLOT, 4))

    def restore(lines):
        put(lines, SLOT, struct.pack("<I", 0xc000e91c))
        put(lines, BOOT, stock(BOOT, 408))
        put(lines, ECHO, stock(ECHO, 80))
        publish(lines)

    lines, recovery = ["ctrl sleep 2000"], ["ctrl sleep 2000"]
    if settings_fast_start:
        # The instrumented helper observes the previous result/phase first,
        # then invalidates result before BOTH cache validation and fallback.
        put(lines, SLOT, struct.pack("<I", 0xc000e91c))
        put(lines, STORE_BOOTSTRAP, bootstrap)
        publish(lines)
        put(lines, SLOT, struct.pack("<I", STORE_BOOTSTRAP))
        lines.extend(("echo", "echo"))
        put(recovery, SLOT, struct.pack("<I", 0xc000e91c))
        put(recovery, STORE_BOOTSTRAP, clear_settings)
        publish(recovery)
        put(recovery, SLOT, struct.pack("<I", STORE_BOOTSTRAP))
        recovery.append("echo")
    put(lines, SLOT, struct.pack("<I", 0xc000e91c))
    put(lines, loader_at, loader)
    if parked:
        publish(lines)
        put(lines, PARKED_SOURCE, struct.pack("<I", 1))
        put(lines, SLOT, struct.pack("<I", loader_at))
        lines.append("echo")
        put(lines, SLOT, stock(SLOT, 4))
        lines.append(f"mem save \\HDRBOOT.BIN {PARKED_RECORD:#010x},,{PARKED_RECORD_BYTES:#x}")
        if instant_start:
            put(recovery, AUTORUN_CALL, struct.pack("<I", AUTORUN_STOCK))
    else:
        put(lines, ECHO, echo)
        publish(lines)
        lines.extend(("echo", "mem save \\HDRBOOT.BIN 0xC03D9BD8,,0x30"))
        restore(lines)
    restore(recovery)
    files = {"AutoRun.txt": ("\n".join(lines) + "\n").encode("ascii"), payload_name: blob}
    return files, ("\n".join(recovery) + "\n").encode("ascii"), {
        "entry_offset": entry, "stage2_bytes": len(stage2), "loader_bytes": len(loader),
        "read_capacity": capacity, "journal_bytes": journal_bytes,
        "sections": [{"address": address, "bytes": len(data)} for address, data in sections],
    }


def read_fpsup_home(home_card):
    from lut.build_manager_page import validate_resource
    from lut.prepare_upstream_runtime import REFERENCE_REVISIONS

    path = "fpSup/UI/FPSUP.BIN"
    home = (home_card / path).read_bytes()
    receipt = json.loads((home_card / "fpl-upstream-loader.json").read_text())
    entry = {"path": path, "sha256": sha256(home).hexdigest(), "bytes": len(home)}
    if (receipt["upstream_commit"] != REFERENCE_REVISIONS["0.1.0test"] or
            receipt["fp_l_main_sha256"] != FPL_HASH or entry not in receipt["package_files"]):
        raise ValueError("The fp L homepage does not match its pinned build receipt")
    validate_resource(home)
    if (home[52:64].split(b"\0", 1)[0] != b"TransFtTab" or
            b"FT_Go\0" not in home or b"FT_GO__________________________\0" not in home):
        raise ValueError("The fp L homepage is missing its upstream page request")
    return path, home


def read_lut_boot_files(services, runtime, library, colshare, home_card, manager):
    from lut.build_runtime_fixture import verify_fixture, verify_sup_header
    from lut.prepare_upstream_runtime import REFERENCE_REVISIONS

    revision = REFERENCE_REVISIONS["0.1.10test"]
    lut, color = library.read_bytes(), manager.read_bytes()
    runtime_receipt = verify_fixture(runtime, lut, color)
    if (runtime_receipt["upstream_commit"] != revision or
            runtime_receipt["target"] != "fp-l-partial-offline" or
            runtime_receipt["firmware_sha256"].get("fp_l_main") != FPL_HASH):
        raise ValueError("Expected the pinned fp L 3.02 LUT runtime and manager resource")

    cols = (colshare / "colshare.blob").read_bytes()
    cols_header = verify_sup_header(cols, 0x534c4f43)
    cols_receipt = json.loads((colshare / "colshare.json").read_text())
    if cols_receipt.get("color_profile") != runtime_receipt.get("color_profile"):
        raise ValueError("LUT and COL-Share must use the same color profile")
    cols_facts = cols_receipt["packed"]
    if (cols_receipt["upstream_commit"] != revision or
            cols_facts["sha256"] != sha256(cols).hexdigest() or
            (cols_facts["file_bytes"], cols_facts["block_bytes"], cols_facts["version_word"]) !=
            (len(cols), cols_header[3], cols_header[6]) or cols_facts["max_rows"] != 12):
        raise ValueError("COL-Share does not match its pinned build receipt")

    home_path, home = read_fpsup_home(home_card)

    cols_name, lut_name = "COL-Share_v0.0.1test.BIN", "LUT_v0.1.10test.BIN"
    if cols_facts["file"] != cols_name or verify_sup_header(lut, 0x3454554c)[6] != 0x0000010a:
        raise ValueError("LUT SUP versions do not match the resident boot paths")
    service = (services / "loader-services.o").read_bytes()
    if any(name.encode("ascii") + b"\0" not in service for name in (cols_name, lut_name)):
        raise ValueError("The resident service expects different LUT SUP filenames")
    files = {f"fpSup/{cols_name}": cols, f"fpSup/{lut_name}": lut,
             home_path: home, "fpSup/UI/COLOR.BIN": color}
    return files, {"upstream_commit": revision, "runtime_sha256": runtime_receipt["linked_sha256"],
                   "cinemadng_gain_rule": runtime_receipt.get("cinemadng_gain_rule", "unrecorded")}


def build(firmware_path, output, compiler="clang", display_hooks=False, color_hooks=False, fpsup=None,
          icon_state=None, color_tile=None, *, lut_offline=None, lut_boot_preflight=False,
          lut_boot_trial=False, lut_boot_full_trial=False, instant_start=False, settings_fast_start=False,
          release_profile=False, display_boot=None, hdr_boot=None, hdr_menu_asset=None, hdr_menu_icons=None,
          hdr_fpsup_menu=None, zoom_fpsup_menu=None, zoom_retain_card_lut=False, hdr_retain_card_lut=False, photo_features="both",
          components_only=False):
    if sum((lut_boot_preflight, lut_boot_trial, lut_boot_full_trial)) > 1:
        raise ValueError("Choose only one LUT boot mode")
    explicit_lut_boot = lut_boot_trial or lut_boot_full_trial
    retain_lut = zoom_retain_card_lut or hdr_retain_card_lut
    lut_autostart = explicit_lut_boot or retain_lut
    if retain_lut and (not (zoom_fpsup_menu or hdr_fpsup_menu) or lut_offline or
                        lut_boot_preflight or explicit_lut_boot):
        raise ValueError("Retaining installed LUTs requires a feature menu and no replacement LUT pair")
    if zoom_fpsup_menu and not (lut_offline or zoom_retain_card_lut):
        raise ValueError("Photo zoom test cards must include LUTs or retain the installed LUT pair")
    startup_variant = ("combined" if instant_start and settings_fast_start else "instant" if instant_start else
                       "settings-fast" if settings_fast_start else None)
    if (lut_boot_preflight or lut_autostart) and lut_offline is None and not retain_lut:
        raise ValueError("LUT boot preflight and trial require the offline LUT resources")
    if hdr_menu_asset and not (release_profile and display_hooks and display_boot and hdr_boot):
        raise ValueError("HDR menu data requires the display and HDR boot components")
    if hdr_fpsup_menu and (not hdr_menu_asset or (lut_offline and not lut_autostart)):
        raise ValueError("HDR Strength requires the HDR quality menu and bootable LUTs when selected")
    if zoom_fpsup_menu and (not (release_profile and display_hooks and display_boot and hdr_boot)
                           or (lut_offline and not lut_autostart)):
        raise ValueError("Photo zoom menu requires matching boot modules and bootable fpSup resources")
    if hdr_fpsup_menu and zoom_fpsup_menu and tuple(map(Path.resolve, hdr_fpsup_menu)) != tuple(map(Path.resolve, zoom_fpsup_menu)):
        raise ValueError("HDR and Hybrid Zoom must use the same fpSup service and home page")
    if output.exists():
        raise ValueError("Choose a new output directory")
    firmware = firmware_path.read_bytes()
    if sha256(firmware).hexdigest() != FPL_HASH:
        raise ValueError("Expected the exact fp L 3.02 MAIN image")
    source = Path(__file__).resolve().parents[1]
    shared = source / "startup/shared"
    lut_files = {}
    lut_services = None
    if lut_offline is not None:
        if not display_hooks or color_hooks or fpsup or icon_state or color_tile:
            raise ValueError("The offline LUT card requires display hooks and its own COLOR resources")
        lut_files, lut_runtime = read_lut_boot_files(*lut_offline)
        lut_services = lut_offline[0]
        if lut_boot_trial and lut_runtime["cinemadng_gain_rule"] != "disabled":
            raise ValueError("The photo LUT boot trial requires the still-photo runtime")
        if lut_boot_full_trial and lut_runtime["cinemadng_gain_rule"] != "upstream":
            raise ValueError("The full LUT boot trial requires the upstream CinemaDNG gain rule")
    home_files = {}
    if hdr_fpsup_menu or zoom_fpsup_menu:
        services, home_card = hdr_fpsup_menu or zoom_fpsup_menu
        home_path, home = read_fpsup_home(home_card)
        if lut_services and (services.resolve() != lut_services.resolve() or lut_files[home_path] != home):
            raise ValueError("HDR Strength and LUT must use the same fpSup loader and home page")
        lut_services = services
        photo_home = services / "photo-home.bin"
        if photo_home.exists():
            from lut.build_manager_page import validate_resource
            if lut_files or sha256(home).hexdigest() != "19ea6cd0d7f5acd2f2227b2350223185e4d7a477ba648cf8ce1e082c530c670f":
                raise ValueError("Expected the pinned installed-LUT home resource")
            home = photo_home.read_bytes()
            validate_resource(home)
            if sha256(home).hexdigest() != "624a22d3828707e8c39cbf9aa560da911d6b95f5778ca66789b7a22f6e4d94a4":
                raise ValueError("Native photo page revision mismatch")
        home_files[home_path] = home
    with tempfile.TemporaryDirectory() as directory:
        stage = Path(directory)
        file_views = (fpsup, firmware) if fpsup else None
        resident = build_resident(stage / "resident-build", compiler, display_hooks, color_hooks, file_views,
                                  icon_state.read_bytes() if icon_state else None,
                                  color_tile.read_bytes() if color_tile else None,
                                  lut_loader_services=lut_services, lut_boot_handoff=bool(lut_files or home_files),
                                  lut_boot_preflight=lut_boot_preflight,
                                  lut_boot_trial=lut_autostart,
                                  boot_record=PARKED_RECORD if startup_variant else None,
                                  include_test_worker=not release_profile,
                                  display_boot_image=display_boot.read_bytes() if display_boot else None,
                                  hdr_boot_image=hdr_boot.read_bytes() if hdr_boot else None,
                                  firmware=firmware,
                                  hdr_menu_asset=hdr_menu_asset.read_bytes() if hdr_menu_asset else None,
                                  hdr_menu_icons=hdr_menu_icons.read_bytes() if hdr_menu_icons else None,
                                  hdr_strength_menu=bool(hdr_fpsup_menu), zoom_menu=bool(zoom_fpsup_menu),
                                  photo_features=photo_features)
        owned = (stage / "resident-build/resident-owned.bin").read_bytes()
        files, recovery, layout = make_card(firmware, owned, shared, compiler, display_hooks, color_hooks,
                                           bool(fpsup), instant_start=instant_start,
                                           settings_fast_start=settings_fast_start,
                                           lcd_restore=resident.get("native_zoom_lcd", False),
                                           hdr_geometry=resident.get("hdr_geometry_diagnostic", False),
                                           extended_exposure=resident.get("photo_zoom_capture", False))
        files.update(lut_files)
        files.update(home_files)
        for name, data in files.items():
            path = stage / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        (stage / "Recovery").mkdir()
        (stage / "Recovery/AutoRun.txt").write_bytes(recovery)
        hashes = {name: sha256(data).hexdigest() for name, data in files.items()}
        source_paths = (
            "usb/build_card.py", "usb/build_resident.py", "compose.py", "display/arm_link.py",
            "display/verify_bindings.py", "startup/prepare_fast_autorun.py",
            "startup/fpl302_profile.py", "startup/shared/loader.S",
            "startup/shared/loader_fpl302.S", "startup/shared/stage2.S",
            "startup/decode_boot_record.py", "usb/resident/loader_owned.S")
        if startup_variant:
            source_paths += ("startup/accelerated_profile.py", "startup/shared/instant_fpl302.S")
        if settings_fast_start:
            source_paths += ("startup/shared/fast_fpl302.S",)
        if display_hooks:
            source_paths += (
                "usb/resident/aux/aux_resident_display.c",
                "usb/resident/aux/aux_resident_display_entries.S",
                "usb/resident/aux/aux_resident_display_gates.c",
                "usb/resident/fpl-usb-debug/module.c",
                "usb/resident/fpl-usb-debug/owned_task_api.h", "display/module.c",
                "display/build_module.py", "display/callback.S")
        if fpsup:
            source_paths += ("lut/upstream_file_views.py", "usb/resident/aux/aux_resident_install.c")
        if lut_services:
            source_paths += ("lut/build_loader_services.py", "lut/home_groups.h", "lut/build_photo_pages.py",
                             "lut/fpl_v4_adapter.h", "lut/fpl_v4_lut_pair.inc")
        if lut_files:
            source_paths += ("lut/build_runtime_fixture.py", "lut/build_manager_page.py",
                             "lut/build_loader_services.py", "lut/build_upstream_colshare.py",
                             "lut/fpl_v4_adapter.h", "lut/fpl_v4_lut_pair.inc")
        if hdr_boot:
            source_paths += (
                "usb/resident/fpl-usb-debug/module.c",
                "usb/resident/fpl-usb-debug/owned_task_api.h",
                "hdr/plugin_main.c", "hdr/uhdr_gainmap.c", "hdr/uhdr_gainmap.h",
                "hdr/uhdr_jpeg_enc.c", "hdr/uhdr_jpeg_enc.h", "hdr/uhdr_math.h",
                "hdr/uhdr_mux.c", "hdr/uhdr_mux.h", "hdr/vfp_trampoline.S",
                "hdr/build_hdr_plugin.py", "hdr/strength.h", "hdr/still_output.h")
        if resident.get("hdr_geometry_diagnostic"):
            source_paths += ("hdr/geometry_alignment.c", "hdr/geometry_alignment.h", "hdr/geometry_control.h",
                             "hdr/capture_geometry.c", "hdr/capture_geometry.h", "hdr/still_output.h",
                             "usb/resident/fpl-usb-debug/hdr_geometry_report.h")
        if hdr_fpsup_menu or zoom_fpsup_menu:
            source_paths += ("lut/fpl_v4_adapter.h", "lut/fpl_v4_lut_pair.inc")
        if zoom_fpsup_menu:
            source_paths += ("zoom/settings.h", "zoom/settings_io.c", "zoom/hybrid_zoom.h",
                             "zoom/hybrid_zoom.c", "zoom/native_still.h")
        if resident.get("photo_zoom_capture"):
            source_paths += ("hdr/photo_capture_plan.c", "hdr/photo_capture_plan.h", "hdr/native_bayer_outputs.h",
                             "hdr/build_photo_zoom_card.py")
        if hdr_menu_asset:
            source_paths += ("display/hdr_quality_profile.h", "display/menu_native.c",
                             "hdr/capture_menu_asset.c", "hdr/capture_menu_asset.h",
                             "hdr/capture_menu_pages.c", "hdr/capture_menu_pages.h",
                             "hdr/capture_modes.c", "hdr/capture_modes.h", "hdr/rebase_quality_pages.py",
                             "hdr/build_quality_icons.py")
        source_hashes = {name: sha256((source / name).read_bytes()).hexdigest()
                         for name in source_paths}
        # Include every resident input that came directly from this checkout,
        # not only the hand-maintained package-level source list above.
        for name, digest in resident["source_sha256"].items():
            repo_path = name if name.startswith("display/") else f"usb/resident/{name}"
            if (source / repo_path).is_file():
                source_hashes[repo_path] = digest
        receipt = {
            "model": MODEL, "firmware": FIRMWARE,
            "components": {"usb-resident-source-offline": {
                "version": resident["version"], "requires": [],
                "source_sha256": source_hashes}},
            "files": hashes,
            "resident_image": {"sha256": resident["image_sha256"],
                               "objects": len(list((stage / "resident-build").glob("*.o"))),
                               "continuous_test_worker": resident["continuous_test_worker"],
                               "verification": "bundled source build"},
        }
        if startup_variant:
            receipt["startup_variant"] = startup_variant
        if display_boot:
            receipt["resident_image"]["display_boot_sha256"] = resident["display_boot_sha256"]
        if hdr_boot:
            receipt["resident_image"]["hdr_boot_sha256"] = resident["hdr_boot_sha256"]
        if resident.get("hdr_geometry_diagnostic"):
            receipt["resident_image"]["hdr_geometry_diagnostic"] = True
        for key in ("native_zoom_lcd", "photo_zoom_capture"):
            if resident.get(key):
                receipt["resident_image"][key] = True
        if hdr_fpsup_menu:
            receipt["resident_image"]["hdr_strength_menu"] = True
        if zoom_fpsup_menu:
            receipt["resident_image"]["zoom_menu"] = True
            receipt["resident_image"]["retains_installed_lut"] = zoom_retain_card_lut
        if retain_lut:
            receipt["resident_image"]["loads_installed_lut"] = True
        if hdr_menu_asset:
            receipt["resident_image"]["hdr_menu_asset_sha256"] = resident["hdr_menu_asset_sha256"]
            receipt["resident_image"]["hdr_menu_icons_sha256"] = resident["hdr_menu_icons_sha256"]
        if lut_files:
            receipt["lut_boot"] = {**resident["lut_loader_services"], **lut_runtime}
        component = {"id": "usb-resident-source-offline", "version": resident["version"],
                     "model": MODEL, "firmware": FIRMWARE, "requires": [], "files": hashes,
                     "source_sha256": source_hashes}
        (stage / "component.json").write_text(json.dumps(component, indent=2) + "\n")
        delay = 0 if resident.get("photo_zoom_capture") and startup_variant == "combined" else 1000
        if components_only:
            fast = dict(receipt, files=hashes.copy())
            entries = files.copy()
            apply_fast_start(fast, entries, firmware_path, delay_ms=delay)
            (stage / "fast-autorun.txt").write_bytes(entries["AutoRun.txt"])
            (stage / "fast-receipt.json").write_text(json.dumps(fast, indent=2) + "\n")
        else:
            write_package(stage / "standard.zip", receipt, files)
            build_fast_variant(stage / "standard.zip", stage / "fast.zip", firmware_path, delay_ms=delay)
            verify_startup_pair(stage / "standard.zip", stage / "fast.zip")
        metadata = {
            "model": MODEL, "firmware": FIRMWARE, "firmware_sha256": FPL_HASH,
            "display_hooks": display_hooks,
            "files": hashes, "matches_v3_reference": hashes == EXPECTED_FILES,
            "camera_acceptance": "pending", "layout": layout,
            "source_sha256": source_hashes,
        }
        if startup_variant:
            metadata["startup_variant"] = startup_variant
        if color_hooks:
            metadata["color_hooks"] = True
        if icon_state:
            metadata["live_icon_state_sha256"] = resident["live_icon_state_sha256"]
        if color_tile:
            metadata["color_tile_sha256"] = resident["color_tile_sha256"]
        if fpsup:
            metadata["color_file_views"] = True
            metadata["color_file_view_source_sha256"] = resident["source_sha256"]["aux/fv_handler.S"]
        if lut_files:
            metadata["lut_boot"] = receipt["lut_boot"]
        if hdr_menu_asset:
            metadata["hdr_menu_asset_sha256"] = resident["hdr_menu_asset_sha256"]
        (stage / "card-build.json").write_text(json.dumps(metadata, indent=2) + "\n")
        shutil.copytree(stage, output)
    return metadata


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="Local fp L 3.02 MAIN image")
    parser.add_argument("output", type=Path)
    parser.add_argument("--compiler", default="clang")
    parser.add_argument("--release-profile", action="store_true", help="Build without the continuous USB test worker")
    parser.add_argument("--instant-start", action="store_true",
                               help="Build the fp L retained warm-start candidate")
    parser.add_argument("--settings-fast-start", action="store_true",
                               help="Build the fp L saved-settings cold-start candidate")
    parser.add_argument("--display-hooks", action="store_true",
                        help="Use the optional display-entry journal profile")
    parser.add_argument("--display-boot", type=Path, metavar="FPM",
                        help="Embed a display module to load automatically at boot in the release profile")
    parser.add_argument("--hdr-boot", type=Path, metavar="FPM",
                        help="Embed an Ultra HDR module to load automatically at boot in the release profile")
    parser.add_argument("--hdr-menu-asset", type=Path, metavar="HQR",
                        help="Bundle the standalone HDR quality resource alongside the boot components")
    parser.add_argument("--hdr-menu-icons", type=Path, metavar="NBR",
                        help="Bundle the native HDR quality labels in resident storage")
    parser.add_argument("--hdr-fpsup-menu", nargs=2, type=Path, metavar=("SERVICES", "HOME_CARD"),
                        help="Add the HDR Strength list to the fpSup page")
    parser.add_argument("--photo-features", choices=("both", "hdr", "hybrid"), default="both")
    parser.add_argument("--zoom-fpsup-menu", nargs=2, type=Path, metavar=("SERVICES", "HOME_CARD"),
                        help="Add photo hybrid zoom preferences to the fpSup page")
    parser.add_argument("--zoom-retain-card-lut", action="store_true",
                        help="Photo zoom update package: start the installed LUT pair without replacing its files")
    parser.add_argument("--hdr-retain-card-lut", action="store_true",
                        help="Load installed LUT files without replacing LUTs, caches or preferences")
    parser.add_argument("--color-hooks", action="store_true",
                        help="Record COLOR, YGAM and CKNEE originals for recovery; requires --display-hooks")
    parser.add_argument("--fpsup-file-views", type=Path, metavar="FPSUP",
                        help="Build the upstream COLOR resource entry; requires --color-hooks")
    parser.add_argument("--live-icon-state", type=Path,
                        help="Include generated LUT icon state in resident-owned storage")
    parser.add_argument("--color-tile", type=Path, help="Include a generated native LUT COLOR tile")
    parser.add_argument("--lut-offline", nargs=6, type=Path,
                        metavar=("SERVICES", "RUNTIME", "LIBRARY", "COLSHARE", "HOME_CARD", "MANAGER"),
                        help="Assemble the offline LUT resources with camera autostart disabled")
    lut_mode = parser.add_mutually_exclusive_group()
    lut_mode.add_argument("--lut-boot-preflight", action="store_true",
                          help="Report LUT resource reads and arena availability without installing LUT")
    lut_mode.add_argument("--lut-boot-trial", action="store_true",
                          help="Build an experimental card that loads the photo LUT menu at boot")
    lut_mode.add_argument("--lut-boot-full-trial", action="store_true",
                          help="Build an experimental card with the upstream CinemaDNG gain rule")
    parser.add_argument("--components-only", action="store_true")
    args = parser.parse_args()
    try:
        receipt = build(args.firmware, args.output, args.compiler, args.display_hooks, args.color_hooks,
                        args.fpsup_file_views, args.live_icon_state, args.color_tile,
                        lut_offline=args.lut_offline, lut_boot_preflight=args.lut_boot_preflight,
                        lut_boot_trial=args.lut_boot_trial, lut_boot_full_trial=args.lut_boot_full_trial,
                        instant_start=args.instant_start, settings_fast_start=args.settings_fast_start,
                        release_profile=args.release_profile, display_boot=args.display_boot,
                        hdr_boot=args.hdr_boot, hdr_menu_asset=args.hdr_menu_asset,
                        hdr_menu_icons=args.hdr_menu_icons, hdr_fpsup_menu=args.hdr_fpsup_menu,
                        zoom_fpsup_menu=args.zoom_fpsup_menu,
                        zoom_retain_card_lut=args.zoom_retain_card_lut,
                        hdr_retain_card_lut=args.hdr_retain_card_lut, photo_features=args.photo_features,
                        components_only=args.components_only)
    except (OSError, ValueError, KeyError, struct.error, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build the USB card: {exc}\n")
    print("Built card components" if args.components_only else "Built standard.zip and fast.zip")
    print("Matches the v3 reference:", receipt["matches_v3_reference"])


if __name__ == "__main__":
    main()
