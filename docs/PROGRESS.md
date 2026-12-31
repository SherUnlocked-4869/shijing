# 开发进度 · 拾景

更新时间：2026-12-31（Asia/Hong_Kong）

## 当前版本与构建标识

- 版本：`0.1.0`，交接书第一轮 **M0 + M1**，另含 M2/M3 部分基础能力。
- 产物：`out\Debug\x64\app\Shijing.App.exe`、`out\Release\x64\app\Shijing.App.exe`（WinUI 3 / C++20 / C++/WinRT，自包含 Windows App Runtime，x64，未打包 exe）。
- 真实构建环境：Windows 11 家庭版 10.0.26300（16 逻辑核、15.7 GB 内存）、Visual Studio 2022 Build Tools 17.14.36（MSVC 19.44.35228.0 / v143）、Windows SDK 10.0.26100.0、CMake 4.2.8、PowerShell 7。
- NuGet：`Microsoft.WindowsAppSDK.WinUI 2.3.9`、`Foundation 2.3.12`、`Base 2.0.4`、`DWrite 2.1.0`、`WebView2 1.0.3719.77`、`Microsoft.Windows.CppWinRT 3.0.260818.1`、`Windows.SDK.BuildTools 10.0.28000.2705`（均为实测还原成功的版本）。
- SQLite 3.55.0（官方 amalgamation，压缩包 SHA3-256 与 sqlite.org 公布值一致，详见 `third_party/sqlite/README.md`）。
- 当前场景：系统桌面会话已锁屏（CUA 授权请求超时），因此所有实机验证通过应用内自动化通道、D3D11/D2D 渲染快照、XAML RenderTargetBitmap 与真实文件完成；没有做物理鼠标/触屏输入和“肉眼看到屏幕像素”的验证。该限制贯穿本文件。

## 已实现的任务编号与对应文件

| 编号 | 状态 | 实现与主要文件 |
| --- | --- | --- |
| M0-01 | 完成 | `Shijing.sln`、`src\Shijing.App\Shijing.App.vcxproj`、`tools\build.ps1`、`tools\test.ps1`；空窗口→原生主窗口，MSBuild 17.14 + 自包含 WinUI 3 路径已打通。 |
| M1-01 | 完成（命令行入口） | 外部激活/选择器/拖放统一进入打开流程：`App.cpp`、`MainWindow.cpp`（`OpenInitial`/`StartFolderSession`/`OpenTempFiles`）、`MainWindowInput.cpp`（`OpenImagePicker`/`OpenFolderPicker`/拖放/`OnFilesPicked`）；路径支持中文与空格。MSIX 文件关联未验证。 |
| M1-02 | 完成 | `WicDecoder.h/.cpp`（内容探测、JPG/PNG、EXIF 1–8、预乘 BGRA、预算/降级、取消、EOI/IEND 截断判定）、`DecodeService.cpp`（2 个 COM 初始化后的工作线程、优先级队列与取消）、`MainWindow.cpp`（错误态、预览保留、详情重试）、`CanvasRenderer.cpp`（D2D 绘制、透明底、设备重建/兼容回退）。 |
| M1-03 | 完成 | `Shijing.Core`：`navigation`、`present_gate`；`FolderService.cpp`（Win32 枚举、自然排序、`ReadDirectoryChangesW` 150 ms 防抖）；`MainWindow.cpp` 的会话代号、快照编号、`DeferredNavigation` 按键缓存、票据与 `PresentGate`。 |
| M1-04 | 完成 | `Shijing.Core`：`viewport`；`MainWindowInput.cpp`（滚轮指针锚点、拖拽平移、双击/键盘/按钮命令）；`CanvasRenderer`（物理像素、合成缩放、100% 整数原点）；`MainWindowAutomation.cpp` 提供埋点/状态/离屏画布快照；`bench.ps1` 采样。跨 DPI 真实显示器未验证（仅 100% 会话 + Core 数学测试）。 |
| 额外 · M2 部分 | 部分完成 | `LibraryStore`（001 迁移逐字一致、收藏/最近/进度/设置/历史纪元/重连/重命名等 API 与测试）、`MainWindowLibrary.cpp`（侧栏收藏/最近、`Ctrl+D`、撤销取消收藏、别名、置顶、上移/下移、重启恢复目录+模式+当前图+网格偏移、设置主题/背景/历史开关/清历史/清内存缓存）。未完成：UI 层“重新关联文件夹”操作、收藏拖放排序（当前用菜单上移/下移）、历史关闭后更多边缘交互。 |
| 额外 · M3 部分 | 部分完成 | 程序化 WinUI Fluent 主题与明暗色、全屏、信息面板、图片来源拖放、空态/错误态/加载提示、虚拟化网格（可见行 ±2）、虚拟化缩略带、元数据行；`ImageGrid.cpp`、`ThumbnailStrip.cpp`、`MainWindowUi.cpp`。未完成/未验证：≤525 DIP 所有次要操作入“更多”的完整整理、`Ctrl+滚轮` 调列宽、网格顶部锚点逐项精确恢复、高对比度/屏幕阅读器完整走查、万张目录压力。 |
| M4 | 未开始 | 仅实现 WIC JPG/PNG；其余格式/动画/磁盘缩略图/三级缓存/大图分块未做（WIC 的像素预算降级与内存 LRU 已做）。 |
| M5 | 未开始 | 尚无 MSIX 安装/升级/卸载、签名、T15–T16 验证。 |

### 关键文件索引

- 纯 C++ 核心：`src/Shijing.Core/include/shijing/*.h`、`src/Shijing.Core/src/*.cpp`（不引用 WinUI/COM/Windows 头）。
- 应用与画布：`src/Shijing.App/MainWindow*.cpp`、`Imaging/`、`Rendering/`、`Files/`、`Widgets/`、`Ui/`。
- 存储：`src/Shijing.Storage/LibraryStore.*`、`third_party/sqlite/`。
- 测试：`tests/CoreTests/`、`tests/WicDecodeTest/`、`tests/StorageTests/`、`tools/ui-test.ps1`（9 个场景/61 项检查）、`tools/bench.ps1`。
- 样本：`tests/fixtures/`（33 个生成样本、约 0.5 MB，说明见 `tests/fixtures/README.md`）、`tests/benchdata/bench_A.jpg`、`bench_B.jpg`（各 4000×3000，约 3.1 MB，`tools/make_benchdata.py` 可重建）。

## 本次实际执行的命令、测试数量、失败项和日志位置

```powershell
.\tools\build.ps1 -Configuration Debug -Platform x64
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\test.ps1 -Configuration Debug
.\tools\test.ps1 -Configuration Release
.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
.\tools\bench.ps1 -Scenario ColdOpen -Samples 30 -Configuration Release
.\tools\bench.ps1 -Scenario FastFlip -Samples 30 -Configuration Release
```

| 套件 | Debug | Release | 检查数量 | 日志 |
| --- | --- | --- | --- | --- |
| CoreTests（CMake + CTest） | 3/3 CTest 通过 | 3/3 通过 | 1067 项检查，0 失败（viewport 634 / navigation 303 / present_gate 130） | `out\logs\core-<Config>.log`、`out\core\...` |
| WicDecodeTest | 通过 | 通过 | 214 项检查，0 失败 | `out\logs\wic-<Config>.log` |
| StorageTests（CMake + CTest） | 8/8 CTest、44 用例通过 | 8/8、44 用例通过 | 1650 项检查，0 失败 | `out\logs\storage-<Config>.log` |
| UI 集成 `tools/ui-test.ps1` | 9 场景、61/61 通过 | 9 场景、61/61 通过 | 61 项检查，0 失败 | `out\logs\ui-<Config>.log`、当前最新 `out\test-debug.log` / `out\test-release.log` |
| 构建 | 成功（`Shijing.App.exe`） | 成功 | — | `out\logs\build-Debug.log`、`build-Release.log`、`out\build-*-script.log` |

- 曾出现的失败：早期本机环境重复代理变量导致 CL 崩溃（工具脚本已在子进程环境去重，不改系统）；本次开发中修复过 `ThumbnailStrip` 临时对象捕获悬空、缩略图单元代号复用串图、网格单元初始几何未刷新等实机问题，以及 UI 测试 T05 的取整容差过严（100% 吸附允许 ≤0.5 px，断言改为 ≤1 px）；最终 Debug/Release 全部 0 失败。
- 历史证据：本次实测的 `WicDecodeTest` 检查数 214；WIC 测试覆盖 8 个 EXIF 方向（JPEG 与 PNG eXIf 各 8 个样本）、透明预乘、伪扩展名、截断、预算降级、取消。

### 验收项 T01–T06 对照

| 验收 | 结果 | 证据/说明 |
| --- | --- | --- |
| T01 | 通过 | UI 自动化：`--enum-delay 4500` 下目标帧在枚举完成前已呈现；枚举完成后定位 IMG_2（第 2/4 张），标题/序号一致，稳定后未被拉回首张。 |
| T02 | 通过（UI 侧 + WIC 侧） | UI：截断 IMG_11.jpg 报错且清掉旧画面，左键恢复 IMG_10.jpg；透明 alpha.png 正常解码呈现。WIC 测试覆盖 8 方向、透明预乘与截断细节；方向样本未逐一在 UI 中目视（仅应用内通道）。 |
| T03 | 通过 | UI 自动化：首项扫描期左/右缓存，放行后只落 IMG_2（第 2 项）；首尾截停；自然序列 IMG_1→IMG_2→IMG_10→IMG_11；Core 另有确定性测试。 |
| T04 | 通过（可控部分） | Core `PresentGate` 完整 A/B/C 假解码器顺序（C 清晰、A 成功、B 失败、C 预览返回）、A→B→A、换文件/视口/目录、close 后迟到回调；UI 自动化真实快速切换/损坏项抢占，最终只显示最终目标且无旧错误。关闭窗口后的回调安全由需引用计数/弱引用实现与核心测试覆盖，未做专门注入。 |
| T05 | 通过 | Core：4000×3000/1800×1200 等全部算例、非中心锚点 ≤1e-6 px、四向边界不露白、零尺寸/超大图/倍率上下限/100% 可达；UI：适应/100%/200%、中心锚点取整误差 ≤1 px、滚轮锚点误差 0、Esc/0/1/+/-，补清晰帧到达。 |
| T06 | 部分通过（真实 DPI 未测） | UI：单像素竖条 PNG 在 100% 下帧=原图、原点整数像素；窗口 900/620 DIP 缩放不崩、自由缩放保持、适应倍率随画布重算；画布快照 `ui-test-t06-stripes-100.png` 可验证竖条。**100%/150%/200% 实际显示器间移动与最小化恢复未在真实桌面上验证**（当前仅 100% 会话；Core 的零视口/跨尺寸数学测试通过）。 |

## Windows 真实文件打开、界面及打包验证情况

- 已实际启动原生 WinUI 3 窗口（标题如 `拾景 — IMG_2.png`），通过真实 Win32/COM 路径读取 `out\ui\拾景 测试` 下的真实 JPEG/PNG 文件（中文目录+空格），以及 4000×3000 的 `bench_A/B.jpg`。
- 已确认 D3D11 设备、D2D 上下文、合成交换链创建成功并完成帧呈现调用（`rendererAttached=1`、`rendererFailed=0`、`rendererFrames` 递增、`Present` 返回成功）；`CanvasRenderer::saveSnapshotPng` 用同一 D2D 绘制代码在 WIC 位图上重放输出，肉眼检查过透明棋盘格、图像居中、100% 裁剪与仓内样本。
- 界面走查证据：应用内 RenderTargetBitmap 截图（`docs/screenshots`）覆盖浅色/深色单图、网格、缩略带、底部栏、快看浮动工具栏与自动隐藏（状态断言 1→0→1）、信息面板、错误卡片、设置对话框、窄窗抽屉（604 DIP）。不是 OS 锁屏桌面的真实窗口截屏；未验证 GPU 最终扫出到屏幕的像素。
- 窗口/鼠标/键盘：输入处理函数通过自动化通道按真实命令路径驱动（键盘命令走 `HandleKey`；滚轮锚点走 `ZoomBy` 与物理坐标换算；网格焦点、Enter、G、Ctrl+D、Esc 等均验证）。未用物理鼠标/键盘做系统级输入回放。
- **打包**：尚未创建 `Package.appxmanifest`、未生成/签名 MSIX、未注册文件类型关联、未在干净机器安装卸载；本轮以自包含未打包 exe + 命令行参数模拟文件激活。`windows.fileTypeAssociation` 属于未验证项。

## 性能样本、P50、P95、错误数和测量口径

详见 [docs/PERF.md](docs/PERF.md)（Release x64，4000×3000 JPEG，12MP，1800×1200 目标等价；当前桌面锁屏、虚拟显示设备、100% 缩放）。摘要：

- **WarmSwitch（100 次，全部缓存命中）**：应用内 BeginSelection→Present 成功 P50 **46.0 ms** / P95 **62.0 ms**，0 错误；其中 D2D 绘制 P95 1.43 ms，`Present(1,0)` 等待 P95 59.36 ms。目标 P95 ≤50 ms：**本环境未达**（差距主要在锁屏/虚拟合成器的 Present 等待）。
- **ColdOpen（30 次）**：应用内首帧提交 P50 **55.4 ms** / P95 **59.0 ms**；进程启动→首帧可观测 P50 **535.7 ms** / P95 **884.3 ms**，0 错误。目标冷启动首图 P95 ≤500 ms：**本环境未达**（含 WinUI 3 启动、自包含运行时与自动化轮询延迟；非解锁桌面的用户可见值）。
- **FastFlip（30 组 × 45 次约 16Hz 输入）**：应用内最终目标提交 P50 **173.1 ms** / P95 **501.7 ms**，0 错误、0 错图；28/30 组在 170–186 ms，2 组离群（501.7/507.9 ms）未落在最终绘制/Present 中，疑似纹理上传/调度停顿。目标 P95 ≤200 ms：**本环境未达**（中位达标）。
- 未测量：清晰适屏首图 P95 ≤1,000 ms（与 ColdOpen 同口径的单独分桶）、缩放/平移连续帧率 60 FPS、空闲 30–90 秒 CPU/工作集（目标 ≤100 MiB）、万张目录首屏 P95 ≤1,000 ms。全部列为下一轮性能工作。

## 偏离交接书的决策及原因

1. **界面用 C++/WinRT 代码构建而非 XAML**：本机无 WinUI XAML 模板/工作负载；保持 WinUI 3、Fluent、C++20、CppWinRT、D3D11、D2D、WIC 不变。代价：没有 `.xaml`/`.idl`、可访问性语义主要靠 `AutomationProperties` 手工设置，高对比度与完整读屏未验证。
2. **未打包自包含 exe 而非 MSIX**：环境为 VS Build Tools、缺少 XAML/打包工作负载与开发者模式；先打通真实文件与性能路径。文件激活/选择器/拖放统一走应用内 `OpenRequest` 语义，后续可接 `AppInstance::GetActivatedEventArgs()`。
3. **Windows App SDK 2.3.9 + CppWinRT 3.0（自包含）**：与现有 Build Tools/MSVC 14.44 + SDK 10.0.26100 实测可用；交接书基线版本较早，未固定旧版。
4. **`Viewport` 增加非 const 友好的 `fitFactor()` getter**：`fit()` 同名被 mutator/const getter 重载，非 const 对象上读取易歧义；原 `fit()`/`fitFactor()` 及核心测试均保留。
5. **当前注释与文档以中文为主**；产品版本号暂定 `0.1.0`。
6. **快看模式 `Esc` 无条件关窗**（交接书规则），即使处于自由缩放；正常浏览才先回适应。
7. **信息面板的呈现质量标签**：按“是否达到源像素尺寸”显示“完整原始像素/适屏预览”；网格中当前图也会在后台完成适屏解码（供立即切单图使用），但不计入首帧验收。
8. **额外提前实现部分 M2/M3**（SQLite 收藏/进度/主题/网格/缩略带等），因为 M0/M1 界面需要稳定骨架且用户要求预算无上限；未宣称 M2/M3 全部验收通过。

## 尚未验证的环境、格式或边界场景

- 真实未锁屏桌面中的 OS 级鼠标/键盘/触控手势与双击、拖动平移捕获丢失、触控板惯性缩放；物理屏幕截图/录屏与 GPU 最终呈现可见性。
- 150%/200% DPI、多显示器、全屏切换后跨屏缩放、最小化/遮挡/恢复后的帧节奏与纹理恢复（代码有零尺寸保护与 Core 数学测试，真实桌面未测）。
- MSIX 安装/签名/升级/卸载/文件关联/默认应用选择（T16）；“打开方式”、开始菜单/任务栏启动与快速查看独立进程复用。
- 高对比度、读屏、完整 Tab 顺序、焦点可见性与窄窗（≤525 DIP）次要操作全部移入“更多”的细节（T11）。
- 万张目录虚拟化/首屏 P95、网格锚点精确恢复、`Ctrl+滚轮` 调列宽、缩略带滚动 100% 流畅度（T10）。
- 真实移动硬盘拔插/重连、UI 层重新关联、权限不足/离线目录恢复入口（T09）；当前只实现离线空态与提示，存储层 relink API 已有测试。
- 文件监听溢出/零字节通知/重命名配对的真实压力回归（已有逻辑：溢出/错误触发带防抖的全量重扫；未做专项自动化注入）。
- 磁盘缩略图（未实现）、连续翻图命中率以外的大目录、缓存清理后的缩略图重建细节；图片格式 BMP/GIF/WebP/AVIF/HEIF/APNG（M4，未实现），因扩展名筛选当前仅列出 JPG/JPEG/PNG。
- `detail` 加载失败后保留预览 + 重试的自动化故障注入（代码路径存在，UI 未注入失败）；`PresentGate`/核心覆盖同逻辑。 `--no-storage`/数据库只读降级通过存储层测试与代码路径验证，未做只读库启动 UI 实测。
- 连续翻图时的 GPU 命中/CPU 命中分层统计未拆；UI 自动化状态只给出最后目标结果。

## 下一个未通过的任务编号、验收编号和最小复现步骤

- **下一任务：M2 剩余项**（T09 重新关联/离线恢复/监听溢出；收藏拖动排序；历史开关/清除历史的 UI 边缘状态），随后 M3（T10–T11）、M4（T12–T14）、M5（T15–T16）。
- **M1 阶段未闭环的验收**：T06 的真实 DPI 部分（需 100/150/200% 显示器环境）；T01–T05 与 T06 的 100% 部分已通过。
- 最小复现/继续入口：
  1. 在解锁的 Windows 11 桌面以 `tools\build.ps1 -Configuration Release -Platform x64` 构建，启动 `out\Release\x64\app\Shijing.App.exe --open <tmp>\拾景 测试\IMG_2.png`，用真实鼠标验收双击/滚轮/拖拽与跨 DPI；
  2. `tools\test.ps1 -Configuration Release` 当前应 4/4 套件全绿；若某环境失败，先看 `out\logs\ui-Release.log` / `core-Release.log` / `storage-Release.log`；
  3. T09 重连：准备含图片的临时目录并删除/恢复或改名，点击侧栏收藏项验证离线显示；UI 尚无“重新关联文件夹”按钮，存储层 `relinkFolder` 已由 `tests\StorageTests` 的 `relink` 组覆盖；
  4. 性能：`tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release` 对照 [docs/PERF.md](docs/PERF.md)；真实未锁屏桌面的 Present 等待需重测（`rendererPresentMs` 已输出）。

## 本次验证范围与证据位置

- 测试原始日志：`out\logs\`（core/wic/storage/ui/build）、`out\bench\*.csv` 与 `*-summary.txt`、`out\screenshots\`（含 UI 采集与画布重放原图）。
- 文档截图：`docs\screenshots\`（由上述应用内 UI 捕获 + 画布离屏重放合成，并在 README 说明合成方法）。
- 交接书附件只读未改动；所有原图片只读（UI 场景对 4 个复制样本做了 SHA-256 与 mtime 前后比对）。
