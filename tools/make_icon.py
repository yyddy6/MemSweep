"""生成 res/app.ico（蓝色渐变圆角方块 + 三根递减的白色竖条）。只用标准库。"""
import pathlib
import struct
import zlib


def in_round_rect(x, y, x0, y0, x1, y1, r):
    if not (x0 <= x <= x1 and y0 <= y <= y1):
        return False
    dx = max(x0 + r - x, 0, x - (x1 - r))
    dy = max(y0 + r - y, 0, y - (y1 - r))
    return dx * dx + dy * dy <= r * r


TOP, BOTTOM = (84, 148, 255), (37, 99, 235)
BARS = [(0.22, 0.24), (0.43, 0.42), (0.64, 0.60)]  # (左边, 顶边)


def sample(x, y):
    if any(in_round_rect(x, y, l, t, l + 0.14, 0.78, 0.03) for l, t in BARS):
        return (255, 255, 255, 255)
    if in_round_rect(x, y, 0.03, 0.03, 0.97, 0.97, 0.2):
        return tuple(round(a + (b - a) * y) for a, b in zip(TOP, BOTTOM)) + (255,)
    return (0, 0, 0, 0)


def png(size, ss=4):
    rows = bytearray()
    for py in range(size):
        rows.append(0)
        for px in range(size):
            pts = [sample((px + (i + .5) / ss) / size, (py + (j + .5) / ss) / size)
                   for i in range(ss) for j in range(ss)]
            a = sum(p[3] for p in pts)
            rgb = [sum(p[c] * p[3] for p in pts) // a if a else 0 for c in range(3)]
            rows += bytes(rgb + [a // len(pts)])

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


sizes = [16, 20, 24, 32, 48, 64, 256]
images = [png(s) for s in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes))
offset = 6 + 16 * len(sizes)
for s, img in zip(sizes, images):
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(img), offset)
    offset += len(img)
target = pathlib.Path(__file__).resolve().parent.parent / "res" / "app.ico"
target.write_bytes(out + b"".join(images))
print(target, target.stat().st_size)
