# 拾景解码器测试样本（tests/fixtures）

由 [`tools/make_samples.py`](../../tools/make_samples.py) 生成，脚本可重复运行并自检。
依赖：Python 3.10+、Pillow（含 jpg/png/webp/avif 编码支持，推荐 Pillow >= 12）、numpy。
在已安装依赖的 Python 环境中运行（本机可用带 Pillow + numpy 的 DSH bundled Python，把下方 `python` 换成该解释器路径）：

```powershell
python tools\make_samples.py
```

当前样本总大小约 515 KiB（脚本上限 1,500,000 字节）。所有方向/颜色/坐标布局都是固定常量，
`tests/WicDecodeTest/test_main.cpp` 中硬编码了同样的坐标与期望值；改动布局时两处需同步。

## 方向样本

`orient_1.jpg` … `orient_8.jpg`：同一幅 640x480 非对称彩色基准图，按 EXIF Orientation=1..8 把
“显示变换的逆变换”写入原始帧，再以 JPEG q95、4:4:4 保存，EXIF 中只带 Orientation 标签。
转正后的显示尺寸都是 640x480（方向 5–8 的存盘尺寸是 480x640）。

基准图布局：四角大色块（左上红、右上绿、左下蓝、右下黄）、四边中点色块（上青、下橙、左白、右紫）、
中心品红块（内含偏左上的小黑块）以及左上到右下的黑色对角线。

`orient_png_1.png` … `orient_png_8.png`：同样的原始帧但保存为无损 PNG，方向写在 `eXIf` 块
（TIFF 头 + IFD0 tag 274）。用于**逐像素完全相等**的方向正确性证明（JPEG 样本只能采样/均值比较）。

`orient_tiff_6.tiff` / `orient_webp_6.webp`（M4 新增）：左半红 RGB(220,40,40)、右半绿 RGB(40,180,70) 的
64x48 图像，原始帧为显示变换的逆变换（ROTATE_90，存盘 48x64）；TIFF 在 IFD0 写 Orientation=6，
WebP 在 EXIF 块写 Orientation=6。解码/readMetadata 必须报 orientation=6、显示尺寸 64x48、左红右绿。
`orient_webp_6.webp` 为无损 WebP，`orient_tiff_6.tiff` 为无压缩 TIFF。

## 基础样本

| 文件 | 内容 / 期望 |
| --- | --- |
| `alpha.png` | 240x160 RGBA。背景 RGBA(17,200,250,0)（RGB 故意非 0，预乘后必须为 0）；半透明块 (200,100,50,128)、(240,80,160,64)、(255,255,255,200)；不透明块 (10,120,230,255)。 |
| `stripes_1px.png` | 64x32 RGB，偶数列黑、奇数列白，用于 1px 保真检查。 |
| `fake_ext_png.jpg` | 96x64 四象限图（左上红、右上绿、左下蓝、右下黄），内容为 PNG，扩展名 `.jpg`。 |
| `IMG_1.jpg` | 800x600 JPEG q90：顶部青色带、底部橙色带、大号 “1”。 |
| `IMG_2.png` | 800x600 RGBA：透明背景、圆角矩形（不透明）、半透明黄带、大号 “2”，含透明/半透明像素。 |
| `IMG_10.jpg` | 800x600 **progressive** JPEG q90：顶部紫色带、底部绿色带、大号 “10”。 |
| `IMG_11.jpg` | 真实 JPEG 截断约 50%，已断言不含 `FF D9`（无 EOI）。解码必须 DecodeFailed 且无像素。 |
| `truncated.png` | `IMG_2.png` 截断约 50%，已断言不含 `IEND`。解码必须 DecodeFailed 且无像素。 |
| `not_image.jpg` | UTF-8 文本，不是图片（probeFormat → Other，解码 → UnsupportedFormat）。 |
| `palette_trns.png` | 32x24 调色板 PNG，带 `tRNS` 块（索引 0 透明），用于 hasAlpha 检测。 |

## 多格式静图样本（M4）

| 文件 | 内容 / 期望 |
| --- | --- |
| `sample.bmp` | 32x24 24bpp BMP，纯色 RGB(180,120,60) → BGRA(60,120,180)，无 alpha。 |
| `sample.gif` | 32x24 静态 GIF（不透明）：底色 RGB(60,150,200)，矩形 (8,4)-(23,19) 为 RGB(240,200,40)。 |
| `sample.tiff` | 32x24 TIFF，像素与 `sample.gif` 相同（底色 + 矩形），无 alpha。 |
| `sample.ico` | 32x32 RGBA ICO：透明背景、半径 10–12 的半透明蓝环（alpha=128，预乘后 BGRA(100,55,15,128)）、蓝圆 RGB(30,110,200) 与黄心 RGB(250,230,40)。采样点：中心 (16,16) 黄；左 (8,16) 蓝；(8,8) 半透明环；(1,1) 全透明。hasAlpha=true。 |
| `sample.webp` | 48x32 **无损** WebP：紫底 RGB(90,60,160)，矩形 (6,6)-(41,25) 橙 RGB(230,120,40)。像素精确。 |
| `sample.avif` | 48x32 有损 AVIF（Pillow quality=50）：紫底 + 橙色矩形，解码颜色需容差比较（±45）。 |
| `sample.heic` | 64x48 合法 HEIC（HEVC 主图，755 字节）：顶部 1/4 青带 RGB(220,150,30)、中下矩形 RGB(230,60,30)、其余 RGB(60,190,200)。由 Windows WIC HEIF 编码器（`CLSID_WICHeifEncoder`）对固定布局一次性编码后以 base64 内嵌进 `make_samples.py`。解码依赖系统安装 Microsoft HEIF Image Extensions + HEVC Video Extensions；缺失时 decodeFile 必须返回 UnsupportedFormat。有损容差 ±20。 |
| `alpha.webp` | 32x24 RGBA 无损 WebP：透明背景、半透明块 (200,100,50,128)（预乘 BGRA(25,50,100,128)）、不透明块 (20,90,160,255)。hasAlpha=true，预乘不变量。 |
| `multipage.tiff` | 32x24 两页 TIFF（第 1 页 RGB(60,150,200)、第 2 页 RGB(240,200,40)）。**不是动画**：probeAnimation → frameCount=1、isAnimated=false；frameIndex=1 → DecodeFailed。 |
| `sniff_heic.bin` | 仅含 ISO-BMFF `ftyp`（heic/mif1）头的 24 字节文件，只用于嗅探/错误路径；解码应得到清晰的 DecodeFailed 或 UnsupportedFormat，绝不崩溃。 |
| `sniff_avif.bin` | 仅当 Pillow 缺 AVIF 编码器时才会写出的嗅探用 ftyp 头（本机有 Pillow AVIF，不会出现）。 |
| `truncated.bmp` / `truncated.webp` / `truncated.avif` / `truncated.heic` | 对应样本截断约 50%；解码返回 DecodeFailed（avif/heic 在缺系统解码器时可返回 UnsupportedFormat）且无像素。 |
| `truncated.tiff` / `truncated.ico` | 仅保留前 16 字节（TIFF 头 / ICO 目录被切断）；解码返回 DecodeFailed 且无像素。 |

## 动画样本（M4）

所有动画均为手工构造（`make_samples.py` 内含 GIF LZW 编码器、RIFF/WebP 封装器与 APNG 块写入器），
并用 Pillow 自带解码器自检可读。逐帧期望像素写在 `test_main.cpp` 中；坐标为 64x48 画布的原点左上。

### `anim_gif.gif` —— GIF89a，4 帧，NETSCAPE loop=1（总播放 2 次），时长 100/50/150/20 ms

| 帧 | 图像描述符矩形 | 内容 | disposal | 透明 |
| --- | --- | --- | --- | --- |
| 0 | (0,0) 64x48 | 全画布红 RGB(220,40,40) | 1 | 否 |
| 1 | (16,12) 32x24 | 绿 RGB(40,180,70)，左上 8x8 透明洞 | 2（清为透明） | 是 |
| 2 | (32,24) 32x24 | 蓝 RGB(40,70,210) | 3（恢复上一画面） | 是 |
| 3 | (8,32) 16x16 | 黄 RGB(240,220,30) | 1 | 是 |

期望：帧 0 全红；帧 1 洞处露红、其余绿色矩形；帧 2 帧 1 矩形清为透明（(20,14) 透明），蓝矩形覆盖处为蓝；
帧 3 帧 2 的蓝被“恢复上一画面”撤销（(40,30) 透明、(56,40) 红），(12,40) 黄。帧 2、3 含 alpha<255 像素。

### `anim_webp.webp` —— 动画 WebP，5 帧，ANIM loop=2（总播放 3 次），时长 100/50/150/20/30 ms

| 帧 | ANMF 矩形 | 内容（straight RGBA） | blend | dispose |
| --- | --- | --- | --- | --- |
| 0 | (0,0) 64x48 | 红 (220,40,40,255) | alpha blend | 无 |
| 1 | (16,12) 32x24 | 半透明绿 (40,180,70,128) | alpha blend | 无 |
| 2 | (32,24) 32x24 | 半透明蓝 (40,70,210,128) | **不混合**（替换） | 无 |
| 3 | (8,32) 16x16 | 黄 (240,220,30,255) | alpha blend | 背景（清为透明） |
| 4 | (0,0) 8x8 | 白 (255,255,255,255) | alpha blend | 无 |

期望：帧 1 (40,20) ≈ 预乘 BGRA(55,110,130,255)；帧 2 (40,30) ≈ (105,35,20,128)（被替换而非叠加）、(20,14) 仍为帧 1 的混合绿；
帧 3 (12,36) 黄；帧 4 (2,2) 白、(12,36) 透明（帧 3 矩形被处置）、(40,30) 仍为半透明蓝。

### `anim_apng.png` —— APNG（RGBA），默认图参与，4 帧，num_plays=3，时长 100/50/150/20 ms

| 帧 | fcTL 矩形 | 内容 | dispose_op | blend_op |
| --- | --- | --- | --- | --- |
| 0（默认图） | (0,0) 64x48 | 红 (220,40,40,255) | 0 NONE | 0 SOURCE |
| 1 | (16,12) 32x24 | 半透明绿 (40,180,70,128) | 1 BACKGROUND | 1 OVER |
| 2 | (32,24) 32x24 | 蓝 (40,70,210,255) | 2 PREVIOUS | 0 SOURCE |
| 3 | (8,32) 16x16 | 黄 (240,220,30,255) | 0 | 1 OVER |

期望与 `anim_gif.gif` 同类：帧 1 为半透明绿 OVER 红（(40,20) ≈ 预乘 BGRA(55,110,130,255)）；帧 2 (20,14) 透明、(40,30) 蓝；
帧 3 帧 2 被恢复为绘制前状态（(40,30) 透明、(56,40) 红），(12,40) 黄。

### `anim_apng_nodefault.png` —— APNG，默认图**不参与**动画（首个 fcTL 在 IDAT 之后）

默认图（IDAT）为 64x48 纯品红 RGB(200,40,200) 的独立海报静帧。可播放动画帧只有 3 帧（fcTL+fdAT，序号从 0 开始）：

| 播放帧 | 矩形 | 内容 | dispose_op | blend_op |
| --- | --- | --- | --- | --- |
| 0 | (0,0) 64x48 | 青绿 (20,160,160,255) | 0 | 0 |
| 1 | (16,16) 16x16 | 黄 (240,220,30,255) | 1 BACKGROUND | 1 OVER |
| 2 | (0,0) 16x16 | 白 (255,255,255,255) | 0 | 0 |

num_plays=0（无限循环），时长均为 100 ms。probeAnimation 必须报 frameCount=3、defaultImageParticipates=false；
decodeFile(frameIndex=kDefaultImageFrame) 返回品红海报（frameIndex 保留 kDefaultImageFrame 哨兵、frameDurationMs=0）。

### `anim_apng_rgb.png` —— APNG，RGB（颜色类型 2），默认图参与，2 帧，num_plays=2，时长 30/70 ms

帧 0 全画布红 RGB(220,40,40)；帧 1 矩形 (16,12) 32x24 绿 RGB(40,180,70)（SOURCE）。无 alpha。

### `anim_apng_indexed.png` —— APNG，索引色（颜色类型 3）+ tRNS，默认图参与，3 帧，无限循环，时长 100/50/150 ms

调色板：0 透明（tRNS）、1 红 (220,40,40)、2 绿 (40,180,70)、3 蓝 (40,70,210)、4 黄 (240,220,30)。
帧 0 全红；帧 1 矩形 (16,12) 32x24 绿色，左上 8x8 索引 0 透明洞（OVER，透出红底）；帧 2 矩形 (32,24) 32x24 蓝（SOURCE）。
独立帧 PNG 重建必须原样复制 `PLTE`/`tRNS`：帧 1 的 (17,13) 必须是红色而非黑色/不透明。

### 截断 / 坏块

| 文件 | 期望 |
| --- | --- |
| `truncated_anim_gif.gif` | `anim_gif.gif` 截断 50%（无 0x3B 结束标记/子块被切断）→ DecodeFailed、无像素；probeAnimation frameCount=0。 |
| `truncated_anim_webp.webp` | `anim_webp.webp` 截断 50%（RIFF 声明长度超出文件）→ DecodeFailed；probeAnimation frameCount=0。 |
| `truncated_anim_apng.png` | `anim_apng.png` 截断 50%（块/ IEND 不完整）→ DecodeFailed；probeAnimation frameCount=0。 |
| `bad_apng_frames.png` | acTL 声明 3 帧但实际只有 2 个 fcTL → DecodeFailed；probeAnimation frameCount=0。 |
| `bad_webp_noanim.webp` | ANMF 帧存在但缺少 ANIM 块 → DecodeFailed；probeAnimation frameCount=0。 |

## 备注

- `IMG_11.jpg` / `truncated.png` 的截断位置是源文件字节数的一半（并回溯到不含结束标记的位置）。
- 样本不含时间戳或随机数；图像编码由 Pillow 完成，同一 Pillow 版本下输出确定。
- `sample.heic` 的字节内嵌在 `make_samples.py`（`HEIC_B64`）中；脚本无法在任意机器上重新编码 HEIC，
  因此以固定字节保证可重复。解码测试在本机（已装 HEIF/HEVC 扩展）断言成功；未装扩展的环境接受 UnsupportedFormat。
- 动画 GIF/WebP/APNG 的帧表、时长、循环与像素期望与 `tests/WicDecodeTest/test_main.cpp` 一一对应；
  新增/调整动画布局时需同步 `tools/make_samples.py` 与测试期望。
- AVIF/HEIF 在本机 WIC 上只暴露单帧：`probeAnimation` 报 isAnimated=false / frameCount=1，按静图处理（已知限制）。
