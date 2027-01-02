"""Generate 64 crisp 16x32 pixel-art terrestrial flora textures (grass_32.png .. grass_95.png)
for the 134+ Real-World Botanical Flora System.

Every texture is 16x32 RGBA (matching grass_0..31.png in u_GrassArray, 96 layers total).
Dependency-free pure Python PNG writer.
"""
from pathlib import Path
import math
import random
import struct
import zlib

W, H = 16, 32
ROOT = Path(__file__).resolve().parent.parent
OUT_DIRS = [ROOT / "assets" / "textures"]
for extra in ("build/debug/assets/textures", "build/release/assets/textures"):
    p = ROOT / extra
    if p.exists():
        OUT_DIRS.append(p)


class Canvas:
    def __init__(self, w: int = W, h: int = H):
        self.w, self.h = w, h
        self.px = [[(0, 0, 0, 0)] * w for _ in range(h)]

    def put(self, x: int, y: int, rgba):
        if 0 <= x < self.w and 0 <= y < self.h:
            r, g, b = rgba[0], rgba[1], rgba[2]
            a = rgba[3] if len(rgba) > 3 else 255
            self.px[y][x] = (
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                max(0, min(255, int(a))),
            )

    def disc(self, cx: int, cy: int, rad: float, rgb, jitter: int = 10, rng=None):
        r2 = rad * rad
        for y in range(int(cy - rad - 1), int(cy + rad + 2)):
            for x in range(int(cx - rad - 1), int(cx + rad + 2)):
                d2 = (x - cx) ** 2 + (y - cy) ** 2
                if d2 <= r2:
                    j = rng.randint(-jitter, jitter) if rng else 0
                    shade = 1.0 - 0.18 * (d2 / max(r2, 0.5))
                    self.put(x, y, (rgb[0] * shade + j, rgb[1] * shade + j, rgb[2] * shade + j, 255))

    def save(self, path: Path):
        raw = b"".join(b"\x00" + bytes(v for p in row for v in p) for row in self.px)

        def chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png)


def jitter_rgb(rgb, rng, j=12):
    return (rgb[0] + rng.randint(-j, j), rgb[1] + rng.randint(-j, j), rgb[2] + rng.randint(-j, j), 255)


def draw_stem(c: Canvas, bx: int, length: int, bend: float, stem_col, rng, width=1):
    tip = (bx, H - length)
    for i in range(length):
        t = i / max(1, length - 1)
        y = H - 1 - i
        x = int(round(bx + bend * t * t))
        s = 0.72 + 0.32 * t
        col = (stem_col[0] * s, stem_col[1] * s, stem_col[2] * s)
        c.put(x, y, jitter_rgb(col, rng, 8))
        if width > 1 and t < 0.65:
            c.put(x + 1, y, jitter_rgb((col[0] * 0.85, col[1] * 0.85, col[2] * 0.85), rng, 8))
        tip = (x, y)
    return tip


def draw_base_leaves(c: Canvas, leaf_col, rng, count=4, max_h=11):
    for k in range(count):
        bx = 3 + k * (10 // max(1, count - 1)) + rng.randint(-1, 1)
        length = rng.randint(max(5, max_h - 4), max_h)
        bend = rng.choice([-2.8, -1.8, 1.8, 2.8])
        draw_stem(c, bx, length, bend, leaf_col, rng, width=1)


# --- Archetype 1: Grass Tufts & Sedges ---
def make_grass(seed, blade_col, tip_col=None, blades=7, min_h=14, max_h=28, plume=False, spiky=False):
    rng = random.Random(seed)
    c = Canvas()
    for b in range(blades):
        bx = 2 + int(b * 11 / max(1, blades - 1)) + rng.randint(-1, 1)
        length = rng.randint(min_h, max_h)
        bend = rng.uniform(-3.6, 3.6) if not spiky else rng.uniform(-5.0, 5.0)
        for i in range(length):
            t = i / max(1, length - 1)
            y = H - 1 - i
            x = int(round(bx + bend * (t if spiky else t * t)))
            col = blade_col
            if tip_col and t > 0.62:
                m = (t - 0.62) / 0.38
                col = tuple(blade_col[ch] * (1 - m) + tip_col[ch] * m for ch in range(3))
            s = 0.68 + 0.38 * t
            c.put(x, y, jitter_rgb((col[0] * s, col[1] * s, col[2] * s), rng, 10))
            if t < 0.45 and not spiky:
                c.put(x + 1, y, jitter_rgb((col[0] * s * 0.85, col[1] * s * 0.85, col[2] * s * 0.85), rng, 8))
        if plume and tip_col:
            tx = int(round(bx + bend))
            ty = H - length
            for dy in range(-1, 4):
                for dx in (-1, 0, 1):
                    if rng.random() < 0.68:
                        c.put(tx + dx, ty + dy, jitter_rgb(tip_col, rng, 16))
    return c


# --- Archetype 2: Meadow / Alpine Flowers (3-5 blossoms on leafy stems) ---
def make_flower(seed, stem_col, petal_col, center_col, count=3, min_h=12, max_h=24, rad=2.1, drooping=False):
    rng = random.Random(seed)
    c = Canvas()
    draw_base_leaves(c, stem_col, rng, count=4, max_h=max(7, min_h - 2))
    xs = [4, 8, 12] if count == 3 else ([3, 7, 10, 13] if count == 4 else [3, 6, 8, 11, 13])
    for idx, bx in enumerate(xs[:count]):
        length = rng.randint(min_h, max_h)
        bend = rng.uniform(-2.2, 2.2)
        tx, ty = draw_stem(c, bx, length, bend, stem_col, rng)
        if drooping:
            ty += 2
            c.disc(tx, ty, rad * 0.9, petal_col, 12, rng)
            c.put(tx, ty + 2, jitter_rgb(petal_col, rng, 12))
            if center_col:
                c.put(tx, ty + 1, center_col)
        else:
            c.disc(tx, ty, rad, petal_col, 12, rng)
            if center_col:
                c.put(tx, ty, jitter_rgb(center_col, rng, 10))
                if rad >= 2.4:
                    c.put(tx + 1, ty, jitter_rgb(center_col, rng, 10))
    return c


# --- Archetype 3: Tall Spike Flowers (Lupine, Foxglove, Lavender, Fireweed, Red Hot Poker, Goldenrod) ---
def make_spike_flower(seed, stem_col, petal_lo, petal_hi, spikes=2, min_h=20, max_h=30, bell=False):
    rng = random.Random(seed)
    c = Canvas()
    draw_base_leaves(c, stem_col, rng, count=5, max_h=12)
    xs = [5, 10] if spikes == 2 else ([4, 8, 12] if spikes == 3 else [8])
    for bx in xs[:spikes]:
        length = rng.randint(min_h, max_h)
        bend = rng.uniform(-1.4, 1.4)
        draw_stem(c, bx, length, bend, stem_col, rng)
        bloom_start = int(length * 0.42)
        for i in range(bloom_start, length):
            t = (i - bloom_start) / max(1, length - bloom_start - 1)
            y = H - 1 - i
            x = int(round(bx + bend * (i / max(1, length - 1)) ** 2))
            col = tuple(petal_lo[ch] * (1 - t) + petal_hi[ch] * t for ch in range(3))
            spread = 2 if (t < 0.72) else 1
            for dx in range(-spread, spread + 1):
                if abs(dx) == spread and (i % 2 == 0):
                    continue
                if bell and dx == 0 and (i % 3 == 0):
                    continue
                c.put(x + dx, y, jitter_rgb(col, rng, 14))
    return c


# --- Archetype 4: Ferns (Bracken, Sword, Lady, Tree Fern, Maidenhair, Lava Fern) ---
def make_fern(seed, stem_col, frond_col, fronds=4, min_h=15, max_h=27, wide=True):
    rng = random.Random(seed)
    c = Canvas()
    xs = [5, 7, 9, 11] if fronds >= 4 else [5, 8, 11]
    for idx, bx in enumerate(xs[:fronds]):
        length = rng.randint(min_h, max_h)
        bend = (-3.8 if idx < fronds // 2 else 3.8) * rng.uniform(0.6, 1.15)
        for i in range(length):
            t = i / max(1, length - 1)
            y = H - 1 - i
            x = int(round(bx + bend * t * t))
            c.put(x, y, jitter_rgb(stem_col, rng, 8))
            if i >= 4 and i % 2 == 0:
                reach = int((3.4 if wide else 2.3) * math.sin(t * math.pi * 0.92)) + 1
                for side in (-1, 1):
                    for r in range(1, reach + 1):
                        s = 0.75 + 0.30 * t - 0.06 * r
                        c.put(x + side * r, y - (r // 2), jitter_rgb((frond_col[0] * s, frond_col[1] * s, frond_col[2] * s), rng, 10))
    return c


# --- Archetype 5: Low Ground Rosette / Moss / Lichen / Clover / Rafflesia ---
def make_rosette(seed, base_col, accent_col=None, max_h=9, spread=6, dots=4, big_center=False):
    rng = random.Random(seed)
    c = Canvas()
    for y in range(H - max_h, H):
        t = (H - y) / max(1, max_h)
        half = int(round(spread * (1.0 - 0.45 * t * t)))
        for x in range(8 - half, 8 + half + 1):
            if rng.random() < 0.85:
                s = 0.72 + 0.34 * t
                c.put(x, y, jitter_rgb((base_col[0] * s, base_col[1] * s, base_col[2] * s), rng, 14))
    if big_center and accent_col:
        # e.g. Rafflesia giant spotted flower low on the forest floor
        c.disc(8, H - 5, 4.5, accent_col, 10, rng)
        c.disc(8, H - 5, 1.8, (48, 18, 14), 8, rng)
        for _ in range(10):
            ang = rng.uniform(0, 6.28)
            rr = rng.uniform(2.1, 4.0)
            c.put(int(8 + math.cos(ang) * rr), int(H - 5 + math.sin(ang) * rr), (242, 224, 195))
    elif accent_col:
        for _ in range(dots):
            px = rng.randint(8 - spread + 1, 8 + spread - 1)
            py = rng.randint(H - max_h, H - 3)
            c.disc(px, py, 1.25, accent_col, 12, rng)
    return c


# --- Archetype 6: Broadleaf Tropical Plants (Monstera, Elephant Ear, Caladium, Heliconia, Pitcher) ---
def make_broadleaf(seed, stem_col, leaf_col, vein_col=None, fenestrated=False, pitcher=False):
    rng = random.Random(seed)
    c = Canvas()
    if pitcher:
        # Hanging/standing insectivorous pitcher cups!
        draw_base_leaves(c, stem_col, rng, count=4, max_h=12)
        for bx, lh, bend in ((4, 24, -2.0), (11, 27, 2.2), (8, 19, 0.3)):
            tx, ty = draw_stem(c, bx, lh, bend, stem_col, rng)
            for dy in range(0, 7):
                w = 2 if (1 <= dy <= 5) else 1
                col = vein_col if (dy <= 1 and vein_col) else leaf_col
                for dx in range(-w, w + 1):
                    c.put(tx + dx, ty + dy, jitter_rgb(col, rng, 12))
            c.put(tx, ty - 1, jitter_rgb(vein_col or leaf_col, rng, 10))
        return c

    leaves = [(5, 22, -2.5, 4.0), (11, 25, 2.6, 4.2), (8, 16, 0.0, 3.6)]
    for bx, lh, bend, lrad in leaves:
        tx, ty = draw_stem(c, bx, lh - 4, bend * 0.6, stem_col, rng, width=1)
        for dy in range(-int(lrad), int(lrad) + 2):
            for dx in range(-int(lrad), int(lrad) + 1):
                if (dx * dx) / (lrad * lrad) + (dy * dy) / ((lrad * 1.15) ** 2) <= 1.0:
                    if fenestrated and abs(dx) >= 2 and (dy in (-1, 2)):
                        continue  # Monstera leaf splits!
                    col = vein_col if (vein_col and (dx == 0 or (abs(dx) == abs(dy) and abs(dx) <= 2))) else leaf_col
                    c.put(tx + dx, ty + dy, jitter_rgb(col, rng, 10))
    return c


# --- Archetype 7: Exotic Structural Blooms (Bird of Paradise, Spider Lily, Sunflower, Bamboo Shoot, Orchid) ---
def make_exotic(seed, kind: str):
    rng = random.Random(seed)
    c = Canvas()
    if kind == "sunflower":
        draw_base_leaves(c, (62, 118, 44), rng, count=4, max_h=14)
        tx, ty = draw_stem(c, 8, 26, 0.8, (68, 128, 48), rng, width=2)
        c.disc(tx, ty, 4.4, (245, 198, 36), 14, rng)
        c.disc(tx, ty, 2.2, (72, 44, 22), 10, rng)
    elif kind == "bird_of_paradise":
        draw_base_leaves(c, (42, 118, 56), rng, count=5, max_h=18)
        for bx, lh, bend in ((6, 26, -1.8), (11, 29, 1.5)):
            tx, ty = draw_stem(c, bx, lh, bend, (46, 124, 58), rng)
            for dx in range(-2, 4):
                c.put(tx + dx, ty, (242, 124, 26))
                if dx >= 0:
                    c.put(tx + dx, ty - 1, (248, 166, 38))
                    c.put(tx + dx, ty - 2, (58, 102, 232) if dx == 1 else (240, 116, 24))
    elif kind == "spider_lily":
        draw_base_leaves(c, (54, 112, 52), rng, count=4, max_h=10)
        for bx, lh in ((5, 22), (11, 25)):
            tx, ty = draw_stem(c, bx, lh, rng.uniform(-1, 1), (62, 120, 56), rng)
            for a_deg in range(0, 360, 45):
                ar = math.radians(a_deg)
                for r in range(1, 5):
                    px = int(round(tx + math.cos(ar) * r))
                    py = int(round(ty + math.sin(ar) * r * 0.75))
                    c.put(px, py, jitter_rgb((228, 38, 48), rng, 14))
    elif kind == "white_spider_lily":
        draw_base_leaves(c, (52, 118, 62), rng, count=5, max_h=13)
        for bx, lh in ((5, 21), (10, 24)):
            tx, ty = draw_stem(c, bx, lh, rng.uniform(-1, 1), (62, 126, 68), rng)
            for a_deg in range(0, 360, 45):
                ar = math.radians(a_deg)
                for r in range(1, 5):
                    c.put(int(round(tx + math.cos(ar) * r)), int(round(ty + math.sin(ar) * r * 0.75)), jitter_rgb((244, 246, 242), rng, 8))
    elif kind == "heliconia":
        draw_base_leaves(c, (38, 118, 52), rng, count=5, max_h=17)
        tx, ty = draw_stem(c, 8, 28, 1.2, (46, 126, 56), rng)
        for step in range(4):
            by = ty + step * 3
            side = -1 if step % 2 == 0 else 1
            for r in range(1, 5):
                c.put(tx + side * r, by - (r // 3), (235, 52, 34) if r < 4 else (246, 214, 48))
                c.put(tx + side * r, by + 1 - (r // 3), (205, 36, 28))
    elif kind == "torch_ginger":
        draw_base_leaves(c, (42, 114, 52), rng, count=4, max_h=14)
        for bx, lh in ((6, 25), (11, 22)):
            tx, ty = draw_stem(c, bx, lh, rng.uniform(-1.2, 1.2), (56, 118, 56), rng)
            c.disc(tx, ty + 1, 2.8, (226, 42, 86), 14, rng)
            c.disc(tx, ty - 1, 1.8, (248, 134, 168), 10, rng)
    elif kind == "bamboo_shoot":
        for bx, lh in ((4, 22), (8, 28), (12, 19)):
            for i in range(lh):
                y = H - 1 - i
                node = (i % 6 == 0)
                col = (182, 196, 122) if node else (92, 146, 68)
                c.put(bx, y, jitter_rgb(col, rng, 10))
                c.put(bx + 1, y, jitter_rgb((col[0] * 0.85, col[1] * 0.85, col[2] * 0.85), rng, 8))
                if node and i > 6:
                    c.put(bx - 1, y - 1, (112, 166, 78))
                    c.put(bx + 2, y - 1, (112, 166, 78))
    elif kind == "orchid_magenta" or kind == "orchid_white":
        draw_base_leaves(c, (48, 114, 58), rng, count=4, max_h=10)
        pcol = (218, 58, 178) if kind == "orchid_magenta" else (244, 240, 228)
        ccol = (248, 212, 58)
        tx, ty = draw_stem(c, 7, 25, 3.0, (54, 116, 60), rng)
        for off_x, off_y in ((0, 0), (-2, 4), (-3, 8)):
            c.disc(tx + off_x, ty + off_y, 2.2, pcol, 10, rng)
            c.put(tx + off_x, ty + off_y, ccol)
    elif kind == "palm_sprout":
        for ang_d in (-55, -25, 0, 25, 55):
            ar = math.radians(ang_d)
            for r in range(1, 15):
                px = int(round(8 + math.sin(ar) * r * 0.62))
                py = int(round(H - 1 - math.cos(ar) * r * 1.45))
                c.put(px, py, jitter_rgb((58, 138, 62), rng, 12))
    elif kind == "tumbleweed":
        for _ in range(95):
            ang = rng.uniform(0, 6.28)
            rr = rng.uniform(1.0, 6.2)
            px = int(round(8 + math.cos(ang) * rr))
            py = int(round(H - 7 + math.sin(ang) * rr * 0.92))
            c.put(px, py, jitter_rgb((152, 126, 86), rng, 18))
    return c


def build_all_64():
    """Returns dict mapping layer index 32..95 -> Canvas."""
    s = {}
    # 32..39: Meadow & Steppe Grasses + Clover + Daisies + Buttercup + Poppy + Cornflower
    s[32] = make_grass(32, (118, 168, 72), (178, 196, 102), blades=8, min_h=12, max_h=22)                  # Meadow Fescue
    s[33] = make_grass(33, (158, 162, 82), (228, 206, 118), blades=7, min_h=16, max_h=27, plume=True)      # Golden Oatgrass
    s[34] = make_rosette(34, (68, 134, 58), (242, 244, 236), max_h=8, spread=6, dots=5)                    # White Clover
    s[35] = make_rosette(35, (64, 128, 56), (212, 88, 146), max_h=9, spread=6, dots=5)                     # Red Clover
    s[36] = make_flower(36, (66, 128, 54), (246, 246, 240), (244, 206, 46), count=4, min_h=12, max_h=21)   # Oxeye Daisy
    s[37] = make_flower(37, (68, 128, 52), (248, 214, 38), (214, 162, 22), count=4, min_h=10, max_h=18)    # Wild Dandelion
    s[38] = make_flower(38, (64, 124, 52), (246, 204, 24), (224, 152, 18), count=5, min_h=11, max_h=19, rad=1.8)  # Buttercup
    s[39] = make_flower(39, (64, 118, 52), (232, 42, 34), (36, 28, 24), count=3, min_h=14, max_h=23, rad=2.4)     # Corn Poppy
    # 40..47: Cornflower, Lupines, Tulips, Goldenrod, Chamomile, Yarrow
    s[40] = make_flower(40, (66, 122, 62), (56, 112, 232), (38, 66, 158), count=4, min_h=13, max_h=22)     # Blue Cornflower
    s[41] = make_spike_flower(41, (58, 118, 54), (104, 62, 208), (178, 134, 244), spikes=2, min_h=21, max_h=29)   # Purple Lupine
    s[42] = make_spike_flower(42, (60, 122, 56), (228, 98, 158), (248, 178, 212), spikes=2, min_h=20, max_h=28)   # Pink Lupine
    s[43] = make_flower(43, (64, 128, 58), (228, 48, 54), (246, 206, 52), count=3, min_h=14, max_h=21, rad=2.2)   # Wild Tulip Red
    s[44] = make_flower(44, (64, 128, 58), (246, 198, 36), (218, 116, 22), count=3, min_h=14, max_h=21, rad=2.2)  # Wild Tulip Gold
    s[45] = make_spike_flower(45, (72, 122, 52), (226, 174, 28), (248, 218, 62), spikes=3, min_h=19, max_h=28)    # Goldenrod
    s[46] = make_flower(46, (72, 132, 62), (244, 244, 234), (242, 196, 44), count=5, min_h=10, max_h=17, rad=1.6) # Chamomile
    s[47] = make_flower(47, (76, 124, 66), (236, 232, 222), (216, 186, 196), count=4, min_h=14, max_h=22, rad=2.2)# Yarrow
    # 48..55: Sunflower, Red Spider Lily, Japanese Anemone, Woodland Ferns, Bluebell, Lily of Valley, Foxglove
    s[48] = make_exotic(48, "sunflower")                                                                           # Wild Sunflower
    s[49] = make_exotic(49, "spider_lily")                                                                         # Red Spider Lily
    s[50] = make_flower(50, (62, 120, 56), (246, 188, 214), (244, 206, 56), count=3, min_h=15, max_h=24, rad=2.3) # Japanese Anemone
    s[51] = make_fern(51, (68, 114, 44), (92, 146, 54), fronds=4, min_h=18, max_h=27, wide=True)                  # Bracken Fern
    s[52] = make_fern(52, (42, 92, 38), (52, 126, 48), fronds=4, min_h=15, max_h=25, wide=True)                   # Sword Fern
    s[53] = make_fern(53, (56, 118, 48), (84, 162, 68), fronds=4, min_h=14, max_h=23, wide=False)                 # Lady Fern
    s[54] = make_flower(54, (54, 112, 50), (88, 108, 238), (154, 174, 248), count=4, min_h=13, max_h=20, rad=1.8, drooping=True)  # Bluebell
    s[55] = make_flower(55, (48, 112, 48), (244, 246, 242), None, count=4, min_h=11, max_h=18, rad=1.5, drooping=True)            # Lily of Valley
    # 56..63: Foxglove, Wood Sorrel, Trillium, Wild Garlic, Nettle, Violet, Autumn Crocus, Heather
    s[56] = make_spike_flower(56, (56, 114, 52), (186, 62, 164), (228, 124, 204), spikes=2, min_h=22, max_h=30, bell=True)        # Foxglove
    s[57] = make_rosette(57, (58, 134, 52), (242, 246, 234), max_h=7, spread=6, dots=3)                           # Wood Sorrel
    s[58] = make_flower(58, (46, 106, 48), (244, 242, 238), (232, 198, 62), count=3, min_h=11, max_h=17, rad=2.3) # Trillium
    s[59] = make_flower(59, (52, 124, 54), (242, 244, 238), (214, 224, 196), count=3, min_h=13, max_h=20, rad=2.2)# Wild Garlic
    s[60] = make_fern(60, (54, 102, 44), (66, 122, 48), fronds=3, min_h=14, max_h=22, wide=False)                 # Stinging Nettle
    s[61] = make_flower(61, (54, 114, 48), (124, 58, 206), (244, 208, 64), count=4, min_h=9, max_h=15, rad=1.8)   # Woodland Violet
    s[62] = make_flower(62, (82, 112, 54), (192, 116, 228), (242, 186, 48), count=4, min_h=10, max_h=16, rad=2.0) # Autumn Crocus
    s[63] = make_spike_flower(63, (78, 96, 56), (168, 72, 152), (214, 122, 196), spikes=3, min_h=11, max_h=18)    # Scottish Heather
    # 64..71: White Heather, Cotton Grass, Fireweed, Edelweiss, Alpine Gentian, Arctic Poppy, Saxifrage, Reindeer Lichen
    s[64] = make_spike_flower(64, (78, 96, 58), (222, 224, 218), (248, 248, 244), spikes=3, min_h=11, max_h=18)   # White Heather
    s[65] = make_grass(65, (86, 112, 62), (246, 246, 242), blades=6, min_h=14, max_h=22, plume=True)              # Cotton Grass
    s[66] = make_spike_flower(66, (66, 112, 54), (218, 56, 148), (244, 122, 186), spikes=2, min_h=21, max_h=29)   # Boreal Fireweed
    s[67] = make_flower(67, (98, 126, 94), (238, 240, 234), (236, 206, 86), count=4, min_h=9, max_h=15, rad=2.1)  # Edelweiss
    s[68] = make_flower(68, (64, 108, 58), (38, 86, 236), (118, 178, 250), count=4, min_h=8, max_h=14, rad=2.0)   # Alpine Gentian
    s[69] = make_flower(69, (84, 112, 72), (248, 224, 88), (212, 152, 34), count=3, min_h=10, max_h=16, rad=2.1)  # Arctic Poppy
    s[70] = make_rosette(70, (78, 102, 72), (186, 66, 168), max_h=7, spread=6, dots=6)                            # Purple Saxifrage
    s[71] = make_rosette(71, (194, 206, 188), (224, 232, 218), max_h=7, spread=6, dots=6)                         # Reindeer Lichen
    # 72..79: Feather Moss, Tundra Sedge, Mountain Arnica, Monstera, Elephant Ear, Bird of Paradise, Heliconia, Torch Ginger
    s[72] = make_rosette(72, (48, 106, 46), (82, 148, 62), max_h=6, spread=7, dots=5)                             # Boreal Feather Moss
    s[73] = make_grass(73, (118, 114, 68), (168, 146, 94), blades=7, min_h=10, max_h=17, spiky=True)              # Tundra Sedge
    s[74] = make_flower(74, (68, 116, 58), (246, 182, 28), (198, 112, 18), count=3, min_h=12, max_h=19, rad=2.2)  # Mountain Arnica
    s[75] = make_broadleaf(75, (32, 98, 42), (38, 138, 54), (72, 174, 78), fenestrated=True)                      # Monstera
    s[76] = make_broadleaf(76, (36, 108, 46), (48, 146, 58), (94, 182, 86), fenestrated=False)                    # Giant Elephant Ear
    s[77] = make_exotic(77, "bird_of_paradise")                                                                    # Bird of Paradise
    s[78] = make_exotic(78, "heliconia")                                                                           # Heliconia
    s[79] = make_exotic(79, "torch_ginger")                                                                        # Red Torch Ginger
    # 80..87: Hibiscus, Tropical Orchid, Cliff Orchid, Rafflesia, Pitcher Plant, Bamboo Shoots, Caladium, Tumbleweed
    s[80] = make_flower(80, (42, 116, 48), (236, 54, 48), (248, 208, 48), count=3, min_h=15, max_h=24, rad=2.6)   # Wild Hibiscus
    s[81] = make_exotic(81, "orchid_magenta")                                                                      # Tropical Orchid
    s[82] = make_exotic(82, "orchid_white")                                                                        # Guilin Cliff Orchid
    s[83] = make_rosette(83, (56, 86, 42), (186, 36, 32), max_h=8, spread=6, big_center=True)                     # Rafflesia Arnoldii
    s[84] = make_broadleaf(84, (54, 118, 48), (118, 152, 48), (196, 54, 44), pitcher=True)                        # Pitcher Plant
    s[85] = make_exotic(85, "bamboo_shoot")                                                                        # Young Bamboo Shoots
    s[86] = make_broadleaf(86, (44, 108, 52), (54, 134, 62), (228, 72, 126), fenestrated=False)                   # Wild Caladium
    s[87] = make_exotic(87, "tumbleweed")                                                                          # Tumbleweed / Dry Scrub
    # 88..95: Sturt's Desert Pea, Spinifex/Savanna Grass, Red Hot Poker, Lavender, Marram/Beach, Sea Holly, Lava Fern, Sulfur Lichen
    s[88] = make_flower(88, (96, 116, 72), (218, 28, 32), (26, 16, 18), count=4, min_h=10, max_h=17, rad=2.1)     # Sturt's Desert Pea
    s[89] = make_grass(89, (186, 156, 74), (224, 198, 114), blades=8, min_h=16, max_h=29, spiky=True)             # Spinifex / Savanna
    s[90] = make_spike_flower(90, (74, 124, 54), (246, 206, 42), (232, 46, 28), spikes=2, min_h=20, max_h=29)     # Red Hot Poker
    s[91] = make_spike_flower(91, (94, 118, 86), (128, 82, 208), (178, 132, 238), spikes=3, min_h=14, max_h=22)   # Wild Lavender
    s[92] = make_exotic(92, "palm_sprout")                                                                         # Oasis Date Sprout
    s[93] = make_flower(93, (88, 124, 106), (104, 148, 212), (176, 208, 242), count=3, min_h=12, max_h=20, rad=2.1)# Sea Holly
    s[94] = make_fern(94, (44, 52, 42), (72, 106, 54), fronds=4, min_h=11, max_h=19, wide=False)                  # Lava Pioneer Fern
    s[95] = make_rosette(95, (168, 178, 52), (226, 232, 72), max_h=6, spread=6, dots=6)                           # Sulfur Lichen / Fire Moss
    return s


def main():
    sprites = build_all_64()
    assert len(sprites) == 64
    for d in OUT_DIRS:
        for idx, canvas in sprites.items():
            canvas.save(d / f"grass_{idx}.png")
    print(f"Generated {len(sprites)} terrestrial flora textures (grass_32..95.png) into {len(OUT_DIRS)} dirs.")


if __name__ == "__main__":
    main()
