# 拾景 · 第二轮开发交接文档

> 交接对象：接手「拾景」后续开发的工程师或新会话。
> 仓库：<https://github.com/SherUnlocked-4869/shijing>　｜　分支：`main`　｜　当前版本：`0.1.0`（M0 + M1）
> 起点提交：`7bc6631`（首轮实现）；本交接文档及后续文档更新见 `git log`。

## 0. 先看结论

- **首轮 M0 + M1 已完成并验证**：WinUI 3 原生窗口、真实 JPG/PNG 打开、WIC 后台解码、EXIF 8 方向、透明 PNG、同目录导航、扫描期按键缓存、D3D11/Direct2D 画布、适应/100% 缩放、指针锚点滚轮缩放、拖拽平移、过期结果拦截、错误恢复与基础埋点。
- Debug 与 Release 均完成真实构建；Core / WIC / Storage / UI 四套测试全绿（UI：9 场景 61 项检查；Core：1067 项；WIC：214 项；Storage：44 用例 1650 项）。
- 额外完成了部分 M2/M3：SQLite 收藏与最近访问、浏览进度与重启恢复、自然排序切换、网格与虚拟化缩略带、主题/设置/全屏/信息面板、快捷键与窄窗抽屉。
- **尚未完成**：M2 的 UI 重新关联与部分细节、M3 的若干验收（高对比度、万张压力等）、全部 M4（多格式/动画/磁盘缓存/大图分块）、全部 M5（性能达标与 MSIX 安装/卸载）。
- **最重要的环境限制**：首轮验证时 Windows 桌面已锁屏且使用虚拟显示；物理鼠标/触屏、真实桌面 DPI 切换、真实 GPU 可见像素和 `Present` 等待时间均未在解锁桌面上实测。性能数字**不能**当作解锁桌面的用户可见延迟；详见 [PERF.md](PERF.md) 与本文件第 7 节。

## 1. 立即上手

```powershell
# 仓库根目录；Windows 11 x64 + PowerShell 7
git clone https://github.com/SherUnlocked-4869/shijing.git
cd shijing

.\tools\build.ps1 -Configuration Debug -Platform x64
.\tools\test.ps1 -Configuration Debug
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\test.ps1 -Configuration Release
.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
```

```powershell
# 真实运行（Release 自包含 exe）
.\out\Release\x64\app\Shijing.App.exe --browser
.\out\Release\x64\app\Shijing.App.exe --browser --dir "D:\Pictures\Trip"
.\out\Release\x64\app\Shijing.App.exe --quick --open "D:\Pictures\Trip\IMG_2.png"
```

首次构建需要的环境：Visual Studio 2022 Build Tools 17.14（MSVC 14.44 / v143）、Windows SDK 10.0.26100.0、CMake ≥3.20、PowerShell 7、可访问 NuGet。Windows App SDK 2.3.9 及其传递依赖由 NuGet 自动还原；应用为 self-contained，不需要目标机另装 Runtime。

完整操作说明、截图与快捷键见仓库根 [README.md](../README.md)。

## 2. 当前交付范围

| 范围 | 状态 | 说明 |
| --- | --- | --- |
| M0-01 工程/构建 | 完成 | `Shijing.sln`、C++/WinRT 程序化 WinUI 3 主工程、独立 CMake 测试、build/test/bench 脚本；Debug/Release x64 实测。 |
| M1-01 真实打开入口 | 完成（命令行） | `--open`/位置参数/选择器/拖放统一为打开请求；`OpenRequest` 语义贯穿；MSIX 文件关联未实现。 |
| M1-02 解码与画布 | 完成 | WIC（JPG/PNG、方向 1–8、预乘 BGRA、预算/降级、取消、截断判定）+ D3D11/D2D 合成交换链 + 兼容回退路径。 |
| M1-03 目录/导航/竞态 | 完成 | 异步枚举 + `ReadDirectoryChangesW` 监听、自然排序、扫描期方向键缓存、快照/选择/视图/文件版本票据、`PresentGate`。 |
| M1-04 缩放/平移/性能入口 | 完成（真实 DPI 待验） | 物理像素视口、适应、100% 整数对齐、指针锚点、平移夹紧、键盘/双击/按钮统一命令、应用内计时与离屏快照。 |
| M2 收藏/最近/进度/监听 | 部分完成 | SQLite 001 迁移逐字一致；收藏/别名/置顶/上移下移/取消撤销、最近访问、重启恢复目录+模式+当前图+网格偏移、设置持久化、历史开关/清历史、目录监听刷新。**缺**：UI“重新关联文件夹”、收藏拖拽排序、部分历史边界 UI 实测。 |
| M3 网格/缩略带/主题/窄窗 | 部分完成 | 虚拟化网格（可见行 ±2）、虚拟化缩略带、主题即时切换、全屏、信息面板、设置对话框、快看浮动工具栏 1.8 s 自动隐藏、604 DIP 抽屉实测。**缺/未验**：≤525 DIP 次要操作全入“更多”、`Ctrl+滚轮` 调列宽、网格锚点精确恢复、高对比度/读屏/Tab 全路径、万张压力。 |
| M4 多格式/动画/缓存层 | 未开始 | 只支持 WIC JPG/PNG；无 WebP/AVIF/HEIF/GIF/APNG/BMP/ICO、无动画播放、无磁盘缩略图；仅内存帧缓存 + 内存缩略图缓存。 |
| M5 性能/安装/设备恢复 | 未开始 | 尚无 MSIX、安装/升级/卸载、签名、T15–T16；硬件设备丢失仅代码路径与离屏验证，无真实故障注入。 |

首轮重要约束：**所有原图只读**，不复制/移动/改名；顺序与状态写 SQLite 到 `%LOCALAPPDATA%\Shijing\library.db`，不写图片目录。

## 3. 架构速览

```text
启动 (main.cpp / App.cpp)
  └─ 解析命令行 → MainWindow (WinUI 3 Window + 代码构建控件树)
       ├─ Viewer/Session 状态、PresentGate、Viewport (Core，纯 C++)
       ├─ FolderService：工作线程枚举 + DirectoryWatcher
       ├─ DecodeService：2 个 COM 初始化的解码线程，优先级 Interactive > Prefetch > Thumbnail
       │    └─ WicDecoder：内容探测/EXIF/缩放/预乘 BGRA/预算/取消
       ├─ CanvasRenderer：UI 线程独占 D3D11 + D2D + SwapChainPanel + 离屏快照
       ├─ ThumbnailStrip / ImageGrid：Canvas + 控件池虚拟化（全局代号防串图）
       ├─ LibraryStore：SQLite WAL；收藏、浏览进度、设置、历史纪元
       └─ Automation：--automation 通道（测试/基准用，默认关闭）
```

关键目录：

- [src/Shijing.Core](../src/Shijing.Core)：`Viewport`、`PresentGate`、`Navigation/FileRevision` 等，不依赖 WinUI/COM/Windows 头。
- [src/Shijing.App](../src/Shijing.App)：WinUI 3 应用全部代码；无 `.xaml` 文件，界面由 C++/WinRT 代码创建。
- [src/Shijing.Storage](../src/Shijing.Storage) 与 [third_party/sqlite](../third_party/sqlite)：SQLite 3.55.0 原版 amalgamation + 存储层。
- [tests](../tests)、[tools](../tools)、[docs](.)：四套测试/脚本/文档/样本/基准图。

### 代码地图（接手先读这些）

| 文件 | 责任 |
| --- | --- |
| `src/Shijing.App/MainWindow.h` | 窗口状态与服务字段总纲；先读字段区再读实现。 |
| `MainWindow.cpp` | 窗口生命周期、打开/会话/快照、选择与解码、缓存/PresentFrame、错误与空态、渲染器接入。 |
| `MainWindowInput.cpp` | 指针/滚轮/拖拽/双击、缩放平移、键盘 `HandleKey`、选择器/拖放、全屏、网格与排序、更多菜单。 |
| `MainWindowUi.cpp` | 全部控件树构建（顶栏/画布/缩略带/底栏/空态/错误/加载/信息/快速工具栏/对话框层）、主题遍历、自适应、Toast。 |
| `MainWindowLibrary.cpp` | SQLite 初始化与设置、侧栏、收藏流、历史/清缓存、浏览进度保存/恢复、设置与重命名对话框。 |
| `MainWindowAutomation.cpp` | 自动化状态导出、命令执行、`capture`（RenderTargetBitmap PNG）与 `capture_canvas`（D2D WIC 离屏 PNG）。 |
| `Rendering/CanvasRenderer.*` | D3D11/D2D 设备、交换链、缩放矩阵、绘制、恢复、`saveSnapshotPng`。 |
| `Imaging/WicDecoder.*`、`Imaging/DecodeService.*` | WIC 解码与后台队列；worker 内必须 `CoInitializeEx(COINIT_MULTITHREADED)`。 |
| `Files/FolderService.*` | `enumerateFolder`、`describeFileEntry`、`DirectoryWatcher`。 |
| `Widgets/ThumbnailStrip.*`、`Widgets/ImageGrid.*` | 虚拟化控件与全局 generation 防回调串图；更改布局/回收逻辑务必保持全局代号。 |
| `Shijing.Core/include/shijing/*.h` | 纯逻辑契约；`viewport.h` 同时保留 `void fit()` 与 `double fit() const`，App 使用 `fitFactor()` 读取。 |

### 关键不变量（修改必须保持）

1. **先证票据、后提交质量**：`PresentGate` 只有在 `wanted == ticket && quality > shownQuality` 时允许呈现；真正呈现成功后才 `commit`。换图时 `selectionSerial_` 自增；A→B→A 也必须得到不同票据。
2. **扫描未完成时不使用临时总数**：`entriesComplete_ == false` 时仅显示扫描占位与“正在读取文件夹…”，方向键进入 `DeferredNavigation`，排序快照可用后从解析目标逐键夹紧，只落最终目标。
3. **文件身份优先**：`FileRevision.identityKey`（卷+文件 ID）→ `relativePath` 回退；同路径内容替换（大小/时间/监听版本变化）必须重新解码并使缓存失效。
4. **视图只认物理像素**：`Viewport` 的 `scale` 是“源图像像素→画布物理像素”；`CanvasRenderer` 把解码纹理拉伸到 `sourceWidth/sourceHeight` 的源坐标空间再乘视图矩阵（这样 Fit 帧与 Detail 帧可无缝替换而视图不变）。
5. **视图不抢图**：`PresentFrame` 只有在目标票据可接受、且 `setFrame`/`render`（或回退）成功后才提交；`refreshingFit_` 重解码保持当前画面与缩放，不把用户拉回适应。
6. **原图只读**：不要加入任何写回图片目录的逻辑；收藏/别名/进度只在 SQLite。
7. **线程边界**：UI 线程不等待解码/扫描/SQLite 迁移；解码线程返回拥有的 `std::vector<uint8_t>` BGRA8 预乘像素；所有 D3D11/D2D 调用只在 UI 线程；异步回调必须经 `weak_ref` 与 `DispatcherQueue` 回到 UI。
8. **回调失效**：缩略带与网格的每个绑定回调都带全局 `nextGeneration_` 代号；只更新代号仍匹配的单元格。任何“复用单元只比下标”的改动都会引入错图。

## 4. 当前验证矩阵

### 最近一次完整跑测（本机，2026-12-31）

| 套件 | Debug | Release | 数量 | 位置 |
| --- | --- | --- | --- | --- |
| CoreTests（CMake/CTest） | 3/3 通过 | 3/3 通过 | 1067 项检查 0 失败 | `out/core/<Config>/`、`tests/CoreTests/` |
| WicDecodeTest | 通过 | 通过 | 214 项检查 0 失败 | `out/wic-agent/bin/<Config>/WicDecodeTest.exe` |
| StorageTests | 8/8 组、44 用例通过 | 同 | 1650 项检查 0 失败 | `out/storage/<Config>/` |
| UI 集成 `tools/ui-test.ps1` | 9 场景 61/61 | 9 场景 61/61 | 61 项检查 0 失败 | `out/ui/`、`out/logs/ui-<Config>.log` |

> 本仓库的 `out/` 不入库；上述 `out/...` 是本地执行产物。复跑命令见第 1 节；`tools/test.ps1` 会依次运行四个套件。

### T01–T06 与关键场景

- **T01 通过**：`--enum-delay 4500` 下目标 IMG_2 的首帧先于目录枚举完成呈现；枚举完成后定位 IMG_2 为第 2/4 张并保持，不跳回首张。
- **T02 通过（UI + WIC）**：截断 `IMG_11.jpg` 显示错误页且不残留旧图；错误态可向左恢复 `IMG_10.jpg`；透明 `alpha.png` 正常呈现；WIC 测试逐像素/采样覆盖 8 个 EXIF 方向（JPEG+PNG eXIf）、预乘 alpha、内容探测（伪 `.jpg` 实为 PNG）、预算降级、取消。
- **T03 通过**：首项扫描期左/右缓存，放行后只落第 2 项 IMG_2；`IMG_1 → IMG_2 → IMG_10 → IMG_11` 自然顺序；首尾继续按键不回绕。
- **T04 通过（可控部分）**：Core 假解码器重排完整覆盖 A/B/C 成功/失败/预览返回与换文件/换视口/换目录/close 后迟到回调；UI 自动化连续快速切换（1→2→3→2→1→2、A→损坏项→A）最终只显示目标图且无旧错误弹窗。
- **T05 通过**：Core 数值 T05（4000×3000、1800×1200，fit=0.4、x=100、100% 得 (-1100,-900) 等）；UI 实测适应、100%、200%、中心锚点取整误差 ≤1 px、滚轮锚点误差 0、`Esc`/`0`/`1`/`+`/`-`，200% 后补取原始像素达到 `quality=2`。
- **T06 部分通过**：100% 单像素竖条 PNG 帧=源尺寸、绘制原点整数物理像素（`out/screenshots/ui-test-t06-stripes-100.png`/`docs/screenshots/stripes-100.png`）；900/620 DIP 缩放下不崩溃，自由缩放保持 1.0，适应随画布重算；窄窗抽屉实测。**缺**：真实 100/150/200% DPI 显示器间移动与最小化恢复的实机验证。
- **额外场景通过**：收藏/取消收藏/再收藏、`library.db` 创建、重开恢复目录+网格+IMG_2+收藏；设置开关、深色主题/白色背景/重启保持；四个原文件 SHA-256 与最后写入时间前后未变。

### UI 自动化通道说明（排错必备）

`--automation <目录>` 会启动 60 ms 轮询、按序号执行命令并把 `state.txt` 写入该目录。命令文件 `cmd.txt` 两行：第一行递增序号，第二行命令；`ack.txt` 三行：序号、`OK/ERR`、消息。测试脚本在 [tools/automation-common.ps1](../tools/automation-common.ps1)。

可用命令：`state`、`key <VK 十进制码> [ctrl] [shift] [alt]`、`wheel <delta> <dipX> <dipY>`、`zoom <百分比>`、`zoom_toggle`、`zoom_fit`、`select <下标>`、`open_file <路径>`、`open_folder <路径>`、`toggle_grid`、`toggle_info`、`toggle_sidebar`、`favorite_toggle`、`settings_open`、`dialog_close`、`refresh`、`resize <宽> <高>`、`show_quickbar`、`set_theme <system|light|dark>`、`set_background <checkerboard|white|black>`、`clear_history`、`capture <png 路径>`、`capture_canvas <png 路径>`、`quit`。

`state.txt` 是 UTF-8 `key=value`，关键字段：`entries,entriesComplete,selectedIndex,presentedIndex,selectedName,presentedName,hasFrame,loadingTarget,loadingDetail,errorContext,emptyKind,grid,gridFocus,gridColumns,quality,scale,fitFactor,fitMode,offsetX,offsetY,imageW,imageH,viewportW,viewportH,sourceW,sourceH,frameW,frameH,frameDecodeMs,lastPresentLatencyMs,lastPresentCacheHit,prefetchInFlight,rendererAttached,rendererFailed,rendererFrames,rendererDrawMs,rendererPresentMs,storeReady,favoriteCount,recentCount,sidebarOpen,sidebarOverlay,quickBarVisible,theme,themeSetting,background,canvasDipX/Y/W/H`。

注意：`capture` 是 `RenderTargetBitmap`（**不含** `SwapChainPanel` 的 GPU 内容），`capture_canvas` 是 `CanvasRenderer::saveSnapshotPng` 用当前帧+当前视图在 WIC 位图上离屏重放 D2D；整窗截图由脚本/手工合成，不能当作 OS 桌面截屏或 GPU 最终可见像素证据。

## 5. 构建与测试环境注意点（踩坑记录）

1. **重复大小写代理环境变量**：本机进程环境可能同时有 `NO_PROXY`/`no_proxy`、`HTTP_PROXY`/`http_proxy` 等。MSVC 的 `CL` 任务在 MSBuild 17.14 下会抛 `MSB6001 ... 已添加项`。`build.ps1` 通过一个只含 ASCII 的临时 `cmd` 批处理清理这些变量副本后调用 MSBuild（不修改系统环境）；核心/WIC/存储测试脚本各自重建去重环境。新环境若报 MSB6001，优先检查此问题。
2. **为什么没有 `.xaml` / `.idl`**：本机只有 VS Build Tools，没有 WinUI XAML 项目模板/工作负载。采用纯 C++/WinRT 代码构建控件树，仍使用 WinUI 3、`XamlControlsResources`、`IXamlMetadataProvider`。不要照搬需要 XAML 编译器的模板。
3. **Windows App SDK 2.3.9 + CppWinRT 3.0 包集合**：`Shijing.App.vcxproj` 使用 `Microsoft.WindowsAppSDK.WinUI/Foundation/Base/DWrite`、`WebView2`、`Microsoft.Windows.CppWinRT`、`SDK.BuildTools`；`WindowsPackageType=None`、`WindowsAppSDKSelfContained=true`。升级 NuGet 前先确认本机 MSVC 14.44 与 SDK 10.0.26100 可编译并完整跑测试。
4. **MSVC 预编译头**：`pch.h` 引入大量 C++/WinRT 头；不要开启 `/MP`（16 核并行时 32 位 cl 的 PCH 虚拟内存会爆 `C3859/C1076`）。当前工程 `MultiProcessorCompilation=false`，全量编译约 2–3 分钟。
5. **中文路径与批处理**：`cmd` 批处理文件不要写入绝对中文路径（按 ASCII 写会变成 `????`）；`build.ps1` 用 `%~dp0..` + `pushd` + 相对 `Shijing.sln` 规避。
6. **WIC 解码线程 COM**：`DecodeService::workerLoop` 内已 `CoInitializeEx(nullptr, COINIT_MULTITHREADED)` 并在退出时 `CoUninitialize`；直接调用 `WicDecoder` 的独立进程必须自行初始化 COM（WicDecodeTest 已这样做）。
7. **HTTP/`gh`**：当前 GitHub CLI 已登录 `SherUnlocked-4869`（keyring），远端用 HTTPS；全局 Git 配置把 SSH GitHub 地址重写为 HTTPS。若更换环境需重新 `gh auth login`。
8. **锁屏/虚拟显示下的计时**：`Present(1,0)` 在锁屏的虚拟显示会话里等待约 40–180 ms（视场景），这是 WarmSwitch P95 62 ms 与 FastFlip P95 离群的主要来源；`Present(0,0)` 虽把中位降到 4 ms，却因双缓冲耗尽出现 ~476 ms P95，故保留 `Present(1,0)`。真实解锁桌面必须复测，不要基于锁屏数字直接优化或宣称达标。
9. **缓存键与预读目标**：首帧在布局前用默认目标（1800×1200）解码/预读；画布测量后要按实际尺寸刷新适屏帧并重新预读邻居（`PresentFrame` 成功提交后与 `OnResizeDebounce` 已补），否则 WarmSwitch 全部未命中（首轮已修复，100/100 命中）。新增缓存用途/目标时必须把目标尺寸和文件版本纳入键（`MakeCacheKey`）。
10. **控件生命周期**：`ThumbnailStrip`/`ImageGrid` 构造函数中必须先 `root_ = Grid{}; scroller_ = ScrollViewer{}; canvas_ = Canvas{}`（字段有 `{nullptr}` 初始化）。绝不要写 `strip_ = ThumbnailStrip{};` 这类临时对象赋值：`SizeChanged` 等回调会捕获临时对象 `this`，临时销毁后崩溃（首轮已修复）。
11. **无 CUA 的机器**：当时桌面锁屏导致 `cua.getApp` 授权超时；后续如桌面解锁可用 CUA 补真实截图/物理输入验收。当前不要依赖 CUA 作为测试唯一入口；`--automation` + 离屏快照已能稳定做回归。

## 6. 数据模型与存储

- 数据库：`%LOCALAPPDATA%\Shijing\library.db`；连接配置 `foreign_keys=ON`、`busy_timeout=2000`、`journal_mode=WAL`（验证返回 wal）、`synchronous=NORMAL`；`user_version=1`。
- 表：`folder`（主键 ID、path_key、display_path、volume_file_key、last_visit_ms、last_known_count）、`favorite`（folder_id PK/FK、alias、pinned、sort_rank、added_ms）、`browse_state`（模式/排序/当前文件身份/相对路径/last_index/网格锚点/偏移/changed_ms）、`setting`（key/value_json）。
- 关键语义：① `changed_ms` 旧写不覆盖新写（相同毫秒后提交者生效）；② `historyEpoch` + `historyEnabled` 门控：清历史/关历史单事务递增纪元并删除未收藏目录、清最近时间与启动指针，收藏和收藏的 `browse_state` 保留；③ `relinkFolder` 保 directory id 且遇冲突不合并（目前只有存储层 API/测试，缺 UI）；④ `touchFolderForVisit` 用于历史关闭/旧纪元时不写访问历史。
- 设置键：`theme`、`historyEnabled`、`historyEpoch`、`lastBrowserFolderId`、`sidebarWidthDip`、`background`、`lockViewport`、`diskCacheEnabled`；另有内部 `maxRecent`。`lockViewport` 与 `diskCacheEnabled` 尚未接入 UI 行为。
- 快看模式不写目录进度/最近访问；显式收藏例外。临时多文件列表不写目录进度。
- 不写入图片目录；不存原图内容到数据库；隐私相关日志默认关闭，只有 `SHIJING_LOG`/`SHIJING_TRACE` 环境变量开启时才写文件日志。

## 7. 性能现状（Release x64，锁屏/虚拟显示）

完整表格与分析见 [PERF.md](PERF.md)，原始数据在 `out/bench/`（本地产物）。核心数字：

| 场景 | n | 应用内 P50 / P95 | 其他 | 目标状态 |
| --- | ---: | --- | --- | --- |
| WarmSwitch（100/100 缓存命中） | 100 | 46.0 / 62.0 ms | D2D 绘制 P95 1.43 ms；`Present` 等待 P95 59.36 ms；0 错误 | P95 ≤50 ms：**本环境未达** |
| ColdOpen（每次新进程） | 30 | 55.4 / 59.0 ms（BeginSelection→Present）；外部可观测 535.7 / 884.3 ms | 0 错误 | 冷启动 P95 ≤500 ms：**本环境未达** |
| FastFlip（45 次约 16 Hz 输入） | 30 | 173.1 / 501.7 ms；28/30 在 170–186 ms，2 组离群约 502/508 ms | 0 错误、最终目标全对；离群不在最终 draw/present 中，疑似纹理上传/调度停顿 | P95 ≤200 ms：**本环境未达**（中位达标） |

**测量口径**：见 [PERF.md](PERF.md)；`Present` 返回仅算提交成功，不代表用户可见。外部观测含 60 ms 自动化轮询与命令延迟，不是屏幕可见延迟。未测量：60 FPS 持续拖拽/缩放、万张目录首屏 P95、空闲 30 s 后 60 s 的 CPU/私有工作集、清晰适屏单独分桶、MSIX 首次安装时间。

接手后的性能优先级：

1. **先在解锁的真实桌面（可见窗口、物理 60/120 Hz 屏）重测** WarmSwitch/ColdOpen/FastFlip；把 `Present` 等待从 `rendererDrawMs`/`rendererPresentMs` 分开看。
2. 为 `CanvasRenderer::setFrame`/纹理上传单独打点，定位 FastFlip 两个离群；评估非阻塞 present/最新帧合并或缓冲策略。
3. 冷启动拆分进程入口→窗口可见→首帧提交、记录是否有 OS 文件缓存，优化 WinUI/Runtime 初始化或首帧之前的路径（当前 `InitStorage` 同步在 OnLoaded 中，可考虑延迟到首帧之后，但注意浏览器恢复需要设置）。
4. 补 60 FPS 持续交互、10k 目录、空闲内存测量；实现磁盘缩略图后评估大目录首屏。

## 8. 与交接书的偏差（已记录，不必重新讨论）

1. 界面采用 **C++/WinRT 程序化 WinUI 3**，未写 XAML/IDL（工具链缺 XAML 模板/工作负载；保留 WinUI 3 + Fluent + 原生渲染目标）。
2. **未打包自包含 exe**，未做 MSIX 清单/文件关联/签名（文件激活先用命令行参数模拟）。
3. Windows App SDK **2.3.9** + CppWinRT **3.0.260818.1**（兼容本机 MSVC 14.44 + SDK 10.0.26100 的最新可用稳定包集合），不是较早基线版本。
4. `Viewport` 保留 `void fit()` 与 `double fit() const` 重载并新增 `fitFactor()` 供非 const 对象读取；不要破坏 CoreTests 对 `fit()`（const 引用）的依赖。
5. 快看模式 `Esc` 直接关闭窗口（无论是否自由缩放）；只有正常浏览才先回到适应。
6. 额外提前实现了部分 M2/M3；未实现/未验证项见第 2、4、7、9 节，不能按“M2/M3 全部完成”理解。

## 9. 下一步任务（按建议优先级）

### P0 · 第二轮先做

1. **真实桌面验收**：解锁会话，用 CUA/真实鼠标键盘复跑 T01–T06 与 T10–T11；用 OS 截屏/录屏交叉核对首次可见、翻页、缩放平移帧率。补真实 150%/200% DPI 多显示器。
2. **重新测性能**：按第 7 节计划；更新 `docs/PERF.md`，达标后再改结论。
3. **MSIX 打包与文件激活**：`Package.appxmanifest` 声明 `windows.fileTypeAssociation`（jpg/jpeg/png，仅声明已验证能力）；在 `App::OnLaunched`/启动时用 `Microsoft::Windows::AppLifecycle::AppInstance` 读取 `File`/`Launch` 激活参数，归一为 `OpenRequest`；`build.ps1` 区分编译/本机注册/可分发签名；验证安装/升级/卸载（T16）。不要自动改写系统默认应用。

### P1 · M2 剩余（T07–T09 收尾）

- 实现 UI **重新关联文件夹**：收藏离线时（路径不存在/卷离线）提供“重新关联”；选新目录 → 校验相对路径匹配/重复冲突 → 调用 `LibraryStore::relinkFolder` 保目录 ID、收藏、进度（存储层已支持并测试）；不要在 UI 里静默合并冲突。
- 收藏 **拖拽排序**（当前只有右键“上移/下移”菜单）；侧栏宽度可拖 168–320 DIP 并写 `sidebarWidthDip`（目前固定 184，仅覆盖窄窗抽屉 268 宽）；离线目录显示「离线」已做，补恢复/重试路径。
- 完成 T09 的真实/模拟移动盘拔插、通知溢出/重命名配对回归；给 `DirectoryWatcher` 补充可注入故障测试。
- 历史关闭/清历史后检查当前收藏目录进度仍保留、非收藏目录不复活（存储测试已覆盖，补 UI 实测）。

### P2 · M3 剩余（T10–T11 收尾）

- 万张目录虚拟化压测（当前网格为 Canvas+控件池，可见行 ±2；需确认回收/滚动/缩略图请求上限与列宽变化行为）；网格顶部锚点按 `gridAnchorRel`/`gridOffsetDip` 精确恢复。
- ≤525 DIP 时把次要操作整理进“更多”，保留翻图/倍率/模式入口；`Ctrl+滚轮` 调列宽；全局 Tab 顺序/焦点可见/屏幕阅读器标签；高对比度主题（系统高对比度优先于自定义色）。
- 信息面板在网格焦点移动时跟随焦点（当前显示呈现项/选中项）；补全基础文件信息。

### P3 · M4（T12–T14）

- 按第 8 章格式矩阵逐项接入并记录依赖/版本/分发条件：BMP/ICO（WIC 扩展）、WebP/动画（libwebp）、AVIF（libavif）、HEIF（先探测系统 WIC，再决定 libheif）、GIF/WIC 逐帧、APNG（显式动画块检测，默认图不参与播放）。
- 磁盘缩略图缓存（512 MiB、临时文件+原子替换、最近访问清理、设置显示占用/禁用/清空）；预取与缓存预算（CPU 64 MiB、GPU 128 MiB、在途 128 MiB）；大图分区/降级；空闲 30 秒降内存。
- 测试 T12–T14（多格式样本、动画时间/合成/取消、20000×20000 预算、低内存、缓存失效）。

### P4 · M5（T15–T16）

- 设备丢失/数据库只读/多窗口旧历史/延长性能回归；Core/WIC/Storage/UI 自动化继续扩到新模块；打包与安装、升级、卸载；第三方清单与版本。
- 最终以第 10 节目标全部重测，明确未达标项及处理决定。

## 10. 常见问题速查

| 症状 | 先查 |
| --- | --- |
| `MSB6001 已添加项` / `CL.exe` 崩溃 | 环境重复大小写代理变量；用 `tools\build.ps1` 或参考 `tools\automation-common.ps1` 的环境去重方法。 |
| `C3859` / `C1076` PCH 内存 | 关闭多处理器编译；不要 `/MP`。 |
| 应用启动无窗口/崩溃 | 看 `%LOCALAPPDATA%\Shijing` 是否可写；尝试 `--no-storage` 排除存储；设置 `SHIJING_LOG=<绝对路径>` 可写临时诊断日志、`SHIJING_TRACE=1` 记录 VEH 栈帧。 |
| 刚打开目录时索引错误/图片错位 | 检查 `selectionSerial_`、`PresentGate`、`entriesComplete_`；不要在扫描前展示临时总数。 |
| 缩略图放到错误单元 | 检查全局 `nextGeneration_` 与 `boundIndex` 校验，任何回收路径都要递增全局代号。 |
| UI 自动化超时 | 确认 `--automation <目录>` 已传、目录可写、`ack.txt` 序号递增；查看 `out/logs/ui-*.log`。 |
| 性能截图/截屏边界 | 锁屏下 OS 截屏不可用；仓库截图是 XAML RenderTargetBitmap + D2D 离屏合成，非 GPU 最终可见像素。解锁后用真实截屏复核。 |

## 11. 数据与安全

- 不收集/上传/嵌入任何账号或云同步；默认无网络请求（除选择器/资源管理器由系统处理）。
- 不向仓库提交 `out/`、数据库或其他用户路径；`git grep` 已检查无令牌/私钥/个人路径（交接文档仅含公共仓库地址）。
- 如果增加日志，只记录匿名会话号、格式、尺寸、耗时、缓存层和错误码；不要写原始图片、完整路径、地理信息或剪贴板内容。

## 12. 交接核对清单

- [ ] 能从全新 clone 按第 1 节完成 Debug/Release 构建（首次 restore 需 NuGet；确认 MSVC/SDK 版本）。
- [ ] `tools\test.ps1` Debug 与 Release 均 4/4 套件通过（本机首轮结果见第 4 节）。
- [ ] 在解锁桌面启动 `--browser --dir` 与 `--quick --open` 验证真实窗口、鼠标滚轮/双击/拖动/触控板、系统截屏与 60/144 Hz 视觉体验。
- [ ] 重测性能并把解锁桌面数据与新结论写入 `docs/PERF.md`；检查 `rendererDrawMs` 与 `rendererPresentMs`。
- [ ] 若进入 M2：先实现 relink UI 并补 UI 自动化；若进入打包：先处理 manifest 与激活入口。
- [ ] 保留原图只读、性能目标和第 3 节不变量。

## 13. 相关文档与交接证据

- [README.md](../README.md)：使用说明、快捷键、工程决策、当前限制与截图。
- [docs/PROGRESS.md](PROGRESS.md)：首轮逐项进度、验收对照、性能摘要、未验证清单。
- [docs/PERF.md](PERF.md)：环境、口径、WarmSwitch/ColdOpen/FastFlip 数据、未测量项与优化方向。
- [docs/screenshots](screenshots)：浅/深色单图与网格、快看工具栏、错误页、设置、窄窗抽屉、100% 竖条等（应用内离屏合成，README 已注明）。
- 测试与样本：[tests/CoreTests](../tests/CoreTests)、[tests/WicDecodeTest](../tests/WicDecodeTest)、[tests/StorageTests](../tests/StorageTests)、[tests/fixtures](../tests/fixtures)、[tests/benchdata](../tests/benchdata)。
- 工具：[tools/build.ps1](../tools/build.ps1)、[tools/test.ps1](../tools/test.ps1)、[tools/ui-test.ps1](../tools/ui-test.ps1)、[tools/bench.ps1](../tools/bench.ps1)、[tools/make_samples.py](../tools/make_samples.py)、[tools/make_benchdata.py](../tools/make_benchdata.py)。
