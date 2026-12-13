# fpLSup

**[在线卡包组合器 / Online card composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

For **SIGMA fp L firmware 3.02** · [简体中文](release/README.zh-CN.md) · [Build guide](release/BUILD.md)

## 功能一览 · Features

| 功能 | 具体选项 |
| --- | --- |
| 快速启动 / Fast Start | 正常关机保存缓存，加快断电后的冷启动 |
| 瞬间启动 / Instant Start | 保留电池关机再开机时恢复加载，可与快速启动一起使用 |
| LUT Manager | 导入、转换和管理 `.cube`，在 COLOR 里选用。新版支持影调、对比度、锐度和饱和度 |
| [Ultra HDR](hdr/README.md) | 主菜单和 QS 可选 HDR（只存 JPG）或 DNG+H（JPG 和 DNG），支持镜头畸变对齐和画质记忆 |
| HDR 设置 | Mild、Bright、Strong 三档强度，可选 Fine、Normal、Basic 三档 JPEG 画质 |
| 混合变焦 / Hybrid Zoom (Photo) | 拧镜头变焦环连续裁切，取景与 JPG 共用倍率。可选 2× 或 3× 上限、广角端保护和等效焦距显示 |
| 反挤压 / Desqueeze | 取景可选 1.33×、1.6×、2×，保留原始拍摄比例 |
| 触屏放大 / Tap Zoom | 单指轻点放大取景画面 |
| 屏幕翻转 / Screen Flip | 水平镜像、旋转 180°，或两者叠加 |
| USB 工具 | 查看模块状态、热加载和回收槽位 |

下载页的 **照片功能** 可单选 Ultra HDR 或混合变焦，也可同时勾选。两项可在「系统 → fpSup」中分别调整。

Under **Photo features**, select Ultra HDR, hybrid zoom or both. Configure them under SYSTEM → fpSup.

## Installation

1. Back up the SD card. Unzip the package and copy the contents of **SD** to the card root.
2. If you installed LUT support, place `.cube` files directly in `fpSup/LUT/` on the SD card. Create the folder if it is missing. On the camera, enable the file in SYSTEM → fpSup → LUT Manager, then select it in COLOR.
3. Keep your own `fpSup/LUT/` and `fpSup/LUTDATA/` folders when updating.

Based on fpSup and licensed under GPL-3.0. [fpSup guide](https://ijigen.github.io/fpSup/guide.html) · [LUT guide](https://ijigen.github.io/fpSup/guide/lut.html)

## Contributors

[Codex (OpenAI)](https://developers.openai.com/codex/) assisted with the port, debugging, and release preparation.
