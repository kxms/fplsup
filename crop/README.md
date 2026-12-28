# XPan crop and crop lines (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/CROP.BIN`. It adds
the 65:24 panorama format of the Hasselblad XPan and a rangefinder-like view
for every aspect ratio. Nothing is flashed: the loader restores the changed
words at power-off, and deleting the file removes the feature.

**Status: tested by emulation against the 3.02 image; not yet confirmed on a
camera.**

## Menu

OK on **Crop** on the fpSup page opens a page with these settings; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader other than Preview 12, the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| XPan Crop | on/**off** | The camera's aspect ratio 21:9 becomes 65:24 and is called XPan in the menus |
| Crop View | **Masked**, Lines | Masked: black outside the crop, as the camera does it. Lines: only two thin white lines edged in black, the picture around the crop stays visible |
| Low Histogram | **on**/off | With 21:9 or XPan, histogram and waveform move from the picture to the free strip below it, wide and flat as in the cine view |

Switch XPan Crop on and select **XPan** as the aspect ratio in the camera; with
XPan Crop off the same entry is 21 : 9 again. The live view still shows 21:9 at
the top, which is a picture and not a text. Crop View works for every ratio the camera
shows with bars, so all but 3:2. It changes only the display, never the photo. Settings are kept in `fpSup/CROP.CFG`.

| Image size | 21:9 | XPan |
|---|---|---|
| 9520 wide | 9520 x 4080 | 9520 x 3512 (33 MP) |
| 6240 wide | 6240 x 2672 | 6240 x 2304 |
| 4768 wide | 4768 x 2040 | 4768 x 1760 |
| 3840 wide | 3840 x 1648 | 3840 x 1416 |
| 1920 wide | 1920 x 824 | 1920 x 712 |

## How it works

- `c02df048` gives the ratio of a mode to everything that calculates with it:
  live view frame, focus areas, playback. One entry changes from 21:9 to 65:24.
- Four tables hold the sizes in pixels: for development (`c02c8650`), for the
  place in the full picture (`c02df7e0`), for the size setting (`c0088ee0`) and
  for recognizing a photo by its size (`c02df5d0`, `c02df728`). The first three
  change with the switch.
- The table for recognizing is replaced by a longer copy with the stock sizes
  and the XPan sizes. So 21:9 and XPan photos are both known, whichever way the
  switch is set.
- The live view frame is drawn by `c02fc478` (bars above and below) and
  `c02fc5c8` (left and right): two lines and two black bars over the full
  picture. For Lines, each bar shrinks to a strip of 4 pixels under its line of
  2: a white line with a black edge on both sides. `c02fb898` chooses the
  colours, three of its numbers change with Crop View.
- The place of the histogram is stored twice: the frame in the live view pages
  `LV_STILL_MEDIUM` and `LV_STILL_LARGE`, the curve in a table of the drawing
  code (`c05a0188`). Both change when `c05e4f30` looks up the page to open it, so
  they always fit together. Size and place are those of the cine view.

## Limits

- The histogram moves when the live view is opened: after a menu, playback or a
  change of the aspect ratio. If the camera shows its first live view before
  this file is loaded, it is still in the old place until then.
- In manual focus the distance scale is in the same place as the low histogram.
  Switch Low Histogram off if that disturbs.
- Change XPan Crop only when the camera has finished saving photos.
- 21:9 photos viewed while XPan Crop is on, and the other way round, may be
  framed slightly wrong on the screen. The files are not affected.
- Without this module the camera does not know the XPan sizes. How it shows such
  photos in playback then is not tested.
- The DNG is expected to keep the whole picture with the crop as information,
  as with the camera's own ratios.

## Build and test

```bash
python3 features/build_standalone.py crop dist/CROP.BIN
python3 crop/test_crop.py MAIN.bin dist/CROP.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/CROP.BIN   # the menu, run by your card's loader
python3 features/test_together.py MAIN.bin dist/*.BIN
```
