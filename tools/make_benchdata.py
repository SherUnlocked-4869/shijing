"""生成 4000x3000 基准 JPEG（bench_A / bench_B），用于预热翻图/首帧采样。需要 Pillow + numpy。"""
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

OUT = Path(__file__).resolve().parent.parent / 'tests' / 'benchdata'
OUT.mkdir(parents=True, exist_ok=True)
W, H = 4000, 3000

def make(seed: int, name: str) -> None:
    rng = np.random.default_rng(seed)
    y = np.linspace(0, 1, H, dtype=np.float32)[:, None]
    x = np.linspace(0, 1, W, dtype=np.float32)[None, :]
    r = 40 + 150 * x + 40 * np.sin(y * 18 + seed)
    g = 50 + 130 * y + 35 * np.cos(x * 14 + seed * 0.7)
    b = 70 + 110 * (1 - x * y) + 45 * np.sin((x + y) * 22)
    arr = np.stack([r, g, b], axis=-1)
    noise = rng.normal(0, 7.0, (H, W, 1)).astype(np.float32)
    arr = np.clip(arr + noise, 0, 255).astype(np.uint8)
    img = Image.fromarray(arr, 'RGB')
    draw = ImageDraw.Draw(img)
    for i in range(18):
        x0 = int(rng.integers(0, W - 500)); y0 = int(rng.integers(0, H - 500))
        x1 = x0 + int(rng.integers(160, 620)); y1 = y0 + int(rng.integers(160, 620))
        col = tuple(int(v) for v in rng.integers(20, 240, 3))
        draw.ellipse((x0, y0, x1, y1), outline=col, width=int(rng.integers(8, 36)))
    draw.rectangle((90, 90, 760, 400), fill=(250, 250, 250))
    draw.text((140, 170), f'SHIJING BENCH {name}', fill=(20, 30, 60))
    # 细密纹理区域，避免被 JPEG 压缩得过于平滑
    for k in range(0, 900, 24):
        draw.line((3000 + (k % 200), 2200, 3800, 2200 + k), fill=(240, 240, 240), width=3)
    img = img.filter(ImageFilter.GaussianBlur(0.4))
    path = OUT / f'bench_{name}.jpg'
    img.save(path, 'JPEG', quality=90, subsampling=2, optimize=False)
    print(path.name, path.stat().st_size)

if __name__ == '__main__':
    make(1, 'A')
    make(2, 'B')
