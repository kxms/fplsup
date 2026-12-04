# fpLSup

**[在线卡包组合器 / Online card composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

Open the card library ZIP from the [private preview](https://github.com/kxms/fplsup/releases/tag/untagged-2492fa86cc474c77d148), then choose tools and download the matching SD card ZIP. To build a new package from your own SIGMA firmware, download the selection JSON and the corresponding source ZIP from the site.

[简体中文](release/README.zh-CN.md) · [Build and test status](release/BUILD.md)

For **SIGMA fp L firmware 3.02**. Choose your startup mode and camera tools. The optional USB toolkit supports hot-loading modules and reclaiming slots.

1. Back up the SD card. Unzip the package and copy the contents of **SD** to the card root.
2. Power on and follow the included instructions. Display tools load from the card, and LUTs convert on camera.
3. Keep your own `fpSup/LUT/` and `fpSup/LUTDATA/` folders when updating.

Based on fpSup and licensed under GPL-3.0. [fpSup guide](https://ijigen.github.io/fpSup/guide.html) · [LUT guide](https://ijigen.github.io/fpSup/guide/lut.html)

## Contributors

[Codex (OpenAI)](https://developers.openai.com/codex/) assisted with the port, debugging, and release preparation.
