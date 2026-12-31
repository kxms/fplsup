"""Draw the names of the crops for the camera's menus and live view: writes pictures.h.

usage: python3 crop/make_pictures.py [PREVIEW.png]
The camera shows an aspect ratio's name as a picture in four sizes. These are
drawn from the strokes below, in the camera's own file format: a header, then
16-bit pixels (alpha and grey, 4 bits each) packed with LZ4.
"""
from math import cos, hypot, pi, sin
from pathlib import Path
import struct
import sys
import zlib

LOW = .74                                                   # height of small letters


def arc(x, y, rx, ry, first, last, steps=16):
    return [(x + rx * cos(pi * (first + (last - first) * i / steps)), y + ry * sin(pi * (first + (last - first) * i / steps))) for i in range(steps + 1)]


# Lines through the middle of the strokes, y upwards, capital letters 1 high.
LETTERS = {
    "X": [[(0, 0), (.62, 1)], [(0, 1), (.62, 0)]],
    "P": [[(0, 0), (0, 1), (.27, 1), *arc(.27, .73, .27, .27, .5, -.5), (0, .46)]],
    "a": [arc(.23, LOW / 2, .23, LOW / 2, 0, 2, 32), [(.46, 0), (.46, LOW)]],
    "n": [[(0, 0), (0, LOW)], [*arc(.22, LOW - .24, .22, .24, 1, 0), (.44, 0)]],
    "1": [[(0, .8), (.2, 1), (.2, 0)]],
    "7": [[(0, 1), (.52, 1), (.16, 0)]],
    "x": [[(0, 0), (.48, LOW)], [(0, LOW), (.48, 0)]],
    ".": [[(0, 0), (0, .02)]],
}
GAP = .2                                                    # between the strokes of two letters, plus one stroke
# name, width, height, capital letter, stroke, dark edge, room left at the sides
FORMATS = [("large", 100, 43, 34, 5.2, 3, 4), ("medium", 80, 35, 27.5, 4.4, 3, 4), ("quick", 168, 102, 40, 7.2, 0, 12), ("menu", 86, 74, 21.5, 2.9, 0, 6)]
NAMES = [("xpan", "XPan"), ("tele", "1.17x")]


def draw(text, width, height, capital, stroke, edge, room):
    """Rows of (alpha, grey), 0 to 15."""
    scale = capital - stroke
    lines, x = [], 0.
    for letter in text:
        points = [p for line in LETTERS[letter] for p in line]
        lines += [[(x + a * scale, b * scale) for a, b in line] for line in LETTERS[letter]]
        x += max(a for a, _ in points) * scale + GAP * scale * .5 + stroke
    total = max(a for line in lines for a, _ in line)
    narrow = min(1, (width - 2 * room - stroke) / total)
    left, base = (width - total * narrow) / 2, (height + scale) / 2
    parts = [((left + a * narrow, base - b), (left + c * narrow, base - d)) for line in lines for (a, b), (c, d) in zip(line, line[1:]) if hypot(a - c, b - d) > 1e-6]
    rows = []
    for py in range(height):
        row = []
        for px in range(width):
            near = 1e9
            for (ax, ay), (bx, by) in parts:
                dx, dy, qx, qy = bx - ax, by - ay, px + .5 - ax, py + .5 - ay
                t = max(0, min(1, (qx * dx + qy * dy) / (dx * dx + dy * dy)))
                near = min(near, hypot(qx - t * dx, qy - t * dy))
            grey = max(0, min(1, .5 + stroke / 2 - near))
            alpha = max(grey, max(0, min(1, .5 + stroke / 2 + edge - near))) if edge else grey
            row.append((round(alpha * 15), round(grey * 15)))
        rows.append(row)
    return rows


def pack(data):
    """One LZ4 block."""
    def number(n):
        return b"" if n < 15 else bytes([255] * ((n - 15) // 255) + [(n - 15) % 255])
    out, seen, at, start = bytearray(), {}, 0, 0
    while at < len(data) - 12:
        best, back = 0, 0
        for old in seen.get(data[at:at + 4], ())[-64:]:
            n = 4
            while at + n < len(data) - 5 and data[old + n] == data[at + n]: n += 1
            if n > best: best, back = n, at - old
        step = best or 1
        if best:
            literal = data[start:at]
            out += bytes([min(15, len(literal)) << 4 | min(15, best - 4)]) + number(len(literal)) + literal + struct.pack("<H", back) + number(best - 4)
            start = at + best
        for i in range(at, at + step): seen.setdefault(data[i:i + 4], []).append(i)
        at += step
    literal = data[start:]
    return bytes(out) + bytes([min(15, len(literal)) << 4]) + number(len(literal)) + literal


def picture(rows):
    block = pack(b"".join(struct.pack("<H", a << 12 | g * 0x111) for row in rows for a, g in row))
    frame = struct.pack("<I2BQBI", 0x184D2204, 0x88, 0x10, len(block) + 19, 0, len(block)) + block + bytes(4)
    return struct.pack("<4sI2H", b"XC", len(frame), len(rows[0]), len(rows)) + bytes([0, 4, 0, 0, 2, 2]) + bytes(14) + frame


def preview(path, drawings):
    width = max(len(rows[0]) for rows in drawings); lines = []
    for rows in drawings:
        for row in rows:
            line = bytearray()
            for a, g in row: line += bytes([g * 17 + (15 - a) * 6]) * 3
            line += bytes([40] * (3 * (width - len(row)))); lines.append(b"\0" + bytes(line))
    part = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">2I5B", width, len(lines), 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(b"".join(lines))) + part(b"IEND", b""))


if __name__ == "__main__":
    drawings, names, data = [], [], b""
    for name, words in NAMES:
        for size, *numbers in FORMATS:
            drawings.append(draw(words, *numbers)); names.append(f"{name.upper()}_{size.upper()} = {len(data) // 4}")
            data += picture(drawings[-1]); data += bytes(-len(data) % 4)
    values = [f"0x{v:x}" for v in struct.unpack(f"<{len(data) // 4}I", data)]
    (Path(__file__).resolve().parent / "pictures.h").write_text(
        "/* Made by make_pictures.py: the names of the crops in the camera's picture format. */\n"
        f"enum {{ {', '.join(names)} }};\nstatic const uint32_t drawn[] = {{\n" +
        "".join("    " + ", ".join(values[i:i + 12]) + ",\n" for i in range(0, len(values), 12)) + "};\n")
    if len(sys.argv) > 1: preview(sys.argv[1], drawings)
