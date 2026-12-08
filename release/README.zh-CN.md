# fpLSup

**[在线卡包组合器](https://kxms.github.io/fplsup-downloads/tools/card-composer/)**

勾选所需功能即可下载可写卡的 ZIP。

[English](README.en.md)

适用于 **SIGMA fp L 固件 3.02**。选择启动方式和需要的功能，下载所选卡包。USB 开发工具可选，提供模块热加载和槽位回收。

1. 备份 SD 卡。解压 ZIP，把 **SD** 文件夹中的内容复制到卡根目录。
2. 开机后按包内说明启用所选功能。显示工具随卡启动，LUT 在机内转换。
3. 更新时保留自己的 `fpSup/LUT/` 和 `fpSup/LUTDATA/`。

## Ultra HDR 照片

在组合页勾选「Ultra HDR 照片」。相机设为 STILL、61 MP（9.5K、3:2），在画质菜单选 HDR 只存 JPG，或选 DNG+H 同时保存 JPG 和 DNG。两种模式都采用原厂畸变对齐。

在「系统 → fpSup → HDR Strength」选择 Mild、Bright 或 Strong，默认 Mild。

## 新版 LUT

在下载页勾选「新版 LUT」。改回「原版 LUT」即可下载原版卡包。两项都取消时，下载的卡包不含 LUT。

导入和转换 .cube 仍在「系统 → fpSup → LUT Manager」完成。用 COLOR 选择 LUT，再用 TONE 调节原厂影调，或在 COLOR 详情页调节对比度、锐度和饱和度。每支 LUT 的 COLOR 调节会在重启后保留。

升级或切回原版时，先备份 SD 卡，用所选卡包覆盖原有程序文件，并保留上面的 LUT 和缓存目录。

本项目基于 fpSup，许可证为 GPL-3.0。 [fpSup 指南](https://ijigen.github.io/fpSup/guide.html) · [LUT 使用说明](https://ijigen.github.io/fpSup/guide/lut.html)

## 贡献者

[Codex（OpenAI）](https://developers.openai.com/codex/)协助移植、调试和发布准备。
