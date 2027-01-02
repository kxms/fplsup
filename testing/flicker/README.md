# Flicker and row noise (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/FLICKER.BIN`. It
keeps automatic shutter speeds safe under mains light and removes light bands
and row noise from the RAW data, so the DNG and the JPEG both benefit. Nothing
is flashed: the loader restores every changed word at power-off, and deleting
the file removes the feature.

**Status: used on an fp L, where the flicker reduction appears to work; the Flicker
Warning is tested by emulation only. The numbers below come from emulation against the 3.02 image and from 130 real fp L photos, 8 of
them with lamp bands, not from measurements on the camera.**

## Menu

OK on **Flicker** on the fpSup page opens a page with these settings, on two
tabs; MENU goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Flicker Shutter | **on**/off | With mains flicker detected in A or P with Auto ISO, no automatic limit is faster than 1/100 or 1/120 |
| Flicker Warning | **on**/off | In S and M the shutter speed on the screen blinks when it would show bands under the light the camera measures |
| Flicker Band Fix | Off, **Auto**, Always | Removes light bands from the RAW before the DNG is saved and the JPEG developed |
| Row Noise Fix | Off, **ISO 1600+**, ISO 400+ | Removes the small offset that readout adds to whole rows, from this ISO |
| Flicker Rate Match | **on**/off | Learns the pulse rate of a light from one banded photo and moves later shutter speeds to whole pulses |
| Flicker Measured | e.g. 500.0 Hz, Forget | The learned rate; Forget clears it |
| Time per Photo | e.g. 0.8 s | How long this feature worked on the last photo while it was saved |
| Flicker Log | on/**off** | Describes each photo with corrected bands in `fpSup/BANDnnn.LOG` |

Settings are kept in `fpSup/FLICKER.CFG`. `python3 flicker/read_log.py FILE`
prints a `BANDnnn.LOG`.

## What changes in photos

- Black level 1024 (14 bit) and 256 (12 bit), as the camera's DNG writer has it.
- Broad bands (`band.c`): 5 to 100 light periods in the frame.
- Fine bands (`fine.c`): 90 periods up to one every 5 rows, about 0.9 to 13 kHz
  in 14 bit. Looked for in every photo, as the camera's detector cannot see them.
  A lamp touches everything, so its rate must show in most of 54 cells of the
  frame, or very clearly in a part of it; it must show in green too, as the
  sensor's own noise shows only in dim red and blue.
- Several lamps mix differently from place to place, which shifts the bands. So
  strength and phase are measured in 24 columns by 9 heights, for the rate and
  two overtones, and each of 24 x 32 tiles checks whether the planned correction
  matches its own rows. Where it does not, it is reduced or left out.
- Row noise (`rows.c`): each row is compared with its neighbors in 32 columns;
  only what both halves of the columns agree on is removed. In 12 bit that is less than
  one count, so a part of the row's pixels, spread by chance, changes by one.
- The ISO that counts for this is the photo's own, read the way the camera does it for its
  noise reduction (`c02bcfd0`), not what live view has metered since.

A 1000 Hz lamp, 8 real photos, 1/80 to 1/250 s, ISO 2500 to 6400: typical band
strength over the frame, measured separately from the correction (the noise of
that measurement alone is 0.12 to 0.22 %):

| | 1000 Hz before | after | 2000 Hz before | after |
|---|---|---|---|---|
| photo 1 | 1.63 % | 0.24 % | 0.46 % | 0.24 % |
| photo 2 | 1.56 % | 0.30 % | 0.70 % | 0.21 % |
| photo 3 | 1.03 % | 0.24 % | 1.26 % | 0.19 % |
| photo 4 | 2.11 % | 0.22 % | 1.32 % | 0.15 % |

| Other checks | Result |
|---|---|
| 122 real photos without lamp bands | none changed by the fine band part |
| Fine bands of 2 % added to 10 photos, 230 to 1150 periods | found in all 10; 1.1 % left at 0.24 % |
| 2 % added at 112 periods | found in 6 of 10 |
| 0.5 to 0.6 % added | found in 3 to 9 of 10; the rest stay as they are |
| Light on a third or half of the frame only | found in 10 of 10; dark part gains under 0.1 % |
| Row noise at ISO 6400, checked in columns not used to measure it | 1.7 -> 1.0 counts |
| Row noise in 9 real 12-bit photos, measured again afterwards by the same rule | 0.23 to 0.34 -> 0.00 counts |

The camera's 1/250 s is 1/256 s, 3.9 pulses of that lamp, which is why bands
appear at all. Once the rate is known, Flicker Rate Match sets exactly 4.

## Limits

- Without bands a row's offset is added to four packed 14-bit pixels at a time
  (`band_add14`). Blocks with pixels in the top eighth, or that would fall below
  zero, are put back and take the ordinary way, so the result is the same.
- Under 100/120 Hz light, no shutter faster than 1/100 or 1/120 is free of
  banding by timing alone. In bright light at base ISO the fast shutter is
  needed for exposure, so only the band fix helps there.
- Lights that pulse faster (many LEDs) can be matched at 1/rate, 2/rate and so
  on. ISO makes up the difference inside its limits; otherwise the exposure may
  change by a sixth of a stop. S and M are never touched, there is only the
  warning. The rate is learned
  from full-size and DC-crop stills, up to about 1 kHz in 14 bit, and forgotten
  after 30 minutes.
- Flicker Warning goes by the 50 or 60 Hz the camera finds when live view starts
  and by the rate in Flicker Measured. A fast light whose rate was not learned yet
  gives no warning.
- The camera's detector can lose the light, for instance between photos taken in quick
  succession. For the shutter speed and the search for bands, 50 or 60 Hz therefore count
  for 30 minutes after they were seen, or until Forget. The warning only goes by what is
  seen now.
- In 12 bit the sensor is read almost twice as fast: 100 Hz light gives 5.5 periods in a
  full-size photo. Bands so broad look like the scene, and are often left alone. There the
  right shutter speed is what helps.
- Flicker Shutter overrides a faster minimum shutter speed set in Auto ISO.
- The camera looks for flicker when live view starts. Auto does nothing if it
  found none for broad bands; Always does not ask, and uses stricter image checks
  instead.
- Broad bands: weak ones in busy texture are left alone. A regular subject
  (bricks, steps) whose spacing matches the light can be misread: 1 of 296
  synthetic flickering frames got worse, none of 360 clean ones was changed.
- Fine bands: exactly level fine lines across the whole width could be misread.
  At sharp edges between two lamps' light a little banding can remain.
- Row noise with wider spacing than about 12 rows is not removed, as it looks
  like the scene; nor is column noise.
- The photo part costs time while the photo is saved. In billions of
  instructions, measured on eight made-up full-size 14-bit photos: 0.04 to 0.1 to
  look for fine bands and 0.25 when there are some; 0.02 to look for broad bands
  and up to 0.09 when there are some; 0.08 to 0.13 to look for row noise from the
  ISO that is set; 0.11 to correct row noise, 0.25 to 0.3 to correct bands. In
  all 0.11 for a photo without any at low ISO and 0.77 for one with everything.
  Whatever was found is removed in one pass over the photo. Time per Photo shows
  the camera's own measurement.
- Clipped highlights cannot be recovered.
- A log being written while the next photo is taken can mix the two photos.
- With Flicker Log on, each photo with corrected bands is described in `fpSup/BANDnnn.LOG`: per color site, four
  cosine and four sine terms of the natural log of the light, then the fine wave
  and the row noise found. For broad bands, multiplying
  `raw - black` by the exponential of that wave restores the original to about
  one rounding step, except in the top eighth of the range, where the gain fades
  out, and at the gain limits.

## Build and test

```bash
python3 features/build_standalone.py flicker dist/FLICKER.BIN
clang -O2 -std=c11 flicker/band.c flicker/shutter.c flicker/test_band.c -lm -o dist/test_band
dist/test_band exact; dist/test_band shutter; dist/test_band flicker 1 0 28; dist/test_band clean 1 0 90
python3 flicker/test_flicker.py MAIN.bin dist/FLICKER.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/FLICKER.BIN   # the menu, run by your card's loader
```
