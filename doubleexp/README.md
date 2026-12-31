# Double exposure (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/DOUBLE.BIN`. Two
photos taken one after the other become one picture, as on film. Nothing is
flashed: the loader restores the changed words at power-off, and deleting the
file removes the feature.

**Status: tested by emulation against the 3.02 image; not yet tried on a camera.**

## Menu

OK on **Double Exposure** on the fpSup page opens a page with these settings; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Double Exposure | **Off**, On | Off again after every power-on |
| Exposure Blend | **Average**, Add, Lighten | How the two are merged; can be changed between the two photos |
| Next Photo | text, Start Over | `Off`, `1st of 2`, `2nd of 2`, `Use DNG+JPEG` or `No Memory`; Start Over forgets the first photo |

- **Average**: each photo counts half, as if both had been exposed one stop less.
- **Add**: the light of both together. Expose each about one stop darker.
- **Lighten**: the brighter of the two at every point, for lights before a dark background.

## What is saved

Set the image format to **DNG+JPEG**; with other formats the photos are not merged.

| | DNG | JPEG |
|---|---|---|
| First photo | as usual | as usual |
| Second photo | RAW data as usual | **both photos merged** |

So the RAW data of both photos is always kept, but there is no JPEG of the
second photo alone: develop it from its DNG. The camera stores the same JPEG as
preview inside the DNG, so programs that show this preview show the merged
picture until they develop the RAW data. The third photo starts a new pair.

The first photo is forgotten, and the next one is a new first photo, when

- more than 10 minutes pass, or the camera is switched off
- the camera is turned (landscape, portrait), or size or aspect ratio change
- playback, video or the HDR memory layout is entered
- the camera needs the memory, for example in a long series or for Composite Low ISO

A photo that is not DNG+JPEG also ends the pair, except DNG only, which is
ignored like brackets and HDR photos.

## How it works

- `c037db08` encodes the developed pictures of one shot. Before that (at
  `c037dc5c`) the first photo is copied, and the second is blended with that
  copy: the full size and both previews. Film grain and halation come later and
  so cover the merged picture.
- The copy (121 MB) is an ordinary block of the camera's RAW buffer memory, from
  the camera's own allocator. That memory holds 13 RAW frames; in single shots
  one or two are in use.
- The camera always comes first. `c001d038` is behind every allocation: when it
  would fail, or when Composite Low ISO asks for all 16 buffers, the copy is
  given back and the camera gets the memory. `c001ce88` changes the memory
  layout, for playback for example, and the copy is given back before that.
- Average and Add work with light, not with JPEG values: these are close to its
  square root, so the sum is `sqrt(a² + b²)`. Colors are weighted by brightness,
  and fade where the sum passes white.
- About 600 million instructions for the second photo (Lighten 105 million). The
  second photo should take one to two seconds longer to save (estimate).

## Limits

- The review picture right after the shot may still show the second photo alone.
- In a series every two photos form a pair.
- Both photos are merged as developed: change color mode or white balance in
  between and each keeps its own look.

## Build and test

```bash
python3 features/build_standalone.py doubleexp dist/DOUBLE.BIN
python3 doubleexp/test_double.py MAIN.bin dist/DOUBLE.BIN DATA.bin            # needs unicorn
python3 doubleexp/test_double.py MAIN.bin dist/DOUBLE.BIN DATA.bin chain dist/GRAIN.BIN dist/HALO.BIN
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/DOUBLE.BIN   # the menu, run by your card's loader
python3 features/test_together.py MAIN.bin dist/*.BIN
```
