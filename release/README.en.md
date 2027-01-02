# fpLSup

Photo packages include an experimental 500-second limit for manual stills and Bulb. Actual integration time needs camera verification. Start with a single 40-second DNG in M at ISO 100 and check elapsed time and EXIF. Set the shutter to 30 seconds or less before rollback.

**[在线卡包组合器 / Online card composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

Choose your tools to download a ready-to-copy SD card ZIP.

[简体中文](README.zh-CN.md)

For **SIGMA fp L firmware 3.02**. Choose your startup mode and camera tools. The optional USB toolkit supports hot-loading modules and reclaiming slots.

1. Back up the SD card. Unzip the package and copy the contents of **SD** to the card root.
2. Power on and follow the included instructions. Display tools load from the card, and LUTs convert on camera.
3. Keep your own `fpSup/LUT/` and `fpSup/LUTDATA/` folders when updating.

Before copying an update, move old feature BINs out of `fpSup/`, including renamed copies such as `Test.BIN`. Keep the LUT library, caches and settings. Duplicate module IDs are skipped. Install only trusted modules.

## XPan and 1.17× crops

Assign the two crops to different factory ratios under SYSTEM → fpSup → Crop, then select a ratio in the camera's aspect ratio menu. Standalone settings may appear directly under fpSup. Wait for the card to finish writing before changing assignments. Choose Framed in Crop Zoom View to see outside the frame. Use Outer Frame to control the surround. Full-size 1.17× is now 8112 × 5392. HDR at this size awaits camera testing.

## Eye Focus and Camera Info

- Under SYSTEM → fpSup → Eye Focus, turn on Eye Crosshair. Enable Choose Among Faces to select a face or eye with Left and Right. Remove old AF-C versions before installing.
- Under SYSTEM → fpSup → Camera Info → Report, choose Save Now. Review the settings and processing details for the last eight shots in `fpSup/INFO0.TXT` or the next numbered file before sharing.

## Testing

[Modules and PR feedback](https://github.com/kxms/fplsup/tree/main/testing). All eight are off by default. Back up your pictures and try one at a time. Flicker corrections affect RAW. Double exposure uses stock DNG+JPEG. Trap Focus triggers the shutter automatically. Use single drive. Crop, Eye Focus, Camera Info and testing modules use the LUT menu, so the composer selects a LUT profile when needed. Remove the matching BIN and restart to disable.

## Photo features

Choose Ultra HDR, Hybrid Zoom or both. Photo features include both startup modes. Select any combination of Desqueeze, Tap Zoom and Screen Flip, or leave all three off. Choose either LUT version and optionally add USB tools.

- For Hybrid Zoom, use STILL, 3:2, 9.5K or 6.2K and set the camera’s own crop to 1.00×.
- In Image Quality select HDR for a JPEG or DNG+H for a JPEG plus a DNG. Under SYSTEM → fpSup → HDR, choose Mild, Bright or Strong and Fine, Normal or Basic.
- Under SYSTEM → fpSup → Hybrid Zoom (Photo), enable zoom and choose a 2× or 3× limit. You can delay cropping at the wide end and display the combined focal length. If touch focus clears the viewfinder crop, half-press the shutter to restore it.

## Installing a .cube LUT

Original and New LUTs use the same folder. Both packages include [Amber17Unit.cube](examples/Amber17Unit.cube), a warm yellow test LUT preset to a 0–1 input range.

1. Open `fpSup` at the root of the SD card and put the file directly in its `LUT` folder, for example `fpSup/LUT/MyLook.cube`. Create `LUT` if it is missing. The camera only scans .cube files directly inside that folder.
2. On the camera, open SYSTEM → fpSup → LUT Manager, select the file, press OK, choose On, and wait for conversion.
3. Open COLOR and select the LUT after OFF. The camera stores converted files in `fpSup/LUTDATA/`.

## New LUT

Select New LUT in the card composer. Choose Original LUT to download the previous version, or clear both boxes for a package without LUT.

After selecting a LUT in COLOR, use TONE to adjust the camera’s built-in tone or open COLOR details to adjust contrast, sharpness, and saturation. Each LUT retains its COLOR settings after a restart.

When switching versions, back up the card, overwrite the existing program files with the selected package, and retain your LUT and cache folders.

Based on fpSup and licensed under GPL-3.0. [fpSup guide](https://ijigen.github.io/fpSup/guide.html) · [LUT guide](https://ijigen.github.io/fpSup/guide/lut.html)

## Contributors

[Codex (OpenAI)](https://developers.openai.com/codex/) assisted with the port, debugging, and release preparation.
