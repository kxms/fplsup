# Halation for JPEGs (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/HALO.BIN`. It adds
the red-orange glow that film without an anti-halation layer shows around bright
lights. Nothing is flashed: the loader restores the changed words at power-off,
and deleting the file removes the feature.

**Status: tested by emulation against the 3.02 image; not yet confirmed on a
camera.**

## Menu

OK on **Halation** on the fpSup page opens a page with its one setting; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values |
|---|---|
| Halation | **Off**, Soft, Normal, Strong. The list shows three at a time; UP and DOWN scroll it |

The setting is kept in `fpSup/HALO.CFG` and applies to every color mode and LUT.

## What it does

- Lights are the places where the red channel is nearly clipped (above 223 of
  255), because film halation comes from red light. A red neon sign glows, a
  blue one does not. A bright sky that is not clipped stays as it is.
- The glow has a narrow and a wide part, about 1/300 and 1/80 of the longer side
  of the picture, and looks the same in every image size and crop.
- Each pixel takes the glow in proportion to the room its red channel has left:
  lights stay white, dark surroundings turn red.
- Black and white photos get a white glow. A photo counts as black and white
  when it has no color at all; a toned monochrome photo gets the red glow.

## How it works

The hook replaces the call of the JPEG encoder at `c0424af0`, where the
developed image (YUYV) is ready. Film grain hooks the encoder itself, so it is
added after the glow, as on film. The image is measured in cells of 1/300 of its
longer side, blurred at that size, and the glow is added line by line. Each line
is measured before anything near it changes, so 10 KB of memory are enough.

## Limits

- JPEG only. The DNG, live view and the small preview pictures have no glow, so
  the camera may show it only when you zoom into the photo.
- Saving a JPEG takes longer. How much longer is not measured yet.
- Clipped highlights are all equally bright in a JPEG, so a white wall in the sun
  glows like a lamp.

## Build and test

```bash
python3 features/build_standalone.py halation dist/HALO.BIN
python3 halation/test_halation.py MAIN.bin dist/HALO.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/HALO.BIN   # the menu, run by your card's loader
python3 features/test_together.py MAIN.bin dist/*.BIN
```
