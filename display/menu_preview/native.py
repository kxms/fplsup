"""Run the fp L 3.02 page engine up to the graphics driver's submit method.

All addresses refer to the local Unicorn instance. No camera or USB access.
See also crop/test_crop.py (Pages) for the independent histogram layout test.
"""
import hashlib
import struct

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC)

SIZE = (1024, 682)
BASE, DATA = 0xC0000000, 0xC2F06A00
STACK, STOP, STUBS = 0xC7E00000, 0xC7F00000, 0xC7D00000
HOST, CHIP, SCREEN, OUT, EXT, SURFACE = range(0xC7C00000, 0xC7C06000, 4096)
HASHES = {
    "MAIN": "fb8c20968e01ff9d8edf5f3e3f681c7341958048a004e717092c75e11106d4b9",
    "DATA": "758daa9204c91763eb1298eea515b5bae97c2798e8ca9416329383e41a0790a8",
}


def firmware(folder):
    for part, expected in HASHES.items():
        path = folder / f"FPL_V302_{part}.bin"
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f"{path} does not match fp L 3.02")
        yield data


class Engine:
    """Use a fresh VM per page so actions and variables don't leak between renders."""
    def __init__(self, main, data):
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.mem_map(BASE, 0x8000000)
        cpu.mem_map(0xD0000000, 0x8000000)
        cpu.mem_write(BASE, main)
        cpu.mem_write(DATA, data)
        cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
        cpu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.heap, self.sizes = 0xD0010000, {}
        self.commands = []
        self._driver()
        self.call(0xC05D6209, SCREEN, SCREEN, HOST, OUT)
        app = self.app = self.word(OUT)
        self.call(0xC055E368, OUT, 0)  # Register stock shape factories.
        self.call(0xC05DA981, app, 1)
        self.call(0xC05DA8F9, app, 1)
        # Packs from the table initialised by 0xC0588218. Keep the full NBR
        # in the engine as well as decoding the submitted assets on the host.
        self.call(0xC05D6C21, app, 0xC0D32140, 0xB9DEAC, OUT + 8)
        self.call(0xC05E24D1, app, 0xC18D01A0, 0x14CCA98, OUT)
        self.package = self.word(OUT)
        self.call(0xC05D6E29, app, 0xC18D0000, 0x188)
        self.call(0xC05D6FC1, app, 0xC2D9CC80, 0x56DD8, 0, 0)
        self.call(0xC05D6EF9, app, 0xC2D9CC40, 60)

    def put(self, address, *values):
        self.cpu.mem_write(address, struct.pack(f"<{len(values)}I", *values))

    def word(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def floats(self, address, n):
        return struct.unpack(f"<{n}f", self.cpu.mem_read(address, 4*n))

    def string(self, address):
        if not address:
            return ""
        return bytes(self.cpu.mem_read(address, 512)).split(b"\0", 1)[0].decode()

    def call(self, address, *values):
        cpu = self.cpu
        for i, arg in enumerate(values[:4]):
            cpu.reg_write(UC_ARM_REG_R0 + i, arg)
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, STOP)
        if len(values) > 4:
            self.put(STACK, *values[4:])
        cpu.emu_start(address, STOP, timeout=5_000_000)
        if cpu.reg_read(UC_ARM_REG_PC) != STOP or cpu.reg_read(UC_ARM_REG_SP) != STACK:
            raise RuntimeError(f"0x{address:x} did not return normally")
        result = cpu.reg_read(UC_ARM_REG_R0)
        if result:
            raise RuntimeError(f"0x{address:x} returned {result}")

    def _alloc(self, n, *_):
        address = self.heap
        self.heap += (max(n, 1) + 15) & ~15
        if self.heap > 0xD8000000:
            raise MemoryError("UI heap exhausted")
        self.sizes[address] = n
        return address

    def _resize(self, old, n, *_):
        new = self._alloc(n)
        if old:
            self.cpu.mem_write(new, bytes(self.cpu.mem_read(old, min(n, self.sizes[old]))))
        return new

    def _driver(self):
        def fail(cpu, *_):
            raise RuntimeError(f"firmware assertion at 0x{cpu.reg_read(UC_ARM_REG_LR):x}")

        def dispatch(cpu, address, *_):
            args = [cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(4)]
            result = callbacks[(address - STUBS) // 4](*args)
            cpu.reg_write(UC_ARM_REG_R0, result or 0)

        callbacks = []

        def stub(fn):
            addr = STUBS + 4 * len(callbacks)
            callbacks.append(fn)
            self.put(addr, 0xE12FFF1E)  # bx lr
            return addr

        zero = stub(lambda *_: 0)
        self.put(HOST, stub(self._alloc), zero, stub(self._resize), zero, zero)
        for table in (SCREEN, CHIP, EXT, SURFACE):
            self.put(table, *([zero] * 64))
        chip = stub(lambda *_: CHIP)
        self.put(SCREEN, chip, chip, chip, stub(lambda *_: SURFACE))
        self.put(SCREEN + 0x18, chip)
        self.put(SURFACE + 0x0C, stub(lambda _, key, out, d: self.put(out, SIZE[key == 0x3056])))
        self.put(SURFACE + 0x18, stub(lambda _, rect, *rest: self.put(rect, 0, 0, *SIZE)))
        self.put(CHIP + 4, stub(lambda _, key, out, d: self.put(out, CHIP)))
        self.put(CHIP + 0x50, EXT)
        # 0xC05DB5C2 submits a single visible component in compositing order.
        self.put(CHIP + 0x40, stub(self._submit))
        self.cpu.hook_add(UC_HOOK_CODE, dispatch, None, STUBS, STUBS + 4*len(callbacks) - 1)
        self.cpu.hook_add(UC_HOOK_CODE, fail, None, 0xC0011100, 0xC0011100)

    def _submit(self, driver, component, *_):
        get = self.word
        obj = get(component + 0x24)
        values = get(component + 0x20)
        shape = get(component + 0x18)  # property schema in MAIN
        matrix = self.floats(obj + 0xB4, 6)  # final transform, after parent layout
        width, _, _, height = self.floats(get(component + 0x30) + 8, 4)
        if shape in (0xC2E13030, 0xC2E12E30, 0xC2E131FC):
            # Last two properties are rect and opacity. The draw descriptor
            # still carries the template width when v4 binds the tab width.
            prop = get(component + 0x14) - 2
            offset = int.from_bytes(self.cpu.mem_read(get(component + 0x1C) + 2*prop, 2), "little")
            dx, dy, width, height = self.floats(values + offset*4, 4)
            a, b, x, c, d, y = matrix
            matrix = a, b, x+a*dx+b*dy, c, d, y+c*dx+d*dy
        command = dict(name=self.string(get(obj + 32)), matrix=matrix, size=(width, height))
        # Properties come in current/default pairs. Read the current value.
        if shape == 0xC2E13030:
            command.update(kind="rect", color=get(values), fill=bool(get(values + 8)),
                           border=self.floats(values + 32, 1)[0])
        elif shape == 0xC2E12E30:
            command.update(kind="icon", key=self.string(get(values)),
                           color=get(values + 24) if get(values + 16) else 0xFFFFFFFF)
        elif shape == 0xC2E131FC:
            command.update(kind="text", key=self.string(get(values)), color=get(values + 136),
                           font_size=get(values + 32), align=(get(values + 52), get(values + 64)))
        elif shape == 0xC2E137EC and command["name"] == "Root":
            command.update(kind="root")
        else:
            command.update(kind="unsupported", schema=hex(shape))
        self.commands.append(command)

    def pages(self):
        table = self.word(self.package + 0xAC)
        return sorted(self.string(self.word(table + 44*i + 4))
                      for i in range(self.word(self.package + 0xA8)))

    def draw(self, page, still):
        if page not in self.pages():
            raise ValueError(f"unknown page {page!r}")
        name = OUT + 512
        self.cpu.mem_write(name, b"LV_ShootingStyle\0")
        self.put(OUT + 64, 0, name, 0 if still else 2)
        self.call(0xC05D8959, self.app, 0, 1, OUT + 64)
        self.cpu.mem_write(OUT + 128, page.encode() + b"\0")
        self.call(0xC05DC939, self.app, OUT + 128, OUT + 4)
        layout = self.word(OUT + 4)
        self.call(0xC05D5571, layout)
        self.call(0xC05DC9A9, self.app, layout)
        self.call(0xC05DA259, self.app)
        self.commands.clear()
        self.call(0xC05DAC39, self.app)
        if not self.commands:
            raise RuntimeError(f"{page} submitted no draw commands")
        return self.commands
