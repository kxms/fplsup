"""Render the v4 menus from a Preview 15 photo-both ZIP, entirely offline."""
import argparse
import gc
import json
from pathlib import Path
import struct
import sys
import zipfile
import zlib

from native import Engine, OUT, firmware
from render import Renderer, resources

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "features"))
import test_menu_page as v4
from build_menu_page import File


class CardMenu(v4.Menu):
    timeout = 5_000_000

    def prepare_modules(self, facts):
        # Policy modules expect the capture/display chain registry. No captures
        # run here. The generation callback reports an empty chain.
        chain = facts + 0x280
        self.put(chain, 1, 12, facts + 0x2C0)
        self.stub(facts + 0x2C0, lambda *_: 0)
        assert self.call(self.word(v4.STATE + 56), v4.STATE, 0x434C5046, chain) == 0
        # No saved settings, LUT library or UI files in the simulated file system.
        # The LUT module still publishes its own jump row.
        for site in (0xC001D2B8, 0xC03660A8, 0xC03660E8, 0xC04408B8, 0xC04408F8,
                     0xC0366B30, 0xC0366B58, 0xC0366BA8, 0xC0366C10, 0xC0366BD8,
                     0xC03661C8, 0xC0366238, 0xC0366278, 0xC0366300):
            self.stub(site, lambda *_: 0)

    def photo_rows(self):
        # Match start_photo_features in lut_boot.c. The grouped settings live
        # in the verified resident image, the policy functions in separate BINs.
        for i, (identity, title) in enumerate(((b"HDR4", "HDR"), (b"HYBZ", "Hybrid Zoom (Photo)"))):
            row = v4.HDR_ROW + 32*i
            if self.text(self.word(row + 4)) != title:
                raise ValueError("Expected the photo-both loader")
            if self.call(self.word(v4.STATE + 60), v4.STATE, int.from_bytes(identity, "little")):
                assert self.call(self.word(v4.STATE + 64), v4.STATE, row) < 64


class PageEngine(Engine):
    def install(self, menu, ui):
        # Snapshot the actual loader output including mutable FT_TITLE. In
        # this second VM keep the stock offsets and express private addresses
        # relative to the stock pool so the native reader can resolve both.
        blob = bytearray(menu.cpu.mem_read(v4.HOME, len(ui)))
        _, pack, size, _, _, _, _, _, _, logo, nlogo = struct.unpack_from("<11I", blob)
        stock = self.word(self.package + 0x14)
        dst = self._alloc(len(blob))
        for offset, _ in File(ui).refs:
            alias, = struct.unpack_from(">I", blob, pack + offset)
            pointer = alias + 0x80000000 - v4.HOME
            if not 0 <= pointer < len(blob):
                raise ValueError("unresolved FT4S text reference")
            struct.pack_into(">I", blob, pack + offset, dst + pointer - stock)
        self.cpu.mem_write(dst, bytes(blob))

        def string(text):
            raw = text.encode() + b"\0"
            pos = self._alloc(len(raw))
            self.cpu.mem_write(pos, raw)
            return pos

        definitions = []
        for kind, name in menu.names:
            value = menu.vars[name]
            definitions.extend((kind, string(name), string(value) if kind == 2 else value))
        table = self._alloc(len(definitions)*4)
        self.put(table, *definitions)
        self.call(0xC05D74E9, self.app, len(menu.names), table)
        if nlogo:
            self.call(0xC05E46B9, self.app, dst + logo, nlogo, 0)
        self.call(0xC05E46B9, self.app, dst + pack, size, OUT)
        self.package = self.word(OUT)
        self.put(self.package + 0x10, dst + len(blob) - stock, stock)


def load_card(path):
    with zipfile.ZipFile(path) as card:
        core = card.read("SD/FPLBOTH.BIN")
        ui = card.read("SD/fpSup/UI/FPSUP.BIN")
        files = {}
        ids = set()
        for name in card.namelist():
            item = Path(name)
            if item.parent != Path("SD/fpSup") or item.suffix.upper() != ".BIN":
                continue
            blob = card.read(name)
            if blob[20:24] == b"COLS":
                continue  # COLOR integration is separate from the ft4 home menu.
            magic, header, size, block, entry, identity = struct.unpack_from("<4s4I4s", blob)
            if (magic != b"FSB4" or header != 48 or not 49 <= entry < size or
                    not len(blob) == size <= block <= 0x100000 or identity in ids):
                raise ValueError(f"invalid or duplicate module {name}")
            if identity != b"LUT4" and (blob[-12:-4] != b"FPL302V1" or
                    zlib.crc32(blob[:-4]) != int.from_bytes(blob[-4:], "little")):
                raise ValueError(f"invalid feature trailer {name}")
            ids.add(identity)
            files[item.name] = blob
        if sum(struct.unpack_from("<I", b, 12)[0]+128 for b in files.values()) >= v4.HEAP-v4.BLOCKS-4096:
            raise ValueError("modules exceed emulator capacity")
        return core, ui, files


def export(folder, package, out, font=None, lang="en"):
    main, data = firmware(folder)
    core, ui, files = load_card(package)
    v4.configure(main, core, ui)
    renderer = Renderer(resources(main) | resources(File(ui).logo, 0), lang, font)
    out.mkdir(parents=True, exist_ok=True)
    index = {}

    def save(menu, page, slug, title, tab):
        engine = PageEngine(main, data)
        engine.install(menu, ui)
        commands = engine.draw(page, True)
        for cmd in commands:
            if (cmd["kind"] == "text" and cmd["key"] not in renderer.strings
                    and not cmd["key"].isdigit()):
                cmd["literal"] = True
        image = renderer.draw(commands)
        image.save(out / (slug + ".png"))
        index[slug] = dict(title=title, page=page, tab=tab, warnings=sorted(renderer.warnings),
                           commands=commands)
        print(slug, page, len(commands), *index[slug]["warnings"], flush=True)
        del engine
        gc.collect()

    home = CardMenu(files)
    entries = home.pages()
    tabs = max(1, len(home.tabs()))
    for number in range(tabs):
        if tabs > 1:
            home.go(next(row["title"] for tab, _, row in entries if tab == number))
        save(home, "FT_Y6", f"home-{number+1}", "fpSup", number+1)
    for tab, _, row in entries:
        title = row["title"]
        if title.lower() == "lut manager":
            continue  # COLOR.BIN needs the separate file browser and COL-Share.
        menu = CardMenu(files)
        page = menu.open(title)
        slug = title.lower().replace(" ", "-").split("-(")[0]
        if page == "FT_Sub":
            assert menu.text(menu.heading) == title
        elif page == "FT_Zoom":
            # Replay settings.h defaults, including the inverted wide-angle bit.
            for k, value in enumerate((0, 0, 0, 1), 2):
                menu.write(f"PH_Choice{k}", value)
        elif page != "FT_HDR":
            raise ValueError(f"unexpected destination {page!r}")
        save(menu, page, slug, title, tab+1)
        if page == "FT_Sub" and len(menu.tabs()) > 1:
            for i in range(1, len(menu.tabs())):
                menu.write("FT_Key", 11)
                save(menu, page, f"{slug}-{i+1}", title, tab+1)
        if title == "Crop":
            for name, steps in (("XPan Crop", [1]), ("1.17x Crop", [1, 1]), ("Crop Zoom View", [1])):
                menu.list(name, steps)
            save(menu, page, "crop-set", title, tab+1)
        if page == "FT_Zoom":
            menu.write("PH_Choice2", 1)
            save(menu, page, "hybrid-on", title, tab+1)
    report = dict(language=lang, package=package.name, modules=list(files), images=index)
    (out / "pages.json").write_text(json.dumps(report, indent=2, ensure_ascii=False))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("package", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--font", type=Path)
    parser.add_argument("--lang", choices=["en", "zh"], default="en")
    args = parser.parse_args()
    export(args.firmware, args.package, args.out, args.font, args.lang)
