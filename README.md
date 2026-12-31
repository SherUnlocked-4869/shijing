# 拾景 · Windows 11 本地图片查看器

> 仓库：<https://github.com/SherUnlocked-4869/shijing> · 第二轮开发接手请先读 [docs/HANDOFF.md](docs/HANDOFF.md)。

拾景是一个原生 Windows 11 本地图片查看器：照片占据主区域，打开即看，方向键连续翻图，滚轮以指针为锚点缩放，双击在适应与 100% 之间切换，透明区域以棋盘格或纯色显示。所有浏览与收藏都在本机完成，不上传图片，不修改原文件。

当前仓库交付 **M0 + M1**（第一轮），并已实现 M2/M3 的一部分基础能力（收藏、最近访问、进度恢复、网格与缩略带、深浅色、设置、全屏、信息面板）。

![浏览器模式 · 单图](docs/screenshots/browser-single.png)

| 浏览器网格 | 快看模式（浮动工具栏） |
| --- | --- |
| ![网格](docs/screenshots/browser-grid.png) | ![快看](docs/screenshots/quick-look-toolbar.png) |

## 本轮能力

- **真实文件打开**：可执行文件参数（等价外部文件激活）、打开图片/文件夹选择器、拖放单文件/多文件/文件夹；先解码并显示目标帧，再后台枚举同目录，显式目标不会被枚举结果抢走。
- **WIC 后台解码**：JPG/JPEG/PNG，按文件内容探测真实容器；EXIF 方向 1–8（含镜像）转正；透明 PNG 预乘 BGRA；截断/损坏文件给出可解释错误并允许继续翻页。
- **原生画布**：Direct3D 11 + Direct2D `SwapChainPanel`；纹理一次上传，平移/缩放只更新变换；透明底纹由画布内绘制；设备失败时自动退回 XAML 兼容显示。
- **浏览**：自然排序（`IMG_2` 在 `IMG_10` 前）、名称/修改时间/大小升降序、首尾停住不回绕、扫描期方向键缓存并只在最终目标上落图。
- **缩放与平移**：物理像素计算；适应倍率与居中；100% 像素对齐；指针锚点滚轮缩放；双击/`1` 切换实际大小；拖拽平移且不露白；小图/超大图边界夹紧；`0`、`+`、`-`、Esc 行为符合交接书。
- **结果一致性**：`PresentGate` 票据校验 + 每次选图递增代号；迟到成功/失败/预览均不能覆盖当前图；补清晰图失败保留预览并提供重试；文件监视刷新时保持当前文件身份与旧画面。
- **界面**：Fluent 风格顶栏、可收起侧栏（收藏/最近访问/设置）、缩略带（虚拟化）、网格（虚拟化、可见行 ±2 行）、空态/错误态/加载提示、信息面板、全屏、Toast、快速查看 1.8 秒自动隐藏浮动工具栏、≤660 DIP 侧栏覆盖抽屉。
- **持久化**：SQLite 3.55（交接书 001 迁移逐字建表）保存收藏、别名、置顶、排序、浏览进度、设置；`historyEpoch` 防旧写入复活历史；关闭/清除历史不影响收藏与独立进度。
- **收藏与恢复**：`Ctrl+D`/星标收藏当前文件夹、撤销取消收藏、重命名、置顶、上移/下移；重启恢复上次目录、模式、排序、当前图片与网格偏移。
- **主题**：跟随系统/浅色/深色；画布透明底纹棋盘格/白/黑；设置即时生效并持久化。

### 已确认的交互细节

- 快看模式无侧栏、无缩略带，底部为覆盖式浮动工具栏；指针静止 1.8 秒后隐藏，移动或按键即恢复，打开菜单/拖动期间不隐藏。
- 正常浏览：`Esc` 先关信息面板，再退出全屏，再从网格回单图；自由缩放回适应；已适应时保持窗口。快看模式 `Esc` 直接关窗。
- 文本编辑/模态对话框打开时不触发主快捷键；模态内 `Esc` 关闭对话框。
- 首尾越界时按钮同步禁用；损坏文件错误页提供「上一张 / 下一张」可达路径。

更多截图见 [docs/screenshots](docs/screenshots)：深色单图/网格、错误态、设置对话框、窄窗抽屉、100% 竖条样本。

## 构建

### 环境

- Windows 11 x64（本项目实测：Windows 11 家庭版 中文版 10.0.26300，16 逻辑核 / 16 GB）。
- Visual Studio 2022 Build Tools 17.14（MSVC 14.44 / v143；无需 Visual Studio IDE 或 WinUI 项目模板）。
- Windows SDK 10.0.26100.0，CMake ≥ 3.20，PowerShell 7（`pwsh`）。
- 首次还原需要访问 NuGet：`Microsoft.WindowsAppSDK.WinUI 2.3.9`、`Foundation 2.3.12`、`Base 2.0.4`、`DWrite 2.1.0`、`WebView2 1.0.3719.77`、`CppWinRT 3.0.260818.1`、`Windows.SDK.BuildTools 10.0.28000.2705`。这些会还原到用户 NuGet 缓存；应用自带 Windows App Runtime（self-contained），目标机器无需预装对应 Runtime。
- 测试/基准脚本仅使用仓库内样本；UI 与基准脚本仅用 PowerShell，不需要 Python。重新生成测试样本或 12MP 基准图时才需要 Pillow + numpy（`tools/make_samples.py`、`tools/make_benchdata.py`）。

### 命令（仓库根目录）

```powershell
.\tools\build.ps1 -Configuration Debug -Platform x64
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\test.ps1 -Configuration Debug          # 核心 + WIC + 存储 + UI 集成
.\tools\test.ps1 -Configuration Release
.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
```

输出：`out\<Configuration>\x64\app\Shijing.App.exe`（自包含目录，可直接运行）。构建日志写入 `out\logs\build-<Configuration>.log`。

> 本机环境说明：当前会话的进程环境同时含有大小写重复的代理变量（`NO_PROXY`/`no_proxy` 等），会让 MSVC 的 `CL` 任务报 MSB6001。`build.ps1` 只在启动 MSBuild 的子 `cmd` 中清空这些变量副本；测试脚本通过去重后的子进程环境调用 CMake/MSBuild，不修改系统或用户环境。

## 运行

```powershell
# 浏览模式：恢复上次文件夹；没有历史则显示引导页
.\out\Debug\x64\app\Shijing.App.exe --browser

# 打开指定文件夹（首次默认网格），或显式打开图片（单图，优先于历史位置）
.\out\Debug\x64\app\Shijing.App.exe --browser --dir "D:\Photos\Trip"
.\out\Debug\x64\app\Shijing.App.exe --browser --open "D:\Photos\Trip\IMG_2.png"

# 快看模式（模拟资源管理器/“打开方式”传入文件）
.\out\Debug\x64\app\Shijing.App.exe --quick --open "D:\Photos\Trip\IMG_2.png"
.\out\Debug\x64\app\Shijing.App.exe "D:\Photos\Trip\IMG_2.png"   # 位置参数文件默认快看

# 一次传入多个文件 → 临时列表（保持传入顺序，不写入目录进度）
.\out\Debug\x64\app\Shijing.App.exe --quick --open "D:\a.jpg" --open "D:\b.png"
```

支持的启动参数：`--browser`、`--quick`、`--open <file>`（可重复）、`--dir <folder>`、`--no-storage`（不读写数据库，会话浏览）、`--enum-delay <ms>`（测试用目录枚举延迟）、`--automation <dir>`（UI 测试通道，默认关闭）。混合传入图片与文件夹时先打开文件夹并提示分批打开。

数据位置：`%LOCALAPPDATA%\Shijing\library.db`。不会写入图片所在目录；不带 `--automation`/`SHIJING_LOG` 时不写额外日志。

### 快捷键

| 输入 | 单图 / 快看 | 网格 |
| --- | --- | --- |
| `←` `→` | 上一张 / 下一张，首尾停住 | 左右移动焦点 |
| `↑` `↓` | — | 上下移动焦点（按行） |
| `Home` `End` | 第一张 / 最后一张 | 首项 / 末项 |
| `Enter` | — | 打开焦点项并回单图 |
| `G` | 进入网格并聚焦当前项 | 回单图（当前选中项不变） |
| `1` / 双击图片 / 点击倍率 | 适应 ↔ 100%（鼠标位置或中心为锚点） | — |
| `0` / 点击「适应」 | 适应并居中 | — |
| `+` / `-` / 滚轮 | 以指针或中心缩放；`+/-` 步进 1.3 倍 | `Ctrl+滚轮` 调整列宽为增强项未做 |
| 左键拖动 | 图片溢出时平移，失去捕获立即结束 | 网格滚动不触发翻图 |
| `Ctrl+O` / `Ctrl+Shift+O` | 打开图片 / 打开文件夹 | 同左 |
| `Ctrl+D` | 收藏 / 取消收藏当前真实目录（临时列表禁用） | 同左 |
| `I` | 基础信息面板 | 同左 |
| `F11` | 全屏 / 退出全屏 | 同左 |
| `F5` | 重新枚举并核实版本 | 刷新后保持焦点位置 |
| `Esc` | 关信息 → 退全屏 → 自由缩放回适应；快看直接关窗 | 关信息 → 退全屏 → 回单图 |

## 测试与验收

`tools\test.ps1` 依次运行：

1. **CoreTests**（纯 C++20 / CMake）：`PresentGate` A/B/A、所有参考断言、视口 T05、自然排序、T03 导航/扫描期按键、文件版本、缓存/预算相关逻辑。Debug/Release 各 3 个 CTest、1067 项检查，0 失败。
2. **WicDecodeTest**：8 方向 JPEG + 8 方向 PNG、预乘透明、内容探测伪扩展名、截断/空/缺失文件、Fit/Detail/预算降级/取消。214 项检查全部通过。
3. **StorageTests**：迁移 001 逐字校验、约束、WAL、收藏/别名/置顶/重排、进度新旧写入、关闭/清除历史与纪元、重连、Unicode。44 用例 / 1650 项检查，8 个 CTest 组全部通过。
4. **UI 集成测试**（`tools\ui-test.ps1`）：启动真实 Release/Debug WinUI 3 窗口，通过应用内 `--automation` 通道驱动同一套命令处理逻辑并校验状态，9 个场景 61 项检查：
   - T01 目标帧早于 4.5 s 延迟的目录枚举出现，枚举完成后定位 `IMG_2.png`（2/4），不跳回第一张。
   - T02 截断 `IMG_11.jpg` 错误页、错误态导航可用、左键恢复 `IMG_10.jpg`；透明 `alpha.png` 正常打开并可导出画布验证。
   - T03 扫描期左/右键缓存，放行后只落最终目标；首尾截停；`IMG_1 → IMG_2 → IMG_10 → IMG_11`。
   - T04 连续快速切换 + 损坏项抢占，最终只显示 `IMG_10.jpg`；A→损坏项→A 正确回到 A。
   - T05 适应/100%（原点整数像素）/200% 补原始像素；滚轮指针锚点误差 0（≤1 物理像素）；`Esc`/`0`/`1`/`+`/`-`。
   - T06 100% 单像素竖条 PNG 帧等于原图尺寸、偏移整数；900/620 宽窗口、窄窗抽屉、回宽窗、适应倍率随画布重算。
   - T07 收藏、取消收藏、再收藏、数据库文件、重启恢复目录/单图/网格/当前图片/收藏；原文件 SHA-256 与最后写入时间不变。
   - 设置对话框、深色主题、白色背景即时生效与重启保持。

详细记录见 [docs/PROGRESS.md](docs/PROGRESS.md)；真实环境性能采样与未验证项见 [docs/PERF.md](docs/PERF.md)。

### 截图与离屏验证说明

开发时桌面会话处于锁屏，无法用系统截屏或 CUA 获取窗口像素。因此 `docs/screenshots` 的整窗图由应用内两种真实绘制结果合成：
- XAML 部分：`RenderTargetBitmap`（顶栏、侧栏、网格、缩略带、底栏、对话框、提示等）；
- 画布部分：`CanvasRenderer::saveSnapshotPng` 用同一套 D2D 绘制代码重放到 WIC 位图。
两者坐标按应用状态对齐；**不是**普通桌面截图，也不代表对 GPU 交换链最终合成到屏幕像素的可见性测量。真实翻页/缩放路径已由 UI 状态断言、`Present` 成功计数和核心测试分别验证。

## 目录结构

```text
Shijing.sln                     主应用解决方案（WinUI 3 C++/WinRT，自包含 Debug/Release x64）
src/Shijing.Core/               纯 C++20 核心：Viewport、PresentGate、Navigation、FileRevision 等
src/Shijing.App/                WinUI 3 原生应用
  App.cpp / main.cpp            启动、激活参数、IXamlMetadataProvider
  MainWindow*.cpp               窗口、画布交互、键盘、侧栏/存储、自动化测试通道
  Imaging/                      WicDecoder（WIC）、DecodeService（有界优先级队列）
  Rendering/                    CanvasRenderer（D3D11/D2D/合成交换链 + 离屏快照）
  Files/                        FolderService（Win32 枚举、自然排序、ReadDirectoryChangesW 监听）
  Ui/ Widgets/                  Fluent 主题、控件辅助、虚拟化缩略带与网格
src/Shijing.Storage/            LibraryStore（SQLite 001 迁移与查询）
third_party/sqlite/             SQLite 3.55.0 原版 amalgamation（来源/哈希见 README）
tests/CoreTests/                Core 单元测试（CMake）
tests/WicDecodeTest/            WIC 解码器测试（CMake / PowerShell）
tests/StorageTests/             存储测试（CMake）
tests/fixtures/                 回归样本：方向/透明/截断/条纹/多种容器
tests/benchdata/                4000×3000 JPEG 基准图（V1.0 性能目标口径）
tools/                          build.ps1 / test.ps1 / bench.ps1 / ui-test.ps1 / make_samples.py 等
docs/                           PROGRESS.md / PERF.md / screenshots/
```

## 工程决策与当前边界

- **程序化 WinUI 3 界面**：本机只有 VS Build Tools、没有 WinUI 的 XAML 项目模板和 XAML 编译工作负载。按交接书“缺工具链时保留原生工程、明确未实测项”的约定，窗口、控件树和事件全部用 C++/WinRT 代码创建，仍然使用 WinUI 3、C++20、Direct3D 11、Direct2D 与 WIC；未使用 `.xaml` 文件。
- **自包含未打包 exe**：当前交付为 `Shijing.App.exe` 自包含输出，文件激活通过命令行参数贯通；**MSIX 清单/文件关联注册/安装升级卸载尚未验证**，详见 PROGRESS。
- **DPR 验证范围**：当前显示会话为 100% 缩放；150%/200% 与真实多显示器切换未实测，跨 DPI 数学由 Core T05 与画布物理尺寸计算覆盖。
- **未纳入本轮**：WebP/AVIF/HEIF/GIF/APNG/BMP/ICO 的 V1.0 完整矩阵、动画播放、磁盘缩略图、资源管理器空格预览、A/B 对比、剪贴板、RAW/HDR/OCR 等后续版本能力。界面中不提供未实现的入口。

完整交接项状态、失败/未验证明细与继续开发入口见 [docs/PROGRESS.md](docs/PROGRESS.md)；第二轮接手文档见 [docs/HANDOFF.md](docs/HANDOFF.md)。
