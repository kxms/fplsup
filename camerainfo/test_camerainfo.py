"""usage: test_camerainfo.py MAIN.bin INFO.BIN DATA.bin [CROP.BIN]

The camera's own code makes all its settings (c0079050) and asks for the
development of photos (c0427b68). With CROP.BIN, built from the same folder, the
part of the sensor it chooses for a 1.17x photo has to be in the report.
"""
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from feature_camera import *  # noqa: E402,F403
from unicorn import UC_HOOK_CODE, UcError  # noqa: E402
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0  # noqa: E402

DATA = Path(sys.argv[3]).read_bytes()
MANAGER, BLOCK, JOB = 0xC31AB180, SCRATCH + 0x20000, SCRATCH + 0x24000
PRIVATE = re.compile(r"(?i)copyright|photograph|serial|owner|memo|file|reel|cameraid|name|timezone|date(?!time)|language|lensid|lenscolorshading|address|factory")


class Info(Camera):
    def __init__(self, **kw):
        super().__init__(**kw)
        self.cpu.mem_write(0xC2F06A00, DATA)
        self.stub(0xC0021B20, lambda *a: 0x99); self.stub(0xC0021B60, lambda *a: BLOCK)
        self.cpu.mem_write(BLOCK, bytes(0x800)); self.at_work()
    def at_work(self, w=9520, h=6328, ratio=2, zoom=100):
        self.put(BLOCK + 0x1C, w, h); self.put(BLOCK + 0x3C, ratio); self.put(BLOCK + 0x594, zoom, 100); self.put(BLOCK + 0x5B8, 100, 100)
    def settings(self):
        """The camera makes its settings as at power-on."""
        for a in (0xC0011100, 0xC0011130, 0xC0010150): self.stub(a, lambda *x: 0)     # error checks, a lock
        for a in (0xC0010298, 0xC00102D0): self.stub(a, lambda *x: 0)                 # its guard
        self.put(0xC31C8E98, MANAGER); self.call(0xC0079050, MANAGER, SCRATCH + 0x28000)
        # FocusAreaSize asks for the store of all settings, which starts its tasks at the first use: long done on a camera.
        try: self.call(0xC00B19E8, 0, MANAGER)
        except UcError: pass
        return self
    def develop(self, w, h, raw=(9520, 6328), zoom=(0, 0)):
        given = JOB + 0x200; out = JOB + 0x400
        self.cpu.mem_write(JOB, bytes(0x800))
        for f in (0xC03D9880, 0xC03D9AF0, 0xC03C8058, 0xC03D9A88, 0xC0428010): self.stub(f, lambda *a: 0)
        self.put(given, raw[0] + 16, raw[1] + 16, 8, 8); self.put(given + 0x18, *zoom)
        self.put(JOB, given); self.put(JOB + 0x14, w, h); self.put(JOB + 112, 16, 14)
        done = []
        def stop(cpu, *_): done.append(bytes(cpu.mem_read(out, 0x80))); cpu.reg_write(UC_ARM_REG_PC, 0xC0427BCC); cpu.emu_stop()
        hook = self.cpu.hook_add(UC_HOOK_CODE, stop, None, 0xC0427BCC, 0xC0427BCC)
        try: self.call(0xC0427B68, JOB, out)
        except AssertionError: assert done
        self.cpu.hook_del(hook); assert struct.unpack_from("<H", done[0], 110) == (1,)
        return struct.unpack_from("<4H", done[0], 70)
    def save(self, name="INFO0.TXT"):
        self.choose_now(); assert self.value("Report") == "Saving"
        while self.tasks: self.run_task()
        assert self.value("Report") == name, self.value("Report")
        return self.files["\\fpSup\\" + name].decode("ascii")
    def choose_now(self):
        r = self.row("Report"); assert self.call(self.word(r + 16), self.word(r + 28), 1) == 0


check_file("Camera Info")
check_sites([])                 # c0427bc4 is where the Crop module goes on to: with it below
cam = Info().boot(); check_menu(cam, ["Report"]); assert cam.value("Report") == "Not Saved" and [(a, n) for a, n, _ in cam.journal] == [(0xC0427BC4, 8)]
print("one row, one place in the camera's code")

cam.settings(); at = {}
for off in range(8, 0x1DC4, 4):
    table = cam.word(MANAGER + off + 12)
    if 0xC0730000 <= table < 0xC0760000 and cam.word(cam.word(table + 4)) == 0xC0724AF8:
        n = cam.text(cam.word(cam.word(table + 4) + 4)); assert n.startswith("MenuItem"), n; at[n[8:]] = MANAGER + off
print(len(at), "settings made by the camera"); assert len(at) > 200
text = cam.save(); body = text.split("[Camera settings]\r\n")[1].splitlines(); got = dict(l.split(" = ") for l in body)
assert len(got) > 200 and len(body) - len(got) == 7 + 5 and all(re.fullmatch(r"-?\d+(/-?\d+)?", v) for v in got.values())         # 8 FunctionButton, 6 TouchFunctionTouch
assert not [n for n in got if PRIVATE.search(n)], [n for n in got if PRIVATE.search(n)]
assert all(n in got for n in "ZoomRatio ZoomStep AspectRatio StillImageSize_w91c1 StillQuality StillDNGQuality CropMode ScaleType LensDistortion LensDiffraction EisSupport DriveMode ExpMode Iso ShutterSpeed ColorMode FaceDetectMode FocusMode_w91c1".split()), sorted(at)
print(len(got), "of them in the report; left out:", ", ".join(sorted(set(at) - set(got))))

# The camera's own functions change some: the report follows
api = cam.word(0xC31C8E98); holder = SCRATCH + 0x2A000; cam.put(holder, api)
def store(name): t = cam.word(at[name] + 12); n = cam.call(cam.word(t + 0x1C), at[name]); return cam.call(cam.word(t + 0x18), at[name], 0 if n == 1 else 0xFFFF)
for name, value in (("ZoomRatio", 153), ("AspectRatio", 5), ("StillDNGQuality", 3), ("ColorModeContrust", -4)):
    t = cam.word(at[name] + 12); n = cam.call(cam.word(t + 0x1C), at[name]); cam.call(cam.word(t + 0x2C), at[name], value, 0 if n == 1 else 0xFFFF)
cam.put(store("ShutterSpeed"), 1, 125)
marked = []
for name in at:                                         # what the user wrote, or where and when, never gets near it
    if PRIVATE.search(name) and name[:7] != "Factory" and cam.call(cam.word(cam.word(at[name] + 12) + 0x1C), at[name]):
        try: cam.cpu.mem_write(store(name), b"\x5A"); marked.append(name)
        except UcError: assert "LensColorShading" in name, name      # kept by lens, and there is none
assert len(marked) > 15, marked
again = cam.save("INFO1.TXT"); now = dict(l.split(" = ") for l in again.split("[Camera settings]\r\n")[1].splitlines())
assert {k: v for k, v in now.items() if got[k] != v} == {"ZoomRatio": "153", "AspectRatio": "5", "StillDNGQuality": "3", "ColorModeContrust": "-4", "ShutterSpeed": "1/125"}, {k: v for k, v in now.items() if got[k] != v}
assert "Z" not in re.sub(r"[A-Za-z]{2,}", "", again)
print("changed values are in it, private ones never")

for i in range(10):
    cam.at_work(6240, 4144, 2, 153); w, h, x, y = cam.develop(6240 - 16 * i, 4144)
photos = cam.save("INFO2.TXT").split("[Photos]\r\n")[1].split("\r\n\r\n")[0].splitlines()
assert photos[0] == "Since power-on: 10" and len(photos) == 9 and photos[-1].startswith(f"Photo 10: 6096x4144 from {w - 16}x{h - 14} at {x},{y} of 9536x6344, left out 0,0, ratio 2, zoom 153, percent 100, shape "), photos
assert all(995 <= int(p.rsplit(" ", 1)[1]) <= 1005 for p in photos[1:]); assert "Photo size = 6240x4144\r\nRatio = 2\r\nFilm = 0\r\nZoom = 153/100" in cam.files["\\fpSup\\INFO2.TXT"].decode()
print("the last eight photos:", photos[-1])

full = Info(files={f"\\fpSup\\INFO{i}.TXT": b"x" * 40 for i in range(12)}).boot(); full.save("INFO12.TXT"); assert full.files["\\fpSup\\INFO3.TXT"] == b"x" * 40
none = Info(); none.spare = 0; none.boot(); none.choose_now(); assert none.value("Report") == "No Memory" and not none.tasks
taken = Info(conflict=0xC0427BC4).boot(); assert not taken.rows
print("files are never replaced; no memory, no file")

if len(sys.argv) > 4:
    CURVES = {0xC2F3D428: (854, 179, 162, 106), 0xC2F3D440: (764, 179, 252, 106), 0xC2F3D458: (854, 257, 162, 106), 0xC2F3D470: (764, 257, 252, 106)}    # as in crop/test_crop.py
    class Both(Info):
        def claim(self, svc, a, n, stock):
            if a not in CURVES: return super().claim(svc, a, n, stock)
            self.put(a, *CURVES[a]); return 0
    both = Both(); blob = Path(sys.argv[4]).read_bytes(); place = 0xC5100000; h = struct.unpack_from("<12I", blob)
    both.cpu.mem_write(place, blob + bytes(h[3] - len(blob))); both.boot(); own, state = both.rows[:], both.state
    path = SCRATCH + 0x100; assert both.call(place + h[4], place, SVC, path) == 0
    home = both.rows[len(own):]; assert len(home) == 5
    r = both.row("1.17x Crop"); arg = both.word(r + 28); both.call(both.word(r + 12), arg); assert both.call(both.word(r + 16), arg, 2) == 0     # a place among the first three
    both.tasks.clear(); w, h, x, y = both.develop(8112, 5392); assert (w - 16, h - 14, x, y)[0] == 8112
    text = both.save(); assert "1.17x Crop = for 16:9\r\n" in text and f"Photo 1: 8112x5392 from {w - 16}x{h - 14} at {x},{y} of 9536x6344" in text, text[:900]
    print("behind the Crop module:", next(l for l in text.splitlines() if l.startswith("Photo 1")))
    if "-v" in sys.argv: print(text)
print("OK")
