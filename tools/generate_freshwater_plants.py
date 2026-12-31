"""Generate 16x32 grayscale (tint-multiplied) freshwater submerged plant textures.

grass_8.png : Tape Grass / Eelgrass (Vallisneria) - long thin ribbon blades.
grass_9.png : Hornwort (Ceratophyllum) - bushy stems with whorled bristle needles.

Textures are grayscale; the grass shader multiplies by per-instance tint.
"""
from pathlib import Path
import random
import struct
import zlib


class Image:
    """Tiny dependency-free RGBA image with PNG writer."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = [[(0, 0, 0, 0)] * w for _ in range(h)]

    @staticmethod
    def new(_mode, size, _fill):
        return Image(size[0], size[1])

    def putpixel(self, xy, c):
        self.px[xy[1]][xy[0]] = c

    def save(self, path):
        raw = b"".join(b"\x00" + bytes(v for p in row for v in p) for row in self.px)

        def chunk(tag, data):
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
        Path(path).write_bytes(png)

W, H = 16, 32
ROOT = Path(__file__).resolve().parent.parent
OUT_DIRS = [ROOT / "assets" / "textures"]
for extra in ("build/debug/assets/textures", "build/release/assets/textures"):
    p = ROOT / extra
    if p.exists():
        OUT_DIRS.append(p)


def put(img, x, y, v, a=255):
    if 0 <= x < W and 0 <= y < H:
        img.putpixel((x, y), (v, v, v, a))


def tape_grass(seed=8):
    rng = random.Random(seed)
    img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    # (root x, tip height in px from bottom, sway direction, phase)
    blades = [(3, 30, 1, 0.0), (6, 27, -1, 1.3), (8, 31, 1, 2.1), (10, 24, -1, 0.7), (12, 29, 1, 2.8), (5, 20, 1, 1.9)]
    import math
    for bx, length, sdir, ph in blades:
        for i in range(length):
            y = H - 1 - i
            t = i / max(1, length - 1)
            x = bx + round(sdir * 1.6 * math.sin(t * 2.4 + ph) * t)
            # ribbon: 2px wide near base, 1px at tip; midrib brighter
            base = 120 + int(90 * t) + rng.randint(-10, 10)
            put(img, x, y, min(235, base))
            if t < 0.72:
                put(img, x + 1, y, max(70, base - 38))
    return img


def hornwort(seed=9):
    rng = random.Random(seed)
    img = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    stems = [(5, 29), (10, 31), (8, 22)]
    import math
    for sx, length in stems:
        for i in range(length):
            y = H - 1 - i
            t = i / max(1, length - 1)
            x = sx + round(0.9 * math.sin(t * 3.0 + sx))
            put(img, x, y, 95 + int(60 * t))
            # whorls of needle bristles every 3px, denser/brighter near tip
            if i % 3 == 1 and i > 2:
                reach = 2 + (1 if t > 0.5 else 0) + rng.randint(0, 1)
                for side in (-1, 1):
                    for r in range(1, reach + 1):
                        yy = y - (r // 2)  # needles angle slightly upward
                        v = 120 + int(80 * t) - r * 12 + rng.randint(-8, 8)
                        put(img, x + side * r, yy, max(60, min(230, v)))
        # bushy tip tuft
        tx = sx + round(0.9 * math.sin(3.0 + sx))
        ty = H - length
        for dx, dy in ((0, -1), (-1, 0), (1, 0), (-1, -1), (1, -1)):
            put(img, tx + dx, ty + dy, 210 + rng.randint(-15, 15))
    return img


def main():
    imgs = {"grass_8.png": tape_grass(), "grass_9.png": hornwort()}
    for d in OUT_DIRS:
        for name, im in imgs.items():
            im.save(d / name)
            print("wrote", d / name)


if __name__ == "__main__":
    main()
