# AF-C focus (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/AF-C.BIN`. AF-C
follows the subject by phase detection without Pre-AF. Nothing is flashed: the
loader restores every changed word at power-off, and deleting the file removes
the feature.

**Status: tested by emulation against the 3.02 image; not yet confirmed on a
camera, except the eye crosshair, which works as intended on an fp L.**

## Menu

OK on **AF-C** on the fpSup page opens a page with these settings; MENU
goes back. The page looks like the fpSup page. It is part of a page file of its
own, `fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader other than Preview 12, the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| AF-C Mode | **Balanced**, Stable, Tracking | How long something else must be in the areas before focus goes there |
| AF-C Tuning | **on**/off | Off returns every AF-C value to stock, for comparison |
| AF Face/Eye Hold | **on**/off | More sensitive face detection, longer holds, no jump to the normal AF area for 0.4 s after a lost face |
| Eye Crosshair | **on**/off | Stills: with an eye found, shows the face box and two lines crossing at the eye |
| AF-C Log | **Off**, On, Save Now | On: keeps the last focus events in memory. Save Now writes them to `fpSup/AFTRACE.LOG` |

Settings are kept in `fpSup/AF-C.CFG`.

## What changes in AF-C

A half-press runs task `c0289f08`: one complete focus run after another, most of
them contrast sweeps, with the focus areas fixed at the start of each run. Here
(`module.c`, `track.c`, `hold.c`):

- The first run uses phase detection alone where it can (`c0282c20`, or a direct
  move from the same readings).
- After that no new run is needed. In every frame at rest, the areas move along
  with the detected face, eye or object, all phase readings are converted to lens
  steps, and the lens goes straight to the subject once it is more than 0.7
  depths of focus off. Steady movement is led by a prediction.
- The subject is what was focused on. Readings elsewhere count as "something
  else"; only when they last does focus go there:

| Milliseconds | Balanced | Stable | Tracking |
|---|---|---|---|
| Something else in the areas, or another face, before switching | 500 | 1500 | 200 |

- Following the subject itself is equally fast in all three modes.
- A contrast sweep happens only without a usable phase reading (`hold.c`).
- AF-S is unchanged. A lens that reports distances instead of positions is
  followed too, less closely.

Emulated with the camera's own code, readings two frames late, a walking subject:

| | Stock | This module |
|---|---|---|
| Straight at the camera, mean / worst error in depths of focus | 32 / 59 | 0.8 / 1.3 |
| Across the frame, far background | 22 / 56, 11 sweeps in 8 s | 0.9 / 1.9, no sweep |

Stock may do better on a camera: the simulation has one focus area and an ideal
lens. Values and addresses: `patches.h`. `python3 autofocus/read_log.py FILE`
prints the log.

## Limits

- Face detection is a hardware block and eyes use a built-in landmark library.
  This feature tunes both; it does not replace the classifier.

## Build and test

```bash
python3 features/build_standalone.py autofocus dist/AF-C.BIN
clang -O2 -std=c11 autofocus/test_track.c -lm -o dist/test_track && dist/test_track
python3 autofocus/test_autofocus.py MAIN.bin dist/AF-C.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/AF-C.BIN   # the menu, run by your card's loader
```
