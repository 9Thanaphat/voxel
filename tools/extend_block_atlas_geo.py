"""Extend assets/textures/block_atlas.png from 45 tiles (2160x48) to 56 tiles (2688x48).

Each 48x48 tile in block_atlas.png is a 3x3 grid of 16x16 seamless block variants
(matching ChunkMesher::kVariantGrid = 3 and all 45 original tiles!).
Generates cohesive 16x16 pixel-art textures with subtle per-variant micro-variation
so every new block blends seamlessly next to Sand, Gravel, Dirt, Clay, Stone & Basalt:
  45: RiverPebbles      49: Chalk             53: SulfurCrust
  46: AlluvialSilt      50: Scree             54: Travertine
  47: Slate             51: PackedGlacierIce  55: BasaltScoria
  48: Shale             52: WetMossyCobble
"""
from pathlib import Path
import math
import random
import struct
import zlib

SUB = 16
GRID = 3
TILE = SUB * GRID  # 48x48 = 3x3 seamless 16x16 variants
ORIG_TILES = 45
NEW_TILES = 11
TOTAL_TILES = ORIG_TILES + NEW_TILES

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


def hash2(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0


def tnoise16(x, y, period, seed):
    fx = (x / SUB) * period
    fy = (y / SUB) * period
    ix = int(math.floor(fx))
    iy = int(math.floor(fy))
    tx = fx - ix
    ty = fy - iy
    tx = tx * tx * (3.0 - 2.0 * tx)
    ty = ty * ty * (3.0 - 2.0 * ty)
    x0, x1 = ix % period, (ix + 1) % period
    y0, y1 = iy % period, (iy + 1) % period
    v00 = hash2(x0, y0, seed)
    v10 = hash2(x1, y0, seed)
    v01 = hash2(x0, y1, seed)
    v11 = hash2(x1, y1, seed)
    return (v00 * (1.0 - tx) + v10 * tx) * (1.0 - ty) + (v01 * (1.0 - tx) + v11 * tx) * ty


def make_3x3(sub_fn, base_seed):
    """Build a 48x48 tile composed of 3x3 seamless 16x16 variants (matching ChunkMesher::kVariantGrid=3)."""
    full = [[(0, 0, 0, 255) for _ in range(TILE)] for _ in range(TILE)]
    for vy in range(GRID):
        for vx in range(GRID):
            vseed = base_seed + vy * 31 + vx * 7
            sub = sub_fn(vseed)
            for y in range(SUB):
                for x in range(SUB):
                    full[vy * SUB + y][vx * SUB + x] = sub[y][x]
    return full


def sub_river_pebbles(seed):
    # Tile 45: Soft, fine 16x16 water-worn river pebbles nestled in damp warm-grey sandy gravel
    # Matches Sand (208,190,143) & Gravel (124,120,114) seamlessly — ZERO harsh dark mortar lines!
    rng = random.Random(seed)
    # Warm natural wet-sand/silt bed base
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            n = (hash2(x, y, seed + 11) - 0.5) * 20.0 + (tnoise16(x, y, 4, seed + 23) - 0.5) * 18.0
            g[y][x] = (clamp8(122 + n), clamp8(116 + n), clamp8(102 + n), 255)

    # Stamp ~22 small soft rounded 2x2 / 3x2 / 2x3 pebbles with gentle 1px highlights & subtle soft shadow
    pebble_pal = [
        (148, 144, 134), (132, 134, 136), (156, 144, 126),
        (114, 118, 122), (140, 130, 118), (162, 154, 140),
        (124, 126, 124), (136, 126, 112),
    ]
    for _ in range(24):
        px = rng.randrange(SUB)
        py = rng.randrange(SUB)
        pw = rng.choice((2, 2, 3))
        ph = rng.choice((2, 2, 3))
        col = pebble_pal[rng.randrange(len(pebble_pal))]
        # Subtle shadow pixel just underneath pebble
        for dx in range(pw):
            sx = (px + dx) % SUB
            sy = (py + ph) % SUB
            old = g[sy][sx]
            g[sy][sx] = (clamp8(old[0] * 0.84), clamp8(old[1] * 0.84), clamp8(old[2] * 0.84), 255)
        for dy in range(ph):
            for dx in range(pw):
                # Skip corners on 3x3 for rounded look
                if pw == 3 and ph == 3 and (dx in (0, 2)) and (dy in (0, 2)):
                    continue
                x = (px + dx) % SUB
                y = (py + dy) % SUB
                hl = 10.0 if dy == 0 else (-8.0 if dy == ph - 1 else 0.0)
                j = (rng.random() - 0.5) * 10.0
                g[y][x] = (clamp8(col[0] + hl + j), clamp8(col[1] + hl + j), clamp8(col[2] + hl + j), 255)
    return g


def sub_alluvial_silt(seed):
    # Tile 46: Rich fine damp olive-taupe river silt (harmonious between Dirt & Clay!)
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            lo = tnoise16(x, y, 4, seed + 3)
            fine = hash2(x, y, seed + 41)
            speck = 12.0 if fine > 0.88 else (-12.0 if fine < 0.12 else 0.0)
            v = (lo - 0.5) * 24.0 + (fine - 0.5) * 18.0 + speck
            g[y][x] = (clamp8(118 + v), clamp8(108 + v * 0.92), clamp8(88 + v * 0.80), 255)
    return g


def sub_slate(seed):
    # Tile 47: Cool dark blue-grey metamorphic slate (blends naturally with Stone & Basalt!)
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        row_shift = (hash2(0, y, seed + 5) - 0.5) * 16.0
        for x in range(SUB):
            lo = (tnoise16(x, y, 4, seed + 17) - 0.5) * 20.0
            fine = (hash2(x, y, seed + 71) - 0.5) * 14.0
            cleave = -12.0 if (y % 4 == 3 and hash2(x, y, seed + 99) > 0.42) else 0.0
            v = 92.0 + row_shift + lo + fine + cleave
            g[y][x] = (clamp8(v * 0.88), clamp8(v * 0.94), clamp8(v * 1.06), 255)
    return g


def sub_shale(seed):
    # Tile 48: Thin dark charcoal-brown sedimentary shale
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        rt = 84.0 + (hash2(y, 1, seed + 9) - 0.5) * 22.0
        for x in range(SUB):
            lo = (tnoise16(x, y, 4, seed + 29) - 0.5) * 14.0
            fine = (hash2(x, y, seed + 61) - 0.5) * 14.0
            v = rt + lo + fine
            g[y][x] = (clamp8(v + 5), clamp8(v + 1), clamp8(v - 5), 255)
    return g


def sub_chalk(seed):
    # Tile 49: Warm cream-white limestone chalk with delicate grain
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        band = math.sin((y / SUB) * math.tau * 2.0) * 5.0
        for x in range(SUB):
            lo = (tnoise16(x, y, 4, seed + 13) - 0.5) * 16.0
            fine = (hash2(x, y, seed + 59) - 0.5) * 12.0
            v = band + lo + fine
            g[y][x] = (clamp8(220 + v), clamp8(215 + v), clamp8(200 + v * 0.95), 255)
    return g


def sub_scree(seed):
    # Tile 50: Fine crushed alpine stone scree (soft 2px angular rock chips matching Stone & Gravel!)
    rng = random.Random(seed)
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            v = 114.0 + (tnoise16(x, y, 4, seed + 7) - 0.5) * 26.0 + (hash2(x, y, seed + 43) - 0.5) * 24.0
            g[y][x] = (clamp8(v), clamp8(v - 1), clamp8(v - 3), 255)
    for _ in range(28):
        px = rng.randrange(SUB)
        py = rng.randrange(SUB)
        tone = rng.randint(86, 152)
        for dy in range(rng.choice((1, 2))):
            for dx in range(rng.choice((1, 2))):
                x = (px + dx) % SUB
                y = (py + dy) % SUB
                j = rng.randint(-6, 6)
                g[y][x] = (clamp8(tone + j), clamp8(tone + j), clamp8(tone - 2 + j), 255)
    return g


def sub_packed_glacier_ice(seed):
    # Tile 51: Compressed deep-cyan alpine glacier ice with crisp 16x16 frost streaks
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            lo = (tnoise16(x, y, 4, seed + 19) - 0.5) * 22.0
            diag = abs(((x + y) % 8) - 3.5)
            streak = 24.0 if diag < 0.8 else (10.0 if ((x * 2 - y) % 9 == 0) else 0.0)
            fine = (hash2(x, y, seed + 83) - 0.5) * 10.0
            g[y][x] = (
                clamp8(126 + lo * 0.7 + streak * 1.1 + fine),
                clamp8(180 + lo * 0.8 + streak * 0.9 + fine),
                clamp8(218 + lo * 0.6 + streak * 0.6 + fine),
                255,
            )
    return g


def sub_wet_mossy_cobble(seed):
    # Tile 52: Damp dark river stone with dappled emerald moss matching MossyStone (tile 20)!
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            stone_n = (tnoise16(x, y, 4, seed + 5) - 0.5) * 26.0 + (hash2(x, y, seed + 37) - 0.5) * 20.0
            moss_n = tnoise16(x, y, 4, seed + 67) * 0.65 + hash2(x, y, seed + 101) * 0.35
            if moss_n > 0.56:
                g[y][x] = (clamp8(52 + stone_n * 0.5), clamp8(104 + stone_n * 0.8), clamp8(50 + stone_n * 0.5), 255)
            else:
                v = 82.0 + stone_n
                g[y][x] = (clamp8(v * 0.95), clamp8(v), clamp8(v * 1.05), 255)
    return g


def sub_sulfur_crust(seed):
    # Tile 53: Natural crystalline yellow-ochre sulfur mineral crust over volcanic stone
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            lo = tnoise16(x, y, 4, seed + 13)
            fine = (hash2(x, y, seed + 47) - 0.5) * 22.0
            if lo < 0.28:
                v = 74.0 + fine * 0.7
                g[y][x] = (clamp8(v + 6), clamp8(v + 4), clamp8(v - 10), 255)
            elif lo > 0.64:
                g[y][x] = (clamp8(208 + fine), clamp8(198 + fine), clamp8(62 + fine * 0.6), 255)
            else:
                g[y][x] = (clamp8(176 + fine), clamp8(164 + fine), clamp8(54 + fine * 0.6), 255)
    return g


def sub_travertine(seed):
    # Tile 54: Soft banded warm cream-ochre geothermal travertine limestone
    pal = [(210, 194, 162), (196, 176, 142), (184, 152, 110), (216, 202, 172)]
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            warp = (tnoise16(x, y, 4, seed + 21) - 0.5) * 2.4
            idx = int(math.floor((y + warp) / 4.0)) % len(pal)
            c = pal[idx]
            fine = (hash2(x, y, seed + 79) - 0.5) * 16.0
            g[y][x] = (clamp8(c[0] + fine), clamp8(c[1] + fine), clamp8(c[2] + fine), 255)
    return g


def sub_basalt_scoria(seed):
    # Tile 55: Porous dark charcoal volcanic basalt scoria matching Basalt (tile 29)
    g = [[(0, 0, 0, 255) for _ in range(SUB)] for _ in range(SUB)]
    for y in range(SUB):
        for x in range(SUB):
            lo = (tnoise16(x, y, 4, seed + 31) - 0.5) * 20.0
            pit = hash2(x, y, seed + 89)
            if pit < 0.14:
                g[y][x] = (30, 29, 31, 255)
            elif pit > 0.88:
                g[y][x] = (clamp8(72 + lo), clamp8(66 + lo), clamp8(64 + lo), 255)
            else:
                v = 56.0 + lo + (pit - 0.5) * 16.0
                g[y][x] = (clamp8(v), clamp8(v - 1), clamp8(v + 3), 255)
    return g


def main():
    src = ROOT / "assets" / "textures" / "block_atlas.png"
    w, h, rows = read_png_rgba(src)
    assert h == TILE, f"Expected atlas height {TILE}, got {h}"
    assert w >= ORIG_TILES * TILE, f"Expected width >= {ORIG_TILES * TILE}, got {w}"

    new_tiles = [
        make_3x3(sub_river_pebbles, 4501),
        make_3x3(sub_alluvial_silt, 4602),
        make_3x3(sub_slate, 4703),
        make_3x3(sub_shale, 4804),
        make_3x3(sub_chalk, 4905),
        make_3x3(sub_scree, 5006),
        make_3x3(sub_packed_glacier_ice, 5107),
        make_3x3(sub_wet_mossy_cobble, 5208),
        make_3x3(sub_sulfur_crust, 5309),
        make_3x3(sub_travertine, 5410),
        make_3x3(sub_basalt_scoria, 5511),
    ]
    assert len(new_tiles) == NEW_TILES

    out_rows = []
    for y in range(TILE):
        row = list(rows[y][: ORIG_TILES * TILE])
        for t in new_tiles:
            row.extend(t[y])
        out_rows.append(row)

    targets = [src]
    for sub in ("build/debug/assets/textures/block_atlas.png", "build/release/assets/textures/block_atlas.png"):
        p = ROOT / sub
        if p.parent.exists():
            targets.append(p)

    for p in targets:
        write_png_rgba(p, out_rows)
        print(f"Wrote {p} ({TOTAL_TILES * TILE}x{TILE}, {TOTAL_TILES} tiles)")


if __name__ == "__main__":
    main()
