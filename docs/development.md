# TT 语音增强维护入口

[首页](../README.md) · [正式包与源码](../CHANGELOG.md#正式包与源码) · [代码目录](#代码目录) · [构建](#从源码构建) · [离线自测](#离线测试) · [交接](#维护交接)

本机目录 `tt-bitrate-controller` 对应 `kkray983681062-bit/kekemi-tt-voice-enhancer`。接手时在仓库根目录用 `git remote get-url origin` 核对归属，用 `git status -sb` 和 `git rev-parse HEAD` 确认分支、改动和提交。离线的 `origin/main` 只反映上次同步的位置。

| 要核对什么 | 从哪里查 |
| --- | --- |
| v1.0.4 正式包 | [更新日志](../CHANGELOG.md#正式包与源码)列出标签、文件名和 SHA-256。本机留档为 `build/release-v1.0.4/release-notes.md`。 |
| 当前源码与试编译 | 按 `main` 的目录构建时，`build/manual/` 会生成与正式包同名的 EXE。`dist/` 中另有旧的本机测试版。 |
| 版本与兼容性 | [app.rc](../resources/app.rc) 只声明图标。增强器版本按发布记录核对，TT 和 ZEGO 版本只标识[兼容性样本](#兼容性记录)。 |

`build/` 和 `dist/` 由 Git 忽略。新检出可直接查[正式包与源码](../CHANGELOG.md#正式包与源码)，不需要找回本机留档。

## 代码目录

| 位置 | 职责 | 入口 |
| --- | --- | --- |
| [src/ui](../src/ui) | Windows 界面、窗口列表、勾选和保持状态 | [ui.c](../src/ui/ui.c) · [selection.h](../src/ui/selection.h) |
| [src/client](../src/client) | 查找安装位置、识别音频进程、关联主窗口 | [locator.c](../src/client/locator.c) · [target.c](../src/client/target.c) · [window_link.h](../src/client/window_link.h) |
| [src/audio](../src/audio) | 配置读写、引擎兼容性、实时采样 | [controller.c](../src/audio/controller.c) · [sdk_audio.c](../src/audio/sdk_audio.c) · [telemetry.c](../src/audio/telemetry.c) · [telemetry_core.c](../src/audio/telemetry_core.c) |
| [resources](../resources) | 应用图标和 Windows 资源 | [app.rc](../resources/app.rc) |

窗口列表按音频进程的 PID 和创建时间识别同一次运行。预览跟随当前行，批量操作跟随勾选项，已开启的码率保持跟随各自的进程。维护多开逻辑时需要分别检查这三种状态。

## 从源码构建

准备 64 位 Windows 和带 `windres` 的 MinGW-w64 工具链。以下命令使用 LLVM-MinGW 的 GCC 兼容入口，在仓库根目录的 PowerShell 里运行。产物写入 `build/manual/`。目录结构以 `main` 为准，旧标签请使用对应版本的路径。

```powershell
New-Item -ItemType Directory -Path build/manual -Force | Out-Null
$sources = @(
    'src/ui/ui.c'
    'src/audio/controller.c'
    'src/audio/telemetry.c'
    'src/audio/telemetry_core.c'
    'src/client/locator.c'
    'src/client/target.c'
    'src/audio/sdk_audio.c'
)
$flags = @('-std=c11', '-Wall', '-Wextra', '-Werror', '-O2', '-finput-charset=UTF-8')
$libs = @('-ladvapi32', '-lcomdlg32', '-lshell32', '-lole32', '-luuid', '-lm')
x86_64-w64-mingw32-windres resources/app.rc -O coff -o build/manual/icon.o
if ($LASTEXITCODE -ne 0) { throw '资源编译失败' }
x86_64-w64-mingw32-gcc @flags -municode -mwindows @sources build/manual/icon.o @libs -s -o build/manual/Kekemi-TT-Voice-Enhancer-Windows-x64.exe
if ($LASTEXITCODE -ne 0) { throw '程序编译失败' }
```

仓库和构建产物均不附带 TT 客户端或 ZEGO 引擎。应用需要自行安装的 TT 语音，下面的两项采样测试可以独立运行。

## 离线测试

只改文档时，运行 `git diff --check HEAD -- README.md CHANGELOG.md docs`，再按[代码目录](#代码目录)核对相对链接和构建输入。下面两项自测需要编译，只使用模拟采样数据，无需启动 TT 或连接麦克风。两项编译和运行都返回 0 才算通过。

```powershell
New-Item -ItemType Directory -Path build/manual -Force | Out-Null
$flags = @('-std=c11', '-Wall', '-Wextra', '-Werror', '-O2', '-finput-charset=UTF-8')
foreach ($name in @('telemetry_core_test', 'legacy_telemetry_core_test')) {
    $exe = "build/manual/$name.exe"
    x86_64-w64-mingw32-gcc @flags "tests/audio/$name.c" src/audio/telemetry_core.c -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "$name 编译失败" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "$name 测试失败" }
}
```

| 测试目录 | 适用范围 |
| --- | --- |
| [audio](../tests/audio) | 实时采样、引擎文件和音频接口检查。部分用例需要另行提供引擎文件。 |
| [locator](../tests/locator) | 安装位置、客户端位数和两版路径识别。 |
| [ui](../tests/ui) | 界面和多开行为。[多窗口用例](../tests/ui/multi_window_test.c)使用隔离测试客户端，覆盖预览、勾选、独立保持和进程重启。 |
| [fixtures](../tests/fixtures) | 模拟 TT 客户端、音频引擎和测试数据。 |
| [integration](../tests/integration) | 控制器与客户端的联合测试，部分脚本需要 Node.js、Wine 或已编译的模拟客户端。 |
| [live](../tests/live) | 真实引擎或客户端检查。部分用例会实际切换声道或修改码率。 |

不要批量运行整个测试目录。`live` 中的实机用例及 [live_validation.c](../tests/integration/live_validation.c) 可能改变正在使用的音频配置。仅在明确允许的测试环境执行，并事先记录原值。

## 兼容性记录

下表列出已验证的样本。开黑版与娱乐版各自检查码率、声道和曲线所需的接口与数据结构。若某项接口发生变化，其他通过检查的功能仍可用。

| 客户端 | ZEGO 引擎 | 验证范围 |
| --- | --- | --- |
| 开黑版 1.24.2+1 | `3.25.0.53043` | 引擎文件离线检查通过，覆盖码率、声道和曲线。未在真实房间做写入测试。 |
| 娱乐版 2.33.0 | `3.25.0.52208` | 通过离线检查。实机只读确认窗口归属、发送码率、采集和编码声道。未在该版本实机切换声道。 |
| 开黑版 1.23.0.1 | `3.25.0.52035` | 实机验证了码率、声道切换、恢复及曲线。 |
| 娱乐版 2.30.5 | `3.25.0.52036` | 实机验证了 48 → 192 kbps、单／双声道切换和恢复。 |
| 早期引擎文件 | `3.25.0.51957`（64 位）、`3.21.0.45645`（32 位、64 位） | 隔离验证三份引擎的接口与采样结构。32 位引擎另验证了 48 → 96 → 48 kbps。 |

## 维护交接

- **改动与自测**　维护人记录基线提交、改动目录、两项采样测试的结果或未运行原因。涉及选号时另记[多窗口用例](../tests/ui/multi_window_test.c)的结果，分别核对预览、勾选和独立保持。
- **待验证**　v1.0.4 的多开、独立保持和单独停止只用模拟客户端验证。新版实机多开、切换声道及接收端听感仍待验证。[旧版声道实测](stereo-test.md)只覆盖所列客户端。
- **发布记录**　发布人按实际上传的附件，在[更新日志](../CHANGELOG.md)写明正式版或试用版、标签、源码提交、文件名和校验值。兼容性结果补在上表，按[使用指南](guide.md)区分本机读数与对方反馈。
