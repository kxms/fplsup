"""Run MONO.BIN against the real 3.02 image in Unicorn.

usage: test_monofilter.py MAIN.bin MONO.BIN [install|modes|filters|others|card|conflict ...]
MAIN.bin is your own unpacked firmware; it is only read.
"""
from pathlib import Path
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC)

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "features"))
from feature_camera import BASE, MAIN, SCRATCH, STACK, STOP, SVC, Camera as Common, check_file, check_menu, check_sites  # noqa: E402

TABLES, SIZE, CFG = (0xC0B6FAB0, 0xC0B70140), 240, "\\fpSup\\MONO.CFG"
MONO = [0x01, 0x10, 0x11, 0x13, 0x15, 0x12, 0x14, 0x02, 0x16, 0x17]      # neutral and nine tonings
OTHER = [3, 5, 6, 7, 8, 9, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF, *range(0x18, 0x22), 0x24]
FILTERS = ["Off", "Yellow", "Orange", "Red", "Green", "Blue"]
# Tables of the color root (pointer, count) that the matrix step reads.
ROOT = {0x08: (0xC0B6F990, 35), 0x10: (0xC0B6FCD8, 34), 0x18: (0xC0B70008, 36), 0x20: (0xC0B70368, 34),
        0x40: (0xC0B70760, 21), 0x48: (0xC0B707B4, 12), 0x80: (0xC0B734B0, 11), 0x88: (0xC0B73508, 14)}


class Camera(Common):
    def __init__(self, **kw):
        super().__init__(**kw)
        self.refreshed = []
        self.stub(SVC + 0x1000 + 60, lambda s, i, *_: self.refreshed.append(i))
        self.stub(SVC + 0x1000 + 64, lambda *_: len(self.rows))
        self.stub(SVC + 0x1000 + 68, lambda s, i, *_: self.rows[i])
    def boot(self):
        super().boot()
        while self.tasks: self.run_task()
        return self
    def value(self): return self.text(self.word(self.row("Mono Filter") + 8))
    def press(self):
        r = self.row("Mono Filter"); self.call(self.word(r + 24), self.word(r + 28))
        while self.tasks: self.run_task()
    def select(self, name, strength=1):
        self.choose("Filter Strength", strength)
        for _ in range(7):
            if self.value() == name: break
            self.press()
        assert self.value() == name
        return self
    def matrices(self, key, alternate=0, saturation=0):
        """Both matrices the camera's own setup c02d1a18 sends to the image processor for a mode."""
        root, me, hw, p = SCRATCH + 0x1000, SCRATCH + 0x1100, SCRATCH + 0x1200, SCRATCH + 0x1400
        self.cpu.mem_write(root, bytes(0x1000)); self.put(me, root)
        for offset, pair in ROOT.items(): self.put(root + offset, *pair)
        self.put(p + 0x30, key); self.put(p + 0x60, saturation); self.put(p + 0x78, alternate)
        self.put(0xC3415C28, 0, 0xFFFFFFFF); self.put(0xC3415C30, 0, 0xFFFFFFFF)       # its small caches
        got = []
        def take(cpu, at, size, user):
            got.append(struct.unpack("<9h", cpu.mem_read(cpu.reg_read(UC_ARM_REG_R1), 18)))
            if len(got) == 2: self.halved = self.word(cpu.reg_read(UC_ARM_REG_SP)); cpu.emu_stop()
            else: cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        hooks = [self.cpu.hook_add(UC_HOOK_CODE, take, None, a, a) for a in (0xC0103DE8, 0xC0103C40)]
        self.cpu.reg_write(UC_ARM_REG_SP, STACK); self.cpu.reg_write(UC_ARM_REG_LR, STOP)
        for r, v in ((UC_ARM_REG_R0, me), (UC_ARM_REG_R1, hw), (UC_ARM_REG_R2, p)): self.cpu.reg_write(r, v)
        self.cpu.emu_start(0xC02D1A18, STOP, count=200000)
        for h in hooks: self.cpu.hook_del(h)
        assert len(got) == 2, "the setup did not reach the image processor"
        return got


def develop(matrix, rgb):
    """Rows list their own color first, then the others in order."""
    r, g, b = rgb; m = matrix
    return tuple(sum(x * y for x, y in zip(row, c)) / 512 for row, c in ((m[:3], (r, g, b)), (m[3:6], (g, r, b)), (m[6:], (b, r, g))))


def outside(image):
    out = bytearray(image)
    for a in TABLES: out[a - BASE:a - BASE + SIZE] = bytes(SIZE)
    return bytes(out)


def t_install():
    check_file("Mono Filter"); check_sites([(a, SIZE) for a in TABLES])
    cam = Camera().boot()
    assert [j[:2] for j in cam.journal] == [(a, SIZE) for a in TABLES]
    assert cam.image() == MAIN, "nothing changes before a filter is chosen"
    check_menu(cam, ["Mono Filter", "Filter Strength"])
    assert cam.value() == "Off"
    for name in FILTERS[1:] + ["Off"]:
        cam.press(); assert cam.value() == name and cam.refreshed[-1] == 0
    for a in TABLES: assert bytes(cam.cpu.mem_read(a, SIZE)) == MAIN[a - BASE:a - BASE + SIZE], "Off is stock"
    for name in FILTERS[1:]:
        cam.select(name, 2)
        for a in TABLES:                                             # keys and padding stay
            for i in range(10):
                now, was = bytes(cam.cpu.mem_read(a + 24 * i, 24)), MAIN[a - BASE + 24 * i:a - BASE + 24 * i + 24]
                assert now[:4] == was[:4] and now[22:] == was[22:] and now != was


def t_modes():
    """The camera's conversion c00b4d20: mode 11 (Monochrome) with toning 0 to 9 selects these keys and no others do."""
    cam = Camera()
    assert [cam.call(0xC00B4D20, 11, t, 0) for t in range(10)] == MONO
    rest = {cam.call(0xC00B4D20, mode, t, d) for mode in range(16) if mode != 11 for t in range(10) for d in range(5)}
    assert not rest & set(MONO) and rest <= set(OTHER) | {0}
    for a in TABLES: assert sorted(struct.unpack_from("<I", MAIN, a - BASE + 24 * i)[0] for i in range(10)) == sorted(MONO)


def t_filters():
    cam, stock = Camera().boot(), {}
    grey, red, green, blue, sky, skin = (.4, .4, .4), (.5, .1, .1), (.1, .4, .1), (.1, .1, .5), (.15, .3, .6), (.5, .33, .25)
    for alt in (0, 1): stock[alt] = cam.matrices(1, alt)
    tone = {}
    for name in FILTERS[1:]:
        for strength in range(3):
            cam.select(name, strength); seen = set()
            for key in MONO:
                for alt in (0, 1):
                    for saturation in (0, 3, 0xFFFFFFFB):
                        first, second = cam.matrices(key, alt, saturation)
                        assert not cam.halved and second == stock[alt][1] == (512, 0, 0) * 3, "range"
                        seen.add(first)
            assert len(seen) == 1, "the same in every toning, table and saturation"
            m = seen.pop(); assert sum(m[:3]) == 512 and all(-512 < v < 1024 for v in m)
            for c in (grey, red, green, blue, sky, skin):
                out = develop(m, c); assert max(out) - min(out) < 1e-9, "all three outputs are the same grey"
                tone[name, strength, c] = out[0]
            assert abs(tone[name, strength, grey] - .4) < 1e-9
    y = lambda c: sum(a * b for a, b in zip((.299, .587, .114), c))
    for s in range(3):
        t = lambda name, c: tone[name, s, c] / y(c)
        assert t("Red", sky) < t("Orange", sky) < t("Yellow", sky) < 1 < t("Blue", sky), "sky"
        assert t("Red", red) > t("Orange", red) > t("Yellow", red) > 1 > t("Green", red), "red things"
        assert t("Green", green) > 1 > t("Red", green) and t("Blue", blue) > 1 > t("Red", blue)
        assert t("Red", skin) > t("Orange", skin) > 1 > t("Green", skin) > t("Blue", skin)
    for name in FILTERS[1:]:
        assert abs(tone[name, 0, sky] - y(sky)) < abs(tone[name, 1, sky] - y(sky)) < abs(tone[name, 2, sky] - y(sky))
        print("  ", name.ljust(7), *("%s x%.2f" % (n, tone[name, 1, c] / y(c)) for n, c in (("sky", sky), ("skin", skin), ("red", red), ("green", green))))


def t_others():
    cam = Camera().boot()
    cases = [(k, a, s) for k in OTHER for a in (0, 1) for s in (0, 3, 0xFFFFFFFB) if k != 9 and k != 0x24 or not s]
    plain = [cam.matrices(*c) for c in cases]; image = outside(cam.image())
    for name in FILTERS[1:]:
        cam.select(name, 2)
        assert [cam.matrices(*c) for c in cases] == plain, "another color mode changed"
    cam.select("Off")
    for a in TABLES: assert bytes(cam.cpu.mem_read(a, SIZE)) == MAIN[a - BASE:a - BASE + SIZE]
    assert outside(cam.image()) == image


def t_card():
    cam = Camera().boot().select("Orange", 2); saved = cam.files[CFG]; assert len(saved) == 16
    tables = [bytes(cam.cpu.mem_read(a, SIZE)) for a in TABLES]
    again = Camera(files={CFG: saved}).boot()
    assert again.value() == "Orange" and [bytes(again.cpu.mem_read(a, SIZE)) for a in TABLES] == tables
    for i in range(16):                                              # damaged files are ignored
        bad = bytearray(saved); bad[i] ^= 0x15
        c = Camera(files={CFG: bytes(bad)}).boot(); assert c.value() == "Off" and c.matrices(1)[0] == (512, 0, 0) * 3
    assert Camera(files={CFG: saved[:9]}).boot().value() == "Off"
    late = Camera(files={CFG: saved}); Common.boot(late)             # a press before the file was read wins
    r = late.row("Mono Filter"); late.call(late.word(r + 24), late.word(r + 28))
    while late.tasks: late.run_task()
    assert late.value() == "Yellow" and struct.unpack("<4I", late.files[CFG])[1:3] == (1, 1)


def t_conflict():
    for a in TABLES:
        cam = Camera(conflict=a).boot()
        assert not cam.rows and not cam.tasks and cam.matrices(1)[0] == (512, 0, 0) * 3


for part in sys.argv[3:] or ["install", "modes", "filters", "others", "card", "conflict"]:
    globals()["t_" + part](); print("ok", part)
