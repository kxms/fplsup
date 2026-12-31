"""Run CROP.BIN against the real 3.02 image in Unicorn.

usage: test_crop.py MAIN.bin CROP.BIN DATA.bin [install|sizes|follow|recognize|develop|frames|lines|colours|histogram|names|pictures|numbers|plan|noise|zoom|zoom_lines|card|conflict ...]
MAIN.bin and DATA.bin (the data section, at c2f06a00) are your own unpacked
firmware; they are only read. For the histogram the camera's own interface
engine opens its live view pages; only the graphics chip is a stand-in.
"""
from pathlib import Path
import os
import re
import struct
import sys

from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC)

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "features"))
from feature_camera import BASE, MAIN, SCRATCH, SVC, Camera as Common, check_file, check_menu, check_sites  # noqa: E402
import focus_camera as screen  # noqa: E402

CFG = "\\fpSup\\CROP.CFG"
FULL = [(9520, 6328), (6240, 4144), (4768, 3168), (3840, 2552), (1920, 1280)]
FIRST = (8128, 5400)      # the first size of 1.17x: such photos exist
XPAN, TELE = [3512, 2304, 1760, 1416, 712], [(8112, 5392), (5328, 3536), (4080, 2712), (3280, 2184), (1648, 1096)]
PLACES = {"Off": 0, "for 21:9": 5, "for 16:9": 3, "for 4:3": 1, "for 7:6": 8, "for 1:1": 4}     # and the camera's number of each ratio
RATIOS = {1: (4, 3), 2: (3, 2), 3: (16, 9), 4: (1, 1), 5: (21, 9), 6: (7, 6), 7: (141, 100), 8: (161, 129)}
SITES = [(0xC02DF1E8, 8), (0xC0427BBC, 8), (0xC02FC5A0, 8), (0xC02FC6F0, 8), (0xC02DF5E8, 8), (0xC02DF5F4, 4), (0xC02DF768, 8), (0xC02DF798, 8), (0xC02DF7C4, 4),
         (0xC05E44D0, 8), (0xC05FE28C, 8), (0xC05DC068, 8), (0xC0436F4C, 8), (0xC02FB9C8, 4), (0xC02FB9E4, 4), (0xC02FB9F8, 4)]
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
        self.told = []
        if not hasattr(self, "woken"): self.stub(0xC0021B70, self.tell); self.stub(0xC0021B20, lambda *a: 0xC3075194); self.put(0xC3075194 + 0x5C, B + 0x1000)
    def tell(self, all_, block, *_):
        """The camera takes over all settings and sets up its live view."""
        self.told.append((self.word(block + 0x594), *self.words(block + 0x1C, 2))); at = self.word(0xC3075194 + 0x5C)
        if at: self.cpu.mem_write(at, bytes(self.cpu.mem_read(block, 0x5E4)))
        return 1
    def claim(self, svc, a, n, stock):
        if a not in CURVES: return super().claim(svc, a, n, stock)
        assert n == 16 and self.words(stock, 4) == self.words(a, 4) == CURVES[a]
        if a == self.conflict: return -1
        self.journal.append((a, n, struct.pack("<4I", *CURVES[a]))); return 0
    def boot(self):
        super().boot()
        while self.tasks: self.run_task()
        return self
    def run_task(self):
        """With lines around 1.17x the task goes on looking: here until its first pause. The next choice starts it anew."""
        paused = []
        self.stub(0xC03707F0, lambda ms, *_: None if ms == 300 else paused.append(1) or self.cpu.emu_stop())     # 300: between two setups of the live view
        try: super().run_task()
        except AssertionError:
            if not paused: raise
            self.put(self.state + 264, 0, 0)            # nothing to do, not running
    def view(self): return self.value("Crop View")
    def show(self, name, wait=True):
        self.pick("Crop View", name)
        while wait and self.tasks: self.run_task()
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
    check_menu(cam, ["XPan Crop", "1.17x Crop", "Crop View", "Crop Zoom View", "Low Histogram"]); assert stock_data(cam) and cam.view() == "Masked"
    cam.use(True, True); assert not stock_data(cam)
    cam.use("for 16:9", True, "for 1:1"); assert not stock_data(cam)
    cam.use(False, False); assert stock_data(cam), "off is stock"
    assert len(cam.journal) == 10 + 8 + 4 + 3 + 6 + 4 + 170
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
                cam = Camera(files={CFG: saved}); cam.put(0xC3075194 + 0x5C, work); cam.put(work + 0x1C, *STOCK[step, kind]); cam.put(work + 0x44, film); cam.put(work + 0x594, 100, 100); cam.put(work + 0x5B8, 0, 0)
                size = lambda: cam.words(work + 0x1C, 2)
                Common.boot(cam); assert size() == STOCK[step, kind], "nothing before the settings are read"
                while cam.tasks: cam.run_task()
                want = {5: (FULL[step][0], XPAN[step]), 3: TELE[step]}.get(kind, STOCK[step, kind]); assert size() == (STOCK[step, kind] if film else want)
                assert cam.told == ([] if film else [(110, *want), (100, *want)]), ("the live view is set up with the crop at once", kind, cam.told)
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
        assert cam.kind(*FIRST) == cam.coarse(*FIRST) == full and cam.fullsize(*FIRST) == FULL[0]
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
                assert abs(W / a - 9520 / 8112) < .004 and abs(H / b - 9520 / 8112) < .004 and 1.167 < (W * W + H * H) ** .5 / (a * a + b * b) ** .5 < 1.179, "so is the diagonal"
                assert abs(2 * (x - X) - (W - a)) <= 2 and abs(2 * (y - Y) - (H - b)) <= 2 and not (x - X | y - Y | a | b) & 1, "centred"
                assert abs(a / b / (w / h) - 1) < .003, "not stretched"
                if zoom == (0, 0) and a >= w: shown.add((raw, a, b, w, h))
    assert cam.region(8112, 5392)[:2] == (8112, 5392) and cam.region(5328, 3536, (6240, 4144))[:2] == (5318, 3530)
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
            # 1.17x: black on all four sides; its lines are in t_lines
            kind = PLACES[place]; cam.use(False, False, place); assert plain.coarse(*TELE[0]) == 2; masked = cam.frame(cam.chosen(0, kind), screen); assert set(cam.colours.values()) == {5}
            seen = [[1] * W for _ in range(H)]
            for x, y, w, h in masked.values():
                assert x >= 0 and y >= 0 and x + w <= W and y + h <= H
                for row in seen[y:y + h]: assert sum(row[x:x + w]) == w; row[x:x + w] = [0] * w
            rows = [y for y in range(H) if any(seen[y])]; x, w = seen[rows[0]].index(1), sum(seen[rows[0]]); y, h = rows[0], len(rows)
            assert sum(map(sum, seen)) == w * h and abs(W - w - 2 * x) <= 1 and abs(H - h - 2 * y) <= 1 and abs(W / w - 1.17) < .005 and abs(H / h - 1.17) < .005 and not (x | w | y | h) & 1
            # With lines the camera's own four go away: nothing but the corner pixel an empty one leaves
            cam.put_at("1.17x Crop", place); cam.show("Lines", False); lines = cam.frame(kind, screen); assert set(lines.values()) == {(0, 0, 0, 0)} and len(lines) == 4
            assert cam.frame(5 if kind != 5 else 3, screen)["line1"][0] == 0 and cam.colours == two, "the others have their own colours back"
            if place == "for 1:1": print("  ", screen, "1.17x:", (x, y, w, h))
    cam.use(False); assert stock_data(cam)


class Lines(Camera, screen.FocusCamera):
    """The same with a screen: live view page, icons, three buffers that take turns."""
    boot = Common.boot
    def set(self, xpan, tele, lines):
        for title, v in (("XPan Crop", xpan), ("1.17x Crop", tele)):
            r = self.row(title); w = self.word(r + 20) + 12; self.put(w, 0); self.lines(title); self.put(w, max(0, min(list(PLACES).index(v) - 1, 3))); self.put(w + 8, 1)
            now, _ = self.lines(title); assert self.call(self.word(r + 16), self.word(r + 28), now.index(v)) == 0; self.put(w + 8, 0)
        self.pick("Crop View", "Lines" if lines else "Masked")
    def ratio_now(self, kind, size=None):
        self.put(screen.SETTINGS_BLOCK + 0x3C, kind)
        if not size:
            size = TELE[0] if kind == PLACES[self.value("1.17x Crop")] else (9520, XPAN[0]) if kind == PLACES[self.value("XPan Crop")] else STOCK[0, kind]
        self.put(screen.SETTINGS_BLOCK + 0x1C, *size)
    def percent(self, v): self.put(screen.SETTINGS_BLOCK + 0x594, v, 100); self.put(screen.SETTINGS_BLOCK + 0x5B8, 100, 100)
    def turns(self, n):
        for _ in range(n):
            before = self.redraws
            if not self.step(): break
            if self.redraws != before: self.draw()
        return self.last


def t_lines():
    """White between black on all four sides, in every place of the crop, over live view only; the camera's icons stay."""
    W, H = screen.W, screen.H; black, white = 0xF003, 0xFFFB
    cam = Lines().boot(); cam.set_icon(); icon = cam.last; cam.ratio_now(3); assert cam.turns(20) == icon and not cam.context, "nothing to draw: the task has ended"
    for place, at in [("for 16:9", (0, 0, W, H)), ("for 1:1", (0, 0, W, H)), ("for 21:9", (56, 40, 912, 608))]:
        kind = PLACES[place]; cam.screen(at=at); cam.set("Off", place, True); cam.ratio_now(kind); shot = cam.turns(12)
        left, top, w, h = at; row = shot[(top + h // 2) * W:(top + h // 2 + 1) * W]; line = shot[left + w // 3::W]
        ink = lambda v: [(i, "bw"[c == white]) for i, c in enumerate(v) if c in (black, white)]
        for v, start, size in ((row, left, w), (line, top, h)):
            found = ink(v); (a, _), (_, _), (b, _), (c, _), (_, _), (d, _) = found
            assert "".join(k for _, k in found) == "bwbbwb" and b == a + 2 and d == c + 2, found
            inner = c - b - 1; assert abs(size / inner - 9520 / 8112) < .006 and abs((b + 1 - start) - (start + size - c)) <= 1, (at, inner)
        assert all(v in (0, black, white) or v == i for v, i in zip(shot, icon)) and all(s == i for s, i in zip(shot, icon) if i), "icons stay"
        if place == "for 16:9":
            count = sum(v in (black, white) for v in shot); before = cam.redraws; cam.turns(50); assert 5 <= cam.redraws - before <= 12, "once a second"
            assert sum(v in (black, white) for v in cam.last) == count
            for back in (1, 2, 3): assert cam.shot(back) == shot, "every buffer has them"
            # an icon that comes later lies on top, and leaves no hole
            for gone in ("menu", "zoom", "ratio", "masked"):
                if gone == "menu": cam.page_name("MENU_SHOOT")
                elif gone == "zoom": cam.zoom(512, 341)
                elif gone == "ratio": cam.ratio_now(2)
                else: cam.set("Off", place, False)
                assert cam.turns(8) == icon, gone
                cam.page_name("LV_STILL_LARGE"); cam.zoom(); cam.ratio_now(kind); cam.set("Off", place, True); assert cam.turns(12) == shot, gone
            cam.screen(at=(56, 40, 912, 608)); assert cam.turns(12) not in (icon, shot); cam.screen(); assert cam.turns(12) == shot, "follows the picture"
        cam.set("Off", "Off", True); assert cam.turns(10) == icon and not cam.context and not cam.tasks, "the task has ended"
        assert cam.word(screen.LAYERS + 0x48 + 8) == 1, "the place on the layer is free again"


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


def t_numbers():
    """Playback shows every width and height a crop can have; the names of all other pictures stay as they are."""
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R11, UC_ARM_REG_SP
    cam = Camera().boot(); sp = SCRATCH + 0x7000; text = SCRATCH + 0x9000
    def named(name):
        """The name c05dc068 goes on with."""
        cam.cpu.mem_write(text, name.encode() + b"\0"); cam.cpu.reg_write(UC_ARM_REG_SP, sp); cam.cpu.reg_write(UC_ARM_REG_R0, 0x1234); cam.cpu.reg_write(UC_ARM_REG_R1, text)
        cam.cpu.emu_start(0xC05DC068 | 1, 0xC05DC070, count=20000)
        assert cam.cpu.reg_read(UC_ARM_REG_R0) == 0x1234 and cam.cpu.reg_read(UC_ARM_REG_SP) == sp - 36
        return cam.text(cam.cpu.reg_read(UC_ARM_REG_R11))
    def asked(at):
        cam.cpu.mem_write(sp, bytes(0x200)); cam.put(sp + 0xF0, struct.unpack_from("<I", MAIN, at - BASE + 4)[0] + 32, at); cam.cpu.reg_write(UC_ARM_REG_SP, sp)
        cam.cpu.emu_start(0xC05FE282 | 1, 0xC05FE298, count=3000000)
        now = cam.cpu.reg_read(UC_ARM_REG_R11); assert cam.word(sp + 0x44) == cam.cpu.reg_read(UC_ARM_REG_R0) == cam.word(now + 4) + 32
        return now
    known = {int(m) for m in re.findall(rb"font_S_imageSize_(\d+)\0", MAIN)}; assert len(known) == 71
    ours = {*XPAN, *(n for size in TELE for n in size), *FIRST} - known; assert len(ours) == 14, ours
    first = 0xC13C0D3C; files, at = {}, first                  # the files lie in the order of the numbers as text
    for n in sorted(known, key=str): assert MAIN[at - BASE:at - BASE + 2] == b"XC"; files[n] = at; at = (at + struct.unpack_from("<I", MAIN, at - BASE + 4)[0] + 35) & ~3
    for n in known: assert named(f"font_S_imageSize_{n}") == f"font_S_imageSize_{n}"
    for name in ("font_S_imageSize_", "font_S_imageSize_81280", "font_S_imageSize_8129", "font_S_imageSize_0", "font_S_kigou_01", "xpan", ""): assert named(name) == name
    looks, slots = {}, set()
    for n in sorted(ours):
        slot = int(named(f"font_S_imageSize_{n}")[17:]); assert slot in known and slot not in slots; slots.add(slot)
        now = asked(files[slot]); assert now != files[slot]
        w, h, pixels = unpack(bytes(cam.cpu.mem_read(now, cam.word(now + 4) + 32))); assert h == 38 and 50 <= w <= 92, (n, w, h)
        looks[n] = (w, h, struct.unpack(f"<{w * h}H", pixels))
    assert not slots & {n for row in ROWS for n in row[:2]}, "a size of this camera keeps its picture"
    for n in known - slots: assert asked(files[n]) == files[n]
    # each digit looks as in the camera's own numbers
    def glyphs(w, h, px):
        on = [any(px[x + w * y] & 15 > 7 for y in range(h)) for x in range(w)] + [False]; out, begin = [], None
        for x, v in enumerate(on):
            if v and begin is None: begin = x
            if not v and begin is not None: out.append(tuple(px[i + w * y] & 15 for y in range(h) for i in range(begin, x))); begin = None
        return out
    own = {}
    for n in known:
        parts = glyphs(*(lambda f: (f[0], f[1], struct.unpack(f"<{f[0] * f[1]}H", f[2])))(unpack(MAIN[files[n] - BASE:files[n] - BASE + 4096])))
        if len(parts) == len(str(n)):
            for d, g in zip(str(n), parts): own.setdefault(d, set()).add(g)
    for n, look in looks.items():
        parts = glyphs(*look); assert len(parts) == len(str(n)) and all(g in own[d] for d, g in zip(str(n), parts)), n
    if "SHOW" in os.environ: Path(os.environ["SHOW"]).write_text(repr(looks))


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


STEPS = [100, 105, 111, 117, 124, 130, 137, 145, 153, 160, 167, 175, 183, 191, 200, 211, 223, 235, 248, 261, 274, 288, 302, 318, 334, 351, 368, 387, 407, 427, 449, 472, 496]


def t_plan():
    """What the sensor reads, by the camera's own choice from its list (c0437358), for every view and zoom step."""
    class Plan(Camera):
        def ready(self):
            self.cpu.mem_write(0xC2F06A00, Path(sys.argv[3]).read_bytes()); self.block, zero, self.heap = SCRATCH + 0x20000, SCRATCH + 0x29000, SCRATCH + 0x30000
            for f, v in ((0xC00178D8, zero), (0xC0017AC8, zero), (0xC02E8170, zero), (0xC02E8978, 0), (0xC02E89B8, 0), (0xC02E8A98, 0), (0xC0021B20, zero), (0xC0021B60, self.block)): self.stub(f, lambda *a, v=v: v)
            for f in (0xC0439960, 0xC0439EE0, 0xC022BFC8): self.stub(f, lambda *a: 0)
            def pool(n, *a): self.heap += n + 15 & ~15; self.cpu.mem_write(self.heap - (n + 15 & ~15), bytes(n)); return self.heap - (n + 15 & ~15)
            self.stub(0xC0439E68, pool); self.got = []
            def take(cpu, *a): self.got.append(cpu.reg_read(UC_ARM_REG_R1)); cpu.emu_stop()
            self.cpu.hook_add(UC_HOOK_CODE, take, None, 0xC04364D0, 0xC04364D0)
            return self
        def number(self, view, percent, size=(9520, 6328), bits=0):
            self.cpu.mem_write(self.block, bytes(0x600)); self.put(self.block + 0x594, percent, 100); self.put(self.block + 0x1C, *size); self.put(self.block + 0x24, bits); self.put(self.block + 0x3C, 2); self.got.clear()
            try: self.call(0xC0437358, SCRATCH + 0x28000, view, self.block, 3)
            except (AssertionError, UcError): pass      # the number is chosen: the rest is not needed
            return self.got[0]
    assert len(STEPS) == 33 and STEPS[0] == 100 and STEPS[3] == 117
    plain = Plan().boot().ready(); stock = {(v, p): plain.number(v, p) for v in range(5) for p in STEPS}
    assert len({stock[0, p] for p in STEPS}) == 33 and len({stock[3, p] for p in STEPS}) == 33, "one for each step"
    cam = Plan().boot().ready()
    assert all(cam.number(v, p) == n for (v, p), n in stock.items())
    cam.choose("Crop Zoom View", 1)
    for (v, p), n in stock.items(): assert cam.number(v, p) == (stock[0, 100] if v == 0 else n), (v, p)
    cam.choose("Crop Zoom View", 0)
    assert all(cam.number(v, p) == n for (v, p), n in stock.items())
    # A size the camera does not know is always read in 14 bits; 1.17x is read as the whole picture, so as the setting for the bits says.
    bare = Plan().ready()
    known = {(v, p, s, b): bare.number(v, p, s, b) for v in range(5) for p in (100, 117, 153, 200) for s in FULL for b in (0, 1)}
    assert known[3, 100, FULL[0], 0] != known[3, 100, FULL[0], 1] == bare.number(3, 100, FIRST, 0) == bare.number(3, 100, TELE[0], 0) == bare.number(3, 100, TELE[1], 0), "the fault"
    for (v, p, s, b), n in known.items(): assert cam.number(v, p, s, b) == n and cam.number(v, p, TELE[FULL.index(s)], b) == known[v, p, FULL[0], b], (v, p, s, b)


def t_noise():
    """From ISO 3200 on the camera takes noise away in one, two or three parts beside each other: where it cuts (c013c050), for 5 steps."""
    cam = Camera(); steps = [struct.unpack_from("<IB", MAIN, 0xC0B6F044 - BASE + 0xCC * i) for i in range(8)]
    assert steps == [(100, 0), (1600, 0), (3200, 5), (6400, 5), (12800, 5), (25600, 5), (51200, 5), (102400, 5)]
    def part(w): return cam.call(0xC013C050 | 1, w, 5) if w > 4096 else w
    for w in {n for size in FULL + TELE + [r[:2] for r in ROWS] + list(zip((f[0] for f in FULL), XPAN)) for n in size[:1]}: assert part(w) <= 4096, (w, part(w))
    assert part(8112) == 4084 and part(FIRST[0]) == 4116, "the first size did not fit"


def t_zoom():
    """The photo's part of a live view without zoom: lines or black, for every step and ratio, and the word to the camera."""
    W, H = screen.W, screen.H; black, white = 0xF003, 0xFFFB
    cam = Lines().boot(); cam.set_icon(); icon = cam.last; cam.percent(153); cam.ratio_now(2)
    def framed(on): cam.choose("Crop Zoom View", on)
    def drain(n=12): return cam.turns(n)
    assert drain(20) == icon and not cam.context, "zoomed as ever: nothing to draw"
    cam.woken.clear(); framed(1); shot = drain(); zooms = [w[0x594 // 4] for w in cam.woken]
    assert zooms == [100, 153] and all(w[0x1C // 4:0x24 // 4] == (9520, 6328) for w in cam.woken), "there and back"
    def inside(shot, lines):
        if lines:
            row, col = shot[H // 2 * W:(H // 2 + 1) * W], shot[W // 2::W]; out = []
            for v in (row, col):
                found = [i for i, c in enumerate(v) if c in (black, white)]; assert "".join("bw"[v[i] == white] for i in found) == "bwbbwb", found
                out.append((found[2] + 1, found[3]))
            return out
        clear = [i for i, c in enumerate(shot) if c != black and not icon[i]]
        ys, xs = [i // W for i in clear], [i % W for i in clear]; box = [(min(xs), max(xs) + 1), (min(ys), max(ys) + 1)]
        holes = sum(1 for i in range(W * H) if icon[i] and box[0][0] <= i % W < box[0][1] and box[1][0] <= i // W < box[1][1])
        assert len(clear) + holes == (box[0][1] - box[0][0]) * (box[1][1] - box[1][0]), "one clear rectangle, black around it"
        return box
    for place, kind, size in (("Off", 2, (9520, 6328)), ("Off", 3, STOCK[0, 3]), ("Off", 4, STOCK[0, 4]), ("Off", 5, STOCK[0, 5]), ("for 16:9", 3, TELE[0]), ("Off", 2, (4768, 3168))):
        for lines in (True, False):
            cam.set("Off", place, lines); framed(1)
            for percent in (105, 117, 153, 200, 496):
                cam.percent(percent); cam.ratio_now(kind, size); shot = drain(); (x0, x1), (y0, y1) = inside(shot, lines)
                shape = size[0] / size[1]; small = 8112 / 9520 if place != "Off" else 1
                w, h = (min(1, shape / (9520 / 6328)) * small * 100 / percent * W, min(1, 9520 / 6328 / shape) * small * 100 / percent * H)
                assert abs(x1 - x0 - w) <= 2.5 and abs(y1 - y0 - h) <= 2.5 and abs(x0 + x1 - W) <= 1 and abs(y0 + y1 - H) <= 1, (place, kind, lines, percent, (x0, x1, w), (y0, y1, h))
                assert all(s == i for s, i in zip(shot, icon) if i), "icons stay"
    # At 100 %, in a film mode, in a menu or enlarged there is nothing
    cam.set("Off", "Off", False); framed(1); cam.ratio_now(2); cam.percent(153); assert drain() != icon
    cam.percent(100); assert drain() == icon; cam.percent(153); assert drain() != icon
    cam.put(screen.SETTINGS_BLOCK + 0x44, 1); assert drain() == icon; cam.put(screen.SETTINGS_BLOCK + 0x44, 0); assert drain() != icon
    cam.page_name("MENU_SHOOT"); assert drain() == icon; cam.page_name("LV_STILL_LARGE"); assert drain() != icon
    cam.set("Off", "Off", True); assert drain() not in (icon, None); framed(0); assert drain(20) == icon and not cam.context, "the task has ended"


def t_zoom_lines():
    """With lines the camera's own two make room, for they say more than the photo gets; it has them back without the zoom."""
    plain, cam = Camera(), Camera().boot(); cam.show("Lines"); two = plain.frame(3)
    def frame(percent, film=0): cam.put(B + 0x594, percent, 100); cam.put(B + 0x44, film); return cam.frame(3)
    assert frame(153)["line1"] == two["line1"]
    cam.choose("Crop Zoom View", 1)
    assert set(frame(153).values()) == {(0, 0, 0, 0)} and frame(100)["line1"] == two["line1"] and frame(153, 1)["line1"] == two["line1"]
    cam.show("Masked", False); assert frame(153) == two, "black bars may stay: the zoom's go further"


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


for part in sys.argv[4:] or ["install", "sizes", "follow", "recognize", "develop", "frames", "lines", "colours", "histogram", "names", "pictures", "numbers", "plan", "noise", "zoom", "zoom_lines", "card", "conflict"]:
    globals()["t_" + part](); print("ok", part)
