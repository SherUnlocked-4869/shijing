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
  * 手工构造的动画 GIF / 动画 WebP / APNG 可被 Pillow 解码器读取（帧数/循环）；
  * 截断样本不含 EOI / IEND；
  * 总大小必须小于 1.5 MiB。

M4 新增样本（详见 tests/fixtures/README.md）：
  * 静图：sample.bmp/gif/tiff/ico/webp/avif、alpha.webp、orient_tiff_6.tiff、orient_webp_6.webp、
    multipage.tiff、truncated.{bmp,tiff,ico,webp,avif,heic}；
  * 合法 HEIC：sample.heic 由 Windows WIC HEIF 编码器一次性编码后以 base64 内嵌（HEIC_B64）；
  * 动画：anim_gif.gif（4 帧，disposal 1/2/3，NETSCAPE loop=1）、anim_webp.webp（5 帧，blend/no-blend/dispose-background）、
    anim_apng.png（4 帧，默认图参与）、anim_apng_nodefault.png（默认图不参与，海报+3 帧）、anim_apng_rgb.png、
    anim_apng_indexed.png（PLTE+tRNS）；
  * 坏块：bad_apng_frames.png（acTL 帧数不一致）、bad_webp_noanim.webp（缺 ANIM）、truncated_anim_*。
  动画容器由本脚本内的 GIF LZW 编码器 / RIFF-WebP 封装器 / APNG 块写入器手工构造，布局与 test_main.cpp 的期望一一对应。

固定布局常量（测试程序 test_main.cpp 与 tests/fixtures/README.md 依赖这些坐标/颜色，改动时需同步）：
  * orient_*.jpg / orient_png_*.png：640x480 基准图，四角/四边中点/中心的纯色块；
  * alpha.png：240x160 RGBA，透明背景 + 4 个色块；
  * stripes_1px.png：64x32 RGB，逐列黑白交替；
  * fake_ext_png.jpg：96x64 PNG 四象限图（内容为 PNG，扩展名 .jpg）；
  * IMG_1.jpg / IMG_2.png / IMG_10.jpg / IMG_11.jpg：800x600，大号编号；
  * IMG_11.jpg：真实 JPEG 截断约 50%；truncated.png：真实 PNG 截断约 50%。
"""
from __future__ import annotations

import argparse
import base64
import io
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

# ---- 固定布局 -------------------------------------------------------------
ORIENT_W, ORIENT_H = 640, 480
ALPHA_W, ALPHA_H = 240, 160
BIG_W, BIG_H = 800, 600
MAX_TOTAL_BYTES = 1_500_000  # 任务要求样本总大小 < 1.5 MB（十进制，留有余量）

# sample.heic：由 Windows WIC HEIF 编码器（CLSID_WICHeifEncoder）对本脚本描述的固定 64x48 布局
# 一次性编码得到的合法 HEIC（HEVC 主图，755 字节）；内嵌固定字节以保证脚本可重复生成。
# 布局：顶部 1/4 青色带 RGB(220,150,30)、中间偏下矩形 RGB(230,60,30)、其余 RGB(60,190,200)。
HEIC_B64 = (
    "AAAAIGZ0eXBoZWljAAAAAG1pZjFoZWljbWlhZk1pSEIAAAE9bWV0YQAAAAAAAAAhaGRscgAAAAAAAAAAcGljdAAAAAAAAAAAAAAA"
    "AAAAAAAOcGl0bQAAAAAAAQAAACNpaW5mAAAAAAABAAAAFWluZmUCAAAAAAEAAGh2YzEAAAAAHmlsb2MAAAAARAAAAQABAAAAAQAA"
    "AaUAAAFOAAAAwWlwcnAAAACjaXBjbwAAABRpc3BlAAAAAAAAAEAAAAAwAAAAd2h2Y0MBAUAAAACwAAAAAAAD8AD8/fj4AQALA6AA"
    "AQAYQAEMAf//AUAAAAMAsAAAAwAAAwADKgJAoQABACpCAQEBQAAAAwCwAAADAAADAAOgIIMXKk7cuTcBDQIEAAADAZAAAAMBkCCi"
    "AAEAB0QBwHGAmyAAAAAQcGl4aQAAAAADCAgIAAAAFmlwbWEAAAAAAAAAAQABAwGCAwAAAEBmcmVlAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAFWbWRhdAAAAUooAa8LwOTQjr8uldaIv9+bZurFXVOov8Q+"
    "vkPSu7PCHHRUrJGnTmPL8HgCHOEFsilphg3FLCe+XGO/P1bALlQOoODHf6U0fhUui9/6kv/EmxA+NPxv5f5f99CIxsKOh6ersg5r"
    "TVbce299ZPKNf3Y7uBuB6CeEqyEraada7rsJfTozWPJ1KpGbBU80q9Ow3LUP20PHU7jm+/44N+h7kYF7pQtaXvhoNr0CtVVNBI8C"
    "hUjjQ6StMJSi0EIF/vJZG5KmWN7nE1Zgst316NB2saD/5L24R2Q4js3FN+cQnkEYqCSJ7ivu09H6WFY8gEixsAiz1ZT0c7GrNeub"
    "r9YUSX1JBm7sMCDCGg6nJuWvmvAhXmkVNRV6t0cgT0Rcg4C/tJST1+B4E3y7wyEF1Vsul21FyuqvZTy4/stekAor347spi12ZpLY"
    "OOIAf4A="
)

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


# ---- 动画/多格式样本构造辅助 ------------------------------------------------
def crc32_bytes(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def gif_lzw_encode(indices, min_code_size: int) -> bytes:
    """GIF LZW 编码（输出码流字节，不含子块长度前缀）。表满时按规范发 clear 并重置。"""
    clear = 1 << min_code_size
    end = clear + 1
    table = {bytes([i]): i for i in range(clear)}
    next_code = end + 1
    code_size = min_code_size + 1
    out = bytearray()
    state = {"bitbuf": 0, "bitcnt": 0}

    def emit(code: int) -> None:
        state["bitbuf"] |= code << state["bitcnt"]
        state["bitcnt"] += code_size
        while state["bitcnt"] >= 8:
            out.append(state["bitbuf"] & 0xFF)
            state["bitbuf"] >>= 8
            state["bitcnt"] -= 8

    emit(clear)
    if indices:
        w = bytes([indices[0]])
        for k in indices[1:]:
            wk = w + bytes([k])
            if wk in table:
                w = wk
                continue
            emit(table[w])
            if next_code < 4096:
                table[wk] = next_code
                next_code += 1
                if next_code == (1 << code_size) and code_size < 12:
                    code_size += 1
            else:
                emit(clear)
                table = {bytes([i]): i for i in range(clear)}
                next_code = end + 1
                code_size = min_code_size + 1
            w = bytes([k])
        emit(table[w])
    emit(end)
    if state["bitcnt"] > 0:
        out.append(state["bitbuf"] & 0xFF)
    return bytes(out)


def gif_subblocks(data: bytes) -> bytes:
    out = bytearray()
    for i in range(0, len(data), 255):
        chunk = data[i:i + 255]
        out.append(len(chunk))
        out += chunk
    out.append(0)
    return bytes(out)


GIF_PALETTE = [
    (0, 0, 0),        # 0：透明色索引（GCE 透明标志置位时）
    (220, 40, 40),    # 1 红
    (40, 180, 70),    # 2 绿
    (40, 70, 210),    # 3 蓝
    (240, 220, 30),   # 4 黄
    (255, 255, 255),  # 5 白
]


def build_gif(width: int, height: int, frames, loop=None, palette=GIF_PALETTE, bg_index: int = 0) -> bytes:
    """手工构造 GIF89a：全局 256 色调色板、min code size 8、每帧独立 GCE。
    frames: [{rect:(x,y,w,h), indices:[w*h], delay_cs, disposal, transparent}]"""
    out = bytearray(b"GIF89a")
    out += struct.pack("<HHBBB", width, height, 0xF7, bg_index, 0)  # GCT 标志 + 256 色
    pal = list(palette) + [(0, 0, 0)] * (256 - len(palette))
    for rgb in pal:
        out += bytes(rgb)
    if loop is not None:
        out += b"\x21\xFF\x0BNETSCAPE2.0\x03\x01" + struct.pack("<H", loop) + b"\x00"
    for f in frames:
        x, y, w, h = f["rect"]
        assert len(f["indices"]) == w * h, "gif frame index count mismatch"
        packed_gc = ((f.get("disposal", 0) & 0x07) << 2) | (1 if f.get("transparent", False) else 0)
        out += b"\x21\xF9\x04" + struct.pack("<BHB", packed_gc, f.get("delay_cs", 0), 0) + b"\x00"
        out += b"\x2C" + struct.pack("<HHHHB", x, y, w, h, 0)  # 无局部调色板、非隔行
        out += bytes([8]) + gif_subblocks(gif_lzw_encode(f["indices"], 8))
    out += b"\x3B"
    return bytes(out)


def png_chunk(typ: bytes, payload: bytes) -> bytes:
    return struct.pack(">I", len(payload)) + typ + payload + struct.pack(">I", crc32_bytes(typ + payload))


def _png_chunk_list(data: bytes):
    pos = 8
    out = []
    while pos + 8 <= len(data):
        (ln,) = struct.unpack(">I", data[pos:pos + 4])
        typ = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + ln]
        out.append((typ, payload))
        pos += 12 + ln
        if typ == b"IEND":
            break
    return out


def _png_encode_parts(img: Image.Image):
    """返回 (IHDR payload, IDAT 前的辅助块原始字节, 拼接后的 IDAT 压缩数据)。"""
    b = io.BytesIO()
    img.save(b, format="PNG", optimize=False)
    chunks = _png_chunk_list(b.getvalue())
    ihdr = next(p for t, p in chunks if t == b"IHDR")
    prefix = bytearray()
    idat = bytearray()
    for t, p in chunks:
        if t == b"IHDR":
            continue
        if t == b"IDAT":
            idat += p
        elif t in (b"PLTE", b"tRNS", b"gAMA", b"cHRM", b"sRGB", b"iCCP", b"sBIT"):
            prefix += png_chunk(t, p)
    return ihdr, bytes(prefix), bytes(idat)


def _apng_fctl(seq: int, w: int, h: int, x: int, y: int, delay_num: int, delay_den: int, dispose: int, blend: int) -> bytes:
    return png_chunk(b"fcTL", struct.pack(">IIIIIHHBB", seq, w, h, x, y, delay_num, delay_den, dispose, blend))


def build_apng(canvas_img: Image.Image, frames, loop: int = 0, default_participates: bool = True,
               poster_img: Image.Image | None = None) -> bytes:
    """手工构造 APNG。frames: [{img, x, y, delay:(num,den), dispose, blend}]，img 尺寸即帧尺寸。
    canvas_img 提供 IHDR 与 IDAT 前辅助块（PLTE/tRNS/...）；default_participates=True 时
    frames[0].img 覆盖整画布且其 IDAT 即默认图；False 时 poster_img（默认 canvas_img）写入 IDAT
    作为独立海报静帧，全部动画帧来自 fdAT。"""
    ihdr, prefix, _ = _png_encode_parts(canvas_img)
    chunks = [b"\x89PNG\r\n\x1a\n", png_chunk(b"IHDR", ihdr),
              png_chunk(b"acTL", struct.pack(">II", len(frames), loop)), prefix]
    seq = 0
    poster = poster_img if poster_img is not None else canvas_img
    if default_participates:
        f0 = frames[0]
        assert f0["img"].size == canvas_img.size and f0.get("x", 0) == 0 and f0.get("y", 0) == 0
        chunks.append(_apng_fctl(seq, f0["img"].width, f0["img"].height, 0, 0, *f0["delay"], f0["dispose"], f0["blend"]))
        seq += 1
        _, _, idat = _png_encode_parts(f0["img"])
        chunks.append(png_chunk(b"IDAT", idat))
        rest = frames[1:]
    else:
        _, _, idat = _png_encode_parts(poster)
        chunks.append(png_chunk(b"IDAT", idat))
        rest = frames
    for f in rest:
        img = f["img"]
        chunks.append(_apng_fctl(seq, img.width, img.height, f["x"], f["y"], *f["delay"], f["dispose"], f["blend"]))
        seq += 1
        _, _, data = _png_encode_parts(img)
        chunks.append(png_chunk(b"fdAT", struct.pack(">I", seq) + data))
        seq += 1
    chunks.append(png_chunk(b"IEND", b""))
    return b"".join(chunks)


def webp_chunk(fourcc: bytes, payload: bytes) -> bytes:
    return fourcc + struct.pack("<I", len(payload)) + payload + (b"\x00" if len(payload) & 1 else b"")


def webp_frame_payload(img: Image.Image) -> bytes:
    """单帧无损 WebP 编码，仅提取 ALPH/VP8 /VP8L 子块（丢弃 VP8X 等容器级块）。"""
    b = io.BytesIO()
    img.save(b, format="WEBP", lossless=True, quality=100, method=0, exact=True)
    data = b.getvalue()
    assert data[:4] == b"RIFF" and data[8:12] == b"WEBP"
    out = bytearray()
    pos = 12
    while pos + 8 <= len(data):
        fourcc = data[pos:pos + 4]
        (ln,) = struct.unpack("<I", data[pos + 4:pos + 8])
        if fourcc in (b"ALPH", b"VP8 ", b"VP8L"):
            out += data[pos:pos + 8 + ln + (ln & 1)]
        pos += 8 + ln + (ln & 1)
    assert out, "no WebP bitstream extracted"
    return bytes(out)


def build_anim_webp(width: int, height: int, frames, loop: int, with_anim: bool = True) -> bytes:
    """手工构造动画 WebP：VP8X + ANIM + ANMF（每帧无损 VP8L 子码流）。
    frames: [{img, x, y, duration, blend, dispose}]；x/y 必须为偶数（ANMF 以 2 像素为单位）。"""
    body = bytearray()
    body += webp_chunk(b"VP8X", bytes([0x12, 0, 0, 0]) + (width - 1).to_bytes(3, "little") + (height - 1).to_bytes(3, "little"))
    if with_anim:
        body += webp_chunk(b"ANIM", b"\x00\x00\x00\x00" + struct.pack("<H", loop))
    for f in frames:
        img = f["img"]
        assert f["x"] % 2 == 0 and f["y"] % 2 == 0
        flags = (0 if f.get("blend", True) else 1) | (2 if f.get("dispose", False) else 0)
        hdr = ((f["x"] // 2).to_bytes(3, "little") + (f["y"] // 2).to_bytes(3, "little") +
               (img.width - 1).to_bytes(3, "little") + (img.height - 1).to_bytes(3, "little") +
               f["duration"].to_bytes(3, "little") + bytes([flags]))
        body += webp_chunk(b"ANMF", hdr + webp_frame_payload(img))
    return b"RIFF" + struct.pack("<I", 4 + len(body)) + b"WEBP" + bytes(body)


def rgba_solid(w: int, h: int, rgba) -> Image.Image:
    arr = np.zeros((h, w, 4), np.uint8)
    arr[...] = rgba
    return Image.fromarray(arr, "RGBA")


def rgb_solid(w: int, h: int, rgb) -> Image.Image:
    arr = np.zeros((h, w, 3), np.uint8)
    arr[...] = rgb
    return Image.fromarray(arr, "RGB")


def p_indexed(w: int, h: int, indices, palette) -> Image.Image:
    """调色板 PNG（P 模式）：索引 0 透明（tRNS），其余颜色来自 palette。"""
    img = Image.new("P", (w, h), 0)
    pal = []
    for rgb in palette:
        pal += list(rgb)
    pal += [0] * (768 - len(pal))
    img.putpalette(pal)
    img.putdata(list(indices))
    img.info["transparency"] = 0
    return img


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

    # 5) 静图多格式样本（尺寸 / 像素 / alpha / 方向 / 截断）
    bmp = Image.new("RGB", (32, 24), (180, 120, 60))
    b = io.BytesIO(); bmp.save(b, format="BMP"); save("sample.bmp", b.getvalue())

    gif_static = Image.new("RGB", (32, 24), (60, 150, 200))
    ImageDraw.Draw(gif_static).rectangle((8, 4, 23, 19), fill=(240, 200, 40))
    b = io.BytesIO(); gif_static.save(b, format="GIF"); save("sample.gif", b.getvalue())
    b = io.BytesIO(); gif_static.save(b, format="TIFF"); save("sample.tiff", b.getvalue())

    # sample.ico：32x32 RGBA——透明背景、半透明环（alpha=128）、不透明蓝圆与黄心。
    yy, xx = np.mgrid[0:32, 0:32]
    dist = np.hypot(xx - 15.5, yy - 15.5)
    ico_arr = np.zeros((32, 32, 4), np.uint8)
    ico_arr[...] = (30, 110, 200, 255)
    ico_arr[dist > 10.0, 3] = 128
    ico_arr[dist > 12.0, 3] = 0
    ico_arr[dist <= 6.0] = (250, 230, 40, 255)
    b = io.BytesIO(); Image.fromarray(ico_arr, "RGBA").save(b, format="ICO", sizes=[(32, 32)])
    save("sample.ico", b.getvalue())

    # sample.webp：无损 48x32（底色紫、中间橙色矩形）。
    webp = Image.new("RGB", (48, 32), (90, 60, 160))
    ImageDraw.Draw(webp).rectangle((6, 6, 41, 25), fill=(230, 120, 40))
    b = io.BytesIO(); webp.save(b, format="WEBP", lossless=True, quality=100, method=0)
    save("sample.webp", b.getvalue())
    try:
        b = io.BytesIO(); webp.save(b, format="AVIF", quality=50); save("sample.avif", b.getvalue())
    except Exception as exc:  # AVIF 编码器缺失时退化为仅嗅探用 ftyp 头
        print(f"[warn] Pillow AVIF 编码不可用（{exc}）；写 sniff_avif.bin 仅用于容器嗅探", file=sys.stderr)
        save("sniff_avif.bin", struct.pack(">I4s4sI4s", 20, b"ftyp", b"avif", 0, b"mif1"))
    # 仅嗅探用的 HEIC ftyp 头（无图像数据；解码应得到 UnsupportedFormat 或 DecodeFailed，不能崩溃）。
    save("sniff_heic.bin", struct.pack(">I4s4sI4s4s", 24, b"ftyp", b"heic", 0, b"mif1", b"heic"))
    # 合法 HEIC（WIC HEIF 编码器产物，内嵌固定字节；解码依赖系统 HEIF/HEVC 扩展）。
    save("sample.heic", base64.b64decode(HEIC_B64))

    # alpha.webp：32x24 RGBA 无损；透明背景、半透明块 (200,100,50,128)、不透明块 (20,90,160,255)。
    aw = np.zeros((24, 32, 4), np.uint8)
    aw[4:12, 4:12] = (200, 100, 50, 128)
    aw[4:20, 16:28] = (20, 90, 160, 255)
    b = io.BytesIO(); Image.fromarray(aw, "RGBA").save(b, format="WEBP", lossless=True, quality=100, method=0, exact=True)
    save("alpha.webp", b.getvalue())

    # 方向样本：左半红 RGB(220,40,40)、右半绿 RGB(40,180,70)，原始帧为显示变换的逆变换 ROTATE_90；
    # TIFF 写 IFD0 Orientation=6，WebP 写 EXIF 块 Orientation=6。显示尺寸 64x48。
    obase = Image.new("RGB", (64, 48), (220, 40, 40))
    obase.paste((40, 180, 70), (32, 0, 64, 48))
    oraw = obase.transpose(Image.Transpose.ROTATE_90)
    b = io.BytesIO(); oraw.save(b, format="TIFF", exif=orientation_exif(6)); save("orient_tiff_6.tiff", b.getvalue())
    b = io.BytesIO(); oraw.save(b, format="WEBP", lossless=True, exif=orientation_exif(6)); save("orient_webp_6.webp", b.getvalue())

    # 多页 TIFF（2 页）：不是动画，probeAnimation 必须报 frameCount=1 / isAnimated=false。
    mp1 = Image.new("RGB", (32, 24), (60, 150, 200))
    mp2 = Image.new("RGB", (32, 24), (240, 200, 40))
    b = io.BytesIO(); mp1.save(b, format="TIFF", save_all=True, append_images=[mp2]); save("multipage.tiff", b.getvalue())

    def half(data: bytes) -> bytes:
        return data[: max(1, len(data) // 2)]

    save("truncated.bmp", half((out / "sample.bmp").read_bytes()))
    save("truncated.tiff", (out / "sample.tiff").read_bytes()[:16])
    save("truncated.ico", (out / "sample.ico").read_bytes()[:16])
    save("truncated.webp", half((out / "sample.webp").read_bytes()))
    if (out / "sample.avif").exists():
        save("truncated.avif", half((out / "sample.avif").read_bytes()))
    save("truncated.heic", half((out / "sample.heic").read_bytes()))

    # 6) 动画样本：GIF / 动画 WebP / APNG（手工构造，语义与 test_main.cpp 的期望值一一对应）
    # ---- anim_gif.gif（64x48，4 帧，loop=1 -> 总播放 2 次；延时 100/50/150/20 ms）
    gif_frames = []
    gif_frames.append({"rect": (0, 0, 64, 48), "indices": [1] * (64 * 48), "delay_cs": 10, "disposal": 1, "transparent": False})
    f1 = [2] * (32 * 24)
    for gy in range(8):
        for gx in range(8):
            f1[gy * 32 + gx] = 0  # 左上 8x8 透明洞：应露出画布底色（红）
    gif_frames.append({"rect": (16, 12, 32, 24), "indices": f1, "delay_cs": 5, "disposal": 2, "transparent": True})
    gif_frames.append({"rect": (32, 24, 32, 24), "indices": [3] * (32 * 24), "delay_cs": 15, "disposal": 3, "transparent": True})
    gif_frames.append({"rect": (8, 32, 16, 16), "indices": [4] * (16 * 16), "delay_cs": 2, "disposal": 1, "transparent": True})
    gif_anim = build_gif(64, 48, gif_frames, loop=1)
    save("anim_gif.gif", gif_anim)
    save("truncated_anim_gif.gif", half(gif_anim))

    # ---- anim_webp.webp（64x48，5 帧，loop=2 -> 总播放 3 次；延时 100/50/150/20/30 ms）
    wp_frames = [
        {"img": rgba_solid(64, 48, (220, 40, 40, 255)), "x": 0, "y": 0, "duration": 100, "blend": True, "dispose": False},
        {"img": rgba_solid(32, 24, (40, 180, 70, 128)), "x": 16, "y": 12, "duration": 50, "blend": True, "dispose": False},
        {"img": rgba_solid(32, 24, (40, 70, 210, 128)), "x": 32, "y": 24, "duration": 150, "blend": False, "dispose": False},
        {"img": rgba_solid(16, 16, (240, 220, 30, 255)), "x": 8, "y": 32, "duration": 20, "blend": True, "dispose": True},
        {"img": rgba_solid(8, 8, (255, 255, 255, 255)), "x": 0, "y": 0, "duration": 30, "blend": True, "dispose": False},
    ]
    webp_anim = build_anim_webp(64, 48, wp_frames, loop=2)
    save("anim_webp.webp", webp_anim)
    save("truncated_anim_webp.webp", half(webp_anim))
    # 坏块：ANMF 存在但缺少 ANIM 块（应 DecodeFailed，不能崩溃）。
    save("bad_webp_noanim.webp", build_anim_webp(64, 48, wp_frames[:2], loop=0, with_anim=False))

    # ---- anim_apng.png（RGBA，默认图参与，4 帧，num_plays=3；延时 100/50/150/20 ms）
    ap_frames = [
        {"img": rgba_solid(64, 48, (220, 40, 40, 255)), "x": 0, "y": 0, "delay": (1, 10), "dispose": 0, "blend": 0},
        {"img": rgba_solid(32, 24, (40, 180, 70, 128)), "x": 16, "y": 12, "delay": (5, 100), "dispose": 1, "blend": 1},
        {"img": rgba_solid(32, 24, (40, 70, 210, 255)), "x": 32, "y": 24, "delay": (15, 100), "dispose": 2, "blend": 0},
        {"img": rgba_solid(16, 16, (240, 220, 30, 255)), "x": 8, "y": 32, "delay": (2, 100), "dispose": 0, "blend": 1},
    ]
    apng_anim = build_apng(ap_frames[0]["img"], ap_frames, loop=3, default_participates=True)
    save("anim_apng.png", apng_anim)
    save("truncated_anim_apng.png", half(apng_anim))

    # ---- anim_apng_nodefault.png（RGBA，默认图不参与：海报为品红；3 帧动画从 fdAT 开始；无限循环）
    ap_poster = rgba_solid(64, 48, (200, 40, 200, 255))
    ap_nd_frames = [
        {"img": rgba_solid(64, 48, (20, 160, 160, 255)), "x": 0, "y": 0, "delay": (1, 10), "dispose": 0, "blend": 0},
        {"img": rgba_solid(16, 16, (240, 220, 30, 255)), "x": 16, "y": 16, "delay": (1, 10), "dispose": 1, "blend": 1},
        {"img": rgba_solid(16, 16, (255, 255, 255, 255)), "x": 0, "y": 0, "delay": (1, 10), "dispose": 0, "blend": 0},
    ]
    save("anim_apng_nodefault.png", build_apng(ap_poster, ap_nd_frames, loop=0, default_participates=False, poster_img=ap_poster))

    # ---- anim_apng_rgb.png（RGB 颜色类型 2，默认图参与，2 帧，num_plays=2；延时 30/70 ms）
    ap_rgb_frames = [
        {"img": rgb_solid(64, 48, (220, 40, 40)), "x": 0, "y": 0, "delay": (3, 100), "dispose": 0, "blend": 0},
        {"img": rgb_solid(32, 24, (40, 180, 70)), "x": 16, "y": 12, "delay": (7, 100), "dispose": 0, "blend": 0},
    ]
    save("anim_apng_rgb.png", build_apng(ap_rgb_frames[0]["img"], ap_rgb_frames, loop=2, default_participates=True))

    # ---- anim_apng_indexed.png（索引色 + tRNS：索引 0 透明；默认图参与，3 帧，无限循环）
    ip_pal = [(0, 0, 0), (220, 40, 40), (40, 180, 70), (40, 70, 210), (240, 220, 30)]
    ip_f0 = p_indexed(64, 48, [1] * (64 * 48), ip_pal)
    ip6 = [2] * (32 * 24)
    for gy in range(8):
        for gx in range(8):
            ip6[gy * 32 + gx] = 0  # 透明洞（依赖 PLTE/tRNS 被复制到独立帧 PNG）
    ip_f1 = p_indexed(32, 24, ip6, ip_pal)
    ip_f2 = p_indexed(32, 24, [3] * (32 * 24), ip_pal)
    ip_frames = [
        {"img": ip_f0, "x": 0, "y": 0, "delay": (1, 10), "dispose": 0, "blend": 0},
        {"img": ip_f1, "x": 16, "y": 12, "delay": (5, 100), "dispose": 0, "blend": 1},
        {"img": ip_f2, "x": 32, "y": 24, "delay": (15, 100), "dispose": 0, "blend": 0},
    ]
    save("anim_apng_indexed.png", build_apng(ip_f0, ip_frames, loop=0, default_participates=True))

    # ---- 坏块：acTL 声明 3 帧但实际只有 2 个 fcTL（应 DecodeFailed）。
    ap_bad = bytearray(build_apng(ap_rgb_frames[0]["img"], ap_rgb_frames, loop=1, default_participates=True))
    actl_at = ap_bad.find(b"acTL")
    assert actl_at > 0
    ap_bad[actl_at + 4:actl_at + 8] = struct.pack(">I", 3)
    ap_bad[actl_at + 12:actl_at + 16] = struct.pack(">I", crc32_bytes(bytes(ap_bad[actl_at:actl_at + 12])))
    save("bad_apng_frames.png", bytes(ap_bad))

    # 自检：用 Pillow 自带解码器验证手工构造的动画容器可被独立实现读取（帧数/时长/循环）。
    with Image.open(out / "anim_gif.gif") as im:
        assert im.info.get("loop") == 1 and im.n_frames == 4, f"anim_gif.gif loop/frames: {im.info.get('loop')} {im.n_frames}"
    with Image.open(out / "anim_webp.webp") as im:
        assert im.n_frames == 5, f"anim_webp.webp frames={im.n_frames}"
    with Image.open(out / "anim_apng.png") as im:
        assert im.n_frames == 4, f"anim_apng.png frames={im.n_frames}"
    with Image.open(out / "anim_apng_nodefault.png") as im:
        assert im.n_frames == 4, f"anim_apng_nodefault.png frames={im.n_frames}"  # 默认图 + 3 帧
    with Image.open(out / "multipage.tiff") as im:
        assert im.n_frames == 2, f"multipage.tiff frames={im.n_frames}"
    for k in ("sample.ico", "alpha.webp", "orient_tiff_6.tiff", "orient_webp_6.webp"):
        with Image.open(out / k) as im:
            im.load()

    save("palette_trns.png", encode_png(make_palette_trns()))

    # 7) 自检：重新读取方向样本，按 Pillow 的标准 EXIF 语义转正后应与基准图一致。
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
    print("自检通过：8 个 JPEG/PNG eXIf 方向样本语义正确，截断样本无 EOI/IEND；动画容器可被 Pillow 读取。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
