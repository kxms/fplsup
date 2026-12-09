# fpLSup

**[在线卡包组合器 / Online card composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

Choose your tools to download a ready-to-copy SD card ZIP.

The new LUT option works with the camera’s built-in Tone, contrast, sharpness, and saturation controls.

Ultra HDR is optional. At 61 MP Fine, choose HDR for a JPEG or DNG+H for a JPEG plus a DNG.

[简体中文](release/README.zh-CN.md) · [Build and test status](release/BUILD.md)

For **SIGMA fp L firmware 3.02**. Choose your startup mode and camera tools (including on-camera **Ultra HDR JPEG** in [hdr/](hdr/README.md)). The optional USB toolkit supports hot-loading modules and reclaiming slots.

1. Back up the SD card. Unzip the package and copy the contents of **SD** to the card root.
2. If you installed LUT support, place `.cube` files directly in `fpSup/LUT/` on the SD card. Create the folder if it is missing. On the camera, enable the file in SYSTEM → fpSup → LUT Manager, then select it in COLOR.
3. Keep your own `fpSup/LUT/` and `fpSup/LUTDATA/` folders when updating.

Based on fpSup and licensed under GPL-3.0. [fpSup guide](https://ijigen.github.io/fpSup/guide.html) · [LUT guide](https://ijigen.github.io/fpSup/guide/lut.html)

## Contributors

[Codex (OpenAI)](https://developers.openai.com/codex/) assisted with the port, debugging, and release preparation.
