"""Run CROP.BIN against the real 3.02 image in Unicorn.

usage: test_crop.py MAIN.bin CROP.BIN DATA.bin [install|sizes|follow|recognize|develop|frames|lines|outer|histogram|names|pictures|numbers|plan|noise|zoom|grid|point|keep|card|conflict ...]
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
from feature_camera import BASE, MAIN, SCRATCH, STACK, STOP, SVC, Camera as Common, check_file, check_menu, check_sites  # noqa: E402
import focus_camera as screen  # noqa: E402

CFG = "\\fpSup\\CROP.CFG"
FULL = [(9520, 6328), (6240, 4144), (4768, 3168), (3840, 2552), (1920, 1280)]
FIRST = (8128, 5400)      # the first size of 1.17x: such photos exist
XPAN, TELE = [3512, 2304, 1760, 1416, 712], [(8112, 5392), (5328, 3536), (4080, 2712), (3280, 2184), (1648, 1096)]
PLACES = {"Off": 0, "for 21:9": 5, "for 16:9": 3, "for 4:3": 1, "for 7:6": 8, "for 1:1": 4}     # and the camera's number of each ratio
RATIOS = {1: (4, 3), 2: (3, 2), 3: (16, 9), 4: (1, 1), 5: (21, 9), 6: (7, 6), 7: (141, 100), 8: (161, 129)}
SITES = [(0xC02DF1E8, 8), (0xC0427BBC, 8), (0xC02FC3E8, 8), (0xC02DF5E8, 8), (0xC02DF5F4, 4), (0xC02DF768, 8), (0xC02DF798, 8), (0xC02DF7C4, 4),
         (0xC05E44D0, 8), (0xC05FE28C, 8), (0xC05DC068, 8), (0xC0436F4C, 8), (0xC03094B0, 8), (0xC0303270, 8), (0xC008B190, 8), (0xC0228D28, 8), (0xC008ABC8, 8), (0xC055C980, 8)]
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
        # laying out bars and grid anew, which needs the camera's display: what it draws is in frame() and colour(), when in t_late
        for a in (0xC0010298, 0xC00102D0, 0xC02FB698, 0xC02FB868, 0xC02FD818, 0xC0304678, 0xC02F2FA8, 0xC02F4308): self.stub(a, lambda *a: 0)
        self.stub(0xC0055120, lambda *a: 0x5300); self.stub(0xC0057420, lambda *a: 9)      # no focus point that could be moved; t_keep has one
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
        self.stub(0xC03707F0, lambda ms, *_: None if ms in (10, 150, 300) else paused.append(1) or self.cpu.emu_stop())     # the others: while the start waits for the screen, and between two setups of the live view
        try: super().run_task()
        except AssertionError:
            if not paused: raise
            self.put(self.state + 264, 0, 0)            # nothing to do, not running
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
    def use(self, xpan, tele="Off"):
        """xpan: a place, or True for that of 21:9."""
        self.put_at("1.17x Crop", "Off"); self.put_at("XPan Crop", xpan if isinstance(xpan, str) else "for 21:9" if xpan else "Off")
        self.put_at("1.17x Crop", tele)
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
    def frame(self, kind, screen=(1620, 1080), size=None, percent=100, film=0):
        """The rectangles c02fc3e8 gives the two lines and the two bars, and in self.colours what each is drawn as."""
        drawn = {}; self.colours = {}; objects = [SCRATCH + 0x1300 + 0x40 * i for i in range(4)]
        for i, o in enumerate(objects): self.put(o + 4, 5 if i > 1 else 6)
        self.stub(0xC02FB698, lambda k, *_: k); self.stub(0xC0021B20, lambda *a: B + 0x200); self.put(B + 0x25C, B); self.put(B + 0x3C, kind)
        self.put(B + 0x1C, *(size or STOCK.get((0, kind), FULL[0]))); self.put(B + 0x44, film); self.put(B + 0x594, percent, 100)
        self.put(C + 8, 0, 0, *screen); self.put(A, *objects)
        for o in objects: self.put(o + 0xC, C)
        def take(cpu, at, size, user):
            shape = (cpu.reg_read(UC_ARM_REG_R0) - SCRATCH - 0x1300) // 0x40
            name = ("line1", "line2", "bar1", "bar2")[shape]; self.colours[name] = self.word(objects[shape] + 4)
            drawn[name] = struct.unpack("<4i", cpu.mem_read(cpu.reg_read(UC_ARM_REG_R1), 16))
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        hook = self.cpu.hook_add(UC_HOOK_CODE, take, None, 0xC02F2A00, 0xC02F2A00)
        shown = self.call(0xC02FC3E8, 0, A); self.cpu.hook_del(hook)
        assert len(drawn) == (4 if shown else 0) and [self.word(o + 4) for o in objects] == [6, 6, 5, 5]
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
    check_menu(cam, ["XPan Crop", "1.17x Crop", "Crop Zoom View", "Low Histogram", "Focus Area"]); assert stock_data(cam)
    cam.use(True); assert not stock_data(cam)
    cam.use("for 16:9", "for 1:1"); assert not stock_data(cam)
    cam.use(False); assert stock_data(cam), "off is stock"
    assert len(cam.journal) == 10 + 8 + 4 + 3 + 6 + 4 + 2 + 170
    # one ratio can't be both: the crop chosen last has it
    cam.use("for 4:3", "for 16:9"); cam.put_at("1.17x Crop", "for 4:3"); assert cam.value("XPan Crop") == "Off"
    cam.put_at("XPan Crop", "for 4:3"); assert cam.value("1.17x Crop") == "Off" and cam.ratio(1) == (65, 24) and cam.ratio(3) == (16, 9)


CHOICES = [(x, y) for x in PLACES for y in PLACES if x == "Off" or x != y]
STOCK = {(step, kind): (w, h) for w, h, step, kind in ROWS}


def t_sizes():
    """Development, the place in the full picture and the size setting agree for every ratio, size and choice of places."""
    cam = Camera().boot(); order = [5, 3, 2, 7, 1, 8, 4]
    for xpan, tele in CHOICES[::-1]:
        cam.use(xpan, tele)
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
    saved = Camera().boot().use("for 21:9", "for 16:9").files[CFG]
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
                cam.use("for 1:1", "for 21:9"); assert size() == {5: TELE[step], 4: (FULL[step][0], XPAN[step])}.get(kind, STOCK[step, kind])
                cam.use(False); assert size() == STOCK[step, kind]


def t_recognize():
    """Photos of every ratio and crop are known whatever is chosen; a camera without the module knows only its own."""
    cam, plain = Camera().boot(), Camera()
    for xpan, tele in [("Off", "Off"), ("for 21:9", "Off"), ("Off", "for 1:1"), ("for 16:9", "for 21:9"), ("for 1:1", "for 16:9")]:
        cam.use(xpan, tele); wide, full = PLACES[xpan] or 5, PLACES[tele] or 2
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


def clear_part(rects, W, H):
    """The one rectangle the four leave free; they don't overlap."""
    for x, y, w, h in rects: assert x >= 0 and y >= 0 and w >= 0 and h >= 0 and x + w <= W and y + h <= H and not (x | y | w | h) & 1, rects
    for i, (x, y, w, h) in enumerate(rects):
        for X, Y, V, U in rects[:i]: assert not (w and h and V and U) or x >= X + V or X >= x + w or y >= Y + U or Y >= y + h, "no overlap: half transparent, it would show"
    full = [r for r in rects if r[2] == W and r[3]]; side = [r for r in rects if r[2] and r[2] < W]
    top = max([h for x, y, w, h in full if y == 0], default=0); low = min([y for x, y, w, h in full if y], default=H)
    left = max([w for x, y, w, h in side if x == 0], default=0); right = min([x for x, y, w, h in side if x], default=W)
    assert sum(w * h for _, _, w, h in rects) == W * H - (right - left) * (low - top), rects
    return left, top, right - left, low - top


def t_frames():
    """What is not in the photo is covered by the camera's own rectangles in the colour of its bars, for each crop, zoom
    and view; without crop and framed zoom all is the camera's."""
    plain, cam = Camera(), Camera().boot(); bars = {n: 5 for n in ("line1", "line2", "bar1", "bar2")}; count = 0
    for screen_ in ((1620, 1080), (1440, 960), (1920, 1280), (1024, 682), (606, 404)):
        W, H = screen_; cam.choose("Crop Zoom View", 0); cam.use("Off")
        for kind in (0, 1, 2, 3, 4, 5, 7, 8, 9): assert cam.frame(kind, screen_, percent=153) == plain.frame(kind, screen_), "the camera's"
        for xpan, tele, kind, size, own in crops():
            cam.use(xpan, tele)
            for framed in (0, 1):
                cam.choose("Crop Zoom View", framed)
                while cam.tasks: cam.run_task()
                for percent in (100, 105, 153, 200, 496):
                    shown = percent if framed else 100; rects = cam.frame(kind, screen_, size, percent)
                    if not (framed or own) or (kind == 2 and shown == 100): assert rects == plain.frame(kind, screen_, size); continue
                    assert cam.colours == bars; x, y, w, h = clear_part(list(rects.values()), W, H); count += 1
                    fw, fh = photo_part(size, tele != "Off", shown, W, H)
                    assert abs(w - fw) <= 4 and abs(h - fh) <= 4 and 2 * x + w == W and 2 * y + h == H, (xpan, tele, kind, framed, percent, screen_, (x, y, w, h), fw, fh)
                    if not own and shown == 100:        # the camera's own bars are in the same place
                        a, b = (plain.frame(kind, screen_, size)[n] for n in ("bar1", "bar2")); at, full = ((y, H), (x, W))[a[3] == H], None
                        assert abs(at[0] - a[3 if a[2] == W else 2]) <= 4, (kind, screen_, at, a)
                assert cam.frame(kind, screen_, size, 153, film=1) == cam.frame(kind, screen_, size, 153, film=1) and (own or cam.frame(kind, screen_, size, 153, film=1) == plain.frame(kind, screen_, size)), "film is the camera's"
    # with a crop chosen the other ratios get the same look
    cam.choose("Crop Zoom View", 0); cam.use("for 21:9"); x, y, w, h = clear_part(list(cam.frame(3).values()), 1620, 1080); assert cam.colours == bars and (x, w) == (0, 1620) and abs(w / h - 16 / 9) < .01
    assert cam.frame(2) == cam.frame(0) == cam.frame(9) == {}
    cam.use("Off"); assert stock_data(cam); print("frames:", count)


class Lines(Camera, screen.FocusCamera):
    """The same with a screen: live view page, icons, three buffers that take turns."""
    boot = Common.boot
    def set(self, xpan, tele, lines):
        for title, v in (("XPan Crop", xpan), ("1.17x Crop", tele)):
            r = self.row(title); w = self.word(r + 20) + 12; self.put(w, 0); self.lines(title); self.put(w, max(0, min(list(PLACES).index(v) - 1, 3))); self.put(w + 8, 1)
            now, _ = self.lines(title); assert self.call(self.word(r + 16), self.word(r + 28), now.index(v)) == 0; self.put(w + 8, 0)
        self.put(screen.SETTINGS_BLOCK + 0x390, 0 if lines else 1)      # Outer Frame in the camera's menu: Black is 1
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
        cam.set("Off", "Off", True); assert cam.turns(10) == icon == cam.shot(2) == cam.shot(3) and not cam.context and not cam.tasks, "the task has ended"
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


def t_outer():
    """Outer Frame in the camera's menu is the byte that chooses black or black at 27 %. Nothing here changes those colours."""
    for cam in (Camera(), Camera().boot().use("for 21:9", "for 16:9")):
        assert colour(cam, 5, 1) == (-1, 0, 0, 0) and colour(cam, 5, 0) == (0x44, 0, 0, 0)
    cam = Camera(); cam.stub(0xC008D608, lambda *a: 0)
    for choice in (0, 1):           # MenuItemDisplayFrame: 0 Black, 1 Semi-transparent
        cam.stub(0xC0068120, lambda *a: choice); cam.put(A + 0xC, B); cam.put(B + 0x1C, SCRATCH + 0x1400); cam.stub(SCRATCH + 0x1400, lambda *a: 0)
        cam.call(0xC0098F00, A, C - 0x390 + 0x40, 0); assert cam.cpu.mem_read(C + 0x40, 1)[0] == 1 - choice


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
    def __init__(self, cam, heap=0xD0010000):
        self.cam, self.heap, self.sizes, self.count, self.now, self.end = cam, heap, {}, 0, None, heap + 0x7FF0000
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
        used = cam.words(heap, (self.heap - heap) // 4)
        self.pages = {self.name(used[i + 2]): heap + 4 * i for i in range(len(used) - 16)
                      if used[i + 1] == self.engine and used[i + 2] in names and used[i + 9] == package}
        assert len(self.pages) == len(names) == 221
    def name(self, a): return self.cam.text(a)
    def make(self, fn):
        self.count += 1; at = SCRATCH + 0x8000 + 4 * self.count; self.cam.stub(at, fn); return at
    def alloc(self, n):
        a = self.heap; self.heap = (a + n + 15) & ~15; self.sizes[a] = n; assert self.heap < self.end; return a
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
    cam = Camera().boot(); ratio = B + 0x3C; gui = Pages(cam, 0xC3800000); gui.heap, gui.end = 0xD0010000, 0xD8000000     # the list of pages where the camera has it
    for a, place in CURVES.items(): cam.put(a, *place)
    cam.stub(0xC0021B20, lambda *a: B + 0x200); cam.put(B + 0x25C, B)      # c0021b60 is the camera's own
    low = {852: 682, 762: 682, 177: 561, 255: 561, 166: 336, 256: 336, 110: 58, 82: 41, 55: 27, 28: 13, 252: 332}
    plain = Camera()
    assert set(low.values()) <= set(gui.open("LV_CINE_MEDIUM")), "the places of the cine view"
    for page, y in (("LV_STILL_MEDIUM", 177), ("LV_STILL_LARGE", 255)):
        native = places(plain, page); cam.put(ratio, 2); first = gui.open(page); assert places(cam, page) == native
        for kind in (5, 3, 5, 5, 1):
            if kind != 3: cam.use(False, "for 16:9" if kind == 1 else "Off")
            gui.open("LV_CINE_MEDIUM" if kind == 3 else "MainB1")
            before = places(cam, page); cam.put(ratio, kind); cam.use(False); assert places(cam, page) == before, "never without opening the page"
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
            cam.use(xpan, tele); cam.put(ratio, kind); gui.open("MainB1"); gui.open(page); assert (places(cam, page) != native) == moved, (xpan, tele, kind)
        cam.use(False); cam.put(ratio, 2); gui.open("MainB1"); gui.open(page)
    # The loader's own copy of a page, made earlier, that the camera reads from then on: lowered as well. In an unknown page nothing is, not even the curve.
    for page, begin in (("LV_STILL_MEDIUM", 0xC1F29908), ("LV_STILL_LARGE", 0xC1EDA02C)):
        busy = SCRATCH + 0x2F00; cam.put(busy, busy + 16); cam.put(busy + 16, *[gui.make(lambda *a: 0)] * 4)
        reader = cam.word(gui.pages[page] + 0x24); entry, = [e for e in range(cam.word(reader + 0xAC), cam.word(reader + 0xAC) + 221 * 44, 44) if cam.text(cam.word(e + 4)) == page]
        assert cam.word(entry + 8) + gui.PACKAGE == begin; stock = cam.word(entry + 8); at = PAGES[page] - begin; copy = 0xC4A00000; whole = MAIN[begin - BASE:][:0x52000]
        # as the loader does it: some more bytes before the histogram's part. A record of no meaning would stop the engine, so only the part itself is looked at.
        for more, known in ((0, 1), (24, 1), (1021, 1), (9000, 0)):
            cam.put(ratio, 2); gui.open("MainB1"); cam.cpu.mem_write(copy, whole[:at] + bytes(more) + whole[at:]); fake = SCRATCH + 0x3000
            cam.put(fake, 0, gui.engine, cam.word(entry + 4), 0, 0, 0, 0, 0, 0, reader); cam.put(entry + 8, copy - gui.PACKAGE)
            part = lambda: bytes(cam.cpu.mem_read(copy + at + more, PAGE_BYTES)); high = part(); curve = lambda: places(cam, page)[1]
            for kind in (5, 2, 5):
                cam.put(ratio, kind); assert cam.call(0xC05E44D1, busy, fake) == 2       # its reader says no, right after the hook
                assert (part() != high) == bool(kind == 5 and known) and (curve() == [(684, 563, 332, 54)] * 2) == bool(kind == 5 and known), (page, more, kind)
                if part() != high: assert part() == bytes(cam.cpu.mem_read(PAGES[page], PAGE_BYTES)), "the same as in the camera's page"
        cam.put(entry + 8, stock); cam.put(ratio, 2); gui.open(page)
    while cam.tasks: cam.run_task()
    assert stock_data(cam)
    # the page of the cine view has the frame in the same place
    assert MAIN.find(struct.pack(">4f", 682, 561, 336, 58), 0xC1E69AEA - BASE, 0xC1EB9F2D - BASE) > 0


def t_late():
    """The live view was open before the file was loaded. The camera lays out bars and grid anew by its own calls, with
    the settings locked, and shows the ratio anew; the open page gets the places and the name that a page opened now
    would have. No page is opened. The screen task is played by the pauses."""
    AT_APP, APP, LOCK, NAMES_, SHOWN = 0xC37B6B10, SCRATCH + 0xA000, 0xC3075194 + 0x54, {0: 1, 1: 2, 2: 3, 4: 5, 5: 6, 6: 7}, {5: 0, 3: 1, 2: 2, 1: 4, 8: 5, 4: 6}
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R11, UC_ARM_REG_SP
    M, L = "LV_STILL_MEDIUM", "LV_STILL_LARGE"
    LINES, HIGH, ZOOM = 1, 2, 4       # the first is from files of before, and means nothing now
    def start(page, ratio, xpan, view, film=0, off=0):
        words = (0x504F5243, xpan, view); check = 2166136261
        for w in words: check = (check ^ w) * 16777619 & 0xFFFFFFFF
        cam = Camera(files={"\\fpSup\\CROP.CFG": struct.pack("<4I", *words, check)}); gui = cam.gui = Pages(cam, 0xC3800000)
        for a, place in CURVES.items(): cam.put(a, *place)
        cam.put(B + 0x103C, ratio, 0, film); cam.put(B + 0x1594, 100, 100); cam.put(B + 0x15B8, 100, 100); cam.put(0xC3427234 + 0x1C, off)
        gui.open(page); cam.first = gui.heap; cam.put(AT_APP, APP); cam.put(APP + 0x84C, gui.pages[page])
        before = page in PAGES and places(cam, page); posted, asked, did, locked, stops = [], [], [], [], []
        cam.stub(0xC05596F0, lambda *a: did.append("page")); cam.stub(0xC0590078, lambda who, name, v, *_: posted.append((cam.text(name), v)))
        cam.stub(0xC0010298, lambda guard, lock, *_: (did.append("lock"), locked.append(lock)) and guard)
        cam.stub(0xC00102D0, lambda guard, how, *_: did.append("unlock") or how)
        cam.stub(0xC02FB698, lambda i, *_: 0x5000 + i); cam.stub(0xC02FD818, lambda *a: 0x5100); cam.stub(0xC0304678, lambda *a: 0x5200)
        bars = [0xC02FB9C8, 0xC02FB9E4]
        cam.stub(0xC02FB868, lambda o, *_: did.append((o - 0x5000, cam.word(bars[o - 0x5005]) & 0xFF)))
        cam.stub(0xC02F2FA8, lambda o, *_: did.append(("bars", o))); cam.stub(0xC02F4308, lambda o, *_: did.append(("grid", o)))
        super(Camera, cam).boot(); entry = cam.tasks.pop(0)[2]; done, seen, text = [], [0, SHOWN.get(ratio)], SCRATCH + 0x9000
        cam.cpu.reg_write(UC_ARM_REG_SP, STACK - 0x20000); cam.cpu.reg_write(UC_ARM_REG_R0, cam.state)     # not the screen task's stack
        cam.stub(0xC03707F0, lambda ms, *_: (stops.append(ms), cam.cpu.emu_stop())[1])
        cam.cpu.hook_add(UC_HOOK_CODE, lambda *a: (done.append(1), cam.cpu.emu_stop()), None, 0xC01F52D4, 0xC01F52D4)
        def screen():       # of several values for one name only the last counts (c0560058); a picture is looked up when that one is new
            new = posted[seen[0]:]; seen[0] = len(posted)
            if new and new[-1][1] != seen[1] and page in PAGES:
                seen[1] = new[-1][1]; cam.cpu.mem_write(text, f"{page[9]}_aspect_{NAMES_[seen[1]]}".encode() + b"\0")
                cam.cpu.reg_write(UC_ARM_REG_SP, SCRATCH + 0x7000); cam.cpu.reg_write(UC_ARM_REG_R1, text); cam.cpu.emu_start(0xC05DC068 | 1, 0xC05DC070, count=30000000)
                asked.append(cam.text(cam.cpu.reg_read(UC_ARM_REG_R11)))
        # the drawing code's curve for photos, made by the camera's own code: it has asked for its place already
        curve = cam.curve = cam.call(0xC059EB68, 0); assert cam.word(curve) == 0xC2E07D14 and curve == 0xC37B7468
        cam.put(curve + 4, 0x00010001); cam.put(curve + 0x30, 0); cam.cpu.mem_write(curve + 0x2C, bytes(8)); cam.again = lambda: tuple(cam.cpu.mem_read(curve + 4, 2)) == (0, 1)
        cam.cpu.reg_write(UC_ARM_REG_SP, STACK - 0x20000); cam.cpu.reg_write(UC_ARM_REG_R0, cam.state)
        while not done:
            cam.cpu.emu_start(entry, STOP); entry = cam.cpu.reg_read(UC_ARM_REG_PC)
            if stops and stops[-1] == 200: break
            if not done: saved = cam.cpu.context_save(); screen(); cam.cpu.context_restore(saved)
        screen(); assert set(locked) <= {LOCK} and "page" not in did, "no page is opened"
        return cam, before, posted, asked, did, stops
    for page in (M, L):
        for ratio, xpan, view, again, low in ((5, 1, LINES, 1, 1), (5, 1, HIGH, 1, 0), (5, 1, 2 << 8 | LINES | ZOOM, 1, 1), (5, 0, 0, 1, 1), (1, 3, 0, 1, 1), (3, 0, 2 << 8, 1, 0), (5, 0, 1 << 8, 1, 0),
                                              (2, 1, 0, 0, 0), (0, 0, 0, 0, 0)):
            cam, before, posted, asked, did, stops = start(page, ratio, xpan, view)
            assert posted == ([("ST_AspectRatio", 2), ("ST_AspectRatio", SHOWN[ratio])] if again else []), (ratio, xpan, view, posted)
            if again: assert asked[-1].startswith("font_S_") == bool(ratio == 5 and (xpan == 1 or view >> 8 == 1)), asked
            assert (places(cam, page) != before) == bool(low)
            assert cam.again() == bool(low), "the curve is drawn afresh when, and only when, its place changed"
            if again:       # what is on the screen now is what a page opened later has
                part = lambda numbers: [v if v == int(v) and 10 < v < 2000 else 0 for v in (x if abs(x) < 1e6 else 0 for x in numbers)]
                whole = lambda to: [v for v in part(struct.unpack(f"<{(to - 0xC3800000) // 4}f", cam.cpu.mem_read(0xC3800000, to - 0xC3800000))) if v in (177, 255, 561, 336, 58, 41, 332)]
                now = whole(cam.first); cam.gui.open("MainB1"); later = [v for v in part(cam.gui.open(page)) if v in (177, 255, 561, 336, 58, 41, 332)]
                assert now[-len(later):] == later and (561 in now) == bool(low), "on the screen as in a page opened later"
            colour = [(5, 2), (6, 0)]
            turn = ["lock", *colour, ("bars", 0x5100), ("grid", 0x5200), "unlock"]
            assert did and did[:len(turn)] == turn and len(did) % len(turn) == 0, did
            assert sum(ms for ms in stops if ms not in (200, 300)) <= 20 and (300 in stops) == bool(xpan or view >> 8 or view & ZOOM), stops
    assert start(M, 5, 1, LINES, film=1)[2:5] == ([], [], []), "film is left alone"
    assert start(M, 5, 1, LINES, off=1)[4] == [], "no frames on this display"
    cam, _, posted, _, _, stops = start("MainB1", 5, 1, LINES); assert len(posted) == 20 and sum(stops) <= 6000, "no live view: the next one is read as it should be"
    print("late: bars, grid, name and histogram are right in a live view that was open first")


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
        cam.use(xpan, tele); assert asked(0) == 0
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
        cam.use(xpan, tele); image = cam.image()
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
            self.cpu.ctl_flush_tb()          # the module has asked for the settings: without this the code run then goes on without the stand-ins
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
    """The photo's part of a live view without zoom: its lines, for every step and ratio, and the word to the camera."""
    W, H = screen.W, screen.H; black, white = 0xF003, 0xFFFB
    cam = Lines().boot(); cam.set_icon(); icon = cam.last; cam.percent(153); cam.ratio_now(2)
    def framed(on): cam.choose("Crop Zoom View", on)
    def drain(n=12): return cam.turns(n)
    assert drain(20) == icon and not cam.context, "zoomed as ever: nothing to draw"
    cam.woken.clear(); framed(1); shot = drain(); zooms = [w[0x594 // 4] for w in cam.woken]
    assert zooms == [100, 153] and all(w[0x1C // 4:0x24 // 4] == (9520, 6328) for w in cam.woken), "there and back"
    def inside(shot):
        row, col = shot[H // 2 * W:(H // 2 + 1) * W], shot[W // 2::W]; out = []
        for v in (row, col):
            found = [i for i, c in enumerate(v) if c in (black, white)]; assert "".join("bw"[v[i] == white] for i in found) == "bwbbwb", found
            out.append((found[2] + 1, found[3]))
        return out
    for place, kind, size in (("Off", 2, (9520, 6328)), ("Off", 3, STOCK[0, 3]), ("Off", 4, STOCK[0, 4]), ("Off", 5, STOCK[0, 5]), ("for 16:9", 3, TELE[0]), ("Off", 2, (4768, 3168))):
        for lines in (True, False):
            cam.set("Off", place, lines); framed(1)
            for percent in (105, 117, 153, 200, 496):
                cam.percent(percent); cam.ratio_now(kind, size); shot = drain()
                if not lines: assert shot == icon, "black outside: that is t_frames"; continue
                (x0, x1), (y0, y1) = inside(shot)
                shape = size[0] / size[1]; small = 8112 / 9520 if place != "Off" else 1
                w, h = (min(1, shape / (9520 / 6328)) * small * 100 / percent * W, min(1, 9520 / 6328 / shape) * small * 100 / percent * H)
                assert abs(x1 - x0 - w) <= 2.5 and abs(y1 - y0 - h) <= 2.5 and abs(x0 + x1 - W) <= 1 and abs(y0 + y1 - H) <= 1, (place, kind, lines, percent, (x0, x1, w), (y0, y1, h))
                assert all(s == i for s, i in zip(shot, icon) if i), "icons stay"
    # At 100 %, in a film mode, in a menu or enlarged there is nothing
    cam.set("Off", "Off", True); framed(1); cam.ratio_now(2); cam.percent(153); assert drain() != icon
    cam.percent(100); assert drain() == icon; cam.percent(153); assert drain() != icon
    cam.put(screen.SETTINGS_BLOCK + 0x44, 1); assert drain() == icon; cam.put(screen.SETTINGS_BLOCK + 0x44, 0); assert drain() != icon
    cam.page_name("MENU_SHOOT"); assert drain() == icon; cam.page_name("LV_STILL_LARGE"); assert drain() != icon
    cam.set("Off", "Off", True); assert drain() not in (icon, None); framed(0); assert drain(20) == icon and not cam.context, "the task has ended"


def photo_part(size, close, percent, across, down):
    """Width and height of the photo in a whole live picture."""
    shape, whole = size[0] / size[1], 9520 / 6328; small = (8112 / 9520 if close else 1) * 100 / percent
    return min(1, shape / whole) * small * across, min(1, whole / shape) * small * down


def crops():
    """Settings, number of the ratio, photo size: each crop in two places, and the camera's own ratios."""
    for xpan, tele, kind, size in (("for 21:9", "Off", 5, (9520, 3512)), ("for 1:1", "Off", 4, (9520, 3512)), ("Off", "for 16:9", 3, TELE[0]), ("Off", "for 21:9", 5, TELE[2]), ("Off", "Off", 2, FULL[0]),
                                   ("Off", "Off", 5, STOCK[0, 5]), ("Off", "Off", 3, STOCK[0, 3]), ("Off", "Off", 1, STOCK[0, 1]), ("Off", "Off", 4, STOCK[0, 4])):
        yield xpan, tele, kind, size, xpan != "Off" or tele != "Off"


def t_grid():
    """The grid divides the photo's part of the view, its diagonals run from corner to corner of that; without a crop it is the camera's."""
    plain, cam = Camera(), Camera().boot(); block = B + 0x1000
    def grid(c, view): c.put(A, 0, 0, 0, 0, *view); c.put(C, *[7] * 4); c.call(0xC03094B0, C, A); return struct.unpack("<4i", c.cpu.mem_read(C, 16))
    def diagonals(c, w, h, thick): c.put(A + 0x20, thick); c.put(A + 0x44, w, h); c.call(0xC0303270, C, A); return [struct.unpack("<8i", c.cpu.mem_read(at, 32)) for at in c.words(C, 2)]
    def light(c, kind, size, percent, film=0):
        c.put(block + 0x1C, *size); c.put(block + 0x3C, kind); c.put(block + 0x44, film); c.put(block + 0x594, percent, 100)
    for c in (plain, cam): c.stub(0xC001A288, lambda *a: 0)
    table = {c: diagonals(plain, *c, 2 if c[0] < 1280 else 3) for c in ((1024, 438), (1280, 548), (1280, 720))}
    for xpan, tele, kind, size, own in crops():
        cam.use(xpan, tele); close = tele != "Off"
        for framed in (0, 1):
            cam.choose("Crop Zoom View", framed); cam.tasks.clear(); cam.put(cam.state + 264, 0, 0)
            for percent in (100, 105, 117, 153, 200, 496):
                light(cam, kind, size, percent); light(plain, kind, size, percent); shown = percent if framed else 100
                for view in ((1024, 682), (1280, 853), (1620, 1080), (606, 341)):
                    x, y, w, h = got = grid(cam, view)
                    if not own and shown == 100: assert got == grid(plain, view), "the camera's"; continue
                    fw, fh = photo_part(size, close, shown, *view)
                    assert abs(w - fw) <= 2 and abs(h - fh) <= 2 and abs(2 * x + w - view[0]) <= 1 and abs(2 * y + h - view[1]) <= 1, (xpan, tele, kind, percent, view, got, fw, fh)
                    thick = 2 if view[0] < 1280 else 3; down, up = diagonals(cam, w, h, thick)
                    assert (down[1], down[3], down[5], down[7]) == (0, 0, h - 1, h - 1) == (up[1], up[3], up[5], up[7])
                    assert (up[0], up[2], up[4], up[6]) == (down[4], down[6], down[0], down[2]) and down[0] + down[6] == w - 1 == down[2] + down[4], "mirrored"
                    assert abs((down[2] - down[0]) * h / (w * w + h * h) ** .5 - thick) < 1.2 and down[0] < 0 < down[2], (w, h, down)
            light(cam, kind, size, 153, 1); light(plain, kind, size, 153, 1); assert own or grid(cam, (1024, 682)) == grid(plain, (1024, 682)), "film"
    cam.use("Off"); light(cam, 5, STOCK[0, 5], 100)
    for (w, h), stock in table.items(): assert diagonals(cam, w, h, 2) == stock, "the camera's table"


def area(c, mode, size, ratio): c.call(0xC008ABC8, A, mode, size, ratio); return c.words(A, 9)
def rect(c, at=C): return c.words(at, 4)
RATIO_SETTING = {5: 0, 3: 1, 2: 2, 7: 3, 1: 4, 8: 5, 4: 6}      # c0059430's numbers, by the order of the ratios
OVER = 4          # so far a focus frame may reach over the photo's edge
SIZES_OF = {0: (1, 2, 3), 1: (1, 2, 3), 2: (1, 2, 3, 4)}


def t_point():
    """Wherever buttons, a finger or a setting want the focus point: it ends within the photo, and is the camera's own without a crop."""
    plain, cam = Camera(), Camera().boot(); block = B + 0x1000; count = 0
    for xpan, tele, kind, size, own in crops():
        cam.use(xpan, tele); close = tele != "Off"; ratio = RATIO_SETTING[kind]
        for framed, percent in ((0, 100), (0, 153), (1, 100), (1, 117), (1, 153), (1, 250), (1, 496)):
            cam.choose("Crop Zoom View", framed); cam.tasks.clear(); cam.put(cam.state + 264, 0, 0)
            for c in (plain, cam): c.put(block + 0x1C, *size); c.put(block + 0x3C, kind); c.put(block + 0x44, 0); c.put(block + 0x594, percent, 100)
            shown = percent if framed else 100; stock = not own and shown == 100
            w, h = photo_part(size, close, shown, 1024, 682); left, top = (1024 - w) / 2, (682 - h) / 2
            for mode, sizes in SIZES_OF.items():
                for s in sizes:
                    both = (plain, cam) if stock else (cam,)
                    for c in both: grid = area(c, mode, s, ratio)
                    fw, fh = cam.words(grid[1], 2); g = cam.words(grid[0], 7); xs, ys = [], []
                    for px, py in ((0, 0), (1023, 681), (0, 681), (512, 341), (700, 200), (300, 500), (900, 341)):
                        answers = []
                        for c in both: c.put(B + 0x40, px, py); c.call(0xC008AD18, C, A, B + 0x40); answers.append(rect(c))
                        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):      # and a step with the buttons from there
                            for c in both: c.put(STACK - 0x100, *[0] * 4); c.call(0xC008AD18, C, A, B + 0x40); answers.append(step(c, dx, dy))
                        if stock: assert answers[::2] == answers[1::2], (kind, mode, s); count += 1; continue
                        for x, y, rw, rh in answers:
                            assert (rw, rh) == (fw, fh); count += 1
                            for at, one, full, lo, room, n in ((x, rw, 1024, left, w, g[5]), (y, rh, 682, top, h, g[6])):
                                inside = at >= lo - OVER - 1.5 and at + one <= lo + room + OVER + 1.5
                                fits = any(g0 >= lo - OVER + 1 and g0 + one <= lo + room + OVER - 1 for g0 in places_of(g, n, one, full))
                                assert inside or not fits and abs(at + one / 2 - full / 2) <= (g[3] if full == 1024 else g[4]) / 2 + 2, (xpan, tele, kind, framed, percent, mode, s, (px, py), (x, y, rw, rh), (left, top, w, h))
    assert count > 2000
    print("point:", count, "places")


def places_of(g, n, one, full):
    first, pitch = (g[1], g[3]) if full == 1024 else (g[2], g[4])
    return [first + pitch * i + pitch // 2 - one // 2 for i in range(n)]


def step(c, dx, dy):
    """A turn of the buttons: c008ae40 takes two more words on the stack."""
    from unicorn.arm_const import UC_ARM_REG_SP
    code = SCRATCH + 0x1F00         # push {lr}; sub sp, 12; str dy, [sp]; str 1, [sp, 4]; call; give back
    c.put(code, 0xE52DE004, 0xE24DD00C, 0xE59FC018, 0xE58DC000, 0xE3A0C001, 0xE58DC004, 0xE59FC00C, 0xE12FFF3C, 0xE28DD00C, 0xE49DF004, dy & 0xFFFFFFFF, 0xC008AE40)
    c.put(B + 0x60, *rect(c)); c.call(code, C + 0x40, A, B + 0x60, dx & 0xFFFFFFFF); return rect(c, C + 0x40)


def real_frames(cam, did):
    """The camera's call for the frame, c02f2fa8, comes to c02fc3e8 as on the camera, with four rectangles on a screen of 1620 x 1080."""
    code, at, rects = SCRATCH + 0x1F80, 0xC02F2FA8, SCRATCH + 0x1E00
    cam.put(code, 0xE92D4010, 0xE3A00000, 0xE59F1008, 0xE59FC008, 0xE12FFF3C, 0xE8BD8010, rects, 0xC02FC3E8)      # push; 0 and the rectangles; call; pop
    cam.put(rects, *[rects + 0x10] * 4); cam.put(rects + 0x10, 0, 6, 0, rects + 0x20); cam.put(rects + 0x20, 0, 0, 0, 0, 1620, 1080); cam.stub(0xC02F2A00, lambda *a: 0)
    cam.cpu.hook_del(cam.stubs.pop(at)); cam.cpu.hook_add(UC_HOOK_CODE, lambda cpu, *_: (did.append("bars"), cpu.reg_write(UC_ARM_REG_PC, code)), None, at, at)


def t_keep():
    """When the zoom changes, frame and grid are laid out anew, once, and a focus point outside is moved in; one inside stays."""
    cam = Lines().boot(); cam.set_icon(); did, sets, point = [], [], [200, 420, 64, 64]
    cam.stub(0xC0304678, lambda *a: 0x5200); cam.stub(0xC02F4308, lambda o, *_: did.append(o)); real_frames(cam, did)
    cam.stub(0xC0057420, lambda *a: 0); cam.stub(0xC00574F0, lambda *a: 2); cam.stub(0xC0059430, lambda *a: 2)
    cam.stub(0xC0057280, lambda out, *_: cam.put(out, *point))
    def put(all_, x, y, w):
        from unicorn.arm_const import UC_ARM_REG_SP
        h, flag = cam.words(cam.cpu.reg_read(UC_ARM_REG_SP), 2); assert all_ == 0x5300 and flag == 0; sets.append((x, y, w, h)); point[:] = sets[-1]
    cam.stub(0xC0057218, put); told = []; cam.stub(0xC0055760, lambda all_, *_: told.append(all_))
    cam.percent(100); cam.ratio_now(2); cam.choose("Crop Zoom View", 1); cam.turns(12); did.clear()
    cam.turns(12); assert not did and not sets, "nothing changed"
    cam.percent(200); cam.turns(8); assert did == ["bars", 0x5200], did
    x, y, w, h = sets[0]; assert len(sets) == len(told) == 1 and x >= 256 and y + h <= 512 and (w, h) == (64, 64), sets
    cam.turns(20); assert did == ["bars", 0x5200] and len(sets) == 1, "once"
    cam.percent(153); cam.turns(8); assert len(did) == 4 and len(sets) == 1, "it may stay where it is"
    cam.percent(100); cam.turns(8); assert len(did) == 6 and len(sets) == 1
    point[:] = [200, 420, 64, 64]; cam.zoom(512, 341); cam.percent(200); cam.turns(8); assert len(did) == 6 and len(sets) == 1, "not while enlarged"
    cam.zoom(); cam.turns(8); assert len(did) == 8 and len(sets) == 2
    cam.page_name("MENU_SHOOT"); cam.choose("Crop Zoom View", 0); cam.turns(8); assert did[8:] == ["bars", 0x5200], "the setting itself draws all anew"
    cam.page_name("LV_STILL_LARGE"); cam.turns(20); assert len(did) == 10 and len(sets) == 2 and not cam.context, "nothing left to do: the task has ended"


class Chosen:
    """The screen where a focus point is chosen, as the camera's own engine makes it, and one turn of the screen task."""
    ROWS, PAGE, LIVE, AT_APP, APP, TURN = (4422, 8), "FocusAreaButtonMenu_2_1", "FocusAreaButtonMenu_4", 0xC37B6B10, SCRATCH + 0xA000, 0xC055C980
    def __init__(self, cam):
        self.cam, self.size, self.updates, self.seen, self.room = cam, 2, 0, set(), None; self.gui = Pages(cam, 0xC3800000); cam.put(self.AT_APP, self.APP)
        cam.stub(0xC0055120, lambda *a: 0x5300); cam.stub(0xC00574F0, lambda *a: self.size); cam.stub(0xC055A208, lambda *a: 0x99); cam.stub(0xC055A530, self.turn)
        cam.put(SCRATCH + 0xB000, 0, 0, 0)
    def turn(self, *a): self.updates += 1; return 0
    def dots(self):
        r = self.cam.word; kids = lambda n: {r(r(r(n + 0x60) + 4 * i) + 0x18): r(r(n + 0x60) + 4 * i) for i in range(r(n + 0x54))}
        rows = kids(kids(r(self.gui.pages[self.PAGE] + 12))[4296]); return [kids(rows[4422 + 8 * y])[4423 + 8 * y + x] for y in range(7) for x in range(7)]
    def open(self, page):
        """Close what is open and open that. Nothing is ever given back here, so after the first of each the memory is used again."""
        if page in self.seen and self.gui.now == "FocusAreaButtonMenu_4" and self.room: self.gui.heap = self.room
        self.seen.add(page); self.gui.open(page); self.cam.put(self.APP + 0x84C, self.gui.pages[page]); assert self.gui.heap < 0xC4F00000, hex(self.gui.heap)
        if page == self.PAGE:       # which of its numbers a step changes is looked up by the camera when it first works the page out: not played here
            r = self.cam.word
            for n in self.dots():
                for i in range(r(n + 0x40)):
                    tracks = r(r(r(n + 0x4C) + 4 * i) + 0x34)
                    if tracks and r(tracks + 4) == 0x24: self.cam.put(r(tracks + 0x14) + 0x10, {0xC18F85A4: 5, 0xC18F7440: 6}[r(r(tracks + 0x14) + 4)])
        if page == "FocusAreaButtonMenu_4" and len(self.seen) > 2 and not self.room: self.room = self.gui.heap
    def look(self):
        """One turn. For each place: shown or not, and the steps of the camera's for its opacity."""
        cam = self.cam; self.updates = 0; cam.call(self.TURN, SCRATCH + 0xB000, 1); r = cam.word
        shown, steps = [], []
        number = lambda p, k: struct.unpack("<2f", cam.cpu.mem_read(cam.call(0xC05D18B9, p, k), 8))
        for i, n in enumerate(self.dots()):
            at = number(r(r(n + 0x4C)), 0); assert at in ((112.0 * (i % 7), 0.0), (-4096.0, 0.0)), at
            shown.append(at[0] >= 0); mine = []
            for k in range(r(n + 0x40)):
                tracks = r(r(r(n + 0x4C) + 4 * k) + 0x34)
                if not tracks or r(tracks + 4) != 0x24: continue
                if r(r(tracks + 0x14) + 4) == 0xC18F85A4:       # the opacity's
                    keys = r(r(tracks + 0x14) + 0x20); mine += [round(struct.unpack("<f", cam.cpu.mem_read(r(r(keys + 0x1C) + 4 * k) + 0x18, 4))[0], 2) for k in range(r(keys + 0x10))]
            steps.append(mine)
        return shown, steps


def dots_case(cam, xpan, tele, kind, size, framed, percent):
    block = B + 0x1000; cam.use(xpan, tele); cam.choose("Crop Zoom View", framed); cam.tasks.clear(); cam.put(cam.state + 264, 0, 0)
    cam.put(block + 0x1C, *size); cam.put(block + 0x3C, kind); cam.put(block + 0x44, 0); cam.put(block + 0x594, percent, 100)


def t_dots():
    """A place is shown where the focus point would stay if it were chosen, and only there: for each size and zoom. Nothing of it without a crop."""
    cam = Camera().boot(); page = Chosen(cam); page.open(page.LIVE); cam.put(SCRATCH + 0xB000, 0, 0, 0); cam.call(page.TURN, SCRATCH + 0xB000, 1); assert page.updates == 1
    seen, cases = {}, [c for c in crops() if c[4] or c[2] in (2, 5)]
    for xpan, tele, kind, size, own in cases:
        for framed, percent in ((1, 100), (1, 153), (1, 200), (1, 300), (1, 496), (0, 200)):
            dots_case(cam, xpan, tele, kind, size, framed, percent); page.open(page.LIVE); cam.call(page.TURN, SCRATCH + 0xB000, 1); page.open(page.PAGE)
            stock = not own and (percent == 100 or not framed)
            for s in (1, 2, 3, 1):
                page.size = s; shown, steps = page.look()
                if stock: assert all(shown) and page.updates == 1 and any(0 in v for v in steps), "left alone"; continue
                area(cam, 0, s, RATIO_SETTING[kind]); stay = []
                for y in range(7):
                    for x in range(7):
                        cam.put(B + 0x40, 176 + 112 * x, 149 + 64 * y); cam.call(0xC008AD18, C, A, B + 0x40); at = rect(cam)
                        stay.append((at[0] + at[2] // 2, at[1] + at[3] // 2) == (176 + 112 * x, 149 + 64 * y))
                assert shown == stay and any(shown), (xpan, tele, kind, framed, percent, s, shown, stay)
                assert all(v and min(v) > 0.3 or not v for v, k in zip(steps, shown) if k), "what is shown can be seen"
                before = page.updates; assert page.look()[0] == shown and page.updates == 1, "only once"
                if xpan == "for 21:9": seen[percent if framed else 0, s] = [sum(shown[7 * y:7 * y + 7]) for y in range(7)]
    assert seen[200, 1] == seen[200, 2] == [0, 0, 5, 5, 5, 0, 0] and seen[200, 3] == [0, 0, 0, 3, 0, 0, 0] and seen[300, 1] == [0, 0, 0, 3, 0, 0, 0] and seen[300, 3] == [0, 0, 0, 1, 0, 0, 0], seen
    # other screens and a page nobody knows stay as they are
    page.open("FocusAreaButtonMenu_2_2"); cam.call(page.TURN, SCRATCH + 0xB000, 1); assert page.updates
    dots_case(cam, "for 21:9", "Off", 5, (9520, 3512), 1, 200); page.open(page.PAGE); root = cam.word(page.gui.pages[page.PAGE] + 12); n = [cam.word(cam.word(root + 0x60) + 4 * i) for i in range(cam.word(root + 0x54))]
    n = next(a for a in n if cam.word(a + 0x18) == 4296); cam.put(n + 0x18, 1); page.updates = 0; cam.call(page.TURN, SCRATCH + 0xB000, 1); cam.put(n + 0x18, 4296); assert page.updates == 1
    film = B + 0x1044; cam.put(film, 1); assert all(page.look()[0]) and page.updates == 1, "not for film"; cam.put(film, 0); assert not all(page.look()[0])
    print("dots: XPan at 2x, by size:", seen[200, 1], seen[200, 2], seen[200, 3])


def t_outside():
    """Focus Area: Whole Picture. Every place of 3:2 is shown and stays where it is chosen, also those the camera has not for 21:9 and 1:1."""
    plain, cam = Camera(), Camera().boot(); page = Chosen(cam); cam.choose("Focus Area", 1)
    for xpan, tele, kind, size, own in crops():
        for framed, percent in ((1, 100), (1, 200), (1, 496), (0, 200)):
            dots_case(cam, xpan, tele, kind, size, framed, percent); page.open(page.LIVE); cam.call(page.TURN, SCRATCH + 0xB000, 1); page.open(page.PAGE)
            for s in (1, 2, 3):
                page.size = s; shown, steps = page.look(); assert all(shown) and all(not v or min(v) > 0.3 for v in steps), (kind, s)
            for mode, sizes in SIZES_OF.items():
                for s in sizes:
                    area(plain, mode, s, 2); area(cam, mode, s, RATIO_SETTING[kind]); assert plain.words(A, 9) == cam.words(A, 9)
                    for px, py in ((0, 0), (1023, 681), (0, 681), (512, 341), (700, 200), (300, 500)):
                        answers = []
                        for c in (plain, cam): c.put(B + 0x40, px, py); c.call(0xC008AD18, C, A, B + 0x40); answers.append([rect(c)]); c.put(STACK - 0x100, *[0] * 4)
                        assert answers[0] == answers[1], (kind, mode, s, px, py)
    # the setting is kept on the card, and a point outside is let be until it is switched back
    cam.choose("Focus Area", 1)
    while cam.tasks: cam.run_task()
    c = Camera(files={CFG: cam.files[CFG]}).boot(); assert c.value("Focus Area") == "Whole Picture" and Camera().boot().value("Focus Area") == "In Frame"
    cam = Lines().boot(); cam.set_icon(); sets, point = [], [200, 420, 64, 64]
    for a, v in ((0xC0304678, 0), (0xC02F4308, 0), (0xC02F2FA8, 0), (0xC0057420, 0), (0xC00574F0, 2), (0xC0059430, 2), (0xC0055760, 0)): cam.stub(a, lambda *_, v=v: v)
    cam.stub(0xC0057280, lambda out, *_: cam.put(out, *point)); cam.stub(0xC0057218, lambda all_, x, y, w: sets.append((x, y)) or point.__setitem__(slice(0, 2), (x, y)))
    cam.choose("Focus Area", 1); cam.choose("Crop Zoom View", 1); cam.ratio_now(2); cam.percent(200); cam.turns(12); assert not sets
    cam.choose("Focus Area", 0); cam.turns(12); assert len(sets) == 1 and sets[0][0] >= 252, sets


def t_phase():
    """Whether phase detection is allowed, asked of the camera's own two checks with a frame its own code has filled."""
    from unicorn.arm_const import UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R8, UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_SP
    FRAME, SET, FLAGS, VT, DATA_ = SCRATCH + 0x4000, B + 0x1000, SCRATCH + 0x3000, SCRATCH + 0x3800, 0xC320562C
    def ask(c, percent, film=0, second=100):
        c.put(SET + 0x594, percent, second); c.put(SET + 0x44, film)
        for r, v in ((UC_ARM_REG_R4, FRAME), (UC_ARM_REG_R5, SET), (UC_ARM_REG_SP, STACK - 0x400)): c.cpu.reg_write(r, v)
        keep = [c.cpu.reg_read(r) for r in range(UC_ARM_REG_R0, UC_ARM_REG_R0 + 3)]
        c.cpu.emu_start(0xC0228D28, 0xC0228D40, count=5000)
        assert keep == [c.cpu.reg_read(r) for r in range(UC_ARM_REG_R0, UC_ARM_REG_R0 + 3)] and c.cpu.reg_read(UC_ARM_REG_SP) == STACK - 0x400
        # c0278f90: allowed so far (r11), the reasons against it in a word
        c.put(FLAGS + 0x204, 0)
        for r, v in ((UC_ARM_REG_R4, FLAGS), (UC_ARM_REG_R5, FRAME), (UC_ARM_REG_R10, 0), (UC_ARM_REG_R11, 1)): c.cpu.reg_write(r, v)
        c.cpu.emu_start(0xC0278F90, 0xC0278FC0, count=5000); one = c.cpu.reg_read(UC_ARM_REG_R0), c.word(FLAGS + 0x204)
        # c028cdd0: the same question at every frame, with a number for the reason
        c.put(0xC33D35E4, 0); return one, c.call(0xC028CDD0, 0, FRAME), c.word(0xC33D35E4), c.words(FRAME + 0x20E0, 2)
    def ready():
        c = Camera(); c.put(VT + 0x20, VT); c.put(VT + 388, 0xC0362E58)
        for a, v in ((0xC02A4D10, VT), (0xC0362E58, 1), (0xC0013090, 0), (0xC0278C40, 1)): c.stub(a, lambda *_, v=v: v)
        for at in (4, 0x7DCD0, 0x7DD0B): c.cpu.mem_write(DATA_ + at, b"\1")
        return c
    yes, no = ((1, 0), 1, 0), ((0, 0x8000), 0, 2)
    plain, cam = ready(), ready().boot()
    for percent in (100, 105, 117, 153, 200, 250, 496):
        stock = yes if percent in (100, 153) else no
        assert ask(plain, percent)[:3] == stock, percent
        for framed in (0, 1):
            cam.choose("Crop Zoom View", framed); got = ask(cam, percent)
            assert got[:3] == (yes if framed else stock) and got[3] == (100 if framed else percent, 100), (framed, percent, got)
        assert ask(cam, percent, film=1)[:3] == stock, "films are zoomed"
    print("phase: refused by the camera at any zoom but 100 and 153; allowed when framed")


def t_card():
    cam = Camera().boot().use(True); saved = cam.files[CFG]; assert len(saved) == 60
    cam.choose("Low Histogram", 0)
    while cam.tasks: cam.run_task()
    c = Camera(files={CFG: cam.files[CFG]}).boot(); assert c.value("XPan Crop") == "for 21:9" and c.value("Low Histogram") == "Off"
    cam.frame(5); cam.choose("Low Histogram", 0)
    while cam.tasks: cam.run_task()
    assert struct.unpack_from("<3I", cam.files[CFG], 16)[2] == 5, "what the frame was asked for"
    again = Camera(files={CFG: saved}).boot()
    assert again.ratio(5) == (65, 24) and again.frame(5, size=(9520, 3512)) == cam.frame(5, size=(9520, 3512))
    # a file from before the places: 1 is XPan instead of 21:9. Bit 0 of the third word was Crop View: Lines
    assert struct.unpack_from("<4I", saved)[1:3] == (1, 0); check = 2166136261
    for w in (0x504F5243, 1, 0x205): check = (check ^ w) * 16777619 & 0xFFFFFFFF
    old = Camera(files={CFG: struct.pack("<4I", 0x504F5243, 1, 0x205, check)}).boot(); assert [old.value(n) for n in ("XPan Crop", "1.17x Crop", "Crop Zoom View", "Low Histogram")] == ["for 21:9", "for 16:9", "Framed", "On"]
    cam.use("for 7:6", "for 4:3"); c = Camera(files={CFG: cam.files[CFG]}).boot()
    assert (c.value("XPan Crop"), c.value("1.17x Crop")) == ("for 7:6", "for 4:3") and c.ratio(8) == (65, 24) and c.ratio(1) == (3, 2)
    for i in range(16):                                  # behind them is only what the frame was asked for last
        bad = bytearray(saved); bad[i] ^= 0x15
        c = Camera(files={CFG: bytes(bad)}).boot(); assert c.value("XPan Crop") == "Off" and stock_data(c)
    late = Camera(files={CFG: saved}); Common.boot(late); late.choose("Crop Zoom View", 1)      # a choice before the file was read wins
    while late.tasks: late.run_task()
    assert late.value("Crop Zoom View") == "Framed" and late.ratio(5) == (21, 9)


def t_conflict():
    """If anything is taken, no row appears and nothing changes."""
    first = Camera().boot()
    for a, n, _ in first.journal:
        cam = Camera(conflict=a).boot()
        assert not cam.rows and not cam.tasks and cam.ratio(5) == (21, 9) and cam.kind(9520, 4080) == 5
        assert cam.frame(5) == Camera().frame(5)


for part in sys.argv[4:] or ["install", "sizes", "follow", "recognize", "develop", "frames", "lines", "outer", "histogram", "late", "names", "pictures", "numbers", "plan", "noise", "zoom", "grid", "point", "keep", "dots", "outside", "phase", "card", "conflict"]:
    globals()["t_" + part](); print("ok", part)
