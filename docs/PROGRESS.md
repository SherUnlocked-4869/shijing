# 开发进度 · 拾景（第二轮）

更新时间：2026-12-31 12:00（Asia/Hong_Kong）

## 当前版本与构建标识

- 版本：`0.1.0`（第二轮完成 M2/M3/M4 与 M5 的健壮性/打包准备；**唯一未闭环项**：非管理员会话无法完成的 MSIX 安装→文件激活→升级→卸载（T16 管理员部分））。
- 产物：`out\Release\x64\app\Shijing.App.exe`、`out\Debug\x64\app\Shijing.App.exe`（WinUI 3 / C++20 / C++/WinRT，自包含 Windows App Runtime，x64，未打包 exe）；`out\msix\Shijing_0.1.0.0_x64.msix`（24.81 MB，自签 CN=ShijingDev，含 VC++ 运行库）。
- 真实构建环境：Windows 11 家庭版 10.0.26300（16 逻辑核、15.7 GB）、Visual Studio 2022 Build Tools 17.14.36（MSVC 19.44.35228.0 / v143）、Windows SDK 10.0.26100.0、CMake 4.2.8、PowerShell 7.7.1；当前显示会话解锁，显示 2240×1400 @150% 缩放（DPI 144），GPU 报告为 GameViewer Virtual Display Adapter。
- NuGet：`Microsoft.WindowsAppSDK.WinUI 2.3.9`、`Foundation 2.3.12`、`Base 2.0.4`、`DWrite 2.1.0`、`WebView2 1.0.3719.77`、`Microsoft.Windows.CppWinRT 3.0.260818.1`、`Windows.SDK.BuildTools 10.0.28000.2705`（InteractiveExperiences 解析为 2.1.9，NU1603 提示）。
- SQLite 3.55.0（官方 amalgamation，SHA3-256 见 `third_party/sqlite/README.md`）。
- 当前场景：真实桌面会话解锁（150% DPI）；真实鼠标滚轮/双击/拖动、真实键盘方向键/G/0、OS 截屏均为本轮新增证据；真实物理多显示器跨 DPI/触控板/触屏仍未验证；REAL Narrator/系统高对比度未人工复验。

## 本轮完成情况（任务编号对照）

| 编号 | 状态 | 实现与证据 |
| --- | --- | --- |
| M0-01 工程/构建 | 完成 | Debug/Release x64 持续构建；新增 app.manifest（PerMonitorV2）与自动化测试补充。 |
| M1-01 真实打开 | 完成（命令行 + MSIX 激活代码） | 命令行/选择器/拖放/位置参数；AppLifecycle `IFileActivatedEventArgs`/`Launch` 合并进 `AppOptions`（App.cpp/AppTypes.h/main.cpp），打包进程生效；未打包路径完全兼容（冒烟通过）。MSIX 安装后的真实文件激活因管理员阻塞未实测。 |
| M1-02 解码与画布 | 完成 + 扩展 | WIC JPG/PNG 全部语义保留；新增 BMP/ICO/GIF/TIFF/WebP/AVIF/HEIF 静图与 GIF/WebP/APNG 动画逐帧解码/合成（WicDecoder.cpp + AnimationDecoder.h）；D3D11/D2D 设备丢失注入恢复（CanvasRenderer）。 |
| M1-03 目录/导航/竞态 | 完成 + 优化 | 批量枚举 `FileIdBothDirectoryInfo`（保留 FindFirstFileExW 回退），10k 应用内枚举 P50 71ms；watcher_overflow 自动化注入、重命名/删除/同路径覆盖版本失效测试；历史/清历史 UI 与多窗口纪元测试通过。 |
| M1-04 缩放/平移/高 DPI | 完成 | T05/T06 在 150% DPI 实测通过；PerMonitorV2 后 compScale=1.5、画布 1472×867 物理像素；真实桌面 12/12（滚轮 1.15×、双击 100%、拖动夹紧、键盘 0/方向键/G）。 |
| M2 收藏/最近/进度/监听 | 完成 | relink UI（离线行内/右键，校验冲突不合并，保 ID/进度）；收藏拖拽排序+上移下移；侧栏宽度拖拽 168–320 持久化；离线恢复；监听溢出/重命名/版本变化；历史关闭/清历史 UI 实测；--no-storage 提示修正。 |
| M3 网格/缩略带/主题/窄窗 | 完成 | 网格顶部锚点相对路径+偏移精确恢复；≤525 DIP 紧凑布局（更多菜单）；Ctrl+滚轮列宽 96–280 DIP；高对比度调色板（系统 SPI 1s 轮询+模拟）、Tab/Shift+Tab、对话框焦点约束、自动化名称/帮助文本；信息面板跟随网格焦点；10k 压测。 |
| M4 多格式/动画/缓存 | 完成（有限的系统依赖） | GIF/WebP/APNG 动画播放 UI（播放/暂停按钮、Space、seek、循环计数、切图/网格取消、空闲裁剪联动）；磁盘缩略图缓存 512 MiB（原子替换/CRC/LRU/损坏清理/启用禁用/清空/扫描/设置）；CPU 帧缓存 64 MiB LRU；预读在途预算 128 MiB；GPU Detail 预算 128 MiB（20000×20000 降级 5792² limitedPreview）；空闲 30s 裁剪与工作集修剪。AVIF/HEIF 多帧（动画）因系统 WIC 只暴露单帧按静图处理；HEIF/WebP 依赖系统编解码器。 |
| M5 健壮性/性能/安装 | 大部分完成（安装管理员阻塞） | 设备丢失注入 20/20、M5 健壮性 13/13（存储不可用/损坏降级、多窗口旧历史不复活、关闭历史保留收藏进度）、大图 22/22、perf-extra 9/9（空闲 60s CPU/内存、真实 60Hz 滚轮 59.05Hz 渲染提交、自动化 wheel 7.53Hz 框架上限）、ColdOpen 进程入口→首帧 P95 282ms（最终 30 样本；另一次 360ms）。MSIX 打包/签名/清单/内容/VC 运行库/幂等/-SkipSign/未打包冒烟 11 项通过；安装/激活/升级/卸载因非管理员无法写 LocalMachine 信任（0x800B0109）记 SKIP（exit 2），管理员命令见 docs/MSIX.md。 |

## 最终测试矩阵（本机 2026-12-31）

| 套件 | Release | Debug | 数量 | 日志 |
| --- | --- | --- | --- | --- |
| CoreTests（CMake/CTest） | 通过 | 通过 | 3/3 CTest，1095 项检查 0 失败 | `out\logs\core-<Config>.log` |
| WicDecodeTest | 通过 | 通过 | 506 项检查 0 失败（原 214 + 动画/格式 292） | `out\logs\wic-<Config>.log` |
| StorageTests | 通过 | 通过 | 8/8 组、44 用例、1650 项检查 0 失败 | `out\logs\storage-<Config>.log` |
| CacheTests | 通过 | 通过 | 18 tests、789 checks 0 失败 | `out\logs\cache-<Config>.log` |
| UI 集成 `tools\ui-test.ps1` | 23 场景 249/249 | 23 场景 249/249 | 249 项检查 0 失败（T01–T06、T07–T12、T13A–D、T14A/B、设置/只读） | `out\logs\ui-<Config>.log`、`out\logs\ui-Release-m5.log` |
| 专项：桌面验收 | 12/12 | — | OS 截屏+真实输入+DPI 一致性 | `out\logs\desktop-acceptance-*.log`、`out\desktop\` |
| 专项：万张目录 | 20 轮外部 P95 537.2ms / 应用内 190ms | — | 目标 ≤1000ms 达标；最终 20 轮见 `out\stress\stress-summary.txt`（此前 851ms） | `out\stress\`、`tools\stress-test.ps1` |
| 专项：M5 健壮性 | 13/13 | — | 存储不可用/坏库、多窗口 clear_history、关闭历史保收藏进度 | `out\logs\m5-resilience-Release.log` |
| 专项：设备丢失 | 20/20 | — | 两次注入恢复+无帧失败安全 | `out\m5\devloss\m5-device-loss-*.log` |
| 专项：20000×20000 大图 | 22/22 | — | Fit 867²→Detail 5792² limitedPreview=1，GPU 128MiB 内，峰值 WS 581MiB | `out\large\large-image-test-*.log` |
| 专项：性能补充 | 9/9 | — | 空闲 CPU/内存、真实 SendInput 60Hz、自动化 wheel | `out\perf-extra\perf-extra-*.txt` |
| MSIX 打包/签名 | 11 pass / 0 fail / 1 skip(环境) | — | 安装/激活/升级/卸载需管理员 | `out\logs\msix-test-*.log`、`docs\MSIX.md` |

> 最终 Release 全量 `tools/test.ps1` 与 Debug 构建/测试在收尾阶段复跑；结果补充到本文件末尾（见“最终验证记录”）。

### 性能摘要（解锁桌面 150% DPI，Release）

完整数据/口径见 [PERF.md](PERF.md)。

- **WarmSwitch（100 次）**：最终应用内 P50 3.114ms / P95 5.354ms（缓存命中 100/100，0 错误；`Present` P95 0.769ms），目标 P95 ≤50ms 达标（基线 2.819/4.963ms）。
- **FastFlip（30 组 × 45 次 ~16Hz 输入）**：最终应用内 P50 4.571ms / P95 6.199ms，外部观测 P50 142.5ms / P95 162.5ms，0 错误；目标 P95 ≤200ms 达标（基线 3.605/6.541ms）。
- **ColdOpen（30 次）**：最终进程入口→首帧提交 P50 266ms / P95 282ms（**≤500ms 达标**；另一次 30 样本为 312/360ms）；应用内 BeginSelection→Present P50 68.9ms / P95 74.4ms；外部 PowerShell 启动→自动化可观测 P50 354.3ms / P95 548.2ms（含进程加载前/自动化轮询开销，外部自动化口径仍 >500ms，拆分见 PERF）。
- **万张目录**：20 轮外部首屏 P50 518.1ms / P95 537.2ms（目标 ≤1000ms 达标；此前版本 851ms）；应用内 OnLoaded→首帧 P50 180.6ms / P95 190.0ms；枚举 P50 54.9ms；可见单元 35 / 单元池 50；只读抽样一致。
- **空闲 60 秒**（32s 后，不发送自动化命令）：CPU 单核折算 3.184%（整机 0.199%，含 `--automation` 60ms 轮询）；PDH 私有工作集 **3.21 MiB**（目标 ≤100MiB，达标）；PrivateUsage（提交）152.93 MiB（WinUI 运行时基线，需单列）；WorkingSet 8.75 MiB（空闲裁剪后）。
- **真实 60Hz 滚轮 6s**：输入 59.88Hz，应用渲染提交 **59.05Hz**（rendererFrames +355/6.012s），draw 0.25ms / present 0.15ms；未做 DWM/外部录屏，屏幕可见帧率未直接验证。自动化 wheel 循环受 60ms tick/ack 限制为 7.53Hz。
- **大图**：20000×20000 PNG Fit 867²；zoom100 后 Detail 预算降级 5792×5792（33.55M 像素，134.19MB，`limitedPreview=1`）；峰值 Private 396.9MiB / WS 581.4MiB；不崩、可继续滚轮/切图。

## 关键实现/文件索引

- 核心纯 C++：`src/Shijing.Core/include/shijing/*.h`、`src/Shijing.Core/src/*.cpp`（Viewport、PresentGate、Navigation/扩展名、types.h 动画字段）。
- 解码/动画：`src/Shijing.App/Imaging/WicDecoder.*`（多格式 + GIF/WebP/APNG 容器解析/合成 + APNG 独立 PNG 重建）、`AnimationDecoder.h`、`DecodeService.*`。
- 画布/渲染：`Rendering/CanvasRenderer.*`（D3D11/D2D、设备恢复/注入、离屏快照）。
- 窗口/交互：`MainWindow.h/.cpp`、`MainWindowInput.cpp`、`MainWindowUi.cpp`、`MainWindowLibrary.cpp`、`MainWindowAutomation.cpp`、`App.cpp`、`main.cpp`、`app.manifest`、`Ui/*`、`Widgets/*`。
- 存储/缓存：`src/Shijing.Storage/LibraryStore.*`、`src/Shijing.Cache/**`（DiskThumbnailCache/FrameCache/BudgetTracker/IdleTrimPolicy）、`third_party/sqlite`。
- 测试：`tests/CoreTests`、`tests/WicDecodeTest`、`tests/StorageTests`、`tests/CacheTests`、`tests/fixtures`（约 0.54 MB，56 文件）。
- 工具：`tools/build.ps1`、`tools/test.ps1`、`tools/ui-test.ps1`、`tools/desktop-acceptance.ps1`、`tools/stress-test.ps1`、`tools/m5-resilience-test.ps1`、`tools/m5-device-loss-test.ps1`、`tools/large-image-test.ps1`、`tools/perf-extra.ps1`、`tools/bench.ps1`、`tools/package.ps1`、`tests/msix-test.ps1`、`tools/make_samples.py`、`tools/make_large_image.py`。
- 打包/文档：`packaging/Package.appxmanifest`、`packaging/assets`、`docs/MSIX.md`、`docs/THIRD_PARTY.md`、`docs/PERF.md`、`docs/HANDOFF.md`。

## 自动化通道（排错必备）

`--automation <目录>` 启动 60ms 轮询，命令文件 `cmd.txt` 两行（序号/命令），`ack.txt` 三行（序号/OK|ERR/消息），状态写入 `state.txt`（UTF-8 key=value）。旧命令全部保留，新增命令：

`set_history`、`relink_favorite`、`favorite_open`、`rename_favorite`、`favorite_reorder`、`sidebar_resize`、`watcher_overflow`、`grid_scroll_to`、`grid_column_wheel`、`grid_open`、`sort`、`set_high_contrast`、`tab`、`focus_main`、`more_open`、`set_disk_cache`、`clear_thumb_cache`、`scan_thumb_cache`、`idle_trim_now`、`set_idle_ms`、`anim_toggle`、`anim_play`、`anim_pause`、`anim_seek <frame>`、`renderer_device_lost`。

状态字段在旧字段基础上新增（全部保留旧名）：M2/M3（favoriteNames/Order/Ids/OfflineCount、sidebarWidth/ActualWidth/GripVisible、refreshCount/watcherRunning、historyEnabled/Epoch、gridVerticalOffset/TopIndex/TopName/TopOffset/VisibleCells/CellCount/ColumnWidthDip/MaxOffset、gridFocusName、compactLayout、mode/side/zoom/nav 可见性、moreMenuOpen、highContrast/effectiveTheme、palette*、focusedAutomationName、infoName/infoIndex、thumbPendingCount、enumCompleteMs、firstFrameAfterOpenMs、sidebarHint）；cache（diskCacheEnabled/Ready/Bytes/Entries/MaxBytes/Hits/Misses/Puts/Evictions/Corrupt/StaleTemps、prefetchReservedBytes/BudgetPeakBytes/BudgetRejected、idleTrimCount/idleDelayMs/lastIdleTrimMs/currentFrameBytes）；动画（animated、animationLoaded/ProbePending/FrameCount/FrameIndex/Playing/LoopCount/LoopsCompleted/FrameDurationMs/Format/DefaultImageParticipates/FrameInFlight/InFlightFrame、presentedFrameIndex、animationPlayButtonVisible/Name、animationQuickPlayButtonVisible/Name）；M5（rendererRecoverCount、rendererSimulatedLossCount、processToWindowActivatedMs、processToLoadedMs、processToFirstFrameMs）。

## 性能验证口径与未测量项

见 [PERF.md](PERF.md) 的“口径”和“未测量项”。要点：解锁桌面但 GPU 仍报告 GameViewer Virtual Display Adapter；屏幕可见帧率未用 DWM/外部录屏核对；外部 wall 包含 PowerShell 启动与 60ms 自动化轮询；空闲 CPU 含 `--automation` 轮询开销；HEIC 依赖系统 HEIF/HEVC 扩展；AVIF/HEIF 动画未支持；大图仅降级不分块；MSIX 实际安装/激活/升级/卸载未在本会话验证。

## 最终验证记录（2026-12-31 12:00–12:15 收尾）

- **Release 全量**：`tools/test.ps1 -Configuration Release` 5/5 通过——CoreTests（1095 checks）、WicDecodeTest（506 checks）、StorageTests（8/8 CTest，44 用例/1650 checks）、CacheTests（18 tests/789 checks）、UiIntegration（**23 场景/249 项，249 通过，0 失败**）。日志：`out\logs\{core,wic,storage,cache,ui}-Release.log`。
- **Debug 全量**：`tools/build.ps1 -Configuration Debug -Platform x64` 成功；`tools/test.ps1 -Configuration Debug` 5/5 通过（UI 23 场景/249 项全绿）。日志：`out\logs\build-Debug.log`、`out\logs\*-Debug.log`。
- **最终性能复测（Release，解锁桌面 150% DPI）**：WarmSwitch 100 样本 P50/P95 3.114/5.354ms（100% 命中，0 错误）；ColdOpen 30 样本应用内 68.915/74.447ms、进程入口→首帧 266/282ms（min 265/max 329）、外部 wall 354.340/548.164ms；FastFlip 30 组应用内 4.571/6.199ms、外部 142.516/162.492ms（0 错误）。原始数据 `out\bench\*.csv`。
- **最终万张压测**：20 轮，外部首屏 P50/P95 518.1/537.2ms（最大 576.1ms），应用内枚举 54.9/57.7ms、首帧 180.6/190.0ms；可见单元 35/单元池 50/缩略图 120/在途 0；原图只读 11/11 一致。`out\stress\stress-summary.txt`。
- **最终桌面验收**：12/12 通过；证据最新 `out\desktop\desktop-*.png`（已复制为 `docs\screenshots\real-desktop-*.png`）。
- **专项复跑**：m5-device-loss 20/20、m5-resilience 13/13、large-image 22/22、perf-extra 9/9（日志见第 4 节）。
- **MSIX 最终打包**：`tools/package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild` 生成 24.86 MB 签名包（SHA256 `5BC4D2DA…3216E`，exe `6E6E1F41…EA2AC7`）；非管理员 `tests/msix-test.ps1` 11 pass / 0 fail / 1 skip（exit 2，`0x800B0109`，环境阻塞）；未安装残留，默认 `.png` 关联未变。管理员验收命令见 `docs/MSIX.md`。
- **Setup 安装包（实机安装交付）**：`tools/build-setup.ps1 -Configuration Release -Version 0.1.0 -SkipBuild` 生成 `out\setup\Shijing-Setup-0.1.0-x64.exe`（16,917,103 B / 16.13 MB，SHA256 `0A782816190DBFD484679BAB36F2E6BB50866BC05BCFB8183B20CF3C11F803FC`）；按当前用户安装（`%LOCALAPPDATA%\Programs\Shijing`），含 VC++ 运行库、图标、开始菜单/卸载项、可选桌面快捷方式与“打开方式”注册，不修改默认图片查看器。`tests/setup-test.ps1` 实测静默安装→校验→启动已安装程序（首帧/标题/网格）→静默卸载，**29 项全部通过**，无系统残留。详见 `docs/INSTALLER.md`。
- **未闭环**：仅管理员权限下的 MSIX 安装/文件激活/升级/卸载（T16 管理员部分，可选；Setup EXE 已可直接实机安装）；其余环境/人工项见 HANDOFF 第 0/9 节。

---

## 第三轮「流光 Fluid Gallery」收尾记录（2026-12-31）

### 1. 完成范围

第三轮将 UI/UX 整体重构为“照片优先”的沉浸式本地相册；底层仍为 C++20 / C++/WinRT / WinUI 3 / Windows App SDK 2.3.9 / D3D11+Direct2D / WIC / SQLite，不引入 Electron、WebView2 主界面或新框架。

- **设计系统**：浅色 `#F5F5F7` / 画布 `#EEEEF0` / 主文字 `#1D1D1F` / 强调 `#007AFF`，深色 `#161618` / `#101012` / `#F5F5F7` / `#0A84FF`；高对比度；`bg:glass/glasssoft/glasssolid` 角色与 `AcrylicBrush` 玻璃，关闭玻璃/高对比度/极速/减少动态时自动实体降级；圆角/间距/断点/字号 Token；动效预设（灵动/均衡/极速）、`reduceMotion` 与系统动画检测。
- **应用外壳与照片墙**：悬浮磨砂侧栏（默认 218 DIP、184–320 可调、真实封面、轻量选中底板）；顶栏胶囊与图库操作组；沉浸/原始比例/文件三样式虚拟化网格（4 DIP 间距、7 DIP 圆角、24 DIP 边距、无卡片底）；悬停 1.015×+渐变+文件名上浮（关闭常显时悬停仍显示）；选中细环；Ctrl+滚轮指针锚定密度与 220ms 重排补间；800 DIP 以下侧栏转抽屉遮罩。
- **单图 / 快看**：照片铺满窗口；顶部左/中/右玻璃胶囊；自动沉浸（2/4/8 秒/永不，默认 4 秒）与鼠标唤醒；左右边缘条件显隐翻页按钮；控制岛悬停展开缩放滑杆、点击展开倍率菜单（适应/实际/25–400%/自定义 10–800%）；滚轮指针锚点与 800ms 倍率 HUD；双击 230ms 聚焦 100%（原点整数对齐）/再次双击适应；首尾 8 DIP 回弹；快看单底部胶囊 1.8 秒隐藏、B 展开胶片带、Esc 顺序关信息/全屏后关窗、“在图库中打开”保留当前文件。
- **核心转场与胶片带**：XAML 短生命周期覆盖层 + 真实画布交接的原位展开/反向收拢（330/290ms），支持中途 Esc 中断与目标缺失/自由缩放/极速/减少动态降级；翻图 4% 位移+淡入 160ms、快速输入防堆积；动态磁吸胶片带（Dock 波浪、比重、拖动 120 DIP 预览、1:1 拖动扫图、当前居中/首尾停靠）。
- **检查器 / 设置 / 辅助**：玻璃信息检查器（基本/拍摄/专业、点击复制、网格焦点跟随、窄窗底部抽屉）；真实 EXIF/XMP/ICC 只读读取；双栏分组设置（外观/浏览/动效/存储与隐私/快捷键；`fluid.*` 键持久化，不改 SQLite 结构）；环境光/影院/灯箱/中性背景；透明底纹；欢迎页叠层照片图形+真实最近封面；拖放遮罩、延迟加载、错误卡、右键菜单；B/H/Ctrl+, 快捷键。
- **画布与渲染修复**：`CanvasRenderer` 的 Fit/Detail 缩小帧改为按源像素矩形绘制，解决大图适屏时只绘部分区域露底/棋盘格；环境光边缘采样 + D2D 线性渐变；离屏快照同步。

### 2. 主要代码与文件

- 新增：`FluidChromeUi.cpp`、`MainWindowMotion.cpp`、`MainWindowTransitions.cpp`、`Ui/FluidDesign.h/.cpp`、`Imaging/PhotoMetadata.h/.cpp`。
- 重构/接线：`MainWindow.h/.cpp`、`MainWindowInput.cpp`、`MainWindowLibrary.cpp`、`MainWindowUi.cpp`、`MainWindowAutomation.cpp`、`Rendering/CanvasRenderer.h/.cpp`、`Ui/Theme.h/.cpp`、`Widgets/ImageGrid.h/.cpp`、`Widgets/ThumbnailStrip.h/.cpp`、`Widgets/Thumbnail.h`、`pch.h`。
- 自动化与验证脚本：更新 `tools/ui-test.ps1`（4 处断言/前置按新规范调整，测试意图保留）；新增 `tools/fluid-acceptance.ps1`、`tools/fluid-visual-common.ps1`。
- 文档：新增 `docs/FLUID_GALLERY.md`、`docs/HANDOFF_ROUND3_UI.md`、`docs/screenshots/fluid/`（39 个 JPEG，含 3 张逐帧联系表）；更新 `README.md`、`docs/HANDOFF.md`（历史归档标注）、`docs/PERF.md`、本文件。
- **未修改用户未跟踪的 `docs/UI&UX设计.md`**；未提交、未推送。

### 3. 构建与自动化测试（最终）

- Release x64 构建成功（0 error），日志 `out/logs/build-Release-final.log`；Debug x64 构建成功（0 error），日志 `out/logs/build-Debug-final.log`。最终产物：`out/Release/x64/app/Shijing.App.exe`、`out/Debug/x64/app/Shijing.App.exe`。
- `tools/test.ps1 -Configuration Release` 与 `-Configuration Debug` 在关闭修复后均 5/5 套件通过（日志 `out/logs/final-test-Release.txt`、`final-test-Debug.txt` 及各套件 `out/logs/*-<Config>.log`）：

| 套件 | Release | Debug | 结果 |
| --- | --- | --- | --- |
| CoreTests | PASS | PASS | 3/3 CTest 通过（既有 1095 项检查口径） |
| WicDecodeTest | PASS | PASS | 506 checks 通过 |
| StorageTests | PASS | PASS | 8/8 CTest；44 用例 / 1650 checks |
| CacheTests | PASS | PASS | 18 tests / 789 checks |
| UiIntegration | PASS | PASS | **23 场景 / 249 项，249 通过，0 失败** |

- UI 断言调整（未削弱原测试意图）：调色板新色值；单图 Tab 下一焦点由“单图视图”改为“图片信息”；设置对话框 Tab 循环/查找上限 14/18→64；T05 滚轮锚点测试先 `zoom 300` 使图像双向溢出。

### 4. 物理输入验收（`tools/fluid-acceptance.ps1`）

- 最终构建复跑 **22/22 通过**，日志 `out/logs/fluid-acceptance-final.txt`，截图/连续帧位于 `out/fluid-acceptance/`（成功快照 `out/fluid-acceptance-ok/`）。脚本使用 `SendInput` 绝对移动 + ±1px 相对抖动（让 WinUI 收到真实 PointerMoved/悬停/拖动）、真实按键/滚轮、`CopyFromScreen` 连续帧；覆盖：①悬停/仅选中/双击原位展开 ②右方向键翻图帧/左右边缘按钮条件显隐 ③双击 100% 原点对齐、再次双击适应、真实滚轮 1.15× 与越过居中阶段后的指针锚点（≤1.5 px）、HUD 800ms 淡出 ④控制岛悬停展开/收拢、4 秒自动沉浸与鼠标恢复 ⑤胶片带悬停波浪与按住向左拖动扫图（主画布一致）⑥Esc 反向收拢、9 次快速右方向键无迟到错图。
- **首步瞬态失败（未闭环，如实记录）**：收尾时曾出现 1 次首步失败——单击正确选中第 3 张（连续帧可见选中环），随后双击未展开；自动化等待 6 秒超时，状态为 `grid=1, selectedIndex=14, presentedName=alpha.png`。为定位临时在 `ImageGrid` 的 Click/DoubleTapped、`bindCell`、`StartOpenFromGrid`、网格选择回调加日志后，正常路径全部显示 `GridClick idx=2` 两次、`GridDouble idx=2`、`StartOpenFromGrid index=2`。此后临时日志已移除；**失败事件后累计连续 20 次完整验收均为 22/22**（17 次带临时/诊断日志，3 次最终无日志构建），另有 12 次隔离双击复现全部通过。根因未定位，不将其列为已解决；日志与批量记录见 `out/logs/fluid-accept-loop*.txt`、`fluid-accept-loopB-*.txt`、`fluid-acceptance-final.txt`。

### 5. 收尾定位并修复：关闭窗口后进程滞留约 10 秒

- **现象**：真实点击关闭（或自动化 `quit`）后窗口立即消失，但 `Shijing.App.exe` 进程继续存在约 9.6–10.2 秒才退出；期间 CPU 不再增长（空闲等待）。这导致 `tests/setup-test.ps1` 静默卸载时删除被占用的主程序/运行库，出现 2 项残留失败（27/29）。对照第二轮基线二进制（`out/bench-app-baseline/Shijing.App.exe`）同一关闭流程仅 161 ms，确认是第三轮回归。
- **定位**：在 `OnClosed` 各步骤与析构函数加临时时间戳日志后，`OnClosed` 全部清理仅 13–16 ms，`~MainWindow` 也立即返回；阻塞发生在成员析构阶段。逐行定位到 `ThumbnailStrip::~ThumbnailStrip()` 的 `root_.ReleasePointerCaptures()`：在窗口关闭/销毁阶段调用该 API 会让 WinUI 等待约 10 秒；在其前一行（`timer_ = nullptr`）日志仍正常，调用后即无后续日志。
- **修复**：`ThumbnailStrip` 析构不再调用 `ReleasePointerCaptures`（捕获应由框架随窗口销毁清理），保留停止/释放自身的 `DispatcherQueueTimer`。同时将 `ProgressRing` 改为常量 `IsActive(false)`，在 `UpdateLoadingChip` 中先统一停止、仅 `ChipMode::Spinner` 时 `IsActive(true)`（避免隐藏的进度环继续运行无限动画）。
- **验证**：最终 Release 构建在欢迎页/单图/网格/快看四种启动状态下 `quit` 后进程退出耗时 **199 / 208 / 192 / 187 ms**（`WaitForExit` 实测）；`tests/setup-test.ps1` 对最终 Setup 包 **29/29 通过**（静默安装→校验→启动已安装程序→静默卸载清理）；修复后 Release 与 Debug 完整测试套件再次 5/5 通过，最终物理验收再次 22/22。

### 6. 额外实机验证（最终 Release，150% DPI 虚拟显示适配器）

- 视觉：浅/深照片墙、沉浸/原始比例/文件三样式、悬停（含常显文件名关闭时悬停显示）、选中环、单图工具栏/沉浸/控制岛展开/倍率菜单/100%/胶片带悬停与拖动预览与主画布一致；展开 9 帧、翻图 5 帧、收拢 9 帧连续帧。
- 状态与主题：高对比度（玻璃实体化）、极速模式（转场关闭、无玻璃）、减少动态设置与持久化、环境光/影院/灯箱背景、透明 PNG（棋盘格）、动画 GIF（4 帧加载、播放按钮）、损坏文件错误卡、全屏 F11、欢迎页（无侧栏，真实最近封面）。
- 窄窗：500 DIP 网格（2 列、侧栏抽屉、overlay）、500 DIP 单图、360 DIP 单图与检查器底部抽屉；窄窗抽屉打开时真实 Acrylic 模糊可见。
- 检查器/设置：EXIF 日期 `2024-05-06 07:08:09`、相机 `Sony ILCE-7M4`、镜头 `FE 50mm F1.8`、ISO 100、sRGB、8 位/通道在状态中读到；曝光时间、光圈、焦距在该 Pillow 样张上为空（未伪造，字段不显示）。设置修改 `gridStyle=aspect, motion=fluid, backdrop=ambient, glass=0, reduceMotion=1` 后重启仍保持。
- 快看：真实 `CopyFromScreen` 采集到就绪工具栏、1.8 秒后自动隐藏（自动化 `quickBarVisible=0`）、“B”展开胶片带、`quick_to_gallery` 转换为图库且保留当前 `exif-dog.jpg`、恢复侧栏（`sidebarOpen=1`）。旧离屏/RTB 快看截图（`20–23`）经检查不含 SwapChainPanel 照片，已从文档剔除并用新实采图替换。

### 7. 性能（最终 Release，详见 `docs/PERF.md` 第三轮对照）

- WarmSwitch（100 样本，150% DPI）：应用内 P50/P95 **3.514 / 6.584 ms**（本轮基线 3.045 / 5.302；目标 P95≤50），外部 125.272 / 156.361 ms，100% 缓存命中、0 错误。
- FastFlip（30 样本）：应用内 **3.922 / 6.665 ms**（第二轮 4.571 / 6.199；目标 P95≤200），外部 143.659 / 160.586 ms，0 错误；本轮两次摘要报告 DPI=100%（其余环境相同），口径已注明。
- ColdOpen（30 样本，150% DPI）：应用内 BeginSelection→Present **79.967 / 92.371 ms**（第二轮 68.915 / 74.447）；进程入口→首帧 **297 / 375 ms**（首测 375 / 453；优化后 P95≤500 达标）；外部自动化观测 540.792 / 611.080 ms（口径含进程加载前与轮询，>500）。优化为调色板签名相同时跳过重复应用主题。
- 本机 10,000 张目录压测、空闲 60 秒、20000×20000 大图专项本轮未重跑；相关解码/缓存/虚拟化主路径未改。

### 8. 截图归档与文档

- `docs/screenshots/fluid/` 共 **39 个 JPEG**：浅/深照片墙、原始比例、文件样式、悬停、返回网格、单图工具栏/沉浸/深色/100%/倍率菜单/控制岛/胶片带波浪与拖动、快看（就绪/自动隐藏/胶片带/转入图库）、检查器、设置浅/深、欢迎页、高对比度、环境光/影院/灯箱、500/360 DIP 窄窗与抽屉、全屏、透明 PNG、GIF、错误卡、极速模式，以及原位展开 9 帧、翻图 5 帧、反向收拢 9 帧三张联系表。
- 文档已在 README 与 `FLUID_GALLERY.md` 引用并校验全部本地链接存在（65 个截图链接、0 缺失）；`FLUID_GALLERY.md` 第 9 节含分组图库。

### 9. 打包（最终 Release）

- Setup：`tools/build-setup.ps1 -Configuration Release -Version 0.1.0 -SkipBuild` 成功；`out/setup/Shijing-Setup-0.1.0-x64.exe` 16.27 MB，SHA-256 `DDEAEBA5899B739AF682318CAA09165B2287C5F197986E5C947DBD422BF0F08E`；`tests/setup-test.ps1` **29/29 通过**（日志 `out/logs/setup-build-final.txt`、`setup-test-final.txt`）。
- MSIX：`tools/package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild` 成功；`out/msix/Shijing_0.1.0.0_x64.msix` 25.03 MB，SHA-256 `16899538048E80C612F1C171039F798A64B05670E454C7A309050D6EE67D51F2`，签名 CN=ShijingDev。管理员安装/文件激活/升级/卸载未在本轮重新尝试（当前会话非管理员，沿用第二轮环境限制与 `docs/MSIX.md` 命令）。

### 10. 已知限制与未闭环项

1. **物理验收首步瞬态失败**（前述）：1 次后未复现，根因未定位；保留日志证据与连续 20 次通过记录，不作为已解决。
2. **拍摄信息字段**：曝光时间、光圈、焦距在自生成 Pillow 样张上未读出（为空不显示）；需真实相机原图复测 `PhotoMetadata`。
3. **触控板/触屏手势**未实现或未在真实硬件验证；侧栏选中底板不滑动；全屏用 AppWindow 原生切换无自绘补间；胶片带拖动 1:1 无速度加速。
4. **未测环境**：多显示器跨 100/150/200% DPI、120–144Hz、真实 Narrator/系统高对比度开关、真实 Acrylic 在关闭/高对比度/极速下的系统级降级仅经状态/截图验证（系统“跟随系统”动画逻辑已实现，真系统切换未测）。
5. **本轮未重跑**：万张压测、空闲 60 秒、大图专项；MSIX 管理员安装验收。
6. **测试素材**：`out/ui/fluid-photos` 的公共摄影图与生成的 `exif-dog.jpg` 仅用于本地验证，不随仓库/安装包分发。

### 11. 工作区状态

- 未提交、未推送；`docs/UI&UX设计.md`（用户未跟踪）未修改。
- 新增未跟踪：`docs/FLUID_GALLERY.md`、`docs/HANDOFF_ROUND3_UI.md`、`docs/screenshots/fluid/`、`src/Shijing.App/FluidChromeUi.cpp`、`MainWindowMotion.cpp`、`MainWindowTransitions.cpp`、`Imaging/PhotoMetadata.*`、`Ui/FluidDesign.*`、`tools/fluid-acceptance.ps1`、`tools/fluid-visual-common.ps1`。
- 修改跟踪：`README.md`、`docs/HANDOFF.md`、`docs/PERF.md`、本文件、`src/Shijing.App/*`（见 `git status`）、`tools/ui-test.ps1`。

### 12. 复现命令

```powershell
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\test.ps1 -Configuration Release
.\tools\test.ps1 -Configuration Debug
pwsh -File .\tools\fluid-acceptance.ps1 -Configuration Release -PhotosDir out\ui\fluid-photos
.\tools\build-setup.ps1 -Configuration Release -Version 0.1.0 -SkipBuild
.\tests\setup-test.ps1
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0 -SkipBuild
```
