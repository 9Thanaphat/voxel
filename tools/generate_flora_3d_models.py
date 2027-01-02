"""Generate 8 sculpted 3D Low-Poly Blockbench (.bbmodel) + 32x32 pixel-art PNG terrestrial flora archetypes
with standardized UV-split phenology layout:
  - Left half  u in [0..16) : Stem, trunk, woody twigs & natural foliage (shaded green + seasonal autumn/frost!)
  - Right half u in [16..32]: 3D Volumetric Fruit / Berry / Blossom / Grain / Bloom-Spike studs!
    -> Controlled dynamically in ground_prop.vert / ground_prop.frag via fruitMode:
       0 = Non-flora / Mushrooms (full UV visible, classic v_Tint multiply)
       1 = Hide u>=0.5 (Sprout / Growing / Leafy / Harvested / Dormant — bare green plant!)
       2 = Flowering   (u>=0.5 shrunk softly & tinted bright pastel blossom cream/pink/gold!)
       3 = Ripe        (u>=0.5 full plump size & tinted vivid species berry/fruit/grain color!)

100% standard Blockbench 5.0 .bbmodel JSON (group "prop_0") matching GroundPropSystem + BbModel loader!
"""
from pathlib import Path
import json
import math
import random
import struct
import uuid
import zlib


class Image:
    def __init__(self, w: int = 32, h: int = 32):
        self.w, self.h = w, h
        self.px = [[(0, 0, 0, 255)] * w for _ in range(h)]

    def put(self, x: int, y: int, rgb):
        if 0 <= x < self.w and 0 <= y < self.h:
            r, g, b = rgb[0], rgb[1], rgb[2]
            a = rgb[3] if len(rgb) > 3 else 255
            self.px[y][x] = (
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                max(0, min(255, int(a))),
            )

    def fill_rect(self, x0, y0, x1, y1, rgb, rng=None, j=10):
        for y in range(y0, y1):
            for x in range(x0, x1):
                d = rng.randint(-j, j) if rng else 0
                self.put(x, y, (rgb[0] + d, rgb[1] + d, rgb[2] + d))

    def save(self, path: Path):
        raw = b"".join(b"\x00" + bytes(v for p in row for v in p) for row in self.px)

        def chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png)


def make_cube(name, frm, to, uv_rect, rot=(0, 0, 0), origin=None, up_uv=None, down_uv=None):
    if origin is None:
        origin = [(frm[i] + to[i]) * 0.5 for i in range(3)]
    u_side = list(uv_rect)
    u_up = list(up_uv) if up_uv is not None else u_side
    u_dn = list(down_uv) if down_uv is not None else u_side
    return {
        "name": name,
        "uuid": str(uuid.uuid5(uuid.NAMESPACE_DNS, f"{name}:{frm}:{to}:{rot}")),
        "box_uv": False,
        "from": [round(float(v), 3) for v in frm],
        "to": [round(float(v), 3) for v in to],
        "origin": [round(float(v), 3) for v in origin],
        "rotation": [round(float(v), 2) for v in rot],
        "inflate": 0.0,
        "faces": {
            "north": {"uv": u_side, "texture": 0},
            "east":  {"uv": u_side, "texture": 0},
            "south": {"uv": u_side, "texture": 0},
            "west":  {"uv": u_side, "texture": 0},
            "up":    {"uv": u_up,   "texture": 0},
            "down":  {"uv": u_dn,   "texture": 0},
        },
    }


def write_bbmodel(path: Path, model_name: str, cubes: list, tex_w: int = 32, tex_h: int = 32):
    grp_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"{model_name}:prop_0"))
    doc = {
        "meta": {"format_version": "5.0", "model_format": "free", "box_uv": False},
        "name": model_name,
        "model_identifier": model_name,
        "resolution": {"width": tex_w, "height": tex_h},
        "elements": cubes,
        "groups": [{
            "name": "prop_0",
            "uuid": grp_uuid,
            "origin": [0, 0, 0],
            "rotation": [0, 0, 0],
            "visibility": True,
        }],
        "outliner": [{
            "name": "prop_0",
            "uuid": grp_uuid,
            "isOpen": True,
            "children": [c["uuid"] for c in cubes],
        }],
        "textures": [{
            "name": model_name,
            "id": "0",
            "width": tex_w,
            "height": tex_h,
            "uv_width": tex_w,
            "uv_height": tex_h,
            "visible": True,
        }],
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, indent=2), encoding="utf-8")


def fill_fruit_half(img: Image, rng: random.Random):
    """Right half [16..32, 0..32]: high-value pearlescent berry/blossom shading so shader tints vividly!"""
    for y in range(32):
        for x in range(16, 32):
            dx = ((x - 16) % 8) - 3.5
            dy = (y % 8) - 3.5
            d = math.hypot(dx, dy)
            v = 248 - int(d * 20) + rng.randint(-6, 6)
            img.put(x, y, (v, v, v))


# 1. BERRY BUSH: rich natural green foliage [0..16] + 12 volumetric 3D berry/blossom studs [16..32]
def build_berry_bush():
    rng = random.Random(501)
    img = Image(32, 32)
    # Left [0..16, 0..24]: rich dappled woodland foliage green (rendered untinted by berry hue!)
    for y in range(24):
        for x in range(16):
            l = 128 + rng.randint(-16, 20) + (16 if ((x + y) % 3 == 0) else 0)
            img.put(x, y, (l * 0.62, min(225, l * 1.12), l * 0.52))
    # Bottom-left [0..16, 24..32]: dark woody stem bark
    img.fill_rect(0, 24, 16, 32, (98, 74, 52), rng, 10)
    fill_fruit_half(img, rng)

    uv_leaf = [0.2, 0.2, 15.6, 23.6]
    uv_wood = [0.2, 24.2, 15.6, 31.8]
    uv_berry = [16.4, 0.4, 31.6, 31.6]
    cubes = [
        make_cube("stem", [-1.6, 0.0, -1.6], [1.6, 4.5, 1.6], uv_wood),
        make_cube("bush_core", [-5.8, 2.2, -5.8], [5.8, 10.6, 5.8], uv_leaf, rot=(0, 12, 0)),
        make_cube("bush_top",  [-4.4, 9.2, -4.4], [4.4, 13.8, 4.4], uv_leaf, rot=(4, -18, 3)),
        make_cube("bush_lobe1", [-7.2, 3.0, -2.5], [-2.0, 9.5, 4.2], uv_leaf, rot=(0, 22, -6)),
        make_cube("bush_lobe2", [2.2, 2.6, -4.0], [7.0, 9.0, 3.2], uv_leaf, rot=(0, -16, 5)),
        make_cube("bush_lobe3", [-3.5, 3.2, 2.4], [4.2, 9.8, 7.2], uv_leaf, rot=(6, 8, 0)),
    ]
    berry_spots = [
        (-5.9, 7.2, 1.5), (5.8, 6.8, -1.2), (1.2, 12.6, 3.4), (-2.6, 11.4, -3.2),
        (3.8, 8.2, 5.4), (-4.2, 5.4, -5.5), (6.4, 5.2, 1.8), (-6.8, 6.0, -0.6),
        (0.4, 13.7, -0.8), (-1.4, 7.5, 6.6), (3.4, 11.8, -2.6), (-3.8, 9.4, 3.8),
    ]
    for i, (bx, by, bz) in enumerate(berry_spots):
        cubes.append(make_cube(f"berry_{i}", [bx - 0.92, by - 0.92, bz - 0.92], [bx + 0.92, by + 0.92, bz + 0.92], uv_berry))
    return cubes, img


# 2. TALL CACTUS (Saguaro / Organ Pipe): fluted ribbed green skin [0..16] + 3 crown/arm blossoms [16..32]
def build_cactus_tall():
    rng = random.Random(502)
    img = Image(32, 32)
    for y in range(32):
        for x in range(16):
            rib = math.sin(x * math.pi * 0.65)
            base = 148 + int(rib * 26) + rng.randint(-8, 8)
            spine = (x % 4 == 0 and y % 5 == 2)
            if spine:
                img.put(x, y, (236, 230, 194))
            else:
                img.put(x, y, (base * 0.56, min(225, base * 1.04), base * 0.50))
    fill_fruit_half(img, rng)
    uv_body = [0.2, 0.2, 15.6, 31.8]
    uv_bloom = [16.4, 0.4, 31.6, 31.6]
    cubes = [
        make_cube("trunk_low", [-2.6, 0.0, -2.6], [2.6, 18.0, 2.6], uv_body),
        make_cube("trunk_top", [-2.2, 17.5, -2.2], [2.2, 34.0, 2.2], uv_body),
        make_cube("trunk_cap", [-1.6, 33.5, -1.6], [1.6, 35.5, 1.6], uv_body),
        make_cube("arm_r_out", [2.2, 14.0, -1.8], [7.8, 17.6, 1.8], uv_body, rot=(0, 0, 8)),
        make_cube("arm_r_up",  [5.4, 16.5, -1.8], [9.0, 29.0, 1.8], uv_body),
        make_cube("arm_l_out", [-7.6, 19.0, -1.7], [-2.2, 22.4, 1.7], uv_body, rot=(0, 0, -8)),
        make_cube("arm_l_up",  [-8.6, 21.4, -1.7], [-5.2, 31.5, 1.7], uv_body),
        # Seasonal desert blossoms / saguaro fruits on crown & arm tips (u >= 0.5!)
        make_cube("bloom_top", [-1.5, 35.2, -1.5], [1.5, 37.6, 1.5], uv_bloom, rot=(0, 25, 0)),
        make_cube("bloom_r",   [5.8, 28.8, -1.3],  [8.6, 31.2, 1.3], uv_bloom, rot=(0, 15, 0)),
        make_cube("bloom_l",   [-8.2, 31.2, -1.3], [-5.6, 33.5, 1.3], uv_bloom, rot=(0, -18, 0)),
    ]
    return cubes, img


# 3. BARREL / PRICKLY PEAR CACTUS: ribbed dome [0..16] + floral/prickly-pear fruit crown [16..32]
def build_cactus_barrel():
    rng = random.Random(503)
    img = Image(32, 32)
    for y in range(32):
        for x in range(16):
            rib = math.sin(x * math.pi * 0.65)
            base = 152 + int(rib * 28) + rng.randint(-8, 8)
            if x % 4 == 1 and y % 4 == 1:
                img.put(x, y, (246, 226, 140))
            else:
                img.put(x, y, (base * 0.60, min(228, base * 1.04), base * 0.48))
    fill_fruit_half(img, rng)
    uv_body = [0.2, 0.2, 15.6, 31.8]
    uv_crown = [16.4, 0.4, 31.6, 31.6]
    cubes = [
        make_cube("barrel_base", [-4.6, 0.0, -4.6], [4.6, 6.2, 4.6], uv_body, rot=(0, 15, 0)),
        make_cube("barrel_mid",  [-5.2, 2.0, -5.2], [5.2, 8.6, 5.2], uv_body, rot=(0, 45, 0)),
        make_cube("barrel_top",  [-3.8, 7.8, -3.8], [3.8, 10.4, 3.8], uv_body),
        make_cube("pup_side",    [3.8, 0.0, -2.2], [7.8, 5.4, 2.2], uv_body, rot=(0, 18, -10)),
        # Crown bloom & prickly-pear fruits (u >= 0.5!)
        make_cube("crown_bloom", [-2.2, 10.0, -2.2], [2.2, 12.2, 2.2], uv_crown, rot=(0, 25, 0)),
        make_cube("crown_bud1",  [1.4, 9.5, -1.6],   [3.4, 11.4, 0.4], uv_crown, rot=(10, 12, -12)),
        make_cube("crown_bud2",  [-3.2, 9.5, 0.4],   [-1.2, 11.4, 2.4], uv_crown, rot=(-10, -22, 12)),
    ]
    return cubes, img


# 4. BROAD-CAP MUSHROOM: uses classic full-tint mode (fruitMode=0), grows via pinhead -> mature scale
def build_mushroom_cap():
    rng = random.Random(504)
    img = Image(32, 32)
    for y in range(18):
        for x in range(32):
            v = 216 + rng.randint(-12, 14)
            spot = ((x % 9 in (2, 3)) and (y % 7 in (2, 3)))
            if spot:
                img.put(x, y, (252, 250, 244))
            else:
                img.put(x, y, (v, v, v))
    img.fill_rect(0, 18, 32, 32, (232, 224, 206), rng, 10)
    uv_cap = [0, 0, 32, 18]
    uv_stem = [0, 18, 32, 32]
    cubes = [
        make_cube("stem_main", [-1.4, 0.0, -1.4], [1.4, 6.2, 1.4], uv_stem),
        make_cube("cap_low",   [-4.4, 5.6, -4.4], [4.4, 7.6, 4.4], uv_cap),
        make_cube("cap_top",   [-3.2, 7.4, -3.2], [3.2, 9.2, 3.2], uv_cap),
        make_cube("stem_sub",  [3.0, 0.0, 1.4], [4.6, 3.8, 3.0], uv_stem, rot=(0, 15, -8)),
        make_cube("cap_sub",   [1.8, 3.4, 0.2], [5.8, 5.2, 4.2], uv_cap, rot=(0, 15, -8)),
    ]
    return cubes, img


# 5. CLUSTERED / FUNNEL MUSHROOMS: classic full-tint mode (fruitMode=0), scales pinhead -> full cluster
def build_mushroom_cluster():
    rng = random.Random(505)
    img = Image(32, 32)
    for y in range(20):
        for x in range(32):
            flute = 12 if (x % 3 == 0) else -6
            v = 228 + flute + rng.randint(-8, 8)
            img.put(x, y, (v, v, v))
    img.fill_rect(0, 20, 32, 32, (218, 214, 202), rng, 10)
    uv_cap = [0, 0, 32, 20]
    uv_stem = [0, 20, 32, 32]
    stems = [
        (0.0, 0.0, 6.8, 3.2, (4, 0, -5)),
        (-3.2, 1.8, 5.4, 2.5, (12, 20, 14)),
        (3.0, -2.0, 5.0, 2.4, (-10, -25, -12)),
        (-1.8, -3.2, 4.2, 2.0, (-14, 15, 8)),
        (2.4, 2.8, 3.8, 1.9, (10, -10, -14)),
    ]
    cubes = []
    for i, (sx, sz, h, r, rot) in enumerate(stems):
        cubes.append(make_cube(f"st_{i}", [sx - 0.8, 0.0, sz - 0.8], [sx + 0.8, h, sz + 0.8], uv_stem, rot=rot, origin=[sx, 0, sz]))
        cubes.append(make_cube(f"cp_{i}", [sx - r, h - 0.8, sz - r], [sx + r, h + 1.0, sz + r], uv_cap, rot=rot, origin=[sx, 0, sz]))
    return cubes, img


# 6. WOODY SHRUB: woody branches + natural sage/green foliage [0..16] + 8 3D blossoms/seed pods [16..32]
def build_woody_shrub():
    rng = random.Random(506)
    img = Image(32, 32)
    # Left top [0..16, 0..20]: natural olive-sage shrub foliage
    for y in range(20):
        for x in range(16):
            v = 136 + rng.randint(-18, 22)
            img.put(x, y, (v * 0.72, min(220, v * 1.06), v * 0.66))
    # Left bottom [0..16, 20..32]: gnarled woody bark
    img.fill_rect(0, 20, 16, 32, (112, 88, 66), rng, 12)
    fill_fruit_half(img, rng)

    uv_leaf = [0.2, 0.2, 15.6, 19.6]
    uv_wood = [0.2, 20.2, 15.6, 31.8]
    uv_bloom = [16.4, 0.4, 31.6, 31.6]
    cubes = [
        make_cube("trunk", [-1.2, 0.0, -1.2], [1.2, 4.8, 1.2], uv_wood),
        make_cube("b1", [-0.7, 2.4, -0.7], [0.7, 9.2, 0.7], uv_wood, rot=(22, 10, 26), origin=[0, 2.4, 0]),
        make_cube("b2", [-0.7, 2.4, -0.7], [0.7, 8.8, 0.7], uv_wood, rot=(-24, -15, -22), origin=[0, 2.4, 0]),
        make_cube("b3", [-0.7, 2.8, -0.7], [0.7, 8.4, 0.7], uv_wood, rot=(18, 40, -28), origin=[0, 2.8, 0]),
        make_cube("fol_1", [-6.2, 5.2, -3.5], [-0.4, 10.6, 3.8], uv_leaf, rot=(8, 16, 12)),
        make_cube("fol_2", [0.8, 5.0, -4.8],  [6.4, 10.2, 2.2],  uv_leaf, rot=(-6, -20, -10)),
        make_cube("fol_3", [-3.2, 6.8, -2.0], [3.6, 12.2, 5.2],  uv_leaf, rot=(10, 5, 0)),
        make_cube("fol_4", [-4.6, 3.2, 1.2],  [2.2, 8.0, 6.4],   uv_leaf, rot=(-5, 32, 6)),
    ]
    bloom_spots = [
        (-4.8, 10.2, 0.8), (4.5, 9.8, -2.0), (0.6, 12.3, 1.8), (-2.2, 11.8, -0.6),
        (2.4, 9.0, 4.2), (-3.8, 7.6, 5.2), (5.4, 7.4, 0.6), (-5.6, 7.2, -2.2),
    ]
    for i, (bx, by, bz) in enumerate(bloom_spots):
        cubes.append(make_cube(f"bloom_{i}", [bx - 0.95, by - 0.95, bz - 0.95], [bx + 0.95, by + 0.95, bz + 0.95], uv_bloom, rot=(10, i * 35, 8)))
    return cubes, img


# 7. AGAVE / ALOE / YUCCA / BROMELIAD / SILVERSWORD: succulent blades [0..16] + central bloom spike [16..32]
def build_agave_rosette():
    rng = random.Random(507)
    img = Image(32, 32)
    for y in range(32):
        for x in range(16):
            t = y / 31.0
            v = 148 + int(28 * (1.0 - t)) + rng.randint(-8, 8)
            edge = (x <= 1 or x >= 14)
            if edge:
                img.put(x, y, (216, 226, 212))
            else:
                img.put(x, y, (v * 0.72, min(226, v * 1.04), v * 0.88))
    fill_fruit_half(img, rng)
    uv_blade = [0.2, 0.2, 15.6, 31.8]
    uv_spike = [16.4, 0.4, 31.6, 31.6]
    cubes = []
    for i in range(7):
        yaw = i * (360.0 / 7.0)
        cubes.append(make_cube(
            f"blade_out_{i}", [-1.3, 0.0, -0.5], [1.3, 10.8, 0.5], uv_blade,
            rot=(56.0, yaw, 0.0), origin=[0.0, 0.5, 0.0]))
    for i in range(5):
        yaw = i * (360.0 / 5.0) + 28.0
        cubes.append(make_cube(
            f"blade_in_{i}", [-1.0, 0.5, -0.45], [1.0, 12.2, 0.45], uv_blade,
            rot=(26.0, yaw, 0.0), origin=[0.0, 0.8, 0.0]))
    cubes.append(make_cube("spear_core", [-0.8, 0.5, -0.8], [0.8, 13.0, 0.8], uv_blade))
    # Central bloom spike emerges ONLY in Flowering / Ripe stages (u >= 0.5!)
    cubes.append(make_cube("bloom_stalk", [-0.55, 11.0, -0.55], [0.55, 19.5, 0.55], uv_spike))
    cubes.append(make_cube("bloom_head",  [-1.55, 18.2, -1.55], [1.55, 22.0, 1.55], uv_spike, rot=(0, 30, 0)))
    cubes.append(make_cube("bloom_mid",   [-1.25, 15.2, -1.25], [1.25, 17.8, 1.25], uv_spike, rot=(0, -20, 0)))
    return cubes, img


# 8. FORAGEABLE WILD CROP SHEAF: green stems [0..16] + ripe seed/grain/flower heads [16..32]
def build_wild_crop():
    rng = random.Random(508)
    img = Image(32, 32)
    for y in range(32):
        for x in range(16):
            v = 144 + rng.randint(-14, 16)
            img.put(x, y, (v * 0.68, min(228, v * 1.08), v * 0.54))
    fill_fruit_half(img, rng)
    uv_stem = [0.2, 0.2, 15.6, 31.8]
    uv_head = [16.4, 0.4, 31.6, 31.6]
    stalks = [
        (-2.8, -2.2, 14.0, (10, 15, 12)),
        ( 2.6, -2.4, 15.2, (-12, -20, -10)),
        (-2.4,  2.8, 13.6, (-8, 25, 14)),
        ( 2.8,  2.4, 14.8, (12, -15, -12)),
        ( 0.0,  0.0, 16.5, (4, 0, -4)),
        ( 0.4, -3.4, 12.8, (-14, 5, 6)),
    ]
    cubes = []
    for i, (sx, sz, h, rot) in enumerate(stalks):
        cubes.append(make_cube(f"stalk_{i}", [sx - 0.65, 0.0, sz - 0.65], [sx + 0.65, h - 2.6, sz + 0.65], uv_stem, rot=rot, origin=[sx, 0, sz]))
        cubes.append(make_cube(f"head_{i}",  [sx - 1.40, h - 3.4, sz - 1.40], [sx + 1.40, h + 0.2, sz + 1.40], uv_head, rot=rot, origin=[sx, 0, sz]))
    return cubes, img


def main():
    root = Path(__file__).resolve().parent.parent
    out_dirs = [root / "assets" / "models" / "props"]
    for extra in ("build/debug/assets/models/props", "build/release/assets/models/props"):
        p = root / extra
        if p.exists():
            out_dirs.append(p)

    builders = {
        "flora_berry_bush":       build_berry_bush,
        "flora_cactus_tall":      build_cactus_tall,
        "flora_cactus_barrel":    build_cactus_barrel,
        "flora_mushroom_cap":     build_mushroom_cap,
        "flora_mushroom_cluster": build_mushroom_cluster,
        "flora_woody_shrub":      build_woody_shrub,
        "flora_agave_rosette":    build_agave_rosette,
        "flora_wild_crop":        build_wild_crop,
    }
    for name, fn in builders.items():
        cubes, img = fn()
        for d in out_dirs:
            write_bbmodel(d / f"{name}.bbmodel", name, cubes, 32, 32)
            img.save(d / f"{name}.png")
    print(f"Generated {len(builders)} UV-split sculpted 3D flora .bbmodel + .png archetypes into {len(out_dirs)} dirs.")


if __name__ == "__main__":
    main()
