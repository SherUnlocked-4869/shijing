#!/usr/bin/env python3
"""拾景（Shijing）图片查看器 —— 固定测试样本生成器。

依赖：Python 3.10+、Pillow（需带 jpg/png/webp/avif 支持，推荐 Pillow >= 12）、numpy。
本机可直接使用 DSH bundled Python（已带 Pillow + numpy）：
    <dependencies>/python/python.exe tools/make_samples.py
也可以：
    python tools/make_samples.py [--out tests/fixtures]

脚本可重复运行：每次覆盖生成同名文件，不读取时间/随机数，输出确定。
生成到 tests/fixtures（或 --out 指定目录），并在结束时自检：
  * JPEG 方向样本的 EXIF Orientation 正确、按 Pillow 的 exif_transpose 语义转正后与基准图一致；
  * PNG eXIf 方向样本无损，转正后逐像素等于基准图；
  * 截断样本不含 EOI / IEND；
  * 总大小必须小于 1.5 MiB。

固定布局常量（测试程序 test_main.cpp 依赖这些坐标，改动时需同步）：
  * orient_*.jpg / orient_png_*.png：640x480 基准图，四角/四边中点/中心的纯色块；
  * alpha.png：240x160 RGBA，透明背景 + 4 个色块；
  * stripes_1px.png：64x32 RGB，逐列黑白交替；
  * fake_ext_png.jpg：96x64 PNG 四象限图（内容为 PNG，扩展名 .jpg）；
  * IMG_1.jpg / IMG_2.png / IMG_10.jpg / IMG_11.jpg：800x600，大号编号；
  * IMG_11.jpg：真实 JPEG 截断约 50%；truncated.png：真实 PNG 截断约 50%。
"""
from __future__ import annotations

import argparse
import io
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

# ---- 固定布局 -------------------------------------------------------------
ORIENT_W, ORIENT_H = 640, 480
ALPHA_W, ALPHA_H = 240, 160
BIG_W, BIG_H = 800, 600
MAX_TOTAL_BYTES = 1_500_000  # 任务要求样本总大小 < 1.5 MB（十进制，留有余量）

# EXIF orientation k 的“显示变换”的逆变换：raw = base.transpose(INVERSE[k])。
# 显示（raw -> 正立）所需的 Pillow 操作见 FORWARD[k]，必须满足 FORWARD[k] ∘ INVERSE[k] = 恒等。
INVERSE = {
    1: None,
    2: Image.Transpose.FLIP_LEFT_RIGHT,
    3: Image.Transpose.ROTATE_180,
    4: Image.Transpose.FLIP_TOP_BOTTOM,
    5: Image.Transpose.TRANSPOSE,
    6: Image.Transpose.ROTATE_90,    # 逆时针 90 度；显示时顺时针 90 度
    7: Image.Transpose.TRANSVERSE,
    8: Image.Transpose.ROTATE_270,   # 逆时针 270 度；显示时逆时针 90 度
}
# Pillow ImageOps.exif_transpose 对 EXIF Orientation 的标准显示变换（等价于上面的逆操作）。
FORWARD = {
    1: None,
    2: Image.Transpose.FLIP_LEFT_RIGHT,
    3: Image.Transpose.ROTATE_180,
    4: Image.Transpose.FLIP_TOP_BOTTOM,
    5: Image.Transpose.TRANSPOSE,
    6: Image.Transpose.ROTATE_270,
    7: Image.Transpose.TRANSVERSE,
    8: Image.Transpose.ROTATE_90,
}

# alpha.png 的色块布局与取值（test_main.cpp 中硬编码了同样内容）。
ALPHA_BG = (17, 200, 250, 0)        # RGB 故意非 0：预乘后必须变成 (0,0,0,0)
ALPHA_BLOCKS = [
    # (x0, y0, x1, y1, rgba, 说明)  左上角含，右下角不含
    (20, 20, 100, 80, (200, 100, 50, 128), "semi A"),
    (120, 20, 220, 80, (240, 80, 160, 64), "semi B"),
    (20, 100, 100, 140, (10, 120, 230, 255), "opaque C"),
    (120, 100, 220, 140, (255, 255, 255, 200), "semi D"),
]


def orientation_exif(orientation: int) -> bytes:
    exif = Image.Exif()
    exif[0x0112] = orientation  # Orientation (IFD0 tag 274)
    return exif.tobytes()


def load_font(size: int):
    for name in ("arialbd.ttf", "segoeuib.ttf", "arial.ttf"):
        p = Path("C:/Windows/Fonts") / name
        if p.exists():
            try:
                return ImageFont.truetype(str(p), size)
            except OSError:
                pass
    try:
        return ImageFont.load_default(size=size)
    except TypeError:  # 老版本 Pillow
        return ImageFont.load_default()


def draw_number(img: Image.Image, text: str, size: int, fill, stroke_width: int = 0, stroke_fill=None):
    d = ImageDraw.Draw(img)
    d.text((img.width / 2, img.height / 2), text, font=load_font(size), fill=fill,
           anchor="mm", stroke_width=stroke_width, stroke_fill=stroke_fill)


# ---- 基准图 ---------------------------------------------------------------
def make_orientation_base() -> Image.Image:
    """640x480 非对称彩色图：四角、四边中点、中心各有足够大的纯色块，便于采样断言。"""
    w, h = ORIENT_W, ORIENT_H
    yy, xx = np.mgrid[0:h, 0:w]
    r = (24 + 140 * xx / (w - 1)).astype(np.uint8)
    g = (36 + 120 * yy / (h - 1)).astype(np.uint8)
    b = np.full((h, w), 118, np.uint8)
    img = Image.fromarray(np.dstack([r, g, b]).copy(), "RGB")
    d = ImageDraw.Draw(img)

    def patch(box, rgb):
        d.rectangle(box, fill=rgb)

    patch((16, 16, 115, 115), (230, 35, 35))              # 左上：红
    patch((w - 116, 16, w - 17, 115), (35, 190, 60))      # 右上：绿
    patch((16, h - 116, 115, h - 17), (35, 70, 230))      # 左下：蓝
    patch((w - 116, h - 116, w - 17, h - 17), (245, 220, 25))  # 右下：黄
    patch((w // 2 - 40, 16, w // 2 + 40, 76), (20, 210, 220))      # 上中：青
    patch((w // 2 - 40, h - 77, w // 2 + 40, h - 17), (250, 140, 20))  # 下中：橙
    patch((16, h // 2 - 40, 76, h // 2 + 40), (245, 245, 245))     # 左中：白
    patch((w - 77, h // 2 - 40, w - 17, h // 2 + 40), (70, 20, 110))  # 右中：紫
    patch((w // 2 - 50, h // 2 - 50, w // 2 + 50, h // 2 + 50), (215, 40, 190))  # 中心：品红
    # 中心块内再加一个不对称的小黑块（左上角），帮助人工核对方向。
    d.rectangle((w // 2 - 50, h // 2 - 50, w // 2 - 26, h // 2 - 26), (20, 20, 20))
    # 一条从左上到右下的黑色对角线，使整图在任意方向都有明显的不对称性。
    d.line((0, 0, w - 1, h - 1), fill=(0, 0, 0), width=4)
    return img


def make_alpha() -> Image.Image:
    arr = np.empty((ALPHA_H, ALPHA_W, 4), np.uint8)
    arr[:, :] = ALPHA_BG
    img = Image.fromarray(arr, "RGBA")
    d = ImageDraw.Draw(img)
    for (x0, y0, x1, y1, rgba, _name) in ALPHA_BLOCKS:
        d.rectangle((x0, y0, x1 - 1, y1 - 1), fill=rgba)
    return img


def make_stripes() -> Image.Image:
    arr = np.zeros((32, 64, 3), np.uint8)
    arr[:, 1::2] = 255  # 偶数列黑，奇数列白
    return Image.fromarray(arr, "RGB")


def make_fake_ext_png() -> Image.Image:
    """96x64 四象限纯色图：左上红、右上绿、左下蓝、右下黄。"""
    arr = np.empty((64, 96, 3), np.uint8)
    arr[:32, :48] = (220, 40, 40)
    arr[:32, 48:] = (40, 180, 70)
    arr[32:, :48] = (40, 70, 210)
    arr[32:, 48:] = (235, 210, 30)
    return Image.fromarray(arr, "RGB")


def make_img1() -> Image.Image:
    img = Image.new("RGB", (BIG_W, BIG_H), (245, 245, 245))
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, BIG_W - 1, 59), fill=(0, 150, 160))       # 顶部青色带
    d.rectangle((0, BIG_H - 40, BIG_W - 1, BIG_H - 1), fill=(240, 150, 30))  # 底部橙色带
    draw_number(img, "1", 430, (20, 30, 90))
    return img


def make_img2() -> Image.Image:
    """800x600 RGBA：透明背景 + 半透明区 + 不透明编号。"""
    img = Image.new("RGBA", (BIG_W, BIG_H), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((60, 60, BIG_W - 61, BIG_H - 61), radius=40,
                        fill=(20, 90, 160, 255), outline=(250, 250, 250, 255), width=12)
    d.rectangle((84, 430, BIG_W - 85, BIG_H - 85), fill=(255, 220, 60, 110))  # 半透明黄色带
    draw_number(img, "2", 380, (255, 255, 255, 255), stroke_width=10, stroke_fill=(10, 40, 90, 255))
    return img


def make_img10() -> Image.Image:
    img = Image.new("RGB", (BIG_W, BIG_H), (225, 238, 250))
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, BIG_W - 1, 59), fill=(110, 40, 160))
    d.rectangle((0, BIG_H - 40, BIG_W - 1, BIG_H - 1), fill=(40, 170, 90))
    draw_number(img, "10", 340, (30, 30, 30))
    return img


def make_img11_source() -> Image.Image:
    img = Image.new("RGB", (BIG_W, BIG_H), (250, 246, 232))
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, 139, BIG_H - 1), fill=(200, 60, 60))
    d.rectangle((BIG_W - 140, 0, BIG_W - 1, BIG_H - 1), fill=(60, 90, 200))
    for y in range(0, BIG_H, 80):
        d.rectangle((180, y + 10, BIG_W - 180, y + 30), fill=(40, 150, 110))
    draw_number(img, "11", 360, (25, 25, 25))
    return img


def make_palette_trns() -> Image.Image:
    img = Image.new("P", (32, 24), 0)
    palette = [0, 0, 0, 220, 40, 40, 40, 180, 70] + [0] * (256 * 3 - 9)
    img.putpalette(palette)
    d = ImageDraw.Draw(img)
    d.rectangle((4, 4, 27, 19), fill=1)
    img.info["transparency"] = 0  # 让 Pillow 写入 tRNS 块（索引 0 透明）
    return img


# ---- 编码辅助 -------------------------------------------------------------
def encode_jpeg(img: Image.Image, orientation: int | None = None, *, quality: int = 95,
                progressive: bool = False) -> bytes:
    b = io.BytesIO()
    kwargs = dict(format="JPEG", quality=quality, subsampling=0, optimize=True, progressive=progressive)
    if orientation is not None:
        kwargs["exif"] = orientation_exif(orientation)
    img.save(b, **kwargs)
    return b.getvalue()


def encode_png(img: Image.Image, orientation: int | None = None) -> bytes:
    b = io.BytesIO()
    kwargs = dict(format="PNG", optimize=True)
    if orientation is not None:
        kwargs["exif"] = orientation_exif(orientation)
    img.save(b, **kwargs)
    return b.getvalue()


def png_chunk_types(data: bytes):
    pos = 8
    out = []
    while pos + 8 <= len(data):
        (ln,) = struct.unpack(">I", data[pos:pos + 4])
        typ = data[pos + 4:pos + 8]
        out.append(typ.decode("latin1"))
        pos += 12 + ln
        if typ == b"IEND":
            break
    return out


# ---- 主流程 ---------------------------------------------------------------
def main() -> int:
    default_out = Path(__file__).resolve().parents[1] / "tests" / "fixtures"
    ap = argparse.ArgumentParser(description="生成拾景 WIC 解码器测试样本（tests/fixtures）。")
    ap.add_argument("--out", default=str(default_out), help="输出目录（默认 tests/fixtures）")
    args = ap.parse_args()
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    written: list[tuple[str, int]] = []

    def save(name: str, data: bytes) -> None:
        (out / name).write_bytes(data)
        written.append((name, len(data)))

    base = make_orientation_base()
    base_arr = np.asarray(base, dtype=np.int16)

    # 1) 8 个方向的 JPEG 样本 + 8 个方向的 PNG eXIf 无损样本。
    for k in range(1, 9):
        op = INVERSE[k]
        raw = base if op is None else base.transpose(op)
        # 自检：显示变换应还原基准图。
        fwd = FORWARD[k]
        restored = raw if fwd is None else raw.transpose(fwd)
        assert np.array_equal(np.asarray(restored), base_arr.astype(np.uint8)), f"orientation {k} inverse/forward mismatch"
        jpg = encode_jpeg(raw, k, quality=95)
        assert jpg[:2] == b"\xff\xd8", "JPEG SOI missing"
        save(f"orient_{k}.jpg", jpg)
        png = encode_png(raw, k)
        assert "eXIf" in png_chunk_types(png), f"PNG eXIf chunk missing for orientation {k}"
        save(f"orient_png_{k}.png", png)

    # 2) alpha.png / stripes_1px.png / fake_ext_png.jpg
    save("alpha.png", encode_png(make_alpha()))
    save("stripes_1px.png", encode_png(make_stripes()))
    save("fake_ext_png.jpg", encode_png(make_fake_ext_png()))

    # 3) IMG_* 与截断样本
    img1_bytes = encode_jpeg(make_img1(), quality=90)
    save("IMG_1.jpg", img1_bytes)
    img2_bytes = encode_png(make_img2())
    save("IMG_2.png", img2_bytes)
    save("IMG_10.jpg", encode_jpeg(make_img10(), quality=90, progressive=True))
    img11 = encode_jpeg(make_img11_source(), quality=92)
    cut = len(img11) // 2
    while cut > 0 and b"\xff\xd9" in img11[:cut]:
        cut -= 1
    assert cut > 0 and b"\xff\xd9" not in img11[:cut]
    save("IMG_11.jpg", img11[:cut])
    cut_png = len(img2_bytes) // 2
    while cut_png > 0 and b"IEND" in img2_bytes[:cut_png]:
        cut_png -= 1
    assert cut_png > 0 and b"IEND" not in img2_bytes[:cut_png]
    save("truncated.png", img2_bytes[:cut_png])

    # 4) 非图片文本
    save("not_image.jpg", ("拾景测试样本：这不是图片，只是一段文本。\n" * 8).encode("utf-8"))

    # 5) 仅用于容器嗅探/解码覆盖的小样本
    bmp = Image.new("RGB", (32, 24), (180, 120, 60))
    b = io.BytesIO(); bmp.save(b, format="BMP"); save("sample.bmp", b.getvalue())
    gif = Image.new("RGB", (32, 24), (60, 150, 200))
    ImageDraw.Draw(gif).rectangle((8, 4, 23, 19), fill=(240, 200, 40))
    b = io.BytesIO(); gif.save(b, format="GIF"); save("sample.gif", b.getvalue())
    b = io.BytesIO(); gif.save(b, format="TIFF"); save("sample.tiff", b.getvalue())
    ico_src = Image.new("RGBA", (32, 32), (30, 110, 200, 255))
    ImageDraw.Draw(ico_src).ellipse((6, 6, 25, 25), fill=(250, 230, 40, 255))
    b = io.BytesIO(); ico_src.save(b, format="ICO", sizes=[(32, 32)]); save("sample.ico", b.getvalue())
    webp = Image.new("RGB", (48, 32), (90, 60, 160))
    ImageDraw.Draw(webp).rectangle((6, 6, 41, 25), fill=(230, 120, 40))
    b = io.BytesIO(); webp.save(b, format="WEBP", quality=70); save("sample.webp", b.getvalue())
    try:
        b = io.BytesIO(); webp.save(b, format="AVIF", quality=50); save("sample.avif", b.getvalue())
    except Exception as exc:  # AVIF 编码器缺失时退化为仅嗅探用 ftyp 头
        print(f"[warn] Pillow AVIF 编码不可用（{exc}）；写 sniff_avif.bin 仅用于容器嗅探", file=sys.stderr)
        save("sniff_avif.bin", struct.pack(">I4s4sI4s", 20, b"ftyp", b"avif", 0, b"mif1"))
    # HEIF：仅需容器嗅探，写最小的 ftyp 头（无真实图像数据，不用于解码测试）。
    save("sniff_heic.bin", struct.pack(">I4s4sI4s4s", 24, b"ftyp", b"heic", 0, b"mif1", b"heic"))
    save("palette_trns.png", encode_png(make_palette_trns()))

    # 6) 自检：重新读取方向样本，按 Pillow 的标准 EXIF 语义转正后应与基准图一致。
    for k in range(1, 9):
        with Image.open(out / f"orient_{k}.jpg") as im:
            assert im.getexif().get(274) == k, f"orient_{k}.jpg orientation tag = {im.getexif().get(274)}"
            raw = im.convert("RGB")
            fwd = FORWARD[k]
            shown = raw if fwd is None else raw.transpose(fwd)
            assert shown.size == base.size, f"orient_{k}.jpg shown size {shown.size}"
            mean = float(np.abs(np.asarray(shown, np.int16) - base_arr).mean())
            assert mean < 6.0, f"orient_{k}.jpg mean abs diff {mean:.2f} too large"
        with Image.open(out / f"orient_png_{k}.png") as im:
            assert im.getexif().get(274) == k, f"orient_png_{k}.png orientation tag missing"
            fwd = FORWARD[k]
            shown = im if fwd is None else im.transpose(fwd)
            assert np.array_equal(np.asarray(shown.convert("RGB")), base_arr.astype(np.uint8)), f"orient_png_{k}.png not lossless-equal"

    total = sum(size for _, size in written)
    print(f"生成目录: {out}")
    print("文件".ljust(26) + "字节".rjust(10))
    for name, size in sorted(written):
        print(name.ljust(26) + str(size).rjust(10))
    print("合计".ljust(26) + str(total).rjust(10) + f"  ({total / 1024:.1f} KiB, 上限 {MAX_TOTAL_BYTES} bytes)")
    if total >= MAX_TOTAL_BYTES:
        print(f"ERROR: 样本总大小 {total} 超过上限 {MAX_TOTAL_BYTES}", file=sys.stderr)
        return 1
    print("自检通过：8 个 JPEG/PNG eXIf 方向样本语义正确，截断样本无 EOI/IEND。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
