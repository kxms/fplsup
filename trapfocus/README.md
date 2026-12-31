# Trap focus (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/TRAP.BIN`. The camera
takes the photo by itself when a subject is there. The focus mode decides how:

- **Autofocus**, after the Auto Capture of the Nikon Z8 and Z9: the camera waits
  until something enters the focus area, focuses on it, takes the photo and goes
  back to the distance it waited at.
- **Manual focus**, the classic trap: focus on a spot by hand, and the photo is
  taken when a subject at the focus point comes into focus.

Nothing is flashed and one word of firmware code is changed until power-off; deleting the file removes the
feature.

**Status: a first version was tried on an fp L and fired out of focus with manual
focus, and never with autofocus. This version answers that; it is tested by
emulation with readings like those the camera logged, not yet on a camera.**

## Menu

OK on **Trap Focus** on the fpSup page opens a page with these settings, on three
tabs; MENU goes back. The page is part of a page file of its own,
`fpSup/UI/FPSUP.BIN`, made from the one on your card:

    python3 features/build_menu_page.py CARD/fpSup/UI/FPSUP.BIN OUT/FPSUP.BIN

Without it, or with a loader whose menu it does not know (known: Preview 12 to 14), the settings are rows of the
fpSup page instead (`features/menu.h`).

| Row | Values | Effect |
|---|---|---|
| Trap Focus | **Off**, Half Press, Always | Half Press: armed while you hold the button half way. Always: armed without a finger, for a camera on a tripod |
| MF: Fire When | **Gets Sharp**, Is Sharp, Moves & Sharp | Manual focus, see below |
| AF: Start When | **Motion**, Distance, Both | Autofocus, see below |
| Motion Sensing | Low, **Normal**, High | How much must change in the focus area to count as motion |
| Only Face/Eye | on/**off** | Works only while the camera has found a face or eye, and measures there. The camera's own Face/Eye setting must be on |
| MF: Trap Area | Focus Point, **Medium**, Large | Manual focus: where the subject has to get sharp, around the focus point. Autofocus uses the camera's focus frame |
| Focus Zone | Exact, **Normal**, Wide | How close to sharp is sharp enough: 1/4, 1/2 or 1 pixel of phase difference |
| Keep Firing | **on**/off | On: one photo after another while the subject is there. Off: one photo, then half-press the button again |
| Pause Between | 0.5 s, **1 s**, 3 s | The least time between two photos or two tries |
| Fire Early | on/**off** | Manual focus: follows an approaching subject and presses about 60 ms sooner, for the time the shutter needs |
| AF: Return Focus | **on**/off | After the photo the lens goes back to the distance it waited at |
| Trap Log | **Off**, On, Save Now | Keeps the last 32 measurements; Save Now writes `fpSup/TRAP.LOG` |

While the trap is set, corners on the screen show the area that is really
measured. The sensor measures in fields of about 12 x 3 % of the picture, so it is
larger than a small focus point.

| Corners | Meaning |
|---|---|
| White | Waiting |
| Green, closed frame | Sharp there |
| Gray | No certain reading for half a second: too little light or vertical detail |

Settings are kept in `fpSup/TRAP.CFG`. Always is not: after power-on the trap is
off, so the camera never takes photos by itself unasked.

### Autofocus

| | AF-S | AF-C |
|---|---|---|
| Always | Something enters, the camera focuses once, photo | Something enters, the camera follows it, photo |
| Half Press | The distance the camera has focused on is the trap, as with manual focus | The camera follows; photo when something enters and is sharp |

| AF: Start When | Starts |
|---|---|
| Motion | When the picture in the focus area differs from the empty scene |
| Distance | When something there is clearly nearer or farther than the empty scene |
| Both | When both agree; the fewest false starts |

Before use: put the camera on a tripod, place the focus point where the subject
will appear, focus on that distance, then switch the trap on. The camera learns the
empty scene for about a third of a second, again after each touch of the button.

### Manual focus

| MF: Fire When | Fires | As in |
|---|---|---|
| Gets Sharp | When the subject was out of focus before and now is sharp | Classic trap focus |
| Is Sharp | As soon as it is sharp, also when it was from the start | Pentax catch-in focus |
| Moves & Sharp | When the picture at the focus point has changed and is sharp | |

## Compared with the Nikon Z8 and Z9

| Nikon Auto Capture | Here |
|---|---|
| Motion, with direction, speed and size | Motion in the focus area, with three levels; no direction |
| Subject detection: people, animals, vehicles, airplanes | Faces, as the camera has nothing else |
| Distance from nearest to farthest, in meters | A clear change of distance; no meters |
| All criteria that are switched on must be met | The same (Both, Only Face/Eye) |
| Waits at the farthest distance or where it was focused | Waits where it was focused |
| Any set of focus points | The focus area the camera is set to |
| Bursts and pre-release | One photo at a time |

## How it works

- With the live view on the screen, the phase readings under the focus point are
  looked at about 80 times a second, so none is missed (`features/focus.h`). They
  need no data from the lens.
- `trap.c` decides. With manual focus, a subject so fast that it is behind the point
  of focus in one frame and in front of it in the next fires as well (Gets Sharp).
- On an fp L two out of three readings in a poor scene are uncertain and the rest
  jump by many pixels, so sooner or later one says "sharp". A photo therefore needs
  three readings in agreement, or a subject that moves evenly through the point of
  focus, and a picture that is not blurred (not with Wide). In emulation, readings
  at random fired 2 times in 24 minutes, both with the Large area.
- The frame is drawn on the overlay layer of the camera's icons, in one place shared
  with the Rangefinder module (`features/overlay.h`).
- Motion is a difference from the empty scene in 8 x 8 fields of 16 pixels each,
  without what the light changed as a whole. The scene is learned while nothing is
  there. What stays for about 20 seconds becomes part of it.
- With autofocus the camera's own half press starts its own autofocus, with
  everything that belongs to it, such as the AF-C module. The photo follows when the
  lens rests and three readings in a row are sharp, or when the camera reports focus
  and the lens rests for a quarter of a second. After 2 seconds without focus, or
  when the subject has left meanwhile, there is no photo.
- The photo is taken with the keys the camera's own button sends (Half Press) or a
  cable release (Always, `c02e7410`), so the camera treats it like any other.

## Limits

- To be checked on the camera: that the readings are fresh while nothing is pressed,
  the three zones and motion levels, the way back of the lens (`c023a4e0`), and
  whether faces are looked for without a half press. With manual focus the camera
  switches face detection off; the module keeps it running (`features/mf_faces.h`,
  described in `eyefocus/README.md`).
- A moving camera, leaves, water and shadows are motion too. Use Distance or Both
  there, or Low.
- Only what the sensor can measure can fire: at least some vertical detail and
  light. A plain wall counts as "not in focus".
- The button is held for 50 ms. Use the Single drive mode; others were not tested.
- With Always and Keep Firing the camera goes on until the card is full or the
  trap is switched off.
- In menus and in playback the trap waits. With the display asleep it was not
  tested; set the sleep timer long enough.

## Build and test

```bash
python3 features/build_standalone.py trapfocus dist/TRAP.BIN
python3 trapfocus/test_trapfocus.py MAIN.bin dist/TRAP.BIN   # needs unicorn
python3 trapfocus/test_with_range.py MAIN.bin dist/TRAP.BIN dist/RANGE.BIN
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/TRAP.BIN   # the menu, run by your card's loader
```
