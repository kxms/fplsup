"""The menu of feature BINs, run by the v4 loader's own code.

usage: test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN A.BIN B.BIN ...
FPLBOTH.BIN and FPSUP.BIN (from fpSup/UI) are the loader files on your card,
Preview 12, without the settings page; they are only read. The loader's machine
code sorts the rows, fills the pages and answers the keys. Only the GUI below it
is replaced: the variables it would draw are kept here, and open(), press() and
back() write what the page file writes for each key. Fails when any row opens a
list with an empty line, a value cannot be reached, or a row is lost on the way.
"""
from build_menu_page import HOME_OPEN, File, TITLE, add_page
from hashlib import sha256
from pathlib import Path
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC)

LOADER = 0xD0800000         # the camera moves the loader into memory of its own; no address from the file holds


def moved(image, card, at, linked, table, fixes):
    """The image as the camera runs it, its addresses changed by the table that comes with it."""
    out, by = bytearray(image), LOADER - linked
    for offset, kind, value, movable in struct.iter_unpack("<4I", card[at + table:at + table + 16 * fixes]):
        assert movable and kind in (2, 28, 29, 43, 44), (hex(offset), kind)
        word, value = struct.unpack_from("<I", image, offset)[0], value + by
        if kind == 2: word = word + by & 0xFFFFFFFF
        elif kind in (43, 44):
            half = value >> 16 if kind == 44 else value & 0xFFFF
            word = word & 0xFFF0F000 | (half & 0xF000) << 4 | half & 0xFFF
        struct.pack_into("<I", out, offset, word)       # 28, 29: branches within the image stay as they are
    return bytes(out)


# Places in this one loader: services, show a page of rows, publish the pages, the GUI's own page
# loading (not run), the HDR feature's row and its service pointer, the page owner.
# Verify the exact resident build before using its UI addresses. The combined
# test image has the real Hybrid Zoom rows in addition to the HDR rows.
MENU_LAYOUT = {
    "ec6d1ea9334c85fc57728dcd85655382d2c31536fd117d0a4e4f78c7002f8c81":
        (0xD34E4, 0xD2E34, 0xD2238, 0xD62F8, 0xD0B14, 0xD085C, 0xD0D70, 0x48F4),
    "f340d5e31ca26c6e3031ad05c0b050497bd6f60baf00028469c0253bff7640bc":
        (0xD2B50, 0xD24A0, 0xD18A4, 0xD5964, 0xD02AC, 0xD0004, 0xD03DC, 0x48F4),
    "500e705b6308fe6f770f81f7871df3e18b9f3b17e145d917d0dad7cecd66f627":
        (0xD336C, 0xD2CBC, 0xD20C0, 0xD6180, 0xD099C, 0xD06E4, 0xD0BF8, 0x48F4),
    "db474f8715c4f270bac00d24a3dbddd22d9787c8d423ba3f39d8afcadb254193":
        (0xD29D0, 0xD2320, 0xD1724, 0xD57E4, 0xD012C, 0xCFE84, 0xD025C, 0x48F4),
    "3bdbd68135bf0bc893d52d9ca676092e1387e43fdc816e25ad12596722a6960a":
        (0xD306C, 0xD29BC, 0xD1DC0, 0xD5F10, 0xD053C, 0xD0284, 0xD0798),
    "111f655ba92350f2b6456c86b27da855011280ef00a8c99ad6d69eea71dd7589":
        (0xD26D0, 0xD2020, 0xD1424, 0xD5574, 0xCFCCC, 0xCFA24, 0xCFDFC),
    "235926f8490fdb0c9f8aa20b38c690010c4946cfdc254dccb578cfbc846d24d7":
        (0xD1CB0, 0xD1600, 0xD0A04, 0xD4B54, 0xCF2AC, 0xCF004, 0xCF3DC),
    "34c1cf1445fd46c1e3c1c3cfa6fa07fe98244819bbeb1602b414740cc3d32945":
        (0xD34A4, 0xD2DF4, 0xD21F8, 0xD6348, 0xD0974, 0xD06BC, 0xD0BD0),
}
def configure(main, card, pages):
    """Select a verified loader once, before creating the menu instances."""
    global MAIN, PAGES, IMAGE, INIT, SHOW, PUBLISH, REGISTER, HDR_ROW, HDR_SERVICE, UI_STATE, RUNNING
    at = card.index(b"DHL1")
    _, linked, size, fixes, _, _, table, _ = struct.unpack_from("<8I", card, at)
    image = card[at + 32:at + 32 + size]
    layout = MENU_LAYOUT.get(sha256(image).hexdigest())
    if not layout:
        raise ValueError("unverified loader layout")
    RUNNING = layout[7] if len(layout) == 8 else 0x499C
    MAIN, PAGES = main, pages
    IMAGE = moved(image, card, at, linked, table, fixes)
    INIT, SHOW, PUBLISH, REGISTER, HDR_ROW, HDR_SERVICE, UI_STATE = (LOADER + o for o in layout[:7])


RUNNING, UI_OWNER, UI_HOME, OWNERS = 0x499C, 0x4D60, 0x4D64, 0x2494
BASE, STOP, STACK, STATE, JOURNAL, HOME, BLOCKS, HEAP = (
    0xC0000000, 0xC7F00000, 0xC7E00000, 0xD0000000, 0xD0010000, 0xD0100000, 0xD0200000, 0xD0400000)
POST_INT, POST_TEXT, WATCH, VARIABLE = 0xC0590078, 0xC0590128, 0xC055D0C8, 0xC05D74E8
JUMP, LIST = 1, 3                                              # kinds of rows, see standalone.h
BACK, OPEN, UP, DOWN, CLOSED = 0, 1, 11, 21, 31          # what the page tells, see build_menu_page.py


class Menu:
    timeout = 0

    def __init__(self, files, known=True, zoom=False, pages=None):
        if pages is None: pages = PAGES
        head = struct.unpack_from("<13I", pages)
        text_at = lambda o: pages[o:pages.index(b"\0", o)].decode()
        self.names = [(k, text_at(n)) for k, n, _ in struct.iter_unpack("<3I", pages[head[8]:head[8] + 12 * head[7]])]
        self.request = HOME + struct.unpack_from("<8I", pages, head[11])[7]
        self.heading = HOME + pages.find(TITLE.encode())
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.mem_map(BASE, 0x8000000); cpu.mem_write(BASE, MAIN)
        cpu.mem_map(0xD0000000, 0x1000000)
        cpu.mem_write(LOADER, IMAGE)
        cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000); cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.vars, self.watch, self.heap, self.saved, self.stubs = {}, {}, HEAP, 0, {}
        self.page_wrote = None
        self.listed, self.cursor = None, 0          # the row whose list is open, the mark in it
        zero = lambda *_: 0
        for a, f in ((0xC001D038, self.alloc), (POST_INT, self.post), (POST_TEXT, self.post), (WATCH, self.watching),
                     (VARIABLE, zero), (REGISTER, zero), (0xC000E91C, zero), (0xC000EABC, zero), (0xC0016A58, self.task),
                     (0xC0016BC0, zero), (0xC0029320, lambda *_: 1)):
            self.stub(a, f)
        # What GRAIN and DOUBLE ask the camera: the Standard colour, single photos.
        facts = HEAP - 0x1000
        self.put(0xC31AB9B4, facts); self.put(facts + 28, facts + 0x100)
        for a, f in ((facts + 0x100, lambda *_: 16), (0xC008D608, zero), (0xC0068620, zero), (0xC001CF78, zero), (0xC001E640, lambda *_: facts + 0x200),
                     (0xC0029120, zero), (0xC0203B70, zero), (0xC0203D60, lambda *_: facts + 0x200)):
            self.stub(a, f)
        for a in (0xC0021B20, 0xC0021B60): self.stub(a, lambda *_: facts + 0x800)     # INFO asks for the settings at work
        self.peaking = 0xFFFF                           # the camera's setting that Rangefinder shows
        def peaking(obj, value, *_): self.peaking = value; return 0
        self.enlarge = 0
        # Face/Eye Detection, whose kept answer is dropped: the way to its object, as features/focus.h goes it.
        self.put(facts + 0xC00, facts + 0xC20); self.put(facts + 0xC24, facts + 0xD00); self.put(facts + 0xDE4, facts + 0xEF0)
        self.stub(facts + 0xEF0, lambda *_: facts + 0xC40)
        for a, f in ((0xC0055120, lambda *_: facts + 0xC00), (0xC0057C78, lambda *_: self.enlarge), (0xC0057C40, lambda o, v, *_: setattr(self, "enlarge", v) or 0), (0xC0058300, lambda *_: self.peaking), (0xC00582C8, peaking)): self.stub(a, f)
        if not known: self.put(SHOW + 0x20, self.word(SHOW + 0x20) ^ 1)     # any other loader
        assert self.call(INIT, STATE, 0x8000, HEAP) == STATE
        self.put(STATE, 7)
        self.put(STATE + 0x78, JOURNAL, JOURNAL, JOURNAL + 0x8000)
        self.put(STATE + OWNERS, 1); self.put(STATE + UI_OWNER, 0)
        self.put(STATE + UI_HOME, HOME); cpu.mem_write(HOME, pages)
        self.put(0xC37B6B10, HEAP)                     # the GUI is there
        self.put(HDR_SERVICE, STATE); self.put(UI_STATE, STATE)
        self.put(STATE + RUNNING, 1)
        block = BLOCKS
        self.rows = {}
        self.prepare_modules(facts)
        for name, data in files.items():
            h = struct.unpack_from("<12I", data)
            cpu.mem_write(block, data + bytes(h[3] - len(data)))
            before = self.word(STATE + 0x4A34)
            assert self.call(block + h[4], block, STATE, 0) == 0, name
            self.rows[name] = self.word(STATE + 0x4A34) - before
            block = (block + h[3] + 127) & ~63
        self.photo_rows()
        if zoom:                                        # in other packages the loader has this row
            # A group of four settings, shown by the loader's own function: show(STATE, rows, 4).
            self.zoomed, names, code, rows = [], facts + 0x380, facts + 0x340, facts + 0x400
            cpu.mem_write(facts + 0x320, b"Hybrid Zoom (Photo)\0"); cpu.mem_write(facts + 0x3A0, b"Off\0On\0"); self.put(names, facts + 0x3A0, facts + 0x3A4)
            self.put(code, 0xE92D4010, 0xE59F0010, 0xE59F1010, 0xE3A02004, 0xE59F300C, 0xE12FFF33, 0xE8BD8010, STATE, rows, SHOW)
            for i in range(4): self.put(rows + 32 * i, 2 << 16 | LIST, facts + 0x320, 0, facts + 0x500, facts + 0x504, names, 0, i)
            self.stub(facts + 0x500, zero); self.stub(facts + 0x504, lambda arg, v, *_: self.zoomed.append((arg, v)) or 0)
            self.put(facts + 0x300, JUMP, facts + 0x320, 0, 0, 0, 0, code, 0)
            assert self.call(self.word(STATE + 64), STATE, facts + 0x300) < 64
        self.put(STATE + RUNNING, 0)
        assert self.call(PUBLISH, STATE) == 0
        # The GUI starts with the first values in the page file, now filled in.
        for i, (kind, name) in enumerate(self.names):
            v = self.word(HOME + head[8] + 12 * i + 8)
            self.vars[name] = self.text(HOME + v & 0xFFFFFFFF) if kind == 2 else v

    def prepare_modules(self, facts):
        """Optional emulated services for additional v4 modules."""

    def photo_rows(self):
        assert self.call(self.word(STATE + 64), STATE, HDR_ROW) < 64

    def stub(self, address, fn):
        def hook(cpu, at, size, user):
            r = fn(*[cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(4)])
            cpu.reg_write(UC_ARM_REG_R0, r & 0xFFFFFFFF); cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        self.stubs[address] = self.cpu.hook_add(UC_HOOK_CODE, hook, None, address, address)
    def word(self, a): return struct.unpack("<I", self.cpu.mem_read(a, 4))[0]
    def put(self, a, *v): self.cpu.mem_write(a, struct.pack(f"<{len(v)}I", *v))
    def text(self, a): return bytes(self.cpu.mem_read(a, 512)).split(b"\0")[0].decode()
    def call(self, address, *args):
        for i, v in enumerate(args): self.cpu.reg_write(UC_ARM_REG_R0 + i, v)
        self.cpu.reg_write(UC_ARM_REG_SP, STACK); self.cpu.reg_write(UC_ARM_REG_LR, STOP)
        self.cpu.emu_start(address, STOP, timeout=self.timeout)
        assert self.cpu.reg_read(UC_ARM_REG_PC) == STOP and self.cpu.reg_read(UC_ARM_REG_SP) == STACK
        return self.cpu.reg_read(UC_ARM_REG_R0)
    def alloc(self, heap, n, *_):
        self.heap += (n + 63) & ~63; at = self.heap - ((n + 63) & ~63)
        # The features see it 0x80000000 higher (spare in standalone.h).
        return at - 0x80000000 if self.cpu.reg_read(UC_ARM_REG_LR) >= BLOCKS else at
    def post(self, _, name, value, *__):
        name = self.text(name); assert name in self.vars or not self.watch or name.startswith("FT_"), name
        kind = next(k for k, n in self.names if n == name)
        self.vars[name] = self.text(value) if kind == 2 else value
        if name.startswith("FT_Default") and name[-1] == str(self.listed): self.cursor = value    # the page moves its mark
        return 0
    def watching(self, gui, name, fn, *_): self.watch.setdefault(self.text(name), []).append(fn); return 0
    def task(self, *_): self.saved += 1; return 5
    def write(self, name, value):
        """The page changes a variable: the loader's callbacks run."""
        self.vars[name] = value
        self.put(HOME - 0x100 + 8, value)
        for fn in self.watch[name]: self.call(fn, HOME - 0x100)

    # What the camera shows
    def slot(self, bank, k):
        g = lambda name: self.vars[f"{bank}_{name}{k}"]
        if not g("Visible"): return None
        toggle = g("Tog")
        lines = ["Off", "On"] if toggle else [self.vars[f"{bank}_I{k}{c}"] for c in "abc"]
        lines = lines[:g("Max") + 1]
        assert g("PopH") == 81 * len(lines) and not g("Lock")
        value = ("Off" if g("TOff") else "On" if g("TOn") else "?") if toggle else g("A")
        return dict(title=g("N"), value=value, lines=lines, at=g("Default"), jump=bool(g("Jump")))
    def tabs(self): return [i for i in range(1, 8) if self.vars[f"FT_TabVisible{i}"]]
    def tab(self): return next(i for i in range(1, 8) if self.vars[f"FT_TabActive{i}"]) - 1
    def pages(self):
        """Every row of the page that is open, tab after tab."""
        n, found = self.word(STATE + 0x4A34), []
        for _ in range(8): self.write("FT_Key", 10)
        tabs = 1 if n <= 6 else 1 + (n - 1) // 5
        assert len(self.tabs()) == (tabs if n > 6 else 0) and self.vars["FT_Title"] == (n > 6)
        for tab in range(tabs):
            assert self.tab() == tab
            shown = [(k, s) for k in range(6) if (s := self.slot("FT", k))]
            assert [k for k, _ in shown] == list(range(n > 6, (n > 6) + len(shown))) and shown
            found += [(tab, k, s) for k, s in shown]
            if tab + 1 < tabs: self.write("FT_Key", 11)
        assert len(found) == n
        return found
    def go(self, title):
        tab, k, row = next(r for r in self.pages() if r[2]["title"] == title)
        while self.tab() != tab: self.write("FT_Key", 10)
        return k, row
    def open(self, title):
        """OK on a row of the fpSup page. Returns the page that opens, if any."""
        k, row = self.go(title)
        go = self.vars["FT_Go"]
        self.write("FT_Key", 41 + k)
        if self.vars["FT_Go"] == go: return None
        page = self.text(self.request)
        self.write("FT_Go", 0)                  # the page that opens writes it
        assert self.text(self.request) == ""
        return page
    def back(self, menu=True):
        """MENU on the settings page; or the fpSup page opens some other way."""
        if menu: self.write("PH_Choice2", BACK); self.write("FT_Go", 0)
        # The camera tells of a variable only when its value is another than before.
        told = [v for was, v in zip((self.page_wrote, *HOME_OPEN), HOME_OPEN) if v != was]; self.page_wrote = HOME_OPEN[-1]
        assert told, "the loader does not hear that the fpSup page is open"
        for v in told: self.write("PH_Choice5", v)
        assert self.vars["PH_Choice2"] == self.vars["PH_Choice5"] == 255
    def list(self, title, steps, take=True):
        """OK on a row, UP (-1) and DOWN (1) in its list, then OK, or MENU to leave it. Returns what the list showed."""
        k, row = self.go(title)
        self.listed, self.cursor = k, row["at"]
        self.write("FT_Key", 21 + k); self.write("PH_Choice2", OPEN + k)
        seen = [self.slot("FT", k)["lines"][self.cursor]]
        for step in steps:
            self.cursor = min(max(self.cursor + step, 0), self.vars[f"FT_Max{k}"])
            self.write("PH_Choice2", (DOWN if step > 0 else UP) + k)
            full(self.slot("FT", k), at=False); seen.append(self.slot("FT", k)["lines"][self.cursor])
        if take: self.write(f"FT_Choice{k}", self.cursor); assert self.vars[f"FT_Choice{k}"] == 255
        self.write("FT_Key", 20); self.write("PH_Choice2", CLOSED + k)
        self.listed = None
        return seen


def full(row, at=True):
    """A list on the screen has a word in every line and starts on the current one."""
    assert row["lines"] and all(t.strip() for t in row["lines"]), f"{row['title']}: OK opens an empty list"
    assert not at or row["lines"][row["at"]] == row["value"], row


def values(menu, title):
    """Scroll to the first value and to the last; take each one; leave the setting as it was."""
    now = lambda: menu.go(title)[1]
    start = now(); full(start)
    menu.list(title, [-1] * 20, take=False); assert now() == start         # leaving a list changes nothing
    found = list(dict.fromkeys(menu.list(title, [-1] * 20 + [1] * 20, take=False)[20:])); assert now() == start
    if found[-1] in ("Forget", "Start Over", "Save Now"):                   # does something and leaves the value alone
        menu.list(title, [1] * 20); full(now()); assert now()["value"] == start["value"] or found[-1] != "Save Now" or title == "Report"
    if title == "Report": assert now()["value"] == "Saving"; return ["Not Saved", "Save Now"]
    for i, v in enumerate(found):
        if v in ("Forget", "Start Over", "Save Now"): continue
        assert menu.list(title, [-1] * 20 + [1] * i)[-1] == v
        full(now()); assert now()["value"] == v, (title, v, now())
    if start["value"] in found: menu.list(title, [-1] * 20 + [1] * found.index(start["value"]))
    assert now()["value"] == start["value"]
    return found


def check(files):
    menu = Menu(files)
    home = menu.pages(); titles = [r[2]["title"] for r in home]
    assert titles == sorted(titles, key=str.lower) and len(set(titles)) == len(titles)
    print("fpSup page:", ", ".join(titles))
    assert all(n == 1 for n in menu.rows.values()), menu.rows
    seen = {}
    for title in titles:
        if title in ("HDR", "Eye Crosshair"): continue      # one switch, no page
        k, _ = menu.go(title); tab = menu.tab() if len(titles) > 6 else 0
        assert menu.open(title) == "FT_Sub" and menu.text(menu.heading) == title
        rows = [r[2] for r in menu.pages()]
        assert not any(r["jump"] for r in rows)
        seen[title] = {r["title"]: values(menu, r["title"]) for r in rows}
        print(f"  {title}: {len(rows)} settings on {max(len(menu.tabs()), 1)} tab(s)")
        for t, v in seen[title].items(): print(f"    {t}: {' / '.join(v)}")
        menu.back()
        assert len(titles) <= 6 or menu.tab() == tab                            # back on the tab it came from
        assert menu.pages() == home, title
        # Left by half-pressing the shutter: the fpSup page opens without MENU. Also twice in a row.
        assert menu.open(title) == "FT_Sub"; menu.back(menu=False); menu.back(menu=False); assert menu.pages() == home
        assert menu.open("HDR") == "FT_HDR" and menu.vars["PH_N0"] == "HDR Strength"
        menu.back(menu=False); assert menu.pages() == home
    if "Camera Info" in titles:             # the report has every feature, though it is made while its own page is open
        d = bytes(menu.cpu.mem_read(HEAP, menu.heap - HEAP)); text = d[d.index(b"Camera Info 1 for"):].split(b"\0")[0].decode().split("[Features]\r\n")[1].split("\r\n\r\n")[0].split("\r\n")
        told = {}
        for l in text:
            if not l.startswith("  "): told[l.split(" = ")[0]] = own = []
            else: own.append(l[2:].split(" = ")[0]); assert l.split(" = ")[1], l
        assert {t: told[t] for t in seen if t != "Camera Info"} == {t: list(v) for t, v in seen.items() if t != "Camera Info"} and "Camera Info" not in told, told
    return menu, seen


if __name__ == "__main__":
    MAIN, CARD, OLD = (Path(p).read_bytes() for p in sys.argv[1:4])
    PAGES = add_page(File(OLD)).build()
    FILES = {Path(p).name: Path(p).read_bytes() for p in sys.argv[4:]}
    configure(MAIN, CARD, PAGES)
    menu, seen = check(FILES)
    for name, data in FILES.items(): check({name: data})
    assert check(dict(list(FILES.items())[::-1]))[1] == seen

    # With another loader, or a page file without our page, every setting has its own row.
    want = [t for m in seen.values() for t in m] + ["HDR"]
    # That page has room for seven tab marks of five rows each. Later tabs have no mark, but open too.
    for flat in (Menu(FILES, known=False), Menu(FILES, pages=OLD)):
        if len(want) > 35:
            rows = []
            for _ in range(1 + (len(want) - 1) // 5):
                rows += [r for k in range(6) if (r := flat.slot("FT", k))]; flat.write("FT_Key", 11)
            assert sorted(r["title"] for r in rows) == sorted(want) and len(flat.tabs()) == 7
            for r in rows:
                if not r["jump"]: full(r)
            continue
        rows = [r[2] for r in flat.pages()]
        assert sorted(r["title"] for r in rows) == sorted(want)
        for r in rows:
            if r["jump"]: assert r["title"] == "HDR"
            else: full(r)
    print(f"another loader or page file: {len(rows)} rows on the fpSup page, every list has its texts")
    # Hybrid Zoom keeps its page: our signals never touch its settings.
    both = Menu(FILES, zoom=True)
    title = next(iter(seen))
    for _ in range(2):
        assert both.open("Hybrid Zoom (Photo)") == "FT_Zoom" and both.vars["PH_N2"] == "Hybrid Zoom (Photo)"
        both.zoomed.clear(); both.write("PH_Choice2", 1); assert both.zoomed == [(0, 1)]      # its own keys do work
        both.back(menu=False); assert len(both.zoomed) == 1
        assert both.open(title) == "FT_Sub" and both.text(both.heading) == title
        values(both, next(iter(seen[title]))); both.back(); assert len(both.zoomed) == 1
    print("every module alone, all together, in both orders: every value can be reached, every row comes back")
