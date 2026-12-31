"""Generate 6 sculpted 3D Low-Poly Blockbench (.bbmodel) + 32x32 pixel-art PNG reef models:
  1. reef_brain_coral  : Sculpted hemispherical Brain Coral dome with labyrinthine ridge texture
  2. reef_table_coral  : Pedestal + 3 tiered overlapping Table Coral shelves with pale growing rims
  3. reef_tube_sponge  : Cluster of 5 angled hollow-topped Tube Sponges with porous golden-amber skin
  4. reef_giant_clam   : Sculpted fluted bivalve Giant Reef Clam with cobalt-blue/emerald mantle
  5. reef_sea_urchin   : Spiky purple-black Sea Urchin test with radiating angled spines
  6. reef_starfish     : Flat 5-armed Reef Starfish with nodular vermilion-orange texture

100% standard Blockbench 5.0 .bbmodel JSON (group "prop_0") + dependency-free PNG writer.
"""
from pathlib import Path
import json
import math
import random
import struct
import uuid
import zlib


class Image:
    def __init__(self, w: int, h: int):
        self.w = w
        self.h = h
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

    def save(self, path: Path):
        raw = b"".join(b"\x00" + bytes(v for p in row for v in p) for row in self.px)

        def chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png)


def make_cube(name, frm, to, uv_rect, rot=(0, 0, 0), origin=None, up_uv=None, down_uv=None):
    """Build one Blockbench cube element; uv_rect = [u0, v0, u1, v1] in 32x32 px."""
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
        "groups": [
            {
                "name": "prop_0",
                "uuid": grp_uuid,
                "origin": [0, 0, 0],
                "rotation": [0, 0, 0],
                "visibility": True,
            }
        ],
        "outliner": [
            {
                "name": "prop_0",
                "uuid": grp_uuid,
                "isOpen": True,
                "children": [c["uuid"] for c in cubes],
            }
        ],
        "textures": [
            {
                "name": model_name,
                "id": "0",
                "width": tex_w,
                "height": tex_h,
                "uv_width": tex_w,
                "uv_height": tex_h,
                "visible": True,
            }
        ],
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, indent=2), encoding="utf-8")


# =============================================================================
# 1. BRAIN CORAL DOME (olive-chartreuse & cream labyrinth grooves)
# =============================================================================
def build_brain_coral():
    rng = random.Random(401)
    img = Image(32, 32)
    for y in range(32):
        for x in range(32):
            # Labyrinthine sinusoidal ridge/valley brain pattern!
            w = math.sin(x * 0.78 + math.sin(y * 0.55) * 2.1) + math.cos(y * 0.72 + math.sin(x * 0.48) * 1.9)
            j = rng.randint(-9, 9)
            if w > 0.35:
                # Raised cream-lime ridge
                img.put(x, y, (192 + j, 198 + j, 118 + j))
            elif w > -0.35:
                # Olive slope
                img.put(x, y, (132 + j, 148 + j, 76 + j))
            else:
                # Deep shadowy groove
                img.put(x, y, (68 + j, 82 + j, 46 + j))

    # Sculpted 4-layer organic domed mound + 2 smaller side lobes (~0.75m wide, 0.52m tall)
    cubes = [
        make_cube("dome_base", [-6.0, 0.0, -5.8], [6.0, 3.2, 5.8], [0, 0, 32, 32], rot=(0, 8, 0)),
        make_cube("dome_mid",  [-5.2, 2.6, -5.0], [5.2, 5.8, 5.0], [2, 2, 30, 30], rot=(0, -6, 0)),
        make_cube("dome_top",  [-3.6, 5.2, -3.5], [3.6, 7.6, 3.5], [4, 4, 28, 28], rot=(0, 12, 0)),
        make_cube("dome_cap",  [-2.0, 7.1, -2.0], [2.0, 8.4, 2.0], [6, 6, 26, 26], rot=(0, 0, 0)),
        make_cube("lobe_a",    [3.2, 0.0, 2.4],   [7.4, 4.2, 6.4], [0, 0, 24, 24], rot=(6, 18, -8)),
        make_cube("lobe_b",    [-7.2, 0.0, -4.6], [-3.4, 3.6, -0.8], [8, 8, 32, 32], rot=(-5, -14, 7)),
    ]
    return cubes, img


# =============================================================================
# 2. TABLE CORAL SHELF (calcified pedestal + 3 stepped lavender/coral-pink plates)
# =============================================================================
def build_table_coral():
    rng = random.Random(402)
    img = Image(32, 32)
    # Left half (0..15): calcified tan-grey coral stalk; Right half (16..31): porous pink-violet plate top & pale rim
    for y in range(32):
        for x in range(16):
            j = rng.randint(-10, 10)
            img.put(x, y, (148 + j, 134 + j, 126 + j))
    for y in range(32):
        for x in range(16, 32):
            dx = (x - 23.5) / 7.5
            dy = (y - 15.5) / 15.5
            r = math.hypot(dx, dy)
            j = rng.randint(-12, 12)
            pitted = ((x * 5 + y * 7) % 7 == 0)
            if r > 0.84:
                # Pale creamy-pink growing outer edge
                img.put(x, y, (238 + j, 192 + j, 214 + j))
            elif pitted:
                img.put(x, y, (148 + j, 74 + j, 126 + j))
            else:
                img.put(x, y, (198 + j, 106 + j, 166 + j))

    stalk_uv = [0, 0, 15, 31]
    plate_top = [16, 0, 31, 31]
    plate_side = [16, 0, 31, 6]
    cubes = [
        # Calcified stony pedestal base
        make_cube("pedestal_0", [-2.4, 0.0, -2.4], [2.4, 4.5, 2.4], stalk_uv, rot=(0, 10, 0)),
        make_cube("pedestal_1", [-1.6, 4.0, -1.6], [1.6, 8.2, 1.6], stalk_uv, rot=(4, -8, 3)),
        # Large lower table shelf (~1.15m across!)
        make_cube("shelf_0a",   [-9.2, 4.2, -7.8], [8.8, 5.8, 8.2], plate_side, up_uv=plate_top, down_uv=stalk_uv, rot=(3, 12, -2)),
        make_cube("shelf_0b",   [-7.6, 4.3, -9.4], [7.8, 5.7, 9.0], plate_side, up_uv=plate_top, down_uv=stalk_uv, rot=(-2, -14, 3)),
        # Offset mid shelf
        make_cube("shelf_1a",   [-5.8, 7.6, -6.4], [7.4, 9.1, 6.0], plate_side, up_uv=plate_top, down_uv=stalk_uv, rot=(-4, 22, 4)),
        make_cube("shelf_1b",   [-4.4, 7.7, -7.6], [6.2, 9.0, 7.2], plate_side, up_uv=plate_top, down_uv=stalk_uv, rot=(2, -18, -3)),
        # Small upper crown shelf
        make_cube("shelf_2",    [-4.2, 10.2, -3.8], [4.6, 11.4, 4.2], plate_side, up_uv=plate_top, down_uv=stalk_uv, rot=(5, 6, -5)),
    ]
    return cubes, img


# =============================================================================
# 3. CLUSTERED TUBE SPONGE (5 angled hollow-topped golden-saffron organ tubes!)
# =============================================================================
def build_tube_sponge():
    rng = random.Random(403)
    img = Image(32, 32)
    # Left (0..23): porous golden-saffron outer sponge skin; Right (24..31): dark hollow interior cavity
    for y in range(32):
        for x in range(24):
            t = 1.0 - (y / 31.0)
            pore = ((x * 7 + y * 13) % 11 == 0)
            j = rng.randint(-10, 10)
            if pore:
                img.put(x, y, (148 + j, 96 + j, 26 + j))
            else:
                img.put(x, y, (206 + int(34 * t) + j, 152 + int(40 * t) + j, 42 + int(22 * t) + j))
    for y in range(32):
        for x in range(24, 32):
            j = rng.randint(-6, 6)
            img.put(x, y, (64 + j, 42 + j, 18 + j))

    skin_uv = [0, 0, 23, 31]
    rim_uv = [0, 0, 23, 6]
    cavity_uv = [24, 0, 31, 31]
    cubes = []
    # Base rock/holdfast pad
    cubes.append(make_cube("holdfast", [-4.6, 0.0, -4.4], [4.6, 1.8, 4.4], skin_uv))

    # Build 5 angled hollow-rimmed tubes (4 outer walls + recessed dark interior floor!)
    tubes = [
        ("t0",  0.0,  0.0, 2.3, 13.5, ( 4,  0, -5)),
        ("t1",  3.4,  1.2, 1.9, 10.2, (-8, 12, -14)),
        ("t2", -3.2,  1.8, 2.0, 11.4, ( 9, -8, 13)),
        ("t3", -1.4, -3.2, 1.7,  8.6, (-12, 5, 7)),
        ("t4",  2.6, -2.8, 1.5,  7.2, (-10, -10, -11)),
    ]
    for name, cx, cz, rad, h, rot in tubes:
        w = 0.65
        org = (cx, 1.0, cz)
        cubes.append(make_cube(f"{name}_n", [cx - rad, 0.6, cz - rad], [cx + rad, h, cz - rad + w], skin_uv, rot=rot, origin=org, up_uv=rim_uv))
        cubes.append(make_cube(f"{name}_s", [cx - rad, 0.6, cz + rad - w], [cx + rad, h, cz + rad], skin_uv, rot=rot, origin=org, up_uv=rim_uv))
        cubes.append(make_cube(f"{name}_w", [cx - rad, 0.6, cz - rad + w], [cx - rad + w, h, cz + rad - w], skin_uv, rot=rot, origin=org, up_uv=rim_uv))
        cubes.append(make_cube(f"{name}_e", [cx + rad - w, 0.6, cz - rad + w], [cx + rad, h, cz + rad - w], skin_uv, rot=rot, origin=org, up_uv=rim_uv))
        # Dark recessed throat inside the tube
        cubes.append(make_cube(f"{name}_in", [cx - rad + w, 0.8, cz - rad + w], [cx + rad - w, h - 2.2, cz + rad - w], cavity_uv, rot=rot, origin=org))
    return cubes, img


# =============================================================================
# 4. GIANT REEF CLAM (fluted calcified bivalve shells + cobalt-blue/emerald mantle!)
# =============================================================================
def build_giant_clam():
    rng = random.Random(404)
    img = Image(32, 32)
    # Left (0..15): fluted cream-grey calcareous shell ribs; Right (16..31): iridescent cobalt/emerald mantle!
    for y in range(32):
        for x in range(16):
            rib = math.sin(x * 1.15)
            j = rng.randint(-8, 8)
            base = 178 + int(28 * rib)
            img.put(x, y, (base + j, base - 4 + j, base - 16 + j))
    for y in range(32):
        for x in range(16, 32):
            wave = math.sin((x - 16) * 0.65 + y * 0.45)
            spot = ((x * 3 + y * 5) % 9 == 0)
            j = rng.randint(-10, 10)
            if spot:
                # Glowing turquoise-emerald mantle eye spots
                img.put(x, y, (68 + j, 224 + j, 206 + j))
            elif wave > 0.15:
                img.put(x, y, (42 + j, 104 + j, 212 + j))
            else:
                img.put(x, y, (28 + j, 54 + j, 142 + j))

    shell_uv = [0, 0, 15, 31]
    mantle_uv = [16, 0, 31, 31]
    cubes = [
        # Hinge keel resting on seabed
        make_cube("hinge",    [-5.8, 0.0, -2.0], [5.8, 2.0, 2.0], shell_uv),
        # Left & right fluted shell valves angled open at +-34 deg
        make_cube("valve_l0", [-6.2, 1.2, -3.4], [6.2, 7.0, -1.6], shell_uv, rot=(-32, 0, 0), origin=(0, 1.4, -1.8)),
        make_cube("valve_r0", [-6.2, 1.2,  1.6], [6.2, 7.0,  3.4], shell_uv, rot=( 32, 0, 0), origin=(0, 1.4,  1.8)),
        # Scalloped fluted ridges along each outer shell
        make_cube("flute_l1", [-4.6, 2.4, -4.0], [-2.2, 6.8, -2.8], shell_uv, rot=(-32, 0, 0), origin=(0, 1.4, -1.8)),
        make_cube("flute_l2", [ 2.2, 2.4, -4.0], [ 4.6, 6.8, -2.8], shell_uv, rot=(-32, 0, 0), origin=(0, 1.4, -1.8)),
        make_cube("flute_r1", [-4.6, 2.4,  2.8], [-2.2, 6.8,  4.0], shell_uv, rot=( 32, 0, 0), origin=(0, 1.4,  1.8)),
        make_cube("flute_r2", [ 2.2, 2.4,  2.8], [ 4.6, 6.8,  4.0], shell_uv, rot=( 32, 0, 0), origin=(0, 1.4,  1.8)),
        # Vibrant iridescent cobalt/emerald fleshy mantle tucked inside & peeking over rim!
        make_cube("mantle_c", [-5.4, 2.0, -2.2], [5.4, 5.2,  2.2], mantle_uv),
        make_cube("mantle_l", [-5.2, 4.6, -3.4], [5.2, 6.2, -1.6], mantle_uv, rot=(-16, 0, 0), origin=(0, 5.0, -2.0)),
        make_cube("mantle_r", [-5.2, 4.6,  1.6], [5.2, 6.2,  3.4], mantle_uv, rot=( 16, 0, 0), origin=(0, 5.0,  2.0)),
    ]
    return cubes, img


# =============================================================================
# 5. SEA URCHIN (spiky plum-obsidian dome with radiating needle spines!)
# =============================================================================
def build_sea_urchin():
    rng = random.Random(405)
    img = Image(32, 32)
    for y in range(32):
        for x in range(32):
            j = rng.randint(-8, 8)
            if x < 16:
                # Deep plum-violet central urchin test
                img.put(x, y, (68 + j, 34 + j, 78 + j))
            else:
                # Dark obsidian spines with pale violet-maroon tips
                t = 1.0 - (y / 31.0)
                img.put(x, y, (46 + int(78 * t) + j, 26 + int(32 * t) + j, 62 + int(74 * t) + j))

    body_uv = [0, 0, 15, 31]
    spine_uv = [16, 0, 31, 31]
    cubes = [
        make_cube("test_core", [-2.4, 0.0, -2.4], [2.4, 2.8, 2.4], body_uv),
        make_cube("test_top",  [-1.7, 2.4, -1.7], [1.7, 3.6, 1.7], body_uv),
    ]
    # 9 radiating angled spine needles bursting out of the test!
    spines = [
        ("sp_top",  (0, 0, 0),    ( 0,   0,   0), 6.2),
        ("sp_n",    (0, 1.8, 0),  (-46,  0,   0), 5.6),
        ("sp_s",    (0, 1.8, 0),  ( 46,  0,   0), 5.6),
        ("sp_e",    (0, 1.8, 0),  (  0,  0, -46), 5.6),
        ("sp_w",    (0, 1.8, 0),  (  0,  0,  46), 5.6),
        ("sp_ne",   (0, 1.8, 0),  (-38, 45,   0), 5.2),
        ("sp_nw",   (0, 1.8, 0),  (-38,-45,   0), 5.2),
        ("sp_se",   (0, 1.8, 0),  ( 38, 45,   0), 5.2),
        ("sp_sw",   (0, 1.8, 0),  ( 38,-45,   0), 5.2),
    ]
    for name, org, rot, length in spines:
        cubes.append(make_cube(name, [-0.32, 1.2, -0.32], [0.32, 1.2 + length, 0.32], spine_uv, rot=rot, origin=(0, 1.5, 0)))
    return cubes, img


# =============================================================================
# 6. REEF STARFISH (flat 5-armed vermilion-orange starfish with cream nodules!)
# =============================================================================
def build_starfish():
    rng = random.Random(406)
    img = Image(32, 32)
    for y in range(32):
        for x in range(32):
            j = rng.randint(-10, 10)
            nodule = ((x * 5 + y * 7) % 13 == 0)
            if nodule:
                img.put(x, y, (248 + j, 206 + j, 148 + j))
            else:
                img.put(x, y, (218 + j, 82 + j, 46 + j))

    uv = [0, 0, 31, 31]
    cubes = [
        make_cube("center_disc", [-1.6, 0.0, -1.6], [1.6, 1.1, 1.6], uv),
    ]
    # 5 tapered organic arms radiating every 72 degrees!
    for i in range(5):
        ang = i * 72.0
        cubes.append(make_cube(f"arm_{i}_base", [-0.95, 0.0, 0.8], [0.95, 0.95, 3.6], uv, rot=(0, ang, 0), origin=(0, 0.5, 0)))
        cubes.append(make_cube(f"arm_{i}_tip",  [-0.55, 0.0, 3.2], [0.55, 0.70, 5.6], uv, rot=(0, ang, 0), origin=(0, 0.5, 0)))
    return cubes, img


def main():
    root = Path(__file__).resolve().parent.parent
    out_dirs = [root / "assets" / "models" / "props"]
    for extra in ("build/debug/assets/models/props", "build/release/assets/models/props"):
        p = root / extra
        if p.exists():
            out_dirs.append(p)

    models = {
        "reef_brain_coral": build_brain_coral(),
        "reef_table_coral": build_table_coral(),
        "reef_tube_sponge": build_tube_sponge(),
        "reef_giant_clam":  build_giant_clam(),
        "reef_sea_urchin":  build_sea_urchin(),
        "reef_starfish":    build_starfish(),
    }

    for d in out_dirs:
        for name, (cubes, img) in models.items():
            write_bbmodel(d / f"{name}.bbmodel", name, cubes)
            img.save(d / f"{name}.png")
    print(f"Wrote {len(models)} 3D reef .bbmodel + .png pairs to {len(out_dirs)} dirs.")


if __name__ == "__main__":
    main()
