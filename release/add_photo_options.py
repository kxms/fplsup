"""Add independent photo options to an existing composer, reusing its two published LUT pairs."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile

from build_preview import (DISPLAY_ROWS, LUT_FILES, card_members, digest,
                           package_card)


def add_packages(site, build, menu, icons, features):
    manifest = site / "packages.js"
    prefix = "window.FPL_PACKAGES = "
    packages = json.loads(manifest.read_text().removeprefix(prefix).strip().removesuffix(";"))
    downloads = site / "downloads"
    info = json.loads((build / "card/resident-build/build.json").read_text())
    if info.get("photo_features") != features:
        raise ValueError("Selected photo features differ from the compiled package")
    display = build / "display"
    rows = json.loads((display / "build.json").read_text())["menu_assets"]["rows"]
    tools = [name for name, row in DISPLAY_ROWS.items() if row in rows]
    if len(tools) != len(rows):
        raise ValueError("Unknown Tools row")
    display_key = "-".join(tools) or "none"
    update = card_members(build / "card", "both", False, display / "display.fpm",
                          build / "capture/fpl_hdr.fpm", menu, icons, True)
    home = "SD/fpSup/UI/FPSUP.BIN"
    if digest(update[home]) != "624a22d3828707e8c39cbf9aa560da911d6b95f5778ca66789b7a22f6e4d94a4":
        raise ValueError("The photo build requires the grouped HDR and Hybrid Zoom menus")
    for profile in ("lut", "lut-adjustments"):
        base = packages[f"both-{profile}-desqueeze-zoom-flip"]
        source = downloads / base["file"]
        if digest(source.read_bytes()) != base["sha256"]:
            raise ValueError("LUT source archive checksum mismatch")
        with ZipFile(source) as archive:
            if digest(archive.read(home)) != "19ea6cd0d7f5acd2f2227b2350223185e4d7a477ba648cf8ce1e082c530c670f":
                raise ValueError("Unexpected LUT home version")
            card = {f"SD/{path}": archive.read(f"SD/{path}") for path in LUT_FILES}
        card.update(update)
        for developer in (False, True):
            key = f"photo-{features}-{profile}-{display_key}" + ("-dev" if developer else "")
            target = downloads / f"fplsup-302-{key}.zip"
            package_card(target, card, "both", profile, tools, developer, photo=features)
            packages[key] = dict(file=target.name, bytes=target.stat().st_size,
                                 sha256=digest(target.read_bytes()))
    manifest.write_text(prefix + json.dumps(packages, indent=2) + ";\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("site", "build", "menu", "icons"):
        parser.add_argument(name, type=Path)
    parser.add_argument("features", choices=("hdr", "hybrid", "both"))
    add_packages(**vars(parser.parse_args()))
