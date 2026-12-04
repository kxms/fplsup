#!/usr/bin/env python3
"""Build a standalone offline fp L adaptation of the fpSup Loader v4 card stack.

The upstream loader, home page, UI library, SupManager and boot envelope are
kept intact. Only firmware addresses with fp L image evidence are remapped.
This is a separate upstream loader stack, not an FPM plugin for the project's
resident. Keep it offline until the complete card build and camera behavior are
validated; combining it with the project's hot-reclaim/display resident is a
separate integration task.
"""

import argparse
from hashlib import sha256
import importlib.util
import os
import json
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace

from build_manager_page import stock_index, validate_resource
from build_manager_runtime import SOURCES as MANAGER_SOURCES
from build_upstream_lvb import FILE_PATH, FILE_SHA256
from import_jft import UPSTREAM
from prepare_upstream_runtime import PinnedSources
from upstream_runtime_bindings import verified_bindings, apply_bindings
from verify_fpsup_isp import (MANAGER_DESCRIPTORS, MANAGER_UI_DATA,
                              verify_loader_home_hooks, verify_manager_descriptors)

BUILD_V4 = "fpSup/loader-v4/build_v4.py"
BUILD_V4_SHA256 = "b6f2cbc8e17f3fefb1d376e07cc5bcf9b9eb9e8c1cc0f137dcfdb01c9d98e1d8"
LOADER_PATH = FILE_PATH
HOME_PATH = "fpSup/loader-v4/fpsup_home.c"
UI_PATH = "fpSup/fpsup-ui/fpsup_ui.c"
GUI_PAGE_PARSER = "projects/open-gate/build/sl_pages.py"
NBU_PARSER = "research/ui/tools/nbu_probe/nbu_format.py"
ARCHIVE_DIRS = (
    "fpSup/loader-v4", "fpSup/fp_usb_shell/v3", "fpSup/fpsup-ui", "fpSup/uishare",
)
ARCHIVE_SOURCE_SUFFIXES = {".c", ".h"}
ARCHIVE_ASSEMBLY_FILES = {
    "fpSup/loader-v4/sloader4_entry.S",
    "fpSup/fp_usb_shell/asm/abort.S", "fpSup/fp_usb_shell/asm/boot_marker.S",
    "fpSup/fp_usb_shell/asm/entries.S", "fpSup/fp_usb_shell/asm/lhook_stub.S",
    "fpSup/fp_usb_shell/asm/loader.S", "fpSup/fp_usb_shell/asm/splash_finish.S",
    "fpSup/fp_usb_shell/asm/stage2.S", "fpSup/fp_usb_shell/asm/store_boot.S",
    "fpSup/fp_usb_shell/asm/store_boot_slim.S", "fpSup/fp_usb_shell/camera/worker.S",
    "fpSup/fp_usb_shell/v3/patch_sup.S", "fpSup/fp_usb_shell/v3/sloader_entry.S",
}
ARCHIVE_PYTHON_FILES = {
    "fpSup/fp_usb_shell/armasm.py", "fpSup/fp_usb_shell/autorun_text.py",
    "fpSup/fp_usb_shell/boot_splash.py", "fpSup/fp_usb_shell/build_autorun.py",
    "fpSup/fp_usb_shell/cave.py", "fpSup/fp_usb_shell/patches.py",
    "fpSup/fp_usb_shell/v3/build_v3.py",
    "fpSup/loader-v4/build_v4.py", "fpSup/loader-v4/names_v4.py",
    "fpSup/tools/merge-v3/build_catalogue_v3.py",
    "fpSup/tools/merge-v3/release_history.py",
    "fpSup/uishare/tab/build_fp4.py", "fpSup/uishare/tab/build_ft6.py",
    "fpSup/uishare/tab/ft6_page.py", "fpSup/uishare/tab/home4_page.py",
    "fpSup/uishare/tab/manage_page.py", "fpSup/uishare/tab/manager_logo.py",
    "fpSup/uishare/ui/__init__.py", "fpSup/uishare/ui/chain.py",
    "fpSup/uishare/ui/enums.py", "fpSup/uishare/ui/fpui.py",
    "fpSup/uishare/ui/options.py", "fpSup/uishare/ui/qs.py",
    "fpSup/uishare/ui/rows.py",
    "fpSup/lossless/menu/build_menu_candidate.py",
    "research/ui/tools/arm_text/elf_text.py",
    "research/ui/tools/native_ui_audit.py", "research/ui/tools/nbr.py",
    "research/ui/tools/nbr_stock.py", "research/ui/tools/nbu_components.py",
    NBU_PARSER,
    "research/ui/tools/nbu_probe/nbu_probe.py", "research/ui/tools/xci.py",
    "projects/open-gate/build/imx410_binfilt.py",
    "projects/open-gate/build/imx410_bit14.py",
    "projects/open-gate/build/imx410_block.py",
    "projects/open-gate/build/imx410_full.py",
    "projects/open-gate/build/imx410_plan.py",
    "projects/open-gate/build/imx410_profile.py",
    "projects/open-gate/build/imx410_rate_lv.py",
    "projects/open-gate/build/imx410_rate_native.py",
    "projects/open-gate/build/imx410_rate_ui.py",
    "projects/open-gate/build/imx410_sellog.py",
    "projects/open-gate/build/og3k_plan.py", "projects/open-gate/build/og_pic.py",
    "projects/open-gate/build/sl_b25_page.py", "projects/open-gate/build/sl_excl.py",
    "projects/open-gate/build/sl_lab_page.py",
    "projects/open-gate/build/sl_lab_sidebar.py",
    "projects/open-gate/build/sl_lists.py", GUI_PAGE_PARSER,
    "projects/open-gate/build/sl_size_page.py", "projects/open-gate/build/xci.py",
}
ARCHIVE_ASSETS = {"fpSup/uishare/tab/logo2.png"}
ARCHIVE_EXTRA_FILES = {"fpSup/uishare/ui/qs_recipe.json"}
UI_SITES_SOURCE = (
    "UI_SITES = (('STOCK_GUI', 0xC056461C), ('STOCK_RES', 0xC05E5B58),   # fpsup_home.c's four sites\n"
    "            ('STOCK_OWN', 0xC05E61C8), ('STOCK_REM', 0xC05E61E0))"
)


def archive_paths(checkout: Path) -> list[str]:
    """List the pinned build closure, excluding upstream test/research artifacts."""
    explicit_files = ARCHIVE_PYTHON_FILES | ARCHIVE_EXTRA_FILES | ARCHIVE_ASSETS | ARCHIVE_ASSEMBLY_FILES
    available = PinnedSources(checkout, UPSTREAM).paths()
    missing = explicit_files - available
    if missing:
        raise ValueError("Pinned upstream build source is missing: " + ", ".join(sorted(missing)))
    selected = []
    for name in sorted(available):
        path = Path(name)
        if name in explicit_files:
            selected.append(name)
        elif any(name.startswith(directory + "/") for directory in ARCHIVE_DIRS):
            if path.suffix in ARCHIVE_SOURCE_SUFFIXES and not path.name.startswith("test_") \
                    and not path.stem.startswith("test_") and not path.stem.endswith("_fixture"):
                selected.append(name)
    if not selected:
        raise ValueError("Pinned upstream source archive is empty")
    return selected


def require_local_blobs(checkout: Path, paths: list[str]) -> None:
    """Fail quickly on a blob-filtered checkout instead of waiting on lazy fetches."""
    upstream = PinnedSources(checkout, UPSTREAM)
    if upstream.files is not None:
        for path in paths:
            upstream.read(path)
        return
    tree = subprocess.run(
        ["git", "-C", str(checkout), "ls-tree", "-r", "--format=%(objectname) %(path)",
         UPSTREAM, "--", *paths], check=True, capture_output=True, text=True,
    )
    oid_to_path = {}
    for line in tree.stdout.splitlines():
        oid, path = line.split(" ", 1)
        oid_to_path.setdefault(oid, []).append(path)
    env = os.environ.copy()
    env["GIT_NO_LAZY_FETCH"] = "1"
    check = subprocess.run(
        ["git", "-C", str(checkout), "cat-file", "--batch-check=%(objectname) %(objecttype)"],
        input="".join(oid + "\n" for oid in oid_to_path),
        check=True, capture_output=True, text=True, env=env,
    )
    missing_oids = [line.split()[0] for line in check.stdout.splitlines()
                    if line.split()[-1] == "missing"]
    missing_paths = [path for oid in missing_oids for path in oid_to_path.get(oid, [])]
    if missing_paths:
        examples = ", ".join(missing_paths[:4])
        raise ValueError(
            f"Pinned fpSup checkout is missing {len(missing_oids)} required source blobs "
            f"(for example: {examples}). Complete the pinned checkout before building."
        )


def git_archive(checkout: Path, destination: Path, selected: list[str] | None = None) -> dict[str, str]:
    """Materialize exact pinned blobs and return hashes of the source closure."""
    selected = selected if selected is not None else archive_paths(checkout)
    upstream = PinnedSources(checkout, UPSTREAM)
    if upstream.files is not None:
        hashes = {}
        for name in selected:
            data = upstream.read(name)
            target = destination / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            hashes[name] = sha256(data).hexdigest()
        return hashes
    tree = subprocess.run(
        ["git", "-C", str(checkout), "ls-tree", "-r", "--format=%(objectmode) %(objectname) %(path)",
         UPSTREAM, "--", *selected], check=True, capture_output=True, text=True,
    )
    entries = []
    for line in tree.stdout.splitlines():
        mode, oid, path = line.split(" ", 2)
        entries.append((mode, oid, path))
    if {path for _mode, _oid, path in entries} != set(selected):
        raise ValueError("Pinned upstream file list changed while extracting the source closure")
    env = os.environ.copy()
    env["GIT_NO_LAZY_FETCH"] = "1"
    for mode, oid, name in entries:
        data = subprocess.run(
            ["git", "-C", str(checkout), "cat-file", "blob", oid],
            check=True, capture_output=True, env=env,
        ).stdout
        target = destination / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        if mode == "100755":
            target.chmod(0o755)
    return {
        path.relative_to(destination).as_posix(): sha256(path.read_bytes()).hexdigest()
        for path in sorted(destination.rglob("*")) if path.is_file()
    }


def replace_one(source: bytes, old: bytes, new: bytes, label: str) -> bytes:
    if source.count(old) != 1:
        raise ValueError(f"Pinned upstream {label} anchor is not unique")
    return source.replace(old, new, 1)


def validate_fp_segment0(source_root: Path, image: bytes) -> None:
    """Validate the NBR and English resources with the pinned upstream parser."""
    parser_path = source_root / "research/ui/tools/nbr_stock.py"
    module_name = "_fpl_pinned_nbr_stock"
    spec = importlib.util.spec_from_file_location(module_name, parser_path)
    if spec is None or spec.loader is None:
        raise ValueError("Cannot load the pinned upstream NBR parser")
    module = importlib.util.module_from_spec(spec)
    sys.modules[module_name] = module
    try:
        spec.loader.exec_module(module)
        strings = module.StockNbr(image).strings("English")
    except Exception as exc:
        raise ValueError(f"fp segment-0 NBR/English resource validation failed: {exc}") from exc
    finally:
        sys.modules.pop(module_name, None)
    required = ("Footer05", "Footer01", "Footer02")
    absent = [key for key in required if not isinstance(strings.get(key), str) or not strings[key]]
    if absent:
        raise ValueError("fp segment-0 English resources are missing: " + ", ".join(absent))


def port_home_page_table(root: Path, fp: bytes, fpl: bytes) -> tuple[int, int]:
    """Keep the upstream page generator's lookup on the stock Main page table."""
    base = 0xc0000000

    def entries(image, table):
        rows = []
        for index in range(14):
            name, page_id = struct.unpack_from("<II", image, table - base + index * 8)
            if name == page_id == 0:
                return rows
            offset = name - base
            if not 0 <= offset < len(image):
                break
            end = image.find(b"\0", offset, offset + 16)
            if end == -1:
                break
            rows.append((image[offset:end], page_id))
        raise ValueError("Unexpected stock Main GUI page table")

    source, target = 0xc0d0db68, 0xc0d1d8a4
    rows = entries(fp, source)
    if (len(rows) != 13 or rows[0] != (b"MainB1", 9) or rows[-1] != (b"MainY5", 21)
            or rows != entries(fpl, target)):
        raise ValueError("fp L Main GUI page names or IDs differ from fp")
    path = root / GUI_PAGE_PARSER
    path.write_bytes(replace_one(path.read_bytes(), b'"M": 0xC0D0DB68',
                                 b'"M": 0xC0D1D8A4', "Main GUI page table"))
    return source, target


def stage_home_nbu_index(root: Path, fpl: bytes) -> None:
    """Generate the upstream parser's stock index from the fp L MAIN image."""
    path = root / NBU_PARSER
    parser = SimpleNamespace(**runpy.run_path(str(path)))
    _, _, rows, (pool, pool_size) = stock_index(fpl, parser, fp_l=True)
    base = next(target for name, _, target in MANAGER_UI_DATA if name == "nbu_base")
    index = {"sets": [{"name": row["name"], "address": f"{row['address']:#010x}",
                       "offset": f"{row['address'] - base:#010x}"} for row in rows],
             "pool": {"base": f"{pool:#010x}", "size": pool_size}}
    (root / "research/ui/nbu_sets.json").write_text(json.dumps(index), encoding="utf-8")
    path.write_bytes(replace_one(path.read_bytes(), b'"out" / "seg0_c0000000.bin"',
                                 b'"out" / "MAIN_c0000000.bin"', "NBU resource image"))


def port_home_descriptors(root: Path, fp: bytes, fpl: bytes) -> list[dict]:
    descriptors = verify_manager_descriptors(fp, fpl)
    bindings = {f"{address:#010x}": {"target": descriptors[name]["fp_l_address"]}
                for name, address, _ in MANAGER_DESCRIPTORS}
    inputs = ("fpSup/lossless/menu/build_menu_candidate.py", "projects/open-gate/build/sl_b25_page.py")
    adapted, occurrences = apply_bindings({name: (root / name).read_bytes() for name in inputs}, bindings)
    if {change["source"] for change in occurrences} != bindings.keys():
        raise ValueError("Upstream home page generator does not read the expected property schemas")
    for name, data in adapted.items():
        (root / name).write_bytes(data)
    return occurrences


def build(checkout: Path, fp: bytes, fpl: bytes, fp_seg0: bytes, output: Path) -> None:
    if output.exists():
        raise ValueError("Choose a new output directory")
    selected_sources = archive_paths(checkout)
    require_local_blobs(checkout, selected_sources)
    upstream = PinnedSources(checkout, UPSTREAM)
    bindings = verified_bindings(fp, fpl)
    hooks = verify_loader_home_hooks(fp, fpl)
    files = {path: upstream.read(path) for path in (LOADER_PATH, HOME_PATH, UI_PATH)}
    expected = {
        LOADER_PATH: FILE_SHA256,
        HOME_PATH: MANAGER_SOURCES[HOME_PATH],
        UI_PATH: MANAGER_SOURCES[UI_PATH],
    }
    if sha256(upstream.read(BUILD_V4)).hexdigest() != BUILD_V4_SHA256:
        raise ValueError("Unexpected pinned upstream build_v4.py")
    for path, data in files.items():
        if sha256(data).hexdigest() != expected[path]:
            raise ValueError(f"Unexpected pinned upstream source: {path}")

    mapped, occurrences = apply_bindings(files, bindings)
    changed_home = [item for item in occurrences if item["file"] == HOME_PATH]
    expected_hooks = {0xC056461C, 0xC0564638, 0xC05E5B58, 0xC05E61C8, 0xC05E61E0}
    if not expected_hooks <= {int(item["source"], 16) for item in changed_home}:
        raise ValueError("Upstream home hooks are not all mapped with verified fp L evidence")

    root = Path(tempfile.mkdtemp(prefix="fpl-fpsup-v4-"))
    created_output = False
    try:
        archive_source_sha256 = git_archive(checkout, root, selected_sources)
        validate_fp_segment0(root, fp_seg0)
        home_table, fpl_home_table = port_home_page_table(root, fp, fpl)
        stage_home_nbu_index(root, fpl)
        descriptor_changes = port_home_descriptors(root, fp, fpl)
        for path, data in mapped.items():
            (root / path).write_bytes(data)
        builder = root / BUILD_V4
        builder_source = builder.read_bytes()
        if builder_source.count(UI_SITES_SOURCE.encode()) != 1:
            raise ValueError("Pinned upstream UI_SITES mapping anchor changed")
        site_values = (hooks["gui"]["address"], hooks["resolve"]["address"],
                       hooks["owns"]["address"], hooks["remaining"]["address"])
        ui_sites_fpl = (
            f"UI_SITES = (('STOCK_GUI', {site_values[0]}), ('STOCK_RES', {site_values[1]}),   # fp L 3.02 verified\n"
            f"            ('STOCK_OWN', {site_values[2]}), ('STOCK_REM', {site_values[3]}))"
        ).encode("ascii")
        builder.write_bytes(replace_one(builder_source, UI_SITES_SOURCE.encode(), ui_sites_fpl,
                                        "UI_SITES"))

        image_dir = root / "out"
        image_dir.mkdir(exist_ok=True)
        (image_dir / "MAIN_c0000000.bin").write_bytes(fpl)
        (image_dir / "seg0_c0000000.bin").write_bytes(fp_seg0)
        output.mkdir(parents=True)
        created_output = True
        run = subprocess.run(
            [sys.executable, "-B", str(builder), "--out", str(output), "--card"],
            cwd=root, capture_output=True, text=True,
        )
        if run.returncode:
            raise RuntimeError("Pinned fpSup Loader v4 build failed:\n" + run.stdout + run.stderr)

        for name in ("FPSUP.BIN", "SUPMGR.BIN"):
            validate_resource((output / "fpSup/UI" / name).read_bytes())
        packaged = sorted(p for p in output.rglob("*") if p.is_file())
        manifest = {
            "upstream_commit": UPSTREAM,
            "upstream_builder": BUILD_V4,
            "upstream_builder_sha256": BUILD_V4_SHA256,
            "source_sha256": {path: expected[path] for path in files},
            "upstream_build_closure_sha256": archive_source_sha256,
            "fp_main_sha256": sha256(fp).hexdigest(),
            "fp_segment0_sha256": sha256(fp_seg0).hexdigest(),
            "fp_l_main_sha256": sha256(fpl).hexdigest(),
            "mapped_source_sha256": {path: sha256(mapped[path]).hexdigest() for path in files},
            "binding_occurrences": occurrences,
            "verified_home_hooks": hooks,
            "home_page_table": {"fp": f"{home_table:#010x}", "fp_l": f"{fpl_home_table:#010x}"},
            "home_property_descriptors": descriptor_changes,
            "builder_adaptation": "verified fp L address tokens mapped in upstream Loader/home/UI sources; build_v4.py UI_SITES replaced with verified fp L hook sites and stock words",
            "upstream_build_output": run.stdout.splitlines(),
            "package_files": [
                {"path": str(path.relative_to(output)), "bytes": path.stat().st_size,
                 "sha256": sha256(path.read_bytes()).hexdigest()}
                for path in packaged
            ],
            "deployment_model": "standalone_upstream_loader_v4_card_stack",
            "build_variant": {"upstream_full_ui": True, "fast_start_card_profile": True,
                              "includes_upstream_usb_shell": True},
            "installable": False,
            "install_blocker": "offline candidate only; full card output and fp L camera behavior have not been accepted",
            "camera_ready": False,
            "camera_acceptance": "not tested; generated for offline review only",
        }
        (output / "fpl-upstream-loader.json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    except Exception:
        if created_output:
            shutil.rmtree(output, ignore_errors=True)
        raise
    finally:
        shutil.rmtree(root, ignore_errors=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-sources", action="store_true",
                        help="check the pinned build-source closure without firmware inputs")
    parser.add_argument("--fp-seg0", type=Path,
                        help="fp 5.02 segment-0 NBR image containing the stock English UI strings")
    parser.add_argument("checkout", type=Path, help="local fpSup checkout or verified source snapshot")
    parser.add_argument("fp_main", type=Path, nargs="?", help="local fp 5.02 MAIN image")
    parser.add_argument("fp_l_main", type=Path, nargs="?", help="local fp L 3.02 MAIN image")
    parser.add_argument("output", type=Path, nargs="?", help="new output directory for offline card candidate")
    args = parser.parse_args()
    try:
        if args.check_sources:
            selected = archive_paths(args.checkout)
            require_local_blobs(args.checkout, selected)
            print(f"Pinned source check passed: {len(selected)} build-closure files are present locally.")
            return
        if args.fp_main is None or args.fp_l_main is None or args.fp_seg0 is None or args.output is None:
            parser.error("fp_main, fp_l_main, --fp-seg0 and output are required unless --check-sources is used")
        build(args.checkout, args.fp_main.read_bytes(), args.fp_l_main.read_bytes(),
              args.fp_seg0.read_bytes(), args.output)
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Cannot build fp L upstream Loader v4 candidate: {exc}\n")
    print("Built pinned fpSup Loader v4 card candidate with fp L mappings; not camera-ready.")


if __name__ == "__main__":
    main()
