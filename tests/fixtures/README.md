# 拾景 WIC 解码器测试样本（tests/fixtures）

由 [`tools/make_samples.py`](../../tools/make_samples.py) 生成，脚本可重复运行并自检。
依赖：Python 3.10+、Pillow（含 jpg/png/webp/avif 编码支持，推荐 Pillow >= 12）、numpy。
在已安装依赖的 Python 环境中运行（本机可用带 Pillow + numpy 的 DSH bundled Python，把下方 `python` 换成该解释器路径）：

```powershell
python tools\make_samples.py
```

当前样本总大小约 0.5 MB（脚本要求 < 1,500,000 字节）。所有方向/颜色/坐标布局都是固定常量，
`tests/WicDecodeTest/test_main.cpp` 中硬编码了同样的坐标与期望值；改动布局时两处需同步。

## 方向样本

`orient_1.jpg` … `orient_8.jpg`：同一幅 640x480 非对称彩色基准图，按 EXIF Orientation=1..8 把
“显示变换的逆变换”写入原始帧，再以 JPEG q95、4:4:4 保存，EXIF 中只带 Orientation 标签。
转正后的显示尺寸都是 640x480（方向 5–8 的存盘尺寸是 480x640）。

基准图布局：四角大色块（左上红、右上绿、左下蓝、右下黄）、四边中点色块（上青、下橙、左白、右紫）、
中心品红块（内含偏左上的小黑块）以及左上到右下的黑色对角线。

`orient_png_1.png` … `orient_png_8.png`：同样的原始帧但保存为无损 PNG，方向写在 `eXIf` 块
（TIFF 头 + IFD0 tag 274）。用于**逐像素完全相等**的方向正确性证明（JPEG 样本只能采样/均值比较）。

## 其他样本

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
| `sample.bmp` / `sample.gif` / `sample.tiff` / `sample.ico` / `sample.webp` / `sample.avif` | 小尺寸容器样本，用于嗅探（本机 WIC 也能解码 WebP/AVIF/TIFF）。 |
| `sniff_heic.bin` | 仅含 ISO-BMFF `ftyp`（heic/mif1）头的 24 字节文件，**只用于嗅探测试**，不是可解码的 HEIF。 |
| `palette_trns.png` | 32x24 调色板 PNG，带 `tRNS` 块（索引 0 透明），用于 hasAlpha 检测。 |

## 备注

- `IMG_11.jpg` / `truncated.png` 的截断位置是源文件字节数的一半（并回溯到不含结束标记的位置）。
- 样本不含时间戳或随机数；图像编码由 Pillow 完成，同一 Pillow 版本下输出确定。
- `sample.avif` 依赖 Pillow 的 AVIF 编码支持；若不可用，脚本会改写下仅用于嗅探的 `sniff_avif.bin`。
