<p align="center">
  <img src="docs/images/app-icon.png" width="84" height="84" alt="">
</p>

<h1 align="center">克克咪 · TT 语音增强</h1>

<p align="center">
  为 TT 语音开黑版和娱乐版调节上行码率、切换声道，支持多窗口独立控制。
</p>

<p align="center">
  <a href="https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/latest/download/Kekemi-TT-Voice-Enhancer-Windows-x64.exe"><strong>下载 Windows x64 版</strong></a>
  &nbsp;·&nbsp; <a href="https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/latest">发布页</a>
  &nbsp;·&nbsp; <a href="CHANGELOG.md">更新日志</a>
  &nbsp;·&nbsp; <a href="docs/guide.md">使用指南</a>
  &nbsp;·&nbsp; <a href="https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/issues">问题反馈</a>
</p>

> **[v1.0.4](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases/tag/v1.0.4) 新增多开选号。** 可以只调一个窗口，也可以勾选多个窗口一起应用。每个窗口独立保持码率，开黑版和娱乐版也能分别设置。

<p align="center">
  <img src="docs/images/app-preview.png" width="820" alt="左侧显示当前窗口的实时码率、配置和声道，右侧勾选了两个独立保持码率的 TT 窗口">
  <br>
  <sub>v1.0.4 界面预览 · 窗口信息和曲线使用模拟数据</sub>
</p>

## 快速上手

1. **打开 TT 并上麦。** 运行下载的 EXE，选择「开黑版」或「娱乐版」。工具无需安装。
2. **勾选要调整的窗口。** 分不清主号和小号时，点「点窗口选号」，在 15 秒内切到目标 TT 窗口。点列表文字只切换预览。
3. **先读取，再应用。** 点「读取当前配置」记下原值，输入 **6–192 kbps** 的整数，点「应用码率」。各窗口的执行结果会显示在右侧。

## 常用操作

| 想做什么 | 怎么操作 |
| --- | --- |
| 给两个号设置不同码率 | 每次只勾选一个号，分别应用。第一个号已开启的保持会继续运行。 |
| 只停止其中一个号的保持 | 只勾选这个号，点「停止所选保持」。清空勾选不会停止保持。 |
| 查看实际发送码率 | 点窗口名称，左侧显示该窗口最近 30 秒的曲线和峰谷值。 |
| 切换人声或伴奏的声道 | 点「设为单声道」或「设为双声道」，保留当前码率。左右声道的差异取决于输入音源。 |

**关闭工具不会恢复原码率和声道。** 需要恢复时，按[使用指南](docs/guide.md)手动设回原值。多个账号共用同一个音频进程时，只能一起调整。

## 兼容与开发

码率、声道和实时曲线分别检查兼容性。TT 更新后，兼容的引擎可以自动识别。如果某项功能提示不支持，请附上 TT 版本和提示原文[反馈问题](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/issues)。

[维护入口 · 源码、构建与自测](docs/development.md) · [正式包与源码](CHANGELOG.md#正式包与源码) · [历史声道实测](docs/stereo-test.md) · [全部版本](https://github.com/kkray983681062-bit/kekemi-tt-voice-enhancer/releases)
