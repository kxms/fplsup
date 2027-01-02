"""Run FLICKER.BIN against the real 3.02 image in Unicorn.

usage: test_flicker.py MAIN.bin FLICKER.BIN [patches|light|exposures|warning|rows|still0|still1|offsets|noise|files|cost ...]
"""
from pathlib import Path
import hashlib
import math
import random
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from feature_camera import *  # noqa: E402,F403
from feature_camera import FOLDER, MAIN, BLOB, EXPORT, U32, Camera  # noqa: E402

PATCHES = [(int(a, 16), int(s, 0), int(v, 0)) for a, s, v in
           re.findall(r"ONE\((0x\w+)u, (\w+?)u?, (\w+?)u?\)", (FOLDER / "patches.h").read_text())]
assert len(PATCHES) == 6
HOOKS = (0xC037FD60, 0xC0223A68, 0xC05998B0, 0xC048FBF0)


def patches():
    check_file("Flicker and Noise")
    for base in (0xC5000000, 0xC56789C0):
        cam = Camera(base).boot()
        check_menu(cam, ["Flicker Shutter", "Flicker Warning", "Flicker Band Fix", "Row Noise Fix", "Flicker Rate Match", "Flicker Measured", "Time per Photo", "Flicker Log"])
        for on in (1, 0, 1):
            cam.choose("Flicker Shutter", on); want = bytearray(MAIN)
            for a, s, v in PATCHES: U32.pack_into(want, a - BASE, v if on else s)
            for a in HOOKS:
                want[a - BASE:a - BASE + 8] = cam.cpu.mem_read(a, 8)
                assert cam.word(a) == 0xE51FF004 and base <= cam.word(a + 4) < base + len(BLOB)
            assert cam.image() == bytes(want)
        for a, n, stock in cam.journal: cam.cpu.mem_write(a, stock)     # loader at power-off
        assert cam.image() == MAIN
    # A word owned by another feature disables only what needs it.
    cam = Camera(conflict=0xC090F288).boot(); assert cam.text(cam.word(cam.rows[0] + 4)) == "Flicker Warning"
    assert all(cam.word(a) == s for a, s, _ in PATCHES)
    check_sites([(a, 4) for a, *_ in PATCHES] + [(a, 8) for a in HOOKS])
    print("patches: stock words, on and off, power-off restore, conflicts and other modules' sites agree")


def light():
    def shutter(c, state, tv, auto):
        c.stub(0xC020BDB8, lambda *a: 0); c.flicker = state
        for a in (0xC0217EA0, 0xC0212060): c.stub(a, lambda *a: tv)
        c.stub(0xC02120F0, lambda *a: 0)
        got = c.call(0xC0212198, 0, SCRATCH, SCRATCH) if auto else c.call(0xC0211FC8, 0, 0, 0)
        return got - (got >> 31 << 32)
    fast = [t for t in range(6900, 13500, 211)]
    for auto in (0, 1):
        s, c = Camera(), Camera().boot()
        for tv in range(-3000, 13500, 211):
            assert shutter(s, 0, tv, auto) == tv == shutter(c, 0, tv, auto)
        for state, safe in ((1, 6803), (2, 7073)):
            got = [shutter(c, state, tv, auto) for tv in fast if tv > safe]
            assert set(got) == {safe}, (auto, state, set(got))
            assert any(shutter(s, state, tv, auto) != safe for tv in fast if tv > safe)
            for tv in range(-3000, safe, 211): assert shutter(s, state, tv, auto) == shutter(c, state, tv, auto)
        c.choose("Flicker Shutter", 0)
        for tv in fast: assert shutter(c, 1, tv, auto) == shutter(s, 1, tv, auto)
    print("light: minimum shutter speeds come down to 1/100 and 1/120 only when the camera sees flicker")


TV = lambda seconds: round(-1024 * math.log2(seconds))
def exposures():
    """The camera's own exposure lookup on a program line, with and without the match."""
    line, out = 0xC3201290, SCRATCH + 0x3000
    def program(c, av=3072, slow=TV(1 / 60), fast=13277, low=0, high=5120):
        # bright: fastest shutter at base ISO; then the minimum shutter; then ISO up to its limit
        nodes = [(av, fast, low), (av, slow, low), (av, slow, high)]
        c.cpu.mem_write(line, bytes(0xAF0))
        for i, (a, t, s) in enumerate(nodes): c.put(line + 28 * i, a + t - s, a, t, s, 0, 0, 0)
        return nodes
    def ask(c, ev, still=1):
        c.cpu.mem_write(out, bytes(28))
        c.put(0xC32010DC, 0); assert c.call(0xC0223A68, ev, line, out, still) == 1
        v = c.words(out, 7); return [x - (x >> 31 << 32) for x in v]
    def pair():
        s, c = Camera(), Camera().boot()
        for x in (s, c): x.stub(0xC0211648, lambda *a: SCRATCH + 0x3800); x.put(SCRATCH + 0x3800, SCRATCH + 0x3900); x.put(SCRATCH + 0x3900 + 12, SCRATCH + 0x3A00); x.stub(SCRATCH + 0x3A00, lambda *a: 0)
        return s, c
    s, c = pair(); evs = range(3072 + TV(1 / 60) - 5120, 3072 + 13277, 37)
    program(s); program(c)
    for flicker, hz in ((0, 0), (1, 100), (2, 120)):
        c.flicker = s.flicker = flicker; used = 0
        c.now += 1_800_000_001          # what an earlier light left is forgotten
        for ev in evs:
            a, b = ask(s, ev), ask(c, ev); assert ask(c, ev, 0) == ask(s, ev, 0)
            assert b[1] == a[1] and b[0] == b[1] + b[2] - b[3] and 0 <= b[3] <= 5120 and abs(b[0] - a[0]) <= 170
            if not hz: assert a == b; continue
            pulses = hz * 2 ** (-b[2] / 1024)
            if a[2] <= TV(1 / hz) and b[0] == a[0] and a[3] <= 5120 - 1024: used += 1; assert abs(pulses - round(pulses)) < .003 * pulses
            if a[2] > TV(1 / hz) + 170 and a[3] < a[2] - TV(1 / hz) and a[3] <= 5120 - 1024: assert a == b     # too bright for one pulse
        assert not hz or used > 100
    # The camera's detector loses the light in between: live view saw it, the photo does not.
    c.flicker = 1; seen = [ask(c, ev) for ev in evs]; c.now += 1_800_000_001
    c.flicker = 1; ask(c, evs[0], 0); c.flicker = 0; assert [ask(c, ev) for ev in evs] == seen
    c.now += 1_799_000_000; assert ask(c, evs[90]) == seen[90]
    s.flicker = 0; c.now += 1_000_001; assert all(ask(c, ev) == ask(s, ev) for ev in evs)
    c.choose("Flicker Shutter", 0)
    assert all(ask(c, ev) == ask(s, ev) for ev in evs); c.choose("Flicker Shutter", 1)
    for x in (s, c): program(x, slow=8000, fast=8000)          # S and M: shutter is the user's
    assert all(ask(c, ev) == ask(s, ev) for ev in range(6000, 11000, 37))
    # A banded photo teaches the rate; the camera's microsecond value then holds whole pulses.
    for hz, clocks, fmt in ((500, 1122, 1), (163, 1122, 1), (108.3, 624, 0)):
        s, c = pair(); c.flicker = s.flicker = 0; c.run_task(); program(s); program(c)
        c.choose("Row Noise Fix", 0); c.choose("Flicker Log", 1); c.run_task()       # the test picture repeats its noise along each row
        text = lambda: c.value("Flicker Measured")
        assert text() == "none yet" and ask(c, 12000) == ask(s, 12000)
        w, h = 9536, 6344; f, raw, stride, image = frame(c, w, h, fmt, hz * h * clocks / 72e6, 0.25)
        shoot(c, f); assert abs(float(text()[:-3]) - hz) < .004 * hz, (hz, text())
        c.run_task(); log = c.files["\\fpSup\\BAND000.LOG"]; assert abs(struct.unpack_from("<f", log, 32 + 12 + 128)[0] - hz) < .004 * hz
        good = 0
        for ev in evs:
            a, b = ask(s, ev), ask(c, ev); us = c.call(0xC0217F50, b[2]); n = us * hz / 1e6
            if a[2] < TV(1 / hz) and b[0] == a[0] and a[3] <= 5120 - 1024: good += 1; assert round(n) >= 1 and abs(n - round(n)) < .006 * n + .001, (hz, us, n)
        assert good > 100
        c.now += 1_800_000_001; assert ask(c, 12000) == ask(s, 12000)       # forgotten after half an hour
        shoot(c, f) if c.cpu.mem_write(raw, image) is None else 0; assert text() != "none yet"
        c.pick("Flicker Measured", "Forget"); assert text() == "none yet"
        c.cpu.mem_write(raw, image); c.choose("Flicker Rate Match", 0); shoot(c, f)
        assert text() == "none yet" and bytes(c.cpu.mem_read(raw, 4096)) == image[:4096]
        print(f"exposures: measured {hz} Hz from one photo; {good} exposures on whole pulses, brightness unchanged")


def pack(values, fmt):
    if fmt == 2: return struct.pack(f"<{len(values)}H", *values)
    bits = 14 if fmt else 12; out = bytearray()
    for i in range(0, len(values), 4):
        n = 0
        for v in values[i:i + 4]: n = n << bits | v
        out += n.to_bytes(bits // 2, "big")
    return bytes(out)
def unpack(data, fmt):
    if fmt == 2: return list(struct.unpack(f"<{len(data) // 2}H", data))
    bits = 14 if fmt else 12; g = bits // 2; mask = (1 << bits) - 1
    return [int.from_bytes(data[i:i + g], "big") >> s & mask for i in range(0, len(data), g) for s in range(3 * bits, -1, -bits)]


def reference(v, gain, offset, fmt):
    black, white, knee = (1024, 16383, 11) if fmt else (256, 4095, 9)
    d = ((v - black) * gain + 16384 >> 15) + offset
    d = d * min(max(white - v, 0) << 15 - knee, 32767) + 16384 >> 15
    return max(0, min(max(v, white), v + d))


def row_call(cam, at, wide, fmt, even, odd, offset, step=0):
    """band_line with one pair of gains, less one in 1/32768."""
    cam.cpu.mem_write(SCRATCH + 0x100, struct.pack("<2h", even, odd)); cam.call(cam.fn("band_line"), at, wide, fmt, SCRATCH + 0x100, step, offset)


def warning():
    """The camera's own display code shows a shutter speed; what it posts is what the page gets."""
    SPEED, BLINK = 0xC2E04D64, 0xC2E04D74; gui, data = SCRATCH + 0x3000, SCRATCH + 0x3400
    c = Camera().boot(); mode, cine, posted, stock = [1], [0], {}, [0]
    for a, f in ((0xC0055120, lambda *a: 0x77), (0xC0055A10, lambda s, *_: mode[0]), (0xC0055978, lambda *a: cine[0]),
                 (0xC06C68A0, lambda g, n, d, *_: SCRATCH + 0x3800), (0xC055A208, lambda *a: 0), (0xC055A300, lambda *a: 0),
                 (0xC048F8C8, lambda *a: stock[0]), (0xC005F0A0, lambda *a: 0), (0xC0559E28, lambda name, v, *_: posted.__setitem__(name, v))): c.stub(a, f)
    observer = SCRATCH + 0x3600; c.put(observer, 0, gui, 0, SCRATCH + 0x3700); c.put(SCRATCH + 0x3700, SCRATCH + 0x3720); c.put(SCRATCH + 0x3734, SCRATCH + 0x3740); c.stub(SCRATCH + 0x3740, lambda *a: 1)
    def show(n, d, blink=0): posted.clear(); c.call(0xC05998B0, gui, n, d, blink); assert posted[SPEED] == SCRATCH + 0x3800; return posted[BLINK]
    def status(): posted.clear(); c.call(0xC048FBF0, observer, 0, data); return posted.get(BLINK)
    speeds = [30, 25, 40, 50, 60, 80, 100, 125, 160, 200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600, 2000, 4000, 8000]
    clean = {0: speeds, 1: [25, 50, 100], 2: [30, 25, 40, 60, 125]}
    for mains, want in clean.items():
        c.flicker = mains
        for mode[0] in (1, 4): assert [d for d in speeds if not show(1, d)] == want, (mains, [d for d in speeds if not show(1, d)])
        for mode[0] in (2, 3): assert not any(show(1, d) for d in speeds) and show(1, 4000, 1) == 1      # A and P: the camera's own blinking only
    c.flicker = 1; mode[0] = 4
    assert not show(1, 1) and not show(30, 1) and not show(1, 0x7FFF0000) and not show(2, 0x7FFF0000)    # long times and bulb
    assert show(1, 3) == 0 and show(10, 25) == 0 and show(1, 160) == 1
    cine[0] = 1; assert not show(1, 160); cine[0] = 0
    # The light is recognized, changes or goes while the same speed stays on the display.
    c.flicker = 0; assert show(1, 160) == 0 and status() is None
    c.flicker = 1; assert status() == 1 and status() is None and show(1, 160) == 1
    mode[0] = 3; stock[0] = 1; assert status() == 1 and status() is None; stock[0] = 0       # the camera's own blinking stays
    mode[0] = 4; assert status() == 1; c.flicker = 0; assert status() == 0
    c.flicker = 1; assert status() == 1; c.choose("Flicker Warning", 0); assert status() == 0 and show(1, 160) == 0
    c.choose("Flicker Warning", 1); assert status() == 1
    # A fast lamp measured from a photo.
    c.stub(0xC0211648, lambda *a: 0); c.flicker = 0; w, h = 9536, 6344; f, raw, stride, image = frame(c, w, h, 1, 1000 * h * 1122 / 72e6 if 0 else 500 * h * 1122 / 72e6, 0.25)
    assert not show(1, 160); shoot(c, f); assert abs(float(c.value("Flicker Measured")[:-3]) - 500) < 2
    assert status() == 1; got = [d for d in speeds if not show(1, d)]
    assert {50, 100, 125, 250, 500} <= set(got) and not {60, 80, 160, 200, 320, 400, 640, 800, 1000, 2000, 4000} & set(got), got
    c.now += 1_800_000_001; assert status() is None or status() is None; assert not show(1, 160)
    print("warning: S and M blink at uneven shutter speeds under 50 Hz, 60 Hz and measured light, A and P never; changes of the light show at once")


def rows():
    cam = Camera().boot(); rng = random.Random(5); at = 0xD0000000
    for fmt in (0, 1, 2):
        white = 16383 if fmt else 4095
        for t in range(60):
            v = [rng.choice((rng.randint(0, white), rng.randint(0, 900), white - rng.randint(0, 2200) % white)) for _ in range(256)]
            data = pack(v, fmt)
            # From one unit of 8 pixels to all of them; what follows stays as it is.
            wide = rng.choice((8, 64, 72, 248, 256)); size = len(data) * wide // 256
            e, o, more = (0, 0, 0) if not t else (rng.randint(-12288, 26912), rng.randint(-12288, 26912), rng.randint(-100, 100))
            cam.cpu.mem_write(at, data + b"\xAB" * 16); row_call(cam, at, wide, fmt, e, o, more)
            got = bytes(cam.cpu.mem_read(at, len(data) + 16)); assert got[size:] == (data + b"\xAB" * 16)[size:]
            assert unpack(got[:size], fmt) == [reference(x, o if i & 1 else e, more, fmt) for i, x in enumerate(v[:wide])]
            if fmt == 2: continue
            # A pair of gains for every 64 pixels.
            gains = [(rng.randint(-12288, 26912), rng.randint(-12288, 26912)) for _ in range(4)]; g, k = at + 0x10000, at + 0x11000
            cam.cpu.mem_write(at, data + b"\xAB" * 16); cam.cpu.mem_write(g, struct.pack("<8h", *sum(gains, ())))
            cam.cpu.mem_write(k, struct.pack("<3hH", 1024 if fmt else 256, white, more, 4))
            cam.call(cam.fn("band_line14" if fmt else "band_line12"), at, wide // 8, g, k)
            got = bytes(cam.cpu.mem_read(at, len(data) + 16)); assert got[size:] == (data + b"\xAB" * 16)[size:]
            assert unpack(got[:size], fmt) == [reference(x, gains[i // 64][i & 1], more, fmt) for i, x in enumerate(v[:wide])]
            # The two loops that only read.
            cam.cpu.mem_write(at, data); cam.call(cam.fn("band_take14" if fmt else "band_take12"), at, 8, 2 * len(data) // 32, k)
            some = [x for u in range(8) for x in v[16 * u:16 * u + 8]]; high = 15900 if fmt else 3975
            assert cam.words(k, 4) == (sum(some[::2]), sum(some[1::2]), sum(x >= high for x in some[::2]), sum(x >= high for x in some[1::2]))
            if fmt:
                cam.call(cam.fn("band_bytes"), at, 64, k); t = struct.unpack("<16H", bytes(cam.cpu.mem_read(k, 32)))
                assert t[:7] == tuple(sum(data[i::7]) for i in range(7)) and [t[8 + i] for i in (1, 3, 5)] == [sum(x >> n for x in data[i::7]) for i, n in ((1, 2), (3, 4), (5, 6))]
    print("rows: camera pixel loop equals the reference in 12, 14 and 16 bit")


def frame(cam, width, height, fmt, cycles, depth, seed=3):
    rng = random.Random(seed); raw, f = 0xD0000000, SCRATCH + 0x8000
    assert len(pack([0] * width, fmt)) * height < 0x8000000
    black, full = (1024, 15359) if fmt else (256, 3839); lines = {}
    tile = [[rng.gauss(0, 1) for _ in range(64)] for _ in range(16)]
    for t in tile:      # repeated along the row, so it must not shift the row's mean
        for c in (0, 1): m = sum(t[c::2]) / 32; t[c::2] = [v - m for v in t[c::2]]
    stride = len(pack([0] * width, fmt)); image = bytearray(stride * height)
    for y in range(height):
        light = 1 + depth * math.cos(2 * math.pi * cycles * y / height + 1)
        base = [full * (0.12 + 0.2 * y / height) * light * (0.6 if (y ^ x) & 1 else 1) for x in range(2)]
        grain, turn = tile[rng.randrange(16)], 2 * rng.randrange(32)     # an order that repeats would be a band itself
        part = pack([int(max(0, min(black + full, black + base[x & 1] + grain[(x + turn) % 64] * math.sqrt(base[x & 1]) * .7 + .5))) for x in range(64)], fmt)
        image[y * stride:(y + 1) * stride] = part * (width // 64)
    cam.cpu.mem_write(raw, bytes(image)); cam.cpu.mem_write(f, bytes(0x1100))
    cam.put(f + 4, 0); cam.put(f + 0x0C, 0); cam.put(f + 0x10, width, height); cam.put(f + 0x30, fmt)
    cam.put(f + 0x4C, 0x50000000); cam.put(f + 0x50, 1); cam.cpu.mem_write(f + 0x1000, b"SDIM0042")
    return f, raw, stride, bytes(image)


def banding(data, stride, height, fmt, cycles):
    """Strength of the wave in the green rows, trend removed."""
    black = 1024 if fmt else 256; n = 0; rowsum = []
    for y in range(0, height, 4):
        v = unpack(data[y * stride:y * stride + stride // 60 // 14 * 14 or 14], fmt)
        rowsum.append(sum(x - black for x in v) / len(v))
    c = s = 0
    flat = [v / (0.12 + 0.2 * i / len(rowsum)) for i, v in enumerate(rowsum)]; n = sum(flat)
    for i, r in enumerate(flat):
        r -= n / len(flat)
        c += r * math.cos(2 * math.pi * cycles * i / len(rowsum)); s += r * math.sin(2 * math.pi * cycles * i / len(rowsum))
    return 2 * math.hypot(c, s) / n


def shoot(cam, f):
    """Enter at the hooked instruction, stop where the original continues."""
    cpu = cam.cpu; cpu.reg_write(UC_ARM_REG_SP, STACK - 4); cpu.reg_write(UC_ARM_REG_LR, STOP)
    regs = [f, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8]
    for i, v in enumerate(regs): cpu.reg_write(UC_ARM_REG_R0 + i, v)
    for i in range(16): cpu.reg_write(UC_ARM_REG_D0 + i, 0x77 * (i + 3))
    cpu.reg_write(UC_ARM_REG_FPSCR, 0x03000000)
    cpu.emu_start(0xC037FD60, 0xC037FD68)
    assert cpu.reg_read(UC_ARM_REG_PC) == 0xC037FD68 and cpu.reg_read(UC_ARM_REG_SP) == STACK - 4 - 12 - 24
    assert [cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(9)] == regs
    assert cam.words(STACK - 16, 3) == (0xB4, 0xB8, STOP)
    assert [cpu.reg_read(UC_ARM_REG_D0 + i) for i in range(16)] == [0x77 * (i + 3) for i in range(16)]
    assert cpu.reg_read(UC_ARM_REG_FPSCR) == 0x03000000


RECORD = 212 + 120 + 4
def still(formats=(0, 1)):
    w, h = 3840, 1600
    for fmt in formats:
        cam = Camera().boot(); cam.run_task()
        f, raw, stride, before = frame(cam, w, h, fmt, 9.3, 0.15)
        shoot(cam, f); assert bytes(cam.cpu.mem_read(raw, stride * h)) != before and not cam.tasks and not cam.files     # corrected, no log
        cam.cpu.mem_write(raw, before); cam.choose("Flicker Log", 1); cam.run_task()
        size = stride * h
        for change in ((4, 1), (4, 11), (4, 12), (0xC, 5), (0x50, 2), (0x12C, 0x51000000), (0x30, 4), (0x10, 3841)):
            old = cam.word(f + change[0]); cam.put(f + change[0], change[1]); shoot(cam, f); cam.put(f + change[0], old)
        cam.choose("Flicker Rate Match", 0); cam.flicker = 0; cam.now += 1_800_000_001; shoot(cam, f); cam.flicker = 1; cam.choose("Flicker Rate Match", 1)
        cam.choose("Flicker Band Fix", 0); shoot(cam, f); cam.choose("Flicker Band Fix", 1); cam.run_task()
        assert bytes(cam.cpu.mem_read(raw, size)) == before and not cam.tasks
        flushes = cam.flushes; shoot(cam, f); after = bytes(cam.cpu.mem_read(raw, size))
        a, b = banding(before, stride, h, fmt, 9.3), banding(after, stride, h, fmt, 9.3)
        assert cam.flushes == flushes + 2 and a > 0.13 and b < 0.01, (a, b)
        cam.run_task(); log = cam.files["\\fpSup\\BAND000.LOG"]
        assert struct.unpack_from("<3I", log) == (0x32444E42, 1, RECORD) and struct.unpack_from("<4I", log, 16) == (2, w, h, fmt)
        assert abs(struct.unpack_from("<f", log, 32)[0] - 9.3) < 0.05 and b"SDIM0042" in log
        shoot(cam, f)       # already clean: must stay as it is
        assert bytes(cam.cpu.mem_read(raw, size)) == after and not cam.tasks
        print(f"still format {fmt}: banding {a:.3f} -> {b:.4f}; excluded, off and clean frames untouched; registers intact")


def files():
    path, titles = "\\fpSup\\FLICKER.CFG", ("Flicker Shutter", "Flicker Band Fix", "Row Noise Fix", "Flicker Rate Match", "Flicker Log", "Flicker Warning")
    value = lambda c, t: c.call(c.word(c.row(t) + 12), c.word(c.row(t) + 28))
    cam = Camera().boot(); cam.run_task(); assert not cam.files
    usual = [value(cam, t) for t in titles]; assert usual == [1, 1, 1, 1, 0, 1]
    changes = {"Flicker Band Fix": 2, "Row Noise Fix": 0, "Flicker Log": 1, "Flicker Warning": 0}
    for t, v in changes.items(): cam.choose(t, v)
    want = [changes.get(t, u) for t, u in zip(titles, usual)]
    assert len(cam.tasks) == 1; cam.run_task(); saved = dict(cam.files); assert list(saved) == [path]
    again = Camera(files=saved).boot(); again.run_task(); assert [value(again, t) for t in titles] == want
    good = saved[path]
    for bad in (good[:-1], b"", bytes(24), good[:4] + b"\x07" + good[5:], b"\xff" * 24):
        c = Camera(files={path: bad}).boot(); c.run_task(); assert [value(c, t) for t in titles] == usual
    # Files from before the log and the warning still count, and leave those as usual.
    def older(*v):
        w = (U32.unpack_from(good)[0], *v); h = 2166136261
        for x in w: h = (h ^ x) * 16777619 & 0xFFFFFFFF
        return struct.pack(f"<{len(w) + 1}I", *w, h)
    c = Camera(files={path: older(0, 2, 0, 1)}).boot(); c.run_task(); assert [value(c, t) for t in titles] == [0, 2, 1, 0, 0, 1]
    c = Camera(files={path: older(0, 2, 0, 1, 1)}).boot(); c.run_task(); assert [value(c, t) for t in titles] == [0, 2, 1, 0, 1, 1]
    late = Camera(files=saved).boot(); late.choose(titles[2], 1); late.run_task(); assert value(late, titles[2]) == 1
    # Journals are never overwritten: every photo gets a file of its own.
    old = {f"\\fpSup\\BAND{i:03}.LOG": b"0123456789abcdef" for i in range(12)}
    c = Camera(files=old).boot(); c.run_task(); c.choose("Flicker Log", 1); c.run_task(); f, raw, stride, image = frame(c, 3840, 1600, 1, 7.1, 0.1)
    for i in range(10):
        c.cpu.mem_write(raw, image); shoot(c, f); c.run_task()
    assert all(c.files[k] == v for k, v in old.items())
    heads = [struct.unpack_from("<5I", c.files[f"\\fpSup\\BAND{i:03}.LOG"]) for i in range(12, 22)]
    assert [h[1] for h in heads] == [1] * 10 and [h[4] for h in heads] == list(range(1, 11)) and len(c.files) == 23
    print("files: settings survive, damaged settings are ignored, journals are kept")


def noise():
    """Fine light bands and row noise in one photo, on the camera's own code."""
    w, h = 3840, 1600
    cam = Camera().boot(); cam.choose("Flicker Log", 1); cam.run_task(); cam.flicker = 0
    f, raw, stride, _ = frame(cam, w, h, 1, 0, 0); rng = random.Random(8); cycles = 212.4; rows = [rng.gauss(0, 6) for _ in range(h)]
    tile = [[rng.gauss(0, 40) for _ in range(w)] for _ in range(24)]
    def photo(depth, amount):
        out = bytearray()
        for y in range(h):
            light = 1 + depth * math.cos(2 * math.pi * cycles * y / h); t = tile[rng.randrange(24)]; k = rng.randrange(w); base = 700 * light + 1024.5 + amount * rows[y]
            out += pack([int(base + v) for v in t[k:] + t[:k]], 1)
        return bytes(out)
    def means(data): return [sum(unpack(data[y * stride:y * stride + 840], 1)) / 480 for y in range(h)]
    def wave(m):
        a = sum(m) / h; return 2 / h / (a - 1024) * abs(sum((v - a) * complex(math.cos(q), math.sin(q)) for v, q in ((v, 2 * math.pi * cycles * y / h) for y, v in enumerate(m))))
    def rough(m): return math.sqrt(sum((m[y] - (m[y - 2] + m[y + 2]) / 2) ** 2 for y in range(2, h - 2)) / (h - 4) / 1.5)
    cam.cpu.mem_write(STACK - 8192, b"\xa5" * 8192)        # the deepest changed word shows the stack used
    data = photo(0.04, 0); cam.cpu.mem_write(raw, data); shoot(cam, f); fixed_ = bytes(cam.cpu.mem_read(raw, len(data)))
    stack = bytes(cam.cpu.mem_read(STACK - 8192, 8192)); used = 8192 - next(i for i, v in enumerate(stack) if v != 0xA5); assert used < 5000, used
    a, b = wave(means(data)), wave(means(fixed_)); assert a > .035 and b < .006, (a, b)
    cam.run_task(); log = cam.files["\\fpSup\\BAND000.LOG"]; Path(sys.argv[2]).with_name("band.log").write_bytes(log); assert abs(struct.unpack_from("<f", log, 16 + 212)[0] - cycles) < .1
    quiet = photo(0, 0); cam.cpu.mem_write(raw, quiet); shoot(cam, f); assert bytes(cam.cpu.mem_read(raw, len(quiet))) == quiet
    data = photo(0, 1); cam.cpu.mem_write(raw, data); shoot(cam, f); assert bytes(cam.cpu.mem_read(raw, len(data))) == data      # base ISO: untouched
    cam.put(cam.state + U32.unpack_from(BLOB, EXPORT["fpl_gain_offset"])[0], 5120); shoot(cam, f); fixed_ = bytes(cam.cpu.mem_read(raw, len(data)))
    c, d, floor = rough(means(data)), rough(means(fixed_)), rough(means(quiet)); assert d < .6 * c, (c, d, floor)
    cam.choose("Row Noise Fix", 0); cam.cpu.mem_write(raw, data); shoot(cam, f); assert bytes(cam.cpu.mem_read(raw, len(data))) == data
    # The usual setting starts at ISO 1600, the third one at ISO 400.
    gain = cam.state + U32.unpack_from(BLOB, EXPORT["fpl_gain_offset"])[0]
    for value, least in ((1, 4096), (2, 2048)):
        cam.choose("Row Noise Fix", value)
        for iso in (least - 1, least):
            cam.put(gain, iso); cam.cpu.mem_write(raw, data); shoot(cam, f)
            assert (bytes(cam.cpu.mem_read(raw, len(data))) != data) == (iso == least), (value, iso)
    # The photo's own ISO counts, found the way the camera finds it, not what was metered since.
    cam.choose("Row Noise Fix", 1); shot, table, answer = SCRATCH + 0x9800, SCRATCH + 0x9900, SCRATCH + 0x9A00
    cam.put(f + 0x13C, shot); cam.put(shot, table); cam.put(table + 0x18, SCRATCH + 0x9B00); iso = [0]
    def ask(out, this, *_): assert this == shot; cam.put(out, 0x1234, answer); cam.put(answer + 8, iso[0]); return 0
    cam.stub(SCRATCH + 0x9B00, ask); cam.stub(0xC0013090, lambda *a: 1); cam.stub(0xC00131E4, lambda *a: 0)
    for iso[0], stale in ((1599, 5120), (100, 5120), (1600, 0), (6400, 0)):
        cam.put(gain, stale); cam.cpu.mem_write(raw, data); shoot(cam, f)
        assert (bytes(cam.cpu.mem_read(raw, len(data))) != data) == (iso[0] >= 1600), (iso, stale)
    # 12 bits: a row's noise is less than one count, so part of its pixels change by one.
    f, raw, stride, _ = frame(cam, w, h, 0, 0, 0); cam.put(f + 0x13C, shot); out = []
    for y in range(h):
        t = tile[rng.randrange(24)]; k = rng.randrange(w); out.append(pack([int(700 + .5 + rows[y] / 20 + v / 4) for v in t[k:] + t[:k]], 0))
    spots = {40: 0, 41: 4095, 900: 0, 901: 4095}        # a dead and a white pixel must not touch their neighbors
    for y, v in spots.items(): line = bytearray(out[y]); x = unpack(bytes(line[:12]), 0); x[3] = v; line[:12] = pack(x, 0); out[y] = bytes(line)
    data = b"".join(out); cam.cpu.mem_write(raw, data + b"\xAB" * 16); shoot(cam, f); got = bytes(cam.cpu.mem_read(raw, len(data) + 16)); assert got[-16:] == b"\xAB" * 16
    def means12(d): return [sum(unpack(d[y * stride + 1440:y * stride + 5760 - 0], 0)) / 2880 for y in range(h)]
    e, g = rough(means12(data)), rough(means12(got)); assert g < .5 * e, (e, g)
    for y in list(spots) + list(range(100, 140)):
        old, new = unpack(data[y * stride:(y + 1) * stride], 0), unpack(got[y * stride:(y + 1) * stride], 0)
        assert {q - p for p, q in zip(old, new)} <= {-1, 0, 1}
        for x in range(0, w, 256):
            if spots.get(y) == 4095 and not x: assert old[:256] == new[:256]
        assert len({sum(new[x:x + 256]) - sum(old[x:x + 256]) for x in range(256, w, 256)}) == 1       # exact in every stretch
    print(f"noise in 12 bits: {e:.2f} -> {g:.2f} counts; no pixel changed by more than one; neighbors of dead and white pixels unharmed")
    print(f"noise: fine bands {a:.3f} -> {b:.4f}; row noise {c:.1f} -> {d:.1f} counts (without any: {floor:.1f}); clean photo and base ISO untouched; {used} bytes of stack")


def offsets():
    """Row noise alone takes a faster way: the same pixels as the plain rule, near white, near black and at dead pixels too."""
    cam = Camera().boot(); rng = random.Random(9); at, w, h = 0xD0000000, 1088, 160
    im, plan, table = SCRATCH + 0x200, SCRATCH + 0x240, 0xD0400000
    kinds = (lambda: rng.randint(900, 3000), lambda: rng.randint(0, 16383), lambda: rng.randint(14200, 16383), lambda: rng.choice((0, 1, 16382, 16383, 1024)),
             lambda: 16383 if rng.random() < .001 else 0 if rng.random() < .001 else rng.randint(1000, 1100))
    photo = [[kinds[y % 5]() for _ in range(w)] for y in range(h)]
    noise = [0, 1, -1, 2, -3, 31, -31, 32, -32, 100, -100][:] + [rng.randint(-40, 40) for _ in range(h - 11)]
    data = b"".join(pack(v, 1) for v in photo); cam.cpu.mem_write(at, data + b"\xAB" * 16)
    cam.cpu.mem_write(table, struct.pack(f"<{h}b", *noise)); cam.put(im, at, w, h, 1); cam.put(plan, 0, 0, 0, table)
    cam.call(cam.fn("plan_correct"), im, plan)
    got = bytes(cam.cpu.mem_read(at, len(data) + 16)); assert got[-16:] == b"\xAB" * 16
    stride = w // 4 * 7
    for y, v in enumerate(photo): assert unpack(got[y * stride:(y + 1) * stride], 1) == [reference(x, 0, noise[y], 1) for x in v], (y, noise[y])
    print(f"offsets: {h} rows with -100 to 100, highlights and dead pixels: every pixel as the plain rule has it")


def cost():
    """Instruction counts scaled to a full 9536 x 6344 frame."""
    w, h = 3840, 1600; full = 9536 * 6344 / (w * h)
    cam = Camera().boot(); cam.run_task(); f, raw, stride, image = frame(cam, w, h, 1, 9.3, 0.15)
    marks = {cam.fn(n): n for n in ("fine_find", "band_find", "rows_find", "plan_correct")}
    spent, now = {}, ["other"]
    def block(cpu, at, size, user): now[0] = marks.get(at, now[0]); spent[now[0]] = spent.get(now[0], 0) + size // 4
    cam.cpu.hook_add(UC_HOOK_BLOCK, block); cam.put(cam.state + U32.unpack_from(BLOB, EXPORT["fpl_gain_offset"])[0], 5120); shoot(cam, f)
    text = "; ".join(f"{n} {v / 1e6 * (full if n[:4] == 'rows' or 'correct' in n else 6344 / h):.0f} M" for n, v in spent.items())
    print("cost for a 61 MP photo in instructions, everything found: " + text)


if __name__ == "__main__":
    for name in sys.argv[3:] or ("patches", "light", "exposures", "warning", "rows", "still", "noise", "files", "cost"):
        {"still0": lambda: still((0,)), "still1": lambda: still((1,))}.get(name, globals().get(name))()
