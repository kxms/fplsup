#!/usr/bin/env python3
"""Build the local bilingual card composer from verified release inputs."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import itertools
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile


ROOT = Path(__file__).resolve().parents[1]
RELEASE = ROOT / "release"
sys.path.insert(0, str(ROOT))
from compose import verify_package

MODES = {"both": ("--instant-start", "--settings-fast-start"),
         "instant": ("--instant-start",), "fast": ("--settings-fast-start",)}
CORE_FILES = {
    "both": "FPLBOTH.BIN",
    "instant": "FPLSTART.BIN",
    "fast": "FPLFAST.BIN",
}
LUT_FILES = {
    "fpSup/COL-Share_v0.0.1test.BIN",
    "fpSup/LUT_v0.1.10test.BIN",
    "fpSup/UI/COLOR.BIN",
    "fpSup/UI/FPSUP.BIN",
}
LUT_EXAMPLE = RELEASE / "examples/Amber17Unit.cube"
DISPLAY_ROWS = {"desqueeze": "FPL_DisplayTools", "zoom": "FPL_TapZoom", "flip": "FPL_ScreenFlip"}
PRIVATE = re.compile(rb"/(?:Users|Volumes|private/tmp)/|\b(?:SDIM\d{4,}|HTR\d{5,})\b",
                     re.IGNORECASE)


def digest(data):
    return sha256(data).hexdigest()


def display_module(work, firmware, upstream, features, hdr_menu_inputs=None):
    name = "-".join(features) or "none"
    if hdr_menu_inputs:
        name += "-uhdr"
    menu = work / f"menu-{name}"
    build = work / f"display-{name}"
    flags = [flag for enabled, flag in (
        ("desqueeze" not in features, "--without-desqueeze"),
        ("zoom" in features, "--with-tap"),
        ("flip" in features, "--with-flip"),
    ) if enabled]
    subprocess.run([sys.executable, str(ROOT / "display/build_tools_menu_candidate.py"),
                    *map(str, (firmware, upstream, menu)), "--shared-pool", *flags],
                   cwd=ROOT, check=True, capture_output=True)
    quality = None
    command = [sys.executable, str(ROOT / "display/build_module.py"), str(build),
               "--menu-candidate", str(menu), "--limit-to-menu"]
    if hdr_menu_inputs:
        donor, qs_donor, page_index, _icons = hdr_menu_inputs
        quality = work / f"quality-{name}"
        subprocess.run([sys.executable, str(ROOT / "hdr/rebase_quality_pages.py"),
                        *map(str, (donor, menu / "ui-strings.resource", quality)),
                        "--stock-main", str(firmware), "--page-index", str(page_index),
                        "--qs-donor", str(qs_donor)], cwd=ROOT, check=True, capture_output=True)
        command += ["--hdr-menu-assets", str(quality), "--hdr-menu-main", str(firmware)]
    subprocess.run(command, cwd=ROOT, check=True, capture_output=True)
    receipt = json.loads((build / "build.json").read_text())
    binary = (build / "display.fpm").read_bytes()
    if receipt["payload_sha256"] != digest(binary) or not receipt.get("menu_assets"):
        raise ValueError("Expected a matching display module with the native Tools menu")
    if set(receipt["menu_assets"]["rows"]) != {DISPLAY_ROWS[feature] for feature in features}:
        raise ValueError("Display module menu does not match the selected controls")
    if any(receipt.get(key) for key in ("observe_only", "upstream_lut", "lut_window_probe", "icon_state_probe")):
        raise ValueError("Display download must contain a regular display module")
    return build / "display.fpm", quality


def hdr_module(work):
    build = work / "hdr-build"
    result = subprocess.run(
        [sys.executable, str(ROOT / "hdr" / "build_hdr_plugin.py"), "--out", str(build),
         "--quality-modes", "--geometry-diagnostic"],
        cwd=ROOT, check=True, capture_output=True, text=True,
    )
    info = json.loads(result.stdout)["uhdr"]
    fpm = Path(info["fpm"])
    binary = fpm.read_bytes()
    if info["sha256"] != digest(binary) or not info.get("geometry_diagnostic"):
        raise ValueError("HDR module SHA-256 mismatch after build")
    magic, version, base, length, fixups = struct.unpack_from("<5I", binary)
    if (magic, version, base) != (0x314D5046, 1, 0x10000000) or length + 32 + fixups * 16 != len(binary):
        raise ValueError("HDR download must contain a valid FPM1 module")
    return fpm


def card_members(build, mode, lut, display_boot, hdr_boot=None, quality=None, icons=None,
                 hdr_strength_menu=False):
    path = build / "fast.zip"
    receipt = verify_package(path)
    if receipt["resident_image"].get("continuous_test_worker") is not False:
        raise ValueError("Preview downloads require a resident without the continuous test worker")
    expected_display = digest(display_boot.read_bytes()) if display_boot else None
    if receipt["resident_image"].get("display_boot_sha256") != expected_display:
        raise ValueError("Card includes the wrong display boot module")
    expected_hdr = digest(hdr_boot.read_bytes()) if hdr_boot else None
    if receipt["resident_image"].get("hdr_boot_sha256") != expected_hdr:
        raise ValueError("Card includes the wrong Ultra HDR boot module")
    if hdr_boot and not (
        receipt["resident_image"].get("hdr_geometry_diagnostic") is True and
        receipt["resident_image"].get("hdr_menu_asset_sha256") == digest((quality / "quality-pages.hqr").read_bytes()) and
        receipt["resident_image"].get("hdr_menu_icons_sha256") == digest(icons.read_bytes())
    ):
        raise ValueError("Expected the aligned HDR module and its native quality menu and labels")
    if bool(receipt["resident_image"].get("hdr_strength_menu")) != hdr_strength_menu:
        raise ValueError("Card includes the wrong fpSup HDR settings profile")
    expected = {"AutoRun.txt", CORE_FILES[mode]} | (LUT_FILES if lut else set())
    if hdr_strength_menu:
        expected.add("fpSup/UI/FPSUP.BIN")
    if set(receipt["files"]) != expected:
        raise ValueError(f"{mode} download has unexpected card files")
    with ZipFile(path) as package:
        files = {f"SD/{name}": package.read(name) for name in sorted(expected)}
    script = files["SD/AutoRun.txt"]
    lines = script.splitlines(keepends=True)
    saves = [line for line in lines if line.lower().startswith(b"mem save ")]
    if len(saves) != 1 or b"HDRBOOT.BIN" not in saves[0]:
        raise ValueError("Expected exactly one boot-timing export in the development card")
    files["SD/AutoRun.txt"] = b"".join(line for line in lines if line != saves[0])
    files["Recovery/AutoRun.txt"] = (build / "Recovery/AutoRun.txt").read_bytes()
    return files


def instructions(mode, lut_profile, display, developer, language, hdr=False, hdr_strength_menu=False, photo=None):
    if language == "zh":
        text = [
            "# fpLSup",
            "适用于 SIGMA fp L 固件 3.02。备份 SD 卡后，把 SD 文件夹中的内容复制到卡根目录。",
        ]
        if mode in ("instant", "both"):
            text.append("首次由 SD 卡加载，之后保留电池正常关机再开机即可使用瞬间启动。")
        if mode in ("fast", "both"):
            text.append("首次成功开机后正常关机，保存冷启动缓存。")
        if lut_profile != "none":
            text.append("把 .cube 直接放进 SD 卡根目录下的 `fpSup/LUT/`，没有 LUT 文件夹就新建。开机后在「系统 → fpSup → LUT Manager」开启并等待转换，再从 COLOR 选用。包内附带暖黄色测试滤镜 Amber17Unit.cube，输入范围预设为 0–1。")
        if lut_profile == "lut-adjustments":
            text.append("新版 LUT 会在 COLOR 详情页按支保存对比度、锐度和饱和度。切换时保持旧色，直到新 LUT 就绪。")
        if photo:
            text.append("本预览版为 M 挡和 B 门加入实验性 500 秒上限。请先用单张 DNG、M 挡和固定 ISO 100 测试 40 秒，核对实际时长及 EXIF。500 秒实际积分时长尚未验证。回滚前将快门调回 30 秒以内。")
            text.append("使用 STILL、3:2、9.5K 或 6.2K，原厂裁切设为 1.00×。")
            if photo in ("hdr", "both"):
                text.append("画质选 HDR 只存 JPG，选 DNG+H 另存 DNG。在「系统 → fpSup → HDR」调节强度和 JPEG 画质。")
            if photo in ("hybrid", "both"):
                text.append("在「系统 → fpSup → Hybrid Zoom (Photo)」开启混合变焦，设置 2× 或 3× 上限、广角端保护和焦距显示。")
        elif hdr:
            text.append("在 STILL 使用 61 MP（9.5K、3:2），从画质菜单选 HDR（只写 JPG）或 DNG+H（另存 DNG）。两种模式都采用原厂畸变对齐。")
        if hdr_strength_menu:
            text.append("在「系统 → fpSup → HDR Strength」选 Mild、Bright 或 Strong，默认 Mild。")
        if developer:
            text.append("使用 USB 工具时，请在相机上选「相机操控」，并在电脑上安装 `pyusb` 和 `libusb-package`。")
        if display:
            text.append("显示功能随卡开机加载，可在相机 STILL 模式的 Tools 菜单调整。")
        if developer:
            text.append("USB 开发工具支持模块热加载和槽位回收。运行 `python3 Tools/modules.py --help` 查看用法。")
        text += ["恢复时备份当前 AutoRun.txt，再用 Recovery 目录里的 AutoRun.txt 启动一次，"
                 "正常关机后恢复原来的启动文件。", "[fpSup 使用指南](https://ijigen.github.io/fpSup/guide.html)"]
    else:
        text = [
            "# fpLSup",
            "For SIGMA fp L firmware 3.02. Back up the card, then copy the contents of SD to the card root.",
        ]
        if mode in ("instant", "both"):
            text.append("The first boot runs from the SD card. Instant Start takes effect on a normal power-switch restart.")
        if mode in ("fast", "both"):
            text.append("Shut down normally after the first successful boot to save the cold-start cache.")
        if lut_profile != "none":
            text.append("Put .cube files directly in `fpSup/LUT/` on the SD card. Create the LUT folder if it is missing. On the camera, enable the file in SYSTEM → fpSup → LUT Manager, wait for conversion, then select the LUT in COLOR. The package includes Amber17Unit.cube, a warm yellow test LUT preset to a 0–1 input range.")
        if lut_profile == "lut-adjustments":
            text.append("The new LUT version saves contrast, sharpness and saturation per LUT in COLOR. It holds the previous look until the new LUT is ready.")
        if photo:
            text.append("This preview adds an experimental 500-second limit for M and Bulb. First test a single DNG in M at ISO 100 for 40 seconds. Check elapsed time and EXIF. Actual 500-second integration is unverified. Return to 30 seconds or less before rollback.")
            text.append("Use STILL, 3:2, 9.5K or 6.2K and 1.00× native crop.")
            if photo in ("hdr", "both"):
                text.append("Choose HDR for a JPEG or DNG+H to also save a DNG. Open SYSTEM → fpSup → HDR for strength and JPEG quality.")
            if photo in ("hybrid", "both"):
                text.append("Enable Hybrid Zoom (Photo) under SYSTEM → fpSup for the 2× or 3× limit, wide-angle behavior and focal length display.")
        elif hdr:
            text.append("In STILL, use 61 MP (9.5K, 3:2) and choose HDR for an Ultra HDR JPEG or DNG+H for the JPEG plus a DNG. Both modes follow the camera’s lens correction.")
        if hdr_strength_menu:
            text.append("Choose Mild, Bright or Strong under SYSTEM → fpSup → HDR Strength. The default is Mild.")
        if developer:
            text.append("For USB tools, select Camera Control on the camera and install `pyusb` and `libusb-package` on the computer.")
        if display:
            text.append("Display tools load from the card at power-on. Adjust them on the STILL Tools menu.")
        if developer:
            text.append("The USB developer tools support hot-loading and slot reclaim. Run `python3 Tools/modules.py --help` for options.")
        text += ["For recovery, back up AutoRun.txt and boot once with Recovery/AutoRun.txt on the card. "
                 "Shut down normally and restore the previous startup file.", "[fpSup guide](https://ijigen.github.io/fpSup/guide.html)"]
    return ("\n\n".join(text) + "\n").encode("utf-8")


def write_download(path, files):
    for name, content in files.items():
        if PRIVATE.search(name.encode()) or PRIVATE.search(content):
            raise ValueError(f"Private path or capture identifier in {name}")
    hashes = {name: digest(content) for name, content in files.items()}
    manifest = json.dumps({"model": "SIGMA fp L", "firmware": "3.02", "files": hashes}, indent=2) + "\n"
    with ZipFile(path, "x", compression=ZIP_DEFLATED) as archive:
        for name, content in sorted({**files, "SHA256.json": manifest.encode("ascii")}.items()):
            archive.writestr(name, content)
    with ZipFile(path) as archive:
        if archive.testzip() or set(archive.namelist()) != {"SHA256.json", *files}:
            raise ValueError("Card archive failed verification")
        if any(digest(archive.read(name)) != value for name, value in hashes.items()):
            raise ValueError("Card archive file failed hash verification")


def lut_resources(args, profile):
    if profile == "none":
        return None
    option = "lut_adjustments_offline" if profile == "lut-adjustments" else "lut_offline"
    resources = getattr(args, option)
    if not resources:
        raise ValueError(f"The selected profile requires --{option.replace('_', '-')}")
    runtime = json.loads((resources[1] / "port-boundary.json").read_text())
    expected = "independent-lut-offline" if profile == "lut-adjustments" else None
    if runtime.get("color_profile") != expected:
        raise ValueError(f"The runtime does not match the {profile} profile")
    return resources


def compile_card(args, work, mode, lut_profile, features, display, hdr_boot=None):
    resources = lut_resources(args, lut_profile)
    display_boot, quality = display
    icons = args.hdr_menu_inputs[-1] if hdr_boot else None
    hdr_strength_menu = args.hdr_fpsup_menu if hdr_boot else None
    hdr_tag = "-uhdr" if hdr_boot else ""
    build_path = work / f"{mode}-{lut_profile}-{'-'.join(features) or 'none'}{hdr_tag}"
    command = [sys.executable, str(ROOT / "usb/build_card.py"), str(args.firmware),
               str(build_path), "--release-profile", *MODES[mode]]
    if resources or display_boot:
        command += ["--display-hooks"]
    if display_boot:
        command += ["--display-boot", str(display_boot)]
    if hdr_boot:
        command += ["--hdr-boot", str(hdr_boot), "--hdr-menu-asset", str(quality / "quality-pages.hqr"),
                    "--hdr-menu-icons", str(icons)]
    if hdr_strength_menu:
        command += ["--hdr-fpsup-menu", *map(str, hdr_strength_menu)]
    if resources:
        command += ["--lut-boot-full-trial", "--lut-offline", *map(str, resources)]
    subprocess.run(command, cwd=ROOT, check=True, capture_output=True)
    return card_members(build_path, mode, bool(resources), display_boot, hdr_boot, quality, icons,
                        hdr_strength_menu=bool(hdr_strength_menu))


def package_card(path, card, mode, lut_profile, features, developer, hdr=False, hdr_strength_menu=False, photo=None):
    files = dict(card)
    if lut_profile != "none":
        files[f"SD/fpSup/LUT/{LUT_EXAMPLE.name}"] = LUT_EXAMPLE.read_bytes()
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        files[name] = (ROOT / name).read_bytes()
    if developer:
        for name in ("modules.py", "boot_timing.py"):
            files[f"Tools/{name}"] = (ROOT / "usb" / name).read_bytes()
    for suffix, language in (("zh-CN", "zh"), ("en", "en")):
        files[f"README.{suffix}.md"] = instructions(
            mode, lut_profile, features, developer, language, hdr=hdr, hdr_strength_menu=hdr_strength_menu, photo=photo)
    write_download(path, files)


def build_selection(args):
    selection = json.loads(args.selection.read_text(encoding="utf-8"))
    if not isinstance(selection, dict) or selection.get("format") != "fplsup-302-v1":
        raise ValueError("Expected a SIGMA fp L 3.02 selection from the composer")
    mode = selection.get("startup")
    features = selection.get("display")
    lut = selection.get("lut")
    adjustments = selection.get("lut_adjustments", False)
    hdr = selection.get("hdr", False)
    developer = selection.get("developer")
    if (not isinstance(mode, str) or mode not in MODES or
            not isinstance(features, list) or
            any(not isinstance(name, str) or name not in DISPLAY_ROWS for name in features) or
            len(features) != len(set(features)) or
            not isinstance(lut, bool) or not isinstance(hdr, bool) or
            not isinstance(developer, bool) or
            not isinstance(adjustments, bool) or (adjustments and not lut)):
        raise ValueError("Invalid startup, display, LUT, Ultra HDR or developer tools selection")
    if (features or hdr) and not args.upstream:
        raise ValueError("The selected display tools and HDR require --upstream")
    if hdr and not args.hdr_menu_inputs:
        raise ValueError("The HDR selection requires --hdr-menu-inputs")
    lut_profile = "lut-adjustments" if adjustments else "lut" if lut else "none"
    lut_resources(args, lut_profile)
    features = tuple(name for name in DISPLAY_ROWS if name in features)
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        display = display_module(work, args.firmware, args.upstream, features,
                                 args.hdr_menu_inputs if hdr else None) if features or hdr else (None, None)
        hdr_fpm = hdr_module(work) if hdr else None
        card = compile_card(args, work, mode, lut_profile, features, display, hdr_boot=hdr_fpm)
        package_card(args.output, card, mode, lut_profile, features, developer, hdr=hdr,
                     hdr_strength_menu=hdr and bool(args.hdr_fpsup_menu))


def build(args):
    output = args.output.resolve()
    if output.exists():
        raise ValueError("Choose a new preview directory")
    lut_profiles = ["none", "lut"]
    if args.lut_adjustments_offline:
        lut_profiles.append("lut-adjustments")
    for profile in lut_profiles:
        lut_resources(args, profile)
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        site = work / "dist"
        shutil.copytree(RELEASE / "site", site)
        downloads = site / "downloads"
        downloads.mkdir()
        for language in ("zh-CN", "en"):
            name = f"README.{language}.md"
            shutil.copyfile(RELEASE / name, site / name)
        (site / ".nojekyll").touch()
        manifest = {}
        feature_sets = [features for count in range(len(DISPLAY_ROWS) + 1)
                        for features in itertools.combinations(DISPLAY_ROWS, count)]
        hdr_choices = (True,) if args.hdr_only else (False, True) if args.hdr_menu_inputs else (False,)
        with ThreadPoolExecutor(max_workers=4) as workers:
            jobs = {(features, hdr): workers.submit(display_module, work, args.firmware, args.upstream,
                    features, args.hdr_menu_inputs if hdr else None)
                    for features, hdr in itertools.product(feature_sets, hdr_choices) if features or hdr}
            displays = {key: job.result() for key, job in jobs.items()}
        hdr_fpm = hdr_module(work) if True in hdr_choices else None
        profiles = list(itertools.product(MODES, lut_profiles, feature_sets, hdr_choices))
        with ThreadPoolExecutor(max_workers=4) as workers:
            jobs = {profile: workers.submit(compile_card, args, work, *profile[:3],
                                            displays.get((profile[2], profile[3]), (None, None)),
                                            hdr_boot=(hdr_fpm if profile[3] else None))
                    for profile in profiles}
            card_files = {profile: job.result() for profile, job in jobs.items()}
        for mode, lut_profile, features, hdr, developer in itertools.product(
                MODES, lut_profiles, feature_sets, hdr_choices, (False, True)):
            display_key = "-".join(features) or "none"
            hdr_suffix = ("uhdr",) if hdr else ()
            developer_suffix = ("dev",) if developer else ()
            key = "-".join((mode, lut_profile, display_key, *hdr_suffix, *developer_suffix))
            lut_suffix = (lut_profile,) if lut_profile != "none" else ()
            suffix = "".join(f"-{feature}" for feature in lut_suffix + features + hdr_suffix + developer_suffix)
            package = downloads / f"fplsup-302-{mode}{suffix}.zip"
            package_card(package, card_files[mode, lut_profile, features, hdr],
                         mode, lut_profile, features, developer, hdr=hdr,
                         hdr_strength_menu=hdr and bool(args.hdr_fpsup_menu))
            manifest[key] = {"file": package.name, "bytes": package.stat().st_size, "sha256": digest(package.read_bytes())}
        (site / "packages.js").write_text(f"window.FPL_PACKAGES = {json.dumps(manifest, indent=2)};\n", encoding="ascii")
        shutil.copytree(site, output)
    return len(manifest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="Local fp L 3.02 MAIN image")
    parser.add_argument("output", type=Path)
    parser.add_argument("--selection", type=Path, help="Build one card ZIP from the composer's JSON selection")
    parser.add_argument("--upstream", type=Path, help="Local fpSup checkout with the pinned menu remapper")
    parser.add_argument("--hdr-menu-inputs", type=Path, nargs=4, metavar=("DONOR", "QS_DONOR", "INDEX", "ICONS"),
                        help="Add aligned 61 MP HDR packages built with the native quality menu")
    parser.add_argument("--hdr-fpsup-menu", type=Path, nargs=2, metavar=("SERVICES", "HOME_CARD"),
                        help="Include the fpSup HDR Strength settings when HDR is selected")
    parser.add_argument("--hdr-only", action="store_true", help="Build only the packages with HDR enabled")
    parser.add_argument("--lut-offline", type=Path, nargs=6,
                        metavar=("SERVICES", "RUNTIME", "EMPTY_LIBRARY", "COLSHARE", "HOME_CARD", "MANAGER"))
    parser.add_argument("--lut-adjustments-offline", type=Path, nargs=6,
                        metavar=("SERVICES", "RUNTIME", "EMPTY_LIBRARY", "COLSHARE", "HOME_CARD", "MANAGER"),
                        help="Add downloads with per-LUT contrast, sharpness and saturation")
    args = parser.parse_args()
    if args.hdr_fpsup_menu and not args.hdr_menu_inputs:
        parser.error("--hdr-fpsup-menu requires --hdr-menu-inputs")
    if args.hdr_only and (args.selection or not args.hdr_menu_inputs):
        parser.error("--hdr-only requires --hdr-menu-inputs and a full build")
    try:
        if args.selection:
            build_selection(args)
            message = "Built the requested card ZIP."
        else:
            if not args.upstream or not args.lut_offline:
                parser.error("A full preview build requires --upstream and --lut-offline")
            count = build(args)
            message = f"Built {count} verified card downloads and a local preview."
    except subprocess.CalledProcessError as err:
        parser.exit(1, f"Card build failed: {err.stderr.decode(errors='replace')}\n")
    except (OSError, ValueError) as err:
        parser.exit(1, f"Cannot prepare preview: {err}\n")
    print(message)


if __name__ == "__main__":
    main()
