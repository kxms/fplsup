# Color filters for Monochrome (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/MONO.BIN`. It adds
yellow, orange, red, green and blue filters to the camera's own Monochrome
color mode, like glass filters in front of black-and-white film. Nothing is
flashed: the loader restores the changed words at power-off, and deleting the
file removes the feature.

**Status: tested by emulation against the 3.02 image, including the camera's own
matrix setup; not yet confirmed on a camera.**

## Menu

OK on **Mono Filter** on the fpSup page opens a page with these settings; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Mono Filter | **Off**, Yellow, Orange, Red, Green, Blue | The list shows three at a time; UP and DOWN scroll it |
| Filter Strength | Soft, **Normal**, Strong | How far the filter goes |

| Filter | Darker | Lighter |
|---|---|---|
| Yellow, Orange, Red (rising) | Blue sky, water, foliage | Skin, brick, red and orange things |
| Green | Red things, lips, skin a little | Foliage |
| Blue | Skin, red and yellow things | Sky, haze |

The filter works in Monochrome with every toning. Other color modes, Duotone,
LUTs and DNG files stay as they are. Grays keep their brightness, so exposure
needs no filter factor. The setting is kept in `fpSup/MONO.CFG`.

## How it works

- `c00b4d20` turns the COLOR mode into a key. Monochrome (mode 11) gives 0x01,
  and 0x10-0x17 or 0x02 with toning. No other mode uses these ten keys.
- `c02d1a18` looks the key up in a color matrix table and sends the matrix to
  the image processor. There are two such tables; the ten rows are neighbors at
  `c0b6fab0` and `c0b70140`. Stock they are neutral, and the camera removes the
  color in a later step.
- A filter writes the same mix of red, green and blue to all three outputs, as
  the camera's own Duotone rows do. The picture is gray from there on, whatever
  the later steps weigh. "Off" writes the stock numbers back.
- Every mix adds up to 512 (1.0) and stays between -511 and 1023, where
  `c02d1660` passes the numbers on without halving them.

## Limits

- Strong red and blue filters use mostly one of the sensor's colors, so noise
  shows more, as with glass filters.
- Very saturated colors opposite to the filter become black.
- It is not known yet whether live view follows at once. If not, select another
  COLOR mode and return to Monochrome.

## Build and test

```bash
python3 features/build_standalone.py monofilter dist/MONO.BIN
python3 monofilter/test_monofilter.py MAIN.bin dist/MONO.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/MONO.BIN   # the menu, run by your card's loader
python3 features/test_together.py MAIN.bin dist/*.BIN
```
