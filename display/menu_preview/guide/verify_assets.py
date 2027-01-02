"""Regression checks for the two specific Preview 15 combinations in the guide."""
import json
from pathlib import Path
import sys

from PIL import Image

BASE = ["Camera Info", "Crop", "Eye Focus", "HDR", "Hybrid Zoom (Photo)", "LUT manager"]
EXTRA = ["AF-C", "Double Exposure", "Film Grain", "Flicker", "Halation", "Highlight Guard", "Mono Filter", "Trap Focus"]


def check(root, code, full):
    where = root / (("pages-" if full else "stable-") + code)
    trace = json.loads((where / "pages.json").read_text())
    images = trace["images"]
    expected = sorted(BASE + (EXTRA if full else []), key=str.casefold)
    assert trace["language"] == code
    assert len(trace["modules"]) == len(expected)
    assert len(images) == (21 if full else 8)
    rows = []
    pixels = set()
    for slug, page in images.items():
        commands = page["commands"]
        assert not page["warnings"], (slug, page["warnings"])
        with Image.open(where / (slug + ".png")) as im:
            assert im.size == (1024, 682)
            assert im.crop((0, 583, 1024, 682)).getchannel("G").getextrema()[1] >= 140
            pixels.add(hash(im.tobytes()))
        if slug.startswith("home-"):
            rows.extend(c["key"] for c in reversed(commands) if c["name"] == "Name"
                        and c["kind"] == "text" and c["matrix"][2] == 49 and c["key"].strip())
            assert any(c.get("key") == "FT_LOGO64_C00" for c in commands)
            tabs = sorted((c["matrix"][2], c["size"][0]) for c in commands
                          if c.get("key", "").startswith("<!FT_PAGE_DIM_"))
            assert tabs == ([(0, 341), (341, 341), (682, 342)] if full else [])
    assert rows == expected, rows
    assert len(pixels) == len(images)
    keys = {c.get("key") for c in images["crop-set"]["commands"]}
    assert {"for 21:9", "for 16:9", "Framed", "Focus Area", "In Frame", "0081"} <= keys
    print(where.name, len(images), "images,", len(rows), "menu entries")


if __name__ == "__main__":
    root = Path(sys.argv[1])
    for lang in ("zh", "en"):
        for full in (True, False):
            check(root, lang, full)
    for stem in ("stock/MainB2-still-", "stock/MainY2-still-", "stock/Y2_5-still-",
                 "stock/Y2_5_1-still-", "tools-", "pages-#/crop-set"):
        name = stem if "#" in stem else stem+"#"
        zh, en = ((root / (name.replace("#", code)+".png")).read_bytes() for code in ("zh", "en"))
        assert zh != en, stem
