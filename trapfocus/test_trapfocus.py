"""usage: test_trapfocus.py MAIN.bin TRAP.BIN

Subjects come closer, pass, stand still and wait in front of the lens; the
phase words change as they would. The photo is asked for through the camera's
own key code, down to where it would send the key.
"""
from pathlib import Path
import random
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from focus_camera import *  # noqa: E402,F403

TITLES = ["Trap Focus", "MF: Fire When", "AF: Start When", "Motion Sensing", "Only Face/Eye", "MF: Trap Area", "Focus Zone", "Keep Firing", "Pause Between",
          "Fire Early", "AF: Return Focus", "Trap Log"]
NAMES = dict(Fire_When="MF: Fire When", Start_When="AF: Start When", Return_Focus="AF: Return Focus", Face="Only Face/Eye", Trap_Area="MF: Trap Area")
AFS, AFC, MF = 0, 1, 2
KEYS = {0x6B: "S1 down", 0x6C: "S1 up", 0x6D: "S2 down", 0x6E: "S2 up", 4: "s1 down", 5: "s1 up", 6: "s2 down", 7: "s2 up"}
FRAME = 33


class Trap(FocusCamera):
    def __init__(self, **more):
        super().__init__(**more)
        self.held, self.sent_down, self.keys, self.owner = set(), False, [], True      # held: by a finger, the only thing the button shows
        self.stub(0xC02DFC60, lambda o, button, *a: int(button in self.held))
        self.stub(0xC02E0808, lambda down, button, *a: 0)
        self.stub(0xC02E0AF8, lambda key, *a: int(self.owner))
        self.stub(0xC02DFB38, lambda *a: 0x44); self.stub(0xC02DFC30, lambda o, key, *a: self.sent(key))
        self.stub(0xC02E7010, lambda *a: 0x45)
        self.stub(0xC02E7410, lambda o, key, on, *a: self.sent(key) if self.owner and on == 1 else 0)
        # A lens: it stands at self.lens, in 1/64 pixel of phase difference, and moves to self.target.
        self.lens = self.target = 0; self.speed, self.drives, self.lens_at, self.works = 6000, [], 0, True
        self.stub(0xC035FF60, lambda *a: int(self.drive())); self.stub(0xC0360130, lambda *a: int(self.drive() == self.target))
        self.stub(0xC0360260, lambda *a: 1); self.stub(0xC035F778, lambda *a: 1); self.stub(0xC0360340, lambda *a: 0x66)
        self.stub(0xC0360648, lambda o, to, *a: self.go(to - (1 << 32) if to >> 31 else to))
    def go(self, to): self.drive(); self.target = to; self.drives.append(to)
    def drive(self):
        way = self.speed * (self.now - self.lens_at) / 1e6; self.lens_at = self.now
        self.lens = min(self.lens + way, self.target) if self.lens < self.target else max(self.lens - way, self.target)
        return self.lens
    def sent(self, key):
        self.keys.append((self.now // 1000, KEYS[key]))
        if key in (0x6B, 0x6C): self.sent_down = key == 0x6B
        return 1
    def photos(self): return [t for t, k in self.keys if k.lower() == "s2 down"]
    def scene(self, shift, seconds, look=None, noise=8):
        """Let the subject move: a new set of readings every sensor frame."""
        begin = self.now; last = -1; del self.keys[:]
        while self.now - begin < seconds * 1e6:
            t = (self.now - begin) / 1e6; n = int(t * 1000 // FRAME)
            if n != last:
                last = n; v = shift(t)
                self.readings(v if v is not None else 0, sure=v is not None, noise=noise)
                if look: look(self, t)
            if not self.step(): self.now += 20000
        return [(t - begin // 1000) for t in self.photos()]


    def wild(self, subject, seconds, wall=-600, texture=None):
        """Autofocus: a scene at distance `wall`; subject(t) gives the distance of
        something in the focus area, or None. While the button is held half way
        the camera focuses on what is there, after 80 ms, unless self.works is off."""
        begin = self.now; last = -1; del self.keys[:]; pressed = None; shown = 0; self.sharp = []; count = 0
        draw = texture or (lambda there: self.cpu.mem_write(PIXELS, (((b"\x30\x80" * 60 + b"\xd0\x80" * 60) if there else (b"\x90\x80" * 60 + b"\x70\x80" * 60)) * (WIDE // 120 + 1))[:2 * WIDE] * HIGH))
        draw(False)
        def frame():
            nonlocal last, pressed, shown, count
            t = (self.now - begin) / 1e6; n = int(t * 1000 // FRAME)
            v = subject(t); there = v is not None; far = v if there else wall
            if 1 in self.held or self.sent_down:
                if pressed is None: pressed = self.now
                if self.now - pressed > 80000 and self.works and (self.word(SETTINGS + 0x1BC) == AFC or not self.locked):
                    self.drive(); self.target = far; self.locked = True
            else: pressed, self.locked = None, False
            if n != last:
                last = n
                if there != shown: draw(there); shown = there
                self.readings(far - self.drive(), noise=8) if far is not None else self.readings(0, sure=False)
            photos = len(self.photos())
            if photos > count: count = photos; self.sharp.append(far - self.drive())
        self.frame = frame
        while self.now - begin < seconds * 1e6:
            frame()
            if not self.step(): self.now += 20000
        self.frame = None
        return [t - begin // 1000 for t in self.photos()]
    locked, frame = False, None
    def sleep(self, ms, *a):                             # frames go on while the feature waits
        while ms > 10 and self.frame: super().sleep(10); self.sleeps.pop(); self.frame(); ms -= 10
        super().sleep(ms)


def ready(arm=None, half=False, mode=MF, lens=0, **rows):
    cam = Trap().boot(); assert not cam.step()
    cam.focus(mode); cam.lens = cam.target = lens
    rows.setdefault("Keep_Firing", 0)
    for title, value in rows.items():
        title = NAMES.get(title, title.replace("_", " "))
        cam.pick(title, value) if isinstance(value, str) else cam.choose(title, value)
    if arm: cam.pick("Trap Focus", arm)
    if half: cam.held.add(1)
    return cam


check_file("Trap Focus")
cam = Trap().boot(); assert not cam.step(); check_menu(cam, TITLES)
now = cam.image()[:0x2F06A00]; at = UNLOCK - 0xC0000000
assert [0xC0000000 + i for i in range(0, 0x2F06A00, 4) if now[i:i + 4] != MAIN[i:i + 4]] == sorted([UNLOCK, 0xC039B818, 0xC039B81C] + FACE_HOOKS) and now[at:at + 4] == bytes.fromhex("020000ea"), "firmware code changed"
assert [cam.value(t) for t in TITLES] == ["Off", "Gets Sharp", "Motion", "Normal", "Off", "Medium", "Normal", "On", "1 s", "Off", "On", "Off"]
cam.held.add(1); assert cam.scene(lambda t: 900 - 900 * t, 2) == [] and not cam.sleeps, "fires although it is off"
print("off: no photo, no task")

come = lambda t: 900 - 900 * t                       # sharp after one second, then too close
# --- half press: the photo at the moment the subject is sharp -------------------
cam = ready("Half Press", half=True); at = cam.scene(come, 2)
assert len(at) == 1 and 940 <= at[0] <= 1060, at
assert [k for _, k in cam.keys] == ["s2 down", "s2 up"] and 45 <= cam.keys[1][0] - cam.keys[0][0] <= 60, cam.keys
cam = ready("Half Press"); assert cam.scene(come, 2) == [], "fires without the finger on the button"
# --- always: whole press, S1 first -----------------------------------------------
cam = ready("Always"); at = cam.scene(come, 2); assert len(at) == 1 and 940 <= at[0] <= 1060, at
assert [k for _, k in cam.keys] == ["S1 down", "S2 down", "S2 up", "S1 up"], cam.keys
cam.owner = False; cam = ready("Always"); cam.owner = False; assert cam.scene(come, 2) == [] and not cam.keys, "button in use"
print("one photo when the subject becomes sharp, half press and always, keys in the camera's order")

# --- one / keep firing, pause ------------------------------------------------------
swing = lambda t: 600 if t % 1 < .5 else 0           # in focus every other half second
cam = ready("Half Press", half=True); assert len(cam.scene(swing, 4)) == 1
cam.held.clear(); cam.scene(swing, .3); cam.held.add(1); assert len(cam.scene(swing, 2)) == 1, "a new half press arms it again"
cam = ready("Always"); assert len(cam.scene(swing, 4)) == 1
cam.held.add(1); cam.scene(swing, .4); cam.held.clear(); assert len(cam.scene(swing, 2)) == 1, "touching the button arms it again"
for pause, least, count in (("0.5 s", 500, 4), ("1 s", 1000, 4), ("3 s", 3000, 2)):
    cam = ready("Always", Keep_Firing=1, Pause_Between=pause); at = cam.scene(swing, 4.4)
    assert all(b - a >= least for a, b in zip(at, at[1:])) and count - 1 <= len(at) <= count, (pause, at)
print("one photo per press, or again and again with the chosen pause")

# --- what counts as a trap -----------------------------------------------------------
still = lambda t: 0
assert ready("Always").scene(still, 2) == [], "Gets Sharp: was sharp from the start"
at = ready("Always", Fire_When="Is Sharp").scene(still, 1); assert len(at) == 1 and at[0] < 260, at
def flat(cam, t): cam.cpu.mem_write(PIXELS, b"\x80" * (WIDE * HIGH * 2)) if t == 0 else None
def walker(cam, t):                                  # something crosses the focus point after a second
    if t > 1: cam.cpu.mem_write(PIXELS + 500 * WIDE * 2, (b"\xf0\x80" * 50 + b"\x20\x80" * 50) * (WIDE // 100 * 80))
def lamp(cam, t):                                    # only the light changes
    cam.cpu.mem_write(PIXELS, bytes([100 + int(t * 40) % 60, 0x80]) * (WIDE * HIGH)) if int(t * 1000) % 100 < 40 else None
at = ready("Always", Fire_When="Moves & Sharp").scene(still, 2, walker); assert len(at) == 1 and at[0] >= 1000, at
assert ready("Always", Fire_When="Moves & Sharp").scene(still, 1.2, lamp) == [], "a lamp is no movement"
assert ready("Always", Fire_When="Moves & Sharp").scene(lambda t: 500, 2, walker) == [], "moves, but out of focus"
print("gets sharp, is sharp, moves and is sharp")

FACE, EYE = (4000, 1000, 900, 1200), (4300, 1400, 180, 120)
cam = ready("Always", Face=1, Fire_When="Is Sharp"); assert cam.scene(still, 1) == []
cam.face(*FACE, eye=EYE); assert len(cam.scene(still, 1)) == 1
cam = ready("Always", Face=1, Fire_When="Is Sharp"); cam.face(*FACE, eye=EYE); cam.put(FACES_STATE, 3); assert cam.scene(still, 1) == [], "a face from before the detector ended"
there = lambda x, y: 0 if x == 5 and 10 <= y <= 12 else 900                                     # only the eye's field is sharp
for box, eye, count in ((FACE, EYE, 1), ((500, 1000, 900, 1200), (800, 1400, 180, 120), 0)):
    cam = ready("Always", Face=1, Fire_When="Is Sharp"); cam.face(*box, eye=eye)
    begin = cam.now
    while cam.now - begin < 1e6: cam.readings(there, noise=8); cam.step(3)
    assert len(cam.photos()) == count, (box, cam.keys)
print("Only Face/Eye: measured on the eye that was found, no photo without one")

# --- readings as an fp L gave them: two out of three uncertain, the others jump ------------
def stray(cam, seconds, sharp=None, seed=7):
    begin, r = cam.now, random.Random(seed); del cam.keys[:]
    while cam.now - begin < seconds * 1e6:
        cells = [cell(r.choice((-1, 1)) * r.randint(0, 2400), sure=r.random() < .35) if sharp is None else cell(sharp + r.randint(-20, 20), sure=r.random() < .6) for _ in range(ROWS * COLUMNS)]
        cam.put(RAW, *cells); cam.step(2)
    return len(cam.photos())
for when in ("Gets Sharp", "Is Sharp"):
    for place in ("Focus Point", "Medium", "Large"):
        cam = ready("Always", Fire_When=when, Keep_Firing=1, Pause_Between="0.5 s", Trap_Area=place)
        assert stray(cam, 8) == 0, (when, place, "fires at nothing"); assert stray(cam, .5, -760) == 0
        assert stray(cam, .5, 0) == 1, (when, place, "a sharp subject with missing readings")
        cam = ready("Always", Fire_When=when, Trap_Area=place); cam.picture(lambda x, y: 128 + round(100 * __import__("math").sin(x / 40)))
        assert cam.scene(come, 1.3, noise=0) == [], "the picture is a blur"
print("stray readings and a blurred picture never fire, missing readings do not matter")

# --- the frame on the screen ----------------------------------------------------------------
def seen(cam):
    on = [i for i, v in enumerate(cam.last) if v in (0xFFEF, 0xF2E4, 0xF898, 0xF010)]
    return (min(i % W for i in on), on[0] // W, max(i % W for i in on) + 1, on[-1] // W + 1, {cam.last[i] for i in on} - {0xF010}) if on else None
WHITE, GREEN, GRAY = {0xFFEF}, {0xF2E4}, {0xF898}
sizes = []
for place in ("Focus Point", "Medium", "Large"):
    cam = ready("Always", Trap_Area=place); cam.set_icon(); cam.readings(500); cam.show(4); a = seen(cam); assert a[4] == WHITE, a
    for i in range(5): cam.readings(0); cam.show()
    assert seen(cam)[4] == GREEN and seen(cam)[:4] == a[:4]; sizes.append((a[2] - a[0], a[3] - a[1])); assert a[0] <= 512 <= a[2] and a[1] <= 341 <= a[3], (place, a, cam.words(MODEL, 4))
    for i in range(80): cam.readings(0, sure=False); cam.show()
    assert seen(cam)[4] == GRAY, seen(cam)
    cam.pick("Trap Focus", "Off"); cam.show(3); assert not seen(cam) and cam.word(LAYERS + 0x48 + 8) == 1
    assert all(cam.shot(b)[30 * W + 930] == 0xFABC for b in (1, 2)), "an icon is missing in one of the buffers"
assert sizes[0][1] <= sizes[1][1] < sizes[2][1], sizes
cam = ready("Half Press"); cam.readings(500); cam.show(3); assert seen(cam), "shown before the button is held"
cam = ready("Always", Face=1); cam.show(3); assert not seen(cam); cam.face(*FACE, eye=EYE); cam.readings(500); cam.show(3); a = seen(cam); assert a[0] <= 4390 * W // 6000 <= a[2] and a[1] <= 1460 * H // 4000 <= a[3], a
print("the frame shows what is measured: white waiting, green sharp, gray without a reading;", sizes)

# --- zones, readings that say nothing, a fast subject ------------------------------------
near = lambda d: lambda t: 700 if t < .5 else d
for d, wide in ((8, "Exact"), (28, "Normal"), (56, "Wide")):
    for zone, count in (("Exact", d <= 16), ("Normal", d <= 32), ("Wide", d <= 64)):
        assert len(ready("Always", Focus_Zone=zone).scene(near(d), 1.2, noise=0)) == count, (d, zone)
at = ready("Always").scene(lambda t: None if t < 1 else 0, 2); assert len(at) == 1 and at[0] >= 1000, "from an empty background"
assert ready("Always").scene(lambda t: None, 1.5) == []
at = ready("Always").scene(lambda t: 4000 - 4000 * t if t < 2 else -4000, 2); assert len(at) == 1 and 950 <= at[0] <= 1080, ("fast", at)
late = ready("Always").scene(lambda t: 1500 - 1500 * t, 2)[0]; early = ready("Always", Fire_Early=1).scene(lambda t: 1500 - 1500 * t, 2)[0]
assert 20 <= late - early <= 110, (late, early)
assert ready("Always", Fire_Early=1).scene(lambda t: 200 + 1000 * t, 1.5) == [], "moving away"
print(f"zones; fast subject caught; Fire Early {late - early} ms sooner")

# --- where it must not fire -------------------------------------------------------------------
for what, change in (("playback", lambda c: c.page_name("Playback")),
                     ("menu opening", lambda c: c.put(APP + 0x850, PAGE + 64)), ("no phase", lambda c: setattr(c, "phase", False)),
                     ("full press", lambda c: c.held.add(2)), ("other scale", lambda c: c.put(0x300600F8, 40))):
    cam = ready("Always", Fire_When="Is Sharp"); change(cam); assert cam.scene(still, 1) == [] and not cam.keys, what
cam = ready("Always"); cam.readings(700); cam.step(3); cam.readings(0); cam.phase = True
cam = ready("Always", Fire_When="Is Sharp", Keep_Firing=1, Pause_Between="0.5 s"); cam.readings(0); cam.step(200)
assert len(cam.photos()) <= 1, "fires on readings that never change"
print("never in menus, playback, or on old readings")

# --- autofocus: something enters, the camera focuses, then the photo -------------------------------
ALL = ["S1 down", "S2 down", "S2 up", "S1 up"]
enter = lambda t: 500 if 1.5 < t < 3 else None       # in front of the wall for a second and a half
for mode in (AFS, AFC):
    cam = ready("Always", mode=mode, lens=-600); at = cam.wild(enter, 4)
    assert len(at) == 1 and 1500 < at[0] < 2300 and [k for _, k in cam.keys] == ALL, (mode, at, cam.keys)
    assert abs(cam.sharp[0]) <= 32 and cam.drives == [-600] and cam.drive() == -600, (cam.sharp, cam.drives)
    assert not cam.wild(lambda t: None, 5) and not cam.keys, "focuses or fires on the empty scene"
print(f"autofocus: focuses when something enters, photo after {at[0] - 1500} ms and sharp, lens back where it waited")

for what in ("Motion", "Distance", "Both"):
    flat = lambda there: cam.cpu.mem_write(PIXELS, b"\x80" * (WIDE * HIGH * 2)) if not there else None    # looks like the wall
    cam = ready("Always", mode=AFC, lens=-600, Start_When=what); assert len(cam.wild(enter, 3)) == 1, what
    cam = ready("Always", mode=AFC, lens=-600, Start_When=what); assert len(cam.wild(enter, 3, texture=flat)) == (what == "Distance"), what
    cam = ready("Always", mode=AFC, lens=-600, Start_When=what); assert len(cam.wild(lambda t: -600 if 1.5 < t < 3 else None, 3)) == (what == "Motion"), what
cam = ready("Always", mode=AFS, lens=-600, Start_When="Distance"); assert len(cam.wild(enter, 3, wall=None)) == 1, "in front of plain sky"
print("starts by motion, by distance, or only when both agree")

cam = ready("Always", mode=AFC, lens=-600, Keep_Firing=1); at = cam.wild(lambda t: 500 if 1.5 < t < 6 else None, 9)
assert 2 <= len(at) <= 4 and all(b - a >= 1000 for a, b in zip(at, at[1:])) and at[-1] < 6100 and max(map(abs, cam.sharp)) <= 32, (at, cam.sharp)
cam = ready("Always", mode=AFC, lens=-600, Keep_Firing=1, Return_Focus=0); at = cam.wild(enter, 5); assert at and not cam.drives
cam = ready("Always", mode=AFC, lens=-600, Keep_Firing=1, Pause_Between="3 s"); at = cam.wild(lambda t: 500 if t > 1.5 else None, 50)
assert at and at[-1] < 40000, ("a parked car", at)
print("Keep Firing: photos while the subject is there, none afterwards")

cam = ready("Always", mode=AFS, lens=-600); cam.works = False; cam.cpu.mem_write(0xC328FA33, b"\1")
assert not cam.wild(enter, 5) and set(k for _, k in cam.keys) == {"S1 down", "S1 up"} and not cam.sent_down, cam.keys
cam = ready("Always", mode=AFS, lens=-600); cam.speed = 1500; assert not cam.wild(lambda t: 500 if 1.5 < t < 1.8 else None, 5) and cam.keys and cam.drive() == -600, "gone before the focus was there"
for mode in (AFS, AFC):
    cam = ready("Always", mode=mode, lens=-600, Face=1); assert not cam.wild(enter, 3) and not cam.keys
    cam.face(*FACE, eye=EYE); at = cam.wild(lambda t: 500, 2); assert len(at) == 1 and abs(cam.sharp[0]) <= 32, (mode, at, cam.sharp)
cam = ready("Always", mode=AFS, lens=-600); cam.wild(lambda t: None, 1); cam.page_name("Playback"); cam.cpu.mem_write(PIXELS, bytes(WIDE * HIGH * 2)); cam.step(40)
cam.page_name("LV_STILL_LARGE"); assert not cam.wild(lambda t: 500, 2), "fires when the menu closes on another view"
print("no photo without focus, without a face when one is asked for, or when a menu closes")

# half press: AF-S holds a distance, which is the trap; AF-C follows and fires when something enters
cam = ready("Half Press", half=True, mode=AFS); assert cam.wild(lambda t: 0, 2, wall=0) == [], "fires as soon as AF-S has focused"
at = cam.wild(lambda t: 500 if t < 1 else 500 - 1000 * (t - 1), 2.5); assert len(at) == 1 and 1400 <= at[0] <= 1600, at
cam = ready("Half Press", half=True, mode=AFC, lens=-600); at = cam.wild(enter, 3); assert len(at) == 1 and 1500 < at[0] < 2300 and abs(cam.sharp[0]) <= 32 and not cam.drives, (at, cam.sharp)
assert [k for _, k in cam.keys] == ["s2 down", "s2 up"]
cam = ready("Half Press", mode=AFC, lens=-600); assert not cam.wild(enter, 3)
print("Half Press: the distance AF-S holds is the trap; AF-C follows and fires when something enters")

# noise of a dark scene, and a light that changes
def grain(there): pass
for start in ("Motion", "Both"):
    cam = ready("Always", mode=AFC, lens=-600, Start_When=start, Motion_Sensing="High"); r = random.Random(3); n = [0]
    plain = cam.readings
    def noisy(*a, **k):
        n[0] += 1; level = 90 + n[0] % 40; cells = bytes(max(0, min(255, int(r.gauss(level, 7)))) for _ in range(WIDE * 2)); cam.cpu.mem_write(PIXELS + 470 * WIDE * 2, b"".join(cells[i:] + cells[:i] for i in (2 * r.randrange(WIDE) for _ in range(140)))); return plain(*a, **k)
    cam.readings = noisy; assert cam.wild(lambda t: None, 3, texture=grain) == [] and not cam.keys, start
print("noise and changing light do not start it, even at High")

# --- settings ------------------------------------------------------------------------------------
cam = ready("Half Press", Focus_Zone="Wide", Keep_Firing=1, Trap_Log="On"); cam.held.add(1); cam.scene(come, 1.5); cam.pick("Trap Log", "Save Now"); cam.step(3)
log = cam.files["\\fpSup\\TRAP.LOG"]; assert log[:4] == b"TAL3" and struct.unpack_from("<I", log, 12)[0] > 20 and any(log[16 + 12 * i + 10] & 1 for i in range(112))
again = Trap(files=cam.files).boot(); again.step(); assert [again.value(t) for t in TITLES] == ["Half Press", "Gets Sharp", "Motion", "Normal", "Off", "Medium", "Wide", "On", "1 s", "Off", "On", "On"]
cam.pick("Trap Focus", "Always"); cam.step(3); again = Trap(files=cam.files).boot(); again.step(); assert again.value("Trap Focus") == "Off", "armed by itself after switching on"
# A camera started with manual focus: the detector gets the user's setting, once.
cam = ready("Always"); cam.face_setting = 2; cam.step(5); assert len(cam.woken) == 1 and cam.word(SETTINGS_BLOCK + 0xE8) == 2 and [i for i, v in enumerate(cam.woken[0]) if v] == [0xE8 // 4]
print("settings kept; Always starts switched off; Face/Eye works in manual focus")
print("OK")
