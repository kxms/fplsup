"""usage: test_with_range.py MAIN.bin TRAP.BIN RANGE.BIN

The trap's frame and the rangefinder patch share one place on the camera's
overlay layer. Both have to show, and either may be switched off first.
"""
from pathlib import Path
import copy
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "features"))
from focus_camera import *  # noqa: E402,F403
RANGE = Path(sys.argv[3]).read_bytes()
TRAPS, PATCH = {0xFFEF, 0xF2E4, 0xF898}, {0xFFFE, 0xF2F4, 0xF889}


def both(range_first):
    trap = FocusCamera(); trap.lens = 0
    for a, v in ((0xC02DFC60, 0), (0xC035FF60, 0), (0xC0360130, 1), (0xC0360260, 1), (0xC035F778, 1), (0xC0360340, 0x66)): trap.stub(a, lambda *x, v=v: v)
    finder = copy.copy(trap); finder.rows, finder.tasks, finder.sleeps, finder.context, finder.files = [], [], [], None, {}
    finder.task_stack = STACK - 0x40000
    finder.block = 0xC5100000; entry, size = struct.unpack_from("<I", RANGE, 16)[0], struct.unpack_from("<I", RANGE, 12)[0]
    trap.cpu.mem_write(finder.block, RANGE + bytes(size - len(RANGE))); finder.state = finder.block + ((len(RANGE) + 63) & ~63)
    def own(cam):                                   # calls that differ between the two
        cam.stub(SVC + 0x1000 + 4 * 14, cam.page); cam.stub(SVC + 0x1000 + 4 * 16, lambda *_: len(cam.rows)); cam.stub(SVC + 0x1000 + 4 * 17, lambda s, i, *_: cam.rows[i])
        cam.stub(0xC0016A58, cam.task_create)
    def start(cam):
        own(cam)
        if cam is trap: cam.boot()
        else:
            path = SCRATCH + 0x100; cam.cpu.mem_write(path, b"\\fpSup\\TEST.BIN\0"); assert cam.call(cam.block + entry, cam.block, SVC, path) == 0
        cam.step()
    for cam in (trap, finder): start(cam)
    trap.focus(2)
    def on(cam, title, value): own(cam); cam.pick(title, value) if isinstance(value, str) else cam.choose(title, value)
    def turn(count=6, shift=400):
        for _ in range(count):
            trap.readings(shift, noise=0)
            for cam in (trap, finder):
                own(cam); cam.now = max(trap.now, finder.now); cam.stub(0xC0029320, lambda *a, c=cam: c.now); cam.step()
            trap.draw(); assert trap.last[30 * W + 930] == 0xFABC
        return set(trap.last)
    trap.set_icon()
    first, second = (lambda: on(finder, "Focus Patch", 1), lambda: on(trap, "Trap Focus", "Always"))[::1 if range_first else -1]
    first(); turn(); second(); seen = turn(); assert seen & TRAPS and seen & PATCH, seen
    assert trap.word(LAYERS + 0x48 + 8) == 2, "two places taken"
    return trap, finder, on, turn


for range_first in (False, True):
    for range_goes in (False, True):
        trap, finder, on, turn = both(range_first)
        if range_goes:
            on(finder, "Focus Patch", 0); seen = turn(); assert seen & TRAPS and not seen & PATCH, seen
            on(trap, "Trap Focus", "Off")
        else:
            on(trap, "Trap Focus", "Off"); seen = turn(); assert seen & PATCH and not seen & TRAPS, seen
            on(finder, "Focus Patch", 0)
        assert turn() == {0, 0xFABC} and trap.word(LAYERS + 0x48 + 8) == 1
print("trap frame and patch show together, in one place of the layer, and leave in any order; icons stay")
