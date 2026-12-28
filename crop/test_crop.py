"""Run CROP.BIN against the real 3.02 image in Unicorn.

usage: test_crop.py MAIN.bin CROP.BIN [install|sizes|recognize|frames|colours|histogram|card|conflict ...]
MAIN.bin is your own unpacked firmware; it is only read.
"""
from pathlib import Path
import re
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC)

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "features"))
from feature_camera import BASE, MAIN, SCRATCH, SVC, Camera as Common, check_file, check_menu, check_sites  # noqa: E402

CFG = "\\fpSup\\CROP.CFG"
FULL = [(9520, 6328), (6240, 4144), (4768, 3168), (3840, 2552), (1920, 1280)]
WIDE = {False: [4080, 2672, 2040, 1648, 824], True: [3512, 2304, 1760, 1416, 712]}
RATIOS = {1: (4, 3), 2: (3, 2), 3: (16, 9), 4: (1, 1), 5: (21, 9), 6: (7, 6), 7: (141, 100), 8: (161, 129)}
SITES = [(0xC02FC5A0, 8), (0xC02FC6F0, 8), (0xC02DF5E8, 8), (0xC02DF5F4, 4), (0xC02DF768, 8), (0xC02DF798, 8), (0xC02DF7C4, 4), (0xC0B84708, 8),
         (0xC05E4F30, 8), (0xC02FB9C8, 4), (0xC02FB9E4, 4), (0xC02FB9F8, 4)]
PAGES = {"LV_STILL_MEDIUM": 0xC1F4FF2C, "LV_STILL_LARGE": 0xC1F00670}; PAGE_BYTES = 848
ROWS = [struct.unpack_from("<4I", MAIN, 0xC0B85048 - BASE + 16 * i) for i in range(35)]   # width, height, step, ratio
# Variables as the camera's start fills them: place of histogram and waveform for both letter sizes
CURVES = {0xC2F3D428: (854, 179, 162, 106), 0xC2F3D440: (764, 179, 252, 106), 0xC2F3D458: (854, 257, 162, 106), 0xC2F3D470: (764, 257, 252, 106)}
A, B, C = SCRATCH + 0x1000, SCRATCH + 0x1100, SCRATCH + 0x1200


class Camera(Common):
    def __init__(self, **kw):
        super().__init__(**kw)
        for a, place in CURVES.items(): self.put(a, *place)
        self.failed = []
        self.stub(0xC0011100, lambda *a: self.failed.append(a))          # the firmware's error check
    def claim(self, svc, a, n, stock):
        if a not in CURVES: return super().claim(svc, a, n, stock)
        assert n == 16 and self.words(stock, 4) == self.words(a, 4) == CURVES[a]
        if a == self.conflict: return -1
        self.journal.append((a, n, struct.pack("<4I", *CURVES[a]))); return 0
    def boot(self):
        super().boot()
        while self.tasks: self.run_task()
        return self
    def view(self): return self.value("Crop View")
    def show(self, name):
        self.pick("Crop View", name)
        while self.tasks: self.run_task()
    def use(self, xpan, lines=False):
        self.choose("XPan Crop", int(xpan))
        while self.tasks: self.run_task()
        self.show("Lines" if lines else "Masked")
        assert self.view() == ("Lines" if lines else "Masked")
        return self
    # The camera's own functions
    def ratio(self, kind): return self.words(self.call(0xC02DF048, kind), 2)
    def kind(self, w, h): self.put(A, w, h); return self.call(0xC02DF6D8, A)
    def coarse(self, w, h): self.put(A, w, h); return self.call(0xC02DF1E8, A)
    def developed(self, full, kind):
        self.put(A + 0xF0, B); self.put(B + 0x1C, *full); self.put(B + 0x3C, kind)
        self.call(0xC02C8650, C, A); return self.words(C, 2)
    def place(self, w, h): self.put(A, w, h); return self.words(B, 4) if self.call(0xC02DF7E0, A, B) else None
    def fullsize(self, w, h): self.put(B, w, h); return self.words(self.call(0xC02DF8C8, 0, B), 2)
    def frame(self, kind, screen=(1620, 1080)):
        """The rectangles c02fc478 and c02fc5c8 give the two lines and the two bars."""
        drawn = {}
        self.put(C + 16, *screen)
        self.put(A, *[SCRATCH + 0x1300 + 0x40 * i for i in range(4)])
        self.put(SCRATCH + 0x1300 + 0xC, C)
        def take(cpu, at, size, user):
            shape = (cpu.reg_read(UC_ARM_REG_R0) - SCRATCH - 0x1300) // 0x40
            drawn[("line1", "line2", "bar1", "bar2")[shape]] = struct.unpack("<4i", cpu.mem_read(cpu.reg_read(UC_ARM_REG_R1), 16))
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        hook = self.cpu.hook_add(UC_HOOK_CODE, take, None, 0xC02F2A00, 0xC02F2A00)
        self.call(0xC02FC478 if kind in (3, 5) else 0xC02FC5C8, 0, kind, A); self.cpu.hook_del(hook)
        assert len(drawn) == 4
        return drawn


def stock_data(cam):
    """Everything outside the always-active code words is the firmware as shipped."""
    now, was = bytearray(cam.image()), bytearray(MAIN)
    if any(cam.words(a, 4) != place for a, place in CURVES.items()): return False
    for a in CURVES: now[a - BASE:a - BASE + 16] = was[a - BASE:a - BASE + 16]
    for a, n in SITES:
        if a == 0xC0B84708: continue
        for b in (now, was): b[a - BASE:a - BASE + n] = bytes(n)
    return now == was


def t_install():
    check_file("XPan Crop")
    check_sites([s for s in SITES if s[0] != 0xC05E4F30])     # lut/upstream_file_views.py replaces it in its own simulation only
    cam = Camera().boot()
    check_menu(cam, ["XPan Crop", "Crop View", "Low Histogram"]); assert stock_data(cam) and cam.view() == "Masked"
    cam.use(True, True); assert not stock_data(cam)
    cam.use(False, False); assert stock_data(cam), "off is stock"
    assert len(cam.journal) == 19 + 8 + 2 + 3 + 6 + 1 + 34


def t_sizes():
    """Development, the place in the full picture and the size setting agree for every ratio and size."""
    cam = Camera().boot()
    for on in (False, True, False):
        cam.use(on)
        for step, full in enumerate(FULL):
            for kind in RATIOS:
                if kind == 6: continue                               # not a ratio the fp L offers
                w, h = cam.developed(full, kind)
                stock = next(r for r in ROWS if r[2:] == (step, kind))
                assert (w, h) == ((full[0], WIDE[on][step]) if kind == 5 else stock[:2]), (full, kind, w, h)
                assert cam.place(w, h) == ((full[0] - w) // 2, (full[1] - h) // 2, w, h) and not (w | h) & 7
                assert cam.fullsize(w, h) == full and cam.kind(w, h) == kind
        for kind, r in RATIOS.items(): assert cam.ratio(kind) == ((65, 24) if on and kind == 5 else r)
    menu = lambda c: [c.words(0xC0737C24 + 8 * i, 2) for i in range(5)]
    assert menu(cam.use(True)) == [(f[0], h) for f, h in zip(FULL, WIDE[True])] and not cam.failed


def t_recognize():
    """Old 21:9 and new XPan photos are known with the switch on or off; a camera without the module knows only the old ones."""
    cam, plain = Camera().boot(), Camera()
    for on in (False, True):
        cam.use(on)
        for row in ROWS: assert cam.kind(*row[:2]) == row[3] and cam.coarse(*row[:2]) == plain.coarse(*row[:2])
        for (w, _), h in zip(FULL, WIDE[True]):
            assert cam.kind(w, h) == 5 and cam.coarse(w, h) == 5 and cam.fullsize(w, h) == FULL[[f[0] for f in FULL].index(w)]
        for w, h, want in ((1620, 598, 5), (1620, 694, 5), (1620, 1080, 2), (1620, 910, 3), (640, 480, 1), (1000, 300, 9), (300, 1000, 9)):
            assert cam.kind(w, h) == want and (want == 9 or (w, h) == (1620, 598) or plain.kind(w, h) == want), (w, h)
    assert not cam.failed
    assert plain.kind(9520, 3512) == 9


def t_frames():
    plain, cam = Camera(), Camera().boot()
    for screen in ((1620, 1080), (1440, 960), (1920, 1280)):
        W, H = screen
        for on in (False, True):
            for kind in (1, 3, 4, 5, 7, 8):
                native = plain.frame(kind, screen); masked = cam.use(on, False).frame(kind, screen); lines = cam.use(on, True).frame(kind, screen)
                if not (on and kind == 5): assert masked == native, "masked is the stock view"
                assert lines["line1"] == masked["line1"] and lines["line2"] == masked["line2"], "lines stay where they were"
                a, b, c, d = (masked[n] for n in ("bar1", "bar2", "line1", "line2"))
                if kind in (3, 5):
                    assert a[:2] == (0, 0) and a[2] == W and b[1] + b[3] == H and c == (0, a[3] - 2, W, 2) and d == (0, b[1], W, 2)
                    assert lines["bar1"] == (0, c[1] - 1, W, 4) and lines["bar2"] == (0, d[1] - 1, W, 4)
                    shown, free = W / (b[1] - a[3]), c[1] - 1
                else:
                    assert a[:2] == (0, 0) and a[3] == H and b[0] + b[2] == W and c == (a[2] - 2, 0, 2, H) and d == (b[0], 0, 2, H)
                    assert lines["bar1"] == (c[0] - 1, 0, 4, H) and lines["bar2"] == (d[0] - 1, 0, 4, H)
                    shown, free = (b[0] - a[2]) / H, c[0] - 1
                want = 65 / 24 if on and kind == 5 else RATIOS[kind][0] / RATIOS[kind][1]
                assert abs(shown / want - 1) < .012, (screen, kind, shown); assert free > 0
                if screen == (1620, 1080) and on: print("  ", "XPan" if kind == 5 else "%d:%d" % RATIOS[kind], "shown as %.3f," % shown, free, "pixels free outside each line")


def colour(cam, kind, opaque):
    """What c02fb898 loads for colour 5 (bars) or 6 (lines): palette entry, run on the camera's own code."""
    got = []
    def take(cpu, at, size, user):
        if at in (0xC02FB9B4, 0xC02FB9C8, 0xC02FB9E4, 0xC02FB9F8): got.append(struct.unpack("<I", cpu.mem_read(at, 4))[0])
    hook = cam.cpu.hook_add(UC_HOOK_CODE, take, None, 0xC02FB898, 0xC02FBA40)
    cam.stub(0xC0021B20, lambda *a: B + 0x200); cam.put(B + 0x25C, B)      # c0021b60 is the camera's own
    cam.put(B + 860 + 0x34, opaque); cam.put(A, 0, kind)
    cam.call(0xC02FB898, A, C, 0, 0); cam.cpu.hook_del(hook)
    word, = got; assert word >> 12 == 0xE3A00
    return struct.unpack("<4b", struct.pack("<I", cam.word(0xC0B89E1C + 4 * (word & 0xFF))))


def t_colours():
    """White lines (Y 255, opaque) over black strips, whatever the camera's own setting for the bars is."""
    black, white = (-1, 0, 0, 0), (-1, -1, 0, 0)
    cam = Camera().boot()
    for opaque in (0, 1):
        stock = [colour(Camera(), kind, opaque) for kind in (5, 6)]
        cam.use(True, True); assert [colour(cam, kind, opaque) for kind in (5, 6)] == [black, white]
        cam.use(True, False); assert [colour(cam, kind, opaque) for kind in (5, 6)] == stock
        cam.use(False, True); assert colour(cam, 6, opaque) == white
        cam.use(False, False)
    assert stock_data(cam)


def places(cam, page):
    """Frame, grid and curve of the histogram and the waveform, as the camera reads them."""
    raw = bytes(cam.cpu.mem_read(PAGES[page], PAGE_BYTES)); was = MAIN[PAGES[page] - BASE:PAGES[page] - BASE + PAGE_BYTES]
    found = []
    for i in range(PAGE_BYTES - 3):
        old, = struct.unpack_from(">f", was, i)
        if 27 < old < 1025 and old == int(old) and was[i + 3] == 0: found.append((int(old), struct.unpack_from(">f", raw, i)[0]))
    curve = [cam.words((0xC2F3D428, 0xC2F3D458)[page.endswith("LARGE")] + 24 * i, 4) for i in range(2)]
    return found, curve


def t_histogram():
    """Opening a live view page puts frame and curve below a wide picture or back, always both."""
    cam = Camera().boot(); ratio = [2]
    cam.stub(0xC0021B20, lambda *a: B + 0x200); cam.put(B + 0x25C, B)      # c0021b60 is the camera's own
    def open_page(name):
        cam.put(B + 0x3C, ratio[0])
        cam.put(A, 0, 0); cam.cpu.mem_write(C, name.encode() + b"\0")
        saved = cam.call(0xC05E4F31, A, C, A + 16)
        assert saved == 0xFFFFFFFF, "an empty list of pages: not found, as without the module"
        assert not cam.cpu.mem_read(A, 8).strip(b"\0")
    low = {852: 682, 762: 682, 177: 561, 255: 561, 166: 336, 256: 336, 110: 58, 82: 41, 55: 27, 28: 13, 252: 332}
    for page in PAGES:
        other = next(p for p in PAGES if p != page)
        native = places(Camera(), page)
        for kind in (2, 5, 5, 3, 5, 1):
            ratio[0] = kind; open_page("LV_CINE_MEDIUM"); before = places(cam, page), places(cam, other)
            cam.use(False, False); assert (places(cam, page), places(cam, other)) == before, "never without opening the page"
            open_page(page); found, curve = places(cam, page)
            assert places(cam, other) == before[1]
            if kind != 5: assert (found, curve) == native; continue
            moved = [(a, b) for a, b in found if a != b]; assert len(moved) == (34 if page.endswith("LARGE") else 32)
            assert all(low[a] == b for a, b in moved) and curve == [(684, 563, 332, 54)] * 2
            # nothing with one of these numbers stayed behind
            assert not [a for a, b in found if a == b and a in low and a != 256 and a != 28], [a for a, b in found if a == b and a in low]
        cam.choose("Low Histogram", 0); ratio[0] = 5; open_page(page); assert places(cam, page) == native
        cam.choose("Low Histogram", 1); open_page(page); assert places(cam, page) != native
        ratio[0] = 2; open_page(page)
    while cam.tasks: cam.run_task()
    assert stock_data(cam)
    # the page of the cine view has the frame in the same place
    assert MAIN.find(struct.pack(">4f", 682, 561, 336, 58), 0xC1E69AEA - BASE, 0xC1EB9F2D - BASE) > 0


def t_names():
    """The ratio is called XPan in every language while it is XPan, and nothing else is renamed."""
    entry = lambda text, name: re.findall(rb"\x08\x00{3}\r\x00{3}(\d{4})\x00" + name + rb"\x00", bytes(text))
    stock = entry(MAIN, b"21 : 9"); assert stock == [b"0292", b"0900"] * 17 and not entry(MAIN, b"XPan")
    cam = Camera().boot(); assert entry(cam.image(), b"21 : 9") == stock
    cam.use(True); assert entry(cam.image(), b"XPan") == stock and not entry(cam.image(), b"21 : 9")
    cam.use(False); assert entry(cam.image(), b"21 : 9") == stock and stock_data(cam)
    for a, n, was in cam.journal:
        if n == 8 and was[1:7] == b"21 : 9": assert was == MAIN[a - BASE:a - BASE + 8]


def t_card():
    cam = Camera().boot().use(True, True); saved = cam.files[CFG]; assert len(saved) == 16
    cam.choose("Low Histogram", 0)
    while cam.tasks: cam.run_task()
    c = Camera(files={CFG: cam.files[CFG]}).boot(); assert c.view() == "Lines" and c.value("Low Histogram") == "Off"
    again = Camera(files={CFG: saved}).boot()
    assert again.view() == "Lines" and again.ratio(5) == (65, 24) and again.frame(5) == cam.frame(5)
    for i in range(16):
        bad = bytearray(saved); bad[i] ^= 0x15
        c = Camera(files={CFG: bytes(bad)}).boot(); assert c.view() == "Masked" and stock_data(c)
    late = Camera(files={CFG: saved}); Common.boot(late); late.show("Lines")  # a choice before the file was read wins
    assert late.view() == "Lines" and late.ratio(5) == (21, 9)


def t_conflict():
    """If anything is taken, no row appears and nothing changes."""
    first = Camera().boot()
    for a, n, _ in first.journal:
        cam = Camera(conflict=a).boot()
        assert not cam.rows and not cam.tasks and cam.ratio(5) == (21, 9) and cam.kind(9520, 4080) == 5
        assert cam.frame(5) == Camera().frame(5)


for part in sys.argv[3:] or ["install", "sizes", "recognize", "frames", "colours", "histogram", "names", "card", "conflict"]:
    globals()["t_" + part](); print("ok", part)
