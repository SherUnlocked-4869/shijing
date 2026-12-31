# 拾景 · 流光 Fluid Gallery · Windows 11 本地图片查看器

> 仓库：<https://github.com/SherUnlocked-4869/shijing> · 分支：main · 版本 0.1.0 · **第三轮 UI/UX 重构「流光 Fluid Gallery」已完成**。
> 第三轮实现与验收：[FLUID_GALLERY.md](docs/FLUID_GALLERY.md) · 交接：[HANDOFF_ROUND3_UI.md](docs/HANDOFF_ROUND3_UI.md) · 性能：[PERF.md](docs/PERF.md) · 第二轮历史交接：[HANDOFF.md](docs/HANDOFF.md) · 可选 MSIX 安装说明：[MSIX.md](docs/MSIX.md)。

拾景是一个原生 Windows 11 本地图片查看器。第三轮将整个应用重构为“照片优先”的沉浸式本地相册：悬浮磨砂侧栏与三样式照片墙；双击照片原位展开、反向收拢回当前浏览位置；沉浸单图里工具自动退场，鼠标靠近底部时浮现玻璃控制岛与动态磁吸胶片带，胶片带可悬停波浪放大、按住左右拖动扫图；控制岛悬停展开缩放滑杆、点击展开倍率菜单；右侧玻璃检查器展示真实 EXIF 信息；分组设置即时预览并持久化；支持智能环境光、快看单工具栏、欢迎页、拖放与错误状态。底层仍是 C++20 / C++/WinRT / WinUI 3 / D3D11+Direct2D 原生画布，WIC 解码、虚拟化、缓存预算、SQLite 与本机隐私边界保持不变，不上传图片，不修改原文件。

![沉浸单图 · 流光](docs/screenshots/fluid/fluid-viewer-immersive.jpg)

| 浅色照片墙 | 深色照片墙 |
| --- | --- |
| ![浅色照片墙](docs/screenshots/fluid/fluid-grid-light.jpg) | ![深色照片墙](docs/screenshots/fluid/fluid-grid-dark.jpg) |

| 动态磁吸胶片带与拖动扫图 | 快看模式（单玻璃工具栏） |
| --- | --- |
| ![胶片带](docs/screenshots/fluid/fluid-filmstrip-drag.jpg) | ![快看](docs/screenshots/fluid/fluid-quick.jpg) |

## 第三轮 · 流光 Fluid Gallery（已完成）

- **设计系统**：浅/深/高对比调色板（#F5F5F7 / #161618 / #EEEEF0 等）、AcrylicBrush 玻璃与实体降级、圆角/间距/断点/字体 Token、Segoe Fluent Icons 线性图标、三套动效预设（灵动/均衡/极速）与减少动态/跟随系统设置。
- **Gallery**：悬浮磨砂侧栏（默认 218 DIP、184–320 可调、真实文件夹封面、离线重连）；沉浸/原始比例/文件三种虚拟化网格；悬停微放大+渐变+文件名上浮；选中细焦点环；Ctrl+滚轮以指针为锚点调密度并平滑重排。
- **Viewer**：无固定侧栏/底栏；顶部左/中/右玻璃胶囊；边缘条件显隐的翻页圆钮；智能控制岛（悬停展开滑杆、点击展开倍率菜单+自定义 10–800%）；滚轮指针锚点缩放 + 800ms 倍率 HUD；双击以点击点聚焦/再双击适应；自动沉浸与鼠标移动恢复；首尾 8 DIP 回弹。
- **核心转场**：网格↔单图共享元素原位展开/收拢（330/290ms，XAML 短生命周期覆盖层 + 原生画布无缝交接；可中途打断、失败降级）；翻图 4% 位移/淡入；胶片带 Dock 波浪放大、当前居中/首尾停靠、按住左右拖动扫图（120 DIP 浮动预览，onScrub 实时刷新主画布，松开吸附）。
- **Quick Look**：无侧栏/无品牌/无永久胶片带，单个底部玻璃工具栏，1.8 秒自动隐藏，B 按需展开胶片带，“在图库中打开”保留当前文件与位置。
- **辅助体验**：右侧玻璃信息检查器（真实 EXIF/ICC/位深/动画/受限预览，点击复制，网格焦点跟随，窄窗底部抽屉）；双栏分组设置即时生效并持久化（fluid.* 键，不改 SQLite 模式）；环境光/影院/灯箱/中性背景；原创叠层欢迎页+最近封面；拖放/延迟加载/错误卡/右键菜单/微交互；新增 B、H、Ctrl+, 快捷键。
- **验证**：Release/Debug 构建；Core/WIC/Storage/Cache 套件全绿；更新后的 UI 自动化 **23 场景 / 249 项全绿**；新增 tools/fluid-acceptance.ps1 真实 SendInput 鼠标键盘验收 **22/22**；实机截图见 [docs/screenshots/fluid/](docs/screenshots/fluid/)；详情与已知限制见 [FLUID_GALLERY.md](docs/FLUID_GALLERY.md)。

## 本轮能力

- **真实文件打开**：命令行参数（等价外部文件激活）、打开图片/文件夹选择器、拖放单文件/多文件/文件夹；MSIX 文件激活入口（AppLifecycle `IFileActivatedEventArgs`）已实现并打进签名包（安装验证见限制）；先解码并显示目标帧，再后台枚举同目录，显式目标不会被枚举结果抢走。
- **多格式解码**：按文件内容嗅探 JPG/JPEG/JPE/JFIF、PNG、BMP/DIB、GIF、TIFF、ICO、WebP、AVIF、HEIF/HEIC/HIF。WIC 后台解码，EXIF 方向 1–8（JPEG/PNG/TIFF/WebP 等）转正，透明预乘 BGRA，截断/损坏文件给出可解释错误并允许继续翻页；JPG/PNG 保留容器级完整性校验。
- **动画播放**：GIF、动画 WebP、APNG 自动播放（GIF/WebP/APNG 容器解析与逐帧 disposal/blend 合成由自研实现完成，WIC 提供单帧像素解码）；底栏/快看浮动工具栏播放暂停按钮、`Space` 快捷键、`anim_seek` 自动定位；`loopCount=0` 无限循环、`>0` 播完总次数停在末帧；APNG 默认图参与/不参与两种策略；切图/进网格/关闭取消在途帧不串图；播放期间保持活跃，暂停 30 秒后可空闲降内存。
- **原生画布**：Direct3D 11 + Direct2D `SwapChainPanel`；纹理一次上传，平移/缩放只更新变换；透明底纹由画布内绘制；设备失败自动恢复（含测试注入）并回退 XAML 兼容显示。
- **缩放与平移**：物理像素计算；适应倍率与居中；100% 像素对齐；指针锚点滚轮缩放；双击/`1` 切换实际大小；拖拽平移且不露白；小图/超大图边界夹紧；`0`、`+`、`-`、Esc 行为符合交接书；**PerMonitorV2 高 DPI**（150% 实测画布 1472×867 物理像素，CompositionScale=1.5）。
- **浏览**：自然排序（`IMG_2` 在 `IMG_10` 前）、名称/修改时间/大小升降序、首尾停住不回绕、扫描期方向键缓存并只在最终目标上落图；`FileIdBothDirectoryInfo` 批量枚举（万张目录应用内枚举 P50 71ms），保留旧枚举回退。
- **结果一致性**：`PresentGate` 票据校验 + 每次选图递增代号；迟到成功/失败/预览均不能覆盖当前图；补清晰图失败保留预览并提供重试；文件监视刷新时保持当前文件身份与旧画面；动画帧使用视图票据序列化，旧帧被拦截。
- **界面**：悬浮磨砂侧栏（默认 218 DIP、184–320 DIP 可拖拽调宽并持久化）、收藏离线“重新关联…”（保持目录 ID/进度、冲突不合并）、收藏拖拽排序与上移下移、最近访问、虚拟化胶片带与三样式网格（可见行 ±2）、网格锚点按相对路径精确恢复、800 DIP 以下侧栏转抽屉、600 DIP 以下检查器转底部抽屉（500/360 DIP 已实测）、`Ctrl+滚轮` 调列宽、检查器跟随网格焦点、空态/错误态/加载提示、全屏、Toast、快看工具栏自动隐藏、高对比度调色板（系统高对比度优先）、Tab/Shift+Tab 焦点顺序、对话框焦点约束、读屏 Automation 名称。
- **持久化**：SQLite 3.55（001 迁移逐字建表）保存收藏、别名、置顶、排序、浏览进度、设置；`historyEpoch` 防旧写入复活历史；关闭/清除历史不影响收藏与独立进度；`--no-storage` 不写数据库也不写磁盘缩略图缓存。
- **缓存与预算**：CPU 帧缓存 64 MiB LRU（FrameCache）；磁盘缩略图缓存 512 MiB（临时文件 + 原子替换、CRC 校验、损坏清理、LRU 淘汰、设置内开关/占用/清空、`%LOCALAPPDATA%\Shijing\thumbnails`，绝不写图片目录）；预读在途预算 128 MiB（BudgetTracker，超限跳过预读）；GPU 细节帧预算 128 MiB（Detail `maxOutputPixels=33.5M`，超大图降级 `limitedPreview` 并在信息面板标注）；空闲 30 秒裁剪帧/内存缩略图缓存并修剪工作集。
- **主题**：跟随系统/浅色/深色；画布透明底纹棋盘格/白/黑；设置即时生效并持久化。
- **打包**：`tools/package.ps1` 生成自包含 MSIX（staging 复制应用目录 + VC++ 运行库 + `resources.pri` + `AppxManifest.xml`，makeappx 打包，自签 CN=ShijingDev 签名），声明 `.jpg/.jpeg/.png` 文件关联，不改系统默认应用；文件激活代码在打包进程生效。管理员验收命令见 [docs/MSIX.md](docs/MSIX.md)。

### 已确认的交互细节

- 快看模式无侧栏、无永久缩略带，底部为单胶囊浮动工具栏；指针静止 1.8 秒后隐藏，移动或按键即恢复，打开菜单/拖动期间不隐藏；`B` 可按需展开胶片带。
- 正常浏览：`Esc` 依次关闭倍率菜单 → 信息检查器 → 退出全屏 → 中断转场/从网格进入的单图返回网格 → 自由缩放回适应；快看模式依次关闭信息/全屏后再关窗。
- 文本编辑/模态对话框打开时不触发主快捷键；模态内 `Esc` 关闭对话框；Tab 在对话框内循环，关闭后焦点回主区域。
- 首尾越界时按钮同步禁用；损坏文件错误页提供「上一张 / 下一张」与重试可达路径。
- 动画：`Space`/按钮切换播放暂停；播放中缩放需清晰帧时按 Detail 预算解码；网格/缩略带只用首帧；暂停后才允许空闲裁剪。

## 构建

### 环境

- Windows 11 x64（本机实测：Windows 11 家庭版中文版 10.0.26300，16 逻辑核 / 15.7 GB，当前显示 2240×1400 @150%）。
- Visual Studio 2022 Build Tools 17.14（MSVC 14.44 / v143；无需 Visual Studio IDE 或 WinUI 项目模板）。
- Windows SDK 10.0.26100.0（含 makeappx.exe / signtool.exe），CMake ≥ 3.20，PowerShell 7（`pwsh`）。
- 首次还原需要访问 NuGet：`Microsoft.WindowsAppSDK.WinUI 2.3.9`、`Foundation 2.3.12`、`Base 2.0.4`、`DWrite 2.1.0`、`WebView2 1.0.3719.77`、`CppWinRT 3.0.260818.1`、`Windows.SDK.BuildTools 10.0.28000.2705`。应用自包含 Windows App Runtime。
- 系统 WIC 编解码器：Windows 11 自带 JPEG/PNG/BMP/GIF/ICO/TIFF；本机另有 Microsoft Webp Decoder 与 Microsoft HEIF Decoder（AVIF/HEIC；HEIC 需系统 HEIF 图像扩展与 HEVC 视频扩展）。**应用不捆绑 libwebp/libavif/libheif**；缺少对应系统编解码器时返回可解释的 `UnsupportedFormat`。组件清单见 [docs/THIRD_PARTY.md](docs/THIRD_PARTY.md)。
- 测试/样本：`tools/make_samples.py`、`tools/make_benchdata.py`、`tools/make_large_image.py`（仅生成样本时用 Python；应用运行不依赖 Python）。

### 命令（仓库根目录）

```powershell
.\tools\build.ps1 -Configuration Debug -Platform x64
.\tools\build.ps1 -Configuration Release -Platform x64
.\tools\test.ps1 -Configuration Debug          # Core + WIC + Storage + Cache + UI 集成
.\tools\test.ps1 -Configuration Release

# 专项验收/压测（不纳入默认 test.ps1）
.\tools\fluid-acceptance.ps1 -Configuration Release        # 流光真实鼠标/键盘验收（悬停/转场/胶片带拖动/缩放）
.\tools\desktop-acceptance.ps1 -Configuration Release   # 真实 OS 窗口截屏 + 物理输入/DPI
.\tools\stress-test.ps1 -Configuration Release           # 10000 张目录 20 轮
.\tools\m5-resilience-test.ps1 -Configuration Release   # 存储损坏/不可用、历史、多窗口
.\tools\m5-device-loss-test.ps1 -Configuration Release  # 设备丢失注入恢复
.\tools\large-image-test.ps1 -Configuration Release      # 20000×20000 预算降级
.\tools\perf-extra.ps1 -Configuration Release            # 空闲 CPU/内存与交互渲染节奏
.\tools\bench.ps1 -Scenario WarmSwitch -Samples 100 -Configuration Release
.\tools\bench.ps1 -Scenario ColdOpen   -Samples 30  -Configuration Release
.\tools\bench.ps1 -Scenario FastFlip   -Samples 30  -Configuration Release

# Setup 安装包（NSIS，按当前用户安装，无需管理员/UAC；实机安装用）
.\tools\build-setup.ps1 -Configuration Release -Version 0.1.0
.\tests\setup-test.ps1

# MSIX 打包（默认自签；管理员运行 msix-test 才能完成安装/升级/卸载）
.\tools\package.ps1 -Configuration Release -Version 0.1.0.0
.\tests\msix-test.ps1 -Configuration Release
```

输出：`out\<Configuration>\x64\app\Shijing.App.exe`（自包含目录，可直接运行）。构建日志写入 `out\logs\build-<Configuration>.log`。

> 本机环境说明：进程环境同时含有大小写重复的代理变量（`NO_PROXY`/`no_proxy` 等），会让 MSVC 的 `CL` 任务报 MSB6001。`build.ps1` 只在启动 MSBuild 的子 `cmd` 中清空这些变量副本；测试脚本通过去重后的子进程环境调用 CMake/MSBuild，不修改系统或用户环境。

## 安装（Windows Setup · 实机安装推荐）

直接双击 `out\setup\Shijing-Setup-0.1.0-x64.exe`（第三轮最终重打包，约 16.27 MB，SHA-256 `DDEAEBA5…BF0F08E`）：按当前用户安装到 `%LOCALAPPDATA%\Programs\Shijing`，**无需管理员权限/UAC/证书信任**；自带 VC++ 运行库；创建开始菜单快捷方式与卸载项；可选桌面快捷方式；可选把拾景加入 JPG/PNG/GIF/WebP/AVIF/HEIF/BMP/TIFF/ICO 等图片的“打开方式”（不修改默认图片查看器）；卸载保留 `%LOCALAPPDATA%\Shijing` 下的收藏/历史/缩略图缓存。`tests\setup-test.ps1` 已实际验证静默安装→校验文件/注册表/快捷方式→启动已安装程序→静默卸载清理，**29/29 通过**。详细说明与静默参数见 [docs/INSTALLER.md](docs/INSTALLER.md)。

MSIX 作为可选分发格式仍保留（`docs/MSIX.md`）；其实际安装需管理员信任证书，本会话未完成。

## 运行

```powershell
# 浏览模式：恢复上次文件夹；没有历史则显示引导页
.\out\Release\x64\app\Shijing.App.exe --browser

# 打开指定文件夹（首次默认网格），或显式打开图片（单图，优先于历史位置）
.\out\Release\x64\app\Shijing.App.exe --browser --dir "D:\Photos\Trip"
.\out\Release\x64\app\Shijing.App.exe --browser --open "D:\Photos\Trip\IMG_2.png"

# 快看模式（模拟资源管理器/“打开方式”传入文件）
.\out\Release\x64\app\Shijing.App.exe --quick --open "D:\Photos\Trip\IMG_2.png"
.\out\Release\x64\app\Shijing.App.exe "D:\Photos\Trip\anim.gif"   # 位置参数文件默认快看
```

支持的启动参数：`--browser`、`--quick`、`--open <file>`（可重复）、`--dir <folder>`、`--no-storage`（不读写数据库/磁盘缩略图缓存）、`--enum-delay <ms>`（测试）、`--automation <dir>`（UI 测试通道，默认关闭）。数据位置：`%LOCALAPPDATA%\Shijing\library.db` 与 `%LOCALAPPDATA%\Shijing\thumbnails`。不会写入图片所在目录；不带 `--automation`/`SHIJING_LOG` 时不写额外日志。

### 快捷键

| 输入 | 单图 / 快看 | 网格 |
| --- | --- | --- |
| `←` `→` | 上一张 / 下一张，首尾停住 | 左右移动焦点 |
| `↑` `↓` | — | 上下移动焦点（按行） |
| `Home` `End` | 第一张 / 最后一张 | 首项 / 末项 |
| `Enter` | — | 打开焦点项并回单图 |
| `G` | 原位展开/收拢切换网格与单图 | 回单图（当前选中项不变） |
| `B` | 显示/隐藏底部胶片带（快看按需展开） | — |
| `H` | 显示/隐藏全部辅助界面（自动沉浸/唤醒） | — |
| `1` / 双击图片 / 点击倍率 | 适应 ↔ 100% | — |
| `0` / 点击「适应」 | 适应并居中 | — |
| `+` / `-` / 滚轮 | 以指针或中心缩放；`+/-` 步进 1.3 倍 | `Ctrl+滚轮` 调列宽 96–280 DIP |
| `Space` | 播放 / 暂停 GIF/WebP/APNG 动画 | — |
| 左键拖动 | 图片溢出时平移，失去捕获立即结束 | 网格滚动不触发翻图 |
| `Tab` / `Shift+Tab` | 在可交互控件间移动焦点（对话框内循环） | 同左 |
| `Ctrl+O` / `Ctrl+Shift+O` | 打开图片 / 打开文件夹 | 同左 |
| `Ctrl+D` | 收藏 / 取消收藏当前真实目录（临时列表禁用） | 同左 |
| `Ctrl+,` | 打开设置 | 同左 |
| `I` | 图片信息检查器（点击字段复制；网格模式跟随焦点项） | 同左 |
| `F11` | 全屏 / 退出全屏 | 同左 |
| `F5` | 重新枚举并核实版本 | 刷新后保持焦点位置 |
| `Esc` | 关倍率菜单 → 关信息 → 退全屏 → 中断转场/返回自适应（从网格进入时回到网格）；快看依次关闭信息/全屏后关窗 | 关信息 → 退全屏 → 打开选中项/返回 |

## 测试与验收

`tools\test.ps1` 依次运行 5 个套件（Debug/Release 均通过）：

1. **CoreTests**（纯 C++20 / CMake）：`PresentGate` A/B/A、视口 T05、自然排序、T03 导航/扫描期按键、文件版本、扩展名列表；**1095 项检查**。
2. **WicDecodeTest**：8 方向 JPEG/PNG、透明预乘、伪扩展名、伪/截断/坏块、预算/取消，新增 BMP/ICO/GIF/TIFF/WebP/AVIF/HEIC 静图与 GIF/WebP/APNG 动画逐帧合成/时长/循环/海报策略/Fit 缩放；**506 项检查**。
3. **StorageTests**：迁移 001 逐字校验、约束、WAL、收藏/别名/置顶/重排、进度新旧写入、关闭/清除历史与纪元、重连、Unicode；**44 用例 / 1650 项检查**。
4. **CacheTests**：磁盘缩略图缓存原子替换/校验和/损坏删除/LRU/禁用启用/清空/扫描/并发，FrameCache LRU，BudgetTracker，空闲策略；**18 tests / 789 checks**。
5. **UI 集成**（`tools\ui-test.ps1`）：启动真实 WinUI 3 窗口，自动化通道驱动；**23 个场景 / 249 项检查**（T01–T06、T07–T12 M2/M3 收尾、T13A–D 动画播放、T14A/B 磁盘缓存与空闲裁剪、设置/只读校验）。第三轮按新视觉规范更新了四处断言（调色板色值、单图 Tab 下一焦点为“图片信息”、设置面板 Tab 上限 64、T05 滚轮锚点测试先放大到 300% 让图像双向溢出），其余测试意图不变。
6. **流光真实输入验收**（`tools\fluid-acceptance.ps1`）：`SendInput` 真实鼠标/键盘 + 连续帧截屏；**22/22 项通过**，覆盖网格悬停→单击→双击原位展开（含连续帧）、方向键翻图动画、边缘翻页按钮条件显隐、双击 100%/适应、滚轮指针锚点与倍率 HUD、控制岛悬停展开、4 秒自动沉浸与鼠标恢复、胶片带波浪/拖动扫图、Esc 反向收拢、快速连续导航无错图。最终构建复跑 22/22；收尾阶段曾出现 1 次首步瞬态失败，根因未定位，后续连续多次完整运行全部通过（详见 [PROGRESS.md](docs/PROGRESS.md) 第三轮记录）。

专项验收（本机 2026-12-31，解锁桌面 150% DPI）：

- **真实桌面验收**：12/12 通过（OS 窗口截屏、真实鼠标滚轮/双击/拖动、真实键盘方向键/G/0、高 DPI 画布对齐；见 `out/desktop/`、[docs/PERF.md](docs/PERF.md)）。
- **流光重构后性能（第三轮 Release，2026-12-31）**：WarmSwitch 应用内 P50/P95 **3.514 / 6.584 ms**、FastFlip **3.922 / 6.665 ms**（外部 143.659 / 160.586 ms）、ColdOpen 应用内 BeginSelection→Present **79.967 / 92.371 ms**、进程入口→首帧 **297 / 375 ms**（≤500 ms 达标；外部自动化观测 540.792 / 611.080 ms）、全部场景 0 错误/0 错图。WarmSwitch 较基线慢约 1.3 ms、ColdOpen 较基线慢约 93 ms，原因与优化见 [PERF.md](docs/PERF.md) 第三轮对照；本轮未重跑 10k 压测/空闲 60s/大图专项（相关核心缓存、解码、虚拟化路径未改）。
- **万张目录压测（第二轮结果，本轮未重跑）**：20 轮，外部首屏 P95 **537.2 ms**（目标 ≤1000 ms 达标；此前版本 851 ms）、应用内首帧 P95 190.0 ms；可见单元 35/池 50；原图只读抽样一致。
- **第二轮性能基线（本轮未重跑）**：WarmSwitch P95 **5.354 ms**（≤50 ms 达标）、FastFlip P95 **6.199 ms** / 外部 162.5 ms（≤200 ms 达标）、ColdOpen 进程入口→首帧 P95 **282 ms**（≤500 ms 达标；外部自动化观测 548 ms 含进程加载前/60 ms 轮询）、真实 60Hz 滚轮 6 s 渲染提交 **59.05Hz**、空闲 PDH 私有工作集 **3.21 MiB**（私有提交 152.9 MiB 含 WinUI 运行时）。第三轮对照见上方“流光重构后性能”。
- **M5 专项（第二轮结果，本轮未重跑）**：设备丢失注入恢复 20/20、健壮性 13/13（存储不可用/坏库、多窗口旧历史、关闭历史保收藏进度）、大图预算 22/22（20000×20000 → Detail 5792² `limitedPreview=1`，峰值 WS 581 MiB）、perf-extra 9/9。
- **Setup 安装包**：`out\setup\Shijing-Setup-0.1.0-x64.exe`（第三轮最终重打包，16.27 MB，SHA256 `DDEAEBA5899B739AF682318CAA09165B2287C5F197986E5C947DBD422BF0F08E`），按当前用户安装、无需管理员/UAC；`tests\setup-test.ps1` 最终包实测静默安装→校验→启动已安装程序→静默卸载 **29/29 通过**；说明见 [docs/INSTALLER.md](docs/INSTALLER.md)。
- **MSIX**：第三轮最终重打包并签名 `out\msix\Shijing_0.1.0.0_x64.msix`（25.03 MB，SHA256 `16899538048E80C612F1C171039F798A64B05670E454C7A309050D6EE67D51F2`）；实际安装/文件激活/升级/卸载因当前会话非管理员（`0x800B0109`，需 LocalMachine 信任）未完成（可选格式，Setup EXE 已可实机安装），管理员验收命令见 [docs/MSIX.md](docs/MSIX.md)。

详细证据与逐项状态见 [docs/PROGRESS.md](docs/PROGRESS.md)；性能口径与原始数据见 [docs/PERF.md](docs/PERF.md)；第三轮实现说明见 [docs/FLUID_GALLERY.md](docs/FLUID_GALLERY.md)、交接见 [docs/HANDOFF_ROUND3_UI.md](docs/HANDOFF_ROUND3_UI.md)；第二轮完整能力见 [docs/HANDOFF.md](docs/HANDOFF.md)。

### 截图与离屏验证说明

`docs/screenshots` 保留应用内 `RenderTargetBitmap` + `CanvasRenderer::saveSnapshotPng` 离屏合成截图，以及 `tools/desktop-acceptance.ps1` 采集的真实 OS 窗口截屏（`real-desktop-*.png`，非合成、非 GPU 像素回读；来自解锁桌面窗口截图）。真实桌面输入验收脚本使用 Win32 `SendInput`/`mouse_event`/`keybd_event` 与 `CopyFromScreen`。

## 目录结构

```text
Shijing.sln                     主应用解决方案（WinUI 3 C++/WinRT，自包含 Debug/Release x64）
src/Shijing.Core/               纯 C++20 核心：Viewport、PresentGate、Navigation、FileRevision
src/Shijing.App/                WinUI 3 原生应用
  App.cpp / main.cpp            启动、AppLifecycle 文件激活、IXamlMetadataProvider
  app.manifest                  PerMonitorV2 高 DPI 清单
  MainWindow*.cpp               窗口、画布交互、键盘、侧栏/存储、动画、自动化测试通道
  Imaging/                      WicDecoder（多格式+动画合成+APNG）、AnimationDecoder.h、DecodeService
  Rendering/                    CanvasRenderer（D3D11/D2D/合成交换链 + 设备恢复 + 离屏快照）
  Files/                        FolderService（批量枚举、ReadDirectoryChangesW 监听）
  Ui/ Widgets/                  Fluent 主题/高对比度、虚拟化缩略带与网格
src/Shijing.Storage/            LibraryStore（SQLite 001 迁移与查询）
src/Shijing.Cache/              DiskThumbnailCache / FrameCache / BudgetTracker / IdleTrimPolicy
third_party/sqlite/             SQLite 3.55.0 原版 amalgamation
tests/CoreTests/                Core 单元测试（CMake）
tests/WicDecodeTest/            WIC 多格式/动画解码测试（CMake）
tests/StorageTests/             存储测试（CMake）
tests/CacheTests/               缓存/预算/空闲策略测试（CMake）
tests/fixtures/                 回归样本（方向/透明/截断/多格式/动画，约 0.6 MB）
tests/benchdata/                4000×3000 JPEG 基准图
packaging/                      AppxManifest 模板、资产、NSIS Setup 脚本（installer/Shijing.nsi）与说明
tools/                          build/test/bench/ui-test/desktop-acceptance/stress/m5/large-image/perf-extra/package/build-setup 等
tests/setup-test.ps1            Setup 安装包的安装→启动→卸载自动验收
docs/                           HANDOFF / PROGRESS / PERF / MSIX / THIRD_PARTY / screenshots
```

## 工程决策与当前边界

- **程序化 WinUI 3 界面**：本机只有 VS Build Tools，没有 WinUI XAML 模板/工作负载；控件树与事件由 C++/WinRT 代码创建，未使用 `.xaml` 文件。
- **高 DPI**：第二轮补上 `PerMonitorV2` 清单并修正窗口/自动化尺寸的 DIP→物理像素换算；150% 桌面实测 `CompositionScale=1.5`、画布 1472×867 物理像素、100% 像素对齐，真实桌面脚本 12/12。
- **多格式依赖系统 WIC**：BMP/GIF/ICO/TIFF 为 Windows 内置；WebP 与 AVIF/HEIF 依赖系统编解码器（本机均有，HEIC 需 HEIF/HEVC 扩展）。未打包 libwebp/libavif/libheif；缺失时给出 `UnsupportedFormat`。AVIF/HEIF 多帧（动画）WIC 未暴露，按静图处理。
- **动画实现**：GIF/WebP/APNG 自研容器解析 + 逐帧合成，WIC 只负责解单帧像素；逐帧解码从第 0 帧合成，O(N)，无下一帧预解码/丢帧追赶；大动画/高帧率流畅度未压测；T13 已覆盖 4 类样本与实际画布像素差异。
- **大图**：20000×20000 走预算降级为 `limitedPreview`（≤128 MiB 帧缓冲），不做分块/区域按需解码；信息面板提示“已按预算降级”。
- **MSIX**：打包与签名脚本、文件激活入口、清单/资产/VC++ 运行库已实现并通过静态/打包验证；安装/升级/卸载/文件激活标题验证需管理员（CurrentUser 证书不被 AppX 部署服务信任），管理员命令见 [docs/MSIX.md](docs/MSIX.md)；默认图片关联未修改。
- **性能口径**：解锁桌面 150% DPI 下 WarmSwitch/FastFlip/万张目录 P95 达标；ColdOpen 外部自动化观测仍 >500 ms（含 PowerShell 启动与 60 ms 轮询），应用内进程入口→首帧数据见 PERF；屏幕可见 60 FPS 未用外部录屏/ETW 验证（`perf-extra.ps1` 报告应用渲染提交节奏）；空闲 CPU/内存以 `perf-extra.ps1` 实测为准。
- **可访问性**：高对比度调色板（系统 `SPI_GETHIGHCONTRAST` 1 秒轮询 + 模拟开关）与 Tab/焦点/Automation 名称已自动化验证；真实 Narrator/系统高对比度切换未人工复验。
