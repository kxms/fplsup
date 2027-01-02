"""Load several feature BINs into one fp L 3.02 image, as the v4 loader does.

usage: test_together.py MAIN.bin A.BIN B.BIN ...
Checks the loader's limits, that nothing is claimed twice in any order, that
every menu row fits, and that power-off restores the firmware completely.
"""
from pathlib import Path
import itertools
import struct
import sys
import zlib

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC

BASE, STOP, STACK, SVC, FACE = 0xC0000000, 0xC7F00000, 0xC7E00000, 0xC7D00000, 0xC7C00000
LIMIT, BYTES, TOTAL, ROWS = 32, 65536, 262144, 64
main = Path(sys.argv[1]).read_bytes()
files = {Path(p).name: Path(p).read_bytes() for p in sys.argv[2:]}

# Variables the camera's start has filled, not in the image: a claim gives their first value itself.
VARIABLES = 0xC2F06A00

total, ids = 0, set()
for name, data in files.items():
    h = struct.unpack_from("<12I", data)
    assert data[:4] == b"FSB4" and h[1] == 48 and h[2] == len(data) <= h[3] <= BYTES and not h[3] & 63 and not len(data) & 3, name
    assert h[4] & 1 and 49 <= h[4] < len(data) - 12 and h[8] == 1 and not h[9] and not h[10], name
    assert data[-12:-4] == b"FPL302V1" and struct.unpack("<I", data[-4:])[0] == zlib.crc32(data[:-4]), name
    assert h[5] not in ids, f"{name}: identity used twice"
    ids.add(h[5]); total += h[3] + 64
    print(f"{name}: {len(data)} bytes, block {h[3]}")
assert len(files) <= LIMIT and total <= TOTAL, total
print(f"together {total} of {TOTAL} bytes")


def load(order):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM); cpu.mem_map(BASE, 0x8000000); cpu.mem_write(BASE, main)
    cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000); cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
    claims, titles, refused = [], [], []
    text = lambda a: bytes(cpu.mem_read(a, 64)).split(b"\0")[0].decode()
    def claim(svc, a, n, stock):
        if any(a < b + m and b < a + n for b, m, _ in claims): refused.append(hex(a)); return -1
        if a >= VARIABLES: claims.append((a, n, main[a - BASE:a - BASE + n])); return 0
        claims.append((a, n, main[a - BASE:a - BASE + n])); assert bytes(cpu.mem_read(stock, n)) == claims[-1][2]; return 0
    def row(svc, r, *_):
        kind = struct.unpack("<I", cpu.mem_read(r, 4))[0]; assert kind & 0xFFFF in (1, 2) or kind in (3 | n << 16 for n in (1, 2, 3)), "OK opens an empty list"
        titles.append(text(struct.unpack("<I", cpu.mem_read(r + 4, 4))[0])); return len(titles) - 1
    heap = [0x46000008]
    def spare(_, n, *__): heap[0] += n + 8; return heap[0] - n - 8
    # fpLSup's five policy modules require the v4 capture/display service.
    # Match chain_service.h and refuse attempts to replace a registered policy.
    chain = SVC + 0x200
    cpu.mem_write(chain, struct.pack("<3I", 1, 12, 0))
    services = {0x434C5046: chain}
    def provide(svc, key, value, _):
        if not value or key in services: return -1
        services[key] = value
        return 0
    calls = {SVC + 0x1000 + 4 * i: lambda *_: 0 for i in range(24)}
    calls.update({SVC + 0x1000: claim, SVC + 0x1000 + 56: row, 0xC000E91C: lambda *_: 0, 0xC000EABC: lambda *_: 0,
                  0xC001CF78: lambda *_: 0, 0xC001D038: spare,
                  0xC0055120: lambda *_: FACE, FACE + 0x200: lambda *_: FACE + 0x40,
                  0xC0016A58: lambda *_: 5, 0xC0016BC0: lambda *_: 0, 0xC0029320: lambda *_: 1})
    calls[SVC + 0x1000 + 48] = provide
    calls[SVC + 0x1000 + 52] = lambda svc, key, *_: services.get(key, 0)
    def hook(cpu, at, size, user):
        r = calls[at](*[cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(4)])
        cpu.reg_write(UC_ARM_REG_R0, r & 0xFFFFFFFF); cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
    for a in calls: cpu.hook_add(UC_HOOK_CODE, hook, None, a, a)
    cpu.mem_write(SVC, struct.pack("<26I", 7, 0, *[SVC + 0x1000 + 4 * i for i in range(24)]))
    # Face/Eye Detection keeps its answer until the mark at + 5 is gone (features/focus.h).
    for a, v in ((FACE, FACE + 0x20), (FACE + 0x24, FACE + 0x80), (FACE + 0x80 + 0xE4, FACE + 0x200), (FACE + 0x44, 0x01010101)): cpu.mem_write(a, struct.pack("<I", v))
    at = 0xC5000000
    for name in order:
        data = files[name]; h = struct.unpack_from("<12I", data)
        cpu.mem_write(at, data + bytes(h[3] - len(data)))
        for i, v in enumerate((at, SVC, 0)): cpu.reg_write(UC_ARM_REG_R0 + i, v)
        cpu.reg_write(UC_ARM_REG_SP, STACK); cpu.reg_write(UC_ARM_REG_LR, STOP); cpu.emu_start(at + h[4], STOP)
        assert cpu.reg_read(UC_ARM_REG_R0) == 0, name
        if h[5] in services:
            fn = services[h[5]]
            assert fn & 1 and at + 49 <= fn < at + h[2] - 12, name
        at += h[3] + 64
    assert bytes(cpu.mem_read(FACE + 0x44, 4)) == (b"\1\0\1\1" if any(a == 0xC009FC20 for a, *_ in claims) else b"\1\1\1\1"), "the kept answer"
    assert not refused, f"claimed twice: {refused}"
    for a, n, stock in claims: cpu.mem_write(a, stock)
    assert heap[0] < 0x47000000 and bytes(cpu.mem_read(BASE, len(main))) == main, "power-off leaves changes"
    return sorted(titles)


orders = [list(o) for o in itertools.islice(itertools.permutations(files), 6)]
if len(files) > 3:
    # Taking just the first six permutations would leave the first module fixed.
    orders.extend(list(files)[i:] + list(files)[:i] for i in range(1, len(files)))
    orders.append(list(reversed(files)))
rows = [load(o) for o in orders]
assert all(r == rows[0] for r in rows) and len(set(rows[0])) == len(rows[0]) <= ROWS
print(f"{len(orders)} orders, no word claimed twice, all restored; menu: " + ", ".join(rows[0]))
