# 拾景 · 第三轮「流光 Fluid Gallery」交接文档

> 交接时间：2026-12-31 · 版本：0.1.0（第三轮 UI/UX 重构）
> 详细实现说明：[FLUID_GALLERY.md](FLUID_GALLERY.md)；性能对照：[PERF.md](PERF.md)；验证记录：[PROGRESS.md](PROGRESS.md)。

## 0. 结论速览

- 已在原有 C++20 / C++/WinRT / WinUI 3 / Windows App SDK 2.3.9 工程内完成整套 UI/UX 重构，没有引入 Electron、WebView2 主界面、新框架或付费依赖；D3D11/Direct2D 原生画布、WIC 解码、虚拟化、缓存预算与 SQLite 存储保持原路径。
- 交付内容包括：统一设计系统（颜色/字号/圆角/间距/玻璃/断点/动效预设）；悬浮玻璃侧栏与三样式照片墙；沉浸单图、条件显示的边缘翻页按钮、自动沉浸、智能缩放控制岛与 HUD；动态磁吸胶片带与拖动扫图；原位展开/反向收拢共享元素转场；翻图位移/边界回弹/双击聚焦；玻璃检查器与真实 EXIF 元数据；分组设置面板与 `fluid.*` 持久化；智能环境光/影院/灯箱背景；欢迎页、拖放、延迟加载、错误卡、右键菜单、键盘与快捷方式。
- 验证：Release x64 构建成功；既有 4 个 CMake 套件全部通过；更新后的 UI 自动化 **23 场景 / 249 项全绿**；新增真实 `SendInput` 物理输入验收 **22/22 通过**（含真实鼠标悬停、拖动胶片带、连续帧截取转场）；额外人工运行态检查覆盖深浅主题、高对比度、极速/减少动态、窄窗 500/360 DIP、快看、偏好重启持久化、透明 PNG、动图、错误文件与环境光。
- 性能：WarmSwitch P95 **6.584 ms**、FastFlip P95 **6.665 ms**（均远低于 50/200 ms 目标；较第二轮基线略慢约 1–2 ms）；ColdOpen 应用内 BeginSelection→Present **79.967 / 92.371 ms**、进程入口→首帧 **297 / 375 ms**（≤500 ms 达标；外部自动化观测 540.792 / 611.080 ms，口径见 [PERF.md](PERF.md) 第三轮对照；全部场景无错图/错误）。新增性能开销与未测项已诚实记录。
- 真实界面截图见 `docs/screenshots/fluid/`；物理输入验收截图与连续帧见 `out/fluid-acceptance/`；本轮采集脚本：`tools/fluid-acceptance.ps1`、`tools/fluid-visual-common.ps1`。

## 1. 快速上手

```powershell
# 构建（仓库根目录）
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\build.ps1 -Configuration Debug   -Platform x64

# 运行
.\out\Release\x64\app\Shijing.App.exe --browser --dir "D:\Pictures\Trip"
.\out\Release\x64\app\Shijing.App.exe --browser --open "D:\Pictures\Trip\photo.jpg"
.\out\Release\x64\app\Shijing.App.exe --quick   --open "D:\Pictures\Trip\photo.jpg"

# 验证
.\tools\test.ps1 -Configuration Release
.\tools\ui-test.ps1 -Configuration Release
pwsh -File .\tools\fluid-acceptance.ps1 -Configuration Release -PhotosDir out\ui\fluid-photos
Get-Content out\logs\ui-Release.log -Tail 8
```

说明：`tools\fluid-acceptance.ps1` 默认使用 `out\ui\fluid-photos`（若不存在回退 `tests/fixtures`）；`out\ui\fluid-photos` 是本轮验证时由 Lorem Picsum/Unsplash 公共测试照片与项目 fixtures 准备的本地相册（不进源码仓库、不随安装包分发），用于让截图与实机验证包含真实摄影内容。脚本通过 `SendInput` 发送真实鼠标/键盘输入，并临时将应用窗口置顶后 `CopyFromScreen` 截屏。

## 2. 交付范围清单

| 需求域 | 落地内容 | 主要位置 |
| --- | --- | --- |
| Phase 1 设计系统 | 浅/深/高对比调色板、`bg:glass/glasssoft/glasssolid` 角色、AcrylicBrush 工厂与实体降级、Typography 等宽数字、圆角/间距/断点 Token、MotionProfile 三预设与时长缩放、`reduceMotion`/系统动画检测 | `Ui/Theme.*`、`Ui/FluidDesign.*`、`Ui/Ui.cpp` |
| Phase 2 外壳与照片墙 | 悬浮玻璃侧栏（218 默认、184–320 可调、真实文件夹封面、轻量选中底板）、顶栏胶囊与图库操作组、三样式虚拟化照片墙、悬停放大/渐变/文件名上浮、细焦点环、Ctrl+滚轮指针锚定密度、220ms 重排补间、断点 1440/1100/800/600/400 | `FluidChromeUi.cpp`、`Widgets/ImageGrid.*`、`MainWindowLibrary.cpp`、`MainWindowUi.cpp` |
| Phase 3 沉浸单图与快看 | 无固定侧栏/底栏；顶部左/中/右悬浮胶囊；左右按钮仅边缘/键盘出现；自动沉浸 2/4/8/永不；智能控制岛悬停展开滑杆、点击展开倍率菜单（含自定义）；滚轮 HUD 800ms；快看单胶囊工具栏 1.8s 隐藏与 B 临时胶片带 | `FluidChromeUi.cpp`、`MainWindowMotion.cpp`、`MainWindowUi.cpp` |
| Phase 4 核心标志性交互 | 原位展开（330ms）与反向收拢（290ms）共享元素覆盖层 + 真实画布无缝交接；翻图 4% 位移/淡入 160ms；首尾 8 DIP 回弹；双击聚焦/再双击适应 230ms；拖拽平移直接跟手；胶片带 Dock 波浪、居中吸附、拖动扫图+120 DIP 预览；动画使用最新票据/Stop 旧动画，不排队 | `MainWindowTransitions.cpp`、`Widgets/ThumbnailStrip.*`、`MainWindowInput.cpp` |
| Phase 5 辅助体验 | 右侧玻璃检查器（点击复制、跟随切换/网格焦点、窄窗底部抽屉）；分组设置与 16 个 `fluid.*` 键持久化；环境光/影院/灯箱/中性背景；欢迎页叠层照片卡与最近封面；拖放遮罩/玻璃卡；100ms/120ms 加载延迟；错误卡；右键菜单；新快捷键 B/H/Ctrl+, | `FluidChromeUi.cpp`、`MainWindowTransitions.cpp`、`MainWindowLibrary.cpp`、`Rendering/CanvasRenderer.*`、`Imaging/PhotoMetadata.*` |
| Phase 6/7 体验、性能、验收 | 真实物理输入验收脚本；逐项状态/截图验证；性能对照；文档与截图归档 | `tools/fluid-acceptance.ps1`、`docs/FLUID_GALLERY.md`、`docs/PERF.md`、`docs/screenshots/fluid/` |

## 3. 架构与关键设计

### 3.1 新增/重构模块
- `FluidChromeUi.cpp`：全新界面的声明式构建（约 1,500 行），取代旧 `BuildUi` 控件树；原 `MainWindowUi.cpp` 收缩为“主题/响应式/状态辅助”。
- `MainWindowMotion.cpp`：偏好读写、动效/环境光/自动沉浸/侧边导航/控制岛/HUD/缩放补间、网格样式与胶片带控制。
- `MainWindowTransitions.cpp`：共享元素转场、翻图/回弹、检查器滑入、检查器字段、元数据异步请求、欢迎页最近封面、拖放层。
- `Widgets/ImageGrid.*` / `Widgets/ThumbnailStrip.*`：重写虚拟化与交互动效；接口兼容旧调用并新增 size/style/cellRect/thumbnailOf/aspectOf 等。
- `Rendering/CanvasRenderer.*`：环境光边缘采样、D2D 线性渐变背景、CanvasBackdrop 枚举；**关键修正**：Fit/Detail 缩小帧现在按源像素矩形铺满，解决大图（如 1600×1200 在 1748×1128 视口）只绘到部分区域而露底的问题。
- `Imaging/PhotoMetadata.*`：WIC EXIF/XMP/ICC 只读元数据读取，后台线程调用。
- `MainWindow.h` 新增 UI 字段/状态；`MainWindow.cpp/Input/Library/Automation` 做接线与小范围替换；`Widgets/Thumbnail.h` 的 `ThumbnailCallback` 增加 `double aspect`（所有调用方已更新）。

### 3.2 关键状态与不变量（改动不得破坏）
1. **票据优先**：`PresentGate`、`selectionSerial_`、`ticket`、`folderSerial_`、`alpha` 逻辑保持原样；新动画仅改变 `pendingFlipDirection_`、`chromeVisible_`、转场状态等视图层变量，从不提前提交/覆盖帧。
2. **画布坐标**：`Viewport.scale` 仍是源像素→画布物理像素；`BuildRenderView()` 的 `imageW/H` 为源尺寸，CanvasRenderer 以源像素矩形为 DrawBitmap 目标；100% 像素对齐与指针锚点由 Core 原算法保证。
3. **扫描未完成**：保持“扫描期不显示临时总数、方向键排队只落在最终目标”的既有逻辑（本次未改导航核心）。
4. **原图只读**：无任何写回图片目录路径；新文件夹封面/元数据/缩略图仍只读，缓存仍只写 `%LOCALAPPDATA%\Shijing\thumbnails`。
5. **数据库兼容**：不新增表/迁移；新设置全部走 `setting(key,value_json)` 通用键值，旧库可逆、缺失回退；既有 StorageTests 未改动。
6. **缓存/预算**：FrameCache 64 MiB、磁盘缓存 512 MiB、预读 128 MiB BudgetTracker、Detail 128 MiB 均未改；环境光只复用现有帧像素作一次 ≤2688 像素的边缘采样，不额外解码高清图。
7. **回调失效**：网格/胶片带 generation + 异步缩略图回调仍只更新当前代号；转场用 `transitionSerial_` 拒绝迟到 Storyboard Completed。

### 3.3 共享元素转场流程
- 打开：`OnGridOpen(index)` → `StartOpenFromGrid`：读取 `cellRectOf/thumbnailOf/aspectOf` → 设覆盖层起点/终点与 Clip 圆角 7 → 同时淡出网格/侧栏、隐藏 chrome、`BeginSelection`（旧画面仍在画布底层，迟到结果由 gate 拦截）→ 展开完成且帧到达（或失败）后 `CompleteTransition(true)` 隐藏覆盖层、显示 chrome、重新呈现画布。
- 返回：`SetGridMode(true)` → `StartCloseToGrid`：从当前 fit 图像矩形（非 fit 则直接淡入网格降级）动画到目标单元矩形，网格/侧栏从 0 淡入；完成后清理覆盖层、聚焦该单元。返回目标始终是“当前选中项”在网格中的位置（例如第 28 张打开浏览到第 63 张，返回收拢到第 63 张的单元）。
- 中断：Esc/再次按键/双击/切换目标时 `CancelTransitionStoryboard()` + 新状态；`suppressTransition_` 用于 Esc 中途返回直接落网格；若目标单元/缩略图不可用或处于自由缩放，则自然降级为淡入淡出。
- 覆盖层是短生命周期 XAML 元素（同一实例复用，不创建图片副本）；动画结束后清空 Source/隐藏，不长期持有大图。

### 3.4 动效与自动沉浸
- 统一 `MotionProfile{preset, reduce}`，`durationMs` 对灵动 ×1.08、极速 ×0.55、减少动态时非必要动画→0/60ms。
- 自动沉浸由一次性 `chromeTimer_` 驱动（默认 4s，可设 0=永不）；`ChromeInteractionHold()` 汇总 dialog/moreMenu/zoomMenu/滑杆展开/dragging/chromeHover/keyboardFocus；菜单关闭、离开控件、拖动结束会重新起算。
- 侧边翻页按钮独立由 `sideNavVisible_` 控制：指针进入左右 120 DIP 或键盘唤醒/焦点进入时出现，鼠标回中即淡出；隐藏时 `IsHitTestVisible=false`。
- 倍率 HUD 每次缩放创建一次性 800ms 定时器 + 180ms 淡出，不占用长期定时器；快速滚轮只重置最新一次。
- 胶片带/网格重排/环境光/缩放补间等仅在需要时运行 DispatcherQueue 定时器或 Storyboard，空闲停止。

## 4. 验证矩阵（最终）

| 验证 | 结果 | 证据 |
| --- | --- | --- |
| Release x64 构建 | 成功（0 error） | `out/logs/build-Release-final.log` |
| Debug x64 构建 | 成功（0 error） | `out/logs/build-Debug-final.log` |
| CoreTests | Release / Debug 均 1095 checks 通过 | `out/logs/core-Release.log`、`core-Debug.log` |
| WicDecodeTest | Release / Debug 均 506 checks 通过 | `out/logs/wic-Release.log`、`wic-Debug.log` |
| StorageTests | Release / Debug 均 8/8 CTest、44 用例 / 1650 checks 通过 | `out/logs/storage-Release.log`、`storage-Debug.log` |
| CacheTests | Release / Debug 均 18 tests / 789 checks 通过 | `out/logs/cache-Release.log`、`cache-Debug.log` |
| UI 自动化（更新后） | Release / Debug 均 23 场景 / 249 项通过 | `out/logs/ui-Release.log`、`ui-Debug.log` |
| 物理输入验收 | 22/22 通过；失败事件后连续 20 次完整运行 22/22（含 3 次最终无日志构建） | `out/fluid-acceptance/`、`out/fluid-acceptance-ok/`、`out/logs/fluid-accept*.txt`、`tools/fluid-acceptance.ps1` |
| 窗口关闭与安装/卸载 | 欢迎页/单图/网格/快看关闭耗时 187–208 ms（修复前约 10 秒）；Setup 安装→校验→启动→卸载 29/29 | `out/logs/setup-build-final.txt`、`out/logs/setup-test-final.txt` |
| 实机截图 | 覆盖浅/深照片墙、悬浮侧栏、单图工具栏/沉浸、胶片带、控制岛、快看（就绪/自动隐藏/胶片带/转入图库）、检查器、设置、窄窗、全屏、欢迎页、透明图、动图、加载失败、环境光/高对比度、展开/收拢连续帧 | `docs/screenshots/fluid/`（39 个文件）、`out/fluid-acceptance/`、`out/fluid-shots/` |
| 性能对照 | WarmSwitch/FastFlip/ColdOpen 实测对比；数据与口径见 `docs/PERF.md` | `out/bench/*.csv` |
| 旧 UI 测试调整 | 三处断言按新规范更新（色值、单图 Tab 下一焦点、设置 Tab 上限），未削弱原验证目标 | `tools/ui-test.ps1` diff |

## 5. 已知限制与未验证项（诚实披露）

1. **触控板/触屏捏合**：未实现触控板横向翻图/捏合/双指平移；触屏只有单指滑动翻页与指针输入；真实触控板/触屏未测（无硬件）。
2. **拍摄信息两字段**：使用 Pillow 生成的 EXIF 样张验证到日期/相机/镜头/ISO/色彩空间/位深，曝光时间与光圈在应用状态中为空（未伪造显示）；`PhotoMetadata` 独立测试读到时，仍需用真实相机原图复测该两项。
3. **侧栏选中底板连续滑动**、**全屏 280–350ms 自绘补间**、**胶片带拖动速度加速**未实现（全屏使用 AppWindow 原生切换；胶片带为 1:1 拖扫，首尾/长目录用点击、键盘或网格定位）。
4. **真实多显示器跨 100/150/200% DPI 移动、120/144Hz 高刷新率、DWM/ETW/录屏屏幕可见帧率**未测；本机为单虚拟显示适配器 150% DPI。物理输入验收提供的是应用内状态 + CopyFromScreen 连续帧，不是 DWM 帧统计。
5. **真实 Narrator 与系统高对比度开关**未人工复验；高对比度通过既有 SPI 检查与自动化模拟测试（`set_high_contrast`）覆盖。
6. **性能回归**：WarmSwitch/FastFlip/ColdOpen 较第二轮略慢（见 PERF），仍满足既定目标；ColdOpen 启动主因是新增 XAML 控件树与 AcrylicBrush 创建，已做调色板签名复用优化，如继续优化可延后构建检查器/倍率菜单或进一步减少启动时玻璃控件。
7. **外围素材与打包**：真实验收用的摄影图片仅在工作区 `out/ui/fluid-photos` 中作为本地测试素材（Lorem Picsum/Unsplash 公开图），不随安装包分发。本轮已用最终 Release 重新生成 Setup EXE（16.27 MB，SHA256 `DDEAEBA5…BF0F08E`）与签名的 MSIX（25.03 MB，SHA256 `16899538…D51F2`）；Setup 实测安装→启动→卸载 29/29。MSIX 的管理员安装/文件激活/升级/卸载仍受当前会话权限限制（需管理员信任证书），本轮未重新尝试安装。
8. **未闭环的瞬态验收异常**：收尾时曾出现 1 次首步失败——单击正确选中第 3 张后，双击未进入单图且自动化状态显示 `grid=1, selectedIndex=14, presentedName=alpha.png`。随后临时日志显示正常路径 `GridClick/DoubleTapped/StartOpenFromGrid` 索引均为 2；日志已移除；失败后累计连续 20 次完整验收 22/22（17 次带日志构建 + 3 次最终无日志构建）、12 次隔离复现通过。根因未定位，保留为偶发风险记录于 `PROGRESS.md`。

## 6. 数据与安全
- 仍为纯本地离线应用：无账户、无网络请求、无上传、无遥测。SQLite 与缩略图缓存仅位于用户 `LOCALAPPDATA\Shijing`；`--no-storage` 下不写数据库、不写缓存。
- 本轮新增的文件只涉及源码、测试/验证脚本、文档与 `out/` 下未跟踪的产物；未提交、未推送远程、未修改用户未跟踪的 `docs/UI&UX设计.md`。

## 7. 后续建议优先级
1. 用真实相机原图复核并修正 EXIF 曝光时间/光圈读取；
2. 实现触控板/触屏手势（使用原生 Pointer/Manipulation 事件，不拦截系统手势）；
3. 启动路径懒构建检查器/倍率菜单，继续压缩 ColdOpen；
4. 增加全屏淡入过渡与侧栏选中底板滑动；
5. 在真实多显示器/高刷桌面录制屏幕可见帧与录制转场，补充 DWM 帧统计。
