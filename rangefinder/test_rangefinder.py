"""usage: test_rangefinder.py MAIN.bin RANGE.BIN

The patch is drawn through the camera's own overlay code (c0524db8 and what
leads to it) into buffers like the camera's, and compared pixel by pixel with
the live picture. Phase words are taken apart by the camera's own c027fdd8 too.
"""
from pathlib import Path
import random
import struct
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from focus_camera import *  # noqa: E402,F403

TITLES = ["Focus Patch", "Patch Style", "Patch Size", "Patch Position", "Image Offset", "Confirm Zone", "Green When Sharp", "Focus Peaking", "Patch Log"]
GREEN, WHITE, GRAY, BLACK = 0xF2F4, 0xFFFE, 0xF889, 0xF001


def again_sum(words):
    h = 2166136261
    for w in words: h = (h ^ w) * 16777619 & 0xFFFFFFFF
    return struct.pack("<I", h)


class Finder(FocusCamera):
    def __init__(self, **more):
        super().__init__(**more)
        self.peaking = 0xFFFF
        self.stub(0xC0058300, lambda *a: self.peaking); self.stub(0xC00582C8, self.set_peaking)
    def set_peaking(self, o, value, keep, *a): assert (o, keep) == (FACE_OBJECT, 1); self.peaking = value
    def live(self, count, shift, **more):
        """That many frames with the same difference, each a new reading."""
        for _ in range(count): self.readings(shift, **more); shot = self.show()
        return shot


def box(shot):
    on = [i for i, v in enumerate(shot) if v and v != 0xFABC]
    if not on: return None
    xs = [i % W for i in on]
    return min(xs), on[0] // W, max(xs) + 1, on[-1] // W + 1


def ready(patch=False, **more):
    cam = Finder(**more).boot(); cam.step()
    if patch: cam.choose("Focus Patch", 1)
    return cam


# --- file, rows, one changed word ---------------------------------------------------
check_file("Rangefinder")
cam = ready(); check_menu(cam, TITLES)
assert [cam.value(t) for t in TITLES] == ["Off", "Double Image", "Medium", "Face/Eye", "Normal", "Normal", "On", "Off", "Off"]
now = cam.image()[:0x2F06A00]; changed = [i for i in range(0, 0x2F06A00, 4) if now[i:i + 4] != MAIN[i:i + 4]]
assert [0xC0000000 + i for i in changed] == sorted([UNLOCK] + FACE_HOOKS), "firmware code changed"
cam.readings(300); assert not any(cam.show(5)), "draws although there is nothing to show"

# --- phase words: ours against the camera's ----------------------------------
r = random.Random(4); cells = [r.getrandbits(32) for _ in range(COLUMNS * ROWS - 8)] + [0x80000000 | i << 20 | 0xF00 for i in range(8)]
cam.put(RAW, *cells); cam.put(0xC320562C + 0x7DB30, 1)
cam.call(0xC027FDD8, 0xC320562C, 0, 0xC7010000)
got = cam.words(0xC7010000, 1 + 3 * COLUMNS * ROWS); assert got[0] == 217
with tempfile.TemporaryDirectory() as folder:       # the two functions on their own, compiled as for the camera
    (Path(folder) / "entry.S").write_text('#define FEATURE_ID "TEST"\n#define FEATURE_NAME "Test"\n#include "standalone.S"\n')
    (Path(folder) / "module.c").write_text('#include "focus.h"\nconst uint32_t fpl_state_bytes __attribute__((used)) = 4;\nint fpl_entry(void);\nint fpl_entry(void) { return 0; }\n'
        'int32_t shift(uint32_t);\nint32_t shift(uint32_t c) { return phase_shift(c); }\nint32_t sure(uint32_t);\nint32_t sure(uint32_t c) { return phase_sure(c); }\n')
    blob, meta, _ = build_standalone.build(folder)
cam.cpu.mem_write(0xD2000000, bytes(blob))
for i, c in enumerate(cells):
    want = got[1 + 3 * i], got[3 + 3 * i]
    if c >> 23 == 0x100: want = (want[0] + 256 * 64) & 0xFFFFFFFF, want[1]      # see phase_shift
    mine = (cam.call(0xD2000000 + meta["exports"]["shift"], c) - 0x2A0) & 0xFFFFFFFF, cam.call(0xD2000000 + meta["exports"]["sure"], c)
    assert mine == want, (i, hex(c), mine, want)
print("217 random phase words: same difference and certainty as the camera's own code")

# --- two pictures, their distance, one picture ------------------------------
picture = lambda x, y: (x * 7 ^ y * 5) & 255
def gray(v): return v >> 12 == 9 and v & 15 == v >> 4 & 15 == v >> 8 & 15 and v & 15 not in (0, 9, 15)
def ghosted(shot, b, step=5): return [(x, y, shot[y * W + x]) for y in range(b[1] + 2, b[3] - 2, step) for x in range(b[0] + 2, b[2] - 2, step)]
def looks_moved(points, move):
    good = 0
    for x, y, v in points:
        lum = [picture(((x - m) * ((WIDE << 16) // W)) >> 16, (y * ((HIGH << 16) // H)) >> 16) for m in (move - 1, move, move + 1)]
        good += gray(v) and any(-1 <= (v & 15) - min(max(l >> 4, 1), 14) <= 1 for l in lum)
    return good / len(points)
for size, wide in (("Small", 102), ("Medium", 146), ("Large", 204)):
    cam = ready(True); cam.picture(picture); cam.pick("Patch Size", size)
    for shift in (144, -144, 400):
        shot = cam.live(16, shift, noise=0); b = box(shot)
        assert abs(b[2] - b[0] - wide) <= 1 and abs((b[0] + b[2]) / 2 - 512) <= 1 and abs((b[1] + b[3]) / 2 - 341) <= 1, b
        move = max(-wide * 3 // 4, min(wide * 3 // 4, (abs(shift) - 16) * 8 // 64)) * (1 if shift > 0 else -1)
        assert looks_moved(ghosted(shot, b), move) > .97, (size, shift, looks_moved(ghosted(shot, b), move))
    shot = cam.live(20, 0, noise=0); b = box(shot); assert shot[b[1] * W + b[0]] == BLACK and shot[(b[1] + 1) * W + b[0] + 1] == GREEN and not any(v for _, _, v in ghosted(shot, b))
    before = cam.redraws; cam.live(20, 0, noise=0); assert cam.redraws - before <= 5, "a sharp patch is drawn again and again"
print("three sizes: second picture shifted by the measured amount, gone and green when sharp")

# --- split image: every other band is moved, the rest is the live picture --------------
def opaque(v): return v >> 12 == 14 and v >> 8 & 15 == v >> 4 & 15 == (v & 15) ^ 1 and 1 <= v >> 8 & 15 <= 14
def moved(points, move): return sum(any(-1 <= (v >> 8 & 15) - min(max(picture(((x - m) * ((WIDE << 16) // W)) >> 16, (y * ((HIGH << 16) // H)) >> 16) >> 4, 1), 14) <= 1 for m in (move - 1, move, move + 1)) for x, y, v in points) / len(points)
for size in ("Small", "Medium", "Large"):
    cam = ready(True); cam.picture(picture); cam.pick("Patch Style", "Split Image"); cam.pick("Patch Size", size); cam.set_icon((0x5678, (506, 380, 520, 384)))
    for shift in (144, -144, 400):
        shot = cam.live(20, shift, noise=0); b = box([v if v != 0x5678 else 0 for v in shot]); top, high = b[1] + 2, b[3] - b[1] - 4; wide = b[2] - b[0]
        bands = [[(x, y, shot[y * W + x]) for y in range(top + high * i // 4 + 2, top + high * (i + 1) // 4 - 2, 3) for x in range(b[0] + 3, b[2] - 3, 5) if shot[y * W + x] != 0x5678] for i in range(4)]
        assert not any(v for i in (0, 2) for _, _, v in bands[i]), "the live picture is covered"
        move = max(-wide * 3 // 4, min(wide * 3 // 4, (abs(shift) - 16) * 8 // 64)) * (1 if shift > 0 else -1)
        for i in (1, 3): assert all(opaque(v) for _, _, v in bands[i]) and moved(bands[i], move) > .97, (size, shift, i, moved(bands[i], move))
    assert size == "Small" or all(shot[y * W + x] == 0x5678 for y in range(380, 384) for x in range(506, 520)), "an icon is gone"
    shot = cam.live(24, 0, noise=0); assert GREEN in shot and not any(map(opaque, shot))
    shot = cam.live(40, 300, sure=False); assert GRAY in shot and not any(map(opaque, shot)), "a band without a reading"
cam.choose("Focus Patch", 0); assert not any(v for v in cam.show(4) if v != 0x5678)
cam = ready(True); cam.picture(lambda x, y: 255 if 800 <= x < 812 else 20); cam.pick("Patch Style", "Split Image"); r = random.Random(3); at = []
for i in range(150):
    cam.put(RAW, *[cell(200 + r.gauss(0, 90), sure=r.random() < .27) for _ in range(ROWS * COLUMNS)]); cam.show()
    xs = [x for y in range(268, 414) for x in range(442, 582) if opaque(cam.last[y * W + x]) and cam.last[y * W + x] >> 8 & 15 >= 13]; at.append(sum(xs) / len(xs) if xs else None)
steps = [abs(a - b) for a, b in zip(at[20:], at[21:])]; assert max(steps) < 4 and sum(steps) / len(steps) < .7, (max(steps), sum(steps) / len(steps))
print("split image: two of four bands moved by the measured amount, gone when sharp, calm with real readings")

# --- microprism: four sides of small pyramids, each moved its own way --------------------
for size in ("Small", "Medium", "Large"):
    cam = ready(True); cam.picture(picture); cam.pick("Patch Style", "Microprism"); cam.pick("Patch Size", size); cam.set_icon((0x5678, (506, 380, 520, 384)))
    for shift in (144, -144, 400):
        shot = cam.live(20, shift, noise=0); b = box([v if v != 0x5678 else 0 for v in shot]); wide = b[2] - b[0]; good = {}
        half = int(max(-wide * 3 // 4, min(wide * 3 // 4, (abs(shift) - 16) * 8 // 64)) * (1 if shift > 0 else -1) / 2)
        for y in range(b[1] + 2, b[3] - 2, 3):
            for x in range(b[0] + 2, b[2] - 2, 3):
                v = shot[y * W + x]
                if v == 0x5678: continue
                i, k = (x - b[0] - 2) % 16, (y - b[1] - 2) % 16; right, low = i > k, i + k >= 16
                dx, dy = (0, half if low else -half) if right != low else (half if right else -half, 0)
                assert opaque(v), (size, shift, x, y, hex(v))
                fits = any(-1 <= (v >> 8 & 15) - min(max(picture(((x - dx - m) * ((WIDE << 16) // W)) >> 16, ((y - dy + n) * ((HIGH << 16) // H)) >> 16) >> 4, 1), 14) <= 1 for m in (-1, 0, 1) for n in ((-1, 0, 1) if dy else (0,)))
                good.setdefault((right, low), []).append(fits)
        assert len(good) == 4 and all(sum(g) / len(g) > .97 for g in good.values()), (size, shift, {k: sum(g) / len(g) for k, g in good.items()})
    assert size == "Small" or all(shot[y * W + x] == 0x5678 for y in range(380, 384) for x in range(506, 520)), "an icon is gone"
    shot = cam.live(24, 0, noise=0); assert GREEN in shot and not any(map(opaque, shot))
    shot = cam.live(40, 300, sure=False); assert GRAY in shot and not any(map(opaque, shot)), "a prism without a reading"
cam.choose("Focus Patch", 0); assert not any(v for v in cam.show(4) if v != 0x5678)
cam = ready(True); cam.pick("Patch Style", "Microprism"); cam.step(2); again = Finder(files=cam.files).boot(); again.step(); assert again.value("Patch Style") == "Microprism"
print("microprism: four sides moved four ways by half the measured amount, gone when sharp")

# --- a subject before a background: each has its own distance ---------------------
row = lambda y: (y - 164) // 194                    # rows of readings that belong to a height in the sensor's picture
cam = ready(True); cam.pick("Patch Size", "Large"); cam.picture(picture)
near = lambda x, y: 0 if y <= 14 else 320            # above sharp, below far behind
shot = cam.live(24, near, noise=0); b = box(shot)
upper = [v for x, y, v in ghosted(shot, b) if y < b[1] + (b[3] - b[1]) // 4]; lower = [(x, y, v) for x, y, v in ghosted(shot, b) if y > b[3] - (b[3] - b[1]) // 5]
assert not any(upper) and looks_moved(lower, (320 - 16) * 8 // 64) > .9, (sum(map(bool, upper)), looks_moved(lower, 38))
print("a sharp subject shows once while the background in the same patch stays double")

# --- green only for the subject itself, only when readings agree --------------------
def green(cam, frames=14, shift=0, **more): cam.live(frames, shift, **more); return GREEN in cam.last
for title, limit in (("Exact", 8), ("Normal", 16), ("Wide", 32)):
    for d in (0, 8, 16, 24, 32, 48, 96):
        cam = ready(True); cam.pick("Confirm Zone", title); assert green(cam, shift=d, noise=0) == (d <= limit), (title, d)
cam = ready(True); at = lambda x, y: 0 if y != 15 else 200           # sharp all around, but not in the middle
assert not green(cam, shift=lambda x, y: 200 if 14 <= y <= 16 else 0, noise=0), "the background confirms"
cam = ready(True); rnd = random.Random(5); wrong = 0
for _ in range(400):
    cam.put(RAW, *[cell(rnd.choice((-1, 1)) * rnd.randint(0, 2400), sure=rnd.random() < .35) for _ in range(ROWS * COLUMNS)]); cam.show(); wrong += GREEN in cam.last
assert not wrong, ("green by stray readings", wrong)
hits = 0
for _ in range(60):
    cam.put(RAW, *[cell(rnd.randint(-24, 24), sure=rnd.random() < .6) for _ in range(ROWS * COLUMNS)]); cam.show(); hits += GREEN in cam.last
assert hits > 45, ("sharp with noise and missing readings", hits)
cam = ready(True); cam.picture(lambda x, y: 128 + round(100 * __import__("math").sin(x / 40))); assert not green(cam), "the picture is a blur"
print("green: three zones, only the middle counts, never by stray readings or in a blurred picture")

# --- nothing else on the screen may flicker ------------------------------------------
cam = ready(True); cam.picture(picture); cam.set_icon(); on_icon = lambda cam: [cam.shot(k)[30 * W + 930] for k in (1, 2)]
for i in range(40):
    cam.readings(300 if i % 13 else 0); cam.show(); assert cam.last[30 * W + 930] == 0xFABC, i
cam.set_icon((0x5678, (500, 330, 520, 350))); assert cam.last[340 * W + 510] == 0x5678     # an icon inside the patch
for i in range(20): shot = cam.live(1, 300); assert shot[340 * W + 510] == 0x5678 and gray(shot[320 * W + 490])
cam.choose("Focus Patch", 0); cam.show(3); assert all(v in (0, 0x5678, 0xFABC) for v in cam.last) and cam.last[340 * W + 510] == 0x5678
print("the camera's icons stay in every buffer, also inside the patch")

# --- follows the focus point, stays inside, cleans up ------------------------
cam = ready(True); cam.picture(picture); cam.pick("Patch Position", "Focus Point")
for x, y in ((512, 341), (200, 150), (41, 41), (983, 641), (700, 500), (300, 600)):
    cam.point(x, y); shot = cam.live(5, 200); b = box(shot)
    want = min(max(x, 73), W - 73), min(max(y, 48), H - 48)
    assert abs((b[0] + b[2]) / 2 - want[0]) <= 2 and abs((b[1] + b[3]) / 2 - want[1]) <= 2, (x, y, b)
    assert b[2] - b[0] <= 148 and b[3] - b[1] <= 100, "an old patch was left behind"
cam.pick("Patch Position", "Center"); b = box(cam.live(5, 200)); assert abs((b[0] + b[2]) / 2 - 512) <= 1
near = lambda x, y: 300 if x < 3 else 0
cam.pick("Patch Position", "Focus Point"); cam.point(260, 341); assert WHITE in cam.live(14, near)
cam.point(800, 341); shot = cam.live(14, near); assert GREEN in shot
print("the patch follows the focus point and measures only there")

# --- faces and eyes in manual focus --------------------------------------------------
FACE, EYE = (4000, 1000, 900, 1200), (4300, 1400, 180, 120)      # in a frame of 6000 x 4000
ex, ey = 4390 * W // 6000, 1460 * H // 4000
cam = ready(True); cam.picture(picture); cam.face(*FACE, eye=EYE); b = box(cam.live(8, 200)); assert abs((b[0] + b[2]) / 2 - ex) <= 2 and abs((b[1] + b[3]) / 2 - ey) <= 2, b
for i in range(12): cam.face(*FACE, eye=(4300 + 20 * (i % 2), 1400, 180, 120)); shot = cam.live(1, 200); assert box(shot) == b, "the patch trembles"
cam.face(); assert box(cam.live(8, 200)) == b, "gone at the first missing detection"
b = box(cam.live(30, 200)); assert abs((b[0] + b[2]) / 2 - 512) <= 2, "back to the focus point"
cam = ready(True); cam.face_setting = 2; cam.step(5); assert len(cam.woken) == 1 and cam.word(SETTINGS_BLOCK + 0xE8) == 2
print("manual focus: detection runs, the patch goes to the eye")

# --- the enlarged view -----------------------------------------------------------------
cam = ready(True); cam.picture(picture); cam.pick("Patch Position", "Focus Point"); cam.point(700, 200); cam.live(6, 200)
cam.zoom(700, 200)
def field(cam, x, y):
    """The reading that belongs to a place of the whole picture while only a part of the sensor is read."""
    sx, sy = x * SENSOR[0] // W - cam.off[0], y * SENSOR[1] // H - cam.off[1]
    return (sx - 680) * 7 // (2 * 2040 * 2), (sy - 164) // 194
fx, fy = field(cam, 700, 200)
sharp_there = lambda x, y: 0 if x == fx and abs(y - fy) <= 1 else 500
before = cam.redraws; shot = cam.live(14, sharp_there, noise=0); b = box(shot); assert GREEN in shot and abs((b[0] + b[2]) / 2 - 512) <= 3 and abs((b[1] + b[3]) / 2 - 341) <= 3, b
shot = cam.live(10, 200, noise=0); assert WHITE in shot and GREEN not in shot; before = cam.redraws; cam.live(10, 200); assert cam.redraws - before == 10, "stands still while enlarged"
cam.point(720, 210); moved = box(cam.live(4, 200)); assert abs((moved[0] + moved[2]) / 2 - (512 + 80)) <= 4 and abs((moved[1] + moved[3]) / 2 - (341 + 40)) <= 4, moved
cam.zoom(); b = box(cam.live(6, 200)); assert abs((b[0] + b[2]) / 2 - 720) <= 2 and abs((b[1] + b[3]) / 2 - 210) <= 2
# As the sensor does it on an fp L: half of the lines, all of their width, and one
# reading in four certain. The live picture may be of another size than announced.
cam = ready(True); cam.picture(picture); cam.pick("Patch Position", "Focus Point"); cam.point(512, 341); cam.zoom(512, 341)
cam.put(TABLE, 3, 3184, 2126, 3184, 2126); cam.put(0xC343B870, 0, 530); cam.stub(0xC0316B60, lambda o, out, mode, *a: cam.put(out, 3, 392, 13, ROWS, 70) or 1); cam.stub(POLICY + 0x100, lambda *a: 4)
r = random.Random(8); real = lambda shift, sure=.27: cam.put(RAW, *[cell(shift + r.gauss(0, 90), sure=r.random() < sure) for _ in range(ROWS * COLUMNS)])
for size in ((WIDE, HIGH), (WIDE - 200, HIGH - 134)):
    cam.put(LIVE, *size, 0, 0, *size); shots = []
    for i in range(60): real(300); shots.append(any(gray(v) for v in cam.show()[341 * W + 440:341 * W + 584]))
    assert sum(shots[15:]) >= 43, ("empty while enlarged", size, sum(shots[15:]))
cam.pick("Patch Log", "On"); real(300); cam.show(3); cam.pick("Patch Log", "Save Now"); cam.step(2); about = struct.unpack_from("<22I", cam.files["\\fpSup\\RANGE.LOG"], 16 + 16 * 12)
assert about[2:4] == size and about[4:6] == (WIDE, HIGH) and about[12 + 4] == 530 and about[21] == 3 and about[20] > 40, about
print("enlarged: the patch goes on, measured at the enlarged place, also with few certain readings")

# --- calm with readings as a camera logged them --------------------------------------
cam = ready(True); cam.picture(lambda x, y: 255 if 800 <= x < 812 else 20); r = random.Random(3); at = []
for i in range(150):
    real(200); cam.show(); xs = [x for y in (330, 341, 352) for x in range(442, 582) if gray(cam.last[y * W + x]) and cam.last[y * W + x] & 15 >= 13]; at.append(sum(xs) / len(xs) if xs else None)
assert None not in at[20:], "the second picture comes and goes"
steps = [abs(a - b) for a, b in zip(at[20:], at[21:])]; assert max(steps) < 4 and sum(steps) / len(steps) < .7, (max(steps), sum(steps) / len(steps))
cam = ready(True); cam.picture(picture); cam.live(16, 200, noise=0); count = []
for i in range(60): shot = cam.live(1, max(200 - 6 * i, 0), noise=0); count.append(sum(map(gray, shot)))
drop = [a - b for a, b in zip(count, count[1:])]; assert count[-1] == 0 and max(drop) < count[0] / 4, ("the second picture vanishes at once", max(drop), count[0])
print(f"calm: at most {max(steps):.1f} pixels from one turn to the next, and the pictures melt into one")

# --- smaller live view, other aspect, external screen -------------------------
for at, pic, number, frame in (((112, 60, 800, 533), (0, 0, WIDE, HIGH), 0, (W, H)), ((0, 53, 1024, 576), (0, 84, WIDE, 911), 0, (W, H)),
                               ((150, 0, 1620, 1080), (0, 0, WIDE, HIGH), 3, (1920, 1080)), ((0, 0, W, H), (405, 270, 810, 540), 0, (W, H))):
    cam = ready(True); cam.picture(picture); cam.screen(pic, at, number, frame); cam.pick("Patch Position", "Focus Point")
    for x, y in ((512, 341), (45, 45), (980, 640)):
        cam.point(x, y); b = box(cam.live(4, 300))
        assert at[0] * W // frame[0] <= b[0] and b[2] <= (at[0] + at[2]) * W // frame[0] + 1 and at[1] * H // frame[1] <= b[1] and b[3] <= (at[1] + at[3]) * H // frame[1] + 1, (at, b)
print("inside the picture in smaller, wider and external views")

# --- when there is nothing to show -------------------------------------------
cam = ready(True); cam.picture(picture); assert box(cam.live(3, 200))
def gone(change, back, what):
    change(); before = cam.redraws; shot = cam.show(2); assert before < cam.redraws and not any(shot), what
    cam.show(3); before = cam.redraws; cam.step(3); assert cam.redraws == before, what
    back(); assert box(cam.live(3, 200)), what
gone(lambda: cam.focus(1), lambda: cam.focus(2), "autofocus")
gone(lambda: cam.page_name("Playback"), lambda: cam.page_name("LV_STILL_MEDIUM"), "playback")
gone(lambda: cam.put(APP + 0x850, PAGE + 64), lambda: cam.put(APP + 0x850, PAGE), "page opening")
shot = cam.live(30, 200, sure=False); assert GRAY in shot and not shot[341 * W + 512], "blank wall"
cam.live(3, 200); assert GRAY in cam.show(30), "readings that never change"
cam.phase = False; assert GRAY in cam.show(30); cam.phase = True
cam.put(LIVE + 28, 0); shot = cam.live(3, 200); assert WHITE in shot and not shot[341 * W + 512], "no live picture"
cam.put(LIVE + 28, PIXELS); cam.live(3, 200); cam.choose("Focus Patch", 0); assert cam.word(LAYERS + 0x48 + 8) == 2 and any(cam.last)
assert not any(cam.show()), "the patch stays on the screen after switching off"
assert not cam.step(2) and cam.word(LAYERS + 0x48 + 8) == 1
cam.choose("Focus Patch", 1); assert box(cam.live(3, 200)), "on again"
# full layer: never the camera's own check for a fourth painter
cam = ready(True); cam.put(LAYERS + 0x48 + 8, 3); cam.step(3); assert not cam.redraws
print("hidden outside manual focus and live view, gray without a reading, layer given back when off")

# --- the camera's own peaking setting -----------------------------------------
cam = ready(); assert cam.value("Focus Peaking") == "Off"; cam.choose("Focus Peaking", 1); assert cam.peaking == 0
cam.peaking = 5; assert cam.value("Focus Peaking") == "On"; cam.choose("Focus Peaking", 0); assert cam.peaking == 0xFFFF
cam.step()
kept = dict(cam.files); cam = ready(files=kept); cam.peaking = 0xFFFF; cam.choose("Focus Peaking", 1); assert cam.peaking == 5
print("Focus Peaking: same value as the camera's menu, color kept over power-off")

# --- settings, log -------------------------------------------------------------
cam = ready(); cam.pick("Patch Style", "Split Image"); cam.pick("Patch Size", "Large"); cam.choose("Green When Sharp", 0); cam.pick("Patch Log", "On"); cam.choose("Focus Patch", 1)
cam.live(5, 120); cam.pick("Patch Log", "Save Now"); cam.step(2)
log = cam.files["\\fpSup\\RANGE.LOG"]; assert log[:4] == b"RFL3" and struct.unpack_from("<I", log, 12)[0] >= 4
again = Finder(files=cam.files).boot(); again.step(); assert [again.value(t) for t in TITLES] == ["On", "Split Image", "Large", "Face/Eye", "Normal", "Normal", "Off", "Off", "On"]
bad = dict(cam.files); bad["\\fpSup\\RANGE.CFG"] = bytes(48); again = ready(files=bad); assert again.value("Patch Size") == "Medium"
old = [0x32474652, 1, 2, 1, 1, 1, 1, 1, 1, 0, 7]             # as an earlier version left it, its eye crosshair on
again = ready(files={"\\fpSup\\RANGE.CFG": struct.pack("<11I", *old) + again_sum(old)}); assert (again.value("Patch Size"), again.value("Patch Style")) == ("Large", "Double Image")
print("settings and log kept on the card, older settings too, a broken file is ignored")

print("OK")
