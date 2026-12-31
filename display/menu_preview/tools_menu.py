"""Preview a locally built display tools resource in the STILL display menu."""
import argparse
from hashlib import sha256
import json
from pathlib import Path

from native import Engine, OUT, firmware
from render import Renderer, resources


def export(folder, build, out, font=None):
    main, data = firmware(folder)
    manifest = json.loads((build / "manifest.json").read_text())
    candidate = manifest["candidate"]
    page = (build / "tools-page.resource").read_bytes()
    pool = (build / "ui-strings.resource").read_bytes()
    for source, digest in ((main, manifest["source"]["main_sha256"]),
                           (page, candidate["page_sha256"]), (pool, candidate["string_pool_sha256"])):
        if sha256(source).hexdigest() != digest:
            raise ValueError("display menu resource mismatch")
    vm = Engine(main, data)

    def copy(raw):
        address = vm._alloc(len(raw))
        vm.cpu.mem_write(address, raw)
        return address

    table = vm.word(vm.package + 0xAC)
    slot = next(table + 44*i for i in range(vm.word(vm.package + 0xA8))
                if vm.string(vm.word(table + 44*i + 4)) == "Y2_5_1")
    vm.put(slot + 8, copy(page) - 0xC18D01A0)
    vm.put(vm.package + 0x10, len(pool), copy(pool))
    for row in candidate["rows"].values():
        vm.put(OUT + 64, 0, copy(row["variable"].encode() + b"\0"), 0)
        vm.call(0xC05D74E9, vm.app, 1, OUT + 64)
    vm.put(OUT + 64, 0, copy(b"MENU_CustomTabNo\0"), 2)
    vm.call(0xC05D8959, vm.app, 0, 1, OUT + 64)
    vm.put(OUT + 64, 0, copy(b"MV_FPL_ScreenFlip\0"), 1)
    vm.call(0xC05D8959, vm.app, 0, 1, OUT + 64)
    commands = vm.draw("Y2_5_1", True)
    for cmd in commands:
        if cmd.get("key") in {"Off", "180", "Desqueeze", "Tap to Zoom", "Screen Flip"}:
            cmd["literal"] = True
    out.mkdir(parents=True, exist_ok=True)
    for lang in ("zh", "en"):
        renderer = Renderer(resources(main), lang, font)
        renderer.draw(commands).save(out / f"tools-{lang}.png")
        if renderer.warnings:
            raise ValueError(renderer.warnings)
    (out / "tools.json").write_text(json.dumps(commands, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--font", type=Path)
    args = parser.parse_args()
    export(args.firmware, args.build, args.out, args.font)
