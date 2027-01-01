"""Generates 9 low-poly Blockbench 5.0 (.bbmodel) fish archetypes and 24 species 32x32 pixel-art PNG textures."""
import base64
import json
import os
import shutil
import struct
import uuid
import zlib

OUT_DIR = os.path.join("assets", "models", "fish")
os.makedirs(OUT_DIR, exist_ok=True)


def write_png_rgba(path, width, height, pixels):
    """Pure-stdlib RGBA PNG writer. pixels is a list of height rows of width (r, g, b, a) tuples."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        row = pixels[y]
        for r, g, b, a in row:
            raw.extend((max(0, min(255, int(r))),
                        max(0, min(255, int(g))),
                        max(0, min(255, int(b))),
                        max(0, min(255, int(a)))))

    def chunk(tag, data):
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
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


def build_species_texture(spec):
    """Creates a clean 32x32 pixel-art fish texture with semantic regions:
    [0..15, 0..15]   Side Flank & Head (u=0..15 nose->tail, v=0..15 top->bottom)
    [16..31, 0..7]   Dorsal Back
    [16..31, 8..15]  Ventral Belly
    [0..15, 16..31]  Tail & Dorsal Fin (with fin-ray shading)
    [16..31, 16..31] Pectoral Fins, Whiskers & Accents
    """
    w, h = 32, 32
    px = [[(0, 0, 0, 255) for _ in range(w)] for _ in range(h)]
    seed = spec["seed"]
    back = spec["back"]
    mid = spec["mid"]
    belly = spec["belly"]
    fin = spec["fin"]
    accent = spec["accent"]
    eye_ring = spec.get("eye_ring", (225, 222, 200))
    pattern = spec["pattern"]

    # 1) Side Flank & Head [0..15, 0..15]
    for y in range(16):
        vt = y / 15.0
        for x in range(16):
            ut = x / 15.0
            n = (det_hash(x, y, seed) - 0.5) * 0.14
            if vt < 0.46:
                c = lerp_col(back, mid, vt / 0.46)
            else:
                c = lerp_col(mid, belly, (vt - 0.46) / 0.54)
            c = shade(c, 1.0 + n)

            # Species-specific markings (keep eye neighborhood x<=4, y in 3..7 clear of dark spots!)
            near_eye = (x <= 4 and 3 <= y <= 7)
            if pattern == "lateral_stripe":
                if 6 <= y <= 8:
                    c = lerp_col(c, accent, 0.78)
            elif pattern == "pink_band":
                if 6 <= y <= 9:
                    c = lerp_col(c, accent, 0.72)
                if y <= 4 and not near_eye and det_hash(x, y, seed + 11) > 0.72:
                    c = shade(back, 0.62)
            elif pattern == "tiger_bars":
                if x in (5, 6, 9, 10, 13, 14) and y <= 11:
                    c = lerp_col(c, accent, 0.78)
            elif pattern == "salmon_spawn":
                if 4 <= y <= 11 and x >= 4:
                    c = lerp_col(c, accent, 0.58)
                if y <= 3 and not near_eye and det_hash(x, y, seed + 7) > 0.70:
                    c = shade(back, 0.62)
            elif pattern == "mottled_catfish":
                if not near_eye and det_hash(x // 2, y // 2, seed + 19) > 0.58 and y <= 11:
                    c = lerp_col(c, accent, 0.42)
            elif pattern == "reef_bands":
                if x in (4, 5, 10, 11, 14):
                    c = accent + (255,)
            elif pattern == "sand_speckle":
                r = det_hash(x, y, seed + 31)
                if r > 0.74:
                    c = accent + (255,)
                elif r < 0.22:
                    c = shade(back, 0.76)
            elif pattern == "cod_spots":
                if y <= 9 and not near_eye and det_hash(x, y, seed + 41) > 0.66:
                    c = lerp_col(c, accent, 0.58)
                if y == 7:
                    c = lerp_col(c, belly, 0.65)
            elif pattern == "tuna_sleek":
                if y == 6:
                    c = lerp_col(c, accent, 0.55)
            elif pattern == "bitterling_sheen":
                if 6 <= y <= 10 and x >= 7:
                    c = lerp_col(c, accent, 0.65)
            elif pattern == "clownfish":
                # Iconic 3 vertical white bands with crisp 1px black borders
                if x in (4, 5, 10, 11, 14):
                    c = (244, 244, 242, 255)
                elif x in (3, 6, 9, 12, 13, 15) and not near_eye:
                    c = (24, 22, 22, 255)
            elif pattern == "blue_tang":
                # Royal blue body with classic curved black palette swoop
                if 4 <= x <= 12 and 2 <= y <= 6 and not near_eye:
                    c = (20, 24, 34, 255)
                elif 12 <= x <= 15 and 5 <= y <= 10:
                    c = accent + (255,)
            elif pattern == "butterfly":
                # Bright yellow reef butterflyfish with subtle chevron bars + rear false-eye spot
                if x in (6, 9) and 2 <= y <= 12:
                    c = lerp_col(c, (238, 172, 42), 0.55)
                if 12 <= x <= 13 and 4 <= y <= 5:
                    c = (24, 24, 28, 255)
                elif x in (11, 14) and 3 <= y <= 6:
                    c = (246, 244, 232, 255)
            elif pattern == "mackerel":
                # Blue-green wavy diagonal bars on upper dorsal flank + mirror-silver belly
                if y <= 6 and ((x + y) % 3 == 0) and not near_eye:
                    c = lerp_col(c, accent, 0.72)
            elif pattern == "mahi_mahi":
                # Electric turquoise dorsal + vivid gold flank + bright blue-cyan specks
                if y <= 4:
                    c = lerp_col(c, back, 0.75)
                elif not near_eye and det_hash(x, y, seed + 73) > 0.78:
                    c = accent + (255,)
            elif pattern == "barracuda":
                # Sleek metallic silver predator with sharp dark vertical chevrons
                if y <= 8 and x in (5, 7, 9, 11, 13) and not near_eye:
                    c = lerp_col(c, accent, 0.68)
            elif pattern == "parrotfish":
                # Vivid turquoise-emerald scales with warm coral-magenta cheek & edge accents
                if x in (3, 4) and 8 <= y <= 12:
                    c = lerp_col(c, accent, 0.75)
                elif ((x + y) % 2 == 0) and 3 <= y <= 11 and not near_eye:
                    c = lerp_col(c, (54, 206, 178), 0.32)
            elif pattern == "eagle_ray":
                # Deep indigo flank/wing edge with crisp white ocelli spots
                if det_hash(x // 2, y // 2, seed + 83) > 0.72 and y <= 11:
                    c = accent + (255,)
            elif pattern == "lanternfish":
                # Deep abyssal midnight navy with bright glowing cyan photophore dots along belly!
                if y in (11, 12) and x in (5, 7, 9, 11, 13):
                    c = (90, 245, 255, 255)
                elif y == 7 and x in (8, 12):
                    c = (72, 224, 248, 255)
            elif pattern == "pike":
                # Olive-emerald ambush predator with pale cream-gold horizontal bean spots
                if 2 <= y <= 11 and not near_eye and det_hash(x // 2, y, seed + 91) > 0.70:
                    c = lerp_col(c, accent, 0.74)
            elif pattern == "koi":
                # Porcelain white koi with bold vermilion-orange patches + subtle ink flecks
                patch_v = det_hash(x // 3, y // 3, seed + 97)
                if patch_v > 0.56 and not near_eye:
                    c = lerp_col(c, accent, 0.88)
                elif patch_v < 0.14 and x >= 5 and y <= 10:
                    c = (28, 28, 32, 255)

            # Subtle gill slit at x == 4
            if x == 4 and 5 <= y <= 10 and pattern not in ("sand_speckle", "eagle_ray", "clownfish"):
                c = shade(c, 0.78)

            px[y][x] = c

    # Single crisp, well-proportioned 2x2 pixel-art eye near snout (x=1..2, y=5..6)
    if pattern not in ("sand_speckle", "eagle_ray"):
        px[5][1] = (236, 238, 242, 255)                  # front bright iris glint
        px[6][1] = (eye_ring[0], eye_ring[1], eye_ring[2], 255)
        px[5][2] = (16, 18, 22, 255)                     # crisp dark pupil
        px[6][2] = (22, 25, 30, 255)

    # 2) Dorsal Back [16..31, 0..7] & Belly [16..31, 8..15]
    for y in range(8):
        for x in range(16, 32):
            n = (det_hash(x, y, seed + 101) - 0.5) * 0.14
            c = shade(back, 1.0 + n)
            if pattern == "sand_speckle":
                r = det_hash(x, y, seed + 53)
                if r > 0.72:
                    c = accent + (255,)
                elif r < 0.24:
                    c = shade(back, 0.75)
            elif pattern == "eagle_ray":
                # Spotted Eagle Ray dorsal wing disk: dark ocean-indigo dotted with crisp pale spots!
                if ((x - 16) % 3 == 1) and (y % 3 == 1) and det_hash(x, y, seed + 67) > 0.30:
                    c = accent + (255,)
            elif pattern == "koi":
                if det_hash(x // 3, y // 3, seed + 97) > 0.52:
                    c = accent + (255,)
            elif pattern in ("pink_band", "cod_spots", "mottled_catfish", "pike") and det_hash(x, y, seed + 61) > 0.72:
                c = shade(back, 0.72)
            px[y][x] = c

    # Flounder & Eagle Ray: EXACTLY ONE pair of small dorsal eyes near front (+Z -> y=5..6) on body_center only!
    if pattern in ("sand_speckle", "eagle_ray"):
        px[5][21] = (228, 222, 198, 255)
        px[6][21] = (18, 20, 24, 255)
        px[5][26] = (228, 222, 198, 255)
        px[6][26] = (18, 20, 24, 255)

    for y in range(8, 16):
        for x in range(16, 32):
            n = (det_hash(x, y, seed + 109) - 0.5) * 0.10
            px[y][x] = shade(belly, 1.0 + n)

    # 3) Tail & Dorsal Fin [0..15, 16..31]
    for y in range(16, 32):
        for x in range(16):
            ray = 0.88 if ((y % 2) == 0) else 1.06
            tip_t = x / 15.0
            c = lerp_col(fin, accent if spec.get("fin_tip_accent") else shade(fin, 0.76), tip_t * 0.55)
            px[y][x] = shade(c, ray)

    # 4) Pectoral Fins & Barbels [16..31, 16..31]
    barbel = spec.get("barbel", shade(fin, 0.78))
    for y in range(16, 32):
        for x in range(16, 32):
            ray = 0.90 if ((x % 2) == 0) else 1.05
            if y >= 24:
                px[y][x] = shade(barbel, ray)
            else:
                px[y][x] = shade(fin, ray)

    return px


def make_cube(name, frm, to, rot=(0, 0, 0), origin=(0, 0, 0), uv_region="body"):
    """Creates a Blockbench 5.0 cube element with clean semantic 32x32 UVs.
    Note: Fish faces +Z (head at +Z, tail at -Z).
    """
    if uv_region == "body":
        # BbModel.cpp: east (+X) TL is z1 (nose) -> TR is z0 (tail), so u0=0 (nose) -> u1=15 (tail)!
        # west (-X) TL is z0 (tail) -> TR is z1 (nose), so u0=15 (tail) -> u1=0 (nose)!
        # south (+Z nose front) samples clean snout strip x=0..1 (avoids duplicating side eye at x=1..3!)
        faces = {
            "east":  {"uv": [0, 0, 15, 15], "texture": 0},
            "west":  {"uv": [15, 0, 0, 15], "texture": 0},
            "north": {"uv": [12, 2, 15, 13], "texture": 0},  # tail side
            "south": {"uv": [6, 1, 8, 14], "texture": 0},    # clean snout gradient (no eye)
            "up":    {"uv": [16, 0, 31, 7], "texture": 0},   # dorsal back
            "down":  {"uv": [16, 8, 31, 15], "texture": 0},  # belly
        }
    elif uv_region == "head":
        faces = {
            "east":  {"uv": [0, 0, 6, 15], "texture": 0},
            "west":  {"uv": [6, 0, 0, 15], "texture": 0},
            "north": {"uv": [5, 2, 8, 13], "texture": 0},
            "south": {"uv": [6, 1, 8, 14], "texture": 0},    # clean snout gradient (no eye)
            "up":    {"uv": [16, 0, 22, 7], "texture": 0},
            "down":  {"uv": [16, 8, 22, 15], "texture": 0},
        }
    elif uv_region == "midbody":
        faces = {
            "east":  {"uv": [5, 0, 13, 15], "texture": 0},
            "west":  {"uv": [13, 0, 5, 15], "texture": 0},
            "north": {"uv": [12, 2, 15, 13], "texture": 0},
            "south": {"uv": [5, 2, 8, 13], "texture": 0},
            "up":    {"uv": [21, 0, 29, 7], "texture": 0},
            "down":  {"uv": [21, 8, 29, 15], "texture": 0},
        }
    elif uv_region == "tailbase":
        faces = {
            "east":  {"uv": [11, 2, 15, 13], "texture": 0},
            "west":  {"uv": [15, 2, 11, 13], "texture": 0},
            "north": {"uv": [13, 3, 15, 12], "texture": 0},
            "south": {"uv": [11, 3, 13, 12], "texture": 0},
            "up":    {"uv": [27, 1, 31, 6], "texture": 0},
            "down":  {"uv": [27, 9, 31, 14], "texture": 0},
        }
    elif uv_region == "fin":
        faces = {
            "east":  {"uv": [0, 16, 15, 31], "texture": 0},
            "west":  {"uv": [0, 16, 15, 31], "texture": 0},
            "north": {"uv": [0, 16, 15, 31], "texture": 0},
            "south": {"uv": [0, 16, 15, 31], "texture": 0},
            "up":    {"uv": [0, 16, 15, 31], "texture": 0},
            "down":  {"uv": [0, 16, 15, 31], "texture": 0},
        }
    elif uv_region == "pec":
        faces = {
            "east":  {"uv": [16, 16, 31, 23], "texture": 0},
            "west":  {"uv": [16, 16, 31, 23], "texture": 0},
            "north": {"uv": [16, 16, 31, 23], "texture": 0},
            "south": {"uv": [16, 16, 31, 23], "texture": 0},
            "up":    {"uv": [16, 16, 31, 23], "texture": 0},
            "down":  {"uv": [16, 16, 31, 23], "texture": 0},
        }
    elif uv_region == "barbel":
        faces = {
            "east":  {"uv": [16, 24, 31, 31], "texture": 0},
            "west":  {"uv": [16, 24, 31, 31], "texture": 0},
            "north": {"uv": [16, 24, 31, 31], "texture": 0},
            "south": {"uv": [16, 24, 31, 31], "texture": 0},
            "up":    {"uv": [16, 24, 31, 31], "texture": 0},
            "down":  {"uv": [16, 24, 31, 31], "texture": 0},
        }
    elif uv_region == "flatbody":
        faces = {
            "up":    {"uv": [16, 0, 31, 7], "texture": 0},
            "down":  {"uv": [16, 8, 31, 15], "texture": 0},
            "east":  {"uv": [0, 16, 15, 22], "texture": 0},
            "west":  {"uv": [0, 16, 15, 22], "texture": 0},
            "north": {"uv": [0, 16, 15, 22], "texture": 0},
            "south": {"uv": [0, 16, 15, 22], "texture": 0},
        }
    elif uv_region == "flatnose":
        # Clean eye-free sandy snout so Sand Flounder never duplicates its dorsal eyes!
        faces = {
            "up":    {"uv": [16, 0, 31, 4], "texture": 0},
            "down":  {"uv": [16, 8, 31, 15], "texture": 0},
            "east":  {"uv": [0, 16, 15, 22], "texture": 0},
            "west":  {"uv": [0, 16, 15, 22], "texture": 0},
            "north": {"uv": [0, 16, 15, 22], "texture": 0},
            "south": {"uv": [0, 16, 15, 22], "texture": 0},
        }

    el_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-fish-{name}-{frm}-{to}"))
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
    group_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-fish-group-{model_name}"))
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
# 12 Species Palettes (6 Freshwater + 6 Saltwater)
# ---------------------------------------------------------------------------
SPECIES_TEXTURES = [
    # Freshwater (0..5)
    {
        "file": "river_minnow.png", "seed": 11, "pattern": "lateral_stripe",
        "back": (96, 108, 72), "mid": (198, 206, 198), "belly": (232, 236, 230),
        "fin": (168, 174, 152), "accent": (54, 62, 50),
    },
    {
        "file": "swamp_bitterling.png", "seed": 22, "pattern": "bitterling_sheen",
        "back": (74, 128, 96), "mid": (182, 212, 196), "belly": (228, 235, 224),
        "fin": (146, 176, 138), "accent": (210, 118, 138), "fin_tip_accent": True,
    },
    {
        "file": "yellow_perch.png", "seed": 33, "pattern": "tiger_bars",
        "back": (82, 106, 48), "mid": (208, 188, 72), "belly": (236, 224, 168),
        "fin": (214, 116, 46), "accent": (36, 46, 28),
    },
    {
        "file": "rainbow_trout.png", "seed": 44, "pattern": "pink_band",
        "back": (64, 96, 86), "mid": (176, 192, 186), "belly": (228, 232, 228),
        "fin": (132, 146, 132), "accent": (214, 112, 136),
    },
    {
        "file": "river_salmon.png", "seed": 55, "pattern": "salmon_spawn",
        "back": (54, 82, 92), "mid": (180, 190, 196), "belly": (224, 228, 230),
        "fin": (110, 122, 126), "accent": (196, 76, 68),
    },
    {
        "file": "mire_catfish.png", "seed": 66, "pattern": "mottled_catfish",
        "back": (72, 68, 56), "mid": (106, 98, 82), "belly": (188, 180, 158),
        "fin": (84, 78, 64), "accent": (46, 42, 34), "barbel": (52, 48, 40),
    },
    # Saltwater (6..11)
    {
        "file": "silver_sardine.png", "seed": 77, "pattern": "lateral_stripe",
        "back": (48, 96, 138), "mid": (210, 222, 232), "belly": (240, 244, 248),
        "fin": (162, 180, 196), "accent": (114, 158, 194),
    },
    {
        "file": "coastal_damselfish.png", "seed": 88, "pattern": "reef_bands",
        "back": (42, 112, 196), "mid": (62, 146, 224), "belly": (244, 212, 72),
        "fin": (236, 202, 58), "accent": (246, 218, 64),
    },
    {
        "file": "sand_flounder.png", "seed": 99, "pattern": "sand_speckle",
        "back": (176, 156, 118), "mid": (162, 142, 108), "belly": (230, 226, 214),
        "fin": (146, 130, 98), "accent": (114, 96, 68),
    },
    {
        "file": "coastal_seabass.png", "seed": 110, "pattern": "lateral_stripe",
        "back": (58, 78, 96), "mid": (176, 188, 198), "belly": (228, 232, 236),
        "fin": (112, 128, 142), "accent": (88, 108, 126),
    },
    {
        "file": "atlantic_cod.png", "seed": 121, "pattern": "cod_spots",
        "back": (96, 98, 66), "mid": (152, 150, 118), "belly": (222, 222, 210),
        "fin": (116, 114, 90), "accent": (66, 66, 44),
    },
    {
        "file": "bluefin_tuna.png", "seed": 132, "pattern": "tuna_sleek",
        "back": (28, 52, 104), "mid": (166, 186, 210), "belly": (234, 240, 246),
        "fin": (52, 74, 112), "accent": (232, 194, 48), "fin_tip_accent": True,
    },
    # Expanded Saltwater (12..21)
    {
        "file": "clownfish.png", "seed": 143, "pattern": "clownfish",
        "back": (238, 106, 26), "mid": (248, 128, 36), "belly": (242, 148, 52),
        "fin": (236, 112, 28), "accent": (26, 24, 24), "fin_tip_accent": True,
    },
    {
        "file": "royal_blue_tang.png", "seed": 154, "pattern": "blue_tang",
        "back": (24, 72, 206), "mid": (34, 102, 228), "belly": (46, 124, 236),
        "fin": (244, 212, 46), "accent": (248, 218, 52), "fin_tip_accent": True,
    },
    {
        "file": "yellow_butterflyfish.png", "seed": 165, "pattern": "butterfly",
        "back": (242, 208, 42), "mid": (248, 222, 68), "belly": (250, 234, 118),
        "fin": (238, 198, 48), "accent": (36, 34, 30),
    },
    {
        "file": "red_snapper.png", "seed": 176, "pattern": "lateral_stripe",
        "back": (184, 52, 48), "mid": (222, 92, 82), "belly": (242, 186, 178),
        "fin": (204, 68, 62), "accent": (236, 118, 102),
    },
    {
        "file": "emerald_parrotfish.png", "seed": 187, "pattern": "parrotfish",
        "back": (26, 148, 134), "mid": (46, 186, 162), "belly": (152, 222, 198),
        "fin": (58, 168, 176), "accent": (224, 92, 142), "fin_tip_accent": True,
    },
    {
        "file": "pacific_mackerel.png", "seed": 198, "pattern": "mackerel",
        "back": (34, 102, 122), "mid": (196, 216, 224), "belly": (236, 244, 248),
        "fin": (118, 152, 168), "accent": (20, 52, 84),
    },
    {
        "file": "great_barracuda.png", "seed": 209, "pattern": "barracuda",
        "back": (56, 78, 96), "mid": (188, 202, 214), "belly": (232, 238, 244),
        "fin": (110, 126, 142), "accent": (42, 56, 72),
    },
    {
        "file": "mahi_mahi.png", "seed": 220, "pattern": "mahi_mahi",
        "back": (24, 154, 132), "mid": (232, 204, 48), "belly": (244, 234, 148),
        "fin": (38, 174, 192), "accent": (46, 218, 216), "fin_tip_accent": True,
    },
    {
        "file": "spotted_eagle_ray.png", "seed": 231, "pattern": "eagle_ray",
        "back": (34, 46, 78), "mid": (46, 62, 98), "belly": (234, 236, 240),
        "fin": (42, 56, 92), "accent": (224, 232, 242), "barbel": (36, 44, 68),
    },
    {
        "file": "abyssal_lanternfish.png", "seed": 242, "pattern": "lanternfish",
        "back": (18, 24, 46), "mid": (26, 38, 72), "belly": (34, 52, 92),
        "fin": (42, 86, 138), "accent": (88, 244, 255), "eye_ring": (128, 246, 255), "fin_tip_accent": True,
    },
    # Expanded Freshwater (22..23)
    {
        "file": "northern_pike.png", "seed": 253, "pattern": "pike",
        "back": (52, 84, 48), "mid": (92, 124, 68), "belly": (218, 222, 186),
        "fin": (144, 108, 56), "accent": (214, 208, 132),
    },
    {
        "file": "golden_carp.png", "seed": 264, "pattern": "koi",
        "back": (238, 236, 230), "mid": (244, 242, 238), "belly": (248, 246, 242),
        "fin": (238, 146, 64), "accent": (232, 78, 34), "fin_tip_accent": True,
    },
]

png_cache = {}
for spec in SPECIES_TEXTURES:
    pixels = build_species_texture(spec)
    out_png = os.path.join(OUT_DIR, spec["file"])
    png_cache[spec["file"]] = write_png_rgba(out_png, 32, 32, pixels)
print(f"Generated {len(SPECIES_TEXTURES)} species textures in {OUT_DIR}")

# ---------------------------------------------------------------------------
# 7 Clean Low-Poly Blockbench Archetype Models (Head -> +Z, Tail -> -Z)
# ---------------------------------------------------------------------------
# 1. fish_tiny (4 cubes — River Minnow, Silver Sardine, ~0.22m long)
write_bbmodel("fish_tiny", [
    make_cube("body",       [-0.55, -0.65, -1.35], [0.55, 0.65, 1.85], uv_region="body"),
    make_cube("tail_fin",   [-0.18, -0.95, -2.75], [0.18, 0.95, -1.25], uv_region="fin"),
    make_cube("dorsal_fin", [-0.12,  0.60, -0.45], [0.12, 1.25,  0.55], rot=[-12, 0, 0], origin=[0, 0.65, 0.0], uv_region="fin"),
    make_cube("pectoral",   [-1.05, -0.35,  0.20], [1.05, -0.15, 0.95], rot=[0, 0, 0], origin=[0, -0.25, 0.5], uv_region="pec"),
], png_cache["river_minnow.png"], "river_minnow.png")

# 2. fish_tiny_flat (4 cubes — Swamp Bitterling, Coastal Damselfish, tall diamond tiny fish)
write_bbmodel("fish_tiny_flat", [
    make_cube("body",        [-0.45, -1.05, -1.25], [0.45, 1.05, 1.70], uv_region="body"),
    make_cube("tail_fin",    [-0.16, -0.95, -2.50], [0.16, 0.95, -1.15], uv_region="fin"),
    make_cube("dorsal_fin",  [-0.12,  1.00, -0.80], [0.12, 1.65,  0.70], rot=[-10, 0, 0], origin=[0, 1.0, 0.0], uv_region="fin"),
    make_cube("ventral_fin", [-0.12, -1.55, -0.75], [0.12, -1.00, 0.55], rot=[10, 0, 0], origin=[0, -1.0, 0.0], uv_region="pec"),
], png_cache["coastal_damselfish.png"], "coastal_damselfish.png")

# 3. fish_medium (7 cubes — Yellow Perch, Coastal Sea Bass)
write_bbmodel("fish_medium", [
    make_cube("head",       [-1.05, -1.15,  1.50], [1.05, 1.15,  3.70], uv_region="head"),
    make_cube("body",       [-1.20, -1.45, -1.90], [1.20, 1.45,  1.65], uv_region="midbody"),
    make_cube("tail_base",  [-0.68, -0.82, -3.50], [0.68, 0.82, -1.75], uv_region="tailbase"),
    make_cube("tail_fin",   [-0.22, -1.55, -5.20], [0.22, 1.55, -3.35], uv_region="fin"),
    make_cube("dorsal_fin", [-0.16,  1.35, -1.40], [0.16, 2.35,  1.15], rot=[-10, 0, 0], origin=[0, 1.4, 0.0], uv_region="fin"),
    make_cube("fin_l",      [ 1.05, -0.70,  0.20], [2.25, -0.35, 1.45], rot=[0, -24, -18], origin=[1.15, -0.5, 1.2], uv_region="pec"),
    make_cube("fin_r",      [-2.25, -0.70,  0.20], [-1.05, -0.35, 1.45], rot=[0, 24, 18], origin=[-1.15, -0.5, 1.2], uv_region="pec"),
], png_cache["yellow_perch.png"], "yellow_perch.png")

# 4. fish_sleek (7 cubes — Rainbow Trout, River Salmon, Atlantic Cod)
write_bbmodel("fish_sleek", [
    make_cube("head",       [-1.10, -1.15,  2.40], [1.10, 1.15,  5.00], uv_region="head"),
    make_cube("body",       [-1.25, -1.40, -2.20], [1.25, 1.40,  2.55], uv_region="midbody"),
    make_cube("tail_base",  [-0.72, -0.85, -4.40], [0.72, 0.85, -2.05], uv_region="tailbase"),
    make_cube("tail_fin",   [-0.22, -1.75, -6.30], [0.22, 1.75, -4.25], uv_region="fin"),
    make_cube("dorsal_fin", [-0.16,  1.32, -1.20], [0.16, 2.30,  1.20], rot=[-14, 0, 0], origin=[0, 1.35, 0.0], uv_region="fin"),
    make_cube("fin_l",      [ 1.10, -0.75,  0.80], [2.45, -0.38, 2.15], rot=[0, -26, -16], origin=[1.2, -0.55, 1.9], uv_region="pec"),
    make_cube("fin_r",      [-2.45, -0.75,  0.80], [-1.10, -0.38, 2.15], rot=[0, 26, 16], origin=[-1.2, -0.55, 1.9], uv_region="pec"),
], png_cache["river_salmon.png"], "river_salmon.png")

# 5. fish_catfish (9 cubes — Mire Catfish with broad flat head & iconic whiskers!)
write_bbmodel("fish_catfish", [
    make_cube("head_flat",  [-2.05, -0.95,  2.20], [2.05, 0.85,  5.40], uv_region="head"),
    make_cube("body",       [-1.65, -1.15, -2.50], [1.65, 1.10,  2.40], uv_region="midbody"),
    make_cube("tail_base",  [-0.90, -0.75, -5.20], [0.90, 0.75, -2.35], uv_region="tailbase"),
    make_cube("tail_fin",   [-0.24, -1.55, -7.20], [0.24, 1.55, -5.05], uv_region="fin"),
    make_cube("dorsal_fin", [-0.18,  1.05, -0.20], [0.18, 2.05,  1.50], rot=[-15, 0, 0], origin=[0, 1.1, 0.7], uv_region="fin"),
    make_cube("fin_l",      [ 1.50, -0.70,  0.60], [3.20, -0.35, 2.00], rot=[0, -22, -10], origin=[1.6, -0.5, 1.8], uv_region="pec"),
    make_cube("fin_r",      [-3.20, -0.70,  0.60], [-1.50, -0.35, 2.00], rot=[0, 22, 10], origin=[-1.6, -0.5, 1.8], uv_region="pec"),
    make_cube("barbel_l",   [ 1.45, -0.45,  4.80], [3.65, -0.15, 5.15], rot=[0, -24, -8], origin=[1.6, -0.3, 5.0], uv_region="barbel"),
    make_cube("barbel_r",   [-3.65, -0.45,  4.80], [-1.45, -0.15, 5.15], rot=[0, 24, 8], origin=[-1.6, -0.3, 5.0], uv_region="barbel"),
], png_cache["mire_catfish.png"], "mire_catfish.png")

# 6. fish_flat (5 cubes — Sand Flounder flat seabed diamond)
write_bbmodel("fish_flat", [
    make_cube("body_center", [-2.20, -0.38, -2.50], [2.20, 0.38,  3.20], uv_region="flatbody"),
    make_cube("wing_l",      [ 1.90, -0.24, -1.80], [3.35, 0.24,  2.10], uv_region="pec"),
    make_cube("wing_r",      [-3.35, -0.24, -1.80], [-1.90, 0.24, 2.10], uv_region="pec"),
    make_cube("nose_cap",    [-1.25, -0.30,  3.05], [1.25, 0.30,  4.10], uv_region="flatnose"),
    make_cube("tail_fin",    [-1.35, -0.20, -4.30], [1.35, 0.20, -2.35], uv_region="fin"),
], png_cache["sand_flounder.png"], "sand_flounder.png")

# 7. fish_large_pelagic (8 cubes — Bluefin Tuna massive torpedo silhouette)
write_bbmodel("fish_large_pelagic", [
    make_cube("head",         [-1.85, -1.85,  3.80], [1.85, 1.85,  7.60], uv_region="head"),
    make_cube("body",         [-2.20, -2.45, -3.20], [2.20, 2.45,  4.00], uv_region="midbody"),
    make_cube("tail_base",    [-1.10, -1.20, -6.50], [1.10, 1.20, -3.00], uv_region="tailbase"),
    make_cube("tail_upper",   [-0.26,  0.20, -9.20], [0.26, 3.30, -6.30], rot=[18, 0, 0], origin=[0, 0.6, -6.4], uv_region="fin"),
    make_cube("tail_lower",   [-0.26, -3.30, -9.20], [0.26, -0.20, -6.30], rot=[-18, 0, 0], origin=[0, -0.6, -6.4], uv_region="fin"),
    make_cube("dorsal_fin",   [-0.22,  2.30, -1.80], [0.22, 4.10,  1.80], rot=[-16, 0, 0], origin=[0, 2.35, 0.5], uv_region="fin"),
    make_cube("fin_l",        [ 2.00, -1.00,  0.80], [4.60, -0.45, 2.90], rot=[0, -30, -14], origin=[2.1, -0.7, 2.6], uv_region="pec"),
    make_cube("fin_r",        [-4.60, -1.00,  0.80], [-2.00, -0.45, 2.90], rot=[0, 30, 14], origin=[-2.1, -0.7, 2.6], uv_region="pec"),
], png_cache["bluefin_tuna.png"], "bluefin_tuna.png")

# 8. fish_long (7 cubes — Great Barracuda, Northern Pike: elongated torpedo ambush predator!)
write_bbmodel("fish_long", [
    make_cube("head",       [-0.95, -0.95,  3.80], [0.95, 0.95,  7.50], uv_region="head"),
    make_cube("body",       [-1.08, -1.15, -3.50], [1.08, 1.15,  3.95], uv_region="midbody"),
    make_cube("tail_base",  [-0.64, -0.74, -6.40], [0.64, 0.74, -3.35], uv_region="tailbase"),
    make_cube("tail_fin",   [-0.20, -1.85, -8.80], [0.20, 1.85, -6.25], uv_region="fin"),
    make_cube("dorsal_fin", [-0.16,  1.05, -4.40], [0.16, 2.10, -1.35], rot=[-12, 0, 0], origin=[0, 1.10, -2.8], uv_region="fin"),
    make_cube("fin_l",      [ 0.98, -0.68,  1.20], [2.45, -0.34, 2.75], rot=[0, -28, -14], origin=[1.05, -0.5, 2.5], uv_region="pec"),
    make_cube("fin_r",      [-2.45, -0.68,  1.20], [-0.98, -0.34, 2.75], rot=[0, 28, 14], origin=[-1.05, -0.5, 2.5], uv_region="pec"),
], png_cache["great_barracuda.png"], "great_barracuda.png")

# 9. fish_ray (8 cubes — Spotted Eagle Ray: wide diamond wings + long slender whip tail!)
write_bbmodel("fish_ray", [
    make_cube("body_center", [-2.35, -0.52, -2.10], [2.35, 0.56,  3.50], uv_region="flatbody"),
    make_cube("snout",       [-1.30, -0.34,  3.35], [1.30, 0.30,  5.05], uv_region="flatnose"),
    make_cube("wing_in_l",   [ 2.10, -0.32, -1.65], [5.55, 0.30,  2.35], rot=[0, -14, 0], origin=[2.2, 0.0, 0.4], uv_region="flatnose"),
    make_cube("wing_in_r",   [-5.55, -0.32, -1.65], [-2.10, 0.30, 2.35], rot=[0,  14, 0], origin=[-2.2, 0.0, 0.4], uv_region="flatnose"),
    make_cube("wing_tip_l",  [ 5.10, -0.18, -1.45], [8.35, 0.18,  0.95], rot=[0, -24, 0], origin=[5.3, 0.0, -0.2], uv_region="flatnose"),
    make_cube("wing_tip_r",  [-8.35, -0.18, -1.45], [-5.10, 0.18, 0.95], rot=[0,  24, 0], origin=[-5.3, 0.0, -0.2], uv_region="flatnose"),
    make_cube("pelvic_base", [-1.35, -0.24, -3.55], [1.35, 0.24, -1.95], uv_region="flatnose"),
    make_cube("whip_tail",   [-0.22, -0.20, -10.40], [0.22, 0.20, -3.40], uv_region="barbel"),
], png_cache["spotted_eagle_ray.png"], "spotted_eagle_ray.png")

# Sync all generated .bbmodel & .png files into build/debug, build/release, and wiki/public/models/fish!
SYNC_TARGETS = [
    os.path.join("build", "debug", "assets", "models", "fish"),
    os.path.join("build", "release", "assets", "models", "fish"),
    os.path.join("wiki", "public", "models", "fish"),
]
for dst_dir in SYNC_TARGETS:
    if os.path.isdir(os.path.dirname(dst_dir)):
        os.makedirs(dst_dir, exist_ok=True)
        for fn in os.listdir(OUT_DIR):
            if fn.endswith(".bbmodel") or fn.endswith(".png"):
                shutil.copy2(os.path.join(OUT_DIR, fn), os.path.join(dst_dir, fn))
        print(f"Synced fish assets -> {dst_dir}")
