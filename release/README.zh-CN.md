# fpLSup

照片功能包包含实验性长曝光，M 挡与 B 门上限为 500 秒。实际积分时长尚待实机验证。请先用 M 挡、固定 ISO 100、单张 DNG 测试 40 秒，核对拍摄时长和 EXIF。回滚前请把快门调回 30 秒以内。

**[在线卡包组合器](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

勾选所需功能即可下载可写卡的 ZIP。

[English](README.en.md)

适用于 **SIGMA fp L 固件 3.02**。选择启动方式和需要的功能，下载所选卡包。USB 开发工具可选，提供模块热加载和槽位回收。

1. 备份 SD 卡。解压 ZIP，把 **SD** 文件夹中的内容复制到卡根目录。
2. 开机后按包内说明启用所选功能。显示工具随卡启动，LUT 在机内转换。
3. 更新时保留自己的 `fpSup/LUT/` 和 `fpSup/LUTDATA/`。

更新前请把旧功能 BIN 移出 `fpSup/`，包括 `Test.BIN` 等改名副本。保留 LUT 库、缓存和设置。相同 ID 的重复模块会被跳过。请只安装可信来源的模块。

## XPan 与 1.17× 裁切

勾选裁切后，在「系统 → fpSup → Crop」将 XPan 和 1.17× 分别指定给不同的原厂比例，再在画面比例菜单选择。单独安装时设置可能直接列在 fpSup 菜单中。等写卡结束再改设置。Crop Zoom View 选 Framed 可保留框外取景。原厂 Outer Frame 决定框外显示效果。1.17× 全尺寸改为 8112 × 5392，新尺寸下的 HDR 尚待实拍确认。

## 眼部对焦辅助和相机信息

- 在「系统 → fpSup → Eye Focus」开启 Eye Crosshair。开启 Choose Among Faces 后可用左右键选择人脸或眼睛。安装前移走旧版 AF-C，避免重复绘制。
- 在「系统 → fpSup → Camera Info → Report」选择 Save Now，将设置和最近八张照片的处理参数保存为卡上 `fpSup/INFO0.TXT` 等文件。分享前请先查看内容。

## 测试

[八种模块和反馈入口](https://github.com/kxms/fplsup/tree/main/testing)。默认全部关闭。建议一次只试一个，照片先备份。条带和行噪修正会影响 RAW。双重曝光使用原厂 DNG+JPEG。陷阱对焦会自动拍摄，请使用单张模式。裁切、眼部对焦辅助、相机信息和测试模块需要 LUT 菜单，网页会自动选择一种 LUT。移走对应 BIN 后重启即可停用。

## 照片功能

在「照片功能」下单选 Ultra HDR 或混合变焦，也可同时勾选。照片功能包含两种启动方式。反挤压、触屏放大和屏幕翻转可分别勾选，也可全部取消。可选原版或新版 LUT，USB 工具按需添加。

- 混合变焦使用 STILL、3:2、9.5K 或 6.2K。原厂裁切设为 1.00×。
- 在画质菜单选 HDR（只存 JPG）或 DNG+H（另存 DNG）。在「系统 → fpSup → HDR」选 Mild、Bright、Strong 和 Fine、Normal、Basic。
- 在「系统 → fpSup → Hybrid Zoom (Photo)」开启混合变焦，选 2× 或 3× 上限。可延后广角端的裁切，并切换原厂焦距或混合焦距显示。触屏对焦后如取景恢复原视角，半按快门可恢复裁切。

## 安装 .cube LUT

原版 LUT 和新版 LUT 使用同一路径。两种卡包都附带暖黄色测试滤镜 [Amber17Unit.cube](examples/Amber17Unit.cube)，输入范围预设为 0–1。

1. 在 SD 卡根目录打开 `fpSup`，把文件直接放进 `LUT` 文件夹，例如 `fpSup/LUT/MyLook.cube`。`LUT` 不存在就新建，相机只读取这一层的 `.cube`。
2. 开机后进入「系统 → fpSup → LUT Manager」，选中该文件，按 OK 选「开启」，等转换完成。
3. 按 COLOR，在 OFF 后面选择该 LUT。相机会把转换缓存保存在 `fpSup/LUTDATA/`。

## 新版 LUT

在下载页勾选「新版 LUT」。改回「原版 LUT」即可下载原版卡包。两项都取消时，下载的卡包不含 LUT。

选中 LUT 后，用 TONE 调节原厂影调，或在 COLOR 详情页调节对比度、锐度和饱和度。每支 LUT 的 COLOR 调节会在重启后保留。

升级或切回原版时，先备份 SD 卡，用所选卡包覆盖原有程序文件，并保留上面的 LUT 和缓存目录。

本项目基于 fpSup，许可证为 GPL-3.0。 [fpSup 指南](https://ijigen.github.io/fpSup/guide.html) · [LUT 使用说明](https://ijigen.github.io/fpSup/guide/lut.html)

## 贡献者

[Codex（OpenAI）](https://developers.openai.com/codex/)协助移植、调试和发布准备。
