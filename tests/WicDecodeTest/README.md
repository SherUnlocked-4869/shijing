# WicDecodeTest —— 拾景 WIC 解码器独立测试

独立 CMake 控制台工程，**直接编译**生产实现 `src/Shijing.App/Imaging/WicDecoder.cpp` 与 `test_main.cpp`，
不复制解码逻辑、不依赖 App 的 WinRT 预编译头（`WicDecoder.cpp` 用 `__has_include("pch.h")` 兼容两种构建）。

> M4 起 GIF / 动画 WebP / APNG 的容器解析、逐帧合成与静图解码都在 **同一个 `WicDecoder.cpp`** 中实现
> （公开接口与内部解析结构声明在 `Imaging/AnimationDecoder.h`，由 `WicDecoder.h` 自动包含）。
> 这样 App 工程以 `**\*.cpp` 自动纳入源码时不需要新增任何需要单独配置 PCH 的 `.cpp`：
> `WicDecoder.cpp` 在 `Shijing.App.vcxproj` 中已设置 `PrecompiledHeader=NotUsing`。
> （注意：带 `#if __has_include("pch.h")` 保护的首个 include 在 `/Yu` 强制 PCH 下会被跳过而报 C1020，
> 所以新 `.cpp` 不能只靠该宏保护，除非工程把它设为 NotUsing。）

## 构建与运行

推荐（本机已验证可用）：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File tests\WicDecodeTest\run_tests.ps1
```

脚本依次执行（`-Rebuild` 可先清空构建目录，`-NoRun` 只构建）：

```text
cmake -S tests/WicDecodeTest -B out/wic-agent -G "Visual Studio 17 2022" -A x64
cmake --build out/wic-agent --config Debug
out\wic-agent\bin\Debug\WicDecodeTest.exe tests\fixtures
```

测试程序用 `CommandLineToArgvW(GetCommandLineW())` 取宽字符参数，可正确处理含中文的路径；
退出码：0 = 全部通过，1 = 有失败项，2 = 用法/COM 初始化错误。

### 本机环境注意事项（真实踩到的问题）

1. **MSBuild/CL 任务崩溃**：当前进程环境块里同时存在 `NO_PROXY` 与 `no_proxy`（仅大小写不同），
   MSBuild 的 `CL` 任务构建 `ProcessStartInfo.EnvironmentVariables` 时抛 `ArgumentException`（重复键），
   表现为 CMake 找不到 CXX 编译器、MSBuild 报 `MSB6001`。
   本脚本通过 `System.Diagnostics.ProcessStartInfo` 用大小写不敏感、去重后的环境块启动 cmake/MSBuild，
   **不修改系统或当前用户的环境变量**；直接运行上面的裸命令在本机仍会失败。
2. `vcvars64.bat` 在本机因 VsDevCmd 扩展初始化错误没有把 `cl` 加入 PATH；NMake 生成器在含中文的
   工作区路径下又会遇到 NMake/链接器路径编码问题（`LNK1201` 写 PDB 失败）。因此本机使用 VS 生成器 + 去重环境。

依赖：VS 2022 Build Tools（MSVC 14.44，Windows SDK 10.0.26100）、CMake >= 3.20。链接 `windowscodecs`、`ole32`、`shell32`。

## 测试覆盖（`test_main.cpp`，共 506 项运行期检查：原有 214 项 + M4 新增 292 项，不使用 assert）

- **probeFormat**：19 个样本按内容判定 JPEG/PNG/BMP/GIF/TIFF/ICO/WebP/AVIF/HEIF/Other，缺失路径 → Unknown+NotFound，目录 → Unknown+AccessDenied。
- **readMetadata**：`orient_6.jpg` 返回方向 6、转正后 640x480；8 个 `orient_png_*.png` 的 eXIf 方向；alpha/tRNS/无 alpha；`fake_ext_png.jpg` 判为 PNG；错误路径。
- **EXIF 8 方向（JPEG）**：每个方向转正后尺寸 640x480；11 个采样点（四角、四边中点、中心）与 `orient_1` 解码结果比对（容差 40）；全图平均绝对差 ≤ 6.0（与 orient_1 的 JPEG 重编码差异）。
- **EXIF 8 方向（无损 PNG eXIf）**：每个方向与 `orient_png_1` 解码结果**全像素 memcmp 相等** —— 像素级证明方向映射（含镜像 2/4/5/7）正确。
- **方向 + Fit**：8 个方向 × {320x320, 100x100}，输出尺寸/方向/quality/缩放后采样点/全图均值；覆盖 1/2、1/4 DCT 缩放快路径与旋转后的宽高互换。
- **alpha.png**：32bppBGRA 预乘、stride/缓冲；A=0 像素 RGB 全 0；4 个色块预乘值 ±1；全图 RGB<=A；同时含半透明与不透明像素。
- **stripes_1px.png**：64x32 共 2048 像素逐像素精确黑白交替；Fit 请求 128x64 不放大且像素与 Detail 一致。
- **fake_ext_png.jpg**：probe 为 PNG、解码成功、四象限 BGRA 精确。
- **IMG_1 / IMG_10(progressive) / IMG_2**：尺寸、内容色带采样、透明角、半透明带预乘、全图预乘不变量、带 alpha 的 Fit。
- **Fit/Detail 预算**：400x400→400x300、不放大、0/0、单轴 0、500x500→500x375、100x100→100x75；Fit 超预算时等比压到预算内；Detail 预算内（含恰好等于）返回原图 quality=Detail；Detail 超预算且 allowLimitedPreview=true 回退 Fit 并置 limitedPreview（quality=Fit、frame/meta 均 true）；allowLimitedPreview=false 时 TooLarge 且无像素。
- **错误/取消**：`IMG_11.jpg`（Fit/Detail/小目标）与 `truncated.png` → DecodeFailed 且无像素；文本 → UnsupportedFormat/DecodeFailed；缺失 → NotFound；目录 → AccessDenied；运行期创建的空文件 → DecodeFailed；预置 cancel → ok=false、code=Unknown、message=“已取消”、无像素；cancel=nullptr 正常。
- 成功路径检查 `decodeMs > 0`、`headerMs > 0`、`decodeMs >= headerMs`。

## M4 多格式静图 + 动画（新增 292 项检查）

- **静图多格式**（按内容嗅探）：BMP 32x24 纯色/无 alpha/Fit；静态 GIF 32x24 背景+矩形；TIFF 32x24 同像素；
  ICO 32x32 透明角/半透明环/蓝圆黄心与预乘不变量；WebP 无损 48x32 精确像素；alpha.webp 透明/半透明/不透明块与 Fit 预乘；
  AVIF 48x32 近似颜色；HEIC 64x48（系统 HEIF 解码器可用时校验颜色，否则要求 UnsupportedFormat 且无像素）；
  `sniff_heic.bin` 头文件 → 清晰错误不崩溃；TIFF/WebP 的 EXIF Orientation=6 转正后左红右绿（Detail 与 Fit）。
- **非动画守卫**：多页 TIFF（2 页）probeAnimation → frameCount=1/isAnimated=false，frameIndex=1 → DecodeFailed。
- **静图截断/坏块**：truncated.{bmp,tiff,ico,webp,avif,heic} → DecodeFailed（avif/heic 缺系统解码器时允许 UnsupportedFormat）、无像素；
  非动画格式的越界 frameIndex（1）→ DecodeFailed 且无像素；静图 `kDefaultImageFrame` 等价 frame 0。
- **probeAnimation**：anim_gif（4 帧/loop 总播放 2 次/时长 100,50,150,20/总 320ms）；
  anim_webp（5 帧/loop 总播放 3 次/时长 100,50,150,20,30/总 350ms）；
  APNG 四变体（默认图参与 4 帧 num_plays=3；默认图不参与 3 帧无限循环且 defaultImageParticipates=false；
  RGB 2 帧；索引色+tRNS 3 帧）；静图（10 种）→ isAnimated=false/frameCount=1/loop=0/时长 0/画布尺寸正确；
  缺失路径 NotFound、目录 AccessDenied、坏块与截断 → frameCount=0 + DecodeFailed；readMetadata 的 animated/frameCount/frameDurationMs 字段。
- **GIF 逐帧合成**（anim_gif.gif）：4 帧 × 元数据（frameIndex/时长/animated/frameCount/hasAlpha）+ 子矩形与透明洞
  + disposal 2 清为透明 + disposal 3 恢复上一画面（帧 2 的蓝在帧 3 撤销）+ 预乘不变量；kDefaultImageFrame == frame 0；
  越界帧 4/5/999 → DecodeFailed；Fit 32x32 → 32x24 保留 frameIndex=2 且先合成后缩放；Detail 预算 300 → Fit+limitedPreview、禁止受限 → TooLarge；预取消。
- **WebP 逐帧合成**（anim_webp.webp）：5 帧元数据；alpha blend（半透明绿叠红 ≈ 预乘 (55,110,130)）；
  不混合替换（半透明蓝保持 (105,35,20,128)）；dispose-to-background（帧 3 矩形在帧 4 变透明）；逐帧预乘不变量；
  kDefaultImageFrame == frame 0；越界帧；Fit 32x32 保留 frameIndex=3；预算 300 降级；预取消。
- **APNG 逐帧合成**（anim_apng.png）：4 帧元数据；OVER 混合、BACKGROUND 处置、PREVIOUS 恢复、SOURCE 替换；
  kDefaultImageFrame == frame 0；越界帧；Fit 与预算降级；预取消。
  **默认图不参与**（anim_apng_nodefault.png）：frameIndex 0 是首个 fdAT 帧（青绿）而非默认海报；
  kDefaultImageFrame 返回品红海报（frameIndex=哨兵、frameDurationMs=0），Fit 32x32 也走海报静帧路径；frameIndex=3 越界。
  **RGB**（anim_apng_rgb.png）：2 帧颜色/时长 30/70、Fit 缩放。**索引色+tRNS**（anim_apng_indexed.png）：
  透明洞透出红底（证明 `PLTE`/`tRNS` 被复制进独立帧 PNG）、3 帧蓝/绿/红与无 alpha。
- **动画坏块/截断**：truncated_anim_{gif,webp,apng}、bad_apng_frames.png（acTL 帧数不一致）、bad_webp_noanim.webp（缺 ANIM）
  → DecodeFailed/无像素；probeAnimation frameCount=0 + DecodeFailed。

## 文件

- `CMakeLists.txt`：独立工程，编译 `test_main.cpp` + 生产 `WicDecoder.cpp`（单个翻译单元，已含动画解析/合成）。
- `test_main.cpp`：测试主体（`Harness::Check` 打印每项 PASS/FAIL，失败返回非零）。
- `run_tests.ps1`：配置、构建、运行脚本（含本机 MSBuild 环境去重处理）。
- 测试样本在 `tests/fixtures/`，说明见 [`tests/fixtures/README.md`](../fixtures/README.md)。
