"""Run HALO.BIN against the real 3.02 image in Unicorn.

usage: test_halation.py MAIN.bin HALO.BIN [install|off|glow|model|grey|sizes|full|card|conflict ...]
MAIN.bin is your own unpacked firmware; it is only read.
"""
from pathlib import Path
import ctypes
import math
import random
import sys

from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R4, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_D0

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "features"))
from feature_camera import SCRATCH, STACK, SVC, Camera as Common, check_file, check_menu, check_sites  # noqa: E402

CFG = "\\fpSup\\HALO.CFG"
CALL, ENCODER, PHOTO = 0xC0424AF0, 0xC042EA00, 0x60000000
NAMES = ["Off", "Soft", "Normal", "Strong"]
CLOSE, AROUND = (0, 34, 64, 104), (0, 26, 50, 84)


class Camera(Common):
    def __init__(self, room=0x2000000, **kw):
        super().__init__(**kw)
        self.stub(0xC042B240, lambda handle, *_: handle)
        # One memory, seen directly and through the cache.
        self.room = room
        self.memory = ctypes.create_string_buffer(room + 4096)
        host = (ctypes.addressof(self.memory) + 4095) & ~4095
        for view in (PHOTO, PHOTO + 0x80000000): self.cpu.mem_map_ptr(view, room, 7, host)
    def boot(self):
        super().boot(); self.work(); return self
    def work(self):
        while self.tasks: self.run_task()
    def value(self, title="Halation"): return super().value(title)
    def set(self, name):
        names = ["Off", "Soft", "Normal", "Strong"]                 # the list shows three of them
        while self.value() != name:
            now = names.index(self.value()); step = now + 1 if names.index(name) > now else now - 1
            self.pick("Halation", names[step]); self.work(); assert self.value() == names[step]
        return self
    def encode(self, width, height, address=PHOTO, end=ENCODER):
        """From the camera's call to the first instruction of its encoder."""
        cpu, sp = self.cpu, STACK - 0x100
        image = SCRATCH + 0x5100
        self.put(sp + 8, image, 0x77, 0x78); self.put(image, width, height, 0, 0, width, height, 0, address)
        kept = [0x4321 + i for i in range(9)]
        cpu.reg_write(UC_ARM_REG_SP, sp); cpu.reg_write(UC_ARM_REG_LR, 0x1111)
        for i, v in enumerate((5, 7777, 3)): cpu.reg_write(UC_ARM_REG_R0 + i, v)
        for i, v in enumerate(kept): cpu.reg_write(UC_ARM_REG_R4 + i, v)
        for i in range(16): cpu.reg_write(UC_ARM_REG_D0 + i, 0x2222 * (i + 1))
        self.flushes = 0
        cpu.emu_start(CALL, end)
        assert cpu.reg_read(UC_ARM_REG_PC) == ENCODER and cpu.reg_read(UC_ARM_REG_LR) == CALL + 8 and cpu.reg_read(UC_ARM_REG_SP) == sp
        assert [cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(3)] == [sp + 8, 7777, 3]
        assert [cpu.reg_read(UC_ARM_REG_R4 + i) for i in range(9)] == kept
        assert all(cpu.reg_read(UC_ARM_REG_D0 + i) == 0x2222 * (i + 1) for i in range(16))
    def shoot(self, rows, width):
        """Encode an image given as YUYV rows; guard zones around it stay whole."""
        guard, at = b"\xEE" * 4096, PHOTO + 4096
        self.cpu.mem_write(PHOTO, guard + b"".join(rows) + guard)
        self.encode(width, len(rows), at)
        out = bytes(self.cpu.mem_read(PHOTO, 2 * width * len(rows) + 8192))
        assert out[:4096] == guard == out[-4096:], "wrote outside the image"
        out = out[4096:-4096]
        return [out[2 * width * y:2 * width * (y + 1)] for y in range(len(rows))]


def paint(width, height, base=(30, 122, 129), boxes=()):
    """boxes: (x0, y0, x1, y1, (Y, Cb, Cr)) with even x."""
    line = lambda c, n: bytes((c[0], c[1], c[0], c[2])) * (n // 2)
    rows, cache = [], {}
    for y in range(height):
        on = tuple(b for b in boxes if b[1] <= y < b[3])
        if on not in cache:
            r = bytearray(line(base, width))
            for x0, _, x1, _, c in on: r[2 * x0:2 * x1] = line(c, x1 - x0)
            cache[on] = bytes(r)
        rows.append(cache[on])
    return rows


def rgb(row, x):
    x &= ~1; y, b, r = row[2 * x], row[2 * x + 1] - 128, row[2 * x + 3] - 128
    return y + 1.402 * r, y - .3441 * b - .7141 * r, y + 1.772 * b


WHITE = (255, 128, 128)


def t_install():
    check_file("Halation"); check_sites([(CALL, 8)])
    cam = Camera().boot(); check_menu(cam, ["Halation"]); assert cam.value() == "Off" and len(cam.journal) == 1
    for want in ("Soft", "Normal", "Strong", "Off"):
        cam.set(want); assert cam.value() == want
    cam.pick("Halation", "Normal"); assert cam.lines("Halation") == (["Soft", "Normal", "Strong"], 1)
    r = cam.row("Halation"); assert cam.call(cam.word(r + 16), cam.word(r + 28), 3) == 0xFFFFFFFF and cam.value() == "Normal"


def t_off():
    """Off, small pictures, other formats and broken descriptions pass through untouched."""
    cam = Camera().boot(); scene = paint(2400, 160, boxes=[(1000, 60, 1100, 90, WHITE)])
    assert cam.shoot(scene, 2400) == scene and cam.flushes == 0
    cam.set("Strong"); assert cam.shoot(scene, 2400) != scene and cam.flushes == 2
    for w, h, at in ((1920, 160, PHOTO), (2404, 160, PHOTO), (9608, 160, PHOTO), (2400, 0, PHOTO), (2400, 7200, PHOTO), (2400, 160, 0), (2400, 160, PHOTO + 2), (9520, 6328, 0x7F000000)):
        cam.encode(w, h, at); assert cam.flushes == 0
    plain = paint(2400, 160, (222, 128, 128)); assert cam.shoot(plain, 2400) == plain, "a bright sky that is not clipped"
    plain = paint(2400, 160, (90, 100, 150)); assert cam.shoot(plain, 2400) == plain


def t_glow():
    cam = Camera().boot(); W, H = 2400, 480; peak = []
    for name in NAMES[1:]:
        out = cam.set(name).shoot(paint(W, H, boxes=[(1160, 200, 1240, 280, WHITE)]), W)
        at = [rgb(out[240], 1240 + d) for d in range(2, 200)]
        r, g, b = (sum(v[i] for v in at[:4]) / 4 - rgb(paint(W, 1)[0], 0)[i] for i in range(3)); peak.append(r)
        assert r > 3 * g > 0 and g > b > -2, (r, g, b)
        smooth = [sum(v[0] for v in at[i:i + 12]) / 12 for i in range(0, 180, 6)]
        assert all(a >= b - .8 for a, b in zip(smooth, smooth[1:])), "fades without a ring"
        assert out[240][2 * 1340:] == paint(W, 1)[0][2 * 1340:], "nothing further than ten cells"
        assert all(min(rgb(out[y], x)) > 252 for y in range(210, 270, 7) for x in range(1170, 1230, 6)), "the light stays white"
        left = [rgb(out[240], 1158 - d)[0] for d in range(0, 80, 2)]; right = [rgb(out[240], 1240 + d)[0] for d in range(0, 80, 2)]
        assert max(abs(a - b) for a, b in zip(left, right)) < 4, "even on both sides"
    assert peak[0] * 1.5 < peak[1] and peak[1] * 1.3 < peak[2]; print("   red added at the edge:", *["%.0f" % p for p in peak])
    # A small lamp glows about as much wherever it falls on the grid of cells.
    amount = []
    for dx in range(0, 8, 2):
        out = cam.shoot(paint(W, H, boxes=[(1200 + dx, 200 + dx, 1206 + dx, 206 + dx, WHITE)]), W)
        amount.append(sum(rgb(out[y], x)[0] - rgb(paint(W, 1)[0], 0)[0] for y in range(150, 256, 3) for x in range(1150, 1256, 2)))
    assert max(amount) < 1.2 * min(amount), amount
    # A red sign is a light for red-sensitive film although its brightness is low; a blue one is not.
    red, blue = ((y, b, r) for y, b, r in ((92, 78, 244), (45, 246, 96)))
    assert cam.shoot(paint(W, H, boxes=[(1160, 200, 1240, 280, red)]), W)[240][2 * 1250] > 34
    dark = paint(W, H, boxes=[(1160, 200, 1240, 280, blue)]); assert cam.shoot(dark, W) == dark


def model(rows, W, strength):
    """The same glow written down plainly, without the module's shortcuts."""
    H = len(rows); C = 8 * math.ceil(max(W, H) / 2400); nx, ny = math.ceil(W / C), math.ceil(H / C)
    clip = lambda v: max(0, min(255, v))
    lift = lambda v: 1.08 * v / (v + .08); light = {}
    for j in range(ny):
        ys = [y for y in range(j * C + C // 16, min(H, j * C + C), C // 8)]
        for i in range(nx):
            xs = range(i * C, min(W, i * C + C)); total = 0
            for y in ys:
                for x in xs: total += max(0, clip(rows[y][2 * x] + math.floor((rows[y][4 * (x // 2) + 3] - 128) * 90 / 64)) - 223) ** 2
            f = total / (len(xs) * len(ys) * 1024) if ys else 0; light[i, j] = f
    near, far = (10, 5, 1), (27, 26, 22, 18, 13, 9, 6, 4, 2, 1)
    def node(i, j, k, whole):
        n = len(k); return sum(light.get((i + a, j + b), 0) * k[a if a >= 0 else -1 - a] * k[b if b >= 0 else -1 - b] for a in range(-n, n) for b in range(-n, n)) / whole ** 2
    nodes = [[lift(node(i, j, near, 32)) * CLOSE[strength] + lift(node(i, j, far, 256)) * AROUND[strength] for i in range(nx + 1)] for j in range(ny + 1)]
    out = []
    for y in range(H):
        j, v = y // C, (y % C + .5) / C; line = []
        for x in range(W):
            i, u = x // C, (x % C + .5) / C
            g = (nodes[j][i] * (1 - u) + nodes[j][i + 1] * u) * (1 - v) + (nodes[j + 1][i] * (1 - u) + nodes[j + 1][i + 1] * u) * v
            red = clip(rows[y][2 * x] + 1.40625 * (rows[y][4 * (x // 2) + 3] - 128)); line.append(g * (255 - red) / 256)
        out.append(line)
    return out


def t_model():
    """Every pixel of a random scene agrees with the plain model."""
    rnd = random.Random(4); worst = [0, 0, 0]
    for W, H, strength in ((2400, 100, 3), (2408, 84, 2)):
        boxes = []
        for _ in range(14):
            x, y = 2 * rnd.randrange(W // 2 - 60), rnd.randrange(H)
            boxes.append((x, y, x + 2 * rnd.randrange(1, 40), y + rnd.randrange(1, 50), (rnd.randrange(120, 256), rnd.randrange(100, 156), rnd.randrange(110, 200))))
        rows = paint(W, H, (40, 120, 136), boxes); out = Camera().boot().set(NAMES[strength]).shoot(rows, W); want = model(rows, W, strength)
        for y in range(H):
            for x in range(W):
                p = 2 * x; d = out[y][p] - min(255, rows[y][p] + want[y][x] * .47); worst[0] = max(worst[0], abs(d))
                if not x & 1:
                    g = (want[y][x] + want[y][x + 1]) / 2
                    for c, k in ((1, -.231), (3, .378)):
                        worst[c // 2 + 1] = max(worst[c // 2 + 1], abs(out[y][p + c] - max(0, min(255, rows[y][p + c] + g * k))))
    print("   largest difference from the model, Y Cb Cr:", *["%.2f" % v for v in worst]); assert max(worst) < 1.4


def t_grey():
    """Black and white photos stay black and white."""
    cam = Camera().boot().set("Strong")
    out = cam.shoot(paint(2400, 300, (30, 128, 128), [(1160, 100, 1240, 180, WHITE)]), 2400)
    assert out[140][2 * 1244] > 45 and all(set(r[1::2]) == {128} for r in out)
    out = cam.shoot(paint(2400, 300, (30, 128, 128), [(0, 0, 2400, 40, (60, 110, 140)), (1160, 100, 1240, 180, WHITE)]), 2400)
    assert out[140][2 * 1244 + 3] > 136 and out[140][2 * 1244 + 1] < 124


def t_sizes():
    """Strips of every photo width; the glow covers the same part of the picture."""
    reach = {}
    for w in (9520, 8424, 6328, 6240, 4768, 4160, 3840, 2552):
        c = 8 * math.ceil(w / 2400); h = 26 * c; mid = w // 16 * 8
        out = Camera().boot().set("Strong").shoot(paint(w, h, boxes=[(mid - 2 * c, 11 * c, mid + 2 * c, 15 * c, WHITE)]), w)
        y = [out[13 * c][2 * x] for x in range(mid + 2 * c, w)]; edge = y[0] - 30
        reach[w] = next(i for i, v in enumerate(y) if v - 30 < edge / 2) / c; assert edge > 20 and y[-1] == 30, (w, edge)
        edge_lamp = Camera().boot().set("Strong").shoot(paint(w, 40, boxes=[(0, 0, 40, 9, WHITE), (w - 40, 30, w, 40, WHITE)]), w)
        assert edge_lamp[4][2 * 44] > 34 and edge_lamp[35][2 * (w - 46)] > 34, w
    print("   half width in cells:", reach); assert max(reach.values()) < 1.35 * min(reach.values())


def t_full():
    """The largest photo, 9520 x 6328, and how much work it is."""
    w, h = 9520, 6328; cam = Camera(room=0x8000000).boot().set("Strong"); lit = b"\xff\x80\xff\x80"
    dark = b"\x1e\x78\x1e\x82" * (w // 2); some = bytearray(dark)
    for x in range(400, w, 1200): some[2 * x:2 * x + 320] = lit * 80
    for y in range(h): cam.cpu.mem_write(PHOTO + 2 * w * y, bytes(some) if y % 1000 < 160 else dark)
    cam.cpu.mem_write(PHOTO + 2 * w * h, b"\xEE" * 4096); cam.encode(w, h)
    assert bytes(cam.cpu.mem_read(PHOTO + 2 * w * h, 4096)) == b"\xEE" * 4096
    line = bytes(cam.cpu.mem_read(PHOTO + 2 * w * 80, 2 * w)); assert line[2 * 566] > 60 and line[2 * 900] in (30, 31)
    last = bytes(cam.cpu.mem_read(PHOTO + 2 * w * (h - 1), 2 * w)); assert last[2 * 440] > 30


def t_card():
    cam = Camera().boot().set("Normal"); saved = cam.files[CFG]; assert len(saved) == 12
    assert Camera(files={CFG: saved}).boot().value() == "Normal"
    for i in range(12):
        bad = bytearray(saved); bad[i] ^= 0x15; assert Camera(files={CFG: bytes(bad)}).boot().value() == "Off"
    late = Camera(files={CFG: saved}); Common.boot(late); late.set("Soft"); assert late.value() == "Soft"


def t_conflict():
    cam = Camera(conflict=CALL).boot(); assert not cam.rows and not cam.tasks and cam.image() == Camera().image()


if __name__ == "__main__":
    for part in sys.argv[3:] or ["install", "off", "glow", "model", "grey", "sizes", "full", "card", "conflict"]:
        globals()["t_" + part](); print("ok", part)
