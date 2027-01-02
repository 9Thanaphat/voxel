"""Extend assets/textures/block_atlas.png from 56 tiles (2688x48) to 60 tiles (2880x48).

Idempotent: always preserves the first 56 tiles and generates 4 seamless 3x3 (48x48) pixel-art tiles:
  56: SaltCrust    (bright sunlit crystalline evaporite salt pan with subtle hexagonal cracks)
  57: VolcanicAsh  (fine charcoal-slate volcanic tephra ash with basalt grit & pale pumice flecks)
  58: JungleLog    (rich mossy mahogany-brown tropical jungle bark with emerald moss streaks)
  59: PalmLog      (warm tan-ochre tropical palm trunk with horizontal ring scars)
"""
from pathlib import Path
import math
import random
import struct
import zlib

SUB = 16
GRID = 3
TILE = SUB * GRID  # 48x48 = 3x3 seamless 16x16 variants
BASE_TILES = 56
NEW_TILES = 4
TOTAL_TILES = BASE_TILES + NEW_TILES

ROOT = Path(__file__).resolve().parent.parent


def clamp8(v):
    return max(0, min(255, int(round(v))))


def read_png_rgba(path: Path):
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "Not a PNG"
    pos = 8
    w = h = bit_depth = color_type = 0
    idat = bytearray()
    while pos < len(data):
        length = struct.unpack(">I", data[pos : pos + 4])[0]
        ctype = data[pos + 4 : pos + 8]
        chunk = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            w, h, bit_depth, color_type, _, _, _ = struct.unpack(">IIBBBBB", chunk)
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break
    assert bit_depth == 8 and color_type in (2, 6)
    bpp = 4 if color_type == 6 else 3
    raw = zlib.decompress(bytes(idat))
    stride = w * bpp
    recon = bytearray(h * stride)

    def paeth(a, b, c):
        p = a + b - c
        pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
        if pa <= pb and pa <= pc:
            return a
        return b if pb <= pc else c

    src = 0
    for y in range(h):
        ftype = raw[src]
        src += 1
        row_off = y * stride
        prev_off = (y - 1) * stride
        for i in range(stride):
            x = raw[src]
            src += 1
            a = recon[row_off + i - bpp] if i >= bpp else 0
            b = recon[prev_off + i] if y > 0 else 0
            c = recon[prev_off + i - bpp] if (y > 0 and i >= bpp) else 0
            if ftype == 0:
                v = x
            elif ftype == 1:
                v = (x + a) & 0xFF
            elif ftype == 2:
                v = (x + b) & 0xFF
            elif ftype == 3:
                v = (x + ((a + b) >> 1)) & 0xFF
            elif ftype == 4:
                v = (x + paeth(a, b, c)) & 0xFF
            else:
                raise ValueError(f"Unknown filter {ftype}")
            recon[row_off + i] = v

    rows = []
    for y in range(h):
        row = []
        off = y * stride
        for x in range(w):
            p = off + x * bpp
            if bpp == 4:
                row.append((recon[p], recon[p + 1], recon[p + 2], recon[p + 3]))
            else:
                row.append((recon[p], recon[p + 1], recon[p + 2], 255))
        rows.append(row)
    return w, h, rows


def write_png_rgba(path: Path, rows):
    h = len(rows)
    w = len(rows[0])
    raw = bytearray()
    for row in rows:
        raw.append(0)
        for r, g, b, a in row:
            raw.extend((r, g, b, a))

    def chunk(tag, payload):
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    path.write_bytes(png)


def hash2(x: int, y: int, seed: int) -> float:
    n = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def gen_salt_crust(x: int, y: int, v: int):
    # Bright sunlit evaporite crust with subtle polygonal salt ridge seams
    n1 = hash2(x, y, 5600 + v)
    n2 = hash2(x // 2, y // 2, 5610 + v)
    # Subtle polygonal ridge pattern wrapping at 16px
    fx = (x + (v % 3) * 5) % 16
    fy = (y + (v // 3) * 5) % 16
    ridge = (abs(fx - 8) == 7 or abs(fy - 8) == 7) or (abs((fx + fy) % 16 - 8) == 7 and (fx % 2 == 0))
    base_r, base_g, base_b = 236, 232, 224
    if ridge:
        base_r, base_g, base_b = 212, 204, 194
    elif n1 > 0.84:
        base_r, base_g, base_b = 248, 246, 242  # glistening salt crystal
    jit = (n2 - 0.5) * 14.0 + (n1 - 0.5) * 8.0
    return (clamp8(base_r + jit), clamp8(base_g + jit * 0.96), clamp8(base_b + jit * 0.92), 255)


def gen_volcanic_ash(x: int, y: int, v: int):
    # Fine charcoal-slate volcanic tephra ash with dark basalt grains & pale pumice flecks
    n1 = hash2(x, y, 5700 + v)
    n2 = hash2(x // 2, y // 2, 5710 + v)
    n3 = hash2((x + 3) % 16, (y + 5) % 16, 5720 + v)
    r, g, b = 54.0, 52.0, 55.0
    jit = (n2 - 0.5) * 18.0 + (n1 - 0.5) * 14.0
    r += jit
    g += jit * 0.98
    b += jit * 1.04
    if n3 > 0.91:
        r, g, b = 108, 102, 98  # pale pumice speck
    elif n1 < 0.14:
        r, g, b = 34, 33, 36  # dark scoria grain
    return (clamp8(r), clamp8(g), clamp8(b), 255)


def gen_jungle_log(x: int, y: int, v: int):
    # Deep grooved tropical mahogany bark streaked with humid emerald moss
    col_n = hash2(x, 0, 5800 + v)
    pix_n = hash2(x, y, 5810 + v)
    groove = 1.0 if ((x + (v % 3)) % 4 == 0) else 0.0
    r = 82.0 - groove * 24.0 + (col_n - 0.5) * 16.0 + (pix_n - 0.5) * 12.0
    g = 62.0 - groove * 18.0 + (col_n - 0.5) * 12.0 + (pix_n - 0.5) * 10.0
    b = 42.0 - groove * 12.0 + (pix_n - 0.5) * 8.0
    # Damp green rainforest moss streaks along bark furrows
    moss_n = hash2(x // 2, y // 2, 5820 + v)
    if moss_n > 0.68 and (groove > 0.5 or pix_n > 0.55):
        r = r * 0.45 + 48.0 * 0.55
        g = g * 0.40 + 96.0 * 0.60
        b = b * 0.45 + 36.0 * 0.55
    return (clamp8(r), clamp8(g), clamp8(b), 255)


def gen_palm_log(x: int, y: int, v: int):
    # Warm sun-bleached tan-ochre palm bark with horizontal leaf-scar rings
    ring_y = (y + (v % 3) + (1 if x in (5, 6, 7, 8, 9, 10) else 0)) % 4
    n1 = hash2(x, y, 5900 + v)
    n2 = hash2(x // 2, y, 5910 + v)
    if ring_y == 0:
        r, g, b = 104.0, 82.0, 56.0  # dark ring scar
    elif ring_y == 1:
        r, g, b = 152.0, 126.0, 88.0  # sunlit upper lip
    else:
        r, g, b = 136.0, 110.0, 76.0  # fibrous palm body
    jit = (n1 - 0.5) * 16.0 + (n2 - 0.5) * 10.0
    return (clamp8(r + jit), clamp8(g + jit * 0.9), clamp8(b + jit * 0.78), 255)


def main():
    atlas_path = ROOT / "assets" / "textures" / "block_atlas.png"
    w, h, old_rows = read_png_rgba(atlas_path)
    assert h == TILE, f"Expected height {TILE}, got {h}"
    keep_w = BASE_TILES * TILE
    assert w >= keep_w, f"Expected at least {BASE_TILES} tiles ({keep_w}px), got {w}px"

    new_w = TOTAL_TILES * TILE
    out_rows = [row[:keep_w] + [(0, 0, 0, 255)] * (new_w - keep_w) for row in old_rows]

    generators = [gen_salt_crust, gen_volcanic_ash, gen_jungle_log, gen_palm_log]
    for idx, gen in enumerate(generators):
        tile_x0 = (BASE_TILES + idx) * TILE
        for gy in range(GRID):
            for gx in range(GRID):
                v = gy * GRID + gx
                for sy in range(SUB):
                    for sx in range(SUB):
                        out_rows[gy * SUB + sy][tile_x0 + gx * SUB + sx] = gen(sx, sy, v)

    write_png_rgba(atlas_path, out_rows)
    print(f"Extended {atlas_path} to {TOTAL_TILES} tiles ({new_w}x{h}).")


if __name__ == "__main__":
    main()
