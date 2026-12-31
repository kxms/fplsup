"""Print fpSup/AFTRACE.LOG: python3 autofocus/read_log.py FILE"""
from pathlib import Path
import struct
import sys

WAY = ["stock", "phase drive", "direct phase move", "contrast sweep"]
AGAIN = ["", "picture changed, no phase detection", "nothing found, trying again"]
RESULT = ["no reading", "sharp", "something else in the areas", "following", "new subject"]
MODES = ["balanced", "stable", "tracking", "stock"]
FOCUS = ["AF-S", "AF-C", "MF"]
SEEN = ["nothing", "a face", "an eye", "a tracked object"]
# Codes of c028cdd0. The wording is read from its conditions, not seen on a camera.
WHY = {1: "code 1, not offered by the lens", 2: "code 2, frame value 20e0", 3: "code 3, aperture range", 4: "code 4, aperture range",
       5: "code 5, reading incomplete", 6: "code 6, sensitivity limit or no usable area"}


def focus(data):
    _, count, size, slots, samples, sample, room, _ = struct.unpack_from("<8I", data)
    if not count: print("empty: no focus run since switch-on")
    for i in range(max(0, count - slots), count):
        ms, kind, what, result, sure, steps, depth, lens, ev, av, n, average, lowest, failed, mode, command, af, area, why, frames, good, moves = \
            struct.unpack_from("<I4B5h12B", data, 32 + i % slots * size)
        phase = f"{RESULT[result]} ({steps:+d} steps, depth of focus {depth}, {n} readings, confidence {sure})" if n else f"no phase reading ({WHY.get(why, why)})"
        light = f"EV {ev / 1024:.1f} f/{2 ** (av / 2048):.1f}"
        text = {0: f"FOCUS RUN by {WAY[what & 3]}; {phase}; lens {lens}; {light}; {FOCUS[af] if af < 3 else af}, command {command}, area mode {area}, {MODES[mode]}",
                1: f"  done: {'nothing found' if failed else 'focused'}; lens {lens}",
                2: f"  following: subject read in {good} of {frames} frames, {moves} lens moves; {phase}; lens {lens}; {light}",
                3: f"  search again: {AGAIN[what] if what < 3 else what}; picture {average}% / {lowest}% the same",
                4: f"  NEW SUBJECT; {phase}; lens {lens}", 5: f"  areas moved to {SEEN[what & 3]}"}[kind]
        print(f"{ms / 1000:9.2f} s  {text}")
    print("\nlast single frames: time ms, lens, steps to the subject, readings, state")
    for i in range(max(0, samples - room), samples):
        ms, lens, steps, n, note = struct.unpack_from("<HhhBB", data, 32 + slots * size + i % room * sample)
        print(f"{ms:6d} {lens:6d} {steps:+6d} {n:3d}  {RESULT[note & 7]}{', lens moving' if note & 8 else ''}{', areas just moved' if note & 16 else ''}")


data = Path(sys.argv[1]).read_bytes()
if data[:4] != b"AFT4": sys.exit("not a log of this version")
focus(data)
