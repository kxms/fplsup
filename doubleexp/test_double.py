"""Run DOUBLE.BIN against the real 3.02 image in Unicorn.

usage: test_double.py MAIN.bin DOUBLE.BIN DATA.bin [install|menu|maths|speed|pair|ends|memory|composite|races|chain ... OTHER.BIN ...]
MAIN.bin and DATA.bin (the data section, at c2f06a00) are your own unpacked
firmware; they are only read. Allocator, memory layouts, picture lists, the
shot encoder's loop and the orientation are the camera's own code; only the
JPEG hardware, the card and the clock are replaced.
"""
import ctypes
import math
import mmap
from pathlib import Path
import random
import struct
import sys

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT.parent / "features"))
import feature_camera as fc  # noqa: E402
from feature_camera import SCRATCH, SVC, MAIN  # noqa: E402
from unicorn import UC_HOOK_CODE  # noqa: E402
from unicorn.arm_const import UC_ARM_REG_LR  # noqa: E402

DATA = Path(sys.argv[3]).read_bytes()
SITES = ((0xC001D038, 8), (0xC001CE88, 8), (0xC037DC5C, 8))
YUV, RAW, JPEG, RAW_SUB = 9, 10, 11, 14
SHOT, PAIR, LISTS, SET, FAKE, GYRO, PARAMS = [SCRATCH + 0x2000 + 0x2000 * i for i in range(7)]
MODE = 0xC3073D28
FRAME = 105511536                       # one 14 bit RAW
NEXT = "Next Photo"


class Camera(fc.Camera):
    def __init__(self, **k):
        super().__init__(**k)
        cpu = self.cpu
        cpu.mem_write(0xC2F06A00, DATA)
        cpu.mem_unmap(0xD0000000, 0x8000000)
        self.dram = mmap.mmap(-1, 0x80000000)               # one memory, seen directly and through the cache
        self.view = ctypes.c_char.from_buffer(self.dram); host = ctypes.addressof(self.view)
        cpu.mem_map_ptr(0x40000000, 0x80000000, 7, host)
        cpu.mem_map_ptr(0xD0000000, 0x2FF00000, 7, host + 0x10000000)    # cached view of 50000000-7ff00000
        self.clock, self.refreshed, self.asserts, self.shots = 100, [], 0, 0
        def assertion(file, line, *a):
            self.asserts += 1
            raise AssertionError(f"firmware stops at {self.text(file)} {line}, called from {self.cpu.reg_read(UC_ARM_REG_LR):x}")
        self.stub(0xC0011100, assertion); self.stub(0xC0011130, assertion)
        seen = set()                                        # singletons count as built, but the layouts are needed
        def guard(g, *a): new = 0xC3073D54 <= g < 0xC3075000 and g not in seen; seen.add(g); return int(new)
        self.stub(0xC0013090, guard)
        for a in (0xC0019DC0, 0xC001A048, 0xC001A288, 0xC001E328, 0xC001E3C8): self.stub(a, lambda *a: 0)      # logs
        self.stub(0xC0029120, lambda out, *a: self.put(out, 5, self.clock))
        self.stub(0xC0365340, lambda *a: GYRO)
        self.stub(0xC0203B70, lambda *a: PARAMS)
        self.stub(SVC + 0x1000 + 60, lambda s, i, *a: self.refreshed.append(i))      # +68
        self.stub(SVC + 0x1000 + 64, lambda *a: len(self.rows))
        self.stub(SVC + 0x1000 + 68, lambda s, i, *a: self.rows[i])
        self.put(GYRO + 0x30, 1); self.turn(0)
        self.call(0xC001D958); self.put(MODE, 13, 13, 0)    # the 15 heaps, laid out for photos
        self.call(0xC001CDF8); assert self.word(MODE) == 0
        self.encoded = []
        self.stub(0xC042EB38, lambda *a: 0)
        self.stub(0xC042EEA8, self.hardware)
        self.stub(FAKE + 0x100, lambda *a: 0)

    def turn(self, position): self.put(GYRO + 0xC + 0x18, position)
    def status(self):
        r = self.row("Double Exposure"); self.call(self.word(r + 12), self.word(r + 28))      # the page is drawn
        return self.text(self.word(self.row(NEXT) + 8))
    def on(self, v=1): self.choose("Double Exposure", v)
    def press(self, title): r = self.row(title); assert self.call(self.word(r + 24), self.word(r + 28)) == 0

    # memory, through the camera's allocator
    def heap(self, n): return self.call(0xC001CF78, n)
    def alloc(self, n, size, align=64):
        self.call(0xC001CFD8, self.heap(n), SCRATCH + 0x1800, size, align, 0, 0)
        return self.word(SCRATCH + 0x1800)
    def free(self, n, at): self.call(0xC001D2B8, self.heap(n), at)
    def blocks(self, n):
        """(address, size) of everything a heap has handed out."""
        out, b = [], self.word(self.heap(n) + 8 + 4)
        while b:
            assert self.word(b) == 0xDEADBEEF, "broken block list"
            if self.word(b + 0x18): out.append((b + self.word(b + 0x10) + 64, self.word(b + 4)))   # all but the two ends
            b = self.word(b + 0xC)
        return out

    def hardware(self, jpeg, params, result, *a):
        image = self.word(jpeg)
        w, h, at = self.word(image), self.word(image + 4), self.word(image + 0x1C) - 0x40000000
        self.encoded.append(self.dram[at:at + 2 * w * h])
        self.put(result, 0, w * h // 4); return 0               # done, and the size of the JPEG

    def shoot(self, pics, kind=0, bracket=0, fmt=0, tiled=0):
        """Put [(w, h, bytes), ...] where development leaves it, then run the camera's shot encoder c037db08."""
        self.put(PARAMS + 0x40 + 0x30, fmt)
        yuv = self.alloc(YUV, sum(2 * w * h + 64 for w, h, _ in pics) + 4096)
        raw = self.alloc(RAW, FRAME, 1024); assert yuv and raw
        for a, n in ((SET, 0x400), (SHOT, 0x1200), (LISTS, 0x800)): self.cpu.mem_write(a, bytes(n))
        at, places, sizes = (yuv + 63) & ~63, [], LISTS + 0x400
        for i in range(4):
            entry = SET + 0x4C * i
            if i < len(pics):
                w, h, data = pics[i]; places.append((at - 0x40000000, len(data)))
                self.dram[at - 0x40000000:at - 0x40000000 + len(data)] = data
                self.put(entry, w, h, 0, 0, w, h, 0, at, 0, tiled, 0, 0); at += (len(data) + 63) & ~63
            self.put(entry + 0x30, 0, 0, 1000000, 0, 4, 0, 5)
            self.put(sizes + 8 * i, int(i < len(pics)), 1)          # wanted by the file format
        dng, jpeg, none = LISTS, LISTS + 0x100, LISTS + 0x200
        self.put(dng, 0, 0, 1, sizes, sizes, 0xC2E4A120); self.put(dng + 0x60, SET, SET)
        self.put(jpeg, 0, 0, 0, sizes, sizes, 0xC2E4A4B0, SET, SET)
        self.put(none, 0, 0, 3, sizes, sizes, 0xC2E4A4B0, SET, SET)
        self.put(PAIR, *((dng, jpeg), (dng, none), (jpeg, none))[fmt], FAKE)
        self.put(FAKE + 0x18, FAKE + 0x100); self.put(FAKE + 0x200, 0, 0, 0, 0)
        self.put(SHOT + 4, kind); self.put(SHOT + 0x138, PAIR); self.put(SHOT + 0xFD0, 0x67700000)
        self.put(SHOT + 0x1B8, bracket); self.put(SHOT + 0x10FC, self.shots); self.shots += 1
        self.encoded = []
        self.call(0xC037DB08, FAKE + 0x200, SHOT)
        self.free(YUV, yuv); self.free(RAW, raw)
        return [self.dram[a:a + n] for a, n in places]


rng = random.Random(7)
def noise(w, h, seed): return w, h, random.Random(seed).randbytes(2 * w * h)
def tall(w, h, seed): return w, h, noise(w, 8, seed)[2] * (h // 8)
def small(seed): return [noise(640, 426, seed), noise(160, 120, seed + 1), noise(640, 480, seed + 2)]
def data(pics): return [p[2] for p in pics]


def model(a, b, how):
    """The same blend in ordinary floating point, two pixels at a time."""
    ya, yb = (a[0], a[2]), (b[0], b[2]); pa, pb = (sum(ya) + 1) >> 1, (sum(yb) + 1) >> 1
    if how == 2:
        c = b if pb > pa else a
        return max(a[0], b[0]), c[1], max(a[2], b[2]), c[3]
    k = math.sqrt(2) if how else 1.0
    y = [k * math.sqrt((p * p + q * q) / 2) for p, q in zip(ya, yb)]
    m, over, c = (pa * pa + pb * pb) / 2, .75 * sum(max(0, v - 255) for v in y) / 2, []
    for i in (1, 3):
        v = k * (pa * (a[i] - 128) + pb * (b[i] - 128)) / 2 / math.sqrt(m) if m else 0
        v = max(-128, min(127, v)); c.append(math.copysign(max(0, abs(v) - over), v) + 128)
    return min(255, y[0]), c[0], min(255, y[1]), c[1]


def blend(cam, how, a, b):
    at, first = 0x57000000, 0x58000000          # in the free part of the YUV memory
    cam.cpu.mem_write(at, a); cam.cpu.mem_write(first, b)
    k = struct.unpack("<I", struct.pack("<f", math.sqrt(2) if how else 1))[0]
    if how == 2: cam.call(cam.fn("double_lighten"), at, first, len(a) // 16)
    else: cam.call(cam.fn("double_light"), at, first, len(a) // 16, k)
    return bytes(cam.cpu.mem_read(at, len(a)))


def install():
    fc.check_file("Double Exposure"); fc.check_sites(SITES[1:])      # the first is the allocator, which others call
    assert struct.unpack_from("<I", fc.BLOB, 12)[0] <= 12288
    stock = Camera().image()[:0xCF0000]
    cam = Camera().boot()
    assert sorted((a, n) for a, n, _ in cam.journal) == sorted(SITES)
    changed = [0xC0000000 + i for i, (x, y) in enumerate(zip(cam.image()[:0xCF0000], stock)) if x != y]
    assert changed and all(any(a <= c < a + n for a, n in SITES) for c in changed)
    fc.check_menu(cam, ["Double Exposure", "Exposure Blend", NEXT])
    for a, n in SITES:                          # one taken place: no rows, nothing changed
        other = Camera(conflict=a).boot()
        assert not other.rows and other.image()[:0xCF0000] == stock
    print("install: 3 places of 8 bytes, stock when one is taken")


def menu():
    path = "\\fpSup\\DOUBLE.CFG"
    cam = Camera().boot(); cam.run_task()
    assert cam.status() == "Off"
    for v in (2, 1, 0, 2): cam.choose("Exposure Blend", v)
    while cam.tasks: cam.run_task()
    saved = cam.files[path]; assert len(saved) == 12
    cam.on(); assert cam.status() == "1st of 2" and cam.refreshed
    for fmt in (2, 1): cam.put(PARAMS + 0x70, fmt); assert cam.status() == "Use DNG+JPEG"
    cam.put(PARAMS + 0x70, 0); cam.on(0); assert cam.status() == "Off"
    r = cam.row("Exposure Blend"); assert cam.call(cam.word(r + 16), cam.word(r + 28), 3) == 0xFFFFFFFF
    def start(file):
        c = Camera(files={path: file}).boot(); c.run_task(); r = c.row("Exposure Blend")
        assert c.status() == "Off"              # never on after a start
        return c.call(c.word(r + 12), c.word(r + 28))
    assert start(saved) == 2
    for bad in (saved[:8], saved[:4] + b"\3" + saved[5:], bytes(12), saved[:11] + bytes([saved[11] ^ 1])): assert start(bad) == 0
    print("menu: rows, texts, settings file; Off after every start")


def maths():
    cam = Camera().boot()
    pairs = [(p, q) for p in range(256) for q in range(256)]
    p, q = (bytes(v for x in pairs for v in (x[i], 128, x[i], 128)) for i in (0, 1))
    a, b = noise(512, 128, 1)[2], noise(512, 128, 2)[2]
    for how in range(3):
        out, worst = blend(cam, how, p, q), [0, 0]          # every pair of greys
        assert set(out[1::2]) == {128}, "grey must stay grey"
        assert blend(cam, how, q, p) == out, "the order must not matter"
        for x, y, z in ((p, q, out), (a, b, blend(cam, how, a, b))):
            for i in range(0, len(z), 4):
                want = model(x[i:i + 4], y[i:i + 4], how)
                for j in range(4): worst[j & 1] = max(worst[j & 1], abs(z[i + j] - want[j]))
        print(f"maths {('average', 'add', 'lighten')[how]}: Y within {worst[0]:.2f}, C within {worst[1]:.2f}")
        assert worst[0] <= .51 and worst[1] <= 2
    same = blend(cam, 0, a, a)
    assert same[::2] == a[::2] and max(abs(x - y) for x, y in zip(same, a)) <= 1        # the mean of equals
    assert blend(cam, 2, a, a) == a
    black = bytes((0, 128)) * (len(a) // 2); white = bytes((255, 128)) * (len(a) // 2)
    lit = blend(cam, 1, a, black); assert max(abs(x - y) for x, y in zip(lit[::2], a[::2])) <= 1     # nothing added
    assert blend(cam, 1, black, black) == black and blend(cam, 1, white, white) == white
    assert set(blend(cam, 1, white, a)[::2]) == {255}


def speed():
    cam = Camera().boot(); a, b = noise(1024, 64, 3)[2], noise(1024, 64, 4)[2]
    for name, how in (("average", 0), ("add", 1), ("lighten", 2)):
        n = [0]; h = cam.cpu.hook_add(UC_HOOK_CODE, lambda *_: n.__setitem__(0, n[0] + 1))
        blend(cam, how, a, b); cam.cpu.hook_del(h)
        print(f"speed {name}: {n[0] / 65536:.1f} instructions a pixel, {n[0] / 65536 * 9520 * 6328 / 1e6:.0f} million a 61 MP photo")
    w, h = 9520, 6328                           # a whole photo, previews included
    cam.on(); one, two = [tall(w, h, 5)] + small(5)[1:], [tall(w, h, 6)] + small(6)[1:]
    assert cam.shoot(one) == data(one)
    (at, size), = cam.blocks(RAW)
    assert 0x6D000800 < at and at + size < 0x80000000 and size >= 2 * w * h, (hex(at), hex(size))
    out, row = cam.shoot(two), 2 * w * 8
    assert out[0] == blend(cam, 0, two[0][2][:row], one[0][2][:row]) * (h // 8) and not cam.blocks(RAW)
    assert out[1:] == [blend(cam, 0, y, x) for x, y in zip(data(one)[1:], data(two)[1:])]
    print(f"speed: a 61 MP pair, first photo at {at:08x}, {size / 1e6:.0f} MB, given back afterwards")


def pair():
    cam = Camera().boot()
    a, b, c = small(10), small(20), small(30)
    assert cam.shoot(a) == data(a) and not cam.blocks(RAW)          # Off: as shipped
    for how in range(3):
        cam.choose("Exposure Blend", how); cam.on()
        assert cam.shoot(a) == data(a) and cam.status() == "2nd of 2"
        assert cam.encoded == data(a)                               # each picture encoded once
        want = [blend(cam, how, y, x) for x, y in zip(data(a), data(b))]
        assert cam.shoot(b) == want and cam.encoded == want and cam.status() == "1st of 2" and not cam.blocks(RAW)
        assert cam.shoot(c) == data(c) and cam.status() == "2nd of 2"
        cam.press(NEXT); assert cam.status() == "1st of 2" and not cam.blocks(RAW)
        assert cam.shoot(b) == data(b); cam.on(0)
        assert cam.status() == "Off" and not cam.blocks(RAW) and cam.shoot(c) == data(c)
    cam.choose("Exposure Blend", 0); cam.on()                       # odd sizes: the last pixels too
    p, q = [noise(38, 5, 1)], [noise(38, 5, 2)]
    cam.shoot(p); out = cam.shoot(q)[0]
    pad = lambda d: d + bytes(-len(d) % 16)
    assert out == blend(cam, 0, pad(q[0][2]), pad(p[0][2]))[:380]
    cam.shoot(a); stay = cam.alloc(RAW, FRAME, 1024) - 0x40000000   # RAW data in memory stays as it is
    mark = rng.randbytes(1 << 20); cam.dram[stay:stay + len(mark)] = mark
    cam.shoot(b); assert cam.dram[stay:stay + len(mark)] == mark
    print("pair: first photo untouched, second blended in all three ways, then a new pair")


def ends():
    cam = Camera().boot(); cam.on()
    a, b = small(40), small(50); cam.shoot(a); merged = cam.shoot(b); assert merged != data(b)
    def later(s): cam.clock += s
    for change, back in ((lambda: cam.turn(5), lambda: cam.turn(0)), (lambda: cam.turn(3), lambda: cam.turn(0)),
                         (lambda: later(601), lambda: 0)):
        cam.shoot(a); change(); assert cam.shoot(b) == data(b) and cam.status() == "2nd of 2"   # a first photo itself
        assert cam.shoot(a) != data(a) and cam.status() == "1st of 2"; back()
    cam.shoot(a); later(600); assert cam.shoot(b) == merged
    cam.shoot(a); later(601); assert cam.status() == "1st of 2" and not cam.blocks(RAW)         # seen in the menu
    for other in ([noise(640, 480, 1)] + b[1:], [noise(426, 640, 1)] + b[1:], b[:2], [noise(320, 200, 1)] + b[1:]):
        cam.shoot(a); assert cam.shoot(other) == data(other) and cam.status() == "2nd of 2" and len(cam.blocks(RAW)) == 1
        cam.press(NEXT)
    cam.shoot(a); assert cam.shoot(b, fmt=2) == data(b) and not cam.blocks(RAW) and cam.status() == "Use DNG+JPEG"
    assert cam.shoot(b, fmt=2) == data(b) and cam.shoot(b, fmt=1) == data(b)
    cam.put(PARAMS + 0x70, 0); assert cam.status() == "1st of 2"
    cam.shoot(a)
    for kind, bracket in ((2, 0), (5, 0), (6, 0), (0, 1), (0, 2), (0, 8), (8, 0), (11, 0), (12, 0)):
        assert cam.shoot(b, kind=kind, bracket=bracket) == data(b), kind
    assert cam.status() == "2nd of 2" and cam.shoot(b) == merged    # they did not end the pair
    for kind in (3, 4, 7, 9): cam.shoot(a, kind=kind); assert cam.shoot(b, kind=kind) == merged
    cam.shoot(a); assert cam.shoot(b, tiled=1) == data(b) and not cam.blocks(RAW)   # an unknown picture format
    print("ends: turned, too late, other size, other format; a bracket in between is ignored")


def fill(cam):
    frames = []
    while at := cam.alloc(RAW, FRAME, 1024): frames.append(at)
    return frames


def memory():
    plain, cam = Camera(), Camera().boot(); a, b = small(60), small(70)
    stock = fill(plain); same = fill(cam); assert len(stock) == 13 and same == stock, [[hex(x) for x in y] for y in (stock, same)]     # off: the same addresses
    for x in stock: cam.free(RAW, x); plain.free(RAW, x)
    assert not cam.blocks(RAW) and not cam.blocks(RAW_SUB)
    cam.on(); cam.shoot(a); assert len(cam.blocks(RAW)) == 1                # a long series gets every frame
    got = fill(cam); assert len(got) == len(stock) and cam.status() == "1st of 2"
    cam.free(RAW, got.pop()); assert cam.shoot(b) == data(b)
    for x in got: cam.free(RAW, x)
    # The first 310 MB in use: the photo goes to the part without a cached view.
    wide, second = [tall(9520, 6328, 1)], [tall(9520, 6328, 2)]; row = 2 * 9520 * 8
    cam.press(NEXT); hold = [cam.alloc(RAW, FRAME, 1024)]
    cam.shoot(wide); (at, _), = cam.blocks(RAW_SUB); assert at >= 0x80000000
    assert cam.shoot(second)[0] == blend(cam, 0, second[0][2][:row], wide[0][2][:row]) * 791 and not cam.blocks(RAW_SUB)
    cam.shoot(wide); assert cam.blocks(RAW_SUB); more = fill(cam)
    assert len(more) == len(stock) - 1 and cam.status() == "1st of 2"
    # No room at all: the photo is saved as usual and is not a first one.
    x = more.pop(); cam.free(RAW, x); assert cam.shoot(wide) == data(wide) and cam.status() == "No Memory"
    for x in hold + more: cam.free(RAW, x)
    cam.shoot(a); assert cam.status() == "2nd of 2"
    everything = [c.call(0xC001D038, c.heap(RAW), 0xFFFFFFFE, 64, 0, 0) for c in (cam, plain)]
    assert everything[0] == everything[1] != 0 and cam.status() == "1st of 2"
    cam.free(RAW, everything[0])
    cam.shoot(a); n = 0                                             # other heaps never cost the photo
    while cam.alloc(JPEG, 20 << 20): n += 1
    assert n and cam.status() == "2nd of 2"
    for x, _ in cam.blocks(JPEG): cam.free(JPEG, x)
    cam.call(0xC001CE88, 0); assert cam.status() == "2nd of 2"      # the same layout again
    for mode in (4, 1, 2, 7, 10):                                   # playback, HDR, video, ...
        if cam.status() == "1st of 2": cam.shoot(a)
        assert len(cam.blocks(RAW)) == 1
        cam.call(0xC001CE88, mode); assert cam.word(MODE) == mode and not cam.asserts
        cam.call(0xC001CE88, 0); assert cam.status() == "1st of 2" and not cam.blocks(RAW)
    assert cam.call(0xC001D038, cam.heap(RAW), 1 << 20, 64, 0, 0)   # any other block there stops the camera
    try: cam.call(0xC001CE88, 4)
    except Exception: pass
    assert cam.asserts
    print(f"memory: {len(stock)} RAW frames with and without a kept photo; layouts change freely")


def composite():
    """Composite Low ISO needs 16 buffers that fill the memory to the last MB: the camera's own c037aba8."""
    def request(cam):
        self = SCRATCH + 0x1000; cam.cpu.mem_write(SHOT, bytes(0x1200)); cam.put(SHOT + 4, 4)
        for i in range(16): cam.put(SHOT + 0x68 + 12 * i, 0, 0, 15)
        cam.stub(0xC02DE818, lambda *a: FRAME); cam.stub(0xC0373BD8, lambda *a: 96); cam.stub(0xC0397FF0, lambda *a: 0)
        ok = cam.call(0xC037ABA8, self, SHOT)
        frames = [cam.word(SHOT + 0x68 + 12 * i) for i in range(16)]
        for i in range(16): cam.call(0xC0374398, SHOT + 0x68 + 12 * i)
        return ok, frames
    plain = Camera(); want = request(plain); assert want[0] and all(want[1])
    cam = Camera().boot(); assert request(cam) == want
    cam.on(); photo = [tall(9520, 6328, 1)]
    cam.shoot(photo); assert len(cam.blocks(RAW)) == 1 and request(cam) == want and cam.status() == "1st of 2"
    hold = cam.alloc(RAW, FRAME, 1024); cam.shoot(photo); assert cam.blocks(RAW_SUB)
    cam.free(RAW, hold); assert request(cam) == want and cam.status() == "1st of 2" and not cam.blocks(RAW_SUB)
    x = plain.alloc(RAW, 120 << 20); assert not request(plain)[0]; plain.free(RAW, x)       # any other block prevents it
    assert not plain.blocks(RAW) and not plain.blocks(RAW_SUB) and not plain.blocks(YUV)
    print("composite: all 16 buffers at the stock addresses, wherever the kept photo was")


def races():
    """Another task acts while the photo is being copied or blended."""
    a, b = small(80), small(90)
    def switch_off(cam): cam.on(0); return True
    def camera_needs_memory(cam): return cam.alloc(RAW, 1 << 30) == 0       # more than there is: as without the module
    def new_page(cam): assert cam.status() == "2nd of 2"; return True
    for act in (switch_off, camera_needs_memory, new_page):
        for where, photo in (("double_copy", a), ("double_light", b)):
            cam = Camera().boot(); cam.on(); did = []
            if photo is b: cam.shoot(a)
            def meanwhile(cpu, *_):
                if did: return
                did.append(1); before = cpu.context_save(); cpu.emu_stop(); cam.pause = before
            cam.pause = None
            hook = cam.cpu.hook_add(UC_HOOK_CODE, meanwhile, None, cam.fn(where), cam.fn(where))
            start = cam.cpu.emu_start
            def run(begin, until, count=0):
                start(begin, until, count=count)
                if cam.pause:
                    state, cam.pause = cam.pause, None
                    fc.STACK -= 0x8000; assert act(cam); fc.STACK += 0x8000
                    cam.cpu.context_restore(state); start(cam.fn(where), until)
            cam.cpu.emu_start = run
            out = cam.shoot(photo); assert did
            cam.cpu.emu_start = start; cam.cpu.hook_del(hook)
            assert out == (data(a) if photo is a else [blend(cam, 0, y, x) for x, y in zip(data(a), data(b))])
            assert len(cam.blocks(RAW)) == int(act is new_page and photo is a)
    print("races: switching off or a full memory during the work ends the pair, the photo in work is right")


def chain():
    """With other modules that change the picture: this one first, whatever the loading order."""
    names = [p for p in sys.argv[4:] if p.upper().endswith(".BIN")]
    blobs = [Path(p).read_bytes() for p in names]; assert blobs
    for order in (blobs, blobs[::-1]):
        for before in (True, False):
            cam = Camera(); at = 0xC5100000
            def load():
                nonlocal at
                for blob in order:
                    h = struct.unpack_from("<12I", blob); cam.cpu.mem_write(at, blob + bytes(h[3] - len(blob)))
                    assert cam.call(at + h[4], at, SVC, 0) == 0; at += h[3] + 64
            if before: load()
            cam.boot()
            if not before: load()
            seen, sites = [], (0xC037DC5C, 0xC0424AF0, 0xC042EA00)
            for x in sites: cam.cpu.hook_add(UC_HOOK_CODE, lambda c, a, *_: seen.append(a), None, x, x)
            cam.on(); a, b = [noise(640, 426, 1)], [noise(640, 426, 2)]
            assert cam.shoot(a) == data(a); seen.clear()
            assert cam.shoot(b)[0] == blend(cam, 0, b[0][2], a[0][2]) and tuple(seen) == sites, [hex(x) for x in seen]
            taken = sorted((x, n) for x, n, _ in cam.journal)
            assert all(x + n <= y for (x, n), (y, _) in zip(taken, taken[1:]))
    print(f"chain: double exposure, then {', '.join(Path(n).name for n in names)}, in 4 loading orders")


PARTS = {f.__name__: f for f in (install, menu, maths, speed, pair, ends, memory, composite, races, chain)}
chosen = [a for a in sys.argv[4:] if not a.upper().endswith(".BIN")]
for part in chosen or [p for p in PARTS if p != "chain" or sys.argv[4:]]: PARTS[part]()
print("passed")
