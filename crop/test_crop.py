"""Run CROP.BIN against the real 3.02 image in Unicorn.

usage: test_crop.py MAIN.bin CROP.BIN DATA.bin [install|sizes|follow|recognize|develop|frames|colours|histogram|names|pictures|card|conflict ...]
MAIN.bin and DATA.bin (the data section, at c2f06a00) are your own unpacked
firmware; they are only read. For the histogram the camera's own interface
engine opens its live view pages; only the graphics chip is a stand-in.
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
XPAN, TELE = [3512, 2304, 1760, 1416, 712], [(8128, 5400), (5328, 3536), (4080, 2712), (3280, 2184), (1648, 1096)]
PLACES = {"Off": 0, "for 21:9": 5, "for 16:9": 3, "for 4:3": 1, "for 7:6": 8, "for 1:1": 4}     # and the camera's number of each ratio
RATIOS = {1: (4, 3), 2: (3, 2), 3: (16, 9), 4: (1, 1), 5: (21, 9), 6: (7, 6), 7: (141, 100), 8: (161, 129)}
SITES = [(0xC02DF1E8, 8), (0xC0427BBC, 8), (0xC02FC5A0, 8), (0xC02FC6F0, 8), (0xC02DF5E8, 8), (0xC02DF5F4, 4), (0xC02DF768, 8), (0xC02DF798, 8), (0xC02DF7C4, 4),
         (0xC05E44D0, 8), (0xC05FE28C, 8), (0xC02FB9C8, 4), (0xC02FB9E4, 4), (0xC02FB9F8, 4)]
PAGES = {"LV_STILL_MEDIUM": 0xC1F4FF2C, "LV_STILL_LARGE": 0xC1F00670}; PAGE_BYTES = 848
ROWS = [struct.unpack_from("<4I", MAIN, 0xC0B85048 - BASE + 16 * i) for i in range(35)]   # width, height, step, ratio
# Variables as the camera's start fills them: place of histogram and waveform for both letter sizes
CURVES = {0xC2F3D428: (854, 179, 162, 106), 0xC2F3D440: (764, 179, 252, 106), 0xC2F3D458: (854, 257, 162, 106), 0xC2F3D470: (764, 257, 252, 106)}
A, B, C = SCRATCH + 0x1000, SCRATCH + 0x1100, SCRATCH + 0x1200


class Camera(Common):
    def __init__(self, **kw):
        super().__init__(**kw)
        for a, place in CURVES.items(): self.put(a, *place)
        self.failed, self.returns = [], {}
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
    def put_at(self, title, place):
        """Choose a place in the list, scrolled to as with the camera's arrow keys."""
        r = self.row(title); get = lambda: self.call(self.word(r + 12), self.word(r + 28))
        window = self.word(r + 20) + 12; get(); self.put(window + 8, 1)         # the list is open
        names = list(PLACES); self.put(window, max(0, min(names.index(place) - 1, 3)))
        lines, _ = self.lines(title); v = lines.index(place)
        assert self.call(self.word(r + 16), self.word(r + 28), v) == 0; self.put(window + 8, 0)
        while self.tasks: self.run_task()
        assert self.value(title) == place
        return self
    def use(self, xpan, lines=False, tele="Off"):
        """xpan: a place, or True for that of 21:9."""
        self.put_at("1.17x Crop", "Off"); self.put_at("XPan Crop", xpan if isinstance(xpan, str) else "for 21:9" if xpan else "Off")
        self.put_at("1.17x Crop", tele)
        self.show("Lines" if lines else "Masked")
        assert self.view() == ("Lines" if lines else "Masked")
        return self
    # The camera's own functions
    def ratio(self, kind): return self.words(self.call(0xC02DF048, kind), 2)
    def kind(self, w, h): self.put(A, w, h); return self.call(0xC02DF6D8, A)
    def coarse(self, w, h): self.put(A, w, h); return self.call(0xC02DF1E8, A)
    def chosen(self, step, kind):
        """The ratio the camera works with after one is selected: c0021c40 makes it from the size in the list of the setting."""
        i = [5, 3, 2, 7, 1, 8, 4].index(kind); size = self.words(0xC0737C24 + 44 * i + 8 * step, 2)
        self.cpu.mem_write(B, bytes(0x600)); self.put(B + 0x1C, *size); self.put(A, B); self.call(0xC0021C40, A)
        return self.word(B + 0x3C)
    def developed(self, full, kind):
        self.put(A + 0xF0, B); self.put(B + 0x1C, *full); self.put(B + 0x3C, kind)
        self.call(0xC02C8650, C, A); return self.words(C, 2)
    def place(self, w, h): self.put(A, w, h); return self.words(B, 4) if self.call(0xC02DF7E0, A, B) else None
    def fullsize(self, w, h): self.put(B, w, h); return self.words(self.call(0xC02DF8C8, 0, B), 2)
    def frame(self, kind, screen=(1620, 1080)):
        """The rectangles c02fc3e8 gives the two lines and the two bars, and in self.colours what each is drawn as."""
        drawn = {}; self.colours = {}; objects = [SCRATCH + 0x1300 + 0x40 * i for i in range(4)]
        for i, o in enumerate(objects): self.put(o + 4, 5 if i > 1 else 6)
        self.stub(0xC02FB698, lambda k, *_: k); self.stub(0xC0021B20, lambda *a: B + 0x200); self.put(B + 0x25C, B); self.put(B + 0x3C, kind)
        self.put(C + 16, *screen)
        self.put(A, *[SCRATCH + 0x1300 + 0x40 * i for i in range(4)])
        for o in objects: self.put(o + 0xC, C)
        def take(cpu, at, size, user):
            shape = (cpu.reg_read(UC_ARM_REG_R0) - SCRATCH - 0x1300) // 0x40
            name = ("line1", "line2", "bar1", "bar2")[shape]; self.colours[name] = self.word(objects[shape] + 4)
            drawn[name] = struct.unpack("<4i", cpu.mem_read(cpu.reg_read(UC_ARM_REG_R1), 16))
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        hook = self.cpu.hook_add(UC_HOOK_CODE, take, None, 0xC02F2A00, 0xC02F2A00)
        shown = self.call(0xC02FC3E8, 0, A); self.cpu.hook_del(hook)
        assert len(drawn) == (4 if shown else 0)
        return drawn
    def region(self, w, h, raw=(9520, 6328), zoom=(0, 0)):
        """The part of the sensor a photo of this size is developed from, by the camera's own c0427b68 and
        c01a7691: width, height, x, y. zoom: what the crop zoom leaves out on each side."""
        job, given, margin = B, B + 0x200, C
        for a in (job, given, margin): self.cpu.mem_write(a, bytes(0x180))
        for f in (0xC03D9880, 0xC03D9AF0, 0xC03C8058, 0xC03D9A88, 0xC0428010): self.stub(f, lambda *a: 0)
        self.put(given, raw[0] + 16, raw[1] + 16, 8, 8); self.put(given + 0x18, *zoom)
        self.put(job, given); self.put(job + 0x14, w, h); self.put(job + 112, 16, 14)
        done = []
        def stop(cpu, at, size, user): done.append(bytes(cpu.mem_read(C, 0x80)))
        hook = self.cpu.hook_add(UC_HOOK_CODE, stop, None, 0xC0427BC4, 0xC0427BC4)
        self.call(0xC0427B68, job, C); self.cpu.hook_del(hook)
        request, = done; percent, = struct.unpack_from("<H", request, 0x60); assert percent == 100 and struct.unpack_from("<2H", request, 0x2C) == (w, h)
        self.cpu.mem_write(C, bytes(0x140)); self.cpu.mem_write(C + 0x30, request[0x30:0x50]); self.cpu.mem_write(C + 0x64, request[0x60:0x62])
        self.call(0xC01A7691, C); return (*self.words(C + 0xB0, 2), *self.words(C + 0xA8, 2))


def stock_data(cam):
    """Everything outside the always-active code words is the firmware as shipped."""
    now, was = bytearray(cam.image()), bytearray(MAIN)
    for a, code in cam.returns.items(): now[a - BASE:a - BASE + 4] = code
    if any(cam.words(a, 4) != place for a, place in CURVES.items()): return False
    for a in CURVES: now[a - BASE:a - BASE + 16] = was[a - BASE:a - BASE + 16]
    for a, n in SITES:
        for b in (now, was): b[a - BASE:a - BASE + n] = bytes(n)
    return now == was


def t_install():
    check_file("XPan Crop")
    check_sites([s for s in SITES if s[0] != 0xC05E4F30])     # lut/upstream_file_views.py replaces it in its own simulation only
    cam = Camera().boot()
    check_menu(cam, ["XPan Crop", "1.17x Crop", "Crop View", "Low Histogram"]); assert stock_data(cam) and cam.view() == "Masked"
    cam.use(True, True); assert not stock_data(cam)
    cam.use("for 16:9", True, "for 1:1"); assert not stock_data(cam)
    cam.use(False, False); assert stock_data(cam), "off is stock"
    assert len(cam.journal) == 10 + 8 + 4 + 3 + 6 + 2 + 170
    # one ratio can't be both: the crop chosen last has it
    cam.use("for 4:3", False, "for 16:9"); cam.put_at("1.17x Crop", "for 4:3"); assert cam.value("XPan Crop") == "Off"
    cam.put_at("XPan Crop", "for 4:3"); assert cam.value("1.17x Crop") == "Off" and cam.ratio(1) == (65, 24) and cam.ratio(3) == (16, 9)


CHOICES = [(x, y) for x in PLACES for y in PLACES if x == "Off" or x != y]
STOCK = {(step, kind): (w, h) for w, h, step, kind in ROWS}


def t_sizes():
    """Development, the place in the full picture and the size setting agree for every ratio, size and choice of places."""
    cam = Camera().boot(); order = [5, 3, 2, 7, 1, 8, 4]
    for xpan, tele in CHOICES[::-1]:
        cam.use(xpan, False, tele)
        for step, full in enumerate(FULL):
            for kind in RATIOS:
                if kind == 6: continue                               # not a ratio of photos
                on = {PLACES[xpan]: (full[0], XPAN[step]), PLACES[tele]: TELE[step]}; on.pop(0, 0)
                w, h = cam.developed(full, kind)
                assert (w, h) == on.get(kind, STOCK[step, kind]), (xpan, tele, full, kind, w, h)
                assert cam.place(w, h) == ((full[0] - w) // 2, (full[1] - h) // 2, w, h) and not (w | h) & 7
                assert cam.fullsize(w, h) == full and cam.kind(w, h) == kind
                assert cam.chosen(step, kind) == kind, "so does the live view"
                i = order.index(kind); assert cam.word(0xC0737C20 + 44 * i) == i and cam.words(0xC0737C24 + 44 * i + 8 * step, 2) == (w, h)
        for kind, r in RATIOS.items():
            assert cam.ratio(kind) == ((65, 24) if kind == PLACES[xpan] else (3, 2) if kind == PLACES[tele] else r)
    assert stock_data(cam) and not cam.failed


def t_follow():
    """The size the camera has at work follows: after power-on, when a crop moves and when it is switched off. Not in film."""
    work, order = B + 0x1000, [5, 3, 2, 7, 1, 8, 4]
    saved = Camera().boot().use("for 21:9", True, "for 16:9").files[CFG]
    for kind in RATIOS:
        if kind == 6: continue
        for step in range(5):
            for film in (0, 1):
                cam = Camera(files={CFG: saved}); cam.put(0xC3075194 + 0x5C, work); cam.put(work + 0x1C, *STOCK[step, kind]); cam.put(work + 0x44, film)
                size = lambda: cam.words(work + 0x1C, 2)
                Common.boot(cam); assert size() == STOCK[step, kind], "nothing before the settings are read"
                while cam.tasks: cam.run_task()
                want = {5: (FULL[step][0], XPAN[step]), 3: TELE[step]}.get(kind, STOCK[step, kind]); assert size() == (STOCK[step, kind] if film else want)
                if film or step not in (0, 3): continue
                cam.use("for 1:1", False, "for 21:9"); assert size() == {5: TELE[step], 4: (FULL[step][0], XPAN[step])}.get(kind, STOCK[step, kind])
                cam.use(False); assert size() == STOCK[step, kind]


def t_recognize():
    """Photos of every ratio and crop are known whatever is chosen; a camera without the module knows only its own."""
    cam, plain = Camera().boot(), Camera()
    for xpan, tele in [("Off", "Off"), ("for 21:9", "Off"), ("Off", "for 1:1"), ("for 16:9", "for 21:9"), ("for 1:1", "for 16:9")]:
        cam.use(xpan, False, tele); wide, full = PLACES[xpan] or 5, PLACES[tele] or 2
        for row in ROWS: assert cam.kind(*row[:2]) == row[3] and cam.coarse(*row[:2]) == plain.coarse(*row[:2])
        for step, (w, h) in enumerate(FULL):
            assert cam.kind(w, XPAN[step]) == cam.coarse(w, XPAN[step]) == wide and cam.fullsize(w, XPAN[step]) == (w, h)
            assert cam.kind(*TELE[step]) == full and cam.coarse(*TELE[step]) == full and cam.fullsize(*TELE[step]) == (w, h)
        for w, h, want in ((1620, 598, wide), (1620, 694, 5), (1620, 1080, 2), (1620, 910, 3), (640, 480, 1), (1000, 300, 9), (300, 1000, 9)):
            assert cam.kind(w, h) == want and (want == 9 or (w, h) == (1620, 598) or plain.kind(w, h) == want), (w, h)
    assert not cam.failed
    assert plain.kind(9520, 3512) == 9


def t_develop():
    """A 1.17x photo is the middle of what a 3:2 photo would show, both edges divided by 1.17: in every size, for each
    sensor mode and with the camera's crop zoom. The largest is the sensor's own pixels. Other photos stay as they are."""
    cam, plain = Camera().boot(), Camera(); shown = set()
    for raw in ((9520, 6328), (6240, 4144), (4768, 3168), (1920, 1280)):
        for zoom in ((0, 0), (692, 460), (1640, 1092), (raw[0] // 4, raw[1] // 4)):
            if min(raw[0] - 2 * zoom[0], raw[1] - 2 * zoom[1]) < 600: continue
            for w, h in TELE:
                a, b, x, y = cam.region(w, h, raw, zoom); W, H, X, Y = plain.region(w, h, raw, zoom)
                assert abs(W / a - 9520 / 8128) < .004 and abs(H / b - 9520 / 8128) < .004 and 1.165 < (W * W + H * H) ** .5 / (a * a + b * b) ** .5 < 1.177, "so is the diagonal"
                assert abs(2 * (x - X) - (W - a)) <= 2 and abs(2 * (y - Y) - (H - b)) <= 2 and not (x - X | y - Y | a | b) & 1, "centred"
                assert abs(a / b / (w / h) - 1) < .003, "not stretched"
                if zoom == (0, 0) and a >= w: shown.add((raw, a, b, w, h))
    assert cam.region(8128, 5400)[:2] == (8128, 5400) and cam.region(5328, 3536, (6240, 4144))[:2] == (5328, 3536)
    for line in sorted(shown, reverse=True): print("   sensor %s: %d x %d gives %d x %d" % line)
    for w, h, *_ in ROWS + [(w, h, 0, 0) for (w, _), h in zip(FULL, XPAN)]: assert cam.region(w, h) == plain.region(w, h)
    assert not cam.failed


def t_frames():
    plain, cam = Camera(), Camera().boot(); two = {"line1": 6, "line2": 6, "bar1": 5, "bar2": 5}
    for screen in ((1620, 1080), (1440, 960), (1920, 1280)):
        W, H = screen; panorama = None
        for place in PLACES:
            for kind in (1, 3, 4, 5, 7, 8):
                on = kind == PLACES[place]
                native = plain.frame(kind, screen); masked = cam.use(place).frame(kind, screen); assert cam.colours == two
                lines = cam.use(place, True).frame(kind, screen); assert cam.colours == two
                if not on: assert masked == native, "masked is the stock view"
                else: panorama = panorama or masked; assert masked == panorama, "the same frame in every place"
                assert lines["line1"] == masked["line1"] and lines["line2"] == masked["line2"], "lines stay where they were"
                a, b, c, d = (masked[n] for n in ("bar1", "bar2", "line1", "line2"))
                if kind in (3, 5) or on:
                    assert a[:2] == (0, 0) and a[2] == W and b[1] + b[3] == H and c == (0, a[3] - 2, W, 2) and d == (0, b[1], W, 2)
                    assert lines["bar1"] == (0, c[1] - 1, W, 4) and lines["bar2"] == (0, d[1] - 1, W, 4)
                    shown, free = W / (b[1] - a[3]), c[1] - 1
                else:
                    assert a[:2] == (0, 0) and a[3] == H and b[0] + b[2] == W and c == (a[2] - 2, 0, 2, H) and d == (b[0], 0, 2, H)
                    assert lines["bar1"] == (c[0] - 1, 0, 4, H) and lines["bar2"] == (d[0] - 1, 0, 4, H)
                    shown, free = (b[0] - a[2]) / H, c[0] - 1
                want = 65 / 24 if on else RATIOS[kind][0] / RATIOS[kind][1]
                assert abs(shown / want - 1) < .012, (screen, kind, shown); assert free > 0
            for kind in (0, 2, 9): assert cam.frame(kind, screen) == plain.frame(kind, screen) == {}
            if place == "Off": continue
            # 1.17x: black on all four sides, or four white lines around the photo
            kind = PLACES[place]; cam.use(False, False, place); assert plain.coarse(*TELE[0]) == 2; masked = cam.frame(cam.chosen(0, kind), screen); assert set(cam.colours.values()) == {5}
            seen = [[1] * W for _ in range(H)]
            for x, y, w, h in masked.values():
                assert x >= 0 and y >= 0 and x + w <= W and y + h <= H
                for row in seen[y:y + h]: assert sum(row[x:x + w]) == w; row[x:x + w] = [0] * w
            rows = [y for y in range(H) if any(seen[y])]; x, w = seen[rows[0]].index(1), sum(seen[rows[0]]); y, h = rows[0], len(rows)
            assert sum(map(sum, seen)) == w * h and abs(W - w - 2 * x) <= 1 and abs(H - h - 2 * y) <= 1 and abs(W / w - 1.17) < .005 and abs(H / h - 1.17) < .005 and not (x | w | y | h) & 1
            cam.use(False, True, place); lines = cam.frame(kind, screen); assert set(cam.colours.values()) == {6}
            assert sorted(lines.values()) == sorted([(x - 2, y - 2, w + 4, 2), (x - 2, y + h, w + 4, 2), (x - 2, y, 2, h), (x + w, y, 2, h)])
            assert cam.frame(5 if kind != 5 else 3, screen)["line1"][0] == 0 and cam.colours == two, "the others have their own colours back"
            if place == "for 1:1": print("  ", screen, "1.17x:", (x, y, w, h))
    cam.use(False); assert stock_data(cam)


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


class Pages:
    """The camera's interface engine with its page package, 221 pages. It opens and closes them as the camera's
    screen loader does: one page at a time."""
    PACKAGE, END, NAMES = 0xC18D01A0, 0xC2D9CC38, 0xC18D01B4
    def __init__(self, cam):
        self.cam, self.heap, self.sizes, self.count, self.now = cam, 0xD0010000, {}, 0, None
        # After this much code Unicorn at times goes on in a function although its stand-in has returned: let the code return too.
        for a in cam.stubs:
            if a >> 20 in (0xC00, 0xC03, 0xC04) and a != 0xC0011100: cam.returns[a] = bytes(cam.cpu.mem_read(a, 4)); cam.put(a, 0xE12FFF1E)
        cam.cpu.mem_write(0xC2F06A00, Path(sys.argv[3]).read_bytes())
        calls, chip, screen, out = SCRATCH + 0x4000, SCRATCH + 0x5000, SCRATCH + 0x6000, SCRATCH + 0x7000
        zero, one = self.make(lambda *a: 0), self.make(lambda *a: 1)
        cam.put(calls, self.make(lambda n, *a: self.alloc(n)), zero, self.make(self.again), zero, zero, zero, *[0] * 10)
        cam.put(chip, zero, self.make(lambda a, what, to, *_: cam.put(to, chip)), *[zero] * 62); cam.put(chip + 0x50, chip + 0x200); cam.put(chip + 0x200, *[zero] * 64)
        cam.put(screen, *[self.make(lambda *a: chip)] * 3, one, *[self.make(lambda *a: chip)] * 60)
        assert cam.call(0xC05D6209, screen, screen, calls, out) == 0; self.engine = cam.word(out)
        cam.call(0xC055E368, out, 0)            # the camera adds its own shapes: rectangles, lines, text
        assert cam.call(0xC05E24D1, self.engine, self.PACKAGE, self.END - self.PACKAGE, out) == 0; package = cam.word(out)
        names = {cam.word(cam.word(package + 0xAC) + 0x2C * i + 4) for i in range(cam.word(package + 0xA8))}
        used = cam.words(0xD0010000, (self.heap - 0xD0010000) // 4)
        self.pages = {self.name(used[i + 2]): 0xD0010000 + 4 * i for i in range(len(used) - 16)
                      if used[i + 1] == self.engine and used[i + 2] in names and used[i + 9] == package}
        assert len(self.pages) == len(names) == 221
    def name(self, a): return self.cam.text(a)
    def make(self, fn):
        self.count += 1; at = SCRATCH + 0x8000 + 4 * self.count; self.cam.stub(at, fn); return at
    def alloc(self, n):
        a = self.heap; self.heap = (a + n + 15) & ~15; self.sizes[a] = n; assert self.heap < 0xD8000000; return a
    def again(self, old, n, *_):
        a = self.alloc(n)
        if old: self.cam.cpu.mem_write(a, bytes(self.cam.cpu.mem_read(old, min(n, self.sizes[old]))))
        return a
    def open(self, name):
        """Close the page on the screen and open another. What the engine made of it, as numbers."""
        cam = self.cam
        if self.now: assert cam.call(0xC05D5581, self.pages[self.now]) == 0 and not cam.word(self.pages[self.now] + 12)
        start, self.now = self.heap, name
        assert cam.call(0xC05D5571, self.pages[name]) == 0 and cam.word(self.pages[name] + 12)
        return struct.unpack(f"<{(self.heap - start) // 4}f", cam.cpu.mem_read(start, (self.heap - start) & ~3))
    def use_twice(self):
        for f in (0xC05D5571, 0xC05D5581): assert self.cam.call(f, self.pages[self.now]) == 0 and self.cam.word(self.pages[self.now] + 12)


def t_histogram():
    """The camera opens its live view pages with frame and curve below a wide picture, else where they were."""
    cam = Camera().boot(); ratio = B + 0x3C; gui = Pages(cam)
    for a, place in CURVES.items(): cam.put(a, *place)
    cam.stub(0xC0021B20, lambda *a: B + 0x200); cam.put(B + 0x25C, B)      # c0021b60 is the camera's own
    low = {852: 682, 762: 682, 177: 561, 255: 561, 166: 336, 256: 336, 110: 58, 82: 41, 55: 27, 28: 13, 252: 332}
    plain = Camera()
    assert set(low.values()) <= set(gui.open("LV_CINE_MEDIUM")), "the places of the cine view"
    for page, y in (("LV_STILL_MEDIUM", 177), ("LV_STILL_LARGE", 255)):
        native = places(plain, page); cam.put(ratio, 2); first = gui.open(page); assert places(cam, page) == native
        for kind in (5, 3, 5, 5, 1):
            if kind != 3: cam.use(False, False, "for 16:9" if kind == 1 else "Off")
            gui.open("LV_CINE_MEDIUM" if kind == 3 else "MainB1")
            before = places(cam, page); cam.put(ratio, kind); cam.use(False, False); assert places(cam, page) == before, "never without opening the page"
            live = gui.open(page); found, curve = places(cam, page)
            moved = [(a, b) for a, b in zip(first, live) if a != b and (a in low or b in low.values())]
            if kind != 5: assert (found, curve) == native and not moved; continue
            assert len(live) == len(first) and len(moved) == (66 if y == 255 else 56), len(moved)
            assert {a for a, _ in moved} == set(low) - {177 if y == 255 else 255}, "frame, box and lines"
            assert all(low[a] == b for a, b in moved) and (y, 561) in moved, "what the engine shows"
            inside = [(a, b) for a, b in found if a != b]; assert len(inside) == (34 if y == 255 else 32)
            assert all(low[a] == b for a, b in inside) and curve == [(684, 563, 332, 54)] * 2
            assert not [a for a, b in found if a == b and a in low and a not in (256, 28)]
            cam.put(ratio, 2); gui.use_twice(); assert places(cam, page) == (found, curve), "not while it is on the screen"
        cam.choose("Low Histogram", 0); cam.put(ratio, 5); gui.open("MainB1"); gui.open(page); assert places(cam, page) == native
        cam.choose("Low Histogram", 1); gui.open("MainB1"); gui.open(page); assert places(cam, page) != native
        cam.put(ratio, 2); gui.open("MainB1"); gui.open(page)
        # it follows XPan to its place, and 1.17x in the place of 21:9 has no strip
        for xpan, tele, kind, moved in (("for 4:3", "Off", 1, 1), ("for 4:3", "Off", 5, 1), ("for 4:3", "for 21:9", 5, 0), ("Off", "for 1:1", 4, 0)):
            cam.use(xpan, False, tele); cam.put(ratio, kind); gui.open("MainB1"); gui.open(page); assert (places(cam, page) != native) == moved, (xpan, tele, kind)
        cam.use(False); cam.put(ratio, 2); gui.open("MainB1"); gui.open(page)
    while cam.tasks: cam.run_task()
    assert stock_data(cam)
    # the page of the cine view has the frame in the same place
    assert MAIN.find(struct.pack(">4f", 682, 561, 336, 58), 0xC1E69AEA - BASE, 0xC1EB9F2D - BASE) > 0


def unpack(data):
    """A picture in the camera's format: width, height and pixels. The pixels are one LZ4 block."""
    kind, size, w, h = struct.unpack_from("<4sI2H", data); block, = struct.unpack_from("<I", data, 47)
    assert kind == b"XC\0\0" and size + 32 == 51 + block + 4 and data[32:38] == bytes.fromhex("04224d188810")
    b, out, i = data[51:51 + block], bytearray(), 0
    def more(n):
        nonlocal i
        while n >= 15:
            i += 1; n += b[i - 1]
            if b[i - 1] != 255: break
        return n
    while i < len(b):
        token = b[i]; i += 1; n = more(token >> 4); out += b[i:i + n]; i += n
        if i == len(b): break
        back = b[i] | b[i + 1] << 8; i += 2
        for _ in range(more(token & 15) + 4): out.append(out[-back])
    assert len(out) == 2 * w * h
    return w, h, bytes(out)


PICTURES = {"large": (0xC1252234, 0xC1252B90, 0xC1254618, 0xC1254D7C, 0xC1255464), "medium": (0xC12F7FD8, 0xC12F87C0, 0xC12F9E5C, 0xC12FA46C, 0xC12FAA7C),
            "quick": (0xC149C994, 0xC149D0EC, 0xC149E5A4, 0xC149EBA0, 0xC149F104), "menu": (0xC14EACF8, 0xC14EB08C, 0xC14EB920, 0xC14EBBFC, 0xC14EBECC)}


def t_pictures():
    """Where the camera is about to unpack the picture of a ratio, it gets that of the crop in its place, else its own."""
    cam = Camera().boot(); order = [5, 3, 1, 8, 4]; drawn = {}
    from unicorn.arm_const import UC_ARM_REG_R11, UC_ARM_REG_SP
    def asked(at):
        """What c05fe282 on unpacks when the package gives this picture."""
        size = struct.unpack_from("<I", MAIN, at - BASE + 4)[0] + 32 if at else 0
        sp = SCRATCH + 0x7000; cam.cpu.mem_write(sp, bytes(0x200)); cam.put(sp + 0xF0, size, at); cam.cpu.reg_write(UC_ARM_REG_SP, sp)
        cam.cpu.emu_start(0xC05FE282 | 1, 0xC05FE298 if at else 0xC05FE30E, count=5000)
        assert cam.cpu.reg_read(UC_ARM_REG_SP) == sp and cam.cpu.reg_read(UC_ARM_REG_PC) == (0xC05FE298 if at else 0xC05FE30E)
        now = cam.cpu.reg_read(UC_ARM_REG_R11); assert not at or cam.word(sp + 0x44) == cam.cpu.reg_read(UC_ARM_REG_R0) == cam.word(now + 4) + 32
        return now
    for xpan, tele in CHOICES:
        cam.use(xpan, False, tele); assert asked(0) == 0
        for size, places_ in PICTURES.items():
            for kind, at in zip(order, places_):
                now = asked(at); name = "XPan" if kind == PLACES[xpan] else "1.17x" if kind == PLACES[tele] else None
                if name is None: assert now == at; continue
                assert drawn.setdefault((size, name), now) == now != at
        assert asked(0xC14EB454) == 0xC14EB454, "3:2 is always 3:2"
    assert len(set(drawn.values())) == 8
    for (size, name), at in drawn.items():
        w, h, pixels = unpack(bytes(cam.cpu.mem_read(at, cam.word(at + 4) + 32))); own = PICTURES[size][0]
        was = unpack(MAIN[own - BASE:own - BASE + 4096]); assert (w, h) == was[:2] and cam.cpu.mem_read(at + 8, 24) == MAIN[own - BASE + 8:own - BASE + 32]
        values = struct.unpack(f"<{w * h}H", pixels); assert 0xFFFF in values and all(v & 15 == v >> 4 & 15 == v >> 8 & 15 <= v >> 12 for v in values)
        edge = [values[x + w * y] for x in range(w) for y in (0, h - 1)] + [values[x + w * y] for x in (0, w - 1) for y in range(h)]
        assert not any(v & 15 for v in edge), "nothing is cut off"
    cam.use(False); assert stock_data(cam)


def t_names():
    """The ratio is called XPan or 1.17x in every language while it is that, and nothing else is renamed."""
    entry = lambda text, name: re.findall(rb"\x08\x00{3}\r\x00{3}(\d{4})\x00" + name + rb"\x00", bytes(text))
    texts = {5: (b"21 : 9", b"0292", b"0900"), 3: (b"16 : 9", b"0293", b"0901"), 1: (b"4 : 3", b"0296", b"0904"), 8: (b"7 : 6", b"0297", b"0905"), 4: (b"1 : 1", b"0298", b"0906")}
    for name, *ids in texts.values(): assert sorted(entry(MAIN, name)) == sorted(ids * 17)
    cam = Camera().boot()
    for xpan, tele in [("Off", "Off"), ("for 21:9", "Off"), ("for 7:6", "for 21:9"), ("Off", "for 4:3"), ("for 1:1", "for 16:9")]:
        cam.use(xpan, False, tele); image = cam.image()
        for kind, (name, *ids) in texts.items():
            now = b"XPan" if kind == PLACES[xpan] else b"1.17x" if kind == PLACES[tele] else name
            for n in (b"XPan", b"1.17x", name): assert sorted(entry(image, re.escape(n))) == (sorted(ids * 17) if n == now else []) or n in (b"XPan", b"1.17x")
            assert sorted(entry(image, re.escape(now))) == sorted(ids * 17)
        assert (b"XPan" in {n for n in (b"XPan",) if entry(image, n)}) == (xpan != "Off") and bool(entry(image, rb"1\.17x")) == (tele != "Off")
    cam.use(False); assert stock_data(cam)


def t_card():
    cam = Camera().boot().use(True, True); saved = cam.files[CFG]; assert len(saved) == 60
    cam.choose("Low Histogram", 0)
    while cam.tasks: cam.run_task()
    c = Camera(files={CFG: cam.files[CFG]}).boot(); assert c.view() == "Lines" and c.value("Low Histogram") == "Off"
    cam.frame(5); cam.show("Lines"); assert struct.unpack_from("<3I", cam.files[CFG], 16) == (1, 0, 5), "what the frame was asked for"
    again = Camera(files={CFG: saved}).boot()
    assert again.view() == "Lines" and again.ratio(5) == (65, 24) and again.frame(5) == cam.frame(5)
    # a file from before the places: 1 is XPan instead of 21:9
    assert struct.unpack_from("<4I", saved)[1:3] == (1, 1)
    cam.use("for 7:6", True, "for 4:3"); c = Camera(files={CFG: cam.files[CFG]}).boot()
    assert (c.value("XPan Crop"), c.value("1.17x Crop"), c.view()) == ("for 7:6", "for 4:3", "Lines") and c.ratio(8) == (65, 24) and c.ratio(1) == (3, 2)
    for i in range(16):                                  # behind them is only what the frame was asked for last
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


for part in sys.argv[4:] or ["install", "sizes", "follow", "recognize", "develop", "frames", "colours", "histogram", "names", "pictures", "card", "conflict"]:
    globals()["t_" + part](); print("ok", part)
