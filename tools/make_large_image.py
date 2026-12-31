#!/usr/bin/env python3
"""M5 大图验收用 PNG 生成器（只依赖 Python 标准库）。

生成一张合法的 8-bit 灰度 PNG（默认 20000x20000）：按 cell 大小的方块着色，逐带流式压缩写盘；
除每个方块带的首行使用 PNG Up(2) 过滤器外，其余扫描行全零，因此文件很小、生成内存约数十 MiB。

用法：
    python tools/make_large_image.py [--width 20000] [--height 20000]
                                     [--output out/large/large_20000.png]
                                     [--cell 1000] [--level 6] [--verify]
"""
from __future__ import annotations

import argparse
import hashlib
import struct
import sys
import time
import zlib
from pathlib import Path

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
IDAT_CHUNK = 1 << 20


def _chunk(tag: bytes, data: bytes) -> bytes:
    return (struct.pack(">I", len(data)) + tag + data +
            struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))


def _block_row(by: int, width: int, cell: int) -> bytes:
    """第 by 个方块带的一行像素（8-bit 灰度）。同一带内所有行相同。"""
    cols = (width + cell - 1) // cell
    row = bytearray(width)
    for bx in range(cols):
        v = 24 + ((bx * 53 + by * 97 + ((bx * bx + by * 13) % 151)) % 208)
        start = bx * cell
        end = min(width, start + cell)
        row[start:end] = bytes((v,)) * (end - start)
    return bytes(row)


def generate(width: int, height: int, output: Path, cell: int = 1000, level: int = 6) -> dict:
    if width <= 0 or height <= 0:
        raise ValueError("width/height 必须为正数")
    if cell <= 0:
        raise ValueError("cell 必须为正数")
    output.parent.mkdir(parents=True, exist_ok=True)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)  # 8-bit 灰度
    comp = zlib.compressobj(level, zlib.DEFLATED, 15, 8, zlib.Z_DEFAULT_STRATEGY)
    idat = bytearray()
    idat_chunks = 0
    t0 = time.perf_counter()

    with open(output, "wb") as f:
        f.write(PNG_SIGNATURE)
        f.write(_chunk(b"IHDR", ihdr))

        def emit_idat(force: bool = False) -> None:
            nonlocal idat_chunks
            while len(idat) >= IDAT_CHUNK or (force and idat):
                n = min(IDAT_CHUNK, len(idat))
                f.write(_chunk(b"IDAT", bytes(idat[:n])))
                del idat[:n]
                idat_chunks += 1

        prev = None
        y = 0
        by = 0
        while y < height:
            row = _block_row(by, width, cell)
            rows = min(cell, height - y)
            if prev is None:
                filtered = b"\x00" + row  # 首行：None 过滤器
            else:
                # PNG Up 过滤器按模 256 差值编码（解码为 filtered + prior）。
                filtered = b"\x02" + bytes((a - b) & 0xFF for a, b in zip(row, prev))
            idat.extend(comp.compress(filtered))
            if rows > 1:
                # 带内其余行与上一行相同：filter 2 (Up) + 全零差值，解码后与首行一致。
                idat.extend(comp.compress((b"\x02" + b"\x00" * width) * (rows - 1)))
            emit_idat()
            prev = row
            y += rows
            by += 1
        idat.extend(comp.flush())
        emit_idat(force=True)
        f.write(_chunk(b"IEND", b""))

    elapsed = time.perf_counter() - t0
    size = output.stat().st_size
    return {"width": width, "height": height, "bytes": size, "idat_chunks": idat_chunks, "elapsed": elapsed}


def verify_png(path: Path, width: int, height: int, cell: int = 1000) -> int:
    """回读校验：签名/块 CRC/IHDR/zlib 流，并逐扫描行比对过滤数据与预期像素（统一按带计算）。"""
    data = path.read_bytes()
    if data[:8] != PNG_SIGNATURE:
        raise ValueError("PNG 签名错误")
    pos = 8
    idat = bytearray()
    ihdr = None
    seen_iend = False
    while pos + 12 <= len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        if len(body) != length or pos + 12 + length > len(data):
            raise ValueError(f"块 {tag!r} 截断")
        (crc,) = struct.unpack(">I", data[pos + 8 + length:pos + 12 + length])
        if (zlib.crc32(tag + body) & 0xFFFFFFFF) != crc:
            raise ValueError(f"块 {tag!r} CRC 错误")
        if tag == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat.extend(body)
        elif tag == b"IEND":
            seen_iend = True
            pos += 12 + length
            break
        pos += 12 + length
    if not seen_iend or pos != len(data):
        raise ValueError("缺少 IEND 或文件尾部有多余数据")
    if ihdr != (width, height, 8, 0, 0, 0, 0):
        raise ValueError(f"IHDR 不符: {ihdr}")

    d = zlib.decompressobj()
    pending = bytes(idat)
    total = 0
    buf = bytearray()
    pos = 0
    row_no = 0
    row_bytes = width + 1
    zero_row = b"\x02" + b"\x00" * width
    expected_total = height * row_bytes

    def check_rows() -> None:
        nonlocal pos, row_no
        while len(buf) - pos >= row_bytes:
            line = bytes(buf[pos:pos + row_bytes])
            pos += row_bytes
            expected_row = _block_row(row_no // cell, width, cell)
            if row_no == 0:
                expected_line = b"\x00" + expected_row
            elif row_no % cell == 0:
                prev_row = _block_row(row_no // cell - 1, width, cell)
                expected_line = b"\x02" + bytes((a - b) & 0xFF for a, b in zip(expected_row, prev_row))
            else:
                expected_line = zero_row
            if line != expected_line:
                raise ValueError(f"第 {row_no} 行过滤数据与预期不符")
            row_no += 1
        if pos > (8 << 20):
            del buf[:pos]
            pos = 0

    while True:
        out = d.decompress(pending, 1 << 20)
        pending = d.unconsumed_tail
        if out:
            total += len(out)
            buf.extend(out)
            check_rows()
        if d.eof or (not pending and not out):
            break
    if not d.eof:
        raise ValueError("IDAT zlib 流不完整")
    if d.unused_data:
        raise ValueError("IDAT 流尾部有多余压缩数据")
    if total != expected_total:
        raise ValueError(f"过滤字节数 {total} != {expected_total}")
    check_rows()
    if row_no != height or len(buf) != pos:
        raise ValueError(f"扫描行数 {row_no} != {height} 或尾部有残留字节")
    return total


def main(argv=None) -> int:
    root = Path(__file__).resolve().parent.parent
    ap = argparse.ArgumentParser(description="生成 M5 大图验收用合法 PNG（8-bit 灰度）")
    ap.add_argument("--width", type=int, default=20000)
    ap.add_argument("--height", type=int, default=20000)
    ap.add_argument("--cell", type=int, default=1000, help="方块边长（像素）；同一带内扫描行相同")
    ap.add_argument("--level", type=int, default=6, choices=range(0, 10), metavar="0-9", help="zlib 压缩等级")
    ap.add_argument("--output", default="", help="默认 out/large/large_<width>.png")
    ap.add_argument("--verify", action="store_true", help="写完后回读校验签名/CRC/IHDR/zlib 流并逐行比对像素")
    args = ap.parse_args(argv)
    if args.width <= 0 or args.height <= 0:
        ap.error("width/height 必须为正数")
    if args.output:
        output = Path(args.output)
    else:
        output = root / "out" / "large" / f"large_{args.width}.png"
    info = generate(args.width, args.height, output, args.cell, args.level)
    sha = hashlib.sha256(output.read_bytes()).hexdigest()
    print(f"png={output} size={info['width']}x{info['height']} bit_depth=8 color_type=0 "
          f"bytes={info['bytes']} mib={info['bytes'] / 1048576:.2f} idat_chunks={info['idat_chunks']} "
          f"elapsed={info['elapsed']:.2f}s sha256={sha}")
    if args.verify:
        t0 = time.perf_counter()
        inflated = verify_png(output, args.width, args.height, args.cell)
        print(f"verify=ok filtered_bytes={inflated} verify_elapsed={time.perf_counter() - t0:.2f}s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
