# Film grain (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/GRAIN.BIN`. It adds
film grain to JPEGs, with its own strength and size for every COLOR mode and
every LUT. DNG files stay as they are. Nothing is flashed: the loader restores
the changed words at power-off, and deleting the file removes the feature.

**Status: tested by emulation against the 3.02 image and on real photos run
through the emulated code; not yet confirmed on a camera.**

## Menu

OK on **Film Grain** on the fpSup page opens a page with these settings; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Grain Color | name | The COLOR mode or LUT selected now |
| Grain Size | Fine, **Medium**, Coarse | About 2, 5 and 8 pixels of the 61 MP image |
| Grain Strength | **Off**, Light, Medium, Strong, Extra | The list shows three at a time; UP and DOWN scroll it |

Select a color with the COLOR button, then set its grain here. Each color keeps
its own values in `fpSup/GRAIN.CFG` (the 48 most recent). LUTs are recognized by
name, so reordering them changes nothing. If another color was selected since
the page was drawn, the first choice only updates the page.

## How it works

- `c042ea00` encodes each developed image. Before that the grain goes into the
  brightness of the main image; the small preview images stay clean. The camera
  shows a preview after the shot, so zoom in to see the grain.
- The noise is generated row by row from a new seed for every photo: xorshift,
  averaged with its neighbors equally in both directions. There is no stored
  pattern, so nothing repeats.
- It is strongest in middle gray (5, 9, 14 or 21 of 255 levels, standard
  deviation) and fades to nothing at black and white. Colors are not touched.
- About 120 to 175 million instructions per 61 MP photo, only for colors with
  grain switched on.

The names of LUTs come from the LUT module's own row table (checked for LUT
0.1.10test). With an unknown version the row shows a letter instead of a name.

The tables for the noise are in memory of the camera, taken at power-on
(`spare()` in `features/standalone.h`). Without that memory there is no grain.

## Limits

- Grain is hard to compress: the camera keeps to its target file size, so with
  strong grain it may choose a lower JPEG quality.
- Images under 2400 pixels wide get none.

## Build and test

```bash
python3 features/build_standalone.py grain dist/GRAIN.BIN
python3 grain/test_grain.py MAIN.bin dist/GRAIN.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/GRAIN.BIN   # the menu, run by your card's loader
python3 features/test_together.py MAIN.bin dist/*.BIN
```
