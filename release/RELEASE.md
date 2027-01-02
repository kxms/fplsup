# fpLSup v0.1.0-preview.15

**SIGMA fp L · Firmware 3.02** · [卡包下载 / Card composer](https://kxms.github.io/fplsup-downloads/tools/card-composer/) · [中文手册](https://kxms.github.io/fplsup-downloads/#zh/index) · [English guide](https://kxms.github.io/fplsup-downloads/#en/index)

## 中文

- **裁切取景** [#12](https://github.com/kxms/fplsup/pull/12)　Framed 可保留框外画面，Focus Area 可限制框内选点。1.17× 全尺寸改为 8112 × 5392，针对高 ISO 下 JPEG 中央拉伸及 12 位模式偏色进行了修正。
- **模块启动** [#11](https://github.com/kxms/fplsup/pull/11)　加快开机文件校验，准备完成后主动请求刷新菜单。
- **眼部对焦辅助** [#13](https://github.com/kxms/fplsup/pull/13)　可用左右键切换人脸和眼睛。手动对焦支持合焦提示和眼部放大跟随。十字标记移至独立的 `EYE.BIN`。
- **相机信息** [#16](https://github.com/kxms/fplsup/pull/16)　选择 Camera Info → Report → Save Now，保存设置和最近八张照片的处理参数。分享前请检查报告。
- **测试区**　新增[陷阱对焦 #15](https://github.com/kxms/fplsup/pull/15)，同步更新原有七个模块。防频闪增加快门警告与 12 位行噪修正。陷阱对焦开启后会自动拍摄，每次开机默认关闭。

更新前请备份 SD 卡，移走旧功能 BIN 和改名副本，尤其是旧版 AF-C。保留 LUT 库与设置。新版 1.17× 的高 ISO、12 位和 HDR 实拍效果、启动耗时及自动触发仍待实机确认。

## English

- **Crop** [#12](https://github.com/kxms/fplsup/pull/12) · Keep the surrounding view visible and limit focus points to the frame. Full-size 1.17× now uses 8112 × 5392 to address stretched JPEGs at high ISO. The update also addresses a color cast in 12-bit mode.
- **Startup** [#11](https://github.com/kxms/fplsup/pull/11) · Faster module checks and a screen refresh when features are ready.
- **Eye Focus** [#13](https://github.com/kxms/fplsup/pull/13) · Select faces or eyes with Left and Right. Manual focus gains confirmation and magnified eye tracking. The crosshair now lives in `EYE.BIN`.
- **Camera Info** [#16](https://github.com/kxms/fplsup/pull/16) · Use Camera Info → Report → Save Now to record settings and processing details for the last eight shots. Review the report before sharing.
- **Testing** · Added [Trap Focus #15](https://github.com/kxms/fplsup/pull/15) and refreshed the seven existing modules. Flicker adds a shutter warning and 12-bit row noise correction. Trap Focus can fire the shutter automatically and resets to Off at startup.

Back up the card. Remove old feature BINs and renamed copies, especially older AF-C builds. Keep your LUTs and settings. Camera checks are pending for the new 1.17× output at high ISO, in 12-bit mode and with HDR, along with startup timing and automatic triggering.

Thanks to [Stefan Weiberg](https://github.com/suntorytimed) for these contributions.
