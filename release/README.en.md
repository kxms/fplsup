# fpLSup

**[在线卡包组合器 / Online card composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

Choose your tools to download a ready-to-copy SD card ZIP.

[简体中文](README.zh-CN.md)

For **SIGMA fp L firmware 3.02**. Choose your startup mode and camera tools. The optional USB toolkit supports hot-loading modules and reclaiming slots.

1. Back up the SD card. Unzip the package and copy the contents of **SD** to the card root.
2. Power on and follow the included instructions. Display tools load from the card, and LUTs convert on camera.
3. Keep your own `fpSup/LUT/` and `fpSup/LUTDATA/` folders when updating.

## New LUT

Select New LUT in the card composer. Choose Original LUT to download the previous version, or clear both boxes for a package without LUT.

Import and convert .cube files in SYSTEM → fpSup → LUT Manager. Select a LUT in COLOR, then open its details to adjust contrast, sharpness and saturation. Each LUT retains these settings after a restart. Live view keeps the previous look until the newly selected LUT is ready.

When switching versions, back up the card, overwrite the existing program files with the selected package, and retain your LUT and cache folders.

Based on fpSup and licensed under GPL-3.0. [fpSup guide](https://ijigen.github.io/fpSup/guide.html) · [LUT guide](https://ijigen.github.io/fpSup/guide/lut.html)

## Contributors

[Codex (OpenAI)](https://developers.openai.com/codex/) assisted with the port, debugging, and release preparation.
