# Highlight Guard (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/HIGHLGT.BIN`. In P, A
and S, photos are exposed darker when large bright areas would clip in the RAW
data. Nothing is flashed: the loader restores every changed word at power-off,
and deleting the file removes the feature.

**Status: tested by emulation against the 3.02 image; not yet confirmed on a
camera.**

## Menu

OK on **Highlight Guard** on the fpSup page opens a page with its one setting; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Highlight Guard | **Off**, Soft, Strong | How bright the brightest areas may get |

| | Soft | Strong |
|---|---|---|
| Brightest blocks left out (of 256) | 8 (3 % of the metered area) | none |
| Mean a block may reach, of full scale | 80 % | 50 % |
| Darker than stock by at most | 2 stops | 2 stops |

The mean limits are below 100 % because a block also holds pixels brighter than
its mean. The setting is kept in `fpSup/HIGHLGT.CFG`.

## How it works

- The exposure unit delivers 16 x 16 block means per color for every live view
  frame: linear RAW after black, before white balance, 12 bit times 16. Stock
  metering uses only the weighted brightness; the guard takes the highest color
  of each block, so red or blue clipping alone counts too.
- From the deciding block and the exposure of that frame follows the exposure
  that keeps it below the limit. The difference to the camera's choice is added
  to the target (`c0216ea8` live view, `c02241d0` photo) before the camera looks
  up aperture, shutter and ISO. Minimum shutter speed, Auto ISO limits and a
  chosen aperture therefore still apply.
- Stock evaluative metering depends on how near blocks are to clipping. So that
  the guard does not change what it is measured against, metering is shown the
  frame as it would have been without the guard (`c0216e58`).
- Exposure compensation is added on top as always: +1 is one stop brighter than
  without it, also when that clips.
- Live view follows by at most 1/4 stop per frame when getting darker and 1/16
  when getting brighter, and ignores changes under 1/6 stop back. Photos use the
  settled value at once. AE lock holds the guard as well.
- With Off, and always in M, Bulb, video and the camera's HDR mode, the stock
  functions run unchanged.

Sigma offers no equivalent in 3.02: metering is Evaluative, Spot or Center
Weighted, and Fill Light and Tone Curve do not change the RAW exposure.

## Limits

- Only block means exist, no count of clipped pixels. A block is 1/16 of the
  metered width and height. A lamp or sun that fills less than about half a
  block is not seen, not even with Strong; small highlights can still clip.
- About 5 % of the frame lies outside the metered area.
- With positive exposure compensation bright areas may clip in live view too.
  Their true brightness is then unknown, so live view gets darker for a moment
  to find it. If it still clips at 2 stops, the guard stays there.
- That a photo reaches the same RAW level as live view is what stock metering
  assumes; it was not measured. ISO settings below 100 may differ.
- M with Auto ISO is not guarded. Flash was not examined.

## Build and test

```bash
python3 features/build_standalone.py highlight dist/HIGHLGT.BIN
# needs unicorn; DATA.bin is the data section of your own unpacked firmware (loads at 0xC2F06A00)
python3 highlight/test_highlight.py MAIN.bin dist/HIGHLGT.BIN DATA.bin
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/HIGHLGT.BIN   # the menu, run by your card's loader
```
