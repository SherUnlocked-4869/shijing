# 拾景 · 流光 Fluid Gallery

> 第三轮 UI/UX 重构实现说明 · 2026-12-31

「流光」不是换皮，而是把拾景从“功能齐全的原生图片工具”重构为“照片优先的沉浸式本地相册”：视觉体系、空间关系、交互动效、检查器与设置均已落到 C++/WinRT + WinUI 3 代码中，并保持原有 WIC 解码、D3D11/Direct2D 原生画布、虚拟化、缓存预算与 SQLite 存储不变。

## 1. 技术路线（先确认，再实现）

- **保留原生栈**：C++20 / C++/WinRT / WinUI 3（Windows App SDK 2.3.9）/ D3D11 + Direct2D SwapChainPanel / WIC / SQLite 3.55。未引入 Electron、WebView2 主界面或新框架。
- **原生画布仍是唯一照片画布**：图片解码、缩放、平移、透明底纹与离屏快照继续在 D3D11/Direct2D 中完成。动画只操作 XAML 过渡层与合成变换，不重新解码、不重复上传纹理。
- **玻璃材质**：WinUI 3 `AcrylicBrush`（TintColor / TintOpacity / FallbackColor），叠加 1 DIP 高光边与半透明面；在高对比度、减少动态、极速模式、关闭“玻璃效果”时统一降级为实体面板。Acrylic 用于真正悬浮的层级（侧栏、顶部胶囊、控制岛、检查器、设置、快捷工具栏），照片本身不覆盖模糊。
- **共享元素转场**：由于 SwapChainPanel 不能直接裁切/圆角参与 XAML 共享元素动画，采用短生命周期 XAML 过渡覆盖层（`transitionCanvas_`）——起点为网格照片矩形/终点的相反方向，动画 Width/Height/Translate/Scale/CornerRadius；真实画布在覆盖层下方完成解码后无缝交接。打开方向 330ms、收拢 290ms（灵动模式 ×1.08，极速模式关闭）。
- **动效引擎**：XAML Storyboard + 少量 DispatcherQueue 定时器（缩放补间、胶片带居中/波浪、环境光颜色过渡、自动沉浸计时）。所有动画均只保留“当前最新目标”，新输入会 Stop 旧 Storyboard / 改写目标 / 递增票据；不存在排队播放。
- **元数据**：新增只读 WIC 查询模块 `PhotoMetadata`，后台线程读取 EXIF/XMP/ICC；不阻塞 UI，不修改原图。

## 2. 设计系统（单一来源）

| 类别 | 令牌 / 实现 |
| --- | --- |
| 色彩 · 浅色 | 背景 `#F5F5F7`，单图画布 `#EEEEF0`，浮层 `#FFFFFF`，主文字 `#1D1D1F`，次级 `#6E6E73`，弱化 `#86868B`，强调 `#007AFF`，分割线 alpha 8% 黑 |
| 色彩 · 深色 | 背景 `#161618`，画布 `#101012`，影院 `#000000`，浮层 `#2C2C2E`，主文字 `#F5F5F7`，次级 `#A1A1A6`，弱化 `#86868B`，强调 `#0A84FF`，分割线 alpha 10% 白 |
| 高对比度 | 系统高对比度优先（`GetSysColor`），否则固定黑底/白字/黄高亮；玻璃全部实体化；两张自动测试截图已验证 |
| 字体 | 中文 `Microsoft YaHei UI`，英文/数字 `Segoe UI Variable Text/Display`；序号/缩放倍率用 `Typography.NumeralAlignment=Tabular` 等宽数字 |
| 字号层级 | 空白页标题 30，检查器/面板标题 16–22，照片墙文件夹标题 14，正文 13，工具栏 13，辅助 11.5–12.5 |
| 圆角 | 网格照片 7（原始比例 6）/ 文件夹封面 8 / 小按钮 9–10 / 侧栏 20 / 菜单 18 / 胶囊 21–24 / 检查器 22 / 设置 24 |
| 间距 | 网格边距 24、间隙 4；侧栏距边 12、默认 218 DIP（184–320 可调并持久化）；检查器 320 DIP、边距 14；顶部胶囊高 42 |
| 断点（DIP） | ≥1440 完整；1100–1439 标准；800–1099 精简（标签收起、侧栏仍常驻）；600–799 紧凑/侧栏自动收起为抽屉；400–599 紧凑工具栏+底部检查器抽屉；<400 纯看图（图标化） |
| 图标 | Segoe Fluent Icons 线性字形，统一 14–20 DIP，按钮命中区 34–44 DIP，使用系统焦点视觉 |
| 交互态 | 悬停/按下/禁用/选中/键盘焦点由角色系统 + 原生 Control 状态提供；高对比度下强制可见焦点与文本对比 |

动效令牌（基准 ms）：按下 70–90、悬停 100–140、图标/翻图 140–180、顶部/悬浮条 180–220、双击缩放 230、检查器 250、侧栏 240–300、网格重排 220–260、展开 330、收拢 290。速度统一 `CubicEase EaseOut`；胶片带/缩放使用指数跟随。

三套预设：**灵动**（完整展开/翻图/胶片带波浪/玻璃/智能环境光）、**均衡（默认）**（完整展开、轻量翻图位移、轻量波浪、标准玻璃）、**极速**（直接切换、无翻图位移、无波浪、实体面板、关闭环境光）。另有“减少动态效果”与“跟随系统动画设置”（`SPI_GETCLIENTAREAANIMATION`）。

## 3. 代码结构与边界

| 文件 | 职责 |
| --- | --- |
| `Ui/Theme.*` | 流体调色板、角色系统、玻璃画刷工厂（含降级）；`bg:glass|glasssoft|glasssolid` 等角色 |
| `Ui/FluidDesign.*` | 设计 Token（圆角/间距/断点）、`MotionProfile` 时长缩放、玻璃面板/胶囊按钮等构建辅助 |
| `FluidChromeUi.cpp` | 新应用外壳：悬浮顶部、侧栏触发、图库操作组、查看器顶部胶囊、控制岛、倍率菜单、Quick Look 栏、拖放层、检查器、欢迎页 |
| `MainWindowUi.cpp` | 主题应用（带调色板签名复用）、响应式布局、菜单/模式状态、Toast、快看工具栏显隐、检查器数据刷新 |
| `MainWindowMotion.cpp` | 设置读写与加载（`fluid.*` 键）、动效/背景偏好、环境光过渡、自动沉浸、侧边导航条件显示、缩放滑杆/菜单/HUD、旋转缩放补间、网格样式与胶片带状态 |
| `MainWindowTransitions.cpp` | 原位展开/收拢、翻图进出、边界回弹、检查器滑入、检查器字段、真实元数据读取、欢迎页最近封面、拖放提示 |
| `Widgets/ImageGrid.*` | 虚拟化照片墙：沉浸/原始比例/文件三样式、平滑重排、指针锚点密度、悬停、焦点环、缩略图 LRU |
| `Widgets/ThumbnailStrip.*` | 悬浮动态胶片带：稳定槽位命中、Dock 式波浪、当前居中/首尾停靠、两端渐隐、拖动扫图+120 DIP 预览、池化虚拟化 |
| `Rendering/CanvasRenderer.*` | 环境光边缘采样 + D2D 渐变背景、Cinema/Lightbox/Neutral 背景、修正 Fit/Detail 缩放帧铺满源像素矩形、离屏快照同步 |
| `Imaging/PhotoMetadata.*` | 只读 WIC EXIF/XMP/ICC 查询（相机、镜头、曝光、ISO、焦距、色彩空间、位深、拍摄时间） |
| `MainWindow*.cpp` | 既有窗口/导航/缓存/存储逻辑的接线改造；`tools/fluid-acceptance.ps1` 真实输入验收；`tools/fluid-visual-common.ps1` 实机截屏辅助 |

## 4. 产品状态与交互

### Gallery · 照片墙
- 悬浮玻璃侧栏（距边 12、圆角 20、默认 218）：图库标识、打开图片/文件夹、收藏、最近访问、设置；真实文件夹封面（工作线程枚举首张支持图片并请求缩略图，带缓存与 24 并发上限）；选中项为轻量底板；离线状态保留并提供“重新关联…”；收藏拖动排序/别名/置顶语义不变。
- 顶部左侧胶囊：侧栏开关、品牌小标、当前文件夹、图片数量；右侧：单图/网格分段、排序、网格样式、收藏、更多。不遮挡 Windows 11 原生最小化/最大化/关闭与拖动区。
- 三种样式：**沉浸网格**（默认，等尺寸裁切、无卡片背景/文件名、7 DIP 圆角、4 DIP 间距、24 DIP 边距）、**原始比例**（justified 行排布，缩略图回调后按真实宽高比重排并保留顶部锚点）、**文件模式**（完整缩略图 + 文件名 + 格式/大小）。
- 悬停：1.015 微放大、亮度/透明度变化、底部渐变、文件名从下方 4 DIP 上浮；单次快速划过不排队。当前选中项用 2 DIP 强调色细环（外扩 2 DIP 间隔）。
- 键盘：方向键/Home/End 移动焦点，Enter 打开，Tab/Shift+Tab 保持可预测顺序；单击只选中，双击或 Enter 原位展开。
- 网格密度：Ctrl+滚轮、浮动缩放滑杆（`grid_column_wheel`）与“沉浸”密度按钮之外的鼠标路径均保留；`adjustTargetColumnWidthAt` 以指针下/最近照片为视觉锚点，仅对可见单元做 220ms 补间，虚拟化边界仍为可见行 ±2。

### Viewer · 沉浸单图
- 照片铺满窗口；顶部左/中/右为三组独立玻璃胶囊：返回照片墙（显示当前文件夹）、拍摄时间或文件名+尺寸（有真实 EXIF 拍摄时间且自动模式时优先日期，否则文件名+尺寸）、信息/全屏/更多。
- 左右翻页按钮仅当指针靠近窗口左右 120 DIP、键盘导航/焦点进入时淡入，回中央后淡出；首尾禁用并给 8 DIP 阻尼回弹。
- 智能控制岛：默认 `[− 100% + 适应]`；鼠标进入后滑杆从胶囊内部连续展开（宽度 0→124 DIP，`fit` 按钮暂时让位），离开收拢；点击百分比打开玻璃倍率菜单（适应、实际大小、25/50/100/200/400%、自定义 10–800%），菜单与岛共用同一悬浮层，窗口高度足够、不再被底栏裁切。
- 滚轮缩放：始终指针锚点、步进 1.15^格（可设精细 0.5 步进）；只显示顶部 800ms 后淡出的轻量倍率 HUD，不唤醒整套工具栏。双击以点击区域为焦点在适应与 100% 间 230ms 补间，100% 时原点对齐整数物理像素；空格/0/1/+/- 保留。
- 自动沉浸：停止操作 4 秒（可在设置选 2/4/8/永不）后，左右按钮先退、底栏与胶片带次之、顶部信息最后淡出；鼠标明显移动（>5 DIP）恢复；菜单、拖动、信息面板打开或键盘焦点位于控件时不会错误隐藏。隐藏层 `IsHitTestVisible=false`，不拦截画布。
- 自适应：窄窗口隐藏中间胶囊、精简次要按钮，顶部操作组始终为原生标题栏按钮保留 144 DIP；检查器在 <600 DIP 变为底部抽屉。

### Quick Look · 快看
- 无侧栏/无顶部品牌/无永久胶片带；整窗只有照片和底部单个玻璃胶囊（上一张/下一张/序号/播放暂停/缩放/适应/信息/全屏）。
- 静止 1.8 秒自动隐藏；鼠标移动或按键恢复；菜单/拖动/悬停期间保持；Esc 直接关窗（信息面板/全屏仍先按层关闭）。
- B 键按需展开/收起胶片带；更多菜单“在图库中打开”进入完整照片墙并保留当前文件与浏览位置（`EnterGalleryFromQuickLook` 会恢复浏览器模式、侧栏、网格焦点并写入进度）。

### Filmstrip · 动态胶片带
- 居中悬浮、无实体条背景；槽位 62 DIP（命中区域固定，视觉缩放/上浮只作用于内部 host，不抖动）；普通 34、当前 48、悬停 64、预览 120 DIP；当前/首尾居中或自然停靠。
- 波浪：距离悬停项 0/1/2/3/4 槽对应 +35%/+15%/+5%/+2%/+0 与上浮 8/8/4/2/0（smoothstep 连续），由单个 15ms 定时器仅在变化时运行，空闲停止。
- 拖动扫图：按住左右拖动 1:1 跟手，固定视口中心选取目标，onScrub 实时通知主窗口刷新主画布（~30Hz 节流，异步票据保证最终一致），预览浮于胶片带上方；松开吸附最近项。支持大索引池化，仅绑定可视范围 ±5 槽。
- 两端渐隐用逐项边缘 alpha 渐变（WinUI 3 `UIElement` 无 `OpacityMask` 属性，采用等价实现）；边缘遮罩 alpha 已调为 0，避免在浅色页面上形成可见白带。

### Inspector · 图片信息
- 右侧 320 DIP 玻璃检查器，圆角 22、距边 14、高 68；滑入 250ms/滑出 210ms；窄窗口 <600 变为底部覆盖抽屉。
- 字段按真实数据显隐：基本信息（文件名、拍摄时间、分辨率、大小、格式、位置、修改时间、序号、呈现质量）；拍摄信息（相机、镜头、曝光、ISO、焦距；缺失不占位）；专业信息（色彩空间、位深、透明通道、动画帧数/循环、是否受限预览）。
- 每行可点击复制（Toast 反馈）；I 开/关，切换图片/网格焦点实时更新；自动模式下拍摄时间优先作为顶部中央信息。

### Settings · 分组设置
- 圆角 24 的实体/玻璃面板，双栏分组（<760 DIP 单栏）：外观、浏览、动效、存储与隐私、快捷键；保留原主题/透明底纹/历史/缓存/清理/隐私与快捷键信息。
- 所有新增选项即时应用并持久化：主题、网格样式、文件名常显、玻璃效果、智能环境光、画布背景（自动/影院/灯箱/环境光）、默认打开模式、默认缩放、滚轮精细模式、浏览位置记忆、自动隐藏秒数、胶片带显示方式/大小、动效预设、减少动态、跟随系统动画、恢复默认外观与动效。
- 既有自动化名称保持：关闭设置、记录最近访问、磁盘缩略图缓存、清空磁盘缩略图缓存、清除浏览历史；焦点进入关闭按钮并循环。

### Welcome / Drop / Loading / Error
- 欢迎页：居中原創“拾景叠层照片”矢量图形（三张渐变照片卡，悬停轻微展开）、标题、标语、打开图片/文件夹、拖放提示、最近访问真实封面；默认无侧栏，保持安静。
- 拖放：窗口强调色细边 + 半透明遮罩 + 居中玻璃提示卡；拖离/取消/放下后完整清理。
- 加载：<100ms 不显示转圈；>=120ms 才显示“正在打开”；优先保留已有画面/预览，迟到结果由既有 `PresentGate` 拒绝。
- 错误：居中玻璃卡显示错误标题、文件、原因；重试/上一张/下一张/打开图片或文件夹；不阻断继续浏览。

### Ambient · 智能环境光
- 画布背景模式与透明底纹互相独立：透明区域仍按原设置显示棋盘格/白/黑；环境光只影响照片矩形之外的画布背景。
- 采样在 `setFrame`/上传时一次完成：上下左右边缘条带 ≤2688 像素读取，HSL 降饱和并压暗（最大饱和度约 0.24），生成上亮/柔光/下深三色；带 alpha 的帧自动禁用（显示中性背景）。
- 颜色过渡 560ms（16ms 定时器仅过渡期间运行）；快速翻图只重启动画不累计；完全关闭由设置控制；不改动照片像素与 alpha。

## 5. 数据兼容性与存储

- SQLite 结构未变（`kCurrentSchemaVersion=1`）；所有新设置使用既有 `setting` 表通用键值：`fluid.gridStyle`、`fluid.motionPreset`、`fluid.reduceMotion`、`fluid.followSystemMotion`、`fluid.glassEnabled`、`fluid.ambientEnabled`、`fluid.canvasBackdrop`、`fluid.viewerHeaderMode`、`fluid.showFilenames`、`fluid.defaultOpenMode`、`fluid.wheelMode`、`fluid.autoHideSeconds`、`fluid.filmstripMode`、`fluid.filmstripSize`、`fluid.restoreProgress`、`fluid.defaultZoom`。旧库无需迁移即可读取，缺失/非法值回退默认。
- 收藏对象仍是文件夹；别名/置顶/排序/重连/历史纪元/进度逻辑未改；无云同步/账户/上传；原图始终只读。缩略图缓存与 FrameCache/预读/GPU 预算未改。
- 侧栏宽度默认值改为 218 DIP；旧库若已保存 `sidebarWidthDip` 则保留并夹紧到新范围 184–320。

## 6. 实测验证（2026-12-31，本机 Release x64，150% DPI）

### 自动化回归
- CoreTests 1095、WicDecodeTest 506、StorageTests 1650、CacheTests 789：全部通过（CMake 套件未改）。
- 更新后的 `tools/ui-test.ps1`：23 场景 / 249 项全部通过（调整了颜色断言、单图 Tab 下一焦点与设置对话框 Tab 上限，见脚注）。
- `tools/fluid-acceptance.ps1` 真实 `SendInput` 鼠标/键盘验收：最终构建 **22/22 通过**，覆盖悬停→单击→双击原位展开、连续帧打开转场、方向键翻图帧、左右边缘按钮条件显隐、双击 100%/适应、滚轮锚点与 HUD、控制岛悬停展开、自动沉浸与鼠标恢复、胶片带波浪/拖动扫图、Esc 反向收拢、快速连续导航无错图。
- **未闭环的瞬态验收异常（如实记录）**：收尾过程中曾出现 1 次首步失败——单击已正确选中第 3 张（截图可见选中环），随后双击未展开，自动化等待超时并读到 `grid=1, selectedIndex=14, presentedName=alpha.png`。临时日志显示正常路径 `GridClick/DoubleTapped/StartOpenFromGrid` 索引均为 2；移除日志后无法复现。失败事件后累计连续 20 次完整验收均为 22/22（17 次带临时/诊断日志，3 次最终无日志构建），另有 12 次隔离双击复现全部通过。根因未定位，保留为测试/输入路径的偶发风险，不将其描述为已解决。
- **收尾修复：关闭窗口后进程滞留约 10 秒**。定位到 `ThumbnailStrip::~ThumbnailStrip()` 在窗口销毁期间调用 `root_.ReleasePointerCaptures()` 导致 WinUI 等待约 10 秒；移除该调用（框架自动清理捕获）后，欢迎页/单图/网格/快看关闭耗时实测 **187–208 ms**（此前约 9.6–10.2 秒）。同时将 `ProgressRing` 改为仅在真实加载时 `IsActive(true)`，避免隐藏时仍运行无限动画。修复后 `tests/setup-test.ps1` 静默安装→启动→卸载清理 **29/29 通过**（修复前卸载因进程未退出会出现 2 项残留）。
- 额外状态/截图验证：深浅主题、高对比度、极速模式、简化动效、环境光/影院/灯箱、EXIF 元数据、分组设置（含缓存项）、窄窗 500/360 DIP、Quick Look 1.8s 隐藏与 B 展开胶片带、Quick Look→图库、透明 PNG、动图、错误文件、设置重启持久化。

### 真实输入验收脚本
```powershell
pwsh -File .\tools\fluid-acceptance.ps1 -Configuration Release -PhotosDir out\ui\fluid-photos
```
输出截图/连续帧在 `out\fluid-acceptance\`（文档截图副本在 `docs\screenshots\fluid\`）。

### 脚注：既有 UI 测试的必要更新
旧 UI 测试包含三处与新视觉规范直接冲突的断言，已按新规范更新而保留测试意图：
1. 浅/深色调色板旧色值 → 新令牌 `#F5F5F7` / `#161618` / `#F5F5F7`；
2. 单图模式下“侧栏开关 Tab 后下一焦点为单图视图”改为单图右上“图片信息”（新单图界面不再显示图库模式切换）；
3. 设置面板控件大幅丰富后，Tab 循环/查找缓存控件的迭代上限 14/18 → 64（仍验证循环回到首个控件“关闭设置”且不泄漏到主界面）。

## 7. 已知限制与未闭环项

- **触控板手势/触屏捏合**未实现或未在真实触控板验证；当前指针输入保留滚轮、拖动平移、触控单指滑动，键盘/鼠标完整。
- **拍摄信息字段**：EXIF 日期、相机、镜头、ISO、色彩空间、位深已在本次实验的样张上由应用状态读出（真实相机原图仍建议复测）；自生成的 Pillow 样张上曝光时间、光圈与焦距未读出（未伪造；字段为空时对应行不显示），需要在真实相机原图/更多样张上复测 `PhotoMetadata` 的这 3 个字段。
- **侧栏选中底板连续滑动**未实现（当前切换文件夹为稳定的轻量底板状态，不滑动）；侧栏拖拽排序仍沿用原 Drag/Drop 让位逻辑。
- **全屏过渡**使用系统 AppWindow FullScreen 切换（无自定义 280–350ms 补间）；F11 进入/退出与高 DPI 重排依赖系统动画/即时布局。
- **胶片带拖动扫图**为 1:1 跟手，无速度加速；万张目录可使用单击/键盘/网格快速定位，超长距离拖扫需要多次拖动。
- **触控与真实多显示器 / 120–144Hz** 未测；当前 150% 单显示器虚拟显示适配器实测通过。
- **真实 Narrator/系统高对比度切换**由自动化高对比度模拟与系统 SPI 检查覆盖，未人工用读屏复验。
- **玻璃效果依赖 Windows App SDK AcrylicBrush**；关闭透明效果/高对比度/极速模式自动实体降级。若未来系统不支持某种 Acrylic 特性，回退颜色已配置。
- **打包产物**：已用最终 Release 重新生成并签名 Setup EXE（16.27 MB，SHA256 `DDEAEBA5…BF0F08E`）与 MSIX（25.03 MB，SHA256 `16899538…D51F2`）；Setup 通过 `tests/setup-test.ps1` 29/29。MSIX 的管理员安装/文件激活/升级/卸载仍受当前会话权限限制（`0x800B0109`），未在本轮复验。
- **未重跑项**：万张目录压测、空闲 60 秒、20000×20000 大图专项本轮未重跑（相关解码/缓存/渲染主路径未改动；第三轮渲染器只改了缩小帧绘制矩形、环境光与关闭清理）。
- 用户未跟踪文档 `docs/UI&UX设计.md` 保持原样未修改。

## 8. 启动方式

```powershell
# 已构建的 Release 自包含目录
.\out\Release\x64\app\Shijing.App.exe --browser --dir "D:\Pictures"
.\out\Release\x64\app\Shijing.App.exe --quick --open "D:\Pictures\photo.jpg"
# 重新构建
.\tools\build.ps1 -Configuration Release -Platform x64
```

## 9. 实机截图

以下图片全部来自本机真实 Release 窗口截屏（150% DPI 虚拟显示适配器），按文档宽度压缩为 JPEG；未重绘或合成 UI。原始 PNG 位于 `out/fluid-shots/`、`out/fluid-acceptance/`（验收成功快照另存 `out/fluid-acceptance-ok/`）。**连续帧**由物理输入验收脚本在真实操作期间逐帧截取。

### 照片墙

| 浅色 · 沉浸（15 张） | 深色 · 沉浸 |
| --- | --- |
| ![浅色照片墙](screenshots/fluid/fluid-grid-light.jpg) | ![深色照片墙](screenshots/fluid/fluid-grid-dark.jpg) |
| **原始比例** | **文件** |
| ![原始比例](screenshots/fluid/fluid-grid-aspect.jpg) | ![文件样式](screenshots/fluid/fluid-grid-file.jpg) |
| **悬停微交互** | **反向收拢后回到当前位置** |
| ![悬停](screenshots/fluid/fluid-grid-hover.jpg) | ![返回网格](screenshots/fluid/fluid-grid-return.jpg) |

### 单图、共享元素转场与缩放

| 悬浮工具栏 | 自动沉浸 |
| --- | --- |
| ![悬浮工具栏](screenshots/fluid/fluid-viewer-chrome.jpg) | ![沉浸单图](screenshots/fluid/fluid-viewer-immersive.jpg) |
| **控制岛悬停展开缩放滑杆** | **倍率菜单** |
| ![控制岛](screenshots/fluid/fluid-zoom-island.jpg) | ![倍率菜单](screenshots/fluid/fluid-zoom-menu.jpg) |
| **双击 100% 原点对齐** | **胶片带拖动扫图（120 DIP 预览）** |
| ![100%](screenshots/fluid/fluid-zoom-100.jpg) | ![胶片带拖动](screenshots/fluid/fluid-filmstrip-drag.jpg) |
| **胶片带悬停波浪** | **深色单图** |
| ![胶片带波浪](screenshots/fluid/fluid-filmstrip-wave.jpg) | ![深色单图](screenshots/fluid/fluid-dark-viewer.jpg) |

### 快看、检查器、设置与欢迎页

| 快看（单胶囊，已就绪） | 快看 1.8 秒后自动隐藏 |
| --- | --- |
| ![快看](screenshots/fluid/fluid-quick.jpg) | ![快看自动隐藏](screenshots/fluid/fluid-quick-hidden.jpg) |
| **快看按 B 展开胶片带** | **快看在图库中打开（保留当前文件）** |
| ![快看胶片带](screenshots/fluid/fluid-quick-filmstrip.jpg) | ![快看转入图库](screenshots/fluid/fluid-quick-to-gallery.jpg) |
| **检查器（真实 EXIF）** | **欢迎页（真实最近封面）** |
| ![检查器](screenshots/fluid/fluid-inspector.jpg) | ![欢迎页](screenshots/fluid/fluid-welcome.jpg) |
| **设置 · 浅色** | **设置 · 深色** |
| ![设置浅色](screenshots/fluid/fluid-settings-light.jpg) | ![设置深色](screenshots/fluid/fluid-settings-dark.jpg) |
| **高对比度** | **极速模式** |
| ![高对比度](screenshots/fluid/fluid-high-contrast.jpg) | ![极速模式](screenshots/fluid/fluid-speed-viewer.jpg) |

### 画布背景、响应式与状态

| 环境光 | 影院 | 灯箱 |
| --- | --- | --- |
| ![环境光](screenshots/fluid/fluid-ambient.jpg) | ![影院](screenshots/fluid/fluid-cinema.jpg) | ![灯箱](screenshots/fluid/fluid-lightbox.jpg) |
| **500 DIP 照片墙** | **500 DIP 单图** | **360 DIP 检查器抽屉** |
| ![窄窗网格](screenshots/fluid/fluid-narrow-grid.jpg) | ![窄窗单图](screenshots/fluid/fluid-narrow-viewer.jpg) | ![窄窗检查器](screenshots/fluid/fluid-tiny-info.jpg) |
| **窄窗抽屉侧栏（真实 Acrylic）** | **侧栏（500 DIP 网格）** | **全屏** |
| ![抽屉侧栏](screenshots/fluid/fluid-narrow-drawer.jpg) | ![侧栏](screenshots/fluid/fluid-sidebar.jpg) | ![全屏](screenshots/fluid/fluid-fullscreen.jpg) |
| **透明 PNG（棋盘格）** | **动画 GIF** | **错误状态卡** |
| ![透明 PNG](screenshots/fluid/fluid-transparent.jpg) | ![GIF](screenshots/fluid/fluid-animation.jpg) | ![错误状态](screenshots/fluid/fluid-error.jpg) |

### 动画连续帧（真实输入 + 逐帧截屏）

| 原位展开（9 帧） |
| --- |
| ![原位展开](screenshots/fluid/fluid-open-transition.jpg) |
| **翻图位移/淡入（5 帧）** |
| ![翻图](screenshots/fluid/fluid-flip-animation.jpg) |
| **Esc 反向收拢（9 帧）** |
| ![反向收拢](screenshots/fluid/fluid-close-transition.jpg) |
