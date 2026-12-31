"""Run GRAIN.BIN against the real 3.02 image in Unicorn.

usage: test_grain.py MAIN.bin GRAIN.BIN [install|colour|menu|card|lut|noise0..2|tone|sizes|cost ...]
MAIN.bin is your own unpacked firmware; it is only read.
"""
from pathlib import Path
import ctypes
import math
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R4, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_D0)

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT.parent / "features"))
import build_standalone  # noqa: E402

MAIN = Path(sys.argv[1]).read_bytes()
BLOB = Path(sys.argv[2]).read_bytes()
IMAGE, META, STATE = build_standalone.build(ROOT)
assert IMAGE == BLOB, "the file is not what this source builds"
AT = META["exports"]
BASE, STOP, STACK, SVC, SCRATCH = 0xC0000000, 0xC7F00000, 0xC7E00000, 0xC7D00000, 0xC7C00000
BLOCK, PHOTO, ENCODER, RESUME, CALLER = 0xC5000000, 0x50000000, 0xC042EA00, 0xC042EA08, 0xC0424AF8
COLOUR = 0xC31AB9A8


class Camera:
    def __init__(self, files=None, conflict=False):
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.mem_map(BASE, 0x8000000); cpu.mem_write(BASE, MAIN)
        # One memory, seen directly and through the cache.
        self.photo = ctypes.create_string_buffer(0x4000000 + 4096)
        host = (ctypes.addressof(self.photo) + 4095) & ~4095
        for view in (PHOTO, PHOTO + 0x80000000): cpu.mem_map_ptr(view, 0x4000000, 7, host)
        cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000); cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.files, self.rows, self.tasks, self.found, self.claims, self.refreshed = dict(files or {}), [], [], {}, [], []
        self.flushes, self.now, self.conflict, self.stubs = 0, 123456, conflict, {}
        cpu.mem_write(SVC, struct.pack("<26I", 7, 0, *[SVC + 0x1000 + 4 * i for i in range(24)]))
        for offset, f in ((8, self.claim), (60, lambda s, i, *_: self.found.get(i, 0)), (64, self.page_add),
                          (68, lambda s, i, *_: self.refreshed.append(i)), (72, lambda *_: len(self.rows)),
                          (76, lambda s, i, *_: self.rows[i]), (96, lambda *_: 0)):
            self.stub(SVC + 0x1000 + offset - 8, f)
        for a, f in ((0xC000E91C, self.flush), (0xC000EABC, lambda *_: 0), (0xC0029320, lambda *_: self.now),
                     (0xC0016A58, lambda d, *_: self.tasks.append(self.words(d, 8)) or 5), (0xC0016BC0, lambda *_: 0),
                     (0xC04408B8, lambda *_: 1), (0xC04408F8, lambda *_: 2), (0xC03660A8, lambda *_: 0), (0xC03660E8, lambda *_: 0),
                     (0xC03661C8, self.open), (0xC0366238, lambda *_: 0), (0xC0366278, self.read), (0xC0366300, self.write),
                     (0xC042B240, lambda handle, *_: handle)):
            self.stub(a, f)
        # Diagnostics inside the camera's own setting reader.
        self.stub(0xC0019DC0, lambda *_: 0); self.stub(0xC001A048, lambda *_: 0)
        size = struct.unpack_from("<I", BLOB, 12)[0]
        cpu.mem_write(BLOCK, BLOB + bytes(size - len(BLOB)))
        # Its tables lie in the camera's own big heap, seen at + 0x80000000.
        self.spare = PHOTO + 0x3F00008; self.state = (self.spare + 63 & ~63) + 0x80000000
        self.stub(0xC001CF78, lambda *_: 0); self.stub(0xC001D038, self.take)

    def stub(self, address, fn):
        def hook(cpu, at, size, user):
            r = fn(*[cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(4)])
            cpu.reg_write(UC_ARM_REG_R0, (r or 0) & 0xFFFFFFFF); cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        self.stubs[address] = self.cpu.hook_add(UC_HOOK_CODE, hook, None, address, address)
    def words(self, a, n): return struct.unpack(f"<{n}I", self.cpu.mem_read(a, 4 * n))
    def put(self, a, *v): self.cpu.mem_write(a, struct.pack(f"<{len(v)}I", *[x & 0xFFFFFFFF for x in v]))
    def text(self, a): return bytes(self.cpu.mem_read(a, 64)).split(b"\0")[0].decode()
    def claim(self, svc, a, n, stock):
        assert bytes(self.cpu.mem_read(stock, n)) == MAIN[a - BASE:a - BASE + n]
        if self.conflict: return -1
        self.claims.append((a, n)); return 0
    def page_add(self, svc, row, *_): self.rows.append(row); return len(self.rows) - 1
    def flush(self, *_): self.flushes += 1
    def take(self, heap, n, *_):
        if self.spare: assert n < 0xE0000; self.cpu.mem_write(self.spare, b"\xa5" * n)       # not cleared
        return self.spare
    def open(self, obj, path, mode, *_):
        self.name = self.text(path); assert self.name == "\\fpSup\\GRAIN.CFG" and mode in (1, 7) and not obj & 7
        if mode == 7: self.files[self.name] = b""
        return int(self.name in self.files)
    def read(self, obj, buf, n, got):
        data = self.files[self.name][:n]; self.cpu.mem_write(buf, data); self.put(got, len(data)); return 1
    def write(self, obj, buf, n, *_): self.files[self.name] = bytes(self.cpu.mem_read(buf, n)); return 1
    def call(self, address, *args, lr=STOP, stop=STOP):
        cpu = self.cpu
        cpu.reg_write(UC_ARM_REG_SP, STACK); cpu.reg_write(UC_ARM_REG_LR, lr)
        for i, v in enumerate(args[:4]): cpu.reg_write(UC_ARM_REG_R0 + i, v & 0xFFFFFFFF)
        if len(args) > 4: self.put(STACK, *args[4:])
        kept = [0x1234 + i for i in range(8)]
        for i, v in enumerate(kept): cpu.reg_write(UC_ARM_REG_R4 + i, v)
        for i in range(16): cpu.reg_write(UC_ARM_REG_D0 + i, 0x1111 * (i + 1))
        cpu.emu_start(address, stop)
        assert cpu.reg_read(UC_ARM_REG_PC) == stop
        assert [cpu.reg_read(UC_ARM_REG_R4 + i) for i in range(8)] == kept
        first = 0 if stop == RESUME else 8
        assert all(cpu.reg_read(UC_ARM_REG_D0 + i) == 0x1111 * (i + 1) for i in range(first, 16))
        return cpu.reg_read(UC_ARM_REG_R0)
    def task(self):
        while self.tasks:
            entry = self.tasks.pop(0)[2]; done = []
            def leave(cpu, *_): done.append(1); cpu.emu_stop()
            h = self.cpu.hook_add(UC_HOOK_CODE, leave, None, 0xC01F52D4, 0xC01F52D4)
            self.cpu.reg_write(UC_ARM_REG_SP, STACK); self.cpu.reg_write(UC_ARM_REG_R0, self.state)
            self.cpu.emu_start(entry, STOP); self.cpu.hook_del(h); assert done
    def start(self):
        entry = struct.unpack_from("<I", BLOB, 16)[0]
        assert self.call(BLOCK + entry - 1 + 4, BLOCK, SVC, 0) == 0     # past the Thumb switch
        self.task()
    def choose(self, native):
        """COLOR as the camera keeps it: a resolved value behind its own getter."""
        table = SCRATCH + 0x100
        self.put(COLOUR, 1, 0x100, 0, table, 0, native); self.put(table, *[SCRATCH + 0x400 + 4 * i for i in range(16)])
        self.put(SCRATCH + 0x300, native)
        for i, value in ((6, SCRATCH + 0x300), (7, 1), (9, 1)):
            if SCRATCH + 0x400 + 4 * i not in self.stubs: self.stub(SCRATCH + 0x400 + 4 * i, lambda *_, v=value: v)
    def lut(self, names, key):
        """COL-Share and LUT as laid out by LUT 0.1.10test."""
        api, client = SCRATCH + 0x2000, SCRATCH + 0x3000 + 120
        self.put(api, 0x31414C43, 4, *[0] * 58); self.put(api + 20, SCRATCH + 0x1800)
        self.put(api + 64, client, 1, key or 0, 0)
        def shown(a, sup, k, *_):
            if key is None: return 0
            self.put(sup, 0x3454554C); self.put(k, key); return 1
        if SCRATCH + 0x1800 in self.stubs: self.cpu.hook_del(self.stubs[SCRATCH + 0x1800])
        self.stub(SCRATCH + 0x1800, shown)
        self.put(client - 120, 0x3143434C, 1, len(names), *[n[0] for n in names]); self.put(client, 0x31434C43, 3, 0x3454554C)
        for i, (_, name) in enumerate(names): self.cpu.mem_write(client + 56 + 32 * i, name.encode() + b"\0")
        self.found[0x534C4F43] = api
    def row(self, i):
        """A row as the page draws it. Each has a list that OK opens, with a word in every line."""
        kind, title, _, get, set_, choices, open_, arg = struct.unpack("<8I", self.cpu.mem_read(self.rows[i], 32))
        at = self.call(get, arg); lines = [self.text(p) for p in self.words(choices, kind >> 16)]
        assert kind & 0xFFFF == 3 and 1 <= len(lines) <= 3 and all(t.strip() for t in lines) and not open_, "OK opens an empty list"
        return dict(title=self.text(title), value=lines[at], lines=lines, at=at, get=get, set=set_, arg=arg)
    def strength(self, want):
        """Walk there: the list shows three of the five."""
        names = ["Off", "Light", "Medium", "Strong", "Extra"]
        while (r := self.row(2))["value"] != names[want]:
            assert self.call(r["set"], r["arg"], r["at"] + (1 if want > names.index(r["value"]) else -1)) == 0; self.task()
    def size(self, v=None):
        r = self.row(1)
        if v is not None: self.call(r["set"], r["arg"], v); self.task()
        return self.call(r["get"], r["arg"])
    def shot(self, width, height, luma, caller=CALLER):
        """One developed image through the hooked encoder; returns the luma rows."""
        chroma = bytes((90, 170))
        line = b"".join(bytes((luma(x) if callable(luma) else luma, chroma[x & 1])) for x in range(width))
        self.cpu.mem_write(PHOTO, line * height + b"\xEE" * 64)
        jpeg, image = SCRATCH + 0x5000, SCRATCH + 0x5100
        self.put(jpeg, image); self.put(image, width, height, 0, 0, width, height, 0, PHOTO)
        self.flushes = 0
        self.cpu.reg_write(UC_ARM_REG_SP, STACK)
        for i, v in enumerate((jpeg, 7777, 3)): self.cpu.reg_write(UC_ARM_REG_R0 + i, v)
        kept = [0x4321 + i for i in range(8)]
        for i, v in enumerate(kept): self.cpu.reg_write(UC_ARM_REG_R4 + i, v)
        for i in range(16): self.cpu.reg_write(UC_ARM_REG_D0 + i, 0x2222 * (i + 1))
        self.cpu.reg_write(UC_ARM_REG_LR, caller)
        self.cpu.emu_start(ENCODER, RESUME)
        assert [self.cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(3)] == [jpeg, 7777, 3]
        assert [self.cpu.reg_read(UC_ARM_REG_R4 + i) for i in range(8)] == kept
        assert all(self.cpu.reg_read(UC_ARM_REG_D0 + i) == 0x2222 * (i + 1) for i in range(16))
        assert self.cpu.reg_read(UC_ARM_REG_SP) == STACK - 24 - 60
        assert self.words(STACK - 24, 6) == (*kept[:5], caller)
        out = bytes(self.cpu.mem_read(PHOTO, 2 * width * height + 64))
        assert out[-64:] == b"\xEE" * 64, "wrote past the image"
        assert out[1:2 * width * height:2] == line[1::2] * height, "colour changed"
        return [out[2 * width * y:2 * width * (y + 1):2] for y in range(height)], line[::2]


def camera(strength=0, size=1, native=0, **kw):
    c = Camera(**kw); c.start(); c.choose(native); c.strength(strength)
    if size != 1: c.size(size)
    return c
def spread(rows):
    n = sum(len(r) for r in rows); mean = sum(map(sum, rows)) / n
    return mean, math.sqrt(sum((v - mean) ** 2 for r in rows for v in r) / n)
def alike(rows, dx, dy, mean):
    a = b = 0
    for y in range(0, len(rows) - dy):
        r, q = rows[y], rows[y + dy]
        a += sum((r[x] - mean) * (q[x + dx] - mean) for x in range(len(r) - dx)); b += len(r) - dx
    return a / b


def t_install():
    c = Camera(); c.start(); c.choose(0)
    assert c.claims == [(ENCODER, 8)] and [c.row(i)["title"] for i in range(3)] == ["Grain Color", "Grain Size", "Grain Strength"]
    assert not c.shot(2400, 4, 128)[0][0].strip(b"\x80"), "grain although nothing was chosen"
    c = Camera(); c.spare = 0; c.start(); assert not c.rows and not c.claims, "no memory: stays off"
    c = Camera(conflict=True); c.start(); assert not c.rows and bytes(c.cpu.mem_read(ENCODER, 8)) == MAIN[ENCODER - BASE:][:8]
def t_colour():
    c = camera()
    for v, name in ((0, "Standard"), (6, "Teal and Orange"), (10, "FOV Class. Yel."), (15, "Warm Gold"), (16, "Other")):
        c.choose(v); assert c.row(0)["value"] == name, c.row(0)
def t_menu():
    c = camera(strength=2)
    assert (c.row(2)["value"], c.size()) == ("Medium", 1)
    r = c.row(2); c.choose(3); assert c.call(r["set"], r["arg"], 2) == 0xFFFFFFFF, "a choice made for another colour"
    assert (c.row(0)["value"], c.row(2)["value"]) == ("Portrait", "Off")
    c.strength(1); assert c.row(2)["value"] == "Light"; assert c.size(2) == 2
    c.choose(0); assert c.size() == 1 and c.row(0)["value"] == "Standard" and c.row(2)["value"] == "Medium"
    r = c.row(1); c.choose(3); assert c.call(r["set"], r["arg"], 0) == 0xFFFFFFFF and c.size() == 2, "the size of the colour shown before was set on another"
    for want in (2, 3, 4, 0, 1): c.strength(want)
    assert c.row(2)["lines"] == ["Off", "Light", "Medium"]
    assert c.refreshed
def t_card():
    c = camera(strength=3, size=2, native=11); files = c.files
    d = Camera(files=files); d.start(); d.choose(11); assert (d.row(2)["value"], d.size()) == ("Strong", 2)
    for spoil in (b"", files["\\fpSup\\GRAIN.CFG"][:-4] + b"abcd", bytes(400)):
        d = Camera(files={"\\fpSup\\GRAIN.CFG": spoil}); d.start(); d.choose(11); assert d.row(2)["value"] == "Off"
    for v in range(60):         # more colours than fit: the newest stay
        c.lut([(v, f"Look{v}")], v); c.strength(1)
    assert c.row(2)["value"] == "Light"; c.lut([(20, "Look20")], 20); assert c.row(2)["value"] == "Light"
    c.lut([(1, "Look1")], 1); assert c.row(2)["value"] == "Off"
def t_lut():
    c = camera(strength=1)
    c.lut([(2, "HP5"), (7, "Portra400")], 7)
    assert (c.row(0)["value"], c.row(2)["value"]) == ("Portra400", "Off"); c.strength(2)
    c.lut([(4, "Portra400"), (5, "HP5")], 4); assert c.row(2)["value"] == "Medium", "tied to the place in the list, not the name"
    c.lut([(4, "Portra400"), (5, "HP5")], 5); assert (c.row(0)["value"], c.row(2)["value"]) == ("HP5", "Off")
    c.lut([], 3); assert c.row(0)["value"].startswith("LUT ")
    c.lut([(2, "HP5")], None); assert (c.row(0)["value"], c.row(2)["value"]) == ("Standard", "Light")
TARGET = (5, 9, 14, 21)
def t_noise():
    size = int(NAME[5:] or 0)
    c = camera(strength=4, size=size)
    rows, _ = c.shot(2400, 160, 128); assert c.flushes == 2
    small = [r[:800] for r in rows]; mean, sd = spread(small)
    near = [alike(small, d, 0, mean) / sd ** 2 for d in range(1, 9)], [alike(small, 0, d, mean) / sd ** 2 for d in range(1, 9)]
    far = max(abs(alike(small, dx, dy, mean)) / sd ** 2 for dx, dy in ((16, 0), (32, 0), (64, 0), (128, 0), (0, 16), (0, 32), (0, 64), (256, 0), (4, 4 + 16)))
    odd = [spread(small[i::2])[1] for i in (0, 1)]
    print("size", size, "mean %.2f spread %.2f (want %d)" % (mean, sd, TARGET[3]), "across", " ".join("%.2f" % v for v in near[0]),
          "down", " ".join("%.2f" % v for v in near[1]), "far %.3f" % far, "even/odd lines %.1f %.1f" % tuple(odd))
    assert abs(mean - 128) < .6 and abs(sd / TARGET[3] - 1) < .06 and far < .05
    assert all(abs(a - b) < .06 for a, b in zip(*near)), "grain is not round"
    again, _ = c.shot(2400, 160, 128); assert again != rows
def t_tone():
    c = camera(strength=4)
    levels = (0, 8, 32, 64, 128, 192, 224, 248, 255)
    rows, line = c.shot(2400, 120, lambda x: levels[min(8, x // 260)])
    for level in levels:
        at = [i for i, v in enumerate(line) if v == level]; part = [bytes(r[i] for i in at) for r in rows]; mean, sd = spread(part)
        print("level %3d: mean %.1f spread %.1f" % (level, mean, sd)); assert abs(mean - level) < 2
        if level in (0, 255): assert sd == 0
    spreads = []
    for s in range(1, 5):
        c = camera(strength=s); spreads.append(spread(c.shot(2400, 60, 128)[0])[1])
    print("strengths", ["%.1f" % v for v in spreads]); assert all(abs(a / b - 1) < .1 for a, b in zip(spreads, TARGET))
def t_sizes():
    c = camera(strength=4)
    for w, h in ((9520, 6), (9536, 3), (2406, 5), (8432, 4), (2400, 1)):
        for size in (0, 1, 2):
            c.size(size); rows, _ = c.shot(w, h, 128); assert spread(rows)[1] > 12 and sum(v != 128 for r in rows for v in r[-6:]) > 3 * h, (w, h, size)
    for w, h, caller in ((1920, 4, CALLER), (9540, 2, CALLER), (2400, 4, CALLER + 4)):
        assert not b"".join(c.shot(w, h, 128, caller)[0]).strip(b"\x80"), (w, h)
def t_cost():
    for size in (0, 1, 2):
        c = camera(strength=2, size=size); count = [0]
        h = c.cpu.hook_add(UC_HOOK_CODE, lambda *_: count.__setitem__(0, count[0] + 1), None, BLOCK, BLOCK + len(BLOB))
        c.shot(9520, 8, 128); c.cpu.hook_del(h)
        a = count[0]; c = camera(strength=2, size=size); count[0] = 0
        c.cpu.hook_add(UC_HOOK_CODE, lambda *_: count.__setitem__(0, count[0] + 1), None, BLOCK, BLOCK + len(BLOB)); c.shot(9520, 24, 128)
        print("size", size, "about %.0f million instructions per 61 MP photo" % ((count[0] - a) / 16 * 6328 / 1e6))


for NAME in sys.argv[3:] or ["install", "colour", "menu", "card", "lut", "noise0", "noise1", "noise2", "tone", "sizes", "cost"]:
    globals()["t_" + NAME.rstrip("012")](); print("passed", NAME)
