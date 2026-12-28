"""Run CROP.BIN against the real 3.02 image in Unicorn.

usage: test_crop.py MAIN.bin CROP.BIN [install|sizes|recognize|frames|card|conflict ...]
MAIN.bin is your own unpacked firmware; it is only read.
"""
from pathlib import Path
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
SITES = [(0xC02FC5A0, 8), (0xC02FC6F0, 8), (0xC02DF5E8, 8), (0xC02DF5F4, 4), (0xC02DF768, 8), (0xC02DF798, 8), (0xC02DF7C4, 4), (0xC0B84708, 8)]
ROWS = [struct.unpack_from("<4I", MAIN, 0xC0B85048 - BASE + 16 * i) for i in range(35)]   # width, height, step, ratio
A, B, C = SCRATCH + 0x1000, SCRATCH + 0x1100, SCRATCH + 0x1200


class Camera(Common):
    def __init__(self, **kw):
        super().__init__(**kw)
        self.refreshed, self.failed = [], []
        self.stub(SVC + 0x1000 + 60, lambda s, i, *_: self.refreshed.append(i))
        self.stub(SVC + 0x1000 + 64, lambda *_: len(self.rows))
        self.stub(SVC + 0x1000 + 68, lambda s, i, *_: self.rows[i])
        self.stub(0xC0011100, lambda *a: self.failed.append(a))          # the firmware's error check
    def boot(self):
        super().boot()
        while self.tasks: self.run_task()
        return self
    def view(self): return self.text(self.word(self.row("Crop View") + 8))
    def press(self):
        r = self.row("Crop View"); self.call(self.word(r + 24), self.word(r + 28))
        while self.tasks: self.run_task()
    def use(self, xpan, lines=False):
        self.choose("XPan Crop", int(xpan))
        while self.tasks: self.run_task()
        if (self.view() == "Lines") != lines: self.press()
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
    for a, n in SITES[:-1]:
        for b in (now, was): b[a - BASE:a - BASE + n] = bytes(n)
    return now == was


def t_install():
    check_file("XPan Crop"); check_sites(SITES)
    cam = Camera().boot()
    check_menu(cam, ["XPan Crop", "Crop View"]); assert stock_data(cam) and cam.view() == "Masked"
    cam.use(True, True); assert not stock_data(cam)
    cam.use(False, False); assert stock_data(cam), "off is stock"
    assert cam.refreshed == [1, 1] and len(cam.journal) == 19 + 8 + 2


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
                    assert lines["bar1"] == (0, c[1] - 2, W, 2) and lines["bar2"] == (0, d[1] + 2, W, 2)
                    shown, free = W / (b[1] - a[3]), c[1] - 2
                else:
                    assert a[:2] == (0, 0) and a[3] == H and b[0] + b[2] == W and c == (a[2] - 2, 0, 2, H) and d == (b[0], 0, 2, H)
                    assert lines["bar1"] == (c[0] - 2, 0, 2, H) and lines["bar2"] == (d[0] + 2, 0, 2, H)
                    shown, free = (b[0] - a[2]) / H, c[0] - 2
                want = 65 / 24 if on and kind == 5 else RATIOS[kind][0] / RATIOS[kind][1]
                assert abs(shown / want - 1) < .012, (screen, kind, shown); assert free > 0
                if screen == (1620, 1080) and on: print("  ", "XPan" if kind == 5 else "%d:%d" % RATIOS[kind], "shown as %.3f," % shown, free, "pixels free outside each line")


def t_card():
    cam = Camera().boot().use(True, True); saved = cam.files[CFG]; assert len(saved) == 16
    again = Camera(files={CFG: saved}).boot()
    assert again.view() == "Lines" and again.ratio(5) == (65, 24) and again.frame(5) == cam.frame(5)
    for i in range(16):
        bad = bytearray(saved); bad[i] ^= 0x15
        c = Camera(files={CFG: bytes(bad)}).boot(); assert c.view() == "Masked" and stock_data(c)
    late = Camera(files={CFG: saved}); Common.boot(late); late.press()  # a press before the file was read wins
    assert late.view() == "Lines" and late.ratio(5) == (21, 9)


def t_conflict():
    """If anything is taken, no row appears and nothing changes."""
    first = Camera().boot()
    for a, n, _ in first.journal:
        cam = Camera(conflict=a).boot()
        assert not cam.rows and not cam.tasks and cam.ratio(5) == (21, 9) and cam.kind(9520, 4080) == 5
        assert cam.frame(5) == Camera().frame(5)


for part in sys.argv[3:] or ["install", "sizes", "recognize", "frames", "card", "conflict"]:
    globals()["t_" + part](); print("ok", part)
