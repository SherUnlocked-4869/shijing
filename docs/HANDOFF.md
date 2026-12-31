# 拾景 · 第二轮交付交接文档（历史归档）

> **2026-12-31 更新**：第三轮「流光 Fluid Gallery」UI/UX 重构已完成，最新交接请读 [HANDOFF_ROUND3_UI.md](HANDOFF_ROUND3_UI.md)，完整实现与限制见 [FLUID_GALLERY.md](FLUID_GALLERY.md)。以下 1–12 节保留第二轮交付的架构、不变量与历史验收记录，仍适用于后续维护。

> 交接对象：接手「拾景」后续开发的工程师或新会话。
> 仓库：<https://github.com/SherUnlocked-4869/shijing> · 分支：`main` · 当前版本：`0.1.0`（第二轮完成 M0–M4 与 M5 大部分）。
> 第二轮起点：`0d289b2`（第二轮交接文档）；本轮改动/验证见 `git log`、[PROGRESS.md](PROGRESS.md)、[PERF.md](PERF.md)、[MSIX.md](MSIX.md)。

## 0. 先看结论

- **第二轮已完成**：M2/M3 全部收尾（relink UI、收藏拖拽排序、侧栏宽度 168–320 持久化、离线恢复、监听故障注入、历史 UI、网格锚点精确恢复、≤525 DIP 紧凑布局、Ctrl+滚轮列宽、高对比度/Tab/焦点/读屏标签、信息面板跟随网格焦点、10000 张目录压测）；M4 全部（BMP/ICO/GIF/TIFF/WebP/AVIF/HEIF 静图、GIF/WebP/APNG 动画播放、512 MiB 磁盘缩略图缓存、64 MiB CPU 帧缓存、128 MiB 预读在途预算、128 MiB GPU Detail 预算/大图降级、空闲 30 秒裁剪）；M5 大部分（设备丢失注入恢复、存储不可用/坏库降级、多窗口旧历史不复活、关闭历史保留收藏进度、启动耗时埋点、打包/签名/文件激活代码/VC++ 运行库入包）。
- **真实桌面高 DPI 修复**：补 `PerMonitorV2` 清单并修正 DIP→物理像素换算；当前 150% 缩放桌面实测 `CompositionScale=1.5`、画布 1472×867 物理像素；真实 OS 截屏 + 物理鼠标/键盘验收 12/12；T05/T06 适配并通过。
- **验证结果**：Release 全量 5 套件通过（Core 1095、WIC 506、Storage 1650、Cache 789、UI 23 场景/249 项）；Debug 构建/测试通过（见 PROGRESS 最终记录）；真实桌面 12/12；设备丢失 20/20；M5 健壮性 13/13；大图 22/22；perf-extra 9/9；万张压测 20 轮外部首屏 P95 537.2ms（≤1000ms 达标）；WarmSwitch P95 5.354ms（≤50 达标）；FastFlip P95 6.199ms / 外部 162.5ms（≤200 达标）；ColdOpen 进程入口→首帧 P95 282ms（≤500 达标），外部自动化观测 P95 548ms（含进程加载前/自动化轮询）；真实 60Hz 滚轮 6s 应用渲染提交 59.05Hz；空闲 PDH 私有工作集 3.21 MiB（私有提交 152.9 MiB 含 WinUI 运行时）。
- **实机安装交付（已完成）**：NSIS Setup 安装包 `out\setup\Shijing-Setup-0.1.0-x64.exe`（16.13 MB，SHA256 `0A782816…803FC`），按当前用户安装、无需管理员/UAC/证书信任，包含 VC++ 运行库、图标、开始菜单/卸载项、可选桌面快捷方式与“打开方式”注册（不改默认应用）；`tests\setup-test.ps1` 静默安装→校验→启动已安装程序→静默卸载 **29/29 通过**。重新构建见 `tools\build-setup.ps1`，说明见 [INSTALLER.md](INSTALLER.md)。
- **可选未闭环验收**：**MSIX 安装 → 文件激活 → 升级 0.1.0.1 → 卸载**（T16 管理员部分）。当前会话是 UAC 过滤后的非管理员令牌，`Add-AppxPackage` 自签包报 `0x800B0109`（AppX 部署服务只信任机器级存储；写 `LocalMachine\TrustedPeople` 被拒绝；开发者模式亦需管理员）。签名包已产出、静态/打包/清单/VC 运行库验证通过；**管理员运行 `tests\msix-test.ps1 -Configuration Release` 即可完成剩余验收**（脚本会加/删 `LocalMachine\TrustedPeople` 信任）。详见 [MSIX.md](MSIX.md)。
- **未验证/限制**：屏幕可见 60FPS 未用 DWM/ETW/录屏核对（只测应用渲染提交）；真实物理多显示器 100/150/200% 跨屏移动、触控板/触屏未测；HEIC/AVIF/WebP 依赖系统 WIC 编解码器（HEIC 需 HEIF/HEVC 扩展，未捆绑 libwebp/libavif/libheif）；AVIF/HEIF 多帧动画不支持（WIC 只暴露单帧，按静图）；20000×20000 大图为预算降级 5792² `limitedPreview`，未做分块/区域按需解码；动画大图/Detail 帧与高帧率未压测；真实 Narrator 与实际系统高对比度切换未人工复验；Debug UI 套件见最终记录。

## 1. 立即上手

```powershell
# 仓库根目录；Windows 11 x64 + PowerShell 7（pwsh）
git clone https://github.com/SherUnlocked-4869/shijing.git
cd shijing

.\tools\build.ps1 -Configuration Debug -Platform x64
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\test.ps1 -Configuration Release     # Core + WIC + Storage + Cache + UI
.\tools\test.ps1 -Configuration Debug

.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
.\tools\bench.ps1 -Scenario ColdOpen   -Samples 30  -Configuration Release
.\tools\bench.ps1 -Scenario FastFlip   -Samples 30  -Configuration Release
.\tools\desktop-acceptance.ps1 -Configuration Release   # 真实窗口/OS 截屏/物理输入/DPI
.\tools\stress-test.ps1 -Configuration Release           # 10000 张目录 20 轮
.\tools\m5-resilience-test.ps1 -Configuration Release
.\tools\m5-device-loss-test.ps1 -Configuration Release
.\tools\large-image-test.ps1 -Configuration Release
.\tools\perf-extra.ps1 -Configuration Release -WithSendInput

# 真实运行（Release 自包含 exe）
.\out\Release\x64\app\Shijing.App.exe --browser
.\out\Release\x64\app\Shijing.App.exe --browser --dir "D:\Pictures\Trip"
.\out\Release\x64\app\Shijing.App.exe --quick --open "D:\Pictures\Trip\anim.gif"

# MSIX（安装验收需管理员 PowerShell）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0
.\tests\msix-test.ps1 -Configuration Release
```

首次构建环境：Visual Studio 2022 Build Tools 17.14（MSVC 14.44 / v143）、Windows SDK 10.0.26100.0（makeappx/signtool 亦在此）、CMake ≥3.20、PowerShell 7、NuGet 可访问。Windows App SDK 2.3.9 等 NuGet 包自动还原；应用 self-contained，目标机无需另装 Runtime（MSIX staging 已复制 VC++ 运行库 msvcp140/vcruntime140/vcruntime140_1）。

完整操作说明、快捷键与截图见 [README.md](../README.md)；组件/版本/系统依赖见 [THIRD_PARTY.md](THIRD_PARTY.md)。

## 2. 当前交付范围

| 范围 | 状态 | 说明 |
| --- | --- | --- |
| M0-01 工程/构建 | 完成 | `Shijing.sln`、程序化 C++/WinRT WinUI 3 主工程、独立 CMake 测试、build/test/bench/package 脚本；Debug/Release x64；`app.manifest` PerMonitorV2。 |
| M1-01 真实打开入口 | 完成（命令行 + MSIX 激活代码） | `--open`/位置参数/选择器/拖放统一 `OpenRequest`；AppLifecycle 文件/启动激活合并（仅打包进程生效，未打包命令行兼容）；MSIX 声明 `.jpg/.jpeg/.png` 且不改默认应用；安装后真实激活待管理员验收。 |
| M1-02 解码与画布 | 完成 | JPG/PNG 语义保留；新增 BMP/ICO/GIF/TIFF/WebP/AVIF/HEIF 静图；GIF/WebP/APNG 动画逐帧解析/合成；D3D11/D2D 交换链、设备重建/兼容回退、离屏快照、设备丢失注入恢复。 |
| M1-03 目录/导航/竞态 | 完成 | 批量枚举（FileIdBothDirectoryInfo 回退）、自然排序、扫描期按键缓存、目录监听/溢出注入、文件版本/身份优先、快照/选择/视图票据、`PresentGate`。 |
| M1-04 缩放/平移/高 DPI | 完成 | 物理像素视口、适应/100% 像素对齐、指针锚点、平移夹紧、键盘/双击/按钮统一命令；PerMonitorV2 150% 实测；真实桌面 12/12；跨物理显示器仍待测。 |
| M2 收藏/最近/进度/监听 | 完成 | SQLite 001 逐字迁移；收藏/别名/拖拽排序+置顶/上移下移/撤销取消、离线重连 UI（冲突不合并）、侧栏宽度 168–320 拖拽持久化、最近/进度恢复、设置持久化、历史开关/清历史/多窗口纪元、目录监听刷新与故障注入、--no-storage 观感。 |
| M3 网格/缩略带/主题/窄窗 | 完成 | 虚拟化网格（可见行 ±2，单元池复用）、网格锚点相对路径+偏移精确恢复、虚拟化缩略带、主题即时切换、全屏、信息面板跟随网格焦点、设置对话框、快看浮动工具栏 1.8s、≤525 DIP 紧凑布局/更多、Ctrl+滚轮列宽 96–280、高对比度调色板、Tab/焦点/读屏名称、10k 压测。 |
| M4 多格式/动画/缓存层 | 完成（系统依赖限制） | 静态多格式 + GIF/WebP/APNG 动画播放（按钮/Space/seek/循环/切图取消/网格停止）；512 MiB 磁盘缩略图缓存（原子替换/CRC/LRU/损坏清理/设置开关占用清空/禁用启用/扫描）；64 MiB CPU FrameCache；128 MiB 预读 BudgetTracker；128 MiB GPU Detail 预算/大图 `limitedPreview`；空闲 30s 裁剪/EmptyWorkingSet。AVIF/HEIF 动画不支持；HEIC/WebP 依赖系统编解码器。 |
| M5 性能/安装/设备恢复 | 大部分完成 | 设备丢失注入 20/20、健壮性 13/13、大图 22/22、perf-extra 9/9、ColdOpen 入口→首帧 P95 282ms、真实 60Hz 滚轮 59.05Hz 提交；MSIX 打包/签名/清单/VC 运行库/幂等/-SkipSign/未打包冒烟通过；安装/激活/升级/卸载需管理员（未完成）。 |

首轮约束保持：**所有原图只读**，不复制/移动/改名；顺序与状态写 SQLite 到 `%LOCALAPPDATA%\Shijing\library.db`，缩略图缓存写 `%LOCALAPPDATA%\Shijing\thumbnails`，不写图片目录；不联网不上传。

## 3. 架构速览

```text
启动 (main.cpp / App.cpp)
  ├─ 进程入口打点 → 解析命令行 → applyAppActivationArgs（仅打包：File/Launch）→ AppOptions
  └─ MainWindow (WinUI 3 Window + 代码构建控件树)
       ├─ Viewer/Session 状态、PresentGate、Viewport/Core（纯 C++）
       ├─ FolderService：工作线程批量枚举 + DirectoryWatcher
       ├─ DecodeService：2 个 COM 初始化解码线程（Interactive > Prefetch > Thumbnail）
       │    └─ WicDecoder：多格式探测/校验/方向/预算/取消 + 动画容器解析/合成
       ├─ CanvasRenderer：UI 线程独占 D3D11 + D2D + SwapChainPanel + 设备恢复/注入 + 离屏快照
       ├─ FrameCache(64MiB) / DiskThumbnailCache(512MiB) / BudgetTracker(128MiB prefetch) / 空闲裁剪
       ├─ Animation：后台 probeAnimation、逐帧 DecodeService(frameIndex)、单次 timer/循环计数
       ├─ ThumbnailStrip / ImageGrid：Canvas + 控件池虚拟化（全局 generation 防串图）
       ├─ LibraryStore：SQLite WAL；收藏、进度、设置、历史纪元，relinkFolder
       ├─ Ui/Theme：浅/深/高对比度调色板、角色标签、Automation 名称
       └─ Automation：--automation 文件通道（测试/基准，默认关闭）
```

关键目录：

- [src/Shijing.Core](../src/Shijing.Core)：`Viewport`、`PresentGate`、`Navigation/FileRevision`、`types.h`（含动画字段），不依赖 WinUI/COM/Windows 头。
- [src/Shijing.App](../src/Shijing.App)：WinUI 3 应用全部代码；无 `.xaml`；`Imaging/WicDecoder.*` + `AnimationDecoder.h`、`Rendering/CanvasRenderer.*`、`MainWindow*`、`Ui/`、`Widgets/`。
- [src/Shijing.Storage](../src/Shijing.Storage) 与 [third_party/sqlite](../third_party/sqlite)：SQLite 3.55.0 + 存储层。
- [src/Shijing.Cache](../src/Shijing.Cache)：DiskThumbnailCache / FrameCache / BudgetTracker / IdleTrimPolicy（无 WinUI 依赖；README 含集成说明）。
- [packaging](../packaging) / [docs](.) / [tests](../tests) / [tools](../tools)：MSIX 清单与资产、文档、五套测试/样本、脚本。

### 代码地图（接手先读）

| 文件 | 责任 |
| --- | --- |
| `MainWindow.h` | 窗口状态、服务、缓存/动画/工具栏/对话框字段总纲。 |
| `MainWindow.cpp` | 生命周期、打开/会话、选择/解码、缓存/预读/空闲裁剪、动画逐帧请求/定时/循环、PresentFrame、错误/空态、渲染接入。 |
| `MainWindowInput.cpp` | 指针/滚轮/拖动/双击、缩放平移、键盘 HandleKey（含 Space/动画、Ctrl+滚轮）、选择器/拖放、全屏、网格与排序、更多菜单。 |
| `MainWindowUi.cpp` | 控件树（顶栏/画布/底栏/缩略带/空态/错误/加载/信息/快速工具栏/动画按钮/对话框层）、主题/高对比度遍历、自适应/紧凑布局、Toast、信息面板跟随。 |
| `MainWindowLibrary.cpp` | SQLite 初始化/设置、侧栏/收藏流/relink/拖拽排序/侧栏宽度、历史/清缓存、进度保存恢复、网格锚点、磁盘缓存设置、对话框。 |
| `MainWindowAutomation.cpp` | 自动化状态导出、命令执行、capture/capture_canvas、启动耗时/计数转发。 |
| `Rendering/CanvasRenderer.*` | D3D11/D2D 设备、交换链、缩放矩阵、绘制、恢复/设备丢失注入、离屏 PNG。 |
| `Imaging/WicDecoder.*`、`AnimationDecoder.h`、`Imaging/DecodeService.*` | WIC 多格式解码、动画容器解析/合成、后台队列；worker 必须 `CoInitializeEx(MULTITHREADED)`；`decodeFile` 由 worker 调用。 |
| `Files/FolderService.*` | `enumerateFolder`（批量 FileIdBothDirectoryInfo + 回退）、`describeFileEntry`、`DirectoryWatcher`。 |
| `Widgets/ImageGrid.*`、`ThumbnailStrip.*` | 虚拟化控件池、锚点/列宽 API、全局 generation 防回调串图。 |
| `Ui/Theme.*`、`Ui/Ui.*` | 调色板（浅/深/高对比度）、角色应用、Automation/焦点辅助、debugLog/crashTrace。 |
| `src/Shijing.Cache/**` | 缓存模块与 789 项独立测试；集成点见其 README。 |

### 关键不变量（修改必须保持）

1. **先证票据、后提交质量**：`PresentGate` 只有 `wanted == ticket && quality > shownQuality` 才可呈现；呈现成功才 `commit`。换图 `selectionSerial_++`；动画帧每次请求递增 `viewSerial_/desiredTicket_.view` 并 `gate_.select`，旧帧按 ticket+frameIndex 拦截；A→B→A 票据不同。
2. **扫描未完成不用临时总数**：`entriesComplete_ == false` 只显示扫描占位；方向键进 `DeferredNavigation`，快照可用后按解析目标逐键夹紧只落最终目标。
3. **文件身份优先**：`FileRevision.identityKey`（卷+文件 ID）→ `relativePath` 回退；同路径覆盖写（大小/时间/监听版本变化）使缓存失效并重新解码。
4. **视图只认物理像素**：`Viewport.scale` 是源图像像素→画布物理像素；`CompositionScale` 来自 SwapChainPanel（150% 下 1.5）；`app.manifest` 的 PerMonitorV2 不可删。
5. **视图不抢图**：`PresentFrame` 仅目标票据可接受且 `setFrame`/`render`（或回退）成功才提交；`refreshingFit_` 保持当前画面与缩放。
6. **原图只读**：不加入写回图片目录逻辑；收藏/别名/进度只写 SQLite；缩略图缓存只写 `%LOCALAPPDATA%\Shijing\thumbnails`。
7. **线程边界**：UI 线程不等待解码/扫描/SQLite 迁移；解码 worker 返回拥有的 BGRA 预乘像素；D3D/D2D 只在 UI 线程；异步回调经 `weak_ref` + `DispatcherQueue`；磁盘缓存 worker 落盘、UI `get` 同步读。
8. **回调失效**：缩略带/网格每绑定回调带全局 `nextGeneration_`；只更新代号匹配的单元格；回收/布局必须保持。
9. **动画**：`probeAnimation` 在后台线程（COM 初始化）；`DecodeOptions.frameIndex` 按帧；缓存键含 frameIndex；`loopCount=0` 无限，`>0` 总播放次数；`anim_seek` 暂停并重置 loop；播放中 `NoteUserActivity`，暂停后可空闲裁剪；网格/缩略带只用首帧 `frameIndex=0`。
10. **缓存**：FrameCache 64MiB；磁盘缓存 512MiB 硬上限，条目自描述+CRC+原子替换+版本化键（身份/相对路径/大小/mtime/目标尺寸/格式版本）；预读仅在途 128MiB（`tryReserve` 失败跳过）；Detail `maxOutputPixels=33.5M`（128MiB）使超大图 `limitedPreview`；空闲裁剪保留当前帧渲染缓冲，清内存缩略图映射并 EmptyWorkingSet。

## 4. 当前验证矩阵

最近一次完整验证（本机，2026-12-31，解锁桌面 150% DPI，Release 最终构建）：

| 套件/专项 | Release | Debug | 数量 | 证据 |
| --- | --- | --- | --- | --- |
| CoreTests（CMake/CTest） | 通过 | 通过 | 3/3 CTest，1095 项检查 | `out\logs\core-<Config>.log` |
| WicDecodeTest | 通过 | 通过 | 506 项检查 | `out\logs\wic-<Config>.log` |
| StorageTests | 通过 | 通过 | 8/8 组、44 用例、1650 项检查 | `out\logs\storage-<Config>.log` |
| CacheTests | 通过 | 通过 | 18 tests / 789 checks | `out\logs\cache-<Config>.log` |
| UI 集成 `tools\ui-test.ps1` | 23 场景/249 项全绿 | 见最终记录 | T01–T06、T07–T12、T13A–D、T14A/B、设置/只读 | `out\logs\ui-<Config>.log`、`out\logs\ui-Release-m5.log` |
| 真实桌面验收 | 12/12 | — | OS 截屏 + 物理滚轮/双击/拖动/键盘 + DPI | `out\desktop\`、`out\logs\desktop-acceptance-*.log` |
| 万张目录 | 20 轮，外部首屏 P95 537.2ms / 应用内 190ms | — | 可见单元 35/池 50、只读一致 | `out\stress\` |
| M5 健壮性 | 13/13 | — | 存储不可用/坏库、多窗口旧历史、关闭历史保进度 | `out\logs\m5-resilience-Release.log` |
| 设备丢失 | 20/20 | — | 两次注入 + 无帧失败安全 | `out\m5\devloss\` |
| 20000×20000 大图 | 22/22 | — | Fit 867² → Detail 5792² limitedPreview=1 | `out\large\` |
| perf-extra | 9/9 | — | 空闲 60s CPU/私有工作集；真实 SendInput 60Hz；自动化 wheel | `out\perf-extra\` |
| MSIX 打包/签名/静态 | 11 pass / 0 fail / 1 skip | — | 安装/激活/升级/卸载需管理员（exit 2） | `out\logs\msix-test-*.log`、`out\msix\` |

### 关键场景与专项证据

- T01 目标帧早于 4.5s 枚举出现并保持 2/4；T02 截断报错/恢复/透明 PNG；T03 扫描期按键缓存/自然序/首尾截停；T04 快速切换+损坏项不串图；T05 适应/100%/200%/锚点/键盘/高 DPI；T06 像素对齐/窗口缩放/抽屉；T07–T08 收藏/取消/恢复/重启；T07A relink 离线/冲突；T08A 收藏排序；T09A 监听刷新/溢出/版本；T10A 网格锚点；T11A 紧凑布局；T11B Ctrl+滚轮列宽；T11C 信息面板跟随；T12 高对比度/Tab/对话框焦点；T13A–D 动画 GIF/WebP/APNG/nodefault/indexed/RGB 的播放/暂停/seek/循环/切图/网格/空闲；T14A 磁盘缓存启用禁用清空重启；T14B 空闲裁剪/预取预算；设置/深色/背景/只读校验。
- 动画像素级正确性由 WicDecodeTest 506 项覆盖（合成/disposal/blend/时长/循环/海报策略/Fit 缩放/取消/越界帧），UI T13 通过 `capture_canvas` 哈希验证帧间差异。
- 启动拆分（10 样本）：入口→Activated P50 172ms / P95 219ms；→OnLoaded 219/266；→首帧 313/391（另一次 30 样本 266/282）；外部 wall 523.7/578.9，外部开销 P50 164.7 / P95 266.9。
- 真实 SendInput 60Hz 滚轮 6s：输入 59.88Hz、rendererFrames +355/6.012s = 59.05Hz 渲染提交；draw 0.246ms / present 0.145ms；无 DWM/录屏。
- 空闲：32s 后 60s 不发命令；CPU 单核 3.184%/整机 0.199%（含 `--automation` 60ms 轮询）；PDH 私有工作集 3.21 MiB、WorkingSet 8.75 MiB、PrivateUsage 152.93 MiB、峰值 WS 208.7 MiB。

### UI 自动化通道说明（排错必备）

`--automation <目录>` 启动 60ms 轮询、按序号执行命令并写 `state.txt`；命令文件 `cmd.txt` 两行（递增序号/命令），`ack.txt` 三行（序号/OK|ERR/消息）；脚本在 [tools/automation-common.ps1](../tools/automation-common.ps1)。可用命令见 [PROGRESS.md](PROGRESS.md) “自动化通道”一节（旧命令保留，新增 M2/M3/cache/anim/M5 命令）。`state.txt` 是 UTF-8 key=value；关键新增字段也见 PROGRESS。

`capture` 是 `RenderTargetBitmap`（不含 SwapChainPanel GPU 内容）；`capture_canvas` 是 `CanvasRenderer::saveSnapshotPng` 用当前帧+当前视图离屏重放 D2D；真实整窗截图由 `tools/desktop-acceptance.ps1` 用 `CopyFromScreen` 采集 `out\desktop\desktop-*.png`（已复制为 `docs\screenshots\real-desktop-*.png`）。

## 5. 构建与测试环境注意点（踩坑记录）

1. **重复大小写代理变量**：本机进程环境可能同时有 `NO_PROXY`/`no_proxy` 等；MSVC `CL` 任务在 MSBuild 17.14 下抛 `MSB6001`。`build.ps1` 用仅 ASCII 临时 cmd 去重后调用 MSBuild；测试脚本各自重建去重环境。新环境若报 MSB6001 先查此问题。
2. **为什么没有 `.xaml`/`.idl`**：本机只有 VS Build Tools，无 WinUI XAML 模板/工作负载；纯 C++/WinRT 代码构建控件树，仍用 WinUI 3、XamlControlsResources、IXamlMetadataProvider。
3. **Windows App SDK 2.3.9 + CppWinRT 3.0 包集合**：`Shijing.App.vcxproj` 使用 WinUI/Foundation/Base/DWrite/WebView2/CppWinRT/SDK.BuildTools；`WindowsPackageType=None`、`WindowsAppSDKSelfContained=true`；升级 NuGet 前确认 MSVC 14.44 + SDK 10.0.26100 可编译并跑全测试（会有 NU1603 InteractiveExperiences 1.8→1.9 提示）。
4. **MSVC 预编译头**：`pch.h` 大量 C++/WinRT；不要 `/MP`。**App 工程 `**\*.cpp` 自动纳入且全局 `PrecompiledHeader=Use`**：新增 `.cpp` 需在 vcxproj 配 `PrecompiledHeader=NotUsing` 或把实现并入已设 NotUsing 的现有文件（本轮动画并入 `WicDecoder.cpp`，缓存通过显式 vcxproj 条目设 NotUsing）。不要在带 `__has_include("pch.h")` 的新 `.cpp` 里依赖 pch 自动包含。
5. **中文路径与批处理**：cmd 批处理不要写绝对中文路径；`build.ps1` 用 `%~dp0..` + 相对 `Shijing.sln`。
6. **WIC COM 线程**：`DecodeService::workerLoop` 已 `CoInitializeEx(MULTITHREADED)`；独立进程调用 `WicDecoder` 必须自行初始化 COM（WicDecodeTest 已做）。`probeAnimation` 也在 worker 线程调用。
7. **高 DPI**：必须保留 `src/Shijing.App/app.manifest` 的 PerMonitorV2 与 vcxproj `<Manifest Include="app.manifest" />`；窗口 `AppWindow.MoveAndResize/Resize` 接收物理像素，构造按 `GetDpiForSystem()/96` 换算，自动化 `resize` 按 `XamlRoot().RasterizationScale()` 换算；状态 `compScaleX/Y` 应等于系统缩放（当前 1.5），若又变 1.0 说明清单丢失/被虚拟化。
8. **WIC 系统编解码器**：本机 `Microsoft Webp Decoder`、`Microsoft HEIF Decoder` 可解 WebP/AVIF/HEIC（HEIC 需系统 HEIF/HEVC 扩展）；没有扩展的机器返回 `UnsupportedFormat`。不要假设干净 Win11 一定有 HEIF/AVIF。
9. **PowerShell 7**：`tests/CoreTests/run-tests.ps1` 使用 `ProcessStartInfo.ArgumentList`，Windows PowerShell 5.1 不支持，必须 `pwsh`；`tools/test.ps1` 已用 `pwsh`。
10. **MSIX 自签与管理员**：`Add-AppxPackage` 自签包需证书在 `LocalMachine\TrustedPeople`（CurrentUser 无效）；当前会话 UAC 过滤非管理员，`Start-Process -Verb RunAs` 需桌面点“是”，不要伪造通过；管理员运行 `tests\msix-test.ps1` 会自动加/删信任并清理。自签证书在 `CurrentUser\My`（CN=ShijingDev，Thumbprint 1938B2BF…623C），不要随意删除，打包会复用。VC++ 运行库由 `package.ps1` 从 VS Redist 复制进 staging。
11. **自动化/外部计时**：自动化 60ms tick + 40ms 轮询；外部 wall 含 PowerShell/进程创建开销；屏幕可见延迟需 DWM/录屏/ETW；`perf-extra` 空闲含 `--automation` 轮询；不要把 `Present` 返回当屏幕可见。
12. **缓存/空闲**：`--no-storage` 不写数据库/缩略图缓存；磁盘缓存 root `%LOCALAPPDATA%\Shijing\thumbnails`（`.sjthumb`），原子写临时文件 `.tmp-*`；空闲 30s 会 `SetProcessWorkingSetSize(-1,-1)`，之后首次交互有换入成本；`clear_thumb_cache` 启用时会重建。
13. **动画**：首帧后后台 `probeAnimation`；`DecodeOptions.frameIndex`；GIF/WebP/APNG 每帧从 0 完整合成（O(N)），无下一帧预取/丢帧追赶；APNG 不显示海报哨兵（统一 frameIndex=0）；播放期间跳过邻居预读/进度防抖并 `NoteUserActivity`；切图/进网格必须 cancel 定时器与 job。
14. **无 CUA 依赖**：真实桌面验收用 Win32 `SendInput`/`mouse_event`/`keybd_event`/`CopyFromScreen`（`tools/desktop-acceptance.ps1`）；自动化仍是回归主入口。

## 6. 数据模型与存储（第二轮增量）

- 数据库 schema 仍为 001（`user_version=1`），SQLite 配置不变（WAL/NORMAL/foreign_keys/busy_timeout）。
- 设置键：`theme`、`historyEnabled`、`historyEpoch`、`lastBrowserFolderId`、`sidebarWidthDip`、`background`、`lockViewport`、`diskCacheEnabled`；`sidebarWidthDip` 已接入 UI 拖拽并限制 168–320；`diskCacheEnabled` 已接入磁盘缩略图缓存开关/持久化；`lockViewport` 仍未接入 UI 行为（后续可做）。
- 浏览进度 `browse_state.gridAnchorRel/gridOffsetDip` 语义本轮明确为“网格顶部可见行首项相对路径 + 相对其行顶的偏移（DIP）”，按当前列数重算行顶；旧开发库（旧语义）首次升级可能近似/夹紧。
- `relinkFolder` 要求新路径/卷身份不与其它 folder 冲突，冲突返回 false 不合并；UI `RelinkFavorite` 保留 ID/收藏/进度并打开恢复。
- 磁盘缩略图缓存：键 SHA-256 截断 128-bit（目录+相对路径+名称+大小+mtime+目标尺寸+格式版本）；条目头+像素+CRC32；LRU/损坏删除；`DiskThumbnailCache::scan/clear/setEnabled` 管理。

## 7. 性能现状（解锁桌面 150% DPI，Release 最终）

完整表格/口径/未测量项见 [PERF.md](PERF.md)，原始数据 `out\bench\`、`out\stress\`、`out\perf-extra\`、`out\large\`。

| 场景 | n | 应用内 P50/P95 | 外部 P50/P95 | 目标 |
| --- | ---: | --- | --- | --- |
| WarmSwitch（100% 命中） | 100 | 3.114 / 5.354 ms | 125.8 / 160.5 ms | P95≤50 达标 |
| FastFlip | 30 | 4.571 / 6.199 ms | 142.5 / 162.5 ms | P95≤200 达标 |
| ColdOpen | 30 | 入口→首帧 266 / 282 ms（BeginSelection→Present 68.9/74.4） | 354.3 / 548.2 ms | 入口→首帧≤500 达标；外部自动化>500（含外部开销） |
| 万张目录 | 20 | OnLoaded→首帧 180.6 / 190 ms（枚举 54.9 / 57.7） | 518.1 / 537.2 ms | P95≤1000 达标 |
| 空闲 60s | 1 | CPU 单核 3.184%（整机 0.199%）；PDH 私有工作集 3.21 MiB | — | 私有工作集≤100 达标；私有提交 152.9 MiB 单列 |
| 真实 60Hz 滚轮 6s | 1 | 渲染提交 59.05Hz；draw 0.25 / present 0.15 ms | — | 应用提交达标；屏幕可见未测 |
| 20000×20000 | 1 | Fit 867²→Detail 5792² limitedPreview；峰值 WS 581 MiB | — | 预算内不崩；非原始 1:1 |

接手后的性能优先级：1) 在真实物理桌面用 DWM/ETW/录屏核对屏幕可见帧率（含拖拽轨迹、触摸/触控板）；2) 真实 100/150/200% 多显示器跨屏与最小化恢复；3) 动画大图/高帧率预取与丢帧策略；4) 若需要 20000×20000 1:1 细节，做区域/分块解码与渲染；5) MSIX 安装后首次启动/激活时间；6) 干净机器 HEIF/AVIF 编解码器策略。

## 8. 与交接书的偏差（已记录，不必重新讨论）

1. 界面采用 C++/WinRT 程序化 WinUI 3，无 XAML/IDL。
2. 未打包 exe 仍是主交付；MSIX 打包/签名/清单/激活代码已实现，但安装验收因管理员阻塞；不改默认图片关联。
3. Windows App SDK 2.3.9 + CppWinRT 3.0.260818.1（兼容本机工具链）；NuGet 有 NU1603 InteractiveExperiences 1.9 解析提示。
4. `Viewport` 保留 `fit()`/`fitFactor()`；Core 纯 C++ 不依赖 Windows。
5. 快看模式 Esc 直接关窗；正常浏览先回适应等首轮约定保持。
6. AVIF/HEIF/WebP 使用系统 WIC 编解码器，未引入 libavif/libwebp/libheif；AVIF/HEIF 动画不支持；HEIC 需系统扩展。
7. 大图不做分块，采用 128MiB Detail 预算降级 `limitedPreview`；动画 APNG 默认图不参与时仍以 frameIndex=0 首播放帧显示（不显示海报哨兵）。
8. 磁盘缩略图缓存为未压缩 BGRA 原始像素（512MiB 约容纳千级条目），非 WebP/JPEG 压缩；UI 线程 `get` 同步读盘；仅预读在途预算走 BudgetTracker（交互/缩略图解码不限制）。
9. 空闲裁剪使用等价 `lastInputActivityMs_+idleDelayMs_` 逻辑（默认 30s，1s 定时检查），未实例化 IdleTrimPolicy 对象；`EmptyWorkingSet` 后私有工作集极低但私有提交仍约 153MiB。
10. 启动外部自动化 wall 仍 >500ms（548ms）；应用内进程入口→首帧 282ms 达标；未做额外启动优化。

## 9. 下一步任务（按建议优先级）

### P0 · 实机安装与管理员验收
- **Setup EXE 已完成并验证**：`out\setup\Shijing-Setup-0.1.0-x64.exe`（`tools\build-setup.ps1` 重建，`tests\setup-test.ps1` 29/29）；用户实机双击安装即可，无需管理员。
- **MSIX（可选）管理员验收**：在管理员 PowerShell：`cd <仓库根目录>; .\tests\msix-test.ps1 -Configuration Release`（失败可加 `-KeepOnFailure`）。验证安装、包身份下 AppLifecycle File/Launch 激活、窗口标题、`resources.pri` 打包态资源加载、0.1.0.1 升级、卸载、默认关联未变；若仍 `0x800B0109` 检查证书 EKU/信任根。完成后把结果补进 `docs/MSIX.md` 8.2/8.3 与 PROGRESS。
### P1 · 真实设备/显示验收
- 物理 60/120/144Hz 桌面用 DWM/ETW/录屏测屏幕可见帧率、帧间隔 P95、>33.3ms 帧数；真实多显示器 100/150/200% 跨屏、最小化/遮挡恢复；真实拖拽轨迹、触控板、触屏；真实 Narrator/系统高对比度切换。
### P2 · M4 深度
- 动画：大尺寸动画 Detail 帧、下一帧预取、丢帧追赶、高帧率/长动画内存与缓存；APNG 隔行样本；AVIF/HEIF 动画（若需要可引 libavif/libheif）。
- 大图：区域/分块解码，使 20000×20000 在 100% 下 1:1 可平移；缓存 eviction 大规模（>512MiB 数据）长时间运行；磁盘缓存编码压缩（PNG/JPEG 缩略图）以减少占用/IO。
- 编解码器：干净机器缺 HEIF/AVIF 扩展的提示与可选捆绑策略；第三方清单已记录 [THIRD_PARTY.md](THIRD_PARTY.md)。
### P3 · 其余
- `lockViewport` 设置接入；`--no-storage` 下所有缓存/设置文案；单实例/文件激活多窗口重定向；安装/卸载/自动更新；最终功能清单与发行说明。

## 10. 常见问题速查

| 症状 | 先查 |
| --- | --- |
| `MSB6001 已添加项` / CL 崩溃 | 重复大小写代理变量；用 `tools\build.ps1` 或参考测试脚本去重。 |
| `C3859`/`C1076` PCH 内存 | 关闭多处理器编译，不要 `/MP`。 |
| 新 `.cpp` 报 `C1020` 意外 `#endif` / pch 错误 | App 全局 `PrecompiledHeader=Use` 与 `**\*.cpp`；在 vcxproj 加 NotUsing 或并入现有 NotUsing 文件。 |
| 高 DPI 下画面模糊 / compScale=1.0 / 100% 不对齐 | `app.manifest` PerMonitorV2 是否嵌入、vcxproj `<Manifest>`、窗口/自动化尺寸 DIP→像素换算。 |
| 启动无窗口/崩溃 | `%LOCALAPPDATA%\Shijing` 可写？`--no-storage` 排查；`SHIJING_LOG=<路径>`、`SHIJING_TRACE=1`。 |
| 刚打开目录索引错/错图 | `selectionSerial_`、`PresentGate`、`entriesComplete_`、扫描期不显示临时总数。 |
| 缩略图错位/串图 | 全局 `nextGeneration_` 与 `boundIndex` 校验；回收路径递增代号；ImageGrid/ThumbnailStrip 单元池复用。 |
| 动画卡住/不播/旧帧覆盖 | `probeAnimation` 是否完成、`meta.animated/frameCount`、`gate_.select` 是否按帧重置、定时器/在途 job 是否在切图取消、loopCount/loopsCompleted、`animationFrameInFlight`。 |
| 大图 OOM/卡死 | Detail 预算 `kGpuFrameCacheCapBytes/4`、`limitedPreview`、`large-image-test.ps1`；CanvasRenderer GPU 字节 ≤128MiB。 |
| 磁盘缓存不命中/占用异常 | `%LOCALAPPDATA%\Shijing\thumbnails` 权限与 `.sjthumb`；`state.diskCacheEnabled/Ready/Bytes/Entries`；`scan_thumb_cache`/`clear_thumb_cache`；键包含目标尺寸与文件版本。 |
| 空闲不降内存/误裁剪 | `idleDelayMs`、`lastInputActivityMs_`、播放中 `NoteUserActivity`、网格滚动偏移轮询；`idle_trim_now`；私有工作集 vs 私有提交口径。 |
| MSIX 安装 0x800B0109 | 管理员 + `LocalMachine\TrustedPeople`（或 LocalMachine\Root 如必要）；`tests\msix-test.ps1` 管理员运行；CurrentUser 存储无效。 |
| UI 自动化超时 | `--automation <目录>`、`cmd.txt`/`ack.txt` 序号递增、`out\logs\ui-*.log`；多窗口测试切记 `Set-AutomationDir` 指向目标窗口。 |
| 性能数字异常 | 是否解锁桌面/150% DPI、是否其他测试/构建并发、`--automation` 轮询计入、Present 等待 vs 屏幕可见；见 PERF.md。 |

## 11. 数据与安全

- 不收集/上传/嵌入任何账号或云同步；默认无网络请求。
- 不向仓库提交 `out/`、数据库或其他用户路径；`git grep` 已检查无令牌/私钥/个人路径（文档中的 `<仓库根目录>` 为占位）。
- 日志仅匿名会话号、格式、尺寸、耗时、缓存层、错误码；不写原始图片、完整路径、地理信息或剪贴板内容（debugLog 仅在 `SHIJING_LOG` 时写）。
- 缩略图缓存与数据库均按用户隔离于 `%LOCALAPPDATA%\Shijing`；原图目录只读。

## 12. 交接核对清单

- [x] 全新 clone 按第 1 节完成 Debug/Release 构建（首次 restore 需 NuGet）。
- [x] `tools\test.ps1` Release 5/5 套件通过（Core/WIC/Storage/Cache/UI）；Debug 见 PROGRESS 最终记录。
- [x] 解锁桌面真实窗口、OS 截屏、物理滚轮/双击/拖动/方向键/G/0 验收（12/12）；150% DPI 实测。
- [x] 重测性能并更新 PERF.md（WarmSwitch/FastFlip/ColdOpen/万张/空闲/交互/大图）。
- [x] M2/M3/M4 完成并 UI 自动化回归（23 场景/249 项）；MSIX 打包/激活代码/清单完成。
- [x] Setup 安装包（`tools\build-setup.ps1` + `tests\setup-test.ps1` 29/29）可直接实机安装。
- [ ] （可选）管理员运行 `tests\msix-test.ps1 -Configuration Release` 完成 MSIX T16 安装/激活/升级/卸载（当前环境阻塞）。
- [ ] 真实物理多显示器跨 DPI、屏幕可见 60FPS（DWM/ETW/录屏）、触控板/触屏、Narrator/真实高对比度（环境/人工项）。
- [x] 保持原图只读、性能目标口径与第 3 节不变量；提交并推送本轮代码与文档。

## 13. 相关文档与交接证据

- [README.md](../README.md)：使用说明、快捷键、构建/测试命令、当前边界与截图。
- [PROGRESS.md](PROGRESS.md)：第二轮逐项状态、最终测试矩阵、专项结果、已知限制。
- [PERF.md](PERF.md)：环境/口径、最终性能表、启动拆分、万张/空闲/交互/大图、未测量项。
- [MSIX.md](MSIX.md)：清单、打包/签名流程、VC++ 运行库、管理员验收命令、非管理员阻塞记录、产物清理。
- [INSTALLER.md](INSTALLER.md)：Windows Setup（NSIS）安装包产物、安装/静默参数、打开方式注册、卸载/数据保留、自动验收与重建。
- [THIRD_PARTY.md](THIRD_PARTY.md)：NuGet/源码/系统 WIC/工具版本与分发条件。
- [screenshots](screenshots)：应用内离屏合成截图 + 真实桌面 OS 截屏（`real-desktop-*.png`）。
- 测试/样本：[tests/CoreTests](../tests/CoreTests)、[tests/WicDecodeTest](../tests/WicDecodeTest)、[tests/StorageTests](../tests/StorageTests)、[tests/CacheTests](../tests/CacheTests)、[tests/fixtures](../tests/fixtures)、[tests/benchdata](../tests/benchdata)。
- 工具：[tools/build.ps1](../tools/build.ps1)、[tools/test.ps1](../tools/test.ps1)、[tools/ui-test.ps1](../tools/ui-test.ps1)、[tools/desktop-acceptance.ps1](../tools/desktop-acceptance.ps1)、[tools/stress-test.ps1](../tools/stress-test.ps1)、[tools/bench.ps1](../tools/bench.ps1)、[tools/package.ps1](../tools/package.ps1)、[tools/perf-extra.ps1](../tools/perf-extra.ps1)、[tools/large-image-test.ps1](../tools/large-image-test.ps1)、[tools/make_samples.py](../tools/make_samples.py)、[tools/make_large_image.py](../tools/make_large_image.py)。
