"""Run AF-C.BIN against the real 3.02 image in Unicorn.

usage: test_autofocus.py MAIN.bin AF-C.BIN [patches|native|press0..3|eye|files ...]
"""
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from feature_camera import *  # noqa: E402,F403
from feature_camera import FOLDER, MAIN, BLOB, EXPORT, U32, Camera  # noqa: E402

PATCHES = []
source = (FOLDER / "patches.h").read_text()
for a, rd, *n in re.findall(r"AF\((0x\w+)u, (\d+), (\d+),\s+(\d+), (\d+), (\d+)\)", source):
    mov = lambda v: 0xE3A00000 | int(rd) << 12 | int(v)
    PATCHES.append((int(a, 16), mov(n[0]), [mov(v) for v in n[1:]], "AF"))
def const(t):
    m = re.fullmatch(r"(MOV|CMP)\((\d+), (\d+)\)", t)
    if m:
        kind, r, v = m[1], int(m[2]), int(m[3])
        return 0xE3A00000 | r << 12 | v if kind == "MOV" else 0xE3500000 | r << 16 | v
    return int(t.rstrip("u"), 0)
for a, s, v, g in re.findall(r"ONE\((0x\w+)u, (\w+(?:\([^)]*\))?), (\w+(?:\([^)]*\))?), GROUP_(\w+)\)", source):
    PATCHES.append((int(a, 16), const(s), [const(v)] * 3, g))
assert len(PATCHES) == source.count("    AF(0x") + source.count("    ONE(0x") == 30
HOOKS = (0xC02732A8, 0xC0273330, 0xC0287618, 0xC028A6A0, 0xC024EC30, 0xC02A4848, 0xC02F3760, 0xC02FDC30, 0xC02FDF08)


def patches():
    check_file("AF-C Focus")
    for base in (0xC5000000, 0xC56789C0):
        cam = Camera(base).boot()
        check_menu(cam, ["AF-C Mode", "AF-C Tuning", "AF Face/Eye Hold", "Eye Crosshair", "AF-C Log"])
        on, mode = {"AF": 1, "FACE": 1}, 0
        def expect():
            want = bytearray(MAIN)
            for a, s, v, g in PATCHES: U32.pack_into(want, a - BASE, v[mode if g == "AF" else 0] if on[g] else s)
            for a in HOOKS: want[a - BASE:a - BASE + 8] = cam.cpu.mem_read(a, 8)
            assert cam.image() == bytes(want)
        expect()
        for a in HOOKS: assert cam.word(a) == 0xE51FF004 and base <= cam.word(a + 4) < base + len(BLOB)
        groups = (("AF-C Tuning", "AF"), ("AF Face/Eye Hold", "FACE"))
        for mode in (1, 2, 0): cam.choose("AF-C Mode", mode); expect()
        for title, g in groups: cam.choose(title, 0); on[g] = 0; expect()
        cam.choose("AF-C Mode", 2); mode = 2; expect()
        for title, g in groups: cam.choose(title, 1); on[g] = 1; expect()
        for a, n, stock in cam.journal: cam.cpu.mem_write(a, stock)     # loader at power-off
        assert cam.image() == MAIN
    # A word owned by another feature disables that group only.
    cam = Camera(conflict=0xC0295988).boot()
    assert [cam.text(cam.word(r + 4)) for r in cam.rows][0] == "AF Face/Eye Hold"
    assert all(cam.word(a) == s for a, s, _, g in PATCHES if g == "AF")
    check_sites([(a, 4) for a, *_ in PATCHES] + [(a, 8) for a in HOOKS])
    print("patches: stock words, all modes, power-off restore, conflicts and other modules' sites agree")


def native():
    """Firmware functions, stock and patched."""
    def judge(cam):
        out = SCRATCH + 0x40
        cam.call(0xC0295968, 0, 0, out); j = cam.words(out, 4)
        cam.call(0xC02959A0, 0, 0, out); k = cam.words(out, 3)
        cam.call(0xC02A2348, 0, 0, out); d = cam.words(out, 2)
        cam.call(0xC0295920, 0, 0, out); p = cam.words(out, 6)
        return j, k, p, d, tuple(cam.call(a) for a in (0xC02957F8, 0xC0295828, 0xC0295848))
    stock = Camera(); cam = Camera().boot()
    assert judge(stock) == ((3, 2, 10, 1), (100, 3, 2), (200, 150, 20, 100, 2, 30), (40, 5), (5, 7, 32))
    want = [((3, 2, 16, 3), (100, 5, 2), (200, 150, 40, 100, 2, 30), (40, 6), (8, 12, 48)),
            ((4, 3, 30, 6), (100, 7, 2), (200, 150, 30, 100, 2, 30), (56, 9), (14, 20, 64)),
            ((2, 1, 12, 2), (100, 4, 2), (200, 150, 60, 100, 2, 30), (40, 3), (5, 7, 32))]
    for m in (1, 2, 0): cam.choose("AF-C Mode", m); assert judge(cam) == want[m]

    def settle(c, settled):
        t = SCRATCH + 0x1000; c.cpu.mem_write(t, bytes(0x400))
        c.stub(0xC0360260, lambda *a: 1); c.stub(0xC02A28A8, lambda *a: SCRATCH)
        c.put(t + 0x20, 9000); c.put(t + 0x24, 0); c.put(t + 0x14, 4000); c.put(t + 0x58, 4000)
        c.put(t + 0x50, 3 if settled else 1); c.put(0xC3295D50, 0)
        return c.call(0xC027E380, 0, 0, t), c.cpu.mem_read(t + 6, 1)[0]
    assert settle(stock, 0) == (6, 0) == settle(cam, 0)
    assert settle(stock, 1) == (2, 1) and settle(cam, 1) == (4, 1)

    for sensor in range(0, 14):
        values = []
        for c in (Camera(), Camera().boot()):
            for a in (0xC04367A8, 0xC0437278, 0xC0310800, 0xC02A76F0): c.stub(a, lambda *a: SCRATCH)
            c.stub(0xC0310F38, lambda *a: SCRATCH); c.stub(0xC032C7F0, lambda *a: sensor)
            values.append(c.call(0xC02A7430, 0, SCRATCH))
        assert values[1] == (values[0] + 1) // 2 and values[0] in (100, 141, 200)

    # Face and eye areas survive a short dropout.
    for entry, body in ((0xC02732A8, 0xC02732B0), (0xC0273330, 0xC0273338)):
        c = Camera().boot(); area = SCRATCH + 0x2000; found = [1]
        def original(cpu, at, size, user):      # after the two moved instructions
            sp = cpu.reg_read(UC_ARM_REG_SP); assert cpu.reg_read(UC_ARM_REG_R0) == 0xA and cpu.reg_read(UC_ARM_REG_R0 + 2) == area
            if found[0]:
                for i in range(0x2024 // 4): c.put(area + 4 * i, 0x5000 + i)
            frame, pops = (8, 6) if entry == 0xC02732A8 else (12, 8)
            regs = c.words(sp + frame, pops)
            cpu.reg_write(UC_ARM_REG_SP, sp + frame + 4 * pops); cpu.reg_write(UC_ARM_REG_R0, found[0]); cpu.reg_write(UC_ARM_REG_PC, regs[-1])
            order = (0, 1, 2, 3, 4) if pops == 6 else (0, 1, 2, 3, 4, 6, 7)
            for v, r in zip(regs, order): cpu.reg_write(UC_ARM_REG_R4 + r, v)
        c.cpu.hook_add(UC_HOOK_CODE, original, None, body, body)
        def ask(): c.cpu.mem_write(area, bytes(0x2024)); return c.call(entry, 0xA, 0xB, area)
        found[0] = 0; assert ask() == 0
        found[0] = 1; assert ask() == 1
        found[0] = 0; c.now += 350_000; assert ask() == 1
        live = {i for i in range(0x2024 // 4) if c.word(area + 4 * i) == 0x5000 + i}
        assert live == {0, 1, 2, 3, 4, 0x405, 0x406, 0x407, 0x408, 0x805, 0x806, 0x807, 0x808}
        c.now += 60_000; assert ask() == 0 and ask() == 0
        found[0] = 1; ask(); found[0] = 0; c.now = (c.now + 2**32 - 10) & 0xFFFFFFFF
        c.choose("AF Face/Eye Hold", 0); assert ask() == 0
    print("native: AF constants, settle state, low-light gate and face hold behave as intended")


class Press:
    """Half-pressed AF-C: the camera's own task c0289f08, its picture check, phase
    conversion and drive run for real. Lens, light, kernel and contrast sweeps are
    simulated. Raw phase readings arrive two frames late and belong to whatever the
    areas covered then: the subject only if they were placed on it."""
    TASK, FRAME, OBJ, PD, FAILED, VALUES = 0xC0289F08, 0xC7C00000 + 0x10000, 0xC33D35E8, 0xC320562C, 0xC328FA33, 0xC7C40000
    SELECTED, LATE, D = 0xC3286AD0, 2, 20
    REAL = [(0xC0289B00, 0xC028D200), (0xC0256F00, 0xC0259090), (0xC0277E50, 0xC02780A0), (0xC027F3A8, 0xC0280000), (0xC0282C20, 0xC0285058),
            (0xC0287238, 0xC02873A8), (0xC0287618, 0xC02889B0), (0xC02A2D20, 0xC02A2E00), (0xC02A33F8, 0xC02A3500), (0xC02A3DB8, 0xC02A3F00),
            (0xC02A4080, 0xC02A40D0), (0xC02A4700, 0xC02A4C00), (0xC02A4D10, 0xC02A4D20), (0xC02A4ED0, 0xC02A4F10), (0xC0254150, 0xC0254400),
            (0xC0278C40, 0xC0278C60), (0xC0273800, 0xC0275900), (0xC02734C8, 0xC0273510), (0xC02390B8, 0xC02390C8), (0xC024EC30, 0xC024ED00)]
    COPY = {0xC0015058, 0xC001510C, 0xC0014DAC, 0xC0015808}
    def __init__(self, mode=0, on=1, hooked=True, subject=lambda t: 1300, light=lambda t: 1000, sure=lambda t: 100, area=0, face=None, moving=0,
                 found=True, focus=1, command=4, noise=lambda t: 0, speed=60, back=lambda t: 3000, absolute=1, log=0):
        c = self.c = Camera().boot() if hooked else Camera(); cpu, V, F = c.cpu, self.VALUES, self.FRAME
        if hooked: c.run_task(); c.choose("AF-C Mode", mode); c.choose("AF-C Tuning", on); c.choose("AF-C Log", log)
        self.lens = self.target = 1000; self.ticks = self.sweeps = self.runs = self.drives = self.busy = self.aims = 0
        self.path = []; self.states = []; self.run_at = []; self.drive_at = []; self.saw = []; self.past = []
        self.subject, self.light, self.sure, self.noise, self.found, self.speed = subject, light, sure, noise, found, speed
        self.face, self.back, self.aim = face, back, None
        table = self.table = {}; self.init = True; self.leave = 0; r = lambda i: cpu.reg_read(UC_ARM_REG_R0 + i)
        for o in range(0x2150, 0x2224, 4): c.put(F + o, V + o)
        c.put(F + 0x217C, V + 0x3000); c.put(F + 0x20C8, command); c.put(F + 0x5C, area); c.put(F + 0x20E9, 1); c.put(F + 0x20E0, 100)
        c.put(V + 0x2208, 1000); c.put(V + 0x220C, 60000); c.put(0xC328F9F4, 4000); c.put(V + 0x4000 + 0x1BC, focus); c.put(V + 0x5004, V + 0x6000)
        flags = {}
        def bits(set_): flags[r(0)] = flags.get(r(0), 0) | r(1) if set_ else flags.get(r(0), 0) & r(1)
        table[0xC036D970] = lambda: bits(1); table[0xC036D9F8] = lambda: bits(0); table[0xC036DAA0] = lambda: c.put(r(1) + 8, flags.get(r(0), 0))
        table[0xC036DA30] = self.tick
        def objects(getters):
            for i, g in enumerate(getters):
                ob, vt, fn = V + 0x10000 + 0x1000 * i, V + 0x20000 + 0x1000 * i, V + 0x30000 + 0x4000 * i
                c.put(ob, *[vt] * 0x400); c.put(vt, *[fn + 16 * k for k in range(0x400)]); table[g] = lambda ob=ob: ob; yield fn
        fns = list(objects((0xC02A7670, 0xC029F998, 0xC029E9D0, 0xC02A6108, 0xC029F250, 0xC02A28A8, 0xC02ABE60))); table[fns[0] + 16 * 12] = lambda: 60
        c.cpu.mem_write(V + 0x7000 + 0xFC, b"\1")
        for a, v in ((0xC0326138, V + 0x7000), (0xC0227FD0, V + 0x8000), (0xC0228D78, F), (0xC0203D60, V + 0x4000), (0xC0203B70, V + 0x4000), (0xC03157D8, V + 0x5000),
                     (0xC0360260, absolute), (0xC03600E0, 2 * self.D), (0xC0362EF8, 99), (0xC0362E58, 1), (0xC0360250, 1), (0xC04CBF80, 10), (0xC032C888, 1), (0xC032C820, 120),
                     (0xC035FFC0, 20), (0xC022F550, V + 0x9000), (0xC028D440, V + 0xA000), (0xC0310F38, V + 0xB000), (0xC02540F8, 1), (0xC023A368, 3), (0xC02A34C0, 1),
                     (0xC0289058, self.OBJ), (0xC00CD0B0, moving)): table[a] = lambda v=v: v
        table[0xC035FF60] = lambda: self.lens; table[0xC0360130] = lambda: int(self.lens == self.target); table[0xC0360140] = lambda: int(self.lens != self.target)
        table[0xC023A280] = lambda: 5000 if r(2) else 0; table[0xC0360290] = lambda: r(2); table[0xC0360A20] = lambda: r(3)
        table[0xC0029320] = lambda: self.ticks * 33333 + 5; table[0xC0029560] = lambda: self.ticks * 33
        def drive():
            to = r(0) - (r(0) >> 31 << 32); to = to if absolute else self.lens + to
            assert r(1) == (1 if to < self.lens else 2) or not hooked, (to, self.lens, r(1))
            self.target = to; self.drives += 1; self.drive_at.append(self.ticks)
        table[0xC03601D8] = drive
        def box(at): c.put(at, 0, 0, 15, 15)
        table[0xC0287F10] = lambda: box(r(0)); table[0xC023D1F8] = lambda: box(r(1))
        def see():          # the detector's newest result, three frames old
            b = face and face(max(0, self.ticks - 3)); at = r(0) if not self.init else self.SELECTED
            c.put(at + 0x2024, *((1, 1, 0, 6000, 4000) if b else (0, 0, 0, 6000, 4000)))
            if b: c.put(at + 0x2024 + 0x1014, *b)
        self.see = table[0xC02730D8] = see
        def place(): self.aim = face and face(max(0, self.ticks - 3)); self.aims += 1
        self.place = table[0xC0255308] = place
        def trusted():      # what the camera's own area checks leave behind
            p = self.PD; ok = b"\1" if self.sure(self.ticks) else b"\0"
            for o in (4, 7, 0x7DCD0, 0x7DD0B, 0x74A80, 0x7DCD8): cpu.mem_write(p + o, ok)
        table[0xC0283F00] = trusted; self.fix = {0xC0283A58, 0xC0283BF8, 0xC0284FA8, 0xC0284558, 0xC0284740}
        self.low = STACK
        def block(cpu_, at, size, user):
            if at >= 0xC5000000 and at < 0xC5000000 + len(BLOB): self.low = min(self.low, cpu.reg_read(UC_ARM_REG_SP)); return
            if self.init: return
            if at == 0xC028A6A0 or at == 0xC028A6A8 and not hooked: self.runs += 1; self.run_at.append(self.ticks); see_(); place(); self.aims -= 1
            if at == self.leave: self.leave = 0
            if self.leave: return
            if at == 0xC0256FC8 and r(0) != 0xC3204D30: v = self.sweep(r(0))
            elif at in table: v = table[at]()
            elif at in self.COPY: self.leave = cpu.reg_read(UC_ARM_REG_LR); return
            elif at not in self.fix and any(x <= at < y for x, y in self.REAL): return
            else: v = 0
            cpu.reg_write(UC_ARM_REG_R0, (v or 0) & 0xFFFFFFFF); cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR) & ~1)
        def see_():
            keep = r(0); cpu.reg_write(UC_ARM_REG_R0, self.SELECTED); see(); cpu.reg_write(UC_ARM_REG_R0, keep)
        cpu.hook_add(UC_HOOK_BLOCK, block)
        cpu.hook_del(c.stubs.pop(0xC0029320))
        for f, o in ((0xC0275878, self.PD), (0xC0258BC8, 0xC3204D30), (0xC0259388, 0xC320525C), (0xC0267868, 0xC320500C), (0xC026BBB8, 0xC3204CDC),
                     (0xC026CF80, 0xC3204C94), (0xC02A2920, 0xC3405120), (0xC0273770, 0xC33CE7AC), (0xC02873A8, 0xC33CFD80)): c.call(f, o)
        c.put(0xC3205380, 0xC091C184); see(); place(); self.aims = 0; self.init = False
        p = self.PD; c.put(p + 0x5B14, 1, 1, 1, 0); c.put(p + 0x765A4, 1); c.put(p + 0x765A8, 1, 0, 1, 1); c.put(p + 0x7DB30, 1); c.put(p + 0x74A68, 0, 5)
        c.put(self.OBJ, 1)
    def depth(self, t, aim):
        """What the areas see: the face only while they overlap most of it."""
        b = self.face and self.face(t)
        if not self.face or b and aim and abs(b[0] - aim[0]) < 0.5 * (b[2] - b[0]) and abs(b[1] - aim[1]) < 0.5 * (b[3] - b[1]): return self.subject(t)
        return self.back(t)
    def sweep(self, algorithm):
        if not self.busy: self.sweeps += 1
        self.busy += 1; self.lens = self.target = self.lens + (120 if self.busy <= 10 else -120)
        if self.busy == 20:
            self.busy = 0; self.c.put(algorithm + 0x1C, 0)
            if self.found: self.lens = self.target = self.depth(self.ticks, self.aim)
            self.c.cpu.mem_write(self.FAILED, bytes([not self.found])); self.c.put(0xC328F908, self.lens)
        return 4
    def tick(self):
        c = self.c; self.ticks += 1; t = self.ticks
        d = self.target - self.lens; self.lens += max(-self.speed, min(self.speed, d))
        self.path.append(self.lens); self.states.append(c.word(self.OBJ)); self.past.append((self.lens, self.aim))
        c.cpu.mem_write(self.VALUES + 0x6000, struct.pack("<256H", *[int(self.light(t))] * 256))
        lens, aim = self.past[max(0, len(self.past) - 1 - self.LATE)]; then = max(0, t - self.LATE)
        c.put(self.PD + 0x5B14 + 16, int(self.depth(then, aim)) - lens + self.noise(t) - 0x2A0, 0, self.sure(then))
        if t > self.end: c.cpu.emu_stop()
    def run(self, seconds):
        self.end = seconds * 30; cpu = self.c.cpu; cpu.reg_write(UC_ARM_REG_SP, STACK); cpu.reg_write(UC_ARM_REG_R0, self.OBJ)
        cpu.emu_start(self.TASK, STOP); assert self.ticks > self.end; return self
    def error(self, start, stop=10**9):
        """Mean and worst distance to the subject, in depths of focus."""
        e = [abs(self.subject(i + 1) - x) / self.D for i, x in enumerate(self.path) if start < i < stop]; return sum(e) / len(e), max(e)


busy = lambda t: 1000 if t < 60 or t // 20 % 2 else 600            # people and light move, distance stays
fixed = lambda t: (2000, 1000, 2800, 2000)                         # a face that stays in place
stroll = lambda t: (400 + 12 * t, 1000, 1200 + 12 * t, 2000)       # one that crosses the frame
walk = lambda t: 1300 + 6 * max(0, t - 45)                         # 9 depths of focus per second
def press(mode):
    name = ("Balanced", "Stable", "Tracking")[mode]; D = Press.D; notes = []
    # Nothing changes in distance: the lens must rest after the first run.
    for k in ({}, dict(light=busy), dict(face=fixed, moving=1, area=3), dict(subject=lambda t: 700), dict(noise=lambda t: (t * 7919 % 13) - 6)):
        x = Press(mode, **k).run(8); goal = x.subject(0)
        assert (x.sweeps, x.runs) == (0, 1) and abs(x.lens - goal) <= .7 * D and 6 not in x.states and not [t for t in x.drive_at if t > 45], (k.keys(), x.sweeps, x.runs, x.lens, x.drive_at)
        assert x.c.cpu.mem_read(x.FAILED, 1)[0] == 0 and STACK - x.low < 4096, STACK - x.low
    # The subject walks, straight at the camera or across the frame before a far background.
    for title, k in (("walking", dict()), ("walking across", dict(face=stroll, area=3))):
        x = Press(mode, subject=walk, **k).run(8); mean, worst = x.error(60)
        assert (x.sweeps, x.runs) == (0, 1) and mean < 1.3 and worst < 3 and (not k or x.aims >= 5), (title, x.sweeps, x.runs, mean, worst, x.aims)
        notes.append(f"{title}: {mean:.1f} depths of focus off on average, {worst:.1f} at most")
    # The followed subject jumps: followed at once in every mode is only right when it is still the same face.
    x = Press(mode, face=fixed, area=3, subject=lambda t: 1300 if t < 120 else 1420).run(8); assert not x.sweeps and x.runs == 1 and abs(x.lens - 1420) <= .7 * D, x.lens
    # Someone else for 0.4 s, then someone else for good.
    y = Press(mode, subject=lambda t: 2100 if 120 <= t < 132 else 1300).run(7); away = max(abs(v - 1300) for v in y.path[100:])
    assert not y.sweeps and abs(y.lens - 1300) <= .7 * D and (mode == 2 or away <= .7 * D), (mode, away)
    z = Press(mode, subject=lambda t: 1300 if t < 120 else 2100).run(8); first = [t for t in z.drive_at if t > 120]
    assert not z.sweeps and z.runs == 1 and abs(z.lens - 2100) <= .7 * D, (z.lens, z.runs)
    delay = (first[0] - 120) * 33; assert (400, 1300, 100)[mode] <= delay <= (900, 1900, 500)[mode], delay
    notes.append(f"changes to a new subject after {delay} ms")
    # No phase detection at all.
    dark = Press(mode, found=False, sure=lambda t: 0).run(20).sweeps; assert dark <= (12, 6, 30)[mode], dark
    x = Press(mode, sure=lambda t: 0, light=lambda t: 1000 if t < 90 else 600).run(8); assert x.sweeps <= 2, x.sweeps
    notes.append(f"dark, nothing found: {dark} sweeps in 20 s")
    # A lens that knows only distances.
    x = Press(mode, absolute=0, subject=walk).run(6); mean, worst = x.error(60); assert x.sweeps <= 1 and mean < 2.3 and worst < 4, (x.sweeps, x.runs, mean, worst)
    notes.append(f"lens without positions: {mean:.1f} off on average, {x.sweeps} sweep at the start")
    print(f"press {name}: " + "; ".join(notes))
def press3():
    """Stock for comparison; Tuning off and AF-S equal stock; the log."""
    n = []
    cases = ({}, dict(light=busy), dict(found=False, sure=lambda t: 0), dict(face=fixed, moving=1, area=3), dict(focus=0, command=1), dict(subject=walk), dict(subject=walk, face=stroll, area=3))
    for i, k in enumerate(cases):
        s, x = Press(hooked=False, **k).run(8), Press(on=int(i == 4), **k).run(8)
        assert (s.path, s.states) == (x.path, x.states), k.keys(); n.append((s.sweeps, *s.error(60)))
    x = Press(0, subject=walk).run(6); c = x.c; x.init = True; c.stub(0xC0029320, lambda *a: 1); c.pick("AF-C Log", "Save Now"); c.run_task()
    assert struct.unpack_from("<8I", c.files["\\fpSup\\AFTRACE.LOG"])[1::3] == (0, 0, 0)     # off: nothing is kept
    x = Press(0, subject=walk, log=1).run(6); c = x.c; x.init = True; c.stub(0xC0029320, lambda *a: 1)
    c.pick("AF-C Log", "Save Now"); c.run_task(); log = c.files["\\fpSup\\AFTRACE.LOG"]
    magic, count, size, slots, samples, sample, room, _ = struct.unpack_from("<8I", log)
    assert (magic, size, slots, sample, room) == (0x34544641, 32, 48, 8, 160) and len(log) == 32 + 32 * 48 + 8 * 160 and samples > 60
    kinds = [log[32 + 32 * i + 4] for i in range(count)]; assert kinds[:2] == [0, 1] and kinds.count(0) == 1 and kinds.count(2) >= 3, kinds
    Path(sys.argv[2]).with_name("sample.log").write_bytes(log)
    print("press stock: sweeps in 8 s and mean, worst error: " + "; ".join(f"{t} {a} ({b:.1f}, {w:.1f})" for t, (a, b, w) in zip(("still", "busy picture", "nothing found", "face, moving camera", "AF-S", "walking", "walking across"), n)) + "; Tuning off and AF-S equal stock")


def eye():
    """The camera's frame drawing with a face and an eye, boxes recorded instead of shown."""
    D, S, L, V, P = 0xC343698C, SCRATCH + 0x6000, [SCRATCH + 0x6800, SCRATCH + 0x6A00], 0xC0B8B57C, SCRATCH + 0x6C00
    c = Camera().boot(); drawn = []; lines = {}; still = [0]; cfg = SCRATCH + 0x7000
    c.put(D, L[0], L[1], 0, 0, SCRATCH + 0x7800, 0, S)
    for i, l in enumerate(L):
        c.put(l + 0x10, (640, 1920)[i]); c.put(l + 0x1C, V); c.put(l + 0x40, P + 32 * i)
        c.cpu.mem_write(P + 32 * i, bytes(range(32 * i, 32 * i + 28))); c.cpu.mem_write(P + 32 * i + 0x16, b"\x01")
    pastes = [bytes(c.cpu.mem_read(P + 32 * i, 28)) for i in (0, 1)]
    locks = [0]
    c.stub(0xC0010298, lambda *a: locks.__setitem__(0, locks[0] + 1)); c.stub(0xC00102D0, lambda *a: locks.__setitem__(0, locks[0] - 1))
    c.stub(c.word(V + 12), lambda l, i, r, *a: drawn.append((L.index(l), i, c.words(r, 4))))
    def slot(p):
        b = bytes(c.cpu.mem_read(p, 28)); i = next(i for i in (0, 1) if b[:9] == pastes[i][:9] and b[11:] == pastes[i][11:])
        assert (b[9], b[10]) in ((3, 14), (4, 17)) and p not in (P, P + 32); return i, b[10]
    low = [STACK]
    def draw(p, r, show, *_): low[0] = min(low[0], c.cpu.reg_read(UC_ARM_REG_SP)); assert show == 1; lines[slot(p)] = c.words(r, 4)
    c.stub(0xC02F2A00, draw); c.stub(0xC02F2978, lambda p, *a: lines.pop(slot(p), None) and 0)
    c.stub(0xC0021B20, lambda *a: cfg); c.stub(0xC0021B60, lambda *a: cfg); c.put(cfg + 0x44, 0)
    face, eyes = (2000, 1000, 1200, 1600), ((2300, 1500, 200, 160), (2700, 1500, 200, 160))
    c.put(S + 0xC, *face); c.put(S + 0xC + 0x34, *eyes[0]); c.put(S + 0xC + 0x68, *eyes[1]); c.put(S + 792, 6000, 4000); c.put(S + 0x470, 2)
    def frame_(sel, index=0): 
        drawn.clear(); c.put(S + 4, sel); c.call(0xC02F3760, D, index, S + 0xC + sel * 0x34, S + 792, 0); assert not locks[0]
        return [d[2] for d in drawn]
    box = lambda b, w: tuple((w << 7) // 6000 * v >> 7 for v in b)
    c.choose("Eye Crosshair", 0)
    assert frame_(1) == [box(eyes[0], 640), box(eyes[0], 1920)] and not lines        # off = stock
    c.choose("Eye Crosshair", 1)
    for sel in (1, 2):
        assert frame_(sel) == [box(face, 640), box(face, 1920)] and len(lines) == 4
        for i, w in enumerate((640, 1920)):
            x, y, fw, fh = box(face, w); ex, ey, ew, eh = box(eyes[sel - 1], w)
            hx, hy, hw, ht = lines[i, 17]; vx, vy, vw, vh = lines[i, 14]
            assert ex <= vx <= ex + ew and ey <= hy <= ey + eh and ht == vw == (3 if w >= 0x500 else 2)
            assert x < hx and hx + hw < x + fw and y < vy and vy + vh < y + fh
    assert frame_(0) == [box(face, 640), box(face, 1920)] and not lines             # no eye: ordinary face box
    frame_(1); assert len(lines) == 4; c.stub(0xC02F29F0, lambda *a: 0)
    c.put(L[0] + 0x3C, 0); body = []
    for at, layer in ((0xC02FDC38, 0), (0xC02FDF10, 1)):
        def stop(cpu, a, size, user): body.append(cpu.reg_read(UC_ARM_REG_R0)); cpu.emu_stop()
        h = c.cpu.hook_add(UC_HOOK_CODE, stop, None, at, at); c.cpu.reg_write(UC_ARM_REG_SP, STACK); c.cpu.reg_write(UC_ARM_REG_LR, STOP)
        arg = L[layer] + (0x3C if layer == 0 else 0); c.cpu.reg_write(UC_ARM_REG_R0, arg); c.cpu.emu_start(at - 8, STOP); c.cpu.hook_del(h)
        assert body[-1] == arg and all(k[0] != layer for k in lines)
    assert not lines
    for change, back in (((S + 0x470, 1), 2), ((cfg + 0x44, 1), 0), ((S + 0xC + 0x34, 100), eyes[0][0]), ((S + 0xC + 8, 0), face[2])):
        frame_(1); assert len(lines) == 4; c.put(*change); got = frame_(1); assert not lines and got[0] == box(c.words(S + 0x40, 4), 640); c.put(change[0], back)
    frame_(1); c.choose("Eye Crosshair", 0); frame_(1); assert not lines
    assert [bytes(c.cpu.mem_read(P + 32 * i, 28)) for i in (0, 1)] == pastes
    print(f"eye: face box with crossing lines, ordinary box without an eye, lines always removed; {STACK - low[0]} bytes of stack")


def files():
    path, titles = "\\fpSup\\AF-C.CFG", ("AF-C Mode", "AF-C Tuning", "AF Face/Eye Hold", "Eye Crosshair", "AF-C Log")
    value = lambda c, t: c.call(c.word(c.row(t) + 12), c.word(c.row(t) + 28))
    cam = Camera().boot(); cam.run_task(); assert not cam.files
    usual = [value(cam, t) for t in titles]; assert usual == [0, 1, 1, 1, 0]
    changes = {"AF-C Mode": 2, "AF Face/Eye Hold": 0, "Eye Crosshair": 0, "AF-C Log": 1}
    for t, v in changes.items(): cam.choose(t, v)
    want = [changes.get(t, u) for t, u in zip(titles, usual)]
    assert len(cam.tasks) == 1; cam.run_task(); saved = dict(cam.files); assert list(saved) == [path]
    again = Camera(files=saved).boot(); again.run_task(); assert [value(again, t) for t in titles] == want
    assert again.word(0xC0295978) == 0xE3A03002 and again.word(0xC05AB104) == 0xE35C000A
    good = saved[path]
    for bad in (good[:-1], b"", bytes(24), good[:4] + b"\x07" + good[5:], b"\xff" * 24):
        c = Camera(files={path: bad}).boot(); c.run_task(); assert [value(c, t) for t in titles] == usual
    # A file from before the log setting still counts, and leaves logging off.
    def older(*v):
        w = (U32.unpack_from(good)[0], *v); h = 2166136261
        for x in w: h = (h ^ x) * 16777619 & 0xFFFFFFFF
        return struct.pack("<6I", *w, h)
    c = Camera(files={path: older(1, 0, 1, 0)}).boot(); c.run_task(); assert [value(c, t) for t in titles] == [1, 0, 1, 0, 0]
    late = Camera(files=saved).boot(); late.choose(titles[0], 1); late.run_task(); assert value(late, titles[0]) == 1
    print("files: settings survive, damaged settings are ignored")


if __name__ == "__main__":
    for name in sys.argv[3:] or ("patches", "native", "press0", "press1", "press2", "press3", "eye", "files"):
        {f"press{m}": lambda m=m: press(m) for m in range(3)}.get(name, globals().get(name))()
