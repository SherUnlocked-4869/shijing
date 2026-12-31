# 第三方组件与系统依赖清单 · 拾景

> 更新时间：2026-12-31（第二轮开发）。本清单记录构建期、运行期与测试期使用的第三方组件、版本与分发条件。仓库不包含任何需要联网运行的代码；默认不发起网络请求。

## 构建期 / NuGet（不随源码分发，构建时还原）

| 组件 | 版本 | 用途 | 许可/说明 |
| --- | --- | --- | --- |
| Microsoft.WindowsAppSDK.WinUI | 2.3.9 | WinUI 3 / Windows App SDK 窗口与控件 | Microsoft Software License；应用 self-contained（`WindowsAppSDKSelfContained=true`）随输出目录复制运行时文件 |
| Microsoft.WindowsAppSDK.Foundation | 2.3.12 | Windows App SDK 基础、AppLifecycle 等 | 同上；传递依赖 InteractiveExperiences 实测解析为 2.1.9（NuGet 警告 NU1603） |
| Microsoft.WindowsAppSDK.Base | 2.0.4 | 运行时启动/动态依赖基础 | 同上 |
| Microsoft.WindowsAppSDK.DWrite | 2.1.0 | DWriteCore | 同上 |
| Microsoft.Web.WebView2 | 1.0.3719.77 | WinUI 传递依赖 | 同上 |
| Microsoft.Windows.CppWinRT | 3.0.260818.1 | C++/WinRT 头生成 | MIT |
| Microsoft.Windows.SDK.BuildTools | 10.0.28000.2705 | 构建工具 | Microsoft Software License |

## 源码内置

| 组件 | 版本 | 位置 | 许可/来源 |
| --- | --- | --- | --- |
| SQLite（amalgamation） | 3.55.0 | `third_party/sqlite/` | Public Domain；压缩包 SHA3-256 与 sqlite.org 公布值一致，详见 `third_party/sqlite/README.md` |
| 拾景 Core/Storage/App | 0.2.x（第二轮） | `src/` | 项目自有代码 |

## 运行期系统组件（不随应用分发）

| 组件 | 说明 | 不可用时的行为 |
| --- | --- | --- |
| Windows Imaging Component（WIC） | Windows 11 自带：JPEG、PNG、BMP、GIF、ICO、TIFF 解码器；本机另有 `Microsoft Webp Decoder` 与 `Microsoft HEIF Decoder`（解 AVIF 与 HEIC，HEIC 依赖系统 HEIF 图像扩展/HEVC 解码能力） | JPG/PNG 始终可用；WebP/AVIF/HEIF/HEIC 缺少对应系统解码器时 `decodeFile` 返回 `UnsupportedFormat` 与可解释错误；BMP/GIF/ICO/TIFF 为系统内置 |
| Direct3D 11 / Direct2D 1.1 / DXGI | Windows 11 自带；硬件画布合成交换链 | 设备创建/恢复失败时回退 XAML 兼容显示并提示 |
| WinUI 3 / Windows App Runtime | 通过 NuGet 2.3.9 自包含复制到输出目录 | 与系统已装 Windows App Runtime 版本无关（self-contained） |
| Windows 编码器（WebP/HEIF） | 动画 GIF/WebP/APNG 由应用逐帧解码/合成；APNG 使用自研容器解析 + WIC PNG 逐帧解码（无 libpng/libwebp 依赖） | — |

## 测试 / 开发工具（非运行期依赖）

| 工具 | 版本（本机实测） | 用途 |
| --- | --- | --- |
| Visual Studio 2022 Build Tools | 17.14.36（MSVC 19.44.35228.0 / v143） | C++20 编译 |
| Windows SDK | 10.0.26100.0（x64 工具含 makeappx.exe / signtool.exe / mt.exe） | 编译、MSIX 打包签名 |
| CMake / CTest | 4.2.8 | CoreTests / StorageTests / WicDecodeTest / CacheTests 独立工程 |
| PowerShell | 7.7.1 | 构建、测试、自动化脚本 |
| Python + Pillow + numpy | 3.12+ / Pillow 12.3.0 / numpy 2.3.5（由运行环境提供，仅生成样本/基准图时使用） | `tools/make_samples.py`、`tools/make_benchdata.py`；应用运行不依赖 Python |
| ffmpeg | 8.1.1（仅开发时用于生成动画/AVIF/HEIC 测试样本；不随仓库分发） | 生成本地测试样本 |
| 自签代码签名证书 | `CN=ShijingDev`（由 `tools/package.ps1` 在 CurrentUser\My 生成/复用） | 仅本机 MSIX 安装验证，不用于正式分发 |

## 分发注意

- 自包含输出目录 `out\<Config>\x64\app` 含 WinUI/Windows App SDK 运行时文件，打包 MSIX 时全部纳入；`*.pdb` 不纳入。
- HEIF/AVIF/WebP 静图/动画解码依赖目标机系统 WIC 编解码器（Windows 11 普遍自带 WebP；HEIF/AVIF 需要安装对应的“图像扩展”）。若需在无扩展的干净机器上支持，应后续引入 libwebp/libavif/libheif（本轮未引入）。
- SQLite 仅用于本地 `%LOCALAPPDATA%\Shijing\library.db`，不联网、不上传任何数据。
- 原图只读：应用不向图片所在目录写入任何文件；缩略图缓存仅写 `%LOCALAPPDATA%\Shijing\thumbnails`。