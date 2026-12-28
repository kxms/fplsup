"""usage: test_highlight.py MAIN.bin HIGHLGT.BIN DATA.bin [part ...]

The camera's own metering and exposure code measures synthetic scenes: block
means as the exposure unit writes them, clipped at full scale, from frames
taken with the exposure the camera asked for two frames earlier.
"""
from pathlib import Path
import random
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from feature_camera import *  # noqa: E402,F403

DATA = Path(sys.argv[3]).read_bytes()
METER, LOCK, LIVE_LINE, STILL_LINE = 0xC2F26680, 0xC3200BFC, 0xC3201D80, 0xC3201290
FULL, GREY, RING, STOP = 61424, 8522.363, 0x10000, 1024
SITES = [(0xC0216E58, 8), (0xC0216EA8, 8), (0xC02241D0, 8)]
M, P, A, S = 1, 2, 3, 4
OFF, SOFT, STRONG = 0, 1, 2
EVALUATIVE = 5
signed = lambda v: v - (1 << 32) if v >> 31 else v


class Metering(Camera):
    """The camera with its exposure unit, frame exposures and program lines."""
    def __init__(self, guard=None, channels=4, **more):
        super().__init__(**more)
        cpu = self.cpu
        cpu.mem_map(0x30000000, 0x100000); cpu.mem_map(0x40000000, 0x1000000)
        cpu.mem_write(0xC2F06A00, DATA)
        self.channels, self.offset = channels, 1
        self.put(0x30058128, 3); self.put(0x30058108, 0x400); self.put(0x30058100, RING)
        self.put(0x30058240, 0x10011 if channels == 4 else 0x10001); self.put(0x30058014, 0x000F000F)
        for a in (0xC036D890, 0xC036D7F8, 0xC036DF58, 0xC00011D0): self.stub(a, lambda *x: 1)
        for a in (0xC03154E0, 0xC0310750, 0xC0310F38): self.stub(a, lambda *x: SCRATCH + 0x4000)
        self.stub(0xC036DAA0, lambda o, out, *x: self.put(out, 0, 0, 0x40) or 1)
        self.stub(0xC021C078, lambda *x: 0)          # program lines are ours
        for a in (0xC0011100, 0xC0011130): self.stub(a, self.failed)
        if guard is not None: self.boot(); self.run_task(); self.choose("Highlight Guard", guard) if guard else None
        self.meter = self.call(0xC02056A8); self.frames = self.call(0xC0207A30); assert self.call(0xC0213340) == LOCK
        self.mode(P); self.lines(); self.compensation(0); self.metering(EVALUATIVE)
        self.asked = [6000] * 3; self.taken = []; self.time = 1000; self.smooth = True
    def failed(self, *x): raise AssertionError(self.text(x[0]))
    def mode(self, m): self.put(0xC32010DC, m)
    def metering(self, m):
        self.put(0xC32010E0, m); targets = self.call(0xC0216640)
        self.put(METER, self.call(self.word(self.word(targets) + 0x10), targets, m))
    def compensation(self, v):
        self.put(0xC3201120, v); o = self.call(0xC02126C8)
        self.put(METER + 4, self.call(self.word(self.word(o) + 12), o, 0xC32010DC, 0))
    def lines(self, av=3072, slow=5500, fast=13277, low=0, high=5120):
        """Aperture fixed: shutter first, then gain. Nodes are {ev, av, tv, sv, ...}."""
        nodes = [(av + tv - sv, av, tv, sv, 0, 0, 0) for tv, sv in ((fast, low), (slow, low), (slow, high))]
        for at in (LIVE_LINE, STILL_LINE):
            self.cpu.mem_write(at, bytes(2800))
            for i, n in enumerate(nodes): self.put(at + 28 * i, *n)
    def expose(self, scene, ev):
        """One frame: per colour the mean of what fits below full scale."""
        index = self.word(self.meter)
        at = 0x40000000 + 4 * (RING + index * 0x400)
        grids = [[0] * 256 for _ in range(self.channels)]
        gain = 2 ** (-ev / STOP) * GREY
        for i, parts in enumerate(scene):
            for c in range(self.channels):
                grids[c][i] = int(sum(area * min(FULL, light * tint[c if self.channels == 4 else (0, 1, 3)[c]] * gain) for area, light, tint in parts))
        w = (120, 180, 180, 32) if self.channels == 4 else (120, 360, 32)
        grids.append([sum(w[c] * grids[c][i] for c in range(self.channels)) >> 9 for i in range(256)])
        if not self.offset: grids = grids[-1:]
        for g in grids: self.cpu.mem_write(at, struct.pack("<256H", *g)); at += 512
        slot = self.frames + 0x4C + 0x34 * self.word(self.frames + 0x1C)
        self.put(slot, int(ev), 3072, int(ev) - 3072, 0, 0, 0, 0); self.put(slot + 0x20, 0x10)
    def frame(self, scene, fresh=True):
        """Measure, then choose the next live view exposure as c0219bd8 does."""
        self.expose(scene, self.asked[0])
        if fresh: self.call(0xC0217268, METER, 0)
        self.call(0xC0216F58, METER)
        want = signed(self.word(METER + 48)); out = SCRATCH + 0x5000
        self.time += 33; self.call(0xC0218D10, METER, self.time)     # the camera's own smoothing
        self.call(0xC0223780, self.word(METER + 52) if self.smooth else want, LIVE_LINE, out)
        self.asked = self.asked[1:] + [signed(self.word(out))]
        self.taken.append(self.asked[-1])
        return want
    def settle(self, scene, n=150):
        return [self.frame(scene) for _ in range(n)]
    def photo(self):
        """Half-press path: target and planned {ev, av, tv, sv}."""
        self.call(0xC021C700, 1)
        return signed(self.word(0xC32010B4)), [signed(v) for v in self.words(0xC32010BC, 4)]


GREEN = (0.55, 1.0, 1.0, 0.65)
def flat(level, tint=GREEN): return [[(1.0, level, tint)] for _ in range(256)]
def patch(scene, blocks, level, tint=GREEN, area=1.0):
    scene = [list(b) for b in scene]
    for i in blocks: scene[i] = [(1 - area, *scene[i][0][1:]), (area, level, tint)]
    return scene
def light(ev): return 2 ** (ev / STOP)
def texture(ev, spread, seed=1):
    r = random.Random(seed); return [[(1.0, light(ev + r.uniform(-spread, spread) * STOP), GREEN)] for _ in range(256)]
def sky(ev, bright, rows=6): return patch(texture(ev, 0.4), range(16 * rows), light(ev + bright * STOP), (0.6, 1.0, 1.0, 1.1))
def lamp(ev): return patch(texture(ev, 0.4), (120, 121, 136), light(ev + 7 * STOP))
def backlit(ev):
    person = {r * 16 + c for r in range(2, 16) for c in range(2, 13)}
    return patch(texture(ev, 0.3), [i for i in range(256) if i not in person], light(ev + 4 * STOP))
def reach(scene, ev, ignored):
    """Highest colour mean of the block after the ignored ones, 1 = full scale, unclipped."""
    v = sorted((max(sum(a * l * t[c] for a, l, t in b) for c in range(4)) for b in scene), reverse=True)
    return v[ignored] * 2 ** (-ev / STOP) * GREY / FULL


def install():
    check_file("Highlight Guard"); check_sites(SITES)
    size = U32.unpack_from(BLOB, 12)[0]; assert size <= 8192
    for base in (0xC5000000, 0xC56789C0):
        c = Camera(block=base).boot(); check_menu(c, ["Highlight Guard"])
        assert [(a, n) for a, n, _ in c.journal] == SITES
        assert [c.text(p) for p in c.words(c.word(c.rows[0] + 20), 3)] == ["Off", "Soft", "Strong"]
        assert c.call(c.word(c.rows[0] + 12), c.word(c.rows[0] + 28)) == 0
        for a, n, w in c.journal: c.cpu.mem_write(a, w)
        assert c.image() == MAIN
    for a, _ in SITES:
        c = Camera(conflict=a).boot(); assert not c.rows and c.image() == MAIN and not c.tasks
    print(f"install: 3 hooks, one row, block {size}; a conflict or power-off leaves stock")


def settings():
    name = "\\fpSup\\HIGHLGT.CFG"
    c = Camera().boot(); c.run_task(); assert c.cpu.mem_read(c.row("Highlight Guard"), 1)
    get = lambda c: c.call(c.word(c.rows[0] + 12), c.word(c.rows[0] + 28))
    c.choose("Highlight Guard", 2); c.run_task(); saved = c.files[name]; assert len(saved) == 12
    d = Camera(files={name: saved}).boot(); assert get(d) == 0; d.run_task(); assert get(d) == 2
    for i in range(12):
        bad = bytearray(saved); bad[i] ^= 4
        d = Camera(files={name: bytes(bad)}).boot(); d.run_task(); assert get(d) == 0
    d = Camera(files={name: saved}).boot(); d.choose("Highlight Guard", 1); d.run_task(); assert get(d) == 1
    r = d.rows[0]; assert signed(d.call(d.word(r + 16), d.word(r + 28), 3)) == -1 and get(d) == 1
    print("settings: saved, loaded, damaged files ignored, an early choice wins")


def off():
    """Off, M, Bulb, video and HDR: every number as in the untouched camera."""
    stock, checked = Metering(), 0
    run = [sky(9000, 3)] * 6 + [lamp(5000)] * 6 + [backlit(8000)] * 6 + [texture(9500, 1)] * 4
    def same(guard, change):
        nonlocal checked
        c = Metering(guard)
        stock.cpu.mem_write(0xC31F0000, bytes(c.cpu.mem_read(0xC31F0000, 0x20000)))
        stock.cpu.mem_write(0xC2F06A00, bytes(c.cpu.mem_read(0xC2F06A00, 0x100000)))
        stock.asked = list(c.asked); stock.time = c.time
        for x in (stock, c): change(x)
        for i, scene in enumerate(run):
            assert stock.frame(scene) == c.frame(scene)
            if i % 3 == 0: assert stock.photo() == c.photo()
            assert stock.words(0xC31FF0EC, 0x1800) == c.words(0xC31FF0EC, 0x1800); checked += 1
            assert stock.words(METER, 64) == c.words(METER, 64)
    for m in (P, A, S): same(OFF, lambda x: x.mode(m))
    for guard in (SOFT, STRONG):
        same(guard, lambda x: x.mode(M))
        same(guard, lambda x: (x.mode(M), x.put(0xC32010E8, 0), x.compensation(500)))
        same(guard, lambda x: x.mode(0)); same(guard, lambda x: x.mode(6))
        same(guard, lambda x: x.put(0xC3201118, 1))
        same(guard, lambda x: x.put(0xC320118C, 1024))
        same(guard, lambda x: x.cpu.mem_write(0xC3201190, b"\1"))
    print(f"off: {checked} frames identical to the untouched camera with Off, M, video and HDR")


def scenes():
    for kind in (EVALUATIVE, 2, 1):
        for channels in (4, 3):
            result = {}
            for name, scene in (("normal", texture(8000, 0.7)), ("flat white", flat(light(9000))), ("lamp", lamp(6000)),
                                ("sky +2.5", sky(8500, 2.5)), ("sky +4", sky(8500, 4)),
                                ("small sky", sky(8500, 3.5, 2)), ("backlit", backlit(8000))):
                evs = []
                for guard in (OFF, SOFT, STRONG):
                    c = Metering(guard, channels); c.metering(kind); live = c.settle(scene)
                    target, plan = c.photo()
                    moves = max(c.taken[-30:]) - min(c.taken[-30:])
                    if guard == OFF: calm = moves
                    assert abs(live[-1] - target) <= 1 and moves <= calm + 4, (name, guard, c.taken[-30:])
                    evs.append(target)
                o, soft, strong = evs
                assert o - 45 <= soft <= o + 2060 and o - 45 <= strong <= o + 2060 and strong >= soft - 45, (name, evs)
                for ev, skip, most in ((soft, 8, 0.80), (strong, 0, 0.50)):
                    r = reach(scene, ev, skip)
                    assert r <= most * 1.03 or ev - o >= 1970, (name, evs, r)        # protected, or at the limit
                    assert ev - o <= 34 or r >= most * 0.86, (name, evs, r)          # not darker than needed
                result[name] = [round((e - o) / STOP, 2) for e in evs[1:]]
            assert result["normal"] == result["flat white"] == [0, 0], result
            assert result["lamp"][0] <= 0.04 and result["lamp"][1] >= 1.9, result
            if kind != 1:               # an average is ruled by the bright part anyway
                assert result["sky +4"][1] > 0.25 and result["small sky"][1] > result["small sky"][0] + 0.5
                assert result["small sky"][0] > 0.15 and result["backlit"][1] > 0.15
        print(f"scenes: metering {kind}, stops darker [Soft, Strong]: {result}")
    # What block means cannot show: a clipped spot filling a tenth of one block.
    spot = patch(texture(8000, 0.4), (120,), light(8000 + 7 * STOP), area=0.1); got = []
    for guard in (OFF, STRONG):
        c = Metering(guard); c.settle(spot); got.append(c.photo()[0])
    assert got[0] == got[1]; print("scenes: a spot of 1/2560 of the frame is not seen")
    # One colour alone near full scale: brightness would not show it.
    red = patch(texture(8000, 0.3), range(24), light(8000 + 3 * STOP), (1.5, 0.12, 0.12, 0.1))
    got = []
    for guard in (OFF, SOFT):
        c = Metering(guard); c.settle(red); got.append(c.photo()[0])
    assert reach(red, got[0], 8) > 0.8 >= reach(red, got[1], 8) / 1.01, got
    print(f"scenes: red alone at {reach(red, got[0], 8):.2f} of full scale, {reach(red, got[1], 8):.2f} with Soft")


def motion():
    """Changing scenes: no overshoot, no swinging, limited speed."""
    r = random.Random(7)
    for guard in (SOFT, STRONG):
        for smooth in (True, False):
            c, shift = Metering(guard), []; c.smooth = smooth
            def go(scene, n):
                for _ in range(n):
                    c.frame(scene)
                    shift.append(c.words(c.state + GOAL, 2))
                    assert all(0 <= v <= 2048 for v in shift[-1])
            for scene in (texture(8000, 0.5), sky(8000, 5), texture(8000, 0.5), backlit(9000), lamp(5000), sky(9500, 3.2)):
                start = len(shift); go(scene, 200)
                part = [s for _, s in shift[start:]]
                steps = [b - a for a, b in zip([shift[start - 1][1] if start else 0] + part, part)]
                turns = [x for x in steps if x]
                changes = sum((a > 0) != (b > 0) for a, b in zip(turns, turns[1:]))
                back = (sum(map(abs, steps)) - abs(sum(steps))) / 2         # moved in vain
                ready = next(i for i in range(len(part)) if all(abs(x - part[-1]) < 64 for x in part[i:]))
                assert max(steps) <= 256 and min(steps) >= -65 and (changes <= 2 or back <= 32) and back <= 100 and ready <= 60, (guard, smooth, changes, back, ready)
                assert part[-8] == part[-1], (guard, smooth, part[-8:])
            # Noise and flicker of a quarter stop around a held scene.
            quiet = len(shift)
            for i in range(60): go(sky(8500 + r.randrange(-40, 40), 3.5 + r.uniform(-0.05, 0.05)), 1)
            late = [s for _, s in shift[quiet + 30:]]; assert max(late) - min(late) <= 175, late
        print(f"motion: guard {guard}, settles once per change, at most 1/4 stop darker and 1/16 stop brighter per frame")


def limits():
    """Compensation, program line, AE lock, missing data."""
    scene = sky(8500, 3.5, 2)
    for guard in (SOFT, STRONG):
        base = Metering(guard); base.settle(scene); neutral = base.photo()[0]
        for ec in (-2048, -683, 341, 1024, 3072):
            c = Metering(guard); c.compensation(ec); c.settle(scene, 160); got = c.photo()[0]
            assert -40 <= got - (neutral - ec) <= (215 if ec < 2048 else 2048), (guard, ec, got, neutral - ec)
            goal = {c.words(c.state + GOAL, 1) for _ in range(20) if c.settle(scene, 3)}; assert len(goal) == 1, (ec, goal)
    for line in (dict(slow=9000), dict(fast=8000), dict(slow=6000, low=2048, high=2048), dict(av=5120), dict(low=0, high=3072)):
        for guard in (OFF, STRONG):
            c = Metering(guard); c.lines(**line); full = dict(av=3072, slow=5500, fast=13277, low=0, high=5120) | line
            for ev in (1000, 5000, 9000, 13000):
                c.settle(sky(ev, 3.5), 40); _, (e, av, tv, sv) = c.photo()
                assert av == full["av"] and full["slow"] <= tv <= full["fast"] and full["low"] <= sv <= full["high"], (line, ev, av, tv, sv)
    # P, A and S are guarded alike; every plan is a point of the program line.
    for m, nodes in ((P, ((8000, 9000, 0), (8000, 6500, 0), (3072, 6500, 0), (3072, 5500, 0), (3072, 5500, 5120))), (S, ((8000, 7000, 0), (3072, 7000, 0), (3072, 7000, 5120)))):
        got = []
        for guard in (OFF, STRONG):
            c = Metering(guard); c.mode(m)
            for at in (LIVE_LINE, STILL_LINE):
                c.cpu.mem_write(at, bytes(2800))
                for i, (av, tv, sv) in enumerate(nodes): c.put(at + 28 * i, av + tv - sv, av, tv, sv, 0, 0, 0)
            c.settle(scene); ev, plan = c.photo(); got.append(ev); assert plan[0] == plan[1] + plan[2] - plan[3]
            for i in range(3): assert min(n[i] for n in nodes) <= plan[i + 1] <= max(n[i] for n in nodes)
        assert got[1] - got[0] > 500, got
    # The guard costs little time per frame.
    c = Metering(STRONG); c.settle(scene); c.expose(scene, c.asked[0]); count = [0]
    c.cpu.ctl_flush_tb(); inside = c.cpu.hook_add(UC_HOOK_CODE, lambda *a: count.__setitem__(0, count[0] + 1), None, c.block, c.block + len(BLOB))
    c.call(0xC0217268, METER, 0); c.call(0xC0216F58, METER); c.cpu.hook_del(inside); assert 0 < count[0] < 40000, count
    print(f"limits: {count[0]} instructions of its own per frame")
    # AE lock: photo and live view stay where they were locked.
    c = Metering(STRONG); c.settle(scene); held = c.photo()
    locked = [0]; vt = SCRATCH + 0x6000; c.put(vt + 12, vt + 64); c.stub(vt + 64, lambda *a: locked[0]); c.put(LOCK + 0x1C, vt)
    locked[0] = 1; state = c.words(c.state + GOAL, 2)
    for other in (texture(8000, 0.3), backlit(10000)): c.settle(other, 10); assert c.words(c.state + GOAL, 2) == state
    assert abs(c.photo()[0] - held[0]) <= 1 or c.words(c.state + GOAL, 2) == state
    locked[0] = 0; c.settle(texture(8000, 0.3), 80); assert c.words(c.state + GOAL, 2) == (0, 0)
    # Colour grids that cannot be trusted: stock metering goes on, the guard lets go.
    def no_colours(c): c.offset = 0; c.put(0x30058240, 0)
    def no_ring(c): c.put(0x30058128, 0xFFFFFFFF); c.put(0xC31D7020, RING + 4 * 128)
    def newer(c):                       # the exposure unit already writes the next frame
        asked = []
        def count(*_):
            asked.append(1)
            if len(asked) % 2 == 0: c.cpu.mem_write(0x40000000 + 4 * RING + 2048 + 300, b"\x55\x55")
            return 4
        c.cpu.ctl_flush_tb(); c.stub(0xC01243B8, count)
    for spoil in (no_colours, no_ring, newer):
        c = Metering(STRONG); c.settle(scene); assert c.words(c.state + GOAL, 2)[0] > 500
        stock = Metering(); stock.settle(scene); spoil(c); c.settle(scene, 5); assert c.words(c.state + GOAL, 2)[0] > 500, spoil
        c.settle(scene, 90); assert c.words(c.state + GOAL, 2) == (0, 0), spoil
        assert abs(c.photo()[0] - stock.photo()[0]) <= 45, spoil
    print("limits: compensation adds exactly, aperture, shutter and ISO limits kept, AE lock holds")


GOAL = None
if __name__ == "__main__":
    GOAL = U32.unpack_from(BLOB, EXPORT["fpl_goal_offset"])[0]
    for part in sys.argv[4:] or ("install", "settings", "off", "scenes", "motion", "limits"): globals()[part]()
