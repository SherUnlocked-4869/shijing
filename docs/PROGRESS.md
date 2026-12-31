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
