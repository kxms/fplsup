"""The fp L 3.02 image in Unicorn with one standalone feature BIN loaded.

A module's test imports this. Its arguments are MAIN.bin (your own unpacked
firmware, only read) and the built BIN of the module the test lies next to.
"""
from pathlib import Path
import re
import struct
import sys
import zlib

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_BLOCK  # noqa: F401
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R4, UC_ARM_REG_R8, UC_ARM_REG_SP, UC_ARM_REG_LR,  # noqa: F401
                               UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_D0,
                               UC_ARM_REG_D8, UC_ARM_REG_FPSCR)

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_standalone  # noqa: E402

FOLDER = Path(sys.argv[0]).resolve().parent
# The firmware keeps its stack aligned to 4 bytes only.
BASE, STOP, STACK, SVC, SCRATCH = 0xC0000000, 0xC7F00000, 0xC7E00004, 0xC7D00000, 0xC7C00000
MAIN = Path(sys.argv[1]).read_bytes()
BLOB = Path(sys.argv[2]).read_bytes()
BUILT, META, STATE = build_standalone.build(FOLDER)
assert BUILT == BLOB, "the file is not what this source builds"
EXPORT = META["exports"]
U32 = struct.Struct("<I")


class Camera:
    def __init__(self, block=0xC5000000, files=None, conflict=None):
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.mem_map(BASE, 0x8000000)
        cpu.mem_map(0xD0000000, 0x8000000)
        cpu.mem_write(BASE, MAIN)
        cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
        cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.block, self.journal, self.rows, self.refreshed, self.now = block, [], [], [], 1000
        self.files, self.tasks, self.flushes, self.stubs = dict(files or {}), [], 0, {}
        self.conflict, self.flicker, self.borrowed = conflict, 1, None
        size = U32.unpack_from(BLOB, 12)[0]
        cpu.mem_write(block, BLOB + bytes(size - len(BLOB)))
        self.state = block + ((len(BLOB) + 63) & ~63)
        svc = [7, 0] + [SVC + 0x1000 + 4 * i for i in range(24)]
        cpu.mem_write(SVC, struct.pack("<26I", *svc))
        self.stub(SVC + 0x1000, self.claim)          # +8
        self.stub(SVC + 0x1000 + 4 * 13, lambda *_: 0)  # +60, nothing to be found
        self.stub(SVC + 0x1000 + 4 * 14, self.page)  # +64
        self.stub(SVC + 0x1000 + 4 * 15, lambda s, i, *_: self.refreshed.append(i))  # +68
        self.stub(SVC + 0x1000 + 4 * 16, lambda *_: len(self.rows))  # +72
        self.stub(SVC + 0x1000 + 4 * 17, lambda s, i, *_: self.rows[i])  # +76
        self.stub(SVC + 0x1000 + 4 * 22, self.borrow)  # +96
        self.stub(0xC000E91C, self.flush)
        self.stub(0xC000EABC, lambda *a: 0)
        self.stub(0xC0029320, lambda *a: self.now)
        self.stub(0xC0016A58, self.task_create)
        self.stub(0xC0016BC0, lambda *a: 0)
        self.spare = 0x46000008; self.stub(0xC001CF78, lambda *_: 0); self.stub(0xC001D038, self.take)       # the camera's big heap, seen at + 0x80000000
        self.stub(0xC020BDB8, lambda *a: SCRATCH)
        self.stub(0xC020CE00, lambda *a: self.flicker)
        for a, f in ((0xC04408B8, lambda *a: 0x11), (0xC04408F8, lambda *a: 0x22), (0xC03660A8, lambda *a: 0),
                     (0xC03660E8, lambda *a: 0), (0xC03661C8, self.open), (0xC0366238, lambda *a: 0),
                     (0xC0366278, self.read), (0xC0366300, self.write)):
            self.stub(a, f)

    def stub(self, address, fn):
        def hook(cpu, at, size, user):
            result = fn(*[cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(4)])
            cpu.reg_write(UC_ARM_REG_R0, (result or 0) & 0xFFFFFFFF)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        if address in self.stubs: self.cpu.hook_del(self.stubs[address])
        self.stubs[address] = self.cpu.hook_add(UC_HOOK_CODE, hook, None, address, address)

    def word(self, a): return U32.unpack(self.cpu.mem_read(a, 4))[0]
    def words(self, a, n): return struct.unpack(f"<{n}I", self.cpu.mem_read(a, 4 * n))
    def put(self, a, *v): self.cpu.mem_write(a, struct.pack(f"<{len(v)}I", *[x & 0xFFFFFFFF for x in v]))
    def text(self, a): return bytes(self.cpu.mem_read(a, 64)).split(b"\0")[0].decode()

    def call(self, address, *args, limit=4_000_000_000):
        cpu = self.cpu
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        for i, v in enumerate(args[:4]): cpu.reg_write(UC_ARM_REG_R0 + i, v & 0xFFFFFFFF)
        if len(args) > 4: self.put(STACK, *args[4:])
        saved = [0x1234 + i for i in range(8)]
        for i, v in enumerate(saved): cpu.reg_write(UC_ARM_REG_R4 + i, v)
        for i in range(8): cpu.reg_write(UC_ARM_REG_D8 + i, 0x1111 * (i + 1))
        cpu.emu_start(address, STOP, count=0)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP and cpu.reg_read(UC_ARM_REG_SP) == STACK
        assert [cpu.reg_read(UC_ARM_REG_R4 + i) for i in range(8)] == saved
        assert [cpu.reg_read(UC_ARM_REG_D8 + i) for i in range(8)] == [0x1111 * (i + 1) for i in range(8)]
        return cpu.reg_read(UC_ARM_REG_R0)

    def claim(self, svc, a, n, stock):
        want = bytes(self.cpu.mem_read(stock, n))
        assert not (a | n) & 3 and bytes(self.cpu.mem_read(a, n)) == want == MAIN[a - BASE:a - BASE + n], hex(a)
        assert self.word(self.cpu.reg_read(UC_ARM_REG_SP)) == 2
        assert all(a >= b + m or b >= a + n for b, m, _ in self.journal), "claims overlap"
        if a == self.conflict: return -1
        self.journal.append((a, n, want))
        return 0
    def page(self, svc, row, *_): self.rows.append(row); return len(self.rows) - 1
    def borrow(self, svc, lo, hi, *_): self.borrowed = (lo, hi); return 0
    def flush(self, *_): self.flushes += 1; return 0
    def take(self, heap, n, *_):
        at = self.spare
        if at: self.cpu.mem_write(at + 0x80000000, b"\xa5" * n); self.spare += n + 8     # not cleared
        return at
    def task_create(self, desc, *_):
        self.tasks.append(self.words(desc, 8)); return 5
    def run_task(self):
        entry = self.tasks.pop(0)[2]
        done = []
        def leave(cpu, at, size, user): done.append(1); cpu.emu_stop()
        h = self.cpu.hook_add(UC_HOOK_CODE, leave, None, 0xC01F52D4, 0xC01F52D4)
        self.cpu.reg_write(UC_ARM_REG_SP, STACK); self.cpu.reg_write(UC_ARM_REG_R0, self.state)
        self.cpu.emu_start(entry, STOP); self.cpu.hook_del(h); assert done
    def open(self, obj, path, mode, *_):
        self.name = self.text(path)
        assert re.fullmatch(r"\\fpSup\\[A-Z0-9-]+\.(CFG|LOG|TXT)", self.name) and mode in (1, 7) and not obj & 7
        if mode == 7: self.files[self.name] = b""
        return int(self.name in self.files)
    def read(self, obj, buf, n, got):
        data = self.files[self.name][:n]; self.cpu.mem_write(buf, data); self.put(got, len(data)); return 1
    def write(self, obj, buf, n, *_): self.files[self.name] = bytes(self.cpu.mem_read(buf, n)); return 1

    def boot(self):
        entry = U32.unpack_from(BLOB, 16)[0]
        code = self.cpu.mem_read(self.block + entry - 1, 4)
        assert bytes(code) == b"\x78\x47\x00\xbf"      # bx pc; nop
        path = SCRATCH + 0x100; self.cpu.mem_write(path, b"\\fpSup\\TEST.BIN\0")
        assert self.call(self.block + entry, self.block, SVC, path) == 0   # odd address: Thumb
        return self
    def row(self, title):
        for r in self.rows:
            if self.text(self.word(r + 4)) == title: return r
        raise KeyError(title)
    def choose(self, title, value):
        r = self.row(title); arg = self.word(r + 28)
        assert self.call(self.word(r + 16), arg, value) == 0
        assert self.call(self.word(r + 12), arg) == value
    def lines(self, title):
        """The list that OK opens on a row, and the place of the current line."""
        r = self.row(title); at = self.call(self.word(r + 12), self.word(r + 28)); kind = self.word(r)
        lines = ["Off", "On"] if kind == 2 else [self.text(p) if p else "" for p in self.words(self.word(r + 20), kind >> 16)]
        assert kind & 0xFFFF in (2, 3) and 1 <= len(lines) <= 3 and all(t.strip() for t in lines), f"{title}: OK opens an empty list"
        assert at < len(lines), (title, at)
        return lines, at
    def value(self, title): lines, at = self.lines(title); return lines[at]
    def pick(self, title, line):
        """Choose a line by its text; a list may show only a part of its values."""
        lines, _ = self.lines(title); r = self.row(title)
        assert self.call(self.word(r + 16), self.word(r + 28), lines.index(line)) == 0
    def image(self): return bytes(self.cpu.mem_read(BASE, len(MAIN)))
    def fn(self, name): return self.block + EXPORT[name]


def check_file(name):
    """Header, trailer and size limits of the v4 feature loader."""
    assert struct.unpack("<8sI", BLOB[-12:]) == (b"FPL302V1", zlib.crc32(BLOB[:-4])) and len(BLOB) % 4 == 0
    h = struct.unpack_from("<12I", BLOB)
    assert h[1] == 48 and h[2] == len(BLOB) <= h[3] <= 65536 and not h[3] % 64 and h[8] == 1 and h[7] <= 7
    assert BLOB[h[11]:].split(b"\0")[0].decode() == name


def check_sites(sites):
    """No claimed word may belong to a site another module's code names. Its
    test may name one, as DOUBLE's does to check the order they run in. testing/
    may hold an older copy of this module: that is no other one."""
    for p in FOLDER.parent.rglob("*"):
        if p.relative_to(FOLDER.parent).parts[:2] == ("testing", FOLDER.name): continue
        if p.suffix in (".c", ".h", ".S", ".py", ".inc", ".json") and FOLDER not in p.parents and "dist" not in p.parts and not p.name.startswith("test_"):
            for m in re.findall(r"(?i)0xc0[0-9a-f]{6}", p.read_text(errors="ignore")):
                assert not any(b <= (int(m, 16) & ~1) < b + n for b, n in sites), (p, m)


def check_menu(cam, titles):
    """Rows in order, every text inside the block that was lent to the menu.

    OK opens a list on every row of a setting, so each needs one with a word in
    every line. A ROW_ACTION has none: the camera would show an empty list."""
    assert [cam.text(cam.word(r + 4)) for r in cam.rows] == titles
    for r, title in zip(cam.rows, titles):
        assert cam.word(r) & 0xFFFF in (2, 3), f"{title}: OK opens an empty list"
        assert cam.word(r + 12) and cam.word(r + 16) and not cam.word(r + 24)
        lines, _ = cam.lines(title)
        strings = [cam.word(r + 4)] + (list(cam.words(cam.word(r + 20), len(lines))) if cam.word(r) & 0xFFFF == 3 else [])
        assert all(cam.borrowed[0] <= s < cam.borrowed[1] for s in strings)
