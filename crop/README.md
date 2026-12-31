# XPan crop, 1.17x crop and crop lines (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/CROP.BIN`. It adds
the 65:24 panorama format of the Hasselblad XPan, a 1.17x crop (24 mm becomes 28 mm)
and a rangefinder-like view for every aspect ratio and for the camera's own crop zoom. Nothing is flashed: the loader restores the changed
words at power-off, and deleting the file removes the feature.

**Status: confirmed on a camera: XPan, the low histogram, the names in the quick menu, and
1.17x with its lines and mask in live view, the size of the JPEG, the crop in the DNG,
the first photo after power-on, the 1.53 crop zoom, the next smaller image size, and
Crop Zoom View with its frame in every aspect ratio. Tested by emulation against the 3.02
image only: the three smallest sizes, the edged lines around 1.17x, the picture size in
playback, the new largest 1.17x size and 12 bit.**

## Menu

OK on **Crop** on the fpSup page opens a page with these settings; MENU
goes back. The page looks like the fpSup page. Photo downloads include the page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| XPan Crop | **Off**, for 21:9, 16:9, 4:3, 7:6 or 1:1 | The camera's aspect ratio of that name becomes 65:24 and is called XPan in the menus |
| 1.17x Crop | **Off**, for 21:9, 16:9, 4:3, 7:6 or 1:1 | The camera's aspect ratio of that name becomes the middle of the sensor in 3:2, both edges divided by 1.17, and is called 1.17x in the menus |
| Crop View | **Masked**, Lines | Masked: black outside the crop, as the camera does it. Lines: only two thin white lines edged in black, the picture around the crop stays visible |
| Crop Zoom View | **Zoomed**, Framed | Framed: with a crop zoom set in the camera, live view stays whole and a frame shows the photo's part of it, black or lines as chosen in Crop View. The photo is the same either way |
| Low Histogram | **on**/off | With 21:9 or XPan, histogram and waveform move from the picture to the free strip below it, wide and flat as in the cine view |

Choose here which of the camera's aspect ratios a crop replaces, then select **XPan**
or **1.17x** as the aspect ratio in the camera, in the menu or the quick menu. Off gives the ratio back. One ratio
can't be both: the crop chosen last gets it and the other is switched off.
Crop View works for every ratio the camera shows with bars, so all but 3:2. It
changes only the display, never the photo. With Crop Zoom View set to Framed there is a frame in
3:2 as well. Focus areas and exposure then go by the whole picture. Films are always shown zoomed. Settings are kept in `fpSup/CROP.CFG`.

Why not an entry of its own in the camera's menu: the camera stores the number of
the ratio for good and stops at one it doesn't know. With the card out it could
then hang at power-on. A replaced ratio is just the stock one without the card.

With 1.17x the JPEG has the pixels of the middle of the sensor, nothing is enlarged.
Width, height and diagonal are all divided by 1.17, so a 24 mm lens shows the view of
28 mm. It works in every image size, and with the camera's crop zoom it takes the middle
of what the zoom shows. In live view the frame is black, or with Lines the same white
lines edged in black on all four sides, with the whole picture around them.

| Image size | 21:9 | XPan | 1.17x |
|---|---|---|---|
| 9520 wide | 9520 x 4080 | 9520 x 3512 (33 MP) | 8112 x 5392 (44 MP) |
| 6240 wide | 6240 x 2672 | 6240 x 2304 | 5328 x 3536 |
| 4768 wide | 4768 x 2040 | 4768 x 1760 | 4080 x 2712 |
| 3840 wide | 3840 x 1648 | 3840 x 1416 | 3280 x 2184 |
| 1920 wide | 1920 x 824 | 1920 x 712 | 1648 x 1096 |

**Photos taken with an earlier version of this module.** Its largest 1.17x size was 8128 x 5400.
From about ISO 3200 on, the camera's noise reduction cuts such a photo into two parts, one of
them 4116 pixels wide, and has room for 4096: a strip in the middle of the JPEG shows the same
columns again, as if stretched. That JPEG can't be repaired; the DNG is right, develop it again. And with
the camera set to 12 bit, all 1.17x photos were read in 14 bit while the DNG said 12: a color
cast. The data is complete, only the black level (tag 50714) has to be 1024 instead of 256.
Both are fixed. Playback still knows the old size.

## How it works

- `c02df048` gives the ratio of a mode to everything that calculates with it:
  live view frame, focus areas, playback. The entry of the replaced ratio changes.
- Five tables hold the sizes in pixels: for development (`c02c8650`), for the
  place in the full picture (`c02df7e0`), for the size setting (`c0088ee0`) and
  for recognizing a photo by its size (`c02df5d0`, `c02df728`). All but
  the last change with the setting.
- The camera takes the photo's size from the list when a setting changes, and at power-on
  before this file is loaded. The size it has at work (`c0021b60`) is changed along with
  the list, so the first photo after power-on has the crop as well. Then the camera is told
  of another zoom for 0.3 seconds, so that live view is set up with the crop too.
- The table for recognizing is replaced by a longer copy with the stock sizes
  and those of both crops, so all photos are known whatever is set. `c02df1e8`, which
  goes by the shape alone, first gets the answer for XPan by the shape and for 1.17x by
  the size. The live view depends on it: the camera does not keep the chosen ratio, it
  works it out from the photo's size (`c0021c40`), and 1.17x has the shape of 3:2.
- For a photo the camera takes the largest part of the sensor that has the photo's shape
  (`c04273e0`). A 1.17x photo has a size no other has; for these `c0427bbc` narrows that
  part to its middle, even when they are developed after a change of the setting.
- The names of the ratios in the quick menu and the live view are pictures, in four
  sizes. Where the camera unpacks one, `c05fe28c`, it gets the crop's instead. These are
  drawn by `make_pictures.py`, which writes `pictures.h`.
- The live view frame is drawn by `c02fc478` (bars above and below) and
  `c02fc5c8` (left and right): two lines and two black bars over the full
  picture. For Lines, each bar shrinks to a strip of 4 pixels under its line of
  2: a white line with a black edge on both sides. In the same place the frame of 1.17x is
  drawn instead, or that of XPan in the place of a narrow ratio. `c02fb898` chooses the
  colors, three of its numbers change with Crop View.
- Lines on four sides need more than the camera's four rectangles: these are left empty, and
  the lines are drawn on the layer of the icons (`frame.h`, `features/overlay.h`). The black
  frame of the crop zoom is drawn there too.
- What the sensor reads is a row in a list, chosen by view and crop zoom. `c0436d98` collects
  what the choice is made by; for the live view of photos, and only that, `c0436f4c` gets
  100 percent instead of the zoom. Photos and films keep theirs. When the setting changes,
  the camera is told of another zoom for 0.3 seconds, so it chooses anew (`c0021b70`).
- In playback the picture size is made of small pictures, one for each number, found by name
  (`c05dc068`). There are none for the numbers of XPan and 1.17x, so these are put together
  from digits of the camera's own (`numbers.h`), in memory of the camera. Their names lead to
  the places of numbers that only a 24 MP fp uses.
- The place of the histogram is stored twice: the frame in the live view pages
  `LV_STILL_MEDIUM` and `LV_STILL_LARGE`, the curve in a table of the drawing
  code (`c05a0188`). Both change when `c05e44d0` reads the page to open it, so
  they always fit together. Size and place are those of the cine view.

## Limits

- The histogram moves when the live view is opened: after a menu, playback or a
  change of the aspect ratio. If the camera shows its first live view before
  this file is loaded, it is still in the old place: open and close the menu once.
- In manual focus the distance scale is in the same place as the low histogram.
  Switch Low Histogram off if that disturbs.
- A photo from a 24 MP fp whose width or height is one of the twelve borrowed numbers would
  show a crop's number in playback.
- With Lines, Framed and a ratio other than 3:2, the camera's own two lines can stay around the
  frame until live view opens again.
- Change XPan Crop and 1.17x Crop only when the camera has finished saving photos.
- Photos of the replaced ratio viewed while a crop has its place may be framed
  slightly wrong on the screen. The files are not affected.
- Ultra HDR JPEG capture was verified on fp L 3.02 with XPan (9520 × 3512) and 1.17× in its earlier size (8128 × 5400). Apple ImageIO recognized both ISO gain maps. By `hdr/output_window.h`, 8112 × 5392 gets the same 2032 × 1352 gain map; that, smaller sizes and DNG+H still need hardware checks.
- A photo developed again in the camera needs 1.17x chosen there.
- Without this module the camera does not know the sizes of XPan and 1.17x. How it shows such
  photos in playback then is not tested.
- The DNG keeps the whole picture, 9520 x 6328, with the crop as information
  (DefaultUserCrop), as with the camera's own ratios. Software may ignore it.
- `CROP.CFG` also holds what the live view frame was last asked for: number of times,
  ratio, image size and area. It is written with the settings and never read back.

## Build and test

```bash
python3 features/build_standalone.py crop dist/CROP.BIN
python3 crop/test_crop.py MAIN.bin dist/CROP.BIN DATA.bin   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/CROP.BIN   # the menu, run by your card's loader
python3 features/test_together.py MAIN.bin dist/*.BIN
```
