# 更新日志

[返回首页](README.md) · [下载最新版](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/latest) · [所有发布包](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases)

日期按北京时间（UTC+8）记录。各版本标题链接到对应的发布说明和下载文件。

## [v1.0.4](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/tag/v1.0.4) · 多开选号与引擎兼容更新

2026-12-29 · [与 v1.0.3 对比](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/compare/v1.0.3...v1.0.4)

### 正式包与源码

开黑版与娱乐版共用同一个 [v1.0.4 正式包](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/download/v1.0.4/Kekemi-TT-Voice-Enhancer-Windows-x64.exe)。标签对应[发布源码 `f64a65a`](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/tree/f64a65a57c68a0c80ee3d68d2a9cd7b7fe2964d6)。发布说明记录的 SHA-256 如下。

```text
a7407d746fe58d46fcc808f0246a5268a6e253230e6e4497723297cf37d26354  Kekemi-TT-Voice-Enhancer-Windows-x64.exe
```

发布后在 [`6b6758f`](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/commit/6b6758ffab06c483d7de57d67e77cdf6007a2d4f) 整理了目录。[构建说明](docs/development.md#从源码构建)采用整理后的路径。回查标签时，主界面在 `src/ui.c`，多窗口测试在 `tests/multi_window_test.c`。

### 多开和独立保持

- 右侧新增窗口列表。勾选一个或多个窗口后，可以批量读取配置、应用码率或切换声道。点击行内文字只切换左侧预览。
- 新增「点窗口选号」「定位当前窗口」和临时备注。窗口标题相同时，可以直接切到目标窗口确认。
- 每个窗口独立回读和保持码率。新增「停止所选保持」，可以只停一个号，其他号继续运行。
- TT 重启后，新进程不会继承旧窗口的勾选、备注或保持。关闭增强器时会取消排队中的操作，等待当前操作结束。

### 识别和兼容

- 改进音频进程与可见主窗口的匹配，处理音频运行在子进程里的情况。共用同一音频进程的账号仍无法拆分控制。
- 开黑版和娱乐版分别检查码率、声道、实时曲线所需的接口和数据结构。兼容的 64 位引擎小更新可以自动识别。
- 开黑版 `1.24.2+1` 和娱乐版 `2.33.0` 已通过引擎文件离线检查。娱乐版另做了实机只读验证。多开使用模拟客户端验证，详见[兼容性记录](docs/development.md)。

## [v1.0.3](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/tag/v1.0.3) · 两版声道切换

2026-11-07 · [与 v1.0.2 对比](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/compare/v1.0.2...v1.0.3)

- 开黑版和娱乐版新增单声道、双声道切换。切换时保留原码率和编码格式。
- 切换后核对配置、采集声道和实际编码器声道。失败时尝试恢复原配置及采集模式。
- 两版均在当时的客户端上测得 192 kbps、双声道和 48 kHz 本机编码状态。[查看实测版本与恢复结果](docs/stereo-test.md)

## [v1.0.2](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/tag/v1.0.2) · 三种引擎兼容版

2026-11-05 · [与早期版本对比](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/compare/964c4612d8f69f6774fb57161420ea7388ba3e8f...v1.0.2)

- 新增 ZEGO `3.25.0.51957`（64 位）和 `3.21.0.45645`（32 位、64 位）三种引擎文件的支持。
- 适配旧版音频接口及实时码率采样，支持选择已适配的 32 位 TT 客户端。增强器仍需 64 位 Windows。
- 在隔离环境验证 32 位引擎读取、设置及恢复码率的过程，码率从 48 调到 96 kbps 后恢复至 48 kbps。

## 早期公开提交

2026-11-03

- [首次公开源码](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/commit/3c8625758cb01243d12dea130ffada6d935cdde3)，支持开黑版和娱乐版分别调节码率、自动保持及查看最近 30 秒的实时曲线。
- [加入应用图标](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/commit/964c4612d8f69f6774fb57161420ea7388ba3e8f)。
