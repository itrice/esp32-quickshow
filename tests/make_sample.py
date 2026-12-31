"""生成 3 张 800x480 BMP 测试图到 web/images/（纯标准库，无需 Pillow）。"""
from pathlib import Path
import math
import struct

W, H = 800, 480
OUT = Path(__file__).resolve().parents[1] / "web" / "images"
OUT.mkdir(parents=True, exist_ok=True)


def write_bmp(path: Path, pixel_fn):
    row_size = ((W * 3 + 3) // 4) * 4
    pad = bytes(row_size - W * 3)
    body = bytearray()
    for y in range(H - 1, -1, -1):
        row = bytearray()
        for x in range(W):
            r, g, b = pixel_fn(x, y)
            row += bytes((b, g, r))
        body += row + pad

    file_size = 14 + 40 + len(body)
    header = (
        b"BM" + struct.pack("<IHHI", file_size, 0, 0, 14 + 40)
        + struct.pack("<IiiHHIIiiII", 40, W, H, 1, 24, 0, len(body), 2835, 2835, 0, 0)
    )
    path.write_bytes(header + body)
    print(f"generated {path.name} ({file_size} bytes)")


write_bmp(OUT / "sample_gradient.bmp",
          lambda x, y: (int(255 * x / W), int(255 * y / H), 128))

write_bmp(OUT / "sample_rings.bmp",
          lambda x, y: (
              (255, 255, 255) if (math.hypot(x - W / 2, y - H / 2) % 60) < 25
              else (0, 0, 0)))

write_bmp(OUT / "sample_stripes.bmp",
          lambda x, y: (255, 255, 255) if ((x + y) // 24) % 2 == 0 else (20, 20, 20))

print("done. 现在启动后端并在管理页刷新列表。")
