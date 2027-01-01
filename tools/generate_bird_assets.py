"""Generates 6 low-poly Blockbench 5.0 (.bbmodel) bird archetypes and 12 species 32x32 pixel-art PNG textures."""
import base64
import json
import os
import shutil
import struct
import uuid
import zlib

OUT_DIR = os.path.join("assets", "models", "birds")
os.makedirs(OUT_DIR, exist_ok=True)


def write_png_rgba(path, width, height, pixels):
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for r, g, b, a in pixels[y]:
            raw.extend((
                max(0, min(255, int(r))),
                max(0, min(255, int(g))),
                max(0, min(255, int(b))),
                max(0, min(255, int(a))),
            ))

    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )
    with open(path, "wb") as f:
        f.write(png)
    return png


def lerp_col(a, b, t):
    t = max(0.0, min(1.0, t))
    return (
        int(a[0] + (b[0] - a[0]) * t),
        int(a[1] + (b[1] - a[1]) * t),
        int(a[2] + (b[2] - a[2]) * t),
        255,
    )


def shade(c, f):
    return (
        max(0, min(255, int(c[0] * f))),
        max(0, min(255, int(c[1] * f))),
        max(0, min(255, int(c[2] * f))),
        255,
    )


def det_hash(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 2147483647) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFF) / 255.0


def build_bird_texture(spec):
    """32x32 semantic bird atlas:
    [0..15,  0..15] Head side & face (single clean eye at x=3..4, y=5..6; owl front face at [8..15, 0..7])
    [16..31, 0..7]  Dorsal back plumage
    [16..31, 8..15] Breast / Chest / Belly plumage
    [0..15,  16..31] Wings & primary flight feathers
    [16..31, 16..23] Tail feathers
    [16..23, 24..31] Beak / Bill
    [24..31, 24..31] Legs / Talons
    """
    w, h = 32, 32
    px = [[(0, 0, 0, 255) for _ in range(w)] for _ in range(h)]
    seed = spec["seed"]
    head = spec["head"]
    back = spec["back"]
    breast = spec["breast"]
    wing = spec["wing"]
    wing_tip = spec["wing_tip"]
    tail = spec["tail"]
    beak = spec["beak"]
    leg = spec["leg"]
    accent = spec.get("accent", breast)
    eye_col = spec.get("eye", (22, 22, 26))
    eye_ring = spec.get("eye_ring", (225, 225, 225))
    pat = spec["pattern"]

    # 1) Head & Face [0..15, 0..15]
    for y in range(16):
        for x in range(16):
            n = (det_hash(x, y, seed + 1) - 0.5) * 0.12
            c = shade(head, 1.0 + n)
            if pat == "blue_jay" and y >= 8:
                c = shade((236, 238, 242), 1.0 + n * 0.6)
                if y == 11 or x == 6:
                    c = (24, 26, 32, 255)
            elif pat == "cardinal" and x <= 4 and 4 <= y <= 11:
                c = (22, 22, 24, 255)
            elif pat == "kingfisher" and y >= 10 and x >= 5:
                c = (242, 240, 234, 255)
            elif pat == "golden_eagle" and y <= 5 and x >= 6:
                c = shade(accent, 1.0 + n)
            elif pat == "sparrow" and y in (4, 9):
                c = shade(accent, 1.0 + n)
            elif pat == "owl":
                # Mottled face + pale facial disk on [8..15, 0..15] (front face!)
                if x >= 8:
                    dx = x - 11.5
                    dy = y - 6.5
                    if dx * dx + dy * dy < 12.0:
                        c = shade((196, 182, 158), 1.0 + n)
                    if det_hash(x, y, seed + 17) > 0.72:
                        c = shade(back, 0.75)
                elif det_hash(x, y, seed + 19) > 0.68:
                    c = shade(back, 0.72)
            px[y][x] = c

    if pat == "owl":
        # Forward-facing glowing amber owl eyes on front face [8..15, 0..15]!
        for ex in (9, 13):
            px[5][ex] = (255, 206, 48, 255)
            px[6][ex] = (250, 184, 34, 255)
            px[5][ex + 1] = (20, 18, 18, 255)
            px[6][ex + 1] = (245, 192, 40, 255)
        # Subtle dark eye dot on side
        px[5][3] = (245, 192, 40, 255)
        px[5][4] = (20, 18, 18, 255)
    else:
        # Crisp single 2x2 side eye near front of head (x=3..4, y=5..6)
        px[5][3] = (eye_ring[0], eye_ring[1], eye_ring[2], 255)
        px[6][3] = (eye_col[0], eye_col[1], eye_col[2], 255)
        px[5][4] = (eye_col[0], eye_col[1], eye_col[2], 255)
        px[6][4] = (14, 16, 20, 255)

    # 2) Dorsal Back [16..31, 0..7]
    for y in range(8):
        for x in range(16, 32):
            n = (det_hash(x, y, seed + 31) - 0.5) * 0.14
            c = shade(back, 1.0 + n)
            if pat in ("sparrow", "hawk", "owl") and ((x + y) % 3 == 0):
                c = shade(back, 0.78)
            elif pat == "mallard" and x <= 19:
                c = (240, 242, 244, 255)  # iconic white neck ring!
            px[y][x] = c

    # 3) Breast / Belly [16..31, 8..15]
    for y in range(8, 16):
        for x in range(16, 32):
            n = (det_hash(x, y, seed + 43) - 0.5) * 0.12
            c = shade(breast, 1.0 + n)
            if pat == "robin" and x >= 27:
                c = shade((234, 230, 222), 1.0 + n)
            elif pat == "mallard" and x >= 24:
                c = shade((196, 198, 202), 1.0 + n)
            elif pat in ("hawk", "owl") and (y % 2 == 0) and (x % 3 == 0):
                c = shade(back, 0.85)
            px[y][x] = c

    # 4) Wings & Primary Feathers [0..15, 16..31] (u=0 shoulder -> u=15 wingtip!)
    for y in range(16, 32):
        for x in range(16):
            ut = x / 15.0
            feather = 0.90 if (y % 2 == 0) else 1.06
            c = lerp_col(wing, wing_tip, max(0.0, (ut - 0.50) / 0.50))
            if pat == "blue_jay" and x in (6, 7):
                c = (242, 244, 248, 255)
            elif pat == "blue_jay" and x in (5, 8, 11):
                c = (26, 28, 36, 255)
            elif pat == "mallard" and 5 <= x <= 9 and 21 <= y <= 26:
                c = (36, 98, 196, 255)  # iridescent blue speculum patch!
            elif pat == "albatross" and x <= 5:
                c = shade((242, 244, 246), feather)
            elif pat in ("owl", "hawk", "sparrow") and (x % 3 == 0):
                c = shade(c, 0.78)
            px[y][x] = shade(c, feather)

    # 5) Tail Feathers [16..31, 16..23]
    for y in range(16, 24):
        for x in range(16, 32):
            ray = 0.90 if (x % 2 == 0) else 1.06
            c = tail + (255,)
            if pat == "seagull" and y >= 21:
                c = (36, 40, 48, 255)
            elif pat == "blue_jay" and (y % 3 == 0):
                c = (28, 34, 46, 255)
            px[y][x] = shade(c, ray)

    # 6) Beak [16..23, 24..31] & Legs [24..31, 24..31]
    for y in range(24, 32):
        for x in range(16, 24):
            n = (det_hash(x, y, seed + 71) - 0.5) * 0.08
            px[y][x] = shade(beak, 1.0 + n)
        for x in range(24, 32):
            n = (det_hash(x, y, seed + 79) - 0.5) * 0.08
            px[y][x] = shade(leg, 1.0 + n)

    return px


def make_cube(name, frm, to, rot=(0, 0, 0), origin=(0, 0, 0), uv_region="body", is_owl_head=False):
    if uv_region == "head":
        # Bird faces +Z (south). East (+X) TL is z1(front) -> TR is z0(back): u=0..7 front->back!
        front_uv = [8, 0, 15, 15] if is_owl_head else [0, 0, 2, 14]
        faces = {
            "east":  {"uv": [0, 0, 7, 15], "texture": 0},
            "west":  {"uv": [7, 0, 0, 15], "texture": 0},
            "south": {"uv": front_uv, "texture": 0},
            "north": {"uv": [6, 0, 7, 15], "texture": 0},
            "up":    {"uv": [1, 0, 6, 3], "texture": 0},
            "down":  {"uv": [1, 12, 6, 15], "texture": 0},
        }
    elif uv_region == "head_plain":
        # Clean eye-free head plumage (used on neck, crest, and owl ear tufts so eyes NEVER duplicate!)
        faces = {k: {"uv": [0, 0, 2, 3], "texture": 0} for k in ("up", "down", "north", "south", "east", "west")}
    elif uv_region == "body":
        faces = {
            "up":    {"uv": [16, 0, 31, 7], "texture": 0},
            "down":  {"uv": [16, 8, 31, 15], "texture": 0},
            "south": {"uv": [16, 8, 24, 15], "texture": 0},  # chest front
            "north": {"uv": [26, 2, 31, 10], "texture": 0},
            "east":  {"uv": [16, 2, 31, 14], "texture": 0},
            "west":  {"uv": [31, 2, 16, 14], "texture": 0},
        }
    elif uv_region == "wing_l":
        # +X wing: u=0 (inner shoulder) -> u=15 (wingtip)
        faces = {
            "up":    {"uv": [0, 16, 15, 31], "texture": 0},
            "down":  {"uv": [0, 16, 15, 31], "texture": 0},
            "south": {"uv": [0, 16, 15, 20], "texture": 0},
            "north": {"uv": [0, 26, 15, 31], "texture": 0},
            "east":  {"uv": [12, 16, 15, 31], "texture": 0},
            "west":  {"uv": [0, 16, 3, 31], "texture": 0},
        }
    elif uv_region == "wing_r":
        faces = {
            "up":    {"uv": [15, 16, 0, 31], "texture": 0},
            "down":  {"uv": [15, 16, 0, 31], "texture": 0},
            "south": {"uv": [15, 16, 0, 20], "texture": 0},
            "north": {"uv": [15, 26, 0, 31], "texture": 0},
            "east":  {"uv": [0, 16, 3, 31], "texture": 0},
            "west":  {"uv": [12, 16, 15, 31], "texture": 0},
        }
    elif uv_region == "tail":
        faces = {k: {"uv": [16, 16, 31, 23], "texture": 0} for k in ("up", "down", "north", "south", "east", "west")}
    elif uv_region == "beak":
        faces = {k: {"uv": [16, 24, 23, 31], "texture": 0} for k in ("up", "down", "north", "south", "east", "west")}
    elif uv_region == "leg":
        faces = {k: {"uv": [24, 24, 31, 31], "texture": 0} for k in ("up", "down", "north", "south", "east", "west")}
    else:
        faces = {k: {"uv": [16, 0, 24, 7], "texture": 0} for k in ("up", "down", "north", "south", "east", "west")}

    el_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-bird-{name}-{frm}-{to}"))
    return {
        "name": name,
        "box_uv": False,
        "render_order": "default",
        "locked": False,
        "export": True,
        "from": list(frm),
        "to": list(to),
        "autouv": 0,
        "color": 0,
        "inflate": 0.0,
        "rotation": list(rot),
        "origin": list(origin),
        "faces": faces,
        "type": "cube",
        "uuid": el_uuid,
    }


def write_bbmodel(model_name, cubes, preview_png_bytes, preview_png_name):
    group_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-bird-group-{model_name}"))
    b64 = base64.b64encode(preview_png_bytes).decode("ascii")
    bb = {
        "meta": {
            "format_version": "5.0",
            "model_format": "free",
            "box_uv": False,
        },
        "name": model_name,
        "model_identifier": model_name,
        "visible_box": [1, 1, 0],
        "resolution": {"width": 32, "height": 32},
        "elements": cubes,
        "groups": [
            {
                "name": "root",
                "origin": [0, 0, 0],
                "rotation": [0, 0, 0],
                "color": 0,
                "uuid": group_uuid,
                "export": True,
                "visibility": True,
            }
        ],
        "outliner": [
            {
                "name": "root",
                "origin": [0, 0, 0],
                "rotation": [0, 0, 0],
                "color": 0,
                "uuid": group_uuid,
                "export": True,
                "visibility": True,
                "children": [c["uuid"] for c in cubes],
            }
        ],
        "textures": [
            {
                "path": preview_png_name,
                "name": preview_png_name,
                "folder": "",
                "namespace": "",
                "id": "0",
                "width": 32,
                "height": 32,
                "uv_width": 32,
                "uv_height": 32,
                "source": f"data:image/png;base64,{b64}",
            }
        ],
    }
    out_path = os.path.join(OUT_DIR, f"{model_name}.bbmodel")
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(bb, f, indent=2)
    print(f"Wrote {out_path} ({len(cubes)} cubes)")


# ---------------------------------------------------------------------------
# 12 Bird Species Palettes
# ---------------------------------------------------------------------------
BIRD_SPECIES = [
    {
        "file": "forest_robin.png", "seed": 301, "pattern": "robin",
        "head": (72, 76, 84), "back": (96, 84, 72), "breast": (216, 98, 48),
        "wing": (92, 82, 72), "wing_tip": (48, 44, 42), "tail": (66, 60, 56),
        "beak": (222, 184, 58), "leg": (108, 86, 68),
    },
    {
        "file": "blue_jay.png", "seed": 312, "pattern": "blue_jay",
        "head": (52, 118, 212), "back": (58, 128, 218), "breast": (232, 236, 240),
        "wing": (46, 114, 206), "wing_tip": (26, 36, 58), "tail": (48, 112, 198),
        "beak": (38, 42, 48), "leg": (54, 58, 64),
    },
    {
        "file": "crimson_cardinal.png", "seed": 323, "pattern": "cardinal",
        "head": (214, 38, 42), "back": (188, 36, 40), "breast": (226, 46, 48),
        "wing": (176, 34, 38), "wing_tip": (118, 26, 32), "tail": (186, 34, 38),
        "beak": (238, 112, 42), "leg": (116, 74, 62),
    },
    {
        "file": "savanna_sparrow.png", "seed": 334, "pattern": "sparrow",
        "head": (146, 118, 84), "back": (136, 108, 76), "breast": (226, 216, 196),
        "wing": (128, 98, 68), "wing_tip": (76, 58, 42), "tail": (108, 84, 58),
        "beak": (196, 166, 104), "leg": (138, 112, 86), "accent": (88, 66, 44),
    },
    {
        "file": "northern_raven.png", "seed": 345, "pattern": "plain",
        "head": (30, 32, 40), "back": (28, 30, 38), "breast": (34, 36, 44),
        "wing": (28, 32, 42), "wing_tip": (18, 20, 26), "tail": (24, 26, 34),
        "beak": (38, 40, 46), "leg": (34, 34, 38), "eye_ring": (78, 84, 96),
    },
    {
        "file": "river_kingfisher.png", "seed": 356, "pattern": "kingfisher",
        "head": (24, 146, 186), "back": (28, 168, 198), "breast": (218, 112, 42),
        "wing": (24, 134, 174), "wing_tip": (22, 68, 106), "tail": (26, 136, 176),
        "beak": (34, 36, 42), "leg": (206, 86, 44),
    },
    {
        "file": "golden_eagle.png", "seed": 367, "pattern": "golden_eagle",
        "head": (84, 58, 38), "back": (74, 52, 34), "breast": (88, 62, 42),
        "wing": (68, 48, 32), "wing_tip": (38, 28, 22), "tail": (64, 46, 32),
        "beak": (228, 182, 52), "leg": (224, 180, 56), "accent": (196, 152, 64), "eye_ring": (236, 198, 62),
    },
    {
        "file": "red_tailed_hawk.png", "seed": 378, "pattern": "hawk",
        "head": (108, 78, 54), "back": (104, 74, 50), "breast": (228, 218, 198),
        "wing": (98, 70, 46), "wing_tip": (52, 38, 28), "tail": (182, 74, 46),
        "beak": (216, 178, 62), "leg": (218, 178, 62), "eye_ring": (228, 192, 72),
    },
    {
        "file": "coastal_seagull.png", "seed": 389, "pattern": "seagull",
        "head": (240, 242, 246), "back": (162, 174, 188), "breast": (242, 244, 248),
        "wing": (154, 168, 182), "wing_tip": (36, 40, 48), "tail": (238, 240, 244),
        "beak": (236, 188, 44), "leg": (226, 162, 46),
    },
    {
        "file": "wandering_albatross.png", "seed": 400, "pattern": "albatross",
        "head": (242, 244, 246), "back": (236, 238, 242), "breast": (244, 246, 248),
        "wing": (196, 204, 212), "wing_tip": (34, 38, 48), "tail": (234, 236, 240),
        "beak": (232, 176, 148), "leg": (198, 168, 152),
    },
    {
        "file": "mallard_duck.png", "seed": 411, "pattern": "mallard",
        "head": (26, 118, 76), "back": (122, 102, 82), "breast": (132, 68, 44),
        "wing": (118, 104, 86), "wing_tip": (68, 58, 48), "tail": (72, 64, 56),
        "beak": (232, 192, 48), "leg": (226, 114, 36),
    },
    {
        "file": "great_horned_owl.png", "seed": 422, "pattern": "owl",
        "head": (128, 104, 80), "back": (106, 84, 62), "breast": (208, 192, 164),
        "wing": (112, 88, 66), "wing_tip": (62, 48, 36), "tail": (98, 78, 58),
        "beak": (66, 62, 58), "leg": (162, 144, 122),
    },
]

png_cache = {}
for spec in BIRD_SPECIES:
    pixels = build_bird_texture(spec)
    out_png = os.path.join(OUT_DIR, spec["file"])
    png_cache[spec["file"]] = write_png_rgba(out_png, 32, 32, pixels)
print(f"Generated {len(BIRD_SPECIES)} bird textures in {OUT_DIR}")

# ---------------------------------------------------------------------------
# 6 Clean Low-Poly Blockbench Bird Archetypes (Face +Z, Wings along +-X)
# ---------------------------------------------------------------------------
# 1. bird_songbird (shoulderX = 1.25 px = 0.078m)
write_bbmodel("bird_songbird", [
    make_cube("body",       [-1.25, -0.90, -1.85], [ 1.25,  1.15,  1.55], uv_region="body"),
    make_cube("head",       [-1.05,  0.70,  1.15], [ 1.05,  2.55,  3.05], uv_region="head"),
    make_cube("crest",      [-0.32,  2.42,  1.05], [ 0.32,  3.02,  2.30], rot=[-12, 0, 0], origin=[0, 2.5, 1.7], uv_region="head_plain"),
    make_cube("beak",       [-0.34,  1.25,  2.98], [ 0.34,  1.76,  4.08], uv_region="beak"),
    make_cube("tail",       [-0.85, -0.22, -4.45], [ 0.85,  0.22, -1.70], rot=[-14, 0, 0], origin=[0, 0.0, -1.8], uv_region="tail"),
    make_cube("wing_in_l",  [ 1.28,  0.08, -1.20], [ 4.20,  0.42,  1.05], uv_region="wing_l"),
    make_cube("wing_tip_l", [ 4.15,  0.14, -1.45], [ 6.55,  0.36,  0.65], uv_region="wing_l"),
    make_cube("wing_in_r",  [-4.20,  0.08, -1.20], [-1.28,  0.42,  1.05], uv_region="wing_r"),
    make_cube("wing_tip_r", [-6.55,  0.14, -1.45], [-4.15,  0.36,  0.65], uv_region="wing_r"),
    make_cube("leg_l",      [ 0.45, -2.00, -0.25], [ 0.78, -0.82,  0.12], uv_region="leg"),
    make_cube("leg_r",      [-0.78, -2.00, -0.25], [-0.45, -0.82,  0.12], uv_region="leg"),
], png_cache["forest_robin.png"], "forest_robin.png")

# 2. bird_corvid (shoulderX = 1.65 px = 0.103m)
write_bbmodel("bird_corvid", [
    make_cube("body",       [-1.65, -1.20, -2.75], [ 1.65,  1.45,  2.35], uv_region="body"),
    make_cube("head",       [-1.28,  0.85,  1.95], [ 1.28,  2.98,  4.30], uv_region="head"),
    make_cube("beak",       [-0.44,  1.42,  4.20], [ 0.44,  2.08,  6.25], uv_region="beak"),
    make_cube("tail",       [-1.25, -0.28, -6.20], [ 1.25,  0.24, -2.60], rot=[-8, 0, 0], origin=[0, 0.0, -2.7], uv_region="tail"),
    make_cube("wing_in_l",  [ 1.68,  0.12, -1.80], [ 6.20,  0.54,  1.55], uv_region="wing_l"),
    make_cube("wing_tip_l", [ 6.15,  0.18, -2.15], [10.10,  0.46,  0.95], uv_region="wing_l"),
    make_cube("wing_in_r",  [-6.20,  0.12, -1.80], [-1.68,  0.54,  1.55], uv_region="wing_r"),
    make_cube("wing_tip_r", [-10.10, 0.18, -2.15], [-6.15,  0.46,  0.95], uv_region="wing_r"),
    make_cube("leg_l",      [ 0.65, -2.65, -0.40], [ 1.02, -1.10,  0.12], uv_region="leg"),
    make_cube("leg_r",      [-1.02, -2.65, -0.40], [-0.65, -1.10,  0.12], uv_region="leg"),
], png_cache["northern_raven.png"], "northern_raven.png")

# 3. bird_raptor (shoulderX = 2.20 px = 0.138m — Golden Eagle & Red-Tailed Hawk)
write_bbmodel("bird_raptor", [
    make_cube("body",       [-2.20, -1.65, -3.90], [ 2.20,  1.95,  3.40], uv_region="body"),
    make_cube("head",       [-1.52,  0.90,  2.95], [ 1.52,  3.42,  5.82], uv_region="head"),
    make_cube("beak",       [-0.58,  1.50,  5.72], [ 0.58,  2.42,  7.32], uv_region="beak"),
    make_cube("beak_hook",  [-0.40,  1.05,  6.82], [ 0.40,  1.65,  7.45], uv_region="beak"),
    make_cube("tail",       [-2.35, -0.25, -8.40], [ 2.35,  0.28, -3.70], uv_region="tail"),
    make_cube("wing_in_l",  [ 2.24,  0.20, -2.65], [ 9.40,  0.76,  2.25], uv_region="wing_l"),
    make_cube("wing_tip_l", [ 9.30,  0.28, -3.05], [15.20,  0.64,  1.40], uv_region="wing_l"),
    make_cube("wing_in_r",  [-9.40,  0.20, -2.65], [-2.24,  0.76,  2.25], uv_region="wing_r"),
    make_cube("wing_tip_r", [-15.20, 0.28, -3.05], [-9.30,  0.64,  1.40], uv_region="wing_r"),
    make_cube("leg_l",      [ 0.90, -3.40, -0.55], [ 1.42, -1.50,  0.20], uv_region="leg"),
    make_cube("leg_r",      [-1.42, -3.40, -0.55], [-0.90, -1.50,  0.20], uv_region="leg"),
], png_cache["golden_eagle.png"], "golden_eagle.png")

# 4. bird_seabird (shoulderX = 1.70 px = 0.106m — Seagull & Wandering Albatross)
write_bbmodel("bird_seabird", [
    make_cube("body",       [-1.70, -1.25, -3.30], [ 1.70,  1.45,  2.90], uv_region="body"),
    make_cube("head",       [-1.24,  0.70,  2.55], [ 1.24,  2.72,  4.88], uv_region="head"),
    make_cube("beak",       [-0.42,  1.25,  4.78], [ 0.42,  1.90,  6.72], uv_region="beak"),
    make_cube("tail",       [-1.55, -0.20, -6.40], [ 1.55,  0.24, -3.15], uv_region="tail"),
    make_cube("wing_in_l",  [ 1.74,  0.15, -1.65], [ 8.20,  0.58,  1.55], rot=[0,  8, 0], origin=[ 1.8, 0.35, 0.0], uv_region="wing_l"),
    make_cube("wing_tip_l", [ 8.05,  0.20, -1.55], [14.60,  0.48,  0.85], rot=[0, -16, 0], origin=[ 8.1, 0.34, 0.0], uv_region="wing_l"),
    make_cube("wing_in_r",  [-8.20,  0.15, -1.65], [-1.74,  0.58,  1.55], rot=[0, -8, 0], origin=[-1.8, 0.35, 0.0], uv_region="wing_r"),
    make_cube("wing_tip_r", [-14.60, 0.20, -1.55], [-8.05,  0.48,  0.85], rot=[0,  16, 0], origin=[-8.1, 0.34, 0.0], uv_region="wing_r"),
    make_cube("leg_l",      [ 0.68, -2.70, -0.45], [ 1.04, -1.15,  0.10], uv_region="leg"),
    make_cube("leg_r",      [-1.04, -2.70, -0.45], [-0.68, -1.15,  0.10], uv_region="leg"),
], png_cache["coastal_seagull.png"], "coastal_seagull.png")

# 5. bird_waterfowl (shoulderX = 2.10 px = 0.131m — Mallard Duck)
write_bbmodel("bird_waterfowl", [
    make_cube("body",       [-2.10, -1.35, -3.40], [ 2.10,  1.35,  2.65], uv_region="body"),
    make_cube("neck",       [-0.98,  0.85,  1.85], [ 0.98,  3.05,  3.52], uv_region="head_plain"),
    make_cube("head",       [-1.16,  2.60,  2.05], [ 1.16,  4.40,  4.38], uv_region="head"),
    make_cube("bill",       [-0.76,  2.95,  4.28], [ 0.76,  3.55,  6.12], uv_region="beak"),
    make_cube("tail",       [-1.25,  0.10, -5.20], [ 1.25,  0.82, -3.20], rot=[-18, 0, 0], origin=[0, 0.4, -3.3], uv_region="tail"),
    make_cube("wing_in_l",  [ 2.14,  0.12, -2.10], [ 6.20,  0.54,  1.40], uv_region="wing_l"),
    make_cube("wing_tip_l", [ 6.12,  0.16, -2.35], [ 9.40,  0.46,  0.80], uv_region="wing_l"),
    make_cube("wing_in_r",  [-6.20,  0.12, -2.10], [-2.14,  0.54,  1.40], uv_region="wing_r"),
    make_cube("wing_tip_r", [-9.40,  0.16, -2.35], [-6.12,  0.46,  0.80], uv_region="wing_r"),
    make_cube("leg_l",      [ 0.85, -2.60, -0.70], [ 1.35, -1.25,  0.20], uv_region="leg"),
    make_cube("leg_r",      [-1.35, -2.60, -0.70], [-0.85, -1.25,  0.20], uv_region="leg"),
], png_cache["mallard_duck.png"], "mallard_duck.png")

# 6. bird_owl (shoulderX = 2.05 px = 0.128m — Great Horned Owl)
write_bbmodel("bird_owl", [
    make_cube("body",       [-2.05, -1.75, -2.90], [ 2.05,  1.85,  2.40], uv_region="body"),
    make_cube("head",       [-1.92,  1.25,  1.55], [ 1.92,  4.10,  4.52], uv_region="head", is_owl_head=True),
    make_cube("tuft_l",     [ 1.08,  3.90,  2.35], [ 1.82,  5.12,  3.12], rot=[0, 0, -18], origin=[ 1.4, 4.0, 2.7], uv_region="head_plain"),
    make_cube("tuft_r",     [-1.82,  3.90,  2.35], [-1.08,  5.12,  3.12], rot=[0, 0,  18], origin=[-1.4, 4.0, 2.7], uv_region="head_plain"),
    make_cube("beak",       [-0.40,  2.05,  4.42], [ 0.40,  2.72,  5.22], uv_region="beak"),
    make_cube("tail",       [-1.58, -0.45, -6.20], [ 1.58,  0.15, -2.75], uv_region="tail"),
    make_cube("wing_in_l",  [ 2.08,  0.16, -2.30], [ 7.20,  0.66,  1.85], uv_region="wing_l"),
    make_cube("wing_tip_l", [ 7.12,  0.22, -2.55], [11.60,  0.56,  1.15], uv_region="wing_l"),
    make_cube("wing_in_r",  [-7.20,  0.16, -2.30], [-2.08,  0.66,  1.85], uv_region="wing_r"),
    make_cube("wing_tip_r", [-11.60, 0.22, -2.55], [-7.12,  0.56,  1.15], uv_region="wing_r"),
    make_cube("leg_l",      [ 0.82, -3.15, -0.50], [ 1.32, -1.60,  0.20], uv_region="leg"),
    make_cube("leg_r",      [-1.32, -3.15, -0.50], [-0.82, -1.60,  0.20], uv_region="leg"),
], png_cache["great_horned_owl.png"], "great_horned_owl.png")

SYNC_TARGETS = [
    os.path.join("build", "debug", "assets", "models", "birds"),
    os.path.join("build", "release", "assets", "models", "birds"),
    os.path.join("wiki", "public", "models", "birds"),
]
for dst_dir in SYNC_TARGETS:
    if os.path.isdir(os.path.dirname(dst_dir)):
        os.makedirs(dst_dir, exist_ok=True)
        for fn in os.listdir(OUT_DIR):
            if fn.endswith(".bbmodel") or fn.endswith(".png"):
                shutil.copy2(os.path.join(OUT_DIR, fn), os.path.join(dst_dir, fn))
        print(f"Synced bird assets -> {dst_dir}")
