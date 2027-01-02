# XPan crop, 1.17x crop and crop lines (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/CROP.BIN`. It adds
the 65:24 panorama format of the Hasselblad XPan, a 1.17x crop (24 mm becomes 28 mm)
and a view that keeps the whole picture around the crop, also for the camera's own crop zoom. Nothing is flashed: the loader restores the changed
words at power-off, and deleting the file removes the feature.

**Status: confirmed on a camera: XPan, the low histogram, the names in the quick menu, and
1.17x with its mask in live view, the size of the JPEG, the crop in the DNG,
the first photo after power-on, the 1.53 crop zoom, the next smaller image size,
Crop Zoom View with its frame in every aspect ratio, the half transparent frame, and the choice
of the focus point. Tested by emulation against the 3.02 image only: the three smallest sizes, the
picture size in playback, the new largest 1.17x size, 12 bit, and phase detection with the framed
crop zoom.**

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
| Crop Zoom View | **Zoomed**, Framed | Framed: with a crop zoom set in the camera, live view stays whole and a frame shows the photo's part of it. Grid and focus point keep to that part. The photo is the same either way |
| Low Histogram | **on**/off | With 21:9 or XPan, histogram and waveform move from the picture to the free strip below it, wide and flat as in the cine view |
| Focus Area | **In Frame**, Whole Picture | In Frame: the focus point stays in the photo's part of the picture, and the screen where it is chosen shows only the places that fit at the chosen size. Whole Picture: every place of the 3:2 picture, also outside the frame, to focus before something enters it. Detected faces and eyes are not limited by either |

Choose here which of the camera's aspect ratios a crop replaces, then select **XPan**
or **1.17x** as the aspect ratio in the camera, in the menu or the quick menu. Off gives the ratio back. One ratio
can't be both: the crop chosen last gets it and the other is switched off.
With Crop Zoom View set to Framed there is a frame in 3:2 as well. Exposure then goes by the whole picture. Films are always shown zoomed. Settings are kept in `fpSup/CROP.CFG`.

**What is outside the crop** looks as the camera's own live view setting **Outer Frame** says. Black: it is
hidden. Semi-transparent: it stays visible but darker, and the photo's edge gets a thin white
line edged in black. This goes for XPan, 1.17x and the framed crop zoom, and while one of them is
on for the camera's other ratios, too. With all of them off the frame is the camera's. It
changes only the display, never the photo. Earlier versions had a row Crop View for this (Masked or Lines).

Why not an entry of its own in the camera's menu: the camera stores the number of
the ratio for good and stops at one it doesn't know. With the card out it could
then hang at power-on. A replaced ratio is just the stock one without the card.

With 1.17x the JPEG has the pixels of the middle of the sensor, nothing is enlarged.
Width, height and diagonal are all divided by 1.17, so a 24 mm lens shows the view of
28 mm. It works in every image size, and with the camera's crop zoom it takes the middle
of what the zoom shows.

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
- The live view frame is laid out by `c02fc3e8`: two lines and two bars over the full picture,
  none for 3:2. Instead, all four rectangles are laid around the photo's part, in the color
  of the bars. That color is the camera's: `c02fb898` takes black, or black at 27 percent, by byte
  0x390 of the settings, which is Outer Frame. When the zoom or a crop changes, the camera is made to lay it out again.
- The line at the photo's edge is drawn on the layer of the icons (`frame.h`, `features/overlay.h`).
- The grid and the limits of the focus point go by the ratio alone, so both are asked for again
  (`inside.h`). `c03094b0` says which part of the view the grid divides, `c0303270` how its
  diagonals run. `c008b190` makes the focus frame of a column and a row, whoever moves it. When
  the zoom changes, the grid is laid out anew and a focus point outside is moved in, by the
  camera's own calls (`c0057218`, `c0055760`). It is not moved back when the zoom ends.
- A focus frame may reach 4 of 1024 parts over the edge of the photo, so one that lies on the
  frame's line has room. The camera's own limits for 21:9 and 1:1 come with the ratio given to
  `c008abc8`; where ours apply, or none, it gets 3:2, which has none.
- The dots to choose from (`dots.h`) are 49 parts of the page `FocusAreaButtonMenu_2_1`. After
  each turn of the screen task (`c055c980`) those without room are moved off the screen. The
  camera hides outer rows for 21:9 and outer columns for 1:1 by their opacity; where they can
  be chosen here, the steps of that opacity are changed in the open page.
- Each autofocus frame gets a copy of the crop zoom (`c0228d28`), and phase detection is refused
  at any other than 100 or 153 percent (`c0278f90`, `c028ce30`). With the frame the sensor is
  read as without a zoom, so 100 is given there. By emulation only so far.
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
- The live view that is open when the file is loaded has worked all this out already and keeps
  it. So once the settings are read the camera does it again, by its own calls (`late.h`):
  - Bars, lines and grid as `c02f0390` does when the number of the ratio changes, with the
    settings locked as `c0021b70` does. A crop keeps the number of the ratio it replaces, so
    by itself the camera sees no change.
  - The name by telling the display another ratio and then this one again (`c0590078`), a
    message to the screen task. No setting is touched.
  - The histogram by the screen task when it looks up that name: with the camera's own call
    for a number of an open page (`c05d26c0`), which also works out the shape that is drawn.
    No page is opened for this; reading one takes 1.4 s.
- The loader has a copy of `LV_STILL_MEDIUM` with names for its HDR photos. It is made before
  this file changes anything and takes the camera's place once live view closes. So the
  histogram is looked for in the page the camera is about to read. In a page where it is not
  found nothing is changed, not even the curve.

## Limits

- The first live view after power-on is there before this file is loaded. It gets its frame,
  the name and the histogram once the settings are read; the name says 3:2 for a moment.
- A focus field larger than the frame, as with the larger multi-point fields, stays in its middle
  and reaches over its edges. Faces outside the frame are still found.
- In manual focus the distance scale is in the same place as the low histogram.
  Switch Low Histogram off if that disturbs.
- A photo from a 24 MP fp whose width or height is one of the borrowed numbers would
  show a crop's number in playback.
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
