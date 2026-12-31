"""Preview stock fp L 3.02 menu submissions with Pillow. See README.md."""
import argparse
from functools import lru_cache
import gc
import json
from pathlib import Path
import re
import struct

from PIL import Image, ImageChops, ImageDraw, ImageFont

from native import Engine, SIZE, firmware


def resources(main, start=0xD32140):
    """Index NBR file payloads by leaf name (the stock icon IDs)."""
    names = start + 20
    table = names + struct.unpack_from(">I", main, start + 16)[0]
    files = {}
    for i in range(struct.unpack_from(">I", main, table)[0]):
        _, name, offset, size = struct.unpack_from(">4I", main, table + 4 + i*16)
        path = main[names + name:main.index(b"\0", names + name)].decode()
        files[Path(path).name] = main[start + offset:start + offset + size]
    return files


def translations(data):
    """NDB stores a 24-bit record offset and two relative string offsets."""
    def string(pos):
        return data[pos:data.index(b"\0", pos)].decode()

    result = {}
    for i in range(struct.unpack_from("<I", data, 8)[0]):
        row = int.from_bytes(data[17 + 8*i:20 + 8*i], "little")
        key, text = struct.unpack_from("<II", data, row)
        result[string(row + key)] = string(row + text)
    return result


def unpack(block, size):
    # The camera's LZ4 variant allows a match to end the stream, without
    # the final literal sequence required by standard LZ4 decoders.
    source = iter(block)
    pixels = bytearray()

    def length(n):
        if n == 15:
            while True:
                extra = next(source)
                n += extra
                if extra < 255:
                    break
        return n

    for token in source:
        for _ in range(length(token >> 4)):
            pixels.append(next(source))
        low = next(source, None)
        if low is None:
            break
        back = low + 256 * next(source)
        if not 0 < back <= len(pixels):
            raise ValueError("invalid XCI distance")
        count = 4 + length(token & 15)
        if len(pixels) + count > size:
            raise ValueError("oversized XCI block")
        pixels.extend((pixels[-back:] * ((count + back - 1) // back))[:count])
    if len(pixels) != size:
        raise ValueError("incomplete XCI block")
    return bytes(pixels)


def decode_icon(data):
    width, height = struct.unpack_from("<HH", data, 8)
    length = struct.unpack_from("<I", data, 47)[0]
    payload = data[51:51 + (length & 0x7FFFFFFF)]
    if length < 0x80000000:
        payload = unpack(payload, width*height*2)
    # Little-endian premultiplied ARGB4444.
    bands = []
    for byte, shift in ((1, 0), (0, 4), (0, 0), (1, 4)):
        band = Image.frombytes("L", (width, height), payload[byte::2])
        bands.append(band.point(lambda x: ((x >> shift) & 15) * 17))
    return Image.merge("RGBa", bands).convert("RGBA")


class Renderer:
    def __init__(self, files, language, font):
        self.files = files
        self.zh = language == "zh"
        locale = "Simplified Chinese" if self.zh else "English"
        self.strings = translations(files[locale + ".nloc"])
        self.font = str(font or ("/System/Library/Fonts/STHeiti Light.ttc" if self.zh else
                                 "/System/Library/Fonts/Supplemental/Arial.ttf"))
        self.warnings = set()

    def icon(self, name):
        if name + ".xci" not in self.files:
            self.warnings.add(f"missing icon {name!r}")
            return Image.new("RGBA", (1, 1))
        return decode_icon(self.files[name + ".xci"])

    @lru_cache(maxsize=32)
    def face(self, size):
        # Approximate the Ricoh typeface and horizontal scale.
        return ImageFont.truetype(self.font, round(size * (0.80 if self.zh else 0.91)))

    def label(self, key, size, color, literal=False):
        value = self.strings.get(key, key)
        if literal:
            value = key
        elif key not in self.strings:
            self.warnings.add(f"literal or unresolved text {key!r}")
        font = self.face(size)
        parts = []
        for part in re.split(r"(<![^>]+>)", value):
            if not part:
                continue
            if part.startswith("<!"):
                tile = self.icon(part[2:-1].split(",")[0])
            else:
                if "\n" in part:
                    self.warnings.add(f"multiline text {key}")
                    part = part.replace("\n", " ")
                tile = Image.new("RGBA", (int(font.getlength(part)) + 3, size + 4))
                ImageDraw.Draw(tile).text((0, tile.height//2), part, font=font, anchor="lm", fill=color)
                if not self.zh or (literal and part.isascii()):
                    tile = tile.resize((round(tile.width * 0.85), tile.height))
            parts.append(tile)
        line = Image.new("RGBA", (sum(t.width for t in parts), max(t.height for t in parts)))
        x = 0
        for tile in parts:
            line.alpha_composite(tile, (x, (line.height - tile.height)//2))
            x += tile.width
        return line

    def draw(self, commands):
        self.warnings.clear()
        canvas = Image.new("RGBA", SIZE)
        for cmd in commands:
            kind, name = cmd["kind"], cmd["name"]
            if kind == "root":
                continue
            if kind == "unsupported":
                self.warnings.add(f"unsupported component {name} {cmd['schema']}")
                continue
            a, b, x, c, d, y = cmd["matrix"]
            if (a, b, c, d) != (1, 0, 0, 1):
                self.warnings.add(f"unsupported transform {name}")
            width, height = map(round, cmd["size"])
            color = tuple(cmd["color"].to_bytes(4, "big"))
            if kind == "rect":
                if not (0 < width <= 4096 and 0 < height <= 4096):
                    self.warnings.add(f"invalid rectangle {name}")
                    continue
                tile = Image.new("RGBA", (width, height), color if cmd["fill"] else None)
                if cmd["border"]:
                    ImageDraw.Draw(tile).rectangle((0, 0, width-1, height-1), outline=color,
                                                   width=round(cmd["border"]))
            elif kind == "icon":
                tile = self.icon(cmd["key"])
                if color != (255, 255, 255, 255):
                    tile = ImageChops.multiply(tile, Image.new("RGBA", tile.size, color))
            else:
                key = cmd["key"]
                if not self.strings.get(key, key):
                    continue
                tile = self.label(key, cmd["font_size"], color, cmd.get("literal", False))
                if width > 0 and width < tile.width <= width*1.05:
                    tile = tile.resize((width, tile.height))
                if tile.width > width:
                    self.warnings.add(f"text wider than box {key}")
                ax, ay = cmd["align"]
                x += (width - tile.width) * (ax - 1) / 2
                y += (height - tile.height) * (ay - 1) / 2
            canvas.alpha_composite(tile, (round(x), round(y)))
        return canvas


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path, help="directory of unpacked MAIN and DATA")
    parser.add_argument("pages", nargs="*", help="page names or 'main' for all main tabs")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--mode", choices=["still", "cine"], default="still")
    parser.add_argument("--lang", choices=["zh", "en"], default="zh")
    parser.add_argument("--font", type=Path)
    parser.add_argument("--out", type=Path, default=Path("local/menu"))
    options = parser.parse_args()
    image, data = firmware(options.firmware)
    if options.list:
        print(*Engine(image, data).pages(), sep="\n")
        return
    renderer = Renderer(resources(image), options.lang, options.font)
    pages = options.pages or ["MainB1"]
    if "main" in pages:
        pages = [p for p in Engine(image, data).pages() if p.startswith("Main")] + [
            p for p in pages if p != "main"]
    options.out.mkdir(parents=True, exist_ok=True)
    failures = 0
    for page in dict.fromkeys(pages):
        try:
            commands = Engine(image, data).draw(page, options.mode == "still")
            canvas = renderer.draw(commands)
            target = options.out / f"{page}-{options.mode}-{options.lang}"
            canvas.save(target.with_suffix(".png"))
            report = dict(page=page, mode=options.mode, language=options.lang, font=renderer.font,
                          warnings=sorted(renderer.warnings), commands=commands)
            target.with_suffix(".json").write_text(json.dumps(report, indent=2, ensure_ascii=False))
            print(target, len(commands), *report["warnings"], flush=True)
        except Exception as exc:
            failures += 1
            print(f"{page} failed ({type(exc).__name__}) {exc}", flush=True)
        finally:
            gc.collect()  # release the VM and the callbacks referencing it
    if failures:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
