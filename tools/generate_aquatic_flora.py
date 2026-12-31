"""Generate crisp pixel-art textures for all 22 new aquatic flora/coral grass layers (grass_10..31.png, 16x32 RGBA)
and 6 new floating water flora layers (lily_2..7.png, 16x16 RGBA), plus a visual preview sheet.

Pure-Python dependency-free PNG writer (matches tools/generate_freshwater_plants.py).
Note on grass.frag hybrid tinting:
  - Grayscale pixels (low saturation) inherit per-instance biome tint.
  - Saturated RGB pixels preserve their vivid natural coral / flower / kelp / bioluminescent hues!
"""
from pathlib import Path
import math
import random
import struct
import zlib


class Image:
    def __init__(self, w: int, h: int):
        self.w = w
        self.h = h
        self.px = [[(0, 0, 0, 0)] * w for _ in range(h)]

    def put(self, x: int, y: int, rgba):
        if 0 <= x < self.w and 0 <= y < self.h:
            r, g, b, a = rgba
            self.px[y][x] = (
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                max(0, min(255, int(a))),
            )

    def get(self, x: int, y: int):
        if 0 <= x < self.w and 0 <= y < self.h:
            return self.px[y][x]
        return (0, 0, 0, 0)

    def save(self, path: Path):
        raw = b"".join(b"\x00" + bytes(v for p in row for v in p) for row in self.px)

        def chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png)


def lerp_rgb(c0, c1, t: float, jit: int = 0):
    t = max(0.0, min(1.0, t))
    return (
        c0[0] + (c1[0] - c0[0]) * t + jit,
        c0[1] + (c1[1] - c0[1]) * t + jit,
        c0[2] + (c1[2] - c0[2]) * t + jit,
        255,
    )


def draw_seg(img: Image, x0: float, y0: float, x1: float, y1: float, c0, c1, thick: int = 1, rng=None):
    steps = max(1, int(max(abs(x1 - x0), abs(y1 - y0)) * 2.0))
    for i in range(steps + 1):
        t = i / steps
        x = int(round(x0 + (x1 - x0) * t))
        y = int(round(y0 + (y1 - y0) * t))
        jit = rng.randint(-10, 10) if rng else 0
        col = lerp_rgb(c0, c1, t, jit)
        img.put(x, y, col)
        if thick >= 2:
            img.put(x + 1, y, lerp_rgb(c0, c1, t, jit - 18))
        if thick >= 3:
            img.put(x - 1, y, lerp_rgb(c0, c1, t, jit + 14))


# =============================================================================
# SALTWATER CORALS, KELP & SEAWEEDS (grass_10 .. grass_22, 16x32)
# =============================================================================

def make_staghorn_coral():
    """grass_10: Vivid coral-orange/pink branching staghorn fingers with pale calcified tips."""
    rng = random.Random(101)
    img = Image(16, 32)
    base_c = (182, 64, 58)
    mid_c = (232, 114, 84)
    tip_c = (252, 212, 178)
    # Thick calcified base stem
    draw_seg(img, 7, 31, 7, 23, base_c, mid_c, thick=3, rng=rng)
    # Main antlers branching outward & upward
    branches = [
        (7, 24, 3, 14, 2), (3, 14, 2, 6, 1), (3, 14, 5, 9, 1),
        (7, 23, 8, 12, 2), (8, 12, 7, 4, 1), (8, 12, 10, 7, 1),
        (8, 24, 12, 15, 2), (12, 15, 13, 6, 1), (12, 15, 10, 11, 1),
        (7, 27, 4, 20, 1), (8, 26, 13, 21, 1),
    ]
    for x0, y0, x1, y1, th in branches:
        draw_seg(img, x0, y0, x1, y1, mid_c, tip_c if y1 <= 11 else mid_c, thick=th, rng=rng)
        if y1 <= 11:
            img.put(x1, y1 - 1, (*tip_c, 255))
    return img


def make_elkhorn_coral():
    """grass_11: Broad golden-amber branching elkhorn coral paddles."""
    rng = random.Random(102)
    img = Image(16, 32)
    dark_c = (158, 104, 38)
    mid_c = (218, 156, 56)
    edge_c = (248, 224, 150)
    # Sturdy trunk
    draw_seg(img, 7, 31, 7, 22, dark_c, mid_c, thick=3, rng=rng)
    # Sweeping broad palmate paddles
    for sx, sy, ex, ey in [(7, 23, 2, 14), (7, 22, 13, 13), (7, 20, 5, 8), (8, 20, 11, 7)]:
        draw_seg(img, sx, sy, ex, ey, dark_c, mid_c, thick=3, rng=rng)
    # Broad flat blade tips
    for cx, cy, rw in [(3, 13, 2), (12, 12, 2), (5, 7, 2), (11, 6, 2), (8, 10, 2)]:
        for dy in range(-2, 3):
            for dx in range(-rw, rw + 1):
                if abs(dx) + abs(dy) <= rw + 1:
                    is_edge = (dy == -2 or abs(dx) == rw)
                    c = edge_c if is_edge else mid_c
                    j = rng.randint(-10, 10)
                    img.put(cx + dx, cy + dy, (c[0] + j, c[1] + j, c[2] + j, 255))
    return img


def make_sea_fan():
    """grass_12: Delicate lacy Gorgonian Sea Fan in deep magenta-violet & coral-red."""
    rng = random.Random(103)
    img = Image(16, 32)
    stem_c = (118, 32, 86)
    fan_c = (196, 56, 132)
    hi_c = (242, 118, 168)
    draw_seg(img, 7, 31, 7, 25, stem_c, fan_c, thick=2, rng=rng)
    # Fan ribs radiating out in an oval lattice
    for y in range(4, 26):
        ny = (y - 15.0) / 11.0
        half_w = int(round(6.8 * math.sqrt(max(0.0, 1.0 - ny * ny))))
        for x in range(8 - half_w, 8 + half_w + 1):
            dx = x - 7.5
            # Open lacy mesh pattern
            is_rib = (abs(dx) < 0.8) or (abs((abs(dx) * 1.4 - (26 - y) * 0.42)) % 2.6 < 0.95)
            is_cross = ((y + int(abs(dx))) % 3 == 0) and (rng.random() < 0.72)
            is_rim = (abs(x - 7.5) >= half_w - 0.6)
            if is_rib or is_cross or is_rim:
                t = max(0.0, min(1.0, (25 - y) / 21.0))
                img.put(x, y, lerp_rgb(stem_c, hi_c if is_rim else fan_c, t, rng.randint(-12, 12)))
    return img


def make_fire_coral():
    """grass_13: Mustard-gold serrated Fire Coral blades with crisp white stinging tips."""
    rng = random.Random(104)
    img = Image(16, 32)
    base_c = (150, 96, 22)
    body_c = (218, 158, 36)
    tip_c = (250, 244, 218)
    blades = [(3, 18, 1), (6, 25, 2), (9, 27, 2), (12, 21, 1), (4, 13, 1), (11, 15, 1)]
    for bx, h, th in blades:
        for i in range(h):
            y = 31 - i
            t = i / max(1, h - 1)
            sway = int(round(math.sin(t * 2.5 + bx) * 1.2))
            x = bx + sway
            col = lerp_rgb(base_c, tip_c if t > 0.82 else body_c, t, rng.randint(-8, 8))
            img.put(x, y, col)
            if th >= 2 and t < 0.86:
                img.put(x + 1, y, lerp_rgb(base_c, body_c, t, -16))
            if i % 4 == 2 and t > 0.25 and t < 0.85:
                side = -1 if (i // 4) % 2 == 0 else 1
                img.put(x + side, y, lerp_rgb(body_c, tip_c, 0.7, 0))
    return img


def make_organ_pipe_coral():
    """grass_14: Tight vertical crimson calcareous pipes crowned with bright mint-green star polyps."""
    rng = random.Random(105)
    img = Image(16, 32)
    pipe_dark = (128, 28, 34)
    pipe_lit = (188, 46, 50)
    polyp_a = (126, 224, 166)
    polyp_b = (192, 248, 206)
    tubes = [(2, 14), (4, 19), (6, 23), (8, 25), (10, 21), (12, 17), (14, 12)]
    for tx, h in tubes:
        for i in range(h):
            y = 31 - i
            t = i / max(1, h - 1)
            img.put(tx, y, lerp_rgb(pipe_dark, pipe_lit, t, rng.randint(-8, 8)))
            if tx + 1 < 16 and i < h - 1:
                img.put(tx + 1, y, lerp_rgb(pipe_dark, pipe_lit, t * 0.5, -16))
        # Star-shaped mint polyp crown at top of each pipe!
        py = 31 - h
        img.put(tx, py, (*polyp_b, 255))
        img.put(tx - 1, py, (*polyp_a, 255))
        img.put(tx + 1, py, (*polyp_a, 255))
        img.put(tx, py - 1, (*polyp_b, 255))
    return img


def make_sea_anemone():
    """grass_15: Plump rosy base with flowing turquoise-and-pink tentacles."""
    rng = random.Random(106)
    img = Image(16, 32)
    foot_c = (158, 62, 92)
    foot_hi = (206, 98, 128)
    tent_c = (232, 118, 164)
    tip_c = (110, 232, 238)
    # Plump fleshy pedal column
    for y in range(23, 32):
        for x in range(4, 12):
            if y == 23 and (x == 4 or x == 11):
                continue
            shade = 1.0 - abs(x - 7.5) / 5.0
            img.put(x, y, lerp_rgb(foot_c, foot_hi, shade, rng.randint(-8, 8)))
    # Flowing tentacles curving outward from crown
    tentacles = [
        (5, 23, 1, 13), (6, 23, 3, 9), (7, 23, 5, 7), (7, 23, 7, 5),
        (8, 23, 9, 6), (9, 23, 11, 8), (10, 23, 13, 11), (10, 23, 14, 15),
        (6, 24, 2, 17), (9, 24, 13, 18),
    ]
    for x0, y0, x1, y1 in tentacles:
        steps = 14
        for i in range(steps + 1):
            t = i / steps
            curve = math.sin(t * math.pi) * (1.4 if x1 > 7 else -1.4)
            x = int(round(x0 + (x1 - x0) * t + curve))
            y = int(round(y0 + (y1 - y0) * t))
            col = lerp_rgb(tent_c, tip_c, max(0.0, (t - 0.55) / 0.45), rng.randint(-8, 8))
            img.put(x, y, col)
    return img


def make_giant_kelp_stalk():
    """grass_16: Seamless full-height (y=0..31) Giant Kelp stalk with ruffled olive-gold fronds & gas bladders."""
    rng = random.Random(107)
    img = Image(16, 32)
    stem_c = (94, 108, 42)
    leaf_dark = (74, 104, 38)
    leaf_lit = (138, 154, 54)
    bladder_c = (182, 174, 68)
    # Continuous vertical sinuous stipe from y=31 to y=0 so stacked segments join seamlessly!
    for y in range(32):
        cx = 7 + int(round(math.sin(y * 0.39) * 1.1))
        img.put(cx, y, (*stem_c, 255))
        img.put(cx + 1, y, (stem_c[0] - 14, stem_c[1] - 14, stem_c[2] - 8, 255))
        # Alternating ruffled kelp blades + round pneumatocyst gas bulb
        if y % 5 == 1:
            side = -1 if ((y // 5) % 2 == 0) else 1
            img.put(cx + side, y, (*bladder_c, 255))
            for k in range(2, 7):
                lx = cx + side * k
                ly = y - (k // 2) + (1 if k > 4 else 0)
                t = (k - 2) / 4.0
                img.put(lx, ly, lerp_rgb(leaf_dark, leaf_lit, t, rng.randint(-8, 8)))
                if k <= 5:
                    img.put(lx, ly + 1, lerp_rgb(leaf_dark, leaf_lit, t * 0.65, rng.randint(-8, 8)))
    return img


def make_giant_kelp_crown():
    """grass_17: Sunlit leafy canopy crown for the top segment of a Giant Kelp column."""
    rng = random.Random(108)
    img = Image(16, 32)
    stem_c = (104, 118, 46)
    leaf_dark = (88, 118, 42)
    leaf_lit = (168, 182, 66)
    bladder_c = (204, 194, 78)
    for y in range(8, 32):
        cx = 7 + int(round(math.sin(y * 0.39) * 1.0))
        img.put(cx, y, (*stem_c, 255))
        if y % 4 == 0:
            side = -1 if ((y // 4) % 2 == 0) else 1
            img.put(cx + side, y, (*bladder_c, 255))
            for k in range(2, 7):
                lx = cx + side * k
                ly = y - (k // 2)
                img.put(lx, ly, lerp_rgb(leaf_dark, leaf_lit, k / 6.0, rng.randint(-8, 8)))
                img.put(lx, ly - 1, lerp_rgb(leaf_dark, leaf_lit, 0.85, rng.randint(-8, 8)))
    # Spreading crown fronds fanning outward near top (y=2..10)
    for bx, ty in [(3, 4), (6, 2), (9, 2), (12, 5), (4, 8), (11, 8)]:
        draw_seg(img, 7, 11, bx, ty, leaf_dark, leaf_lit, thick=2, rng=rng)
    return img


def make_sea_lettuce():
    """grass_18: Wide translucent ruffled emerald-lime Sea Lettuce (Ulva) fronds."""
    rng = random.Random(109)
    img = Image(16, 32)
    dark_c = (54, 134, 58)
    mid_c = (94, 186, 78)
    edge_c = (146, 224, 108)
    lobes = [(5, 22, 3.6, 8.5), (10, 21, 3.8, 9.2), (8, 24, 3.2, 7.0)]
    for cx, cy, rx, ry in lobes:
        for y in range(11, 32):
            for x in range(1, 15):
                dx = (x - cx) / rx
                dy = (y - cy) / ry
                ruffle = 0.16 * math.sin(y * 1.1 + x * 0.9)
                r = math.hypot(dx, dy) + ruffle
                if r < 1.0:
                    t = max(0.0, min(1.0, (31 - y) / 20.0))
                    c = edge_c if r > 0.78 else mid_c
                    img.put(x, y, lerp_rgb(dark_c, c, t, rng.randint(-8, 8)))
    return img


def make_red_seaweed():
    """grass_19: Cold-water burgundy/crimson Red Seaweed (Dulse) forked ribbons."""
    rng = random.Random(110)
    img = Image(16, 32)
    dark_c = (98, 22, 42)
    mid_c = (158, 38, 64)
    hi_c = (210, 74, 96)
    fronds = [
        (7, 31, 3, 18), (3, 18, 2, 8), (3, 18, 6, 11),
        (8, 31, 9, 16), (9, 16, 7, 6), (9, 16, 12, 9),
        (8, 31, 13, 20), (13, 20, 14, 12),
    ]
    for x0, y0, x1, y1 in fronds:
        draw_seg(img, x0, y0, x1, y1, dark_c, hi_c if y1 < 13 else mid_c, thick=2, rng=rng)
    return img


def make_bladderwrack():
    """grass_20: Olive-brown coastal Rockweed/Bladderwrack with paired golden air bladders."""
    rng = random.Random(111)
    img = Image(16, 32)
    dark_c = (72, 68, 30)
    mid_c = (114, 108, 44)
    pod_c = (176, 158, 66)
    forks = [
        (7, 31, 4, 21), (4, 21, 2, 11), (4, 21, 6, 13),
        (8, 31, 11, 20), (11, 20, 9, 10), (11, 20, 14, 12),
        (7, 26, 8, 15),
    ]
    for x0, y0, x1, y1 in forks:
        draw_seg(img, x0, y0, x1, y1, dark_c, mid_c, thick=2, rng=rng)
        # Paired oval air bladders along forks
        mx, my = int((x0 + x1) * 0.5), int((y0 + y1) * 0.5)
        img.put(mx - 1, my, (*pod_c, 255))
        img.put(mx + 1, my, (*pod_c, 255))
    return img


def make_biolum_sea_pen():
    """grass_21: Deep-sea Bioluminescent Sea Pen quill glowing soft cyan-aqua."""
    rng = random.Random(112)
    img = Image(16, 32)
    stalk_c = (44, 116, 152)
    vane_c = (74, 206, 238)
    glow_c = (168, 250, 255)
    # Central glowing rachis
    for y in range(4, 32):
        cx = 7 + int(round(math.sin(y * 0.22) * 0.8))
        t = (31 - y) / 27.0
        img.put(cx, y, lerp_rgb(stalk_c, glow_c, t, 0))
        if 5 <= y <= 25:
            ny = (y - 15.0) / 10.5
            span = int(round(5.8 * math.sqrt(max(0.0, 1.0 - ny * ny))))
            if y % 2 == 0:
                for side in (-1, 1):
                    for k in range(1, span + 1):
                        col = lerp_rgb(vane_c, glow_c, k / max(1, span), rng.randint(-8, 8))
                        img.put(cx + side * k, y - (k // 3), col)
    return img


def make_abyssal_glow_anemone():
    """grass_22: Deep-sea neon-violet & aquamarine translucent tube anemone."""
    rng = random.Random(113)
    img = Image(16, 32)
    tube_c = (68, 56, 112)
    tube_hi = (108, 86, 168)
    tent_c = (166, 98, 248)
    tip_c = (118, 248, 232)
    # Slender stalked glass-sponge/tube base
    for y in range(20, 32):
        for x in range(6, 10):
            img.put(x, y, lerp_rgb(tube_c, tube_hi, 1.0 - abs(x - 7.5) / 2.5, rng.randint(-6, 6)))
    # Long graceful glowing filaments arching outward
    arcs = [
        (6, 20, 1, 10), (7, 20, 3, 6), (7, 20, 6, 3), (8, 20, 9, 3),
        (8, 20, 12, 6), (9, 20, 14, 10), (6, 21, 2, 16), (9, 21, 13, 16),
    ]
    for x0, y0, x1, y1 in arcs:
        for i in range(15):
            t = i / 14.0
            arch = math.sin(t * math.pi) * (1.5 if x1 > 7 else -1.5)
            x = int(round(x0 + (x1 - x0) * t + arch))
            y = int(round(y0 + (y1 - y0) * t))
            img.put(x, y, lerp_rgb(tent_c, tip_c, t, rng.randint(-8, 8)))
    return img


# =============================================================================
# FRESHWATER SUBMERGED & EMERGENT FLORA (grass_23 .. grass_31, 16x32)
# =============================================================================

def make_elodea():
    """grass_23: Bright emerald Elodea / Canadian Waterweed with dense tiered leaf whorls."""
    rng = random.Random(201)
    img = Image(16, 32)
    stem_c = (56, 124, 52)
    leaf_c = (86, 178, 76)
    tip_c = (138, 218, 108)
    for sx, h in [(5, 28), (10, 30), (8, 22)]:
        for i in range(h):
            y = 31 - i
            t = i / max(1, h - 1)
            x = sx + int(round(math.sin(t * 3.8 + sx) * 1.1))
            img.put(x, y, lerp_rgb(stem_c, leaf_c, t, 0))
            if i % 2 == 1 and i > 1:
                reach = 2 if t < 0.85 else 1
                for side in (-1, 1):
                    for k in range(1, reach + 1):
                        img.put(x + side * k, y, lerp_rgb(leaf_c, tip_c, t, rng.randint(-10, 10)))
    return img


def make_amazon_sword():
    """grass_24: Broad lush rosette of sword-shaped Amazon Sword leaves."""
    rng = random.Random(202)
    img = Image(16, 32)
    dark_c = (44, 112, 46)
    mid_c = (78, 162, 66)
    vein_c = (128, 204, 96)
    blades = [(7, 31, 3, 12), (7, 31, 6, 7), (8, 31, 10, 6), (8, 31, 13, 13), (7, 31, 8, 10)]
    for x0, y0, x1, y1 in blades:
        steps = 20
        for i in range(steps + 1):
            t = i / steps
            cx = x0 + (x1 - x0) * t
            cy = y0 + (y1 - y0) * t
            # Broad in the middle, tapered at root & tip
            w = int(round(1.6 * math.sin(t * math.pi)))
            for dx in range(-w, w + 1):
                c = vein_c if dx == 0 else (mid_c if abs(dx) < w else dark_c)
                img.put(int(round(cx)) + dx, int(round(cy)), lerp_rgb(dark_c, c, 0.35 + 0.65 * t, rng.randint(-6, 6)))
    return img


def make_red_rotala():
    """grass_25: Freshwater Red Rotala / Ludwigia transitioning from olive base to ruby-copper tips!"""
    rng = random.Random(203)
    img = Image(16, 32)
    base_c = (78, 116, 48)
    mid_c = (168, 76, 52)
    top_c = (224, 72, 68)
    for sx, h in [(4, 24), (8, 30), (12, 26), (6, 19)]:
        for i in range(h):
            y = 31 - i
            t = i / max(1, h - 1)
            x = sx + int(round(math.sin(t * 3.0 + sx) * 1.0))
            col = lerp_rgb(base_c, mid_c, t * 1.8) if t < 0.55 else lerp_rgb(mid_c, top_c, (t - 0.55) / 0.45)
            img.put(x, y, col)
            if i % 3 == 1 and i > 2:
                img.put(x - 1, y, col)
                img.put(x + 1, y, col)
                if t > 0.6:
                    img.put(x - 2, y - 1, (*top_c, 255))
                    img.put(x + 2, y - 1, (*top_c, 255))
    return img


def make_river_water_moss():
    """grass_26: Low dense dark-emerald River Water Moss / Java Moss clinging to wet river stones."""
    rng = random.Random(204)
    img = Image(16, 32)
    dark_c = (32, 74, 34)
    mid_c = (58, 118, 48)
    hi_c = (104, 168, 68)
    # Low mossy cushion occupying bottom half (y=16..31) with fine feathery shoots
    for x in range(1, 15):
        h = 6 + int(round(6.5 * math.sin((x / 15.0) * math.pi))) + rng.randint(-2, 3)
        for i in range(h):
            y = 31 - i
            t = i / max(1, h - 1)
            if t > 0.72 and rng.random() < 0.35:
                continue
            img.put(x, y, lerp_rgb(dark_c, hi_c if t > 0.7 else mid_c, t, rng.randint(-10, 10)))
    return img


def make_deep_pondweed():
    """grass_27: Seamless stackable Deep Freshwater Pondweed (Potamogeton) with translucent olive-green lance leaves."""
    rng = random.Random(205)
    img = Image(16, 32)
    stem_c = (68, 114, 52)
    leaf_c = (94, 156, 68)
    hi_c = (144, 196, 98)
    for y in range(32):
        cx = 7 + int(round(math.sin(y * 0.35) * 1.1))
        img.put(cx, y, (*stem_c, 255))
        if y % 4 == 1:
            side = -1 if ((y // 4) % 2 == 0) else 1
            for k in range(1, 6):
                img.put(cx + side * k, y - (k // 2), lerp_rgb(leaf_c, hi_c, k / 5.0, rng.randint(-8, 8)))
                if 2 <= k <= 4:
                    img.put(cx + side * k, y - (k // 2) + 1, lerp_rgb(stem_c, leaf_c, 0.7, 0))
    return img


def make_papyrus_sedge():
    """grass_28: Tall emerald Papyrus stalks topped with radiating umbrella plumes!"""
    rng = random.Random(206)
    img = Image(16, 32)
    stalk_dark = (54, 106, 44)
    stalk_lit = (92, 152, 62)
    plume_c = (122, 184, 72)
    tip_c = (188, 196, 92)
    heads = [(5, 9, 4), (11, 6, 4), (8, 13, 3)]
    for hx, hy, rad in heads:
        draw_seg(img, hx, 31, hx, hy + 1, stalk_dark, stalk_lit, thick=1, rng=rng)
        # Exploding umbrella starburst plume
        for ang_i in range(10):
            ang = -math.pi * 0.15 + (ang_i / 9.0) * math.pi * 1.30
            ex = hx + math.cos(ang) * rad
            ey = hy - math.sin(ang) * (rad * 0.85) + 0.5
            draw_seg(img, hx, hy, ex, ey, plume_c, tip_c, thick=1, rng=rng)
    return img


def make_water_iris():
    """grass_29: Upright sword-leaf marsh Iris with vivid golden-yellow & violet-blue blossoms!"""
    rng = random.Random(207)
    img = Image(16, 32)
    leaf_dark = (48, 104, 46)
    leaf_lit = (88, 154, 68)
    gold_c = (244, 204, 48)
    gold_hi = (255, 236, 120)
    viol_c = (126, 92, 224)
    # Upright sword blades
    for bx, tx, ty in [(5, 2, 12), (7, 5, 7), (8, 9, 6), (10, 13, 11), (6, 8, 11)]:
        draw_seg(img, bx, 31, tx, ty, leaf_dark, leaf_lit, thick=1, rng=rng)
    # 2 vivid Iris flowers at tips
    for fx, fy, fc, fhi in [(5, 6, gold_c, gold_hi), (10, 8, viol_c, (192, 168, 255))]:
        for dx, dy in [(0, 0), (-1, 0), (1, 0), (0, -1), (0, 1), (-1, 1), (1, 1)]:
            img.put(fx + dx, fy + dy, (*(fhi if dy <= 0 else fc), 255))
    return img


def make_arrowhead():
    """grass_30: Marsh Arrowhead (Sagittaria) triangular leaves + delicate white 3-petal blossoms."""
    rng = random.Random(208)
    img = Image(16, 32)
    stem_c = (56, 112, 48)
    leaf_c = (84, 158, 66)
    leaf_hi = (118, 192, 88)
    white_c = (246, 248, 240)
    yellow_c = (238, 202, 62)
    # 3 distinct arrowhead-shaped leaves
    for lx, ly in [(4, 16), (11, 18), (8, 22)]:
        draw_seg(img, 7, 31, lx, ly + 2, stem_c, leaf_c, thick=1, rng=rng)
        # Triangular arrowhead silhouette with barbed lower lobes
        for dy in range(-3, 3):
            w = max(0, (dy + 3) // 2 + 1)
            for dx in range(-w, w + 1):
                if dy == 2 and abs(dx) < w:
                    continue  # notched base of arrowhead!
                img.put(lx + dx, ly + dy, (*(leaf_hi if dy < 0 else leaf_c), 255))
    # Central flower spike with white 3-petal blooms
    draw_seg(img, 8, 31, 8, 7, stem_c, leaf_c, thick=1, rng=rng)
    for fy in (7, 11):
        img.put(8, fy, (*yellow_c, 255))
        for dx, dy in [(-1, 0), (1, 0), (0, -1)]:
            img.put(8 + dx, fy + dy, (*white_c, 255))
    return img


def make_horsetail_rush():
    """grass_31: Prehistoric vertical bamboo-like Horsetail Rush stems with dark nodal rings."""
    rng = random.Random(209)
    img = Image(16, 32)
    stem_a = (76, 128, 64)
    stem_b = (108, 162, 84)
    node_c = (38, 52, 34)
    cone_c = (158, 134, 78)
    stems = [(3, 21), (6, 28), (9, 30), (12, 24), (14, 17)]
    for sx, h in stems:
        for i in range(h):
            y = 31 - i
            t = i / max(1, h - 1)
            is_node = (i > 0 and i % 5 == 0)
            col = (*node_c, 255) if is_node else lerp_rgb(stem_a, stem_b, t, rng.randint(-6, 6))
            img.put(sx, y, col)
            if h >= 24 and i < h - 3:
                img.put(sx + 1, y, (*node_c, 255) if is_node else lerp_rgb(stem_a, stem_b, t * 0.7, -14))
        # Spore cone (strobilus) tip
        img.put(sx, 31 - h, (*cone_c, 255))
        img.put(sx, 30 - h, (*cone_c, 255))
    return img


# =============================================================================
# FLOATING SURFACE FLORA (lily_2 .. lily_7, 16x16)
# =============================================================================

def make_victoria_lily():
    """lily_2: Giant Victoria Water Lily platter with radial ribs & copper-red upturned rim."""
    rng = random.Random(301)
    img = Image(16, 16)
    green_a = (56, 126, 54)
    green_b = (94, 166, 72)
    rim_c = (168, 72, 56)
    for y in range(16):
        for x in range(16):
            dx = x - 7.5
            dy = y - 7.5
            r = math.hypot(dx, dy)
            if r <= 7.3:
                if r >= 6.2:
                    img.put(x, y, lerp_rgb(rim_c, (206, 98, 74), (r - 6.2) / 1.1, rng.randint(-6, 6)))
                else:
                    ang = math.atan2(dy, dx)
                    rib = 0.5 + 0.5 * math.cos(ang * 8.0)
                    img.put(x, y, lerp_rgb(green_a, green_b, 0.35 + 0.65 * rib * (r / 6.2), rng.randint(-6, 6)))
    return img


def make_duckweed_mat():
    """lily_3: Dense speckled floating mat of tiny bright-lime Duckweed discs."""
    rng = random.Random(302)
    img = Image(16, 16)
    palette = [(118, 198, 64), (92, 174, 54), (154, 218, 82), (76, 148, 48)]
    for _ in range(36):
        cx = rng.randint(1, 14)
        cy = rng.randint(1, 14)
        if math.hypot(cx - 7.5, cy - 7.5) > 7.4:
            continue
        c = rng.choice(palette)
        img.put(cx, cy, (*c, 255))
        if rng.random() < 0.65:
            img.put(cx + rng.choice((-1, 1)), cy, (c[0] - 12, c[1] - 10, c[2] - 8, 255))
    return img


def make_water_hyacinth():
    """lily_4: Cluster of glossy round buoyant leaves + central lavender-violet hyacinth bloom."""
    rng = random.Random(303)
    img = Image(16, 16)
    leaf_a = (46, 124, 54)
    leaf_b = (86, 168, 72)
    bloom_a = (152, 108, 224)
    bloom_b = (212, 184, 255)
    yellow_eye = (248, 216, 68)
    # 5 glossy circular pads arranged in a rosette
    pads = [(4, 6, 3.0), (11, 5, 3.0), (4, 11, 2.8), (11, 11, 2.9), (7, 9, 3.2)]
    for cx, cy, rad in pads:
        for y in range(16):
            for x in range(16):
                r = math.hypot(x - cx, y - cy)
                if r <= rad:
                    img.put(x, y, lerp_rgb(leaf_a, leaf_b, 1.0 - r / rad, rng.randint(-6, 6)))
    # Central lavender-purple hyacinth blossom cluster
    for dx, dy in [(0, 0), (-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (1, 1)]:
        col = yellow_eye if (dx == 0 and dy == 0) else (bloom_b if (dx + dy) < 0 else bloom_a)
        img.put(7 + dx, 7 + dy, (*col, 255))
    return img


def make_water_lettuce():
    """lily_5: Velvety pale-sage ruffled rosette (Water Lettuce / Pistia)."""
    rng = random.Random(304)
    img = Image(16, 16)
    core_c = (152, 206, 114)
    mid_c = (118, 178, 96)
    edge_c = (178, 222, 148)
    for y in range(16):
        for x in range(16):
            dx = x - 7.5
            dy = y - 7.5
            r = math.hypot(dx, dy)
            ang = math.atan2(dy, dx)
            petal_r = 5.4 + 1.5 * math.sin(ang * 6.0)
            if r <= petal_r:
                t = r / max(1.0, petal_r)
                rib = 0.5 + 0.5 * math.cos(ang * 12.0)
                c = edge_c if t > 0.78 else (core_c if t < 0.32 else mid_c)
                img.put(x, y, lerp_rgb(mid_c, c, 0.5 + 0.5 * rib, rng.randint(-6, 6)))
    return img


def make_red_azolla():
    """lily_6: Rusty-crimson & amber-olive floating Red Azolla / Fairy Moss mat."""
    rng = random.Random(305)
    img = Image(16, 16)
    palette = [(164, 58, 44), (192, 86, 52), (132, 74, 46), (112, 128, 52)]
    for _ in range(42):
        cx = rng.randint(1, 14)
        cy = rng.randint(1, 14)
        if math.hypot(cx - 7.5, cy - 7.5) > 7.3:
            continue
        c = rng.choice(palette)
        img.put(cx, cy, (*c, 255))
        if rng.random() < 0.70:
            img.put(cx, cy + rng.choice((-1, 1)), (c[0] - 10, c[1] - 8, c[2] - 6, 255))
    return img


def make_floating_sargassum():
    """lily_7: Golden-amber tangled marine Sargassum seaweed raft with tiny round floats."""
    rng = random.Random(306)
    img = Image(16, 16)
    dark_c = (118, 92, 32)
    gold_c = (176, 142, 48)
    berry_c = (218, 184, 74)
    # Tangled floating strands
    for sx, sy, ex, ey in [(2, 4, 13, 12), (3, 12, 13, 4), (6, 2, 10, 14), (2, 8, 14, 9)]:
        draw_seg(img, sx, sy, ex, ey, dark_c, gold_c, thick=1, rng=rng)
    for _ in range(14):
        bx = rng.randint(2, 13)
        by = rng.randint(2, 13)
        if math.hypot(bx - 7.5, by - 7.5) <= 6.5:
            img.put(bx, by, (*berry_c, 255))
    return img


def main():
    root = Path(__file__).resolve().parent.parent
    out_dirs = [root / "assets" / "textures"]
    for extra in ("build/debug/assets/textures", "build/release/assets/textures"):
        p = root / extra
        if p.exists():
            out_dirs.append(p)

    grass_imgs = {
        "grass_10.png": make_staghorn_coral(),
        "grass_11.png": make_elkhorn_coral(),
        "grass_12.png": make_sea_fan(),
        "grass_13.png": make_fire_coral(),
        "grass_14.png": make_organ_pipe_coral(),
        "grass_15.png": make_sea_anemone(),
        "grass_16.png": make_giant_kelp_stalk(),
        "grass_17.png": make_giant_kelp_crown(),
        "grass_18.png": make_sea_lettuce(),
        "grass_19.png": make_red_seaweed(),
        "grass_20.png": make_bladderwrack(),
        "grass_21.png": make_biolum_sea_pen(),
        "grass_22.png": make_abyssal_glow_anemone(),
        "grass_23.png": make_elodea(),
        "grass_24.png": make_amazon_sword(),
        "grass_25.png": make_red_rotala(),
        "grass_26.png": make_river_water_moss(),
        "grass_27.png": make_deep_pondweed(),
        "grass_28.png": make_papyrus_sedge(),
        "grass_29.png": make_water_iris(),
        "grass_30.png": make_arrowhead(),
        "grass_31.png": make_horsetail_rush(),
    }
    lily_imgs = {
        "lily_2.png": make_victoria_lily(),
        "lily_3.png": make_duckweed_mat(),
        "lily_4.png": make_water_hyacinth(),
        "lily_5.png": make_water_lettuce(),
        "lily_6.png": make_red_azolla(),
        "lily_7.png": make_floating_sargassum(),
    }

    for d in out_dirs:
        for name, im in {**grass_imgs, **lily_imgs}.items():
            im.save(d / name)
    print(f"Wrote {len(grass_imgs)} grass + {len(lily_imgs)} lily textures to {len(out_dirs)} dirs.")

    # Save a scaled contact sheet to conversation scratch for visual inspection!
    scratch = Path(r"C:\Users\tangc\.gemini\antigravity\brain\f977b3bd-4259-4590-aab6-99cfce3d1497\scratch")
    if scratch.exists():
        scale = 4
        cols = 11
        pad = 2
        cell_w = 16 * scale + pad * 2
        cell_h = 32 * scale + pad * 2
        sheet = Image(cols * cell_w, 3 * cell_h)
        # Dark slate-ocean background so both light & dark sprites pop clearly
        for y in range(sheet.h):
            for x in range(sheet.w):
                sheet.put(x, y, (22, 32, 42, 255))
        all_grass = list(grass_imgs.values())
        for idx, im in enumerate(all_grass):
            r = idx // cols
            c = idx % cols
            ox = c * cell_w + pad
            oy = r * cell_h + pad
            for py in range(im.h):
                for px in range(im.w):
                    col = im.get(px, py)
                    if col[3] > 128:
                        for sy in range(scale):
                            for sx in range(scale):
                                sheet.put(ox + px * scale + sx, oy + py * scale + sy, col)
        for idx, im in enumerate(lily_imgs.values()):
            ox = idx * cell_w + pad
            oy = 2 * cell_h + pad + 8 * scale
            for py in range(im.h):
                for px in range(im.w):
                    col = im.get(px, py)
                    if col[3] > 128:
                        for sy in range(scale):
                            for sx in range(scale):
                                sheet.put(ox + px * scale + sx, oy + py * scale + sy, col)
        sheet.save(scratch / "aquatic_flora_sheet.png")
        print("Wrote preview sheet:", scratch / "aquatic_flora_sheet.png")


if __name__ == "__main__":
    main()
