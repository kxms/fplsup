#!/usr/bin/env python3
"""Build the experimental fp L display-control FPM from bundled sources."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import sys
import subprocess
import tempfile

from arm_link import link


CORE = ("geometry.c", "preview.c", "memory.c", "observer.c", "controller.c", "menu_settings.c",
        "menu_bridge.c",
        "native_backend.c", "native_lock.c", "runtime.c", "platform.c")
MEMORY = {"memory.c", "observer.c", "native_lock.c", "platform.c",
          "display_slots.c", "display_slots_platform.c"}
FLAGS = ("--target=armv7-none-eabi", "-mcpu=cortex-a9", "-marm",
         "-mfloat-abi=softfp", "-mfpu=vfpv3-d16", "-std=c11", "-O2",
         "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
         "-Wall", "-Wextra", "-Werror")
MEMORY_FLAGS = ("-mfloat-abi=soft", "-mfpu=none", "-fno-vectorize", "-fno-slp-vectorize")
MAGIC = 0x314d5046
MAX_IMAGE_BYTES = 524288
MENU_FEATURES = {"FPL_ScreenFlip": 1, "FPL_DisplayTools": 2, "FPL_TapZoom": 4}


def build(output, compiler="clang", observe_only=False, menu_candidate=None, color_resources=None,
          lut_window_probe=False, upstream_lut=None, lut_from_card=False, icon_state_probe=None,
          bind_icon_variable=False, load_icon_images=False, page_buffer_probe=0, live_pages=None,
          install_live_pages=False, limit_to_menu=False, hdr_menu_assets=None, hdr_menu_main=None,
          hybrid_zoom_preview=False, hybrid_zoom_refresh=False, hybrid_zoom_event=False,
          hybrid_zoom_62k=False, hybrid_zoom_settings=False, hybrid_only=False):
    output = output.resolve()
    if output.exists():
        raise ValueError("Choose a new output directory")
    root = Path(__file__).resolve().parent
    resident_api = root / "../usb/resident/fpl-usb-debug/owned_task_api.h"
    resident_api_text = resident_api.read_text()
    callback_match = re.search(
        r"^#define FPL_RESIDENT_DISPLAY_CALLBACK_COUNT (\d+)u$",
        resident_api_text, re.MULTILINE)
    module_source = (root / "module.c").read_text()
    if not callback_match or "callbacks[FPL_RESIDENT_DISPLAY_CALLBACK_COUNT]" not in module_source:
        raise ValueError("Display module and resident callback ABI are not linked")
    resident_display_callbacks = int(callback_match.group(1))
    if resident_display_callbacks != 3:
        raise ValueError("Unexpected resident display callback ABI")
    if color_resources and (not menu_candidate or (observe_only and not live_pages)):
        raise ValueError("COLOR resource diagnostics require a native menu and the rendering build")
    if lut_window_probe and (not observe_only or not menu_candidate):
        raise ValueError("The LUT window probe requires --observe-only and --menu-candidate")
    if icon_state_probe and (not observe_only or not menu_candidate or lut_window_probe):
        raise ValueError("The icon state probe requires --observe-only and --menu-candidate alone")
    if bind_icon_variable and not icon_state_probe:
        raise ValueError("Icon variable registration requires --icon-state-probe")
    if load_icon_images and not bind_icon_variable:
        raise ValueError("Icon image loading requires --bind-icon-variable")
    if page_buffer_probe and (not icon_state_probe or bind_icon_variable or
                              not 1 <= page_buffer_probe <= 0x300000):
        raise ValueError("Page buffer probing requires the stock icon probe alone and up to 3 MiB")
    if live_pages and (not page_buffer_probe or not color_resources or
                       not (live_pages / "live_lut_page_payload.h").is_file()):
        raise ValueError("Live page rebuilding requires generated pages, COLOR resources and --page-buffer-probe")
    if install_live_pages and not live_pages:
        raise ValueError("Live page installation requires --live-pages")
    if upstream_lut and not color_resources:
        raise ValueError("The LUT runtime requires --color-resources")
    if lut_from_card and not upstream_lut:
        raise ValueError("Card recipe loading requires the upstream LUT runtime")
    if upstream_lut and len(upstream_lut) != (3 if lut_from_card else 4):
        raise ValueError("The LUT build requires upstream, MAIN, DATA and an embedded recipe when selected")
    if hdr_menu_assets and (not hdr_menu_main or not menu_candidate or observe_only or color_resources):
        raise ValueError("HDR menu data needs a verified MAIN and a regular shared-pool Tools candidate")
    if hybrid_only and not (hybrid_zoom_settings and hdr_menu_assets):
        raise ValueError("Hybrid-only display requires the shared photo build")
    if hybrid_zoom_62k and not hybrid_zoom_event:
        raise ValueError("The 6.2K hybrid zoom requires native lens events")
    if hybrid_zoom_settings and not hybrid_zoom_62k:
        raise ValueError("Configurable zoom requires the matching 6.2K photo build")
    if hybrid_zoom_preview and (observe_only or (menu_candidate and not hdr_menu_assets)):
        raise ValueError("The hybrid zoom preview uses the standalone rendering module")
    if hybrid_zoom_refresh and not hybrid_zoom_preview:
        raise ValueError("Hybrid zoom refresh requires the hybrid zoom preview")
    if hybrid_zoom_event and (not hybrid_zoom_preview or hybrid_zoom_refresh):
        raise ValueError("Lens-event zoom requires the hybrid preview without its refresh task")
    sources = CORE + (("menu_resources.c", "menu_native.c") if menu_candidate else ()) + (
        ("display_slots.c", "display_slots_platform.c")
        if menu_candidate and not observe_only else ()
    ) + ("module.c",)
    if hybrid_zoom_preview:
        sources += ("../zoom/hybrid_zoom.c",)
    color_headers = ()
    hdr_menu = None
    if hdr_menu_assets:
        hdr_menu = json.loads((hdr_menu_assets / "manifest.json").read_text())
        sidecar = (hdr_menu_assets / "quality-pages.hqr").read_bytes()
        if (len(sidecar) != hdr_menu["sidecar"]["bytes"] or
                sha256(sidecar).hexdigest() != hdr_menu["sidecar"]["sha256"] or
                not 1 <= hdr_menu["sidecar"]["edit_count"] <= 4096):
            raise ValueError("HDR menu sidecar does not match its manifest")
        sources += ("../lut/color_menu_page.c", "../lut/color_menu_lifecycle.c",
                    "../hdr/capture_menu_pages.c", "../hdr/capture_menu_asset.c", "../hdr/capture_modes.c")
    if color_resources:
        color_resources = Path(color_resources).resolve()
        color_headers = (color_resources / "color_page_payload.h",)
        for path in color_headers:
            if not path.is_file():
                raise ValueError("Build COLOR resources with lut/build_color_menu.py --native-objects")
        sources += ("../lut/color_menu_page.c", "../lut/color_menu_lifecycle.c",
                    "../lut/color_tools_lifecycle.c")
    lut_sources = (
        "../lut/color_selection.c", "../lut/color_menu_native.c",
        "../lut/color_menu_hooks.c", "../lut/color_menu_commit.S",
        "../lut/upstream_lut.c",
        "../lut/v581/work/fpl-isp-sim/hncs-isp-adaptation/sigseq_reference_check.c",
    ) if upstream_lut else ()
    sources += lut_sources
    lut_assets = None
    lut_build_sources = (
        "../lut/build_upstream_lvb.py", "../lut/import_jft.py", "../lut/verify_fpsup_isp.py",
        "../lut/build_color_menu.py", "../lut/upstream_lvb.c", "../lut/upstream_lvb.h",
        "../lut/upstream_colshare.c", "../lut/upstream_colshare.h", "../lut/fpsup_isp_tables.h",
        "../lut/color_selection.h", "../lut/color_menu_native.h", "../lut/color_menu_hooks.h",
        "../usb/resident/fpl-usb-debug/owned_task_api.h",
        "../usb/resident/fpl-device-hdr/loader_api.h",
    ) if upstream_lut else ()
    menu_assets = None
    menu_flags = ()
    candidate_manifest = None
    menu_status_origin = False
    pool_reserve = 0
    if menu_candidate:
        candidate_manifest = json.loads((menu_candidate / "manifest.json").read_text(encoding="utf-8"))
        menu_status_origin = "FPL_ScreenFlip" in candidate_manifest["candidate"].get("rows", {})
        pool_reserve = candidate_manifest["candidate"].get("shared_pool_reserve_bytes", 0)
        if pool_reserve not in (0, 4096):
            raise ValueError("Unexpected shared string pool reserve")
    if limit_to_menu:
        if not menu_candidate:
            raise ValueError("Limiting controls requires a native menu candidate")
        rows = candidate_manifest["candidate"]["rows"]
        if (not rows and not hdr_menu) or not rows.keys() <= MENU_FEATURES.keys():
            raise ValueError("Unexpected Tools rows in selected menu")
        menu_flags = (f"-DFPL_DISPLAY_MENU_FEATURES={sum(MENU_FEATURES[row] for row in rows)}u",)
        page_bytes = (menu_candidate / "tools-page.resource").stat().st_size
    dynamic_tools = bool(limit_to_menu and candidate_manifest["candidate"].get("variants_sha256"))
    icon_probe_assets = None
    with tempfile.TemporaryDirectory() as temp:
        stage = Path(temp)
        objects = []
        hdr_flags = ()
        if hdr_menu:
            sys.path.insert(0, str(root.parent / "lut"))
            from build_color_menu import FIRMWARE_SHA256, page_payload
            firmware = hdr_menu_main.read_bytes()
            if sha256(firmware).hexdigest() != FIRMWARE_SHA256:
                raise ValueError("HDR menu requires the pinned fp L 3.02 MAIN")
            (stage / "color_page_payload.h").write_text(page_payload(firmware), encoding="ascii")
            hdr_flags = ("-I", str(stage))
            profile = stage / "hdr_quality_profile.o"
            subprocess.run([compiler, *FLAGS, "-I", str(root), "-c",
                            str(hdr_menu_assets / "quality-profile.c"), "-o", str(profile)], check=True)
            objects.append(profile)
        for name in sources:
            obj = stage / (Path(name).stem + ".o")
            extra = MEMORY_FLAGS if name in MEMORY or name in lut_sources else ()
            if upstream_lut:
                extra += ("-Os",)
            if dynamic_tools or (hdr_menu and hybrid_zoom_62k):
                extra += ("-DFPL_EXTERNAL_FEATURES",)
            mode = (("-DFPL_DISPLAY_OBSERVE_ONLY",) if observe_only and name == "module.c" else ())
            if menu_status_origin and name in {"runtime.c", "platform.c"}:
                mode += ("-DFPL_DISPLAY_ROTATION_STATUS_ORIGIN_MENU",)
            menu_mode = ("-DFPL_DISPLAY_MENU_NATIVE",) if menu_candidate and name == "module.c" else ()
            if name == "module.c":
                menu_mode += menu_flags
                if hdr_menu:
                    menu_mode += (f"-DFPL_HDR_QUALITY_EDIT_CAPACITY={hdr_menu['sidecar']['edit_count']}",)
            if hybrid_only and name == "module.c":
                menu_mode += ("-DFPL_DISPLAY_HYBRID_ONLY",)
            if hdr_menu and not hybrid_only and name in {"module.c", "display_slots_platform.c"}:
                menu_mode += ("-DFPL_DISPLAY_HDR_QUALITY",)
            if limit_to_menu and name == "menu_resources.c":
                menu_mode += (f"-DFPL_SELECTED_TOOLS_PAGE_BYTES={page_bytes}u",)
            if pool_reserve and name == "menu_resources.c":
                menu_mode += (f"-DFPL_DISPLAY_SHARED_POOL_RESERVE={pool_reserve}u",)
            if lut_window_probe and name == "module.c":
                menu_mode += ("-DFPL_LUT_WINDOW_PROBE",)
            if icon_state_probe and name == "module.c":
                menu_mode += ("-DFPL_ICON_STATE_PROBE",)
                if page_buffer_probe:
                    menu_mode += (f"-DFPL_PAGE_BUFFER_PROBE={page_buffer_probe}",)
                if live_pages:
                    menu_mode += ("-DFPL_REBUILD_LIVE_PAGES", "-I", str(live_pages.resolve()),
                                  "-I", str(root.parent / "lut"))
                    if install_live_pages:
                        menu_mode += ("-DFPL_INSTALL_LIVE_PAGES",)
                if bind_icon_variable:
                    menu_mode += ("-DFPL_ICON_BIND_PROBE",)
                if load_icon_images:
                    menu_mode += ("-DFPL_ICON_IMAGE_PROBE",)
            if upstream_lut and name == "module.c":
                menu_mode += ("-DFPL_LUT_RUNTIME",)
                if lut_from_card:
                    menu_mode += ("-DFPL_LUT_FROM_CARD",)
            if hybrid_zoom_preview:
                mode += ("-DFPL_DISPLAY_HYBRID_ZOOM_PREVIEW",)
            if hybrid_zoom_refresh:
                mode += ("-DFPL_DISPLAY_HYBRID_ZOOM_REFRESH",)
            if hybrid_zoom_event:
                mode += ("-DFPL_DISPLAY_HYBRID_ZOOM_EVENT",)
            if hybrid_zoom_62k:
                mode += ("-DFPL_DISPLAY_HYBRID_ZOOM_62K", "-DFPL_NATIVE_ZOOM_SHARED_API")
            if hybrid_zoom_settings:
                mode += ("-DFPL_DISPLAY_HYBRID_ZOOM_SETTINGS",)
            subprocess.run([compiler, *FLAGS, *extra, *mode, "-DFPL_RESIDENT_DISPLAY_HOOKS",
                            *menu_mode, *hdr_flags,
                            *(("-DFPL_DISPLAY_COLOR_RESOURCES", "-I", str(color_resources))
                              if color_resources else ()),
                            "-c", str(root / name), "-o", str(obj)], check=True)
            objects.append(obj)
        if menu_candidate:
            obj = stage / "menu_selected.o"
            subprocess.run([compiler, *FLAGS[:5], "-c", str(root / "menu_selected.S"),
                            "-o", str(obj)], check=True)
            objects.append(obj)
        if menu_candidate:
            candidate = Path(menu_candidate).resolve()
            page = candidate / "tools-page.resource"
            pool = candidate / "ui-strings.resource"
            if not page.is_file() or not pool.is_file():
                raise ValueError("Menu candidate must contain tools-page.resource and ui-strings.resource")
            if color_resources and not candidate_manifest.get("candidate", {}).get("color_label_reserved"):
                raise ValueError("COLOR requires a Tools candidate built with --reserve-color-label")
            if candidate_manifest.get("status") != "OFFLINE_MENU_PAGE_CANDIDATE_NOT_DEPLOYABLE":
                raise ValueError("Menu candidate manifest has an unexpected status")
            for name, path in (("page_sha256", page), ("string_pool_sha256", pool)):
                actual = sha256(path.read_bytes()).hexdigest()
                if candidate_manifest.get("candidate", {}).get(name) != actual:
                    raise ValueError(f"Menu candidate {name} does not match its manifest")
            if pool_reserve and pool.read_bytes()[176152:176152 + pool_reserve] != bytes(pool_reserve):
                raise ValueError("Menu candidate shared string reserve must be empty")
            if hdr_menu:
                original_pool = pool.read_bytes()
                pool = hdr_menu_assets / "ui-strings.resource"
                extended_pool = pool.read_bytes()
                if (pool_reserve != 4096 or len(original_pool) != hdr_menu["existing_pool_bytes"] or
                        sha256(original_pool).hexdigest() != hdr_menu["existing_pool_sha256"] or
                        len(extended_pool) != hdr_menu["pool_bytes"] or
                        sha256(extended_pool).hexdigest() != hdr_menu["pool_sha256"] or
                        not extended_pool.startswith(original_pool)):
                    raise ValueError("HDR menu pool does not preserve the selected Tools/LUT pool")
            menu_assets = {
                "page_bytes": page.stat().st_size,
                "page_sha256": sha256(page.read_bytes()).hexdigest(),
                "pool_bytes": pool.stat().st_size,
                "pool_sha256": sha256(pool.read_bytes()).hexdigest(),
                "rows": list(candidate_manifest["candidate"].get("rows", {})),
            }
            # Keep the large native resources as aligned binary sections.
            (stage / page.name).write_bytes(page.read_bytes())
            (stage / pool.name).write_bytes(pool.read_bytes())
            variants_asm = ""
            if dynamic_tools:
                variants = (candidate / "tools-variants.bin").read_bytes()
                if sha256(variants).hexdigest() != candidate_manifest["candidate"]["variants_sha256"]:
                    raise ValueError("Tools variants differ from menu manifest")
                (stage / "variants.bin").write_bytes(variants)
                variants_asm = ('.balign 4\n.global tools_edits, tools_edits_end\ntools_edits:\n'
                                '.incbin "variants.bin"\ntools_edits_end:\n')
            assembly = stage / "menu_assets.S"
            assembly.write_text(
                '.syntax unified\n.section .rodata.fpl_display_menu,"a",%progbits\n'
                '.balign 4\n.global fpl_display_menu_page\nfpl_display_menu_page:\n'
                f'.incbin "{page.name}"\n.global fpl_display_menu_page_end\n'
                'fpl_display_menu_page_end:\n.balign 4\n'
                '.global fpl_display_menu_pool\nfpl_display_menu_pool:\n'
                f'.incbin "{pool.name}"\n.global fpl_display_menu_pool_end\n'
                'fpl_display_menu_pool_end:\n' + variants_asm, encoding="ascii")
            obj = stage / "menu_assets.o"
            subprocess.run([compiler, *FLAGS[:5], "-c", str(assembly), "-o", str(obj)], cwd=stage, check=True)
            objects.append(obj)
        if upstream_lut:
            sys.path.insert(0, str(root.parent / "lut"))
            from build_upstream_lvb import (build as build_upstream, build_file_reader,
                                           SOURCE_PATH, SOURCE_SHA256, COLS_PATH, COLS_SHA256,
                                           LIBRARY_PATH, LIBRARY_SHA256, FILE_PATH, FILE_SHA256)
            from import_jft import UPSTREAM, JFT_HEADER, JFT_PAYLOAD, fp_l_ceq_defaults, parameters, read_jft

            checkout, main, data, *recipe = upstream_lut
            stock_main, stock_data = main.read_bytes(), data.read_bytes()
            core_bytes = JFT_HEADER.size + JFT_PAYLOAD.size
            if lut_from_card:
                obj = stage / "upstream_file.o"
                build_file_reader(checkout, stock_main, obj)
                objects.append(obj)
                storage = '.section .bss.fpl_lut,"aw",%nobits'
                data_directive = f".space {core_bytes}"
                lut_assets = {"core_bytes": core_bytes, "card_path": "/fpSup/LUTDATA/ACTIVE.JFT"}
            else:
                jft = recipe[0].read_bytes()
                parameters(jft, *fp_l_ceq_defaults())
                core = jft[:JFT_HEADER.size + len(read_jft(jft))]
                if any(core[64:68]):
                    raise ValueError("The camera LUT runtime supports only the base JFIT format")
                embedded = stage / "lut-core.jft"
                embedded.write_bytes(core)
                storage = '.section .rodata.fpl_lut,"a",%progbits'
                data_directive = f'.incbin "{embedded}"'
                lut_assets = {"core_bytes": len(core), "core_sha256": sha256(core).hexdigest()}
            lut_assets["upstream_commit"] = UPSTREAM
            lut_assets["upstream_source_sha256"] = dict(
                [(SOURCE_PATH, SOURCE_SHA256), (COLS_PATH, COLS_SHA256), (LIBRARY_PATH, LIBRARY_SHA256)] +
                ([(FILE_PATH, FILE_SHA256)] if lut_from_card else []))
            lut_assets["main_sha256"] = sha256(stock_main).hexdigest()
            lut_assets["data_sha256"] = sha256(stock_data).hexdigest()
            for colshare in (False, True):
                obj = stage / ("colshare.o" if colshare else "lvb.o")
                build_upstream(checkout, stock_main, stock_data, obj, colshare)
                objects.append(obj)
            assembly = stage / "lut_recipe.S"
            assembly.write_text(
                f'{storage}\n.balign 4\n.global fpl_jft\nfpl_jft:\n'
                f'{data_directive}\n.global fpl_jft_end\nfpl_jft_end:\n',
                encoding="ascii")
            obj = stage / "lut_recipe.o"
            subprocess.run([compiler, *FLAGS[:5], "-c", str(assembly), "-o", str(obj)], check=True)
            objects.append(obj)
        if icon_state_probe:
            sys.path.insert(0, str(root.parent / "lut"))
            from build_manager_runtime import build as build_manager
            checkout, fp_main, fpl_main = icon_state_probe
            obj = stage / "manager_runtime.o"
            build_manager(checkout, fp_main.read_bytes(), fpl_main.read_bytes(), obj)
            objects.append(obj)
            icon_probe_assets = {
                "fp_main_sha256": sha256(fp_main.read_bytes()).hexdigest(),
                "fp_l_main_sha256": sha256(fpl_main.read_bytes()).hexdigest(),
                "object_sha256": sha256(obj.read_bytes()).hexdigest(),
                "builder_sha256": sha256((root.parent / "lut/build_manager_runtime.py").read_bytes()).hexdigest(),
                "verifier_sha256": sha256((root.parent / "lut/verify_fpsup_isp.py").read_bytes()).hexdigest(),
            }
        image, metadata = link(objects, relocations=True)
    entry = metadata["exports"].get("fpl_plugin_init")
    restart = metadata["exports"].get("fpl_plugin_restart")
    diag = metadata["exports"].get("fpl_plugin_diag")
    if hybrid_only and b"\\FPLHDR.CFG\0" in image:
        raise ValueError("Unexpected HDR settings worker in hybrid-only display")
    if hdr_menu and not hybrid_only and b"\\FPLHDR.CFG\0" not in image:
        raise ValueError("HDR display module does not include its SD settings worker")
    if (not image or len(image) % 4 or len(image) > MAX_IMAGE_BYTES or entry is None or
            restart is None or diag is None or entry % 4 or restart % 4 or diag % 4 or
            diag > len(image) - 128):
        raise ValueError(f"Invalid display module layout ({len(image)} bytes, entry={entry}, restart={restart}, diag={diag})")
    fixups = b"".join(struct.pack("<4I", item["offset"], item["type"], item["value"],
                                  int(item["movable"])) for item in metadata["relocations"])
    header = struct.pack("<8I", MAGIC, 2, metadata["base"], len(image),
                         len(metadata["relocations"]), entry, diag, restart)
    payload = header + image + fixups
    output.mkdir(parents=True)
    (output / "display.fpm").write_bytes(payload)
    (output / "symbols.json").write_text(json.dumps(metadata, indent=2) + "\n")
    receipt = {
        "model": "Sigma fp L", "firmware": "3.02", "component": "display-tools-prototype",
        "observe_only": observe_only,
        "hybrid_zoom_preview": hybrid_zoom_preview,
        "hybrid_zoom_refresh": hybrid_zoom_refresh,
        "hybrid_zoom_event": hybrid_zoom_event,
        "hybrid_zoom_62k": hybrid_zoom_62k,
        "hybrid_zoom_settings": hybrid_zoom_settings,
        "hybrid_only": hybrid_only,
        "lut_window_probe": lut_window_probe,
        "icon_state_probe": bool(icon_state_probe),
        "bind_icon_variable": bind_icon_variable,
        "load_icon_images": load_icon_images,
        "page_buffer_probe": page_buffer_probe,
        "install_live_pages": install_live_pages,
        "live_page_payload_sha256": (sha256((live_pages / "live_lut_page_payload.h").read_bytes()).hexdigest()
                                     if live_pages else None),
        "icon_probe_assets": icon_probe_assets,
        "color_page_diagnostic": bool(color_resources),
        "hdr_menu_asset_sha256": hdr_menu["sidecar"]["sha256"] if hdr_menu else None,
        "color_selection_and_lut_application": "EXPERIMENTAL" if upstream_lut else "NOT_CONNECTED",
        "lut_assets": lut_assets,
        "color_header_sha256": {path.name: sha256(path.read_bytes()).hexdigest()
                                for path in color_headers},
        "menu_candidate_embedded": bool(menu_candidate),
        "menu_candidate_status": ("NATIVE_MENU_ROW_BUILT_NOT_CAMERA_TESTED" if menu_candidate
                                   else "NOT_INCLUDED"),
        "menu_assets": menu_assets,
        "resident_display_callback_count": resident_display_callbacks,
        "version": 1, "payload_sha256": sha256(payload).hexdigest(),
        "source_sha256": {name: sha256((root / name).read_bytes()).hexdigest()
                          for name in (*sources, *lut_build_sources, "build_module.py",
                                       "../usb/resident/fpl-usb-debug/owned_task_api.h",
                                       "../usb/resident/aux/aux_resident_call.h",
                                       *(("../zoom/hybrid_zoom.h",) if hybrid_zoom_preview else ()),
                                       *(("../zoom/settings.h",) if hybrid_zoom_preview else ()),
                                       *(("../zoom/native_still.h",) if hybrid_zoom_62k else ()),
                                       *(("../lut/color_menu_page.h", "../lut/color_menu_lifecycle.h",
                                          "../lut/color_tools_lifecycle.h")
                                         if color_resources else ()),
                                       *(("../usb/resident/aux/aux_task_window_snapshot.h",)
                                         if lut_window_probe or upstream_lut else ()),
                                       *(("menu_resources.h", "menu_native.h", "menu_selected.S")
                                         if menu_candidate else ()),
                                       *(("display_slots.h", "display_slots_platform.h")
                                         if menu_candidate and not observe_only else ()),
                                       *(("../hdr/capture_modes.h", "../hdr/strength.h") if hdr_menu else ()))},
        "camera_acceptance": "pending",
        "scope": ("Experimental STILL live view hybrid zoom; requires optional display resident build"
                  if hybrid_zoom_preview else
                  "Experimental screen flip, desqueeze and tap zoom module; requires optional display resident build"),
    }
    (output / "build.json").write_text(json.dumps(receipt, indent=2) + "\n")
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--compiler", default="clang")
    parser.add_argument("--observe-only", action="store_true",
                        help="Record native callbacks without changing the frame or touch state")
    parser.add_argument("--hybrid-zoom-preview", action="store_true",
                        help="Test centered, continuous crop for an 18–40mm STILL preview")
    parser.add_argument("--hybrid-zoom-event", action="store_true",
                        help="Submit the LCD picture only on native lens zoom notifications")
    parser.add_argument("--hybrid-zoom-62k", action="store_true",
                        help="Share the zoom ratio with a matching 6.2K Fine capture module")
    parser.add_argument("--hybrid-only", action="store_true", help="Keep the native image quality menu")
    parser.add_argument("--hybrid-zoom-settings", action="store_true",
                        help="Use persistent fpSup zoom preferences and any reporting zoom lens")
    parser.add_argument("--hybrid-zoom-refresh", action="store_true",
                        help="Request native picture refresh when the lens changes")
    parser.add_argument("--menu-candidate", type=Path,
                        help="Embed an offline menu resource candidate (does not install it)")
    parser.add_argument("--limit-to-menu", action="store_true",
                        help="Enable only the controls present in the embedded menu candidate")
    parser.add_argument("--color-resources", type=Path,
                        help="Experimental COLOR page lifecycle diagnostic using generated headers; LUT selection is pending")
    parser.add_argument("--lut-window-probe", action="store_true",
                        help="Sample task states at a GUI idle callback without changing the ISP")
    parser.add_argument("--icon-state-probe", nargs=3, type=Path, metavar=("FPSUP", "FP_MAIN", "FPL_MAIN"),
                        help="Read the stock color icon variable on the GUI owner without changing it")
    parser.add_argument("--bind-icon-variable", action="store_true",
                        help="Register the resident-owned private variable at the current stock icon value")
    parser.add_argument("--load-icon-images", action="store_true",
                        help="Attempt loading the resident NBR icon pack once for this module instance")
    parser.add_argument("--page-buffer-probe", type=int, default=0,
                        help="Allocate and immediately release this many page-buffer bytes on the GUI owner")
    parser.add_argument("--live-pages", type=Path,
                        help="Rebuild generated live pages in the diagnostic buffer before releasing it")
    parser.add_argument("--install-live-pages", action="store_true",
                        help="Install generated live pages until stopped; requires native LUT images already loaded")
    parser.add_argument("--hdr-menu-assets", type=Path)
    parser.add_argument("--hdr-menu-main", type=Path)
    recipes = parser.add_mutually_exclusive_group()
    recipes.add_argument("--upstream-lut", nargs=4, type=Path, metavar=("FPSUP", "MAIN", "DATA", "JFT"),
                         help="Build the fpSup LUT runtime with a validated embedded recipe")
    recipes.add_argument("--upstream-lut-card", nargs=3, type=Path, metavar=("FPSUP", "MAIN", "DATA"),
                         help="Build the fpSup LUT runtime reading /fpSup/LUTDATA/ACTIVE.JFT from the camera card")
    args = parser.parse_args()
    try:
        receipt = build(args.output, args.compiler, args.observe_only, args.menu_candidate,
                        args.color_resources, args.lut_window_probe,
                        args.upstream_lut or args.upstream_lut_card, bool(args.upstream_lut_card),
                        args.icon_state_probe, args.bind_icon_variable, args.load_icon_images,
                        args.page_buffer_probe, args.live_pages, args.install_live_pages,
                        args.limit_to_menu, args.hdr_menu_assets, args.hdr_menu_main,
                        args.hybrid_zoom_preview or args.hybrid_zoom_62k, args.hybrid_zoom_refresh,
                        args.hybrid_zoom_event or args.hybrid_zoom_62k, args.hybrid_zoom_62k,
                        args.hybrid_zoom_settings, args.hybrid_only)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build display module: {exc}\n")
    print("Built display.fpm, SHA-256", receipt["payload_sha256"])


if __name__ == "__main__":
    main()
