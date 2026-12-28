# Halation for JPEGs (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/HALO.BIN`. It adds
the red-orange glow that film without an anti-halation layer shows around bright
lights. Nothing is flashed: the loader restores the changed words at power-off,
and deleting the file removes the feature.

**Status: tested by emulation against the 3.02 image; not yet confirmed on a
camera.**

## Menu (fpSup page)

| Row | Values |
|---|---|
| Halation | **Off**, Soft, Normal, Strong (press for the next one) |

The setting is kept in `fpSup/HALO.CFG` and applies to every colour mode and LUT.

## What it does

- Lights are the places where the red channel is nearly clipped (above 223 of
  255), because film halation comes from red light. A red neon sign glows, a
  blue one does not. A bright sky that is not clipped stays as it is.
- The glow has a narrow and a wide part, about 1/300 and 1/80 of the longer side
  of the picture, and looks the same in every image size and crop.
- Each pixel takes the glow in proportion to the room its red channel has left:
  lights stay white, dark surroundings turn red.
- Black and white photos get a white glow. A photo counts as black and white
  when it has no colour at all; a toned monochrome photo gets the red glow.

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
python3 features/test_together.py MAIN.bin dist/*.BIN
```
