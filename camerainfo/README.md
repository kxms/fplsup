# Camera Info (fp L 3.02)

A standalone feature file for the fpLSup v4 loader: `fpSup/INFO.BIN`. It writes a text file with
the camera's settings, those of the loaded features and how the last photos were developed, so a
fault that only one camera shows can be compared with another. Nothing is flashed, and no setting
or photo is changed.

**Status: used on an fp L: the report is written, with the settings and photos in it.**

## Use

1. After power-on, take the photo that shows the fault.
2. Open **Camera Info** on the fpSup page, choose **Report**, then **Save Now**.
3. A moment later the row shows the file's name when the page is opened again. It is in `fpSup` on
   the card: `INFO0.TXT`, then `INFO1.TXT` and so on. Files are never replaced.

## What is in it

- **Features**: every row of the fpSup page with its value.
- **Photos**: the last eight since power-on, for each its size, the part of the sensor it was
  made from, crop zoom, ratio and `shape`: width against height in thousandths. 1000 means square
  pixels, 1050 would be a photo stretched by 5 % in width.
- **At work**: photo size, ratio (1 4:3, 2 3:2, 3 16:9, 4 1:1, 5 21:9, 8 7:6), film or not, zoom.
- **Camera settings**: about 225 of them, by the camera's own names, as the number the camera
  keeps. Compare the files of two cameras to see what differs:

      diff INFO0.TXT other/INFO0.TXT

## What is not in it

No serial number, no names or texts, nothing the user has typed in, no file names, no date, time,
time zone or language, no place, no lens number, no pictures. Settings that could hold such things
are left out by name (`private` in `module.c`), and so is every setting that is a text. Read the
file before you pass it on: it is plain text.

## How it works

- The camera keeps its settings as objects in one block (`c31c8e98`), and the compiler has left
  the name of each class in the firmware. Every object is asked where its value is, the function
  that changes it tells how wide the value is, and the value is only read.
- `c0427bc4` runs when a photo's development is asked for, right behind the place where the Crop
  module sets its part of the sensor. What is asked for is remembered there.

## Limits

- `shape` is what the camera was asked to do. If it is 1000 and the JPEG is stretched all the
  same, the fault is behind that, or in the program that shows the photo.
- Films are not recorded.

## Build and test

```bash
python3 features/build_standalone.py camerainfo dist/INFO.BIN
python3 camerainfo/test_camerainfo.py MAIN.bin dist/INFO.BIN DATA.bin dist/CROP.BIN   # needs unicorn
python3 features/test_menu_page.py MAIN.bin FPLBOTH.BIN FPSUP.BIN dist/INFO.BIN   # the menu, run by your card's loader
```
