# Eye Focus (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/EYE.BIN`. It shows the
detected eye with a crosshair, lets you choose among several faces and eyes, and in
manual focus finds the eye, confirms when it is sharp and keeps the enlarged view on it.
It takes the place of `CROSS.BIN` and `EYE-MF.BIN`: **remove those two from the card**.

Nothing is flashed: the loader restores the changed words at power-off, and
deleting the file removes the feature.

**Status: tried on an fp L: the crosshair, detection in manual focus and the green frame in
the whole picture, also while the ring is turned, choosing among faces, following and the
immediate green border in the enlarged view, and the start with manual focus, without
opening a menu.**

## What you see

| On the screen | Meaning |
|---|---|
| Box around the face, two lines that cross at the eye | The eye the camera goes by |
| The same in green | It is sharp: from autofocus, or in manual focus from this module |
| Gray box with a cross in its middle | Another face. Its eyes are not known: the camera looks for eyes in one face only |
| Small gray cross | The other eye of the same face |
| White arrow beside the box | There is another face or eye on that side |
| Green border around the picture, in the enlarged view | The eye is sharp |

**LEFT and RIGHT** go to the next face or eye on that side, and behind the last one begin
again. The camera stays with it, autofocus too, until it was away for three seconds. With
one eye or face only, the buttons do what they always do. In the enlarged view they go
to the other eye or face, as far away as it was before enlarging.

The camera's own **Face/Eye Detection** has to be on.

## Menu

OK on **Eye Focus** on the fpSup page opens a page with these settings; MENU goes back.
The page is part of a page file of its own, `fpSup/UI/FPSUP.BIN`, made from the one
on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Eye Crosshair | **on**/off | Box and lines; off: the camera's own small frame |
| Choose Among Faces | **on**/off | Gray marks, arrows, LEFT and RIGHT |
| Eye Confirm | **on**/off | Green when the eye is sharp in manual focus |
| Eye Confirm Zone | Exact, **Normal**, Wide | How close to sharp turns green: 1/8, 1/4 or 1/2 pixel of phase difference; in the enlarged view how steep the edges at the eye have to be |
| Enlarge on Eye | on/off | The camera's own automatic enlarging when the ring is turned; its menu and this row always agree. It enlarges at the eye |
| Enlarged View Follows | **on**/off | The enlarged view goes where the eye goes, and ends when the eye has left the picture |

Enlarge on Eye is kept by the camera, the rest in `fpSup/EYE.CFG`.

## How it works

- The view is moved by the camera's own code: `c04a2d80` writes down the new place, then
  `c04a3128` asks the live view task to show it. Without the second nothing moves. The next move waits until
  the picture shows the last one, so that it does not go too far.
- `c03a5f38` tells the camera's recording task "no autofocus" in manual focus.
  Because of that `c039fda0` does not start the detector and `c039b9c8` stops it, and
  the last face stays where every reader looks. The module changes the answer for
  these two callers only.
- With AF+MF switched on, a turn of the ring sets a mark "focused by hand" (byte 0x85 of
  the status block) in every focus mode. Until the shutter button is pressed, frames are
  hidden then, and the detector is stopped and may not start. In manual focus the module
  lets the ring handler (`c039b7f0`) see AF+MF as off, which the camera does by itself with
  that setting, and takes away a mark from before. Autofocus with AF+MF is as before.
- If the detector should run and does not, it is started from the recording task, at
  most once a second (`c03892a0`, once per message). Other features of this folder that
  need faces in manual focus bring the same code; the first one loaded does it.
- `c009fba8` answers "off" when asked for the face setting in manual focus. One changed
  word (`c009fc20`) lets the user's own setting count.
  Some menus bring the "off" back, so it is checked all the time.
- The camera's frame has the color of the last autofocus (`c3435000`). In manual focus
  the module writes "in focus" there while the eye is sharp.
- The detector ranks up to five faces (`c05a6f48`) and looks for eyes in the first. The
  chosen face gets the best mark, so everything that follows the first face goes along.
  `c05a6ee0` says which eye counts.
- The camera works that answer out once and keeps it. Switched on in manual focus, it is
  "off", from before this file is loaded, and used to stay so until a menu was opened. The
  module takes away the mark "still right" (byte 5 of the setting, as `c0077dfc` does), so
  the camera asks again. When its settings block then changes from "off" to the user's
  setting, `c02f0390` makes the face frames anew and the detector starts.
- If the frames or the detector are missing for 1.5 seconds all the same, the module changes
  the setting, off and on, at most four times, and asks the live view task to set itself up
  again (`c0371608`).
- The enlarged view ends the camera's own way, by its clock for it (`c047dbd8`).
- In the whole picture sharpness comes from the sensor's phase detection pixels at the eye, three readings
  in agreement, and a picture that is not blurred (`features/confirm.h`).
- In the enlarged view these readings say the same all the time, sharp or not. There every
  picture is judged by itself (`crisp()` in `eyefocus/chase.h`): how much of the swing of the
  steepest edges at the eye lies within two pixels. Two sharp pictures of three turn the
  border green; it goes when none of the last six was sharp. In the emulator, at an assumed
  27 ms for each picture, that is 54 ms and 162 ms. The measure was worked out with 20
  eyes in fp L photos, blurred by known amounts.
- A border that comes and goes no longer makes the camera paint all its icons again.

## Limits

- To be checked on the camera: whether the detector finds eyes as well as with
  autofocus, above all in a very blurred picture.
- In the enlarged view the detector is stopped, as with autofocus. What was around the
  eye when the view was enlarged is looked for in every later picture instead
  (`eyefocus/chase.h`). Nothing is followed if no face was found before enlarging. The view
  ends half a second after the eye was lost near the edge of the picture, two seconds
  after it was lost elsewhere.
- The border starts 0.3 seconds after enlarging, when the new picture is there.
- Only a small window around the eye counts. Glasses or hair within it can turn the border
  green although they are nearer than the eye.
- With a soft lens or little contrast the edges never get steep enough. Then **turn the ring
  past the sharpest point once, then back**: from then on the best there was is the mark. In
  dim light, when noise covers the detail, green can stay away; Wide helps.
- While the picture is very blurred the camera finds no face, and there is no frame.
- The detector uses power, as it does with autofocus.

## Build and test

```bash
python3 features/build_standalone.py eyefocus dist/EYE.BIN
python3 eyefocus/test_eyefocus.py MAIN.bin dist/EYE.BIN   # needs unicorn
```
