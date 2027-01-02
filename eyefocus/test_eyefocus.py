"""usage: test_eyefocus.py MAIN.bin EYE.BIN"""
from pathlib import Path
import random
import sys
from unicorn import UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_PC

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from focus_camera import *  # noqa: E402,F403

TITLES = ["Eye Crosshair", "Choose Among Faces", "Eye Confirm", "Eye Confirm Zone", "Enlarge on Eye", "Enlarged View Follows"]
LENS, FRAME_COPY, FRAME = 0xC04A2D80, 0xC3434B90, 0xC343698C
GREEN, BLACK, WHITE, GRAY = 0xF2F5, 0xF002, 0xFFFD, 0xF9A8
HOOKS = [0xC039B818, 0xC02F3760, 0xC02FDC30, 0xC02FDF08, 0xC04815E8, 0xC0481D20, 0xC04A2D80, 0xC05A6EE0, 0xC05A6F48]
FACE, EYE = (4000, 1000, 900, 1200), (4300, 1400, 180, 120)      # in a frame of 6000 x 4000
ex, ey = 4390 * W // 6000, 1460 * H // 4000


class Eyes(FocusCamera):
    things = (lambda r: [[r.randrange(20, 200) for _ in range(211)] for _ in range(199)])(random.Random(8))
    def __init__(self, **more):
        super().__init__(**more)
        self.leaves = []; self.stub(0xC0511128, lambda *a: 0x66); self.stub(0xC0511180, lambda o, clock, ms, *a: self.leaves.append((o, clock, ms)) or 1)
        self.colors = []; self.stub(0xC02F35D8, lambda o, state, copy, *a: self.colors.append(state) or (o, copy) == (FRAME, FRAME_COPY) or self.failed(0))
        self.put(FRAME + 0x18, STATUS + 0x740); self.put(FRAME_COPY + 0x470, 0)
        self.stub(0xC0370F10, lambda *a: SYSTEM); self.put(SYSTEM, SYSTEM + 0x40); self.put(SYSTEM + 0x40 + 0x78, SYSTEM + 0x100); self.stub(SYSTEM + 0x100, self.apply)
        self.enlarge = 0; self.stub(0xC0057C78, lambda *a: self.enlarge); self.stub(0xC0057C40, self.set_enlarge)
    def set_enlarge(self, o, value, more, *a): assert (o, more) == (FACE_OBJECT, 0); self.enlarge = value
    def live(self, count, shift, **more):
        for _ in range(count): self.readings(shift, **more); shot = self.show()
        return shot


    # ---- the enlarged view: a scene, the camera's own magnifier (c04a2d80), its picture ----
    def magnify(self, x, y, zoom=1, late=3):
        """Enlarged 4 or 8 times around a place of 1024 x 682, as c04a2228 does it."""
        self.put(OBJECT, *[0] * 40); self.put(OBJECT + 0x18, zoom); self.put(OBJECT + 0x50, x, y); self.put(OBJECT + 0x5C, 1)
        self.call(LENS, OBJECT); self.call(LENS_SHOW, OBJECT); self.late, self.shown = late, []; self.scened = None; return self
    late = 3                            # turns until the picture shows the window's new place
    work = 25_000                       # us a turn takes besides its sleep
    def watch(self, count, dx=0, dy=0, soft=1):
        """So many turns with a picture that goes where the window goes, a little later."""
        for i in range(count):
            self.shown = getattr(self, "shown", []) + [self.applied]; old = self.shown[max(-1 - self.late, -len(self.shown))]
            if (old, dx, dy, soft) != getattr(self, "scened", None): self.scene(dx, dy, soft, old); self.scened = old, dx, dy, soft
            self.show(); self.now += self.work
        return self.last
    applied = None
    def apply(self, system, percent, *_):
        """The live view task: only when it is told does the picture show another part."""
        if percent == 100: return 1             # only set up again, see below
        assert (system, percent) == (SYSTEM, {1: 400, 2: 800}[self.word(OBJECT + 0x18)]); self.applied = tuple(self.window()); return 1
    def window(self): return self.words(SETTINGS_BLOCK + 0x5A4, 4)
    def scene(self, dx=0, dy=0, soft=1, window=None):
        """What the window shows of a scene that has moved: large shapes, and edges that are `soft` pixels wide (twice as wide enlarged 8 times)."""
        x0, y0, w, h = window or self.window(); out = bytearray(); r = Eyes.things; many = WIDE / w; soft = soft * 256 / w; edge = []
        for x in range(WIDE):
            at = (x0 * many + x - dx * many) / (7 * many); way = (at + .5) % 1 - .5; part = min(max(way * 7 * many / soft, -.5), .5); edge.append(int(20 + 40 * (part if round(at) % 2 else -part)))
        for by in range(HIGH // 8):
            v = (y0 + by * 8 * h / HIGH - dy) / 18 + 199; m = v % 1; a, b = r[int(v) % 199], r[(int(v) + 1) % 199]; row = bytearray(2 * WIDE); light = []
            for bx in range(WIDE // 4):
                u = (x0 + bx * 4 * w / WIDE - dx) / 18 + 211; n = u % 1; p = int(u) % 211; o = p + 1 if p < 210 else 0
                light += [int((a[p] * (1 - n) + a[o] * n) * (1 - m) + (b[p] * (1 - n) + b[o] * n) * m)] * 4
            row[0::2] = bytes(map(int.__add__, light, edge)); out += bytes(row) * 8
        self.put(LIVE, WIDE, HIGH, 0, 0, WIDE, HIGH, 0, PIXELS, 0, 0); self.cpu.mem_write(PIXELS, bytes(out)); return self


OBJECT = 0xC700C000
LENS_SHOW, SYSTEM = 0xC04A3128, 0xC700C400


def box(shot):
    on = [i for i, v in enumerate(shot) if v and v != 0xFABC]
    if not on: return None
    xs = [i % W for i in on]
    return min(xs), on[0] // W, max(xs) + 1, on[-1] // W + 1


def ready(face=True, **more):
    cam = Eyes(**more).boot(); cam.step(); cam.picture(lambda x, y: (x * 7 ^ y * 5) & 255)
    if face: cam.face(*FACE, eye=EYE)
    return cam


check_file("Eye Focus")
cam = ready(False); check_menu(cam, TITLES); assert [cam.value(t) for t in TITLES] == ["On", "On", "On", "Normal", "Off", "On"]
now = cam.image()[:0x2F06A00]; assert [0xC0000000 + i for i in range(0, 0x2F06A00, 4) if now[i:i + 4] != MAIN[i:i + 4]] == sorted([UNLOCK] + FACE_HOOKS + [a + i for a in HOOKS for i in (0, 4)]), "firmware code changed"
assert not any(cam.live(6, 0)) and cam.word(LAYERS + 0x48 + 8) == 1, "no face: nothing to draw, no place taken"
print("six rows, the words changed that are said, nothing on the screen without a face")

only = lambda x, y: 0 if x == 5 and 10 <= y <= 12 else 600        # only the eye's place is sharp
cam = ready(); cam.set_icon(); shot = cam.live(14, only, noise=0); b = box(shot)
assert GREEN in shot and BLACK in shot and b[0] <= ex <= b[2] and b[1] <= ey <= b[3] and b[2] - b[0] < 60 and shot[30 * W + 930] == 0xFABC, b
assert not cam.live(16, lambda x, y: 600 if x == 5 and 10 <= y <= 12 else 0).count(GREEN), "the eye is not sharp, only the rest"
cam.live(14, only, noise=0); cam.face(); assert GREEN not in cam.live(30, only, noise=0), "stays without a face"
cam.face(*FACE, eye=EYE); cam.live(14, only, noise=0); cam.choose("Eye Confirm", 0); assert GREEN not in cam.live(12, only, noise=0) and cam.word(LAYERS + 0x48 + 8) == 2 - 1
cam = ready(); cam.face(4000, 1000, 900, 1200); assert GREEN in cam.live(14, lambda x, y: 0 if 4 <= x <= 6 and 9 <= y <= 15 else 600, noise=0), "a face without an eye"
for title, limit in (("Exact", 8), ("Normal", 16), ("Wide", 32)):
    for d in (0, 16, 32, 64): cam = ready(); cam.pick("Eye Confirm Zone", title); assert (GREEN in cam.live(14, d, noise=0)) == (d <= limit), (title, d)
cam = ready(); r = random.Random(5)
for _ in range(400):
    cam.put(RAW, *[cell(r.choice((-1, 1)) * r.randint(0, 2400), sure=r.random() < .35) for _ in range(ROWS * COLUMNS)]); assert GREEN not in cam.show(), "stray readings"
print("green corners around the sharp eye only, in three zones, never by stray readings")

cam = ready(); assert WHITE in cam.live(3, 600, noise=0) and GREEN not in cam.last; b = box(cam.last); assert b[0] <= ex <= b[2] and b[1] <= ey <= b[3]
cam.put(FACE_FRAMES, 1); assert not any(cam.live(9, 600, noise=0)), "the camera shows its own frame"
assert not cam.colors; cam.live(14, 0, noise=0); assert not any(cam.last) and cam.colors == [1] and cam.word(FRAME_COPY + 0x470) == 1, "the camera's own frame turns green, nothing beside it"
cam.put(FRAME_COPY + 0x470, 0); cam.live(2, 0, noise=0); assert cam.colors == [1, 1], "autofocus has written there"
cam.live(20, 600, noise=0); assert cam.colors == [1, 1, 0] and cam.word(FRAME_COPY + 0x470) == 0
cam.live(14, 0, noise=0); cam.focus(1); cam.put(FRAME_COPY + 0x470, 2); cam.step(3); assert cam.colors[-2:] == [1, 0]; n = len(cam.colors); cam.put(FRAME_COPY + 0x470, 1); cam.step(3); assert len(cam.colors) == n and cam.word(FRAME_COPY + 0x470) == 1, "the color of autofocus is its own"
cam.focus(2); cam.put(FACE_FRAMES, 0); cam.put(FRAME_COPY + 0x470, 0); cam.live(14, 0, noise=0); assert GREEN in cam.last and WHITE not in cam.last
far = (1000, 2500, 180, 120); cam.face(700, 2100, 900, 1200, eye=far); shot = cam.live(1, 600, noise=0); assert GREEN not in shot, "green stays where the eye was"
b = box(cam.live(14, 0, noise=0)); fx, fy = 1090 * W // 6000, 2560 * H // 4000; assert b[0] <= fx <= b[2] and b[1] <= fy <= b[3], (b, fx, fy)
for i in range(12):         # slowly to the right: the corners go along
    cam.face(700 + 60 * i, 2100, 900, 1200, eye=(1000 + 60 * i, *far[1:])); b = box(cam.live(2, 0, noise=0)); fx = (1090 + 60 * i) * W // 6000; assert b[0] <= fx <= b[2] and GREEN in cam.last, (i, b, fx)
cam.put(FACES_STATE, 2); assert not any(cam.live(30, 0, noise=0)), "a face from before the detector ended"
cam = ready(); cam.put(STATUS + 0x714, 6000, 3375); b = box(cam.live(3, 600, noise=0)); assert b[1] <= (1460 + 312) * H // 4000 <= b[3], "a live picture of 16:9"
print("the detected eye is shown, the camera's frame turns green, the corners go where it goes, and nothing stays when detection ends")

cam = ready(); cam.put(FACE_FRAMES, 1); cam.live(6, 600, noise=0); cam.zoom(ex, ey); cam.put(FACES_STATE, 3); cam.face(); cam.picture(lambda x, y: 60 + x // 12)
assert not any(cam.live(40, 0, noise=0)), "the readings say sharp, whatever is in the enlarged view"; cam.zoom(); assert not any(cam.live(4, 600, noise=0))
cam = ready(False); cam.live(4, 600); cam.zoom(ex, ey); assert not any(cam.live(30, 0, noise=0)), "enlarged without a face"
print("enlarged: readings that say the same all the time do not count")

# --- the enlarged view follows the eye, and the picture itself says when it is sharp ---
def enlarged(zoom=1, at=(700, 260), late=3, **more):
    cam = ready(); cam.face(at[0] * 6000 // 1024 - 400, at[1] * 4000 // 682 - 500, 900, 1200, eye=(at[0] * 6000 // 1024 - 90, at[1] * 4000 // 682 - 60, 180, 120)); cam.live(4, 600)
    cam.phase = False; cam.put(FACES_STATE, 3); cam.face(); cam.magnify(*at, zoom, late); cam.watch(14, **more); return cam
def middle_of(cam): x, y, w, h = cam.window(); return x + w / 2, y + h / 2
for zoom, wide, late in ((1, 256, 3), (1, 256, 0), (1, 256, 12), (2, 128, 3), (2, 128, 9)):
    cam = enlarged(zoom, late=late); assert cam.window()[2] == wide and abs(middle_of(cam)[0] - 700) < 2; dx = dy = 0; n = len(cam.woken); most = 0
    for i in range(14):                 # the eye goes to the left and down, then stays
        if i < 8: dx -= wide // 11; dy += wide // 24
        cam.watch(6 + late, dx, dy); most = min(most, middle_of(cam)[0] - 700 - dx)
    now = middle_of(cam); assert abs(now[0] - 700 - dx) <= wide / 13 and abs(now[1] - 260 - dy) <= wide / 13, (zoom, late, now, dx, dy); assert 3 <= len(cam.woken) - n <= 20
    assert most > -wide / 10, ("too far", zoom, late, most)
    n = len(cam.woken); cam.watch(20, dx + wide // 90, dy); assert len(cam.woken) == n, "a small move is left alone"
    saved = middle_of(cam); s, Eyes.things = Eyes.things, [l[::-1] for l in Eyes.things[::-1]]; cam.watch(10, dx, dy + 1); assert middle_of(cam) == saved, "something else is in the picture"
    Eyes.things = s; cam.watch(30, dx - wide // 6, dy); assert abs(middle_of(cam)[0] - 700 - dx + wide // 6) <= wide / 13, "it is found again"
cam = enlarged(); cam.choose("Enlarged View Follows", 0); n = middle_of(cam); cam.watch(12, -60); assert middle_of(cam) == n
cam = enlarged(at=(1000, 660)); x, y, w, h = cam.window(); assert (x + w, y + h) == (1024, 682); n = len(cam.woken); cam.watch(20); assert len(cam.woken) == n, "at the edge it keeps still"
cam.watch(30, -100, -60); assert abs(middle_of(cam)[0] - 900) <= 20 and abs(middle_of(cam)[1] - 600) <= 20, middle_of(cam)
cam = ready(False); cam.magnify(500, 300); cam.watch(12); n = len(cam.woken); cam.watch(12, -60); assert len(cam.woken) == n, "without an eye the view stays where it was put"
# A switch that takes longer: the first pictures are still those from before.
cam = ready(); cam.face(*FACE, eye=EYE); cam.live(4, 600); cam.put(FACES_STATE, 3); cam.face(); cam.phase = False; cam.magnify(ex, ey); cam.show(12); cam.watch(14); cam.watch(20, -40, 10)
assert abs(middle_of(cam)[0] - ex + 40) <= 20, (middle_of(cam), ex)
print("enlarged: the view follows the eye without going too far, however late the picture is, and waits while the eye is away")

border = lambda cam: GREEN in cam.last
for zoom in (1, 2):
    cam = enlarged(zoom, soft=12); assert not border(cam)
    for soft in (10, 8, 6, 5): cam.watch(6, soft=soft); assert not border(cam), ("not sharp yet", zoom, soft)
    cam.watch(3); assert border(cam) and box(cam.last) == (0, 0, W, H), "the first time it gets sharp, without going past it"
    for soft in (5, 1, 6, 1, 12, 1): cam.watch(8, soft=soft); assert border(cam) == (soft == 1), (zoom, soft)
cam.watch(6, -6, 3); assert border(cam)
for i in range(20): cam.watch(1, -30, 3); assert border(cam), "the view goes along and stays green"
assert middle_of(cam)[0] < 690; cam.watch(8, -30, 3, soft=8); assert not border(cam); cam.watch(4, -30, 3); assert border(cam)
for i in range(24): cam.watch(1, -30, 3, soft=1 if i % 4 else 9); assert border(cam), "a shaking hand"
cam.choose("Eye Confirm", 0); cam.show(3); assert not any(cam.last)
cam = enlarged(soft=9)
for i in range(20): cam.watch(2, soft=9 if i % 3 else 14); assert not border(cam), "blurred and shaking"
cam = enlarged(soft=8); cam.watch(1); cam.watch(12, soft=8); assert not border(cam); cam.watch(4, soft=1.5); assert border(cam), "one good picture does not raise the mark"
for title, most in (("Exact", 1.5), ("Normal", 2.5), ("Wide", 3)):
    seen = {}
    for soft in (1, 1.5, 2.5, 3, 5): cam = enlarged(soft=12); cam.pick("Eye Confirm Zone", title); cam.watch(6, soft=soft); seen[soft] = border(cam)
    assert seen == {k: k <= most for k in seen}, (title, seen)
cam = enlarged(soft=12); cam.work = 12_000; cam.watch(8, soft=8); n = cam.now
while not border(cam): cam.watch(1)
took = cam.now - n; n = cam.now
while border(cam): cam.watch(1, soft=8)
assert took <= 90_000 and cam.now - n <= 220_000, (took, cam.now - n)
print(f"enlarged: green {took // 1000} ms after it got sharp, the first time too, gone {(cam.now - n) // 1000} ms after; a shaking hand does not matter")

# --- the camera's own code: it starts the detector in manual focus and does not stop it ---
CONTROL, FOCUS, REC, PRE = 0xC7010000, 0xC7010100, 0xC7010200, 0xC7010400
def firmware(mode=2, zoomed=False, state=1, setting=2, runs=False):
    cam = Eyes().boot(); cam.focus(mode); cam.put(SETTINGS_BLOCK + 0xE8, setting); cam.put(SETTINGS_BLOCK + 0x58C, int(zoomed)); cam.put(REC + 0x144, state)
    cam.did = []; cam.put(CONTROL, 0, FOCUS, 0); cam.put(CONTROL + 0x28, 2 if runs else 0); cam.put(FACES_STATE, 1 if runs else 0)
    cam.stub(0xC0399EA8, lambda *a: CONTROL); cam.stub(0xC03A6FB0, lambda *a: 0); cam.stub(0xC03AB458, lambda *a: SETTINGS_BLOCK); cam.stub(0xC03A9B88, lambda *a: 0)
    cam.stub(0xC03628D8, lambda *a: 1); cam.stub(0xC0362898, lambda *a: 0); cam.stub(0xC0362770, lambda *a: 0); cam.put(SETTINGS_BLOCK + 0x1BC, mode)
    cam.stub(0xC0019DC0, lambda *a: 0); cam.stub(0xC001A048, lambda *a: 0); cam.stub(0xC03A0628, lambda *a: PRE); cam.stub(0xC03A05D8, lambda *a: 0); cam.stub(0xC05A4A30, lambda *a: 0)
    cam.put(PRE + 0x40, PRE + 0x60); cam.stub(0xC05A4BF0, lambda *a: PRE + 0x40)
    def start(*a): cam.did.append("start"); cam.put(FACES_STATE, 1)
    def stop(*a): cam.did.append("stop"); cam.put(FACES_STATE, 3)
    for at, fn in ((0x10, start), (0x14, stop), (0x18, stop)): cam.put(PRE + 0x60 + at, PRE + 0x100 + at); cam.stub(PRE + 0x100 + at, fn)
    cam.stub(0xC05A4B40, lambda *a: 1); cam.stub(0xC0377560, lambda *a: (_ for _ in ()).throw(AssertionError("not reached")))
    return cam
def message(cam):
    """The recording task's first call for a message; the rest of that function is not needed."""
    cam.stub(0xC03892A8, lambda *a: 0); at = cam.fn("fpl_faces_step"); return cam.call(at, REC)
def asked(cam, caller):
    """c03a5f38 as one of its callers sees it."""
    cpu = cam.cpu; cpu.reg_write(UC_ARM_REG_SP, STACK); cpu.reg_write(UC_ARM_REG_R0, FOCUS); cpu.reg_write(UC_ARM_REG_LR, caller); cpu.emu_start(0xC03A5F38, caller)
    assert cpu.reg_read(UC_ARM_REG_SP) == STACK; return cpu.reg_read(UC_ARM_REG_R0)
for mode, zoomed in ((2, False), (2, True), (0, False), (1, False)):
    cam = firmware(mode, zoomed); assert asked(cam, 0xC039FDD8) == asked(cam, 0xC039BBD0) == (mode == 2 and zoomed), (mode, zoomed)
    assert asked(cam, 0xC039D384) == (mode == 2), "other callers get the camera's own answer"
cam = firmware(); message(cam); assert cam.did == ["stop", "start"] or cam.did == ["start"], cam.did
cam.now += 100; message(cam); assert cam.did.count("start") == 1
cam.put(FACES_STATE, 3); message(cam); assert cam.did.count("start") == 1, "again too soon"
cam.now += 1_100_000; message(cam); assert cam.did.count("start") == 2
cam = firmware(zoomed=True, runs=True); message(cam); assert cam.did == ["stop"]; message(cam); assert cam.did == ["stop"]
for other in (dict(mode=0), dict(mode=1), dict(state=2), dict(state=8), dict(setting=0), dict(runs=True)): cam = firmware(**other); message(cam); assert not cam.did, other
cam = ready(); cam.put(SETTINGS_BLOCK + 0xE8, 1); cam.put(FACES_STATE, 0); cam.step(40); assert 2 <= len(cam.asks) <= 6 and set(cam.asks) == {1}, len(cam.asks)
cam.put(FACES_STATE, 1); n = len(cam.asks); cam.step(40); assert len(cam.asks) == n
print("the firmware's own code starts the detector in manual focus and stops it while enlarged; autofocus is as before")

# --- turning the ring: the camera's own handler, with AF+MF on ---
def ring(mode, assist=1, runs=True, zoomed=False):
    """c039b7f0 as a turn of the ring calls it."""
    cam = firmware(mode, zoomed, runs=runs); cam.cpu.mem_write(SETTINGS_BLOCK + 0x1F4, bytes([assist])); cam.put(CONTROL + 0x30, {0: 0, 1: 2, 2: 3}[mode]); cam.put(SETTINGS_BLOCK + 0xE8, 2)
    cam.stub(0xC03628D8, lambda *a: int(mode == 2)); cam.stub(0xC039A268, lambda *a: 0); cam.stub(0xC039D360, lambda *a: 0); cam.stub(0xC039BCD8, lambda *a: 0); cam.stub(0xC0389AA0, lambda *a: 1); cam.stub(0xC0388BA8, lambda *a: 0)
    cam.stub(0xC0017CA0, lambda o, block, *a: cam.cpu.mem_write(STATUS + 0x7C, bytes(cam.cpu.mem_read(block, 68))) or 1)
    cam.cpu.mem_write(SCRATCH + 0x100, b"\1\1\0\0\1" + bytes(15)); cam.turn_ring = lambda: cam.call(0xC039B7F0, CONTROL, 1, 0, SCRATCH + 0x100); return cam
hand = lambda cam: cam.cpu.mem_read(STATUS + 0x85, 1)[0]
for zoomed in (False, True):
    cam = ring(2, zoomed=zoomed)
    for _ in range(5): cam.turn_ring()
    assert not hand(cam) and "stop" not in cam.did, ("manual focus: turning the ring ends detection", zoomed)
for mode in (0, 1): cam = ring(mode); cam.turn_ring(); assert hand(cam) == 1 and "stop" in cam.did, "autofocus is as before"
cam = ring(2, assist=0); cam.turn_ring(); assert not hand(cam) and not cam.did
# Turned in autofocus, then switched to manual focus: the mark is still there.
cam = ring(1); cam.turn_ring(); assert hand(cam); cam.focus(2); cam.put(SETTINGS_BLOCK + 0x1BC, 2); cam.stub(0xC03628D8, lambda *a: 1); cam.did.clear(); cam.put(CONTROL + 0x28, 0); before = cam.words(STATUS + 0x7C, 17)
message(cam); assert not hand(cam) and cam.did[-1] == "start", cam.did; after = cam.words(STATUS + 0x7C, 17); assert [i for i in range(17) if before[i] != after[i]] == [2]
cam = ready(); cam.cpu.mem_write(STATUS + 0x85, b"\1"); n = len(cam.asks); cam.step(20); assert len(cam.asks) > n, "the recording task is asked to take it away"
print("turning the ring in manual focus neither ends face detection nor hides the frame, with AF+MF too; in autofocus all is as before")

cam = ready(); cam.focus(1); assert not any(cam.live(6, 0)); cam.focus(2); cam.live(14, 0); cam.page_name("Playback"); assert not any(cam.show(3))
cam = ready(); cam.face_setting = 2; cam.step(5); assert len(cam.woken) == 1 and cam.word(SETTINGS_BLOCK + 0xE8) == 2
cam = ready(); cam.choose("Eye Confirm", 0); cam.face_setting = 2; cam.step(5); assert len(cam.woken) == 1, "enlarging alone needs faces too"
cam = ready(); cam.face_setting = 2
for i in range(9): cam.put(SETTINGS_BLOCK + 0xE8, 0); cam.step(20); assert cam.word(SETTINGS_BLOCK + 0xE8) == 2 and len(cam.woken) == i + 1, "a menu has switched it off again"
print("only with manual focus and live view; the camera is told to look for faces")

# --- the camera handles events all the time while the ring is turned ---
cam = enlarged(); n = len(cam.woken)
for i in range(10): cam.busy(i % 2 == 0); cam.watch(4, -8 * i, 0)
cam.watch(8, -72); assert abs(middle_of(cam)[0] - 628) <= 20, "it forgets the eye when a number on the screen changes"
cam = enlarged(); cam.page_name("Menu"); cam.step(2); cam.page_name("LV_STILL_LARGE"); cam.watch(20, -60); assert abs(middle_of(cam)[0] - 640) <= 20, "a short break"
cam = enlarged(); cam.page_name("Menu"); cam.step(8); cam.page_name("LV_STILL_LARGE"); n = middle_of(cam); cam.watch(20, -60); assert middle_of(cam) == n, "a long one: it begins anew"
print("events of the camera do not disturb it, short breaks neither")

# --- the readings from before enlarging do not count there ---
def carried(soft=1, count=14):
    cam = ready(); cam.put(FACE_FRAMES, 1); cam.face(700 * 6000 // 1024 - 400, 260 * 4000 // 682 - 500, 900, 1200, eye=(700 * 6000 // 1024 - 90, 260 * 4000 // 682 - 60, 180, 120)); cam.live(14, 0, noise=0); assert cam.colors[-1:] == [1]
    cam.put(FACES_STATE, 3); cam.magnify(700, 260); cam.watch(count, soft=soft); return cam
cam = carried(); assert border(cam), "sharp when it is enlarged: green without turning"
cam = carried(9, 0)
for i in range(30): cam.watch(1, soft=9); assert not border(cam), "the readings say sharp, the picture does not"
cam = carried(); assert border(cam); cam.scene = lambda *a: (cam.put(LIVE, WIDE, HIGH, 0, 0, WIDE, HIGH, 0, PIXELS, 0, 0), cam.cpu.mem_write(PIXELS, bytes((90, 128)) * (WIDE * HIGH))); cam.scened = None
cam.watch(12); assert not border(cam), "nothing to judge by"
r = random.Random(3); noise = bytes(v for _ in range(WIDE * HIGH // 4) for v in (min(max(int(r.gauss(90, 6)), 0), 255), 128)) * 4
cam = enlarged(soft=9); cam.scene = lambda *a: (cam.put(LIVE, WIDE, HIGH, 0, 0, WIDE, HIGH, 0, PIXELS, 0, 0), cam.cpu.mem_write(PIXELS, noise)); cam.scened = None
for i in range(20): cam.watch(1); assert not border(cam), "noise is not sharpness"
print("enlarged, only the picture itself counts")

# --- the border costs little, and nothing of it stays ---
def everywhere(cam): return any(GREEN in cam.shot(back) for back in (0, 1, 2))
cam = carried(); cam.watch(12); assert border(cam) and everywhere(cam)
def count(cpu, kind, at, size, value, user): reads[0] += cam.block <= cpu.reg_read(UC_ARM_REG_PC) < cam.block + len(BLOB)
reads = [0]; hook = cam.cpu.hook_add(UC_HOOK_MEM_READ, count, begin=BUFFER, end=BUFFER + 0x600000); cam.flags |= 1 << 2; cam.draw(); cam.cpu.hook_del(hook)
assert border(cam) and 0 < reads[0] < W * H / 8, ("looks at too much of a slow memory", reads[0], W * H)
cam.put(OBJECT + 0x5C, 0); cam.zoom(); cam.face(); cam.phase = False
for i in range(40):                 # the screen task is late: it draws every tenth turn only
    cam.step()
    if i % 10 == 9: cam.draw()
assert cam.word(LAYERS + 0x48 + 8) == 2 or not everywhere(cam), "gives its place back too early"
cam.show(30); assert not everywhere(cam) and cam.word(LAYERS + 0x48 + 8) == 1, "the green border stays"
print("the border costs little, and leaves no trace however late the screen task is")

# --- the eye leaves the picture, or is gone ---
cam = enlarged(at=(60, 300)); cam.watch(36); assert not cam.leaves
for i in range(16): cam.watch(2, -14 * i)
cam.watch(20, -300); assert cam.leaves == [(0x66, 5, 100)], ("still enlarged", cam.leaves)
cam = enlarged(); cam.watch(44); s, Eyes.things = Eyes.things, [l[::-1] for l in Eyes.things[::-1]]; cam.watch(24, 0, 1); assert not cam.leaves, "too soon in the middle of the picture"
cam.watch(40, 0, 2); assert len(cam.leaves) == 1; Eyes.things = s
cam = enlarged(); cam.choose("Enlarged View Follows", 0); cam.watch(44); Eyes.things = [l[::-1] for l in s[::-1]]; cam.watch(70, 0, 1); assert not cam.leaves; Eyes.things = s
cam = enlarged(); cam.watch(44); Eyes.things = [l[::-1] for l in s[::-1]]; cam.watch(70, 0, 1); Eyes.things = s; assert cam.leaves
gone = []; cam.stub(0xC047DC38, lambda *a: gone.append(a[:3])); VIEW = 0xC700D000; cam.put(VIEW + 0xC, 0xC7001234)
cam.call(0xC04815E8, VIEW, 6); assert not gone; cam.call(0xC04815E8, VIEW, 5); assert gone == [(0xC7001234, 1, 0)]; cam.call(0xC04815E8, VIEW, 5); assert len(gone) == 1, "somebody else's clock"
print("the enlarged view ends when the eye has left the picture, and only then")

# --- switched on in manual focus: the camera's frames are empty until the setting changes ---
cam = Eyes(); cam.focus(2); cam.face_setting = 2; assert cam.face_answer() == 0, "the camera itself says off in manual focus"
cam.boot(); assert cam.face_answer() == 2, "loaded after that, without a menu"
cam.show(2); assert [w[0x3A] for w in cam.woken] == [2] and cam.word(SETTINGS_BLOCK + 0xE8) == 2, "at the first look, once"; cam.show(80); assert len(cam.woken) == 1
cam = Eyes(); cam.focus(2); cam.face_setting = 0; assert cam.face_answer() == 0; cam.boot(); cam.show(80); assert not cam.woken and cam.face_answer() == 0, "the user's own off stays"
cam = ready(); cam.face_setting = 1; cam.put(SETTINGS_BLOCK + 0xE8, 1); cam.frames_real(False)
plain = cam.publish
def publish(o, block, *a): plain(o, block); cam.frames_real(len(cam.woken) > 1 and cam.woken[-1][0x3A] == 1 and cam.woken[-2][0x3A] == 0)
cam.stub(0xC0021B70, publish); t = cam.now
while not cam.woken: cam.show()
cam.show(3); assert 1_300_000 < cam.now - t < 1_800_000, cam.now - t
assert [w[0x3A] for w in cam.woken] == [0, 1], [w[0x3A] for w in cam.woken]; cam.show(100); assert len(cam.woken) == 2
cam = ready(); cam.face_setting = 1; cam.put(SETTINGS_BLOCK + 0xE8, 1); cam.put(FACES_STATE, 0); cam.show(900); assert [w[0x3A] for w in cam.woken] == [0, 1] * 4, "it gives up in the end"
cam = ready(); cam.face_setting = 0; cam.frames_real(False); cam.show(80); assert not cam.woken, "faces are off"
cam = ready(); cam.face_setting = 1; cam.put(SETTINGS_BLOCK + 0xE8, 1); cam.frames_real(False); cam.focus(0); cam.show(80); assert not cam.woken, "autofocus needs no help"
print("after switching on, detection is set up again by itself")

# --- several faces: the camera's own ranking (c05a71d8), its buttons (c0481d20) ---
FOUND, RESULT, KEY, AREA = 0xC7020000, 0xC7021000, 0xC7022000, 0xC7022100
def crowd(*faces, eyes=(None, None), **more):
    """faces: middle x, y and size of 640 x 426, as the detector counts."""
    cam = Eyes(**more).boot(); cam.step(); cam.put(FACE_FRAMES, 1); cam.eyes = eyes; cam.cpu.mem_write(FOUND, bytes(0x900)); cam.passed = []
    cam.put(FOUND + 0x31C + 8, 0, 0, 640, 426); cam.put(FOUND + 0x31C + 0x1C, 320, 213); cam.put(SETTINGS_BLOCK + 0x3C, cam.word(0xC2E0BF80))
    cam.stub(0xC05A6E98, lambda out, *a: cam.put(out, 320, 213)); cam.put(AREA, *[0] * 16); cam.stub(0xC05A4D68, lambda *a: AREA); cam.stub(0xC03A0628, lambda *a: AREA)
    cam.stub(0xC05A5CD0, lambda out, at, *a: cam.put(out, *cam.words(at, 2)))
    cam.stub(0xC05A5AE0, lambda o, *a: cam.cpu.mem_write(STATUS + 0x278, bytes(cam.cpu.mem_read(o + 4, 0x318))))
    cam.put(VIEW + 0xC, 0xC7001200); cam.put(VIEW + 0x10, VIEW + 0x100); cam.put(VIEW + 0x100 + 0x2C, VIEW + 0x200); cam.stub(VIEW + 0x200, lambda view, key, *a: cam.passed.append(key) or 0)
    cam.cpu.mem_write(FOUND + 0xC, b"\1"); detect(cam, faces); return cam
VIEW = 0xC700D000
def detect(cam, faces):
    cam.found = faces; cam.now += 80_000; cam.put(RESULT, len(faces), 0)
    for i, (x, y, size) in enumerate(faces): cam.put(RESULT + 8 + 0x20 * i, 0, 0, x, y, size, 9, 0, 0)
    cam.call(0xC05A71D8, FOUND, RESULT, 0)
    x, y, size = cam.words(FOUND + 0x20, 3); small = size // 8
    for k, e in enumerate(cam.eyes):        # the eyes of the first face, as c05aa198 leaves them, then its own last call
        at = FOUND + 0x44 + 0x34 * k; b = (x + int(size * e[0]), y + int(size * e[1]), small, small) if e else (0,) * 4
        cam.put(at, *b, *b); cam.cpu.mem_write(at + 0x30, bytes([bool(e)]))
    cam.call(0xC05A6EE0, FOUND + 4, 1 if cam.eyes[0] else 2 if cam.eyes[1] else 0); cam.call(0xC05A5AE0, FOUND)
    cam.put(STATUS + 0x590, 640, 480)
def main_one(cam): x, y, size = cam.words(FOUND + 0x20, 3); return x + size // 2, y + size // 2
def press(cam, key, down=1): cam.cpu.mem_write(KEY, bytes([down, 0, 0, 0])); return cam.call(0xC0481D20, VIEW, key, KEY)
RIGHT, LEFT = 7, 8
def same(a, b): return max(abs(a[0] - b[0]), abs(a[1] - b[1])) <= 2
three = [(320, 200, 120), (120, 200, 80), (520, 220, 90)]
stock = Eyes().boot()                       # the camera's own ranking, unchanged while nothing was chosen
cam = crowd(*three); assert same(main_one(cam), three[0]); detect(cam, three[::-1]); assert same(main_one(cam), three[0])
assert press(cam, 9) == 0 and cam.passed == [9], "UP is not ours"
assert press(cam, RIGHT) == 1 and press(cam, RIGHT, 0) == 1 and cam.passed == [9]; detect(cam, three); assert same(main_one(cam), three[2])
press(cam, RIGHT); detect(cam, three); assert same(main_one(cam), three[1]), "behind the last one it begins again"
press(cam, RIGHT); detect(cam, three); assert same(main_one(cam), three[0]); press(cam, LEFT); detect(cam, three); assert same(main_one(cam), three[1])
moved = list(three)
for i in range(40): moved[1] = (120 + 4 * i, 200, 80); moved[0] = (320, 200 + i, 120 + i); detect(cam, moved[i % 3:] + moved[:i % 3]); assert same(main_one(cam), moved[1]), ("the chosen one is lost", i)
for i in range(20): detect(cam, [moved[0], moved[2]])
assert same(main_one(cam), moved[0]); detect(cam, moved); assert same(main_one(cam), moved[1]), "back after a moment"
cam.now += 3_200_000; detect(cam, [moved[0], moved[2]]); detect(cam, moved); assert same(main_one(cam), moved[0]), "gone for long: the camera chooses"
cam = crowd(three[0]); assert press(cam, RIGHT) == 0 and cam.passed == [RIGHT], "one face: the button does what it always does"
cam = crowd(*three); cam.choose("Choose Among Faces", 0); assert press(cam, RIGHT) == 0; cam = crowd(*three); cam.page_name("Menu"); assert press(cam, RIGHT) == 0
print("LEFT and RIGHT choose the face the camera goes by, and it stays with that one")

pair = ((.2, .3), (.65, .3)); cam = crowd(three[0], eyes=pair); chosen = lambda: cam.word(STATUS + 0x27C); assert chosen() == 1
assert press(cam, RIGHT) == 1; detect(cam, three[:1]); assert chosen() == 2; detect(cam, three[:1]); assert chosen() == 2
cam.eyes = (pair[0], None); detect(cam, three[:1]); assert chosen() == 1, "that eye cannot be seen now"; cam.eyes = pair; detect(cam, three[:1]); assert chosen() == 2
press(cam, RIGHT); detect(cam, three[:1]); assert chosen() == 1; cam.eyes = (None, None); detect(cam, three[:1]); assert chosen() == 0 and press(cam, RIGHT) == 0
cam = crowd(*three, eyes=pair); order = []
for i in range(4): order.append((main_one(cam)[0], chosen())); press(cam, RIGHT); detect(cam, three)
assert [round(x / 100) for x, e in order] == [3, 3, 5, 5] and [e for x, e in order][:2] == [1, 2], order
print("both eyes of a face can be chosen, then the faces beside it")

def gray(cam): return [i for i, v in enumerate(cam.last) if v == GRAY]
for mode in (0, 1, 2):                      # single, continuous, manual
    cam = crowd(*three); cam.focus(mode); cam.put(DRAWER + 0x18, STATUS + 0x740); shot = cam.show(4); on = gray(cam); assert on, mode
    for x, y, size in three[1:]:
        cx, cy = x * W // 640, y * H // 426; assert shot[cy * W + cx + 9] == GRAY and shot[(cy + 9) * W + cx] == GRAY, (mode, x, y)
        assert any(shot[cy * W + cx - size * W // 1280 + k] == GRAY for k in range(-3, 4)), "its box"
    x, y, size = three[0]; inside = [i for i in on if abs(i % W - x * W // 640) < size * W // 1280 and abs(i // W - y * H // 426) < size * W // 1280]; assert not inside, "nothing on the one that counts"
    white = [i % W for i, v in enumerate(shot) if v == WHITE]; assert white and min(white) < x * W // 640 - size * W // 1280 and max(white) > x * W // 640 + size * W // 1280, "arrows to both sides"
    detect(cam, three[:2]); cam.show(4); white = [i % W for i, v in enumerate(cam.last) if v == WHITE]; assert white and max(white) < x * W // 640, "only to the left now"
    detect(cam, three[:1]); assert not any(cam.show(4)), "one face: no marks"
    detect(cam, three); cam.show(4); assert gray(cam); cam.put(FACE_FRAMES, 0); cam.put(STATUS + 0x280, 0); cam.show(4); assert not gray(cam); cam.put(FACE_FRAMES, 1); detect(cam, three); cam.show(4); cam.page_name("Menu"); cam.show(8); assert not any(cam.last)
    cam.page_name("LV_STILL"); detect(cam, three); cam.show(4); assert gray(cam); cam.choose("Choose Among Faces", 0); assert not any(cam.show(8))
cam = crowd(three[0], eyes=pair); cam.focus(1); cam.show(4); on = gray(cam); x, y, size = three[0]; middle = sum(i % W for i in on) / len(on); want = (x - size / 2 + size * .65 + size / 16) * W / 640; assert on and abs(middle - want) < 4, (middle, want)
print("the others are gray, with arrows towards them, in every focus mode")

# In the enlarged view: to the other eye, as far away as it was before.
def two(late=3):
    cam = crowd((440, 160, 100), eyes=((.1, .3), (.75, .3))); cam.show(4); a, b = [(x + 6) * 1024 / 640 for x in (390 + 10, 390 + 75)]
    cam.phase = False; cam.put(FACES_STATE, 3); cam.magnify(int(a), 256, 1, late); cam.watch(16); return cam, a, b
cam, a, b = two(); assert abs(middle_of(cam)[0] - a) <= 18; assert press(cam, RIGHT) == 1; cam.watch(20); assert abs(middle_of(cam)[0] - b) <= 20, (middle_of(cam), b)
cam.watch(20, -40); assert abs(middle_of(cam)[0] - b + 40) <= 20, "and follows that one"; press(cam, LEFT); cam.watch(20, -40); assert abs(middle_of(cam)[0] - a + 40) <= 20
cam = enlarged(); cam.put(VIEW + 0xC, 0xC7001200); cam.put(VIEW + 0x10, VIEW + 0x100); cam.put(VIEW + 0x100 + 0x2C, VIEW + 0x200); cam.stub(VIEW + 0x200, lambda *a: 0x55); assert press(cam, RIGHT) == 0x55, "one eye: the camera moves the view"
print("in the enlarged view LEFT and RIGHT go to the other eye")

def eye():
    """The camera's frame drawing with a face and an eye, boxes recorded instead of shown."""
    D, S, L, V, P = 0xC343698C, SCRATCH + 0x6000, [SCRATCH + 0x6800, SCRATCH + 0x6A00], 0xC0B8B57C, SCRATCH + 0x6C00
    c = Camera(); FocusCamera.face_object(c); c.boot(); drawn = []; lines = {}; still = [0]; cfg = SCRATCH + 0x7000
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
    c.stub(0xC0021B20, lambda *a: cfg); c.stub(0xC0021B60, lambda *a: cfg); c.put(cfg + 0x58C, 0)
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
    for change, back in (((S + 0x470, 1), 2), ((cfg + 0x58C, 1), 0), ((S + 0xC + 0x34, 100), eyes[0][0]), ((S + 0xC + 8, 0), face[2])):
        frame_(1); assert len(lines) == 4; c.put(*change); got = frame_(1); assert not lines and got[0] == box(c.words(S + 0x40, 4), 640); c.put(change[0], back)
    frame_(1); c.choose("Eye Crosshair", 0); frame_(1); assert not lines
    assert [bytes(c.cpu.mem_read(P + 32 * i, 28)) for i in (0, 1)] == pastes
    print(f"eye: face box with crossing lines, ordinary box without an eye, lines always removed; {STACK - low[0]} bytes of stack")



eye()

cam = ready(); cam.choose("Enlarge on Eye", 1); assert cam.enlarge == 1; cam.enlarge = 0; assert cam.value("Enlarge on Eye") == "Off"
cam.pick("Eye Confirm Zone", "Wide"); cam.choose("Eye Confirm", 0); cam.step(2)
again = Eyes(files=cam.files).boot(); again.step(); assert [again.value(t) for t in TITLES] == ["On", "On", "Off", "Wide", "Off", "On"]
bad = {k: b"x" * len(v) for k, v in cam.files.items()}; again = Eyes(files=bad).boot(); again.step(); assert again.value("Eye Confirm Zone") == "Normal"
print("Enlarge on Eye is the camera's own setting; the rest is kept on the card")
print("OK")
