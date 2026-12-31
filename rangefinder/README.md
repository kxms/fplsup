# Rangefinder (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/RANGE.BIN`. It puts a
**rangefinder patch** over the live picture that shows the subject twice, split or
shattered until it is sharp. Help with eyes is in a module of its own, `eyefocus/`.

Nothing is flashed: the loader restores the changed words at power-off, and
deleting the file removes the feature.

**Status: tried on an fp L. In the enlarged view (4x) the patch does not follow yet: this is
a known fault. The second picture jumped and flickered in earlier versions; that is worked
on since, tested by emulation only, and so are Split Image and Microprism.**

## Menu

OK on **Rangefinder** on the fpSup page opens a page with these settings, on several
tabs; MENU goes back. The page is part of a page file of its own,
`fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Focus Patch | on/**off** | Shows the patch in manual focus |
| Patch Style | **Double Image**, Split Image, Microprism | How the patch shows the focus error, see below |
| Patch Size | Small, **Medium**, Large | A tenth, a seventh or a fifth of the picture's width |
| Patch Position | Center, Focus Point, **Face/Eye** | Face/Eye: on the eye or face the camera found, else on the focus point |
| Image Offset | Small, **Normal**, Large | How far the pictures, bands or prisms part for the same focus error |
| Confirm Zone | Exact, **Normal**, Wide | How close to sharp turns the frame green: 1/8, 1/4 or 1/2 pixel of phase difference |
| Green When Sharp | **on**/off | The frame turns green when the subject is sharp |
| Focus Peaking | on/off | The camera's own setting: its menu and this row always agree. On brings back the color used last |
| Patch Log | **Off**, On, Save Now | Keeps the last 16 measurements; Save Now writes `fpSup/RANGE.LOG` |

Settings are kept in `fpSup/RANGE.CFG`.

| Style | Out of focus | Good for |
|---|---|---|
| Double Image | A second, half transparent picture beside the first, as in a rangefinder | Subjects with a clear outline |
| Split Image | Two of four level bands are moved sideways, as in a focusing screen | Upright lines and edges |
| Microprism | Small prisms move the picture four ways, so that it looks shattered | Fine texture without a clear line |

All three use the same readings, so they are equally exact. In Split Image and
Microprism the moved parts are gray.

| Frame | Meaning |
|---|---|
| White, picture parted | Out of focus; in Double Image and Split Image the direction tells front from back |
| Green (or white), picture whole | Sharp |
| Gray, picture whole | No reading: too little detail or light, or much too far out of focus |

## How it works

- In live view the sensor's phase detection pixels deliver up to 7 x 31 readings:
  how far two views through opposite sides of the lens are apart. This is what a
  rangefinder shows with two windows, and it needs no data from the lens.
- The patch has 4 x 8 places, each moved by the reading of its own field. A sharp
  subject shows once while the background in the same patch stays double. The second
  picture is a gray copy of the live picture that lets half of the one below through.
- Green counts only the middle third of the patch, or the eye. It needs three
  readings in agreement and a picture that is not blurred (`features/confirm.h`).
- About every fourth reading of a field is certain, and those scatter by a pixel or
  more. The patch shows the mean of the last five without the lowest and highest,
  glides to a new place, and fades the second picture where the two become one
  (`features/follow.h`).
- For Face/Eye the camera's detector also runs in manual focus
  (`features/mf_faces.h`, described in `eyefocus/README.md`).
- The patch shares the overlay layer with the camera's icons. The camera copies the
  last buffer to the next one when a drawing asks for it, so no icon is missing in
  one of them (`features/overlay.h`).
- In the enlarged view the sensor reads only a part of its area; the readings are
  assigned to the picture as the camera does it (`c031edf8`). The patch then sits in
  the middle, unless the focus point is in the enlarged part.

## Limits

- In the enlarged view the patch stands still on the camera. Focus with it in the whole
  picture. To help find the cause, set Patch Log to On, enlarge, then choose Save Now.
- One field covers about 12 x 3 % of the picture. That is no depth for every pixel:
  the edge between subject and background is only roughly where the picture parts.
- The second picture is a copy of the live picture, not a second view: both are
  equally blurred when out of focus.
- The sensor compares the views sideways, so vertical detail counts, as in a
  rangefinder. If level lines give no reading, tilt the camera.
- With small apertures the two views are close together and the patch gets less
  exact. Focus wide open if in doubt.

## Build and test

```bash
python3 features/build_standalone.py rangefinder dist/RANGE.BIN
python3 rangefinder/test_rangefinder.py MAIN.bin dist/RANGE.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/RANGE.BIN   # the menu, run by your card's loader
```
