"""What features/focus.h reads, laid out as fp L 3.02 has it, for the tests of
features that use it: settings, live view page, live picture, phase readings."""
import random
import struct

from feature_camera import *  # noqa: F401,F403

SETTINGS, APP, PAGE, PAGE_NAME = 0xC7000000, 0xC7001000, 0xC7002000, 0xC7002100
LIVE, PIXELS, RAW, MODEL, POLICY = 0xC7003000, 0xD1000000, 0xC7004000, 0xC7005000, 0xC7006000
WIDE, HIGH = 1620, 1080
COLUMNS, ROWS = 7, 31
SENSOR = (9520, 6328)
GRID = (680, 2040, 164, ROWS, 194)              # left, half width, top, rows, height of a row
SCREEN, LAYERS, SURFACES, SIZE, OWNER, ICONS = 0xC7008000, 0xC7008100, 0xC7008200, 0xC7008300, 0xC7008400, 0xC7008800
CANCEL = 0xC7008600            # the question "stop drawing?" the screen task hands over
BUFFER, W, H = 0xD3000000, 1024, 682
LIST = 0xC342727C + 0x9C
STATUS, TABLE = 0xC7009000, 0xC700A000          # what the camera's face frame is drawn from; sensor modes
SETTINGS_BLOCK = MODEL + 0x600
UNLOCK = 0xC009FC20
FACE_OBJECT = 0xC700E000
FACE_HOOKS = [0xC03892A0, 0xC03892A4, 0xC03A5F38, 0xC03A5F3C]           # features/mf_faces.h
FACES_STATE, FACE_FRAMES = 0xC37CC898, 0xC3436998
DRAWER, FRAME_LAYER = 0xC343698C, 0xC7008A00                              # what the camera's own frame is drawn with
ICON = 0xFABC, (900, 20, 960, 60)               # one icon: color and place


def cell(shift, sure=True):
    """A reading as the sensor sends it, from a difference in 1/64 pixel, 0 = sharp."""
    v = int(shift - 0x2A0) // 8 * 8
    if v >= 0: word = v // 64 << 23 | v % 64 // 8 << 20
    else: word = 1 << 31 | (256 + -(-v // 64)) % 256 << 23 | -v % 64 // 8 << 20
    # below zero the camera takes (256 - whole) * 64 + fine off
    if v < 0:
        whole, fine = divmod(-v, 64); word = 1 << 31 | (256 - whole) << 23 | fine // 8 << 20
    return word | (0xF00 if sure else 0x0F000)


class FocusCamera(Camera):
    def __init__(self, **more):
        super().__init__(**more)
        self.cpu.mem_map(0x30000000, 0x100000)
        self.put(0x300600F8, COLUMNS - 1)
        self.stub(0xC0203B70, lambda *a: SETTINGS - 0x40)
        self.put(0xC31FFF78, 1); self.put(0xC31FFF34 + 0x18, MODEL)
        self.stub(0xC0326138, lambda *a: MODEL + 0x400); self.cpu.mem_write(MODEL + 0x400 + 0xFC, b"\1")
        self.phase = True; self.context = None
        self.stub(0xC0316D70, lambda *a: RAW if self.phase else 0)
        self.stub(0xC0316B60, lambda o, out, mode, *a: self.put(out, *GRID) or 1)
        self.stub(0xC032C7C0, lambda *a: 3)
        self.stub(0xC032D078, lambda *a: SENSOR[0]); self.stub(0xC032D0A8, lambda *a: SENSOR[1])
        self.stub(0xC02A7670, lambda *a: POLICY); self.put(POLICY, POLICY + 16); self.put(POLICY + 32, POLICY + 0x100)
        self.stub(POLICY + 0x100, lambda *a: 2)
        self.stub(0xC0227FD0, lambda *a: 0xC3202900)
        self.stub(0xC0021B20, lambda *a: 0); self.stub(0xC0021B60, lambda *a: MODEL + 0x600)
        self.put(0xC37B6B10, APP); self.put(APP + 0x84C, PAGE, PAGE); self.put(PAGE + 4, APP, PAGE_NAME)
        self.page_name("LV_STILL_LARGE")
        self.stub(0xC0423E60, lambda *a: 1); self.stub(0xC0424040, lambda *a: LIVE); self.stub(0xC0022F50, lambda a, *x: a)
        self.stub(0xC03D31B8, lambda *a: 1); self.stub(0xC03D34C8, lambda *a: 0x77)
        self.locks = []
        self.stub(0xC0010298, lambda g, lock, *a: self.locks.append(lock)); self.stub(0xC00102D0, lambda *a: self.locks.pop())
        self.woken = []; self.stub(0xC0021B70, self.publish); self.face_object(); self.face_setting = 0
        self.stub(0xC00178D8, lambda *a: 0); self.stub(0xC0017AC8, lambda *a: STATUS); self.cpu.mem_write(STATUS, bytes(0x800))
        self.put(FACES_STATE, 1); self.put(FACE_FRAMES, 0); self.asks = []      # the detector runs
        self.put(DRAWER, FRAME_LAYER, FRAME_LAYER); self.frames_real()
        self.stub(0xC0399AE0, lambda o, again, *a: self.asks.append(self.word(again)) or 1)
        self.stub(0xC04367A8, lambda *a: 0); self.stub(0xC0437140, lambda *a: STATUS + 0x700); self.put(STATUS + 0x714, 6000, 4000)     # c04a30c8 itself is the camera's
        self.stub(0xC0326E20, lambda *a: 0x98); self.stub(0xC0325140, lambda *a: TABLE + 0x200)
        self.start_screen()
        self.focus(2); self.point(512, 341); self.picture(lambda x, y: 128)
        self.sleeps = []; self.stub(0xC03707F0, self.sleep)
        self.readings(0)

    # The user's Face/Eye Detection as the camera keeps it: asked and worked out by its own code
    # (c00577b8, c0066370, c009fba8), which keeps the answer until the mark at + 5 is gone.
    def face_object(self):
        at = FACE_OBJECT; every, table, face, focus, kind, raw = (at + n for n in (0x20, 0x100, 0x40, 0x60, 0x80, 0xA0))
        self.put(at, every); self.put(every + 4, table); self.put(0xC31C8E98, every); self.stub(0xC0055120, lambda *a: at)
        for n, to in ((0xE4, face), (0xCC, focus), (0x27C, focus)): self.put(table + n, table + 0x400 + n); self.stub(table + 0x400 + n, lambda *a, to=to: to)
        self.put(face, 0, 0, 0, 0xC073D48C, 0, 0, raw + 8); self.put(raw, 0, 0, 0)
        self.put(focus + 0xC, kind); self.put(kind + 0x1C, kind + 0x10); self.stub(kind + 0x10, lambda *a: 1)
        self.stub(0xC00B4998, lambda *a: raw); self.stub(0xC0066570, lambda *a: self.word(SETTINGS + 0x1BC)); self.stub(0xC0067F20, lambda *a: 0)
        self.face_raw, self.face_kept = raw, face + 5
    @property
    def face_setting(self): return self.word(self.face_raw)
    @face_setting.setter
    def face_setting(self, value): self.put(self.face_raw, value); self.cpu.mem_write(self.face_kept, b"\0")
    def face_answer(self): return self.call(0xC00577B8, FACE_OBJECT)

    def sleep(self, ms, *a): self.sleeps.append(ms); self.now += 1000 * ms
    def page_name(self, name): self.cpu.mem_write(PAGE_NAME, name.encode() + b"\0")
    def publish(self, o, block, *a):
        self.woken.append(self.words(block, 0x5E4 // 4)); self.cpu.mem_write(SETTINGS_BLOCK, bytes(self.cpu.mem_read(block, 0x5E4)))
    def face(self, *box, eye=None, frame=(6000, 4500)):
        """What the detector found, in its own frame; nothing without a box. The picture
        is 6000 x 4000 of it: the camera goes by the width only."""
        self.cpu.mem_write(STATUS + 0x280, bytes([bool(box)])); self.put(STATUS + 0x27C, 0 if eye is None else 1); self.put(STATUS + 0x590, *frame)
        self.put(STATUS + 0x284, *(box or (0,) * 4)); self.put(STATUS + 0x284 + 0x34, *(eye or (0,) * 4))
    def frames_real(self, real=True): self.put(FRAME_LAYER + 0x1C, 0xC0B8B57C if real else 0xC0B8AAA0)
    def busy(self, on=True): self.put(APP + 0x14, int(on))      # the camera handles an event: any number on the screen changes
    def faces(self, *found, chosen=0, wide=6000):
        """Several: each (x, y, size) with, for the first only, a list of two eyes or Nones."""
        self.cpu.mem_write(STATUS + 0x280, bytes([bool(found)])); self.put(STATUS + 0x27C, chosen); self.put(STATUS + 0x590, wide, wide * 3 // 4)
        for i in range(5):
            at = STATUS + 0x284 + 0x9C * i; f = found[i] if i < len(found) else None
            for k in range(3):
                b = None if f is None else (f[0], f[1], f[2], f[2]) if k == 0 else f[3][k - 1] if len(f) > 3 else None
                self.put(at + 0x34 * k, *(b or (0,) * 4), *((v * 640 // wide for v in b) if b else (0,) * 4)); self.cpu.mem_write(at + 0x34 * k + 0x30, bytes([b is not None]))
    def zoom(self, x=None, y=None, wide=256):
        """The enlarged view: only a part of the sensor is read then, and all of it is on the screen."""
        if x is None: self.put(SETTINGS_BLOCK + 0x58C, 0, 0); self.stub(0xC032D078, lambda *a: SENSOR[0]); self.stub(0xC032D0A8, lambda *a: SENSOR[1]); return
        high = wide * 682 // 1024; x0, y0 = min(max(x - wide // 2, 0), 1024 - wide), min(max(y - high // 2, 0), 682 - high)
        self.put(SETTINGS_BLOCK + 0x58C, 2, 1); self.put(SETTINGS_BLOCK + 0x59C, 1024, 682, x0, y0, wide, high)
        # The part of the sensor begins a little before and is half as large as all of it.
        self.part = part = SENSOR[0] // 2, SENSOR[1] // 2
        self.off = off = min(max(x * SENSOR[0] // 1024 - part[0] // 2, 0), SENSOR[0] - part[0]), min(max(y * SENSOR[1] // 682 - part[1] // 2, 0), SENSOR[1] - part[1])
        self.put(MODEL + 0x400 + 0x128, TABLE, 1); self.put(TABLE, 3, *SENSOR, *SENSOR); self.put(TABLE + 0x200 + 0x34, 0, 0)
        self.put(0xC343B870, *off); self.cpu.mem_write(0xC343B87C, b"\1")

    task_stack = STACK - 0x20000
    # ---- the screen: three buffers that take turns, and the camera's own icons ----
    def start_screen(self):
        self.stub(0xC0523FB0, lambda *a: SCREEN); self.put(SCREEN, 0x55, LAYERS)
        self.cpu.mem_write(LAYERS, bytes(0x80)); self.flags, self.redraws, self.turn, self.icon = 0, 0, 0, None
        for i in range(4): self.put(LAYERS + 0x58 + 8 * i, OWNER)
        self.put(OWNER, OWNER + 16); self.put(SIZE, W, H)
        for i in range(3): self.put(SURFACES + 16 * i, 0, BUFFER + 0x200000 * i, SIZE)
        def flip(*a): self.turn = (self.turn + 1) % 3
        for at, what in ((0xC, lambda *a: SURFACES + 16 * ((self.turn + 2) % 3)), (0x10, lambda *a: SURFACES + 16 * self.turn), (0x14, flip), (0x28, lambda *a: 2 * W)):
            self.put(OWNER + 16 + at, OWNER + 0x100 + at); self.stub(OWNER + 0x100 + at, what)
        self.stub(0xC036D970, self.flag); self.stub(0xC036D9F8, self.unflag)
        self.stub(0xC036DAA0, lambda o, out, *a: self.put(out, 0, 0, self.flags) or 1)
        self.stub(0xC0525860, self.present)
        self.stub(0xC0525CC8, self.repaint); self.repaints = 0
        self.stub(0xC02E8EE8, lambda *a: 1); self.stub(0xC02E9598, lambda *a: 0)
        for a in (0xC0019DC0, 0xC001A0D8, 0xC001A048, 0xC05252E0): self.stub(a, lambda *x: 0)
        self.stub(0xC0011100, self.failed)
        self.put(CANCEL + 0x24, CANCEL + 0x40); self.put(CANCEL + 0x40, CANCEL + 0x60); self.put(CANCEL + 0x70, CANCEL + 0x100)
        self.stub(CANCEL + 0x100, lambda *a: 0)
        self.last = (0,) * (W * H); self.screen()
        # The icon painter: paints only what changed since the last turn, and says so.
        self.put(ICONS, ICONS + 16)
        for i in range(8): self.put(ICONS + 16 + 4 * i, ICONS + 0x80 + 4 * i); self.stub(ICONS + 0x80 + 4 * i, lambda *a: 0)
        self.stub(ICONS + 0x80 + 12, self.paint_icons); self.changed = False
        self.call(0xC0524440, SCREEN, 2, ICONS); self.redraws = 0
    def failed(self, *x): raise AssertionError(self.text(x[0]))
    def flag(self, o, bits, *a): self.flags |= bits; return 1
    def unflag(self, o, keep, *a): self.flags &= keep; return 1
    def present(self, *a): self.redraws += 1
    def repaint(self, *a): self.repaints += 1; self.changed = self.icon is not None; return 0
    def paint_icons(self, painter, surface, *a):
        if not self.changed: return 0
        self.changed = False; color, (x0, y0, x1, y1) = self.icon
        for y in range(y0, y1): self.cpu.mem_write(self.word(surface + 4) + 2 * (y * W + x0), struct.pack("<H", color) * (x1 - x0))
        return 1
    def set_icon(self, icon=ICON): self.icon, self.changed = icon, True; self.flags |= 1 << 2; self.draw()
    def screen(self, picture=(0, 0, WIDE, HIGH), at=(0, 0, W, H), number=0, frame=(W, H)):
        self.cpu.mem_write(LIST, bytes(1200))
        m = LIST + 200 * number + 4
        self.cpu.mem_write(m - 4, b"\1"); self.put(m + 4, 2, number); self.put(m + 0xA4, 0)
        half = lambda f, r: struct.pack("<6H", *f, r[2], r[3], r[0], r[1])
        self.cpu.mem_write(m + 8 + 0x60, half((WIDE, HIGH), picture)); self.cpu.mem_write(m + 8 + 0x78, half(frame, at))
    def shot(self, back=1):
        """What the screen shows, or one of the other buffers."""
        return struct.unpack(f"<{W * H}H", self.cpu.mem_read(BUFFER + 0x200000 * ((self.turn - back) % 3), 2 * W * H))
    def draw(self):
        """The camera's screen task, one turn."""
        self.call(0xC0524DB8, LAYERS, 0, CANCEL)
        assert not self.locks and not self.flags & 15
        self.last = self.shot()
    def show(self, count=1):
        """Measure, draw when the feature asks for it. What the screen shows then."""
        for _ in range(count):
            self.busy(random.Random(self.now).random() < .3)
            before = self.redraws; self.step()
            if self.redraws != before: self.draw()
        return self.last

    def focus(self, mode): self.put(SETTINGS + 0x1BC, mode)
    def point(self, x, y, half=40): self.put(SETTINGS + 0xC0, 1024, 682, x - half, y - half, x + half, y + half)
    def picture(self, light, active=(0, 0, WIDE, HIGH)):
        self.light = light
        self.put(LIVE, WIDE, HIGH, *active, 0, PIXELS, 0, 0)
        row = bytearray(WIDE * 2)
        out = bytearray()
        for y in range(HIGH):
            row[0::2] = bytes(light(x, y) for x in range(WIDE)); row[1::2] = b"\x80" * WIDE
            out += row
        self.cpu.mem_write(PIXELS, bytes(out))
    def readings(self, shift, sure=True, noise=16, seed=[0]):
        """Every cell; shift may be a function of column and row."""
        seed[0] += 1; r = random.Random(seed[0])
        at = shift if callable(shift) else lambda x, y: shift
        cells = [cell(at(x, y) + r.randint(-noise, noise), sure) for y in range(ROWS) for x in range(COLUMNS)]
        self.frames = getattr(self, "frames", 0) + 1; cells[-1] ^= (self.frames & 1) << 20     # a new frame is never quite the same
        self.put(RAW, *cells); return cells
    def step(self, count=1):
        """The watching task until it has slept `count` times; it goes on from
        there the next time. False when it has ended."""
        cpu = self.cpu
        if self.context is None:
            if not self.tasks: return False
            cpu.reg_write(UC_ARM_REG_SP, self.task_stack); cpu.reg_write(UC_ARM_REG_R0, self.state)
            at = self.tasks.pop(0)[2]
        else: cpu.context_restore(self.context); at = self.at
        ended, want = [], len(self.sleeps) + count
        def leave(cpu, at, size, user): ended.append(1); cpu.emu_stop()
        def slept(ms, *a):
            self.sleep(ms)
            if len(self.sleeps) >= want: cpu.emu_stop()
        h = cpu.hook_add(UC_HOOK_CODE, leave, None, 0xC01F52D4, 0xC01F52D4); self.stub(0xC03707F0, slept)
        cpu.emu_start(at, STOP); cpu.hook_del(h)
        self.at = cpu.reg_read(UC_ARM_REG_PC); self.context = None if ended else cpu.context_save()
        return not ended
