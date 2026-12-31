"""Check a batch from render.py. Requires both modes. No golden firmware files."""
import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image

from native import SIZE


def check(folder, language):
    for mode in ("still", "cine"):
        names = set()
        for group, count in (("B", 6), ("R", 2), ("Y", 5)):
            for n in range(1, count + 1):
                page = f"Main{group}{n}"
                path = folder / f"{page}-{mode}-{language}.png"
                report = json.loads(path.with_suffix(".json").read_text())
                assert (report["page"], report["mode"], report["language"]) == (page, mode, language)
                assert not report["warnings"], (page, report["warnings"])
                commands = report["commands"]
                assert {c["kind"] for c in commands} == {"root", "text", "icon", "rect"}
                with Image.open(path) as im:
                    assert im.size == SIZE and im.getchannel("A").getextrema() == (255, 255)
                    # Check tab, body and footer all have visible content.
                    for top, bottom in ((0, 80), (99, 583), (583, 682)):
                        assert im.crop((0, top, SIZE[0], bottom)).getchannel("G").getextrema()[1] >= 150
                    if page == "MainB1":
                        assert im.getpixel((1, 88)) == (84, 186, 221, 255)
                        keys = {c.get("key") for c in commands}
                        assert f"menu_tab_shoot_{mode}" in keys
                        assert ("0158_S" in keys) == (mode == "still")
                        rows = [c for c in commands if c["kind"] == "text" and c["name"].startswith("Name")]
                        assert len(rows) == (6 if mode == "still" else 4)
                    names.add(hashlib.sha256(im.tobytes()).digest())
        assert len(names) == 13, "duplicate menu images"
        print(language, mode, "13 distinct main pages passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--lang", choices=["zh", "en"], default="zh")
    args = parser.parse_args()
    check(args.folder, args.lang)
