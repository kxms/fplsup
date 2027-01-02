# fpLSup

**SIGMA fp L · 3.02**

[中文使用手册](https://kxms.github.io/fplsup-downloads/#zh/index) · [English guide](https://kxms.github.io/fplsup-downloads/#en/index) · [卡包下载 / Download](https://kxms.github.io/fplsup-downloads/tools/card-composer/) · [更新记录 / Releases](https://github.com/kxms/fplsup/releases) · [Build guide](release/BUILD.md)

## 功能一览 · Features

| 功能 / Feature | 具体选项 / Options |
| --- | --- |
| 快速启动 / Fast Start | 正常关机保存缓存，加快断电后的冷启动<br>Save a cache on normal shutdown to speed up cold starts after power loss. |
| 瞬间启动 / Instant Start | 保留电池关机再开机时恢复加载，可与快速启动一起使用<br>Restart faster after switching the camera off and on with the battery installed. Works alongside Fast Start. |
| LUT Manager | 导入、转换和管理 `.cube`，在 COLOR 里选用。新版支持影调、对比度、锐度和饱和度<br>Import, convert and manage `.cube` files. Select a LUT in COLOR. The new LUT version supports tone, contrast, sharpness and saturation adjustments. |
| [Ultra HDR](hdr/README.md) | 主菜单和 QS 可选 HDR（只存 JPG）或 DNG+H（JPG 和 DNG），支持镜头畸变对齐和画质记忆<br>Choose HDR (JPEG only) or DNG+H (JPEG and DNG) in the main menu or QS. The gain map follows lens distortion correction, and the camera remembers your selection. |
| [XPan / 1.17×](crop/README.md) | 宽幅或中央裁切。可保留框外取景，并把对焦点限制在框内。<br>Choose a panorama or center crop. Keep the surrounding view visible and limit focus points to the frame. |
| [眼部对焦辅助 / Eye Focus](eyefocus/README.md) | 多人选眼、十字标记、手动对焦合焦提示、放大跟随<br>Select a face or eye, show a crosshair and follow the eye in magnified MF with focus confirmation. |
| [相机信息 / Camera Info](camerainfo/README.md) | 按需保存相机设置及最近八张照片的处理参数。<br>Save settings and processing details for the last eight shots on request. |
| HDR 设置 / HDR Settings | Mild、Bright、Strong 三档强度，可选 Fine、Normal、Basic 三档 JPEG 画质<br>Choose Mild, Bright or Strong for HDR strength and Fine, Normal or Basic for JPEG quality. |
| 长曝光 / Long exposure | 照片卡包实验功能，M 挡与 B 门上限 500 秒，实际曝光时长待实机验证。<br>Experimental 500-second limit in M and Bulb for photo packages. Actual duration needs camera verification. |
| 混合变焦 / Hybrid Zoom (Photo) | 拧镜头变焦环连续裁切，取景与 JPG 共用倍率。可选 2× 或 3× 上限、广角端保护和等效焦距显示<br>Turn the zoom ring to vary the crop continuously. Live view and JPEG use the same zoom ratio. Choose a 2× or 3× limit, delay cropping at the wide end or display the effective focal length. |
| 反挤压 / Desqueeze | 取景可选 1.33×、1.6×、2×，保留原始拍摄比例<br>Preview at 1.33×, 1.6× or 2× while keeping the original squeeze in recorded files. |
| 触屏放大 / Tap Zoom | 单指轻点放大取景画面<br>Tap the screen with one finger to magnify live view. |
| 屏幕翻转 / Screen Flip | 水平镜像、旋转 180°，或两者叠加<br>Mirror the display horizontally, rotate it 180° or combine both. |
| USB 工具 / USB Tools | 查看模块状态、热加载和回收槽位<br>Check module status, hot-load modules and reclaim slots. |

下载页的 **照片功能** 可单选 Ultra HDR 或混合变焦，也可同时勾选。两项可在「系统 → fpSup」中分别调整。

Under **Photo features**, select Ultra HDR, hybrid zoom or both. Configure them under SYSTEM → fpSup.

## 测试模块 · Testing

[测试下载 / Testing](https://kxms.github.io/fplsup-downloads/tools/card-composer/#testing) · [模块与反馈 / Modules and feedback](testing/README.md)

八个测试模块默认关闭。建议一次只试一个，在对应 PR 反馈。防频闪的行噪和条带修正会影响 RAW，请先备份照片。

The eight testing modules are opt-in. Try one at a time and report results on the corresponding PR. Back up photos before testing. Flicker corrections can affect RAW files.

## Installation

1. Back up the SD card. Unzip the package and copy the contents of **SD** to the card root.
2. If you installed LUT support, place `.cube` files directly in `fpSup/LUT/` on the SD card. Create the folder if it is missing. On the camera, enable the file in SYSTEM → fpSup → LUT Manager, then select it in COLOR.
3. Keep your own `fpSup/LUT/` and `fpSup/LUTDATA/` folders when updating.

Based on fpSup and licensed under GPL-3.0. [fpSup guide](https://ijigen.github.io/fpSup/guide.html) · [LUT guide](https://ijigen.github.io/fpSup/guide/lut.html)

## Contributors

[Stefan Weiberg (@suntorytimed)](https://github.com/suntorytimed) contributed Crop, Eye Focus, Camera Info, faster feature startup and the eight modules available for community testing.

[Codex (OpenAI)](https://developers.openai.com/codex/) assisted with the port, debugging, and release preparation.
