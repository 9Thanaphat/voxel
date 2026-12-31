"""Generate all Character Creator 3D & 2D assets deterministically (pure Python, zero PIL):
  1. assets/models/player_female.bbmodel  : Sculpted proportional Low-Poly female rig (12 bones, 21 anims, 64x64 UV)
  2. assets/models/hair/hair_1..8.bbmodel : 8 attachable 3D Low-Poly hairstyles parented to 'head' bone + hair_tex.png
  3. assets/textures/character/*.png      : 7-layer 64x64 RGBA 2D skin & clothing layers matching player.bbmodel UV

Syncs all generated files to assets/, build/debug/assets/, and build/release/assets/.
"""
from pathlib import Path
import copy
import json
import math
import random
import struct
import uuid
import zlib


class Image:
    def __init__(self, w: int, h: int, fill=(0, 0, 0, 0)):
        self.w = w
        self.h = h
        self.px = [[fill] * w for _ in range(h)]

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

    def fill_rect(self, x0: int, y0: int, x1: int, y1: int, rgba, jit: int = 0, rng=None):
        for y in range(y0, y1):
            for x in range(x0, x1):
                j = rng.randint(-jit, jit) if (rng and jit > 0) else 0
                self.put(x, y, (rgba[0] + j, rgba[1] + j, rgba[2] + j, rgba[3] if len(rgba) > 3 else 255))

    def save(self, path: Path):
        raw = b"".join(b"\x00" + bytes(v for p in row for v in p) for row in self.px)

        def chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

        png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 6, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png)


# =============================================================================
# 1. SCULPTED PROPORTIONAL FEMALE RIG (Choice 2A: Vintage Story / Hytale style)
#    Exact same 12 bones, 21 animations, and 64x64 UV map as player.bbmodel!
# =============================================================================
def generate_female_rig(src_male_path: Path, out_paths: list[Path]):
    doc = json.loads(src_male_path.read_text(encoding="utf-8"))
    fem = copy.deepcopy(doc)
    fem["name"] = "player_female"
    fem["model_identifier"] = "geometry.player_female"

    # Update bone pivot origins so slimmer shoulders & arms attach flush with ZERO gaps!
    group_origins = {
        "arm_upper_r": [4.55, 21.1, 0.0],
        "arm_lower_r": [4.65, 16.5, 0.0],
        "arm_upper_l": [-4.55, 21.1, 0.0],
        "arm_lower_l": [-4.65, 16.5, 0.0],
        "leg_upper_r": [1.85, 12.0, 0.0],
        "leg_lower_r": [1.85, 6.0, 0.0],
        "leg_upper_l": [-1.85, 12.0, 0.0],
        "leg_lower_l": [-1.85, 6.0, 0.0],
    }
    torso_group_uuid = None
    for g in fem.get("groups", []):
        name = g.get("name", "")
        if name in group_origins:
            g["origin"] = group_origins[name]
        if name == "torso":
            torso_group_uuid = g.get("uuid")

    # Sculpt proportional female body cubes while keeping 100% identical UV rects!
    cube_dims = {
        # Graceful hips / pelvis (slightly curved wider hips vs slim waist)
        "pelvis_cube":      ([-3.75, 11.9, -2.0], [ 3.75, 15.6,  2.0], [ 0.0,  13.8, 0.0]),
        # Slimmer shoulders & tapered waist upper torso (6.8px wide vs male 8.0px)
        "torso_cube":       ([-3.40, 15.5, -1.95],[ 3.40, 22.4,  1.95],[ 0.0,  19.0, 0.0]),
        # Slightly softer feminine head silhouette (fits all 8 3D hairstyles cleanly!)
        "head_cube":        ([-3.40, 22.5, -3.40],[ 3.40, 29.3,  3.40],[ 0.0,  25.9, 0.0]),
        # Slim 2.4px arms sitting flush against 3.4px shoulders!
        "arm_upper_r_cube": ([ 3.40, 16.3, -1.25],[ 5.80, 21.6,  1.25],[ 4.55, 19.0, 0.0]),
        "arm_lower_r_cube": ([ 3.50, 11.2, -1.18],[ 5.75, 16.6,  1.18],[ 4.65, 13.9, 0.0]),
        "arm_upper_l_cube": ([-5.80, 16.3, -1.25],[-3.40, 21.6,  1.25],[-4.55, 19.0, 0.0]),
        "arm_lower_l_cube": ([-5.75, 11.2, -1.18],[-3.50, 16.6,  1.18],[-4.65, 13.9, 0.0]),
        # Refined legs tapering naturally from hips to ankles
        "leg_upper_r_cube": ([ 0.08,  5.9, -1.80],[ 3.65, 12.1,  1.80],[ 1.85,  9.0, 0.0]),
        "leg_lower_r_cube": ([ 0.28,  0.0, -1.60],[ 3.35,  6.0,  1.60],[ 1.85,  3.0, 0.0]),
        "leg_upper_l_cube": ([-3.65,  5.9, -1.80],[-0.08, 12.1,  1.80],[-1.85,  9.0, 0.0]),
        "leg_lower_l_cube": ([-3.35,  0.0, -1.60],[-0.28,  6.0,  1.60],[-1.85,  3.0, 0.0]),
    }
    for el in fem.get("elements", []):
        name = el.get("name", "")
        if name in cube_dims:
            frm, to, org = cube_dims[name]
            el["from"] = frm
            el["to"] = to
            el["origin"] = org

    # Subtle Low-Poly angled chest contour cube parented to 'torso' (uses torso north/side UV cleanly!)
    bust_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, "player_female:bust_contour"))
    bust_cube = {
        "name": "torso_bust_cube",
        "uuid": bust_uuid,
        "box_uv": False,
        "from": [-3.05, 18.4, -2.75],
        "to":   [ 3.05, 21.1, -1.60],
        "origin": [0.0, 19.8, -1.95],
        "rotation": [14.0, 0.0, 0.0],
        "inflate": 0.0,
        "faces": {
            "north": {"uv": [1, 1, 7, 4],   "texture": 0},
            "east":  {"uv": [16, 1, 18, 4], "texture": 0},
            "south": {"uv": [1, 1, 7, 4],   "texture": 0},
            "west":  {"uv": [21, 1, 23, 4], "texture": 0},
            "up":    {"uv": [1, 0, 7, 2],   "texture": 0},
            "down":  {"uv": [1, 3, 7, 5],   "texture": 0},
        },
        "type": "cube",
    }
    fem["elements"].append(bust_cube)

    def attach_to_outliner(nodes):
        for n in nodes:
            if isinstance(n, dict):
                if n.get("uuid") == torso_group_uuid:
                    n.setdefault("children", []).append(bust_uuid)
                    return True
                if attach_to_outliner(n.get("children", [])):
                    return True
        return False

    attach_to_outliner(fem.get("outliner", []))
    text = json.dumps(fem, indent=2)
    for p in out_paths:
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")


# =============================================================================
# 2. 8 ATTACHABLE 3D HAIRSTYLES (assets/models/hair/hair_1..8.bbmodel + hair_tex.png)
#    Coordinates match player.bbmodel head_cube [-3.5..3.5, 22.5..29.5, -3.5..3.5]
#    with bone origin [0, 22.5, 0] -> -Z = Front face, +Z = Back of head!
# =============================================================================
def make_hair_cube(name, frm, to, rot=(0, 0, 0), origin=None, uv=(0, 0, 16, 16)):
    if origin is None:
        origin = [(frm[i] + to[i]) * 0.5 for i in range(3)]
    u = list(uv)
    return {
        "name": name,
        "uuid": str(uuid.uuid5(uuid.NAMESPACE_DNS, f"hair:{name}:{frm}:{to}:{rot}")),
        "box_uv": False,
        "from": [round(float(v), 3) for v in frm],
        "to":   [round(float(v), 3) for v in to],
        "origin": [round(float(v), 3) for v in origin],
        "rotation": [round(float(v), 2) for v in rot],
        "inflate": 0.0,
        "faces": {
            "north": {"uv": u, "texture": 0},
            "east":  {"uv": u, "texture": 0},
            "south": {"uv": u, "texture": 0},
            "west":  {"uv": u, "texture": 0},
            "up":    {"uv": u, "texture": 0},
            "down":  {"uv": u, "texture": 0},
        },
    }


def write_hair_bbmodel(path: Path, name: str, cubes: list):
    grp_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"{name}:hair"))
    doc = {
        "meta": {"format_version": "5.0", "model_format": "free", "box_uv": False},
        "name": name,
        "model_identifier": name,
        "resolution": {"width": 32, "height": 32},
        "elements": cubes,
        "groups": [
            {"name": "hair", "uuid": grp_uuid, "origin": [0.0, 22.5, 0.0], "rotation": [0, 0, 0], "visibility": True}
        ],
        "outliner": [
            {"name": "hair", "uuid": grp_uuid, "isOpen": True, "children": [c["uuid"] for c in cubes]}
        ],
        "textures": [
            {"name": "hair_tex", "id": "0", "width": 32, "height": 32, "uv_width": 32, "uv_height": 32, "visible": True}
        ],
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, indent=2), encoding="utf-8")


def build_hair_texture() -> Image:
    """Neutral light-gray vertical hair strand pixel-art texture (32x32) for clean GPU u_TintColor tinting!
    Left half (0..23): vertical strand shading; Right strip (24..31): subtle dark tie/band accent."""
    rng = random.Random(701)
    img = Image(32, 32, (210, 210, 210, 255))
    for x in range(24):
        strand_bias = ((x * 5) % 4) * 14 - 18
        for y in range(32):
            v_grad = int(218 - (y / 31.0) * 34)
            v = max(135, min(248, v_grad + strand_bias + rng.randint(-10, 10)))
            img.put(x, y, (v, v, v, 255))
    for x in range(24, 32):
        for y in range(32):
            v = 92 + rng.randint(-10, 10)
            img.put(x, y, (v, v, v, 255))
    return img


def build_all_3d_hairs() -> dict[str, list]:
    uv_main = [0, 0, 23, 31]
    uv_band = [24, 0, 31, 31]

    # Reusable skullcap shell sitting +0.42px proud of head_cube [-3.5..3.5, 22.5..29.5, -3.5..3.5]
    def skullcap(back_bottom=24.0, side_bottom=25.4, top_h=30.35):
        return [
            make_hair_cube("cap_top",   [-3.95, 28.5, -3.95], [ 3.95, top_h,  3.95], uv=uv_main),
            make_hair_cube("cap_back",  [-3.95, back_bottom, 2.75], [ 3.95, 29.9,  4.05], uv=uv_main),
            make_hair_cube("cap_left",  [-4.05, side_bottom,-2.20], [-2.95, 29.9,  3.95], uv=uv_main),
            make_hair_cube("cap_right", [ 2.95, side_bottom,-2.20], [ 4.05, 29.9,  3.95], uv=uv_main),
        ]

    hairs = {}

    # 1. Short Crop / Classic
    hairs["hair_1"] = skullcap(24.2, 26.2, 30.35) + [
        make_hair_cube("bang_c", [-3.85, 27.6, -4.08], [ 3.85, 29.8, -2.95], uv=uv_main),
        make_hair_cube("bang_l", [-3.85, 26.9, -4.12], [-1.20, 28.2, -3.20], rot=(0, 0, -5), uv=uv_main),
        make_hair_cube("bang_r", [ 1.60, 27.1, -4.12], [ 3.85, 28.3, -3.20], rot=(0, 0,  4), uv=uv_main),
    ]

    # 2. Spiky Adventurer
    hairs["hair_2"] = skullcap(24.4, 26.2, 30.4) + [
        make_hair_cube("bang_sp",  [-3.85, 27.8, -4.10], [ 3.85, 29.9, -3.00], uv=uv_main),
        make_hair_cube("spike_0",  [-1.2, 29.2, -2.8], [ 1.2, 32.0, -0.4], rot=(-22, 0,   4), origin=(0, 29.5, -1.6), uv=uv_main),
        make_hair_cube("spike_1",  [-3.2, 29.0, -2.2], [-0.9, 31.6,  0.2], rot=(-14, 0,  18), origin=(-2, 29.4, -1.0), uv=uv_main),
        make_hair_cube("spike_2",  [ 0.9, 29.0, -2.0], [ 3.2, 31.5,  0.4], rot=(-12, 0, -18), origin=( 2, 29.4, -0.8), uv=uv_main),
        make_hair_cube("spike_3",  [-1.4, 29.0,  0.4], [ 1.4, 31.8,  2.8], rot=( 20, 0,  -6), origin=(0, 29.5,  1.6), uv=uv_main),
        make_hair_cube("spike_4",  [-3.3, 28.8,  0.8], [-1.0, 31.2,  3.2], rot=( 16, 0,  16), origin=(-2, 29.3,  2.0), uv=uv_main),
        make_hair_cube("spike_5",  [ 1.0, 28.8,  0.8], [ 3.3, 31.2,  3.2], rot=( 16, 0, -16), origin=( 2, 29.3,  2.0), uv=uv_main),
        make_hair_cube("nape_sp",  [-2.8, 23.4,  3.2], [ 2.8, 25.4,  4.4], rot=( 18, 0,   0), origin=(0, 24.5,  3.6), uv=uv_main),
    ]

    # 3. Messy Side Fringe
    hairs["hair_3"] = skullcap(23.5, 25.0, 30.5) + [
        make_hair_cube("fringe_1", [-3.95, 27.3, -4.18], [ 3.95, 29.9, -2.95], uv=uv_main),
        make_hair_cube("fringe_2", [-3.95, 26.0, -4.24], [ 0.85, 28.4, -3.20], rot=(0, 0, -14), origin=(-1.5, 27.8, -3.7), uv=uv_main),
        make_hair_cube("fringe_3", [ 1.40, 26.8, -4.18], [ 4.00, 28.5, -3.20], rot=(0, 0,  10), origin=( 2.6, 27.8, -3.7), uv=uv_main),
        make_hair_cube("tuft_top", [-2.20, 29.6, -2.00], [ 2.60, 31.1,  2.20], rot=(0, 8,  -8), uv=uv_main),
        make_hair_cube("side_l",   [-4.15, 23.8, -3.40], [-3.05, 27.2, -1.00], uv=uv_main),
        make_hair_cube("side_r",   [ 3.05, 24.6, -3.20], [ 4.12, 27.2, -1.00], uv=uv_main),
    ]

    # 4. Bob Cut (chin/shoulder-length curved bob framing the face!)
    hairs["hair_4"] = skullcap(21.4, 21.8, 30.45) + [
        make_hair_cube("bob_bang", [-3.95, 27.6, -4.12], [ 3.95, 29.9, -2.95], uv=uv_main),
        make_hair_cube("bob_l",    [-4.18, 21.4, -3.55], [-2.95, 28.2,  3.95], rot=(0, 0,  4), origin=(-3.6, 28.0, 0), uv=uv_main),
        make_hair_cube("bob_r",    [ 2.95, 21.4, -3.55], [ 4.18, 28.2,  3.95], rot=(0, 0, -4), origin=( 3.6, 28.0, 0), uv=uv_main),
        make_hair_cube("bob_back", [-4.05, 21.2,  2.95], [ 4.05, 26.0,  4.25], rot=(6, 0,  0), origin=( 0.0, 25.5, 3.6), uv=uv_main),
    ]

    # 5. Long Flowing (cascades smoothly down the back + front cheek strands!)
    hairs["hair_5"] = skullcap(22.0, 22.8, 30.45) + [
        make_hair_cube("long_bang_l", [-3.95, 27.2, -4.15], [-0.40, 29.9, -2.95], rot=(0, 0, -8), origin=(-2.0, 28.8, -3.6), uv=uv_main),
        make_hair_cube("long_bang_r", [ 0.40, 27.2, -4.15], [ 3.95, 29.9, -2.95], rot=(0, 0,  8), origin=( 2.0, 28.8, -3.6), uv=uv_main),
        make_hair_cube("cheek_l",     [-4.12, 20.6, -3.55], [-2.98, 28.0, -1.30], uv=uv_main),
        make_hair_cube("cheek_r",     [ 2.98, 20.6, -3.55], [ 4.12, 28.0, -1.30], uv=uv_main),
        make_hair_cube("flow_upper",  [-4.05, 19.0,  2.85], [ 4.05, 26.5,  4.35], rot=(8, 0, 0), origin=(0, 26.0, 3.6), uv=uv_main),
        make_hair_cube("flow_lower",  [-3.65, 14.8,  3.35], [ 3.65, 20.2,  4.65], rot=(12, 0, 0), origin=(0, 20.0, 4.0), uv=uv_main),
    ]

    # 6. High Ponytail (sleek pulled-back crown + tie band + swinging ponytail!)
    hairs["hair_6"] = skullcap(24.0, 25.8, 30.35) + [
        make_hair_cube("pony_bang",  [-3.90, 27.8, -4.08], [ 3.90, 29.8, -2.95], uv=uv_main),
        make_hair_cube("pony_band",  [-1.25, 27.2,  3.60], [ 1.25, 29.0,  4.75], uv=uv_band),
        make_hair_cube("pony_upper", [-1.65, 23.0,  4.20], [ 1.65, 28.8,  6.20], rot=(16, 0, 0), origin=(0, 28.2, 4.5), uv=uv_main),
        make_hair_cube("pony_tail",  [-1.35, 18.2,  5.00], [ 1.35, 23.8,  6.70], rot=(22, 0, 0), origin=(0, 23.5, 5.5), uv=uv_main),
    ]

    # 7. Twin Pigtails / Braids
    hairs["hair_7"] = skullcap(24.2, 25.4, 30.40) + [
        make_hair_cube("twin_bang",  [-3.90, 27.6, -4.12], [ 3.90, 29.9, -2.95], uv=uv_main),
        make_hair_cube("tie_l",      [-4.90, 26.2,  0.20], [-3.75, 27.8,  1.80], uv=uv_band),
        make_hair_cube("tie_r",      [ 3.75, 26.2,  0.20], [ 4.90, 27.8,  1.80], uv=uv_band),
        make_hair_cube("tail_l_hi",  [-5.95, 22.0,  0.00], [-4.25, 27.5,  2.10], rot=(4, 0,  14), origin=(-4.4, 27.0, 1.0), uv=uv_main),
        make_hair_cube("tail_l_lo",  [-6.35, 18.4,  0.30], [-4.75, 22.8,  2.00], rot=(8, 0,  10), origin=(-5.2, 22.5, 1.0), uv=uv_main),
        make_hair_cube("tail_r_hi",  [ 4.25, 22.0,  0.00], [ 5.95, 27.5,  2.10], rot=(4, 0, -14), origin=( 4.4, 27.0, 1.0), uv=uv_main),
        make_hair_cube("tail_r_lo",  [ 4.75, 18.4,  0.30], [ 6.35, 22.8,  2.00], rot=(8, 0, -10), origin=( 5.2, 22.5, 1.0), uv=uv_main),
    ]

    # 8. Samurai Top Knot / Bun
    hairs["hair_8"] = skullcap(24.6, 26.4, 30.30) + [
        make_hair_cube("knot_front", [-3.85, 28.0, -4.05], [ 3.85, 29.8, -2.95], uv=uv_main),
        make_hair_cube("knot_band",  [-1.30, 30.0, -0.60], [ 1.30, 31.1,  1.80], uv=uv_band),
        make_hair_cube("knot_bun",   [-1.85, 30.8, -1.00], [ 1.85, 33.0,  2.30], rot=(10, 0, 0), origin=(0, 30.8, 0.6), uv=uv_main),
        make_hair_cube("knot_tail",  [-1.10, 29.6,  1.60], [ 1.10, 32.2,  3.60], rot=(26, 0, 0), origin=(0, 31.4, 1.8), uv=uv_main),
    ]

    return hairs


# =============================================================================
# 3. 2D COMPOSABLE CHARACTER LAYERS (64x64 RGBA matching player.bbmodel UV!)
#    UV Regions:
#      torso_cube  : N[0..8,0..7] S[8..16,0..7] E[16..21,0..7] W[21..26,0..7] U[26..34,0..5] D[34..42,0..5]
#      head_cube   : N[0..7,8..15] S[7..14,8..15] E[14..21,8..15] W[21..28,8..15] U[28..35,8..15] D[35..42,8..15]
#      leg_upper_r : [0..24, 16..23]   leg_upper_l : [25..49, 16..23]
#      arm_upper_r : [0..24, 24..30]   arm_lower_r : [25..43, 24..30]
#      arm_upper_l : [0..24, 31..37]   arm_lower_l : [25..43, 31..37]
#      leg_lower_r : [0..24, 38..44]   leg_lower_l : [25..49, 38..44]
#      pelvis_cube : [0..40, 45..49]
# =============================================================================
def fill_cloth(img: Image, x0: int, y0: int, x1: int, y1: int, base_v: int, rng, jit: int = 10, seam_edge: bool = True):
    """Fill a UV patch with neutral grayscale cloth weave (tinted by CharacterCompositor on CPU)."""
    for y in range(y0, y1):
        for x in range(x0, x1):
            v = base_v + rng.randint(-jit, jit)
            if seam_edge and (y == y0 or y == y1 - 1):
                v -= 16
            v = max(125, min(246, v))
            img.put(x, y, (v, v, v, 255))


def build_base_skin() -> Image:
    """Layer 0: Neutral grayscale shaded skin across every body UV face (tinted by Skin Tone palette!)."""
    rng = random.Random(800)
    img = Image(64, 64, (0, 0, 0, 0))
    # Torso (0..42, 0..7)
    fill_cloth(img, 0, 0, 42, 7, 224, rng, jit=6, seam_edge=False)
    # Subtle chest/clavicle shading on torso front (0..8, 0..7)
    img.fill_rect(1, 0, 7, 1, (206, 206, 206, 255))
    img.fill_rect(0, 6, 8, 7, (204, 204, 204, 255))
    # Head (0..42, 8..15)
    fill_cloth(img, 0, 8, 42, 15, 232, rng, jit=5, seam_edge=False)
    # Subtle cheek warmth & chin shadow on face [0..7, 8..15]
    img.fill_rect(0, 14, 7, 15, (210, 210, 210, 255))
    # Legs upper (R: 0..24, L: 25..49, y=16..23)
    fill_cloth(img, 0, 16, 24, 23, 220, rng, jit=6, seam_edge=False)
    fill_cloth(img, 25, 16, 49, 23, 220, rng, jit=6, seam_edge=False)
    # Arms upper & lower (R: y=24..30, L: y=31..37)
    fill_cloth(img, 0, 24, 43, 30, 226, rng, jit=6, seam_edge=False)
    fill_cloth(img, 0, 31, 43, 37, 226, rng, jit=6, seam_edge=False)
    # Legs lower (R: 0..24, L: 25..49, y=38..44)
    fill_cloth(img, 0, 38, 24, 44, 216, rng, jit=6, seam_edge=False)
    fill_cloth(img, 25, 38, 49, 44, 216, rng, jit=6, seam_edge=False)
    # Pelvis (0..40, 45..49)
    fill_cloth(img, 0, 45, 40, 49, 214, rng, jit=6, seam_edge=False)
    return img


def build_eyes_layers() -> dict[str, Image]:
    """Layer 1: 4 Face & Eye styles on head_cube north [0..7, 8..15].
    Special color-key markers replaced cleanly by CharacterCompositor:
      - Pure Green   (0, 255, 0, 255)   -> character's Eye Color!
      - Pure Magenta (255, 0, 255, 255) -> character's Hair Color (for Eyebrows)!
    """
    EYE = (0, 255, 0, 255)
    BROW = (255, 0, 255, 255)
    WHITE = (244, 244, 248, 255)
    LASH = (34, 30, 34, 255)
    MOUTH = (168, 118, 108, 215)
    BLUSH = (224, 140, 140, 95)

    out = {}
    # 0: Classic Calm (crisp 2px eyes + clean eyebrows + subtle mouth)
    im0 = Image(64, 64)
    im0.put(1, 10, BROW); im0.put(2, 10, BROW)
    im0.put(4, 10, BROW); im0.put(5, 10, BROW)
    im0.put(1, 11, WHITE); im0.put(2, 11, EYE)
    im0.put(4, 11, EYE);   im0.put(5, 11, WHITE)
    im0.put(2, 13, MOUTH); im0.put(3, 13, MOUTH); im0.put(4, 13, MOUTH)
    out["eyes_0"] = im0

    # 1: Sharp / Stern (focused brow angle + crisp pupil + determined mouth)
    im1 = Image(64, 64)
    im1.put(1, 10, BROW); im1.put(2, 10, BROW)
    im1.put(4, 10, BROW); im1.put(5, 10, BROW)
    im1.put(1, 11, EYE);  im1.put(2, 11, LASH)
    im1.put(4, 11, LASH); im1.put(5, 11, EYE)
    im1.put(2, 13, (148, 104, 96, 225)); im1.put(3, 13, (148, 104, 96, 225)); im1.put(4, 13, (148, 104, 96, 225))
    out["eyes_1"] = im1

    # 2: Soft / Expressive (gentle lashes + bright sclera + subtle rosy cheeks)
    im2 = Image(64, 64)
    im2.put(1, 10, BROW); im2.put(2, 10, BROW)
    im2.put(4, 10, BROW); im2.put(5, 10, BROW)
    im2.put(0, 11, LASH); im2.put(1, 11, EYE);  im2.put(2, 11, WHITE)
    im2.put(4, 11, WHITE); im2.put(5, 11, EYE); im2.put(6, 11, LASH)
    im2.put(1, 12, BLUSH); im2.put(5, 12, BLUSH)
    im2.put(2, 13, (196, 124, 124, 220)); im2.put(3, 13, (196, 124, 124, 220)); im2.put(4, 13, (196, 124, 124, 220))
    out["eyes_2"] = im2

    # 3: Warm Smile (cheerful bright eyes + warm grin)
    im3 = Image(64, 64)
    im3.put(1, 9, BROW); im3.put(2, 9, BROW)
    im3.put(4, 9, BROW); im3.put(5, 9, BROW)
    im3.put(1, 11, WHITE); im3.put(2, 11, EYE)
    im3.put(4, 11, EYE);   im3.put(5, 11, WHITE)
    im3.put(2, 13, (238, 232, 224, 230)); im3.put(3, 13, (238, 232, 224, 230)); im3.put(4, 13, (238, 232, 224, 230))
    im3.put(1, 12, BLUSH); im3.put(5, 12, BLUSH)
    out["eyes_3"] = im3
    return out


def build_undergarments() -> dict[str, Image]:
    """Layer 2: Modest neutral linen base undergarments (shown only if Top/Bottom is 'None')."""
    rng = random.Random(810)
    male = Image(64, 64)
    # Linen shorts on pelvis + upper thigh
    male.fill_rect(0, 45, 40, 49, (196, 190, 178, 255), jit=6, rng=rng)
    male.fill_rect(0, 16, 16, 19, (196, 190, 178, 255), jit=6, rng=rng)
    male.fill_rect(25, 16, 41, 19, (196, 190, 178, 255), jit=6, rng=rng)

    fem = Image(64, 64)
    fem.fill_rect(0, 45, 40, 49, (206, 200, 192, 255), jit=5, rng=rng)
    fem.fill_rect(0, 16, 16, 18, (206, 200, 192, 255), jit=5, rng=rng)
    fem.fill_rect(25, 16, 41, 18, (206, 200, 192, 255), jit=5, rng=rng)
    # Modest bandeau/tank wrap on torso
    fem.fill_rect(0, 2, 26, 5, (206, 200, 192, 255), jit=5, rng=rng)
    return {"under_male": male, "under_female": fem}


def build_bottoms_layers() -> dict[str, Image]:
    """Layer 3: 5 Bottom styles (bottom_1..5, grayscale-tintable)."""
    out = {}
    # 1: Explorer Trousers (full pelvis + upper legs + upper half of lower legs)
    rng = random.Random(821)
    im = Image(64, 64)
    fill_cloth(im, 0, 45, 40, 49, 212, rng)
    fill_cloth(im, 0, 16, 24, 23, 214, rng)
    fill_cloth(im, 25, 16, 49, 23, 214, rng)
    fill_cloth(im, 0, 38, 16, 43, 204, rng)
    fill_cloth(im, 25, 38, 41, 43, 204, rng)
    out["bottom_1"] = im

    # 2: Cargo Shorts (pelvis + upper half of thighs with side pocket trim!)
    rng = random.Random(822)
    im = Image(64, 64)
    fill_cloth(im, 0, 45, 40, 49, 218, rng)
    fill_cloth(im, 0, 16, 24, 20, 218, rng)
    fill_cloth(im, 25, 16, 49, 20, 218, rng)
    # Cargo pocket flap accents on east/west thigh faces
    im.fill_rect(8, 17, 12, 19, (186, 186, 186, 255))
    im.fill_rect(37, 17, 41, 19, (186, 186, 186, 255))
    out["bottom_2"] = im

    # 3: Pioneer Skirt / Kilt (pleated vertical-stripe weave on pelvis + upper thighs!)
    rng = random.Random(823)
    im = Image(64, 64)
    for y in range(45, 49):
        for x in range(40):
            pleat = -20 if (x % 2 == 0) else 10
            v = max(140, min(244, 214 + pleat + rng.randint(-6, 6)))
            im.put(x, y, (v, v, v, 255))
    for lx0 in (0, 25):
        for y in range(16, 21):
            for x in range(lx0, lx0 + 16):
                pleat = -18 if ((x - lx0) % 2 == 0) else 10
                v = max(140, min(244, 216 + pleat + rng.randint(-6, 6)))
                if y == 20:
                    v -= 18  # Skirt hem shadow
                im.put(x, y, (v, v, v, 255))
    out["bottom_3"] = im

    # 4: Linen Leggings (fitted smooth fabric all the way down to ankle)
    rng = random.Random(824)
    im = Image(64, 64)
    fill_cloth(im, 0, 45, 40, 49, 224, rng, jit=5, seam_edge=False)
    fill_cloth(im, 0, 16, 24, 23, 224, rng, jit=5, seam_edge=False)
    fill_cloth(im, 25, 16, 49, 23, 224, rng, jit=5, seam_edge=False)
    fill_cloth(im, 0, 38, 16, 43, 218, rng, jit=5, seam_edge=False)
    fill_cloth(im, 25, 38, 41, 43, 218, rng, jit=5, seam_edge=False)
    out["bottom_4"] = im

    # 5: Rolled Worker Pants (full trousers with lighter rolled-up cuffs at mid-calf!)
    rng = random.Random(825)
    im = Image(64, 64)
    fill_cloth(im, 0, 45, 40, 49, 206, rng)
    fill_cloth(im, 0, 16, 24, 23, 208, rng)
    fill_cloth(im, 25, 16, 49, 23, 208, rng)
    fill_cloth(im, 0, 38, 16, 41, 202, rng)
    fill_cloth(im, 25, 38, 41, 41, 202, rng)
    # Bright rolled cuffs
    im.fill_rect(0, 41, 16, 42, (238, 238, 238, 255))
    im.fill_rect(25, 41, 41, 42, (238, 238, 238, 255))
    out["bottom_5"] = im
    return out


def build_tops_layers() -> dict[str, Image]:
    """Layer 4: 6 Top styles (top_1..6, grayscale-tintable)."""
    out = {}

    # 1: Adventurer Tunic (full torso + upper arms + subtle collar V-slit)
    rng = random.Random(831)
    im = Image(64, 64)
    fill_cloth(im, 0, 0, 42, 7, 218, rng)
    fill_cloth(im, 0, 24, 24, 30, 214, rng)
    fill_cloth(im, 0, 31, 24, 37, 214, rng)
    # Open V-neck collar showing skin + laced placket
    im.put(3, 0, (0, 0, 0, 0)); im.put(4, 0, (0, 0, 0, 0))
    im.put(3, 1, (148, 148, 148, 255)); im.put(4, 1, (148, 148, 148, 255))
    im.put(3, 2, (160, 160, 160, 255)); im.put(4, 2, (160, 160, 160, 255))
    # Tunic hem overlapping top row of pelvis
    fill_cloth(im, 0, 45, 24, 46, 206, rng, jit=6, seam_edge=False)
    out["top_1"] = im

    # 2: Short-Sleeve Tee (torso + upper half of upper arms)
    rng = random.Random(832)
    im = Image(64, 64)
    fill_cloth(im, 0, 0, 42, 7, 226, rng, jit=7)
    fill_cloth(im, 0, 24, 24, 28, 222, rng, jit=7)
    fill_cloth(im, 0, 31, 24, 35, 222, rng, jit=7)
    # Crew-neck opening
    im.put(3, 0, (0, 0, 0, 0)); im.put(4, 0, (0, 0, 0, 0))
    out["top_2"] = im

    # 3: Sleeveless Explorer Vest (torso only, open shoulders & arms!)
    rng = random.Random(833)
    im = Image(64, 64)
    fill_cloth(im, 0, 0, 42, 7, 216, rng, jit=8)
    # Deep scoop neck & center buttons
    im.fill_rect(2, 0, 6, 1, (0, 0, 0, 0))
    for by in (2, 4, 6):
        im.put(4, by, (150, 150, 150, 255))
    out["top_3"] = im

    # 4: Long-Sleeve Flannel / Ranger Shirt (plaid weave on torso + full arms down to wrists!)
    rng = random.Random(834)
    im = Image(64, 64)
    for y in range(7):
        for x in range(42):
            plaid = -26 if (x % 3 == 0 or y % 3 == 0) else 12
            v = max(135, min(245, 216 + plaid + rng.randint(-6, 6)))
            im.put(x, y, (v, v, v, 255))
    for ay in (24, 31):
        for y in range(ay, ay + 6):
            for x in range(24):
                plaid = -22 if (x % 3 == 0 or (y - ay) % 3 == 0) else 10
                v = max(135, min(245, 212 + plaid + rng.randint(-6, 6)))
                im.put(x, y, (v, v, v, 255))
        # Forearm sleeves leaving hands bare (y = ay..ay+4 on arm_lower 25..37)
        for y in range(ay, ay + 4):
            for x in range(25, 37):
                plaid = -20 if (x % 3 == 0 or (y - ay) % 2 == 0) else 10
                v = max(135, min(245, 208 + plaid + rng.randint(-6, 6)))
                im.put(x, y, (v, v, v, 255))
    im.put(3, 0, (0, 0, 0, 0)); im.put(4, 0, (0, 0, 0, 0))
    out["top_4"] = im

    # 5: Hooded Travel Jacket (darker collared outer coat + lighter inner shirt strip + full sleeves!)
    rng = random.Random(835)
    im = Image(64, 64)
    fill_cloth(im, 0, 0, 42, 7, 212, rng, jit=8)
    # Lighter inner shirt center front panel (x=3..5)
    im.fill_rect(3, 1, 5, 7, (242, 242, 242, 255))
    im.put(3, 0, (0, 0, 0, 0)); im.put(4, 0, (0, 0, 0, 0))
    # Back hood drape
    im.fill_rect(9, 0, 15, 3, (186, 186, 186, 255), jit=6, rng=rng)
    # Full jacket sleeves
    fill_cloth(im, 0, 24, 24, 30, 208, rng, jit=7)
    fill_cloth(im, 25, 24, 37, 28, 202, rng, jit=7)
    fill_cloth(im, 0, 31, 24, 37, 208, rng, jit=7)
    fill_cloth(im, 25, 31, 37, 35, 202, rng, jit=7)
    fill_cloth(im, 0, 45, 24, 46, 204, rng, jit=5, seam_edge=False)
    out["top_5"] = im

    # 6: Leather Survival Jerkin (quilted shoulder pads + laced vest over linen sleeves!)
    rng = random.Random(836)
    im = Image(64, 64)
    fill_cloth(im, 0, 0, 42, 7, 198, rng, jit=9)
    # Cross-stitch leather lacing down center front
    for y in range(1, 6):
        im.put(3, y, (238, 232, 220, 255) if (y % 2 == 0) else (154, 154, 154, 255))
        im.put(4, y, (154, 154, 154, 255) if (y % 2 == 0) else (238, 232, 220, 255))
    # Cream linen undersleeves (non-tinted warm off-white contrasting with tinted jerkin!)
    im.fill_rect(0, 24, 24, 29, (232, 224, 206, 255), jit=6, rng=rng)
    im.fill_rect(0, 31, 24, 36, (232, 224, 206, 255), jit=6, rng=rng)
    # Shoulder caps in jerkin cloth
    fill_cloth(im, 0, 24, 24, 26, 192, rng, jit=6, seam_edge=False)
    fill_cloth(im, 0, 31, 24, 33, 192, rng, jit=6, seam_edge=False)
    out["top_6"] = im
    return out


def build_boots_layers() -> dict[str, Image]:
    """Layer 5: 4 Footwear styles on leg_lower R [0..24, 38..44] & L [25..49, 38..44]."""
    out = {}
    # 1: Explorer Boots (ankle-to-mid-shin boots + dark sole)
    rng = random.Random(841)
    im = Image(64, 64)
    for lx0 in (0, 25):
        fill_cloth(im, lx0, 41, lx0 + 16, 44, 206, rng, jit=8)
        fill_cloth(im, lx0 + 20, 38, lx0 + 24, 42, 160, rng, jit=6, seam_edge=False) # sole down face
        im.fill_rect(lx0, 43, lx0 + 16, 44, (148, 148, 148, 255))
    out["boots_1"] = im

    # 2: Tall Riding Boots (full lower leg up to knee with folded top cuff!)
    rng = random.Random(842)
    im = Image(64, 64)
    for lx0 in (0, 25):
        fill_cloth(im, lx0, 38, lx0 + 16, 44, 202, rng, jit=8)
        im.fill_rect(lx0, 38, lx0 + 16, 39, (234, 234, 234, 255)) # cuff
        im.fill_rect(lx0, 43, lx0 + 16, 44, (142, 142, 142, 255)) # sole
        fill_cloth(im, lx0 + 20, 38, lx0 + 24, 42, 152, rng, jit=5, seam_edge=False)
    out["boots_2"] = im

    # 3: Strapped Sandals (sole + ankle & crisscross straps showing bare foot skin!)
    rng = random.Random(843)
    im = Image(64, 64)
    for lx0 in (0, 25):
        im.fill_rect(lx0, 43, lx0 + 16, 44, (176, 176, 176, 255))
        im.fill_rect(lx0, 41, lx0 + 16, 42, (206, 206, 206, 255))
        im.put(lx0 + 1, 42, (200, 200, 200, 255))
        im.put(lx0 + 2, 42, (200, 200, 200, 255))
        fill_cloth(im, lx0 + 20, 38, lx0 + 24, 42, 160, rng, jit=5, seam_edge=False)
    out["boots_3"] = im

    # 4: Cloth Shin Wraps (banded rustic leg bindings)
    rng = random.Random(844)
    im = Image(64, 64)
    for lx0 in (0, 25):
        for y in range(40, 44):
            v = 228 if (y % 2 == 0) else 188
            im.fill_rect(lx0, y, lx0 + 16, y + 1, (v, v, v, 255), jit=8, rng=rng)
        fill_cloth(im, lx0 + 20, 38, lx0 + 24, 42, 170, rng, jit=6, seam_edge=False)
    out["boots_4"] = im
    return out


def build_accessories_layers() -> dict[str, Image]:
    """Layer 6: 4 Optional 2D detail overlays (pre-colored rich leather/brass/scarf accents)."""
    BELT_L = (108, 72, 44, 255)
    BELT_D = (78, 50, 30, 255)
    GOLD = (224, 190, 76, 255)
    BRACE = (118, 78, 48, 255)
    BRACE_D = (84, 54, 34, 255)
    SCARF_A = (186, 56, 52, 255)
    SCARF_B = (148, 40, 38, 255)

    def draw_belt(im: Image):
        im.fill_rect(0, 45, 24, 47, BELT_L)
        im.fill_rect(0, 46, 24, 47, BELT_D)
        im.put(3, 45, GOLD); im.put(4, 45, GOLD)
        im.put(3, 46, GOLD); im.put(4, 46, GOLD)

    def draw_bracers(im: Image):
        for ay in (24, 31):
            im.fill_rect(25, ay + 2, 37, ay + 4, BRACE)
            im.fill_rect(25, ay + 3, 37, ay + 4, BRACE_D)
            im.put(26, ay + 2, GOLD)

    # 1: Leather Belt & Brass Buckle
    im1 = Image(64, 64)
    draw_belt(im1)

    # 2: Leather Wrist Bracers & Fingerless Gloves
    im2 = Image(64, 64)
    draw_bracers(im2)

    # 3: Belt + Bracers (Full Adventurer Kit)
    im3 = Image(64, 64)
    draw_belt(im3)
    draw_bracers(im3)

    # 4: Crimson Neck Scarf / Bandana
    im4 = Image(64, 64)
    im4.fill_rect(0, 0, 26, 2, SCARF_A)
    im4.fill_rect(0, 1, 26, 2, SCARF_B)
    im4.put(3, 2, SCARF_A); im4.put(4, 2, SCARF_A); im4.put(3, 3, SCARF_B)
    return {"acc_1": im1, "acc_2": im2, "acc_3": im3, "acc_4": im4}


def main():
    root = Path(__file__).resolve().parent.parent
    out_roots = [root / "assets"]
    for extra in ("build/debug/assets", "build/release/assets"):
        p = root / extra
        if p.exists():
            out_roots.append(p)

    # 1) Female 3D rig
    generate_female_rig(
        root / "assets" / "models" / "player.bbmodel",
        [r / "models" / "player_female.bbmodel" for r in out_roots],
    )

    # 2) 8 3D hairstyles + hair_tex.png
    hair_tex = build_hair_texture()
    hairs = build_all_3d_hairs()
    for r in out_roots:
        hdir = r / "models" / "hair"
        hair_tex.save(hdir / "hair_tex.png")
        for hname, cubes in hairs.items():
            write_hair_bbmodel(hdir / f"{hname}.bbmodel", hname, cubes)

    # 3) All 2D character clothing/skin layers (64x64 RGBA)
    layers = {"base_skin": build_base_skin()}
    layers.update(build_eyes_layers())
    layers.update(build_undergarments())
    layers.update(build_bottoms_layers())
    layers.update(build_tops_layers())
    layers.update(build_boots_layers())
    layers.update(build_accessories_layers())

    for r in out_roots:
        cdir = r / "textures" / "character"
        for name, im in layers.items():
            im.save(cdir / f"{name}.png")

    print(f"Generated player_female.bbmodel, {len(hairs)} 3D hair models, and {len(layers)} 2D character layers across {len(out_roots)} dirs.")


if __name__ == "__main__":
    main()
