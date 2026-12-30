# fpLSup v0.1.0-preview.14

- [中文使用手册](https://kxms.github.io/fplsup-downloads/#zh/index)配有机内菜单示意图，[下载页](https://kxms.github.io/fplsup-downloads/tools/card-composer/)提供中英文 PDF。
- Loader v4 的独立功能模块上限由 12 个提高到 32 个。实际可加载数量仍受共享内存限制。请用同一份新卡包更新加载器和模块。当前 13 个模块已一起通过模拟加载，尚未在相机上验证。

- The [English guide](https://kxms.github.io/fplsup-downloads/#en/index) includes simulated menu screens. Both PDF editions are on the [download page](https://kxms.github.io/fplsup-downloads/tools/card-composer/?lang=en).
- Loader v4 now supports up to 32 independent feature modules, up from 12, subject to available shared memory. Update the loader and modules together from the same package. All 13 current modules have loaded together in emulation. Camera testing is pending.

Before updating, back up your card. Remove previous feature BINs, including renamed copies such as `Test.BIN`. Keep your LUT library and settings. Only use trusted modules. CRC checks detect corruption but cannot authenticate code.

更新前请备份卡，移走旧功能 BIN，包括改名的 `Test.BIN`，保留 LUT 库和设置。只安装可信来源的模块，CRC 校验无法验证代码来源。

The 500-second M/B limit in photo packages remains experimental. See the [instructions](README.en.md) before use.

照片包的 M 挡和 B 门 500 秒上限仍属实验功能，请先阅读[说明](README.zh-CN.md)。
