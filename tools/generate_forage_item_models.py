"""Generate 3 sculpted 3D Blockbench (.bbmodel) + 32x32 pixel-art PNG forage food items:
  1. wild_berry.bbmodel    : Juicy cluster of wild berries on a tiny green leaf sprig
  2. wild_mushroom.bbmodel : Freshly harvested woodland mushroom with cream stem & dappled cap
  3. wild_herb.bbmodel     : Tied foraging bundle of wild herbs & golden grain stalks

Uses group name "handle" matching ToolModel loader (VkRendererEntities.cpp & Renderer.cpp).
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
            self.px[y][x] = (
                max(0, min(255, int(rgb[0]))),
                max(0, min(255, int(rgb[1]))),
                max(0, min(255, int(rgb[2]))),
                255,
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


def make_cube(name, frm, to, uv_rect, rot=(0, 0, 0), origin=None):
    if origin is None:
        origin = [(frm[i] + to[i]) * 0.5 for i in range(3)]
    u = list(uv_rect)
    return {
        "name": name,
        "uuid": str(uuid.uuid5(uuid.NAMESPACE_DNS, f"{name}:{frm}:{to}:{rot}")),
        "box_uv": False,
        "from": [round(float(v), 3) for v in frm],
        "to": [round(float(v), 3) for v in to],
        "origin": [round(float(v), 3) for v in origin],
        "rotation": [round(float(v), 2) for v in rot],
        "inflate": 0.0,
        "faces": {k: {"uv": u, "texture": 0} for k in ("north", "east", "south", "west", "up", "down")},
    }


def write_tool_bbmodel(path: Path, name: str, cubes: list):
    grp_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"{name}:handle"))
    doc = {
        "meta": {"format_version": "5.0", "model_format": "free", "box_uv": False},
        "name": name,
        "model_identifier": name,
        "resolution": {"width": 32, "height": 32},
        "elements": cubes,
        "groups": [{
            "name": "handle",
            "uuid": grp_uuid,
            "origin": [0, 0, 0],
            "rotation": [0, 0, 0],
            "visibility": True,
        }],
        "outliner": [{
            "name": "handle",
            "uuid": grp_uuid,
            "isOpen": True,
            "children": [c["uuid"] for c in cubes],
        }],
        "textures": [{
            "name": f"{name}.png",
            "id": "0",
            "width": 32,
            "height": 32,
            "uv_width": 32,
            "uv_height": 32,
            "visible": True,
        }],
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc, indent=2), encoding="utf-8")


def build_wild_berry():
    rng = random.Random(601)
    img = Image(32, 32)
    # [0..16, 0..16]: rich crimson-ruby berries with glossy highlight
    for y in range(16):
        for x in range(16):
            d = math.hypot(x - 6.0, y - 5.5)
            hi = max(0, int(68 - d * 12))
            img.put(x, y, (175 + hi + rng.randint(-8, 8), 28 + hi // 2, 54 + hi // 2))
    # [16..32, 0..16]: deep plum-blueberry cluster
    for y in range(16):
        for x in range(16, 32):
            d = math.hypot((x - 16) - 6.0, y - 5.5)
            hi = max(0, int(65 - d * 11))
            img.put(x, y, (46 + hi // 2, 56 + hi // 2, 162 + hi + rng.randint(-8, 8)))
    # [0..32, 16..32]: fresh dark-green leaves & twig
    img.fill_rect(0, 16, 20, 32, (62, 132, 54), rng, 12)
    img.fill_rect(20, 16, 32, 32, (108, 78, 52), rng, 10)

    uv_red = [0.5, 0.5, 15.5, 15.5]
    uv_blue = [16.5, 0.5, 31.5, 15.5]
    uv_leaf = [0.5, 16.5, 19.5, 31.5]
    uv_twig = [20.5, 16.5, 31.5, 31.5]
    cubes = [
        make_cube("twig",   [-0.45, 0.0, -0.45], [0.45, 2.2, 0.45], uv_twig, rot=(8, 0, -10)),
        make_cube("leaf_l", [-3.0, 0.4, -1.2],   [0.2, 1.0, 1.4],   uv_leaf, rot=(10, 22, -16)),
        make_cube("leaf_r", [-0.2, 0.5, -1.4],   [3.0, 1.1, 1.2],   uv_leaf, rot=(-8, -20, 14)),
        make_cube("b0",     [-1.9, 0.9, -1.6],   [0.3, 3.1, 0.6],   uv_red),
        make_cube("b1",     [-0.1, 0.9, -1.4],   [2.1, 3.1, 0.8],   uv_blue),
        make_cube("b2",     [-1.2, 1.0, -0.1],   [1.0, 3.2, 2.1],   uv_red),
        make_cube("b3",     [-0.9, 2.3, -0.9],   [1.2, 4.4, 1.2],   uv_blue, rot=(0, 25, 0)),
        make_cube("b4",     [-2.1, 1.8, -0.2],   [-0.3, 3.6, 1.6],  uv_red, rot=(12, 18, 0)),
    ]
    return cubes, img


def build_wild_mushroom():
    rng = random.Random(602)
    img = Image(32, 32)
    # Top [0..32, 0..18]: warm chestnut-amber porcini/chanterelle cap with pale flecks
    for y in range(18):
        for x in range(32):
            spot = ((x % 10 in (2, 3)) and (y % 8 in (2, 3)))
            if spot:
                img.put(x, y, (242, 228, 198))
            else:
                d = rng.randint(-12, 12)
                img.put(x, y, (176 + d, 108 + d, 52 + d // 2))
    # Bottom [0..32, 18..32]: creamy gills & bulbous white stem
    img.fill_rect(0, 18, 32, 32, (232, 220, 196), rng, 10)
    uv_cap = [0.5, 0.5, 31.5, 17.5]
    uv_stem = [0.5, 18.5, 31.5, 31.5]
    cubes = [
        make_cube("stem_base", [-1.2, 0.0, -1.2], [1.2, 3.2, 1.2], uv_stem),
        make_cube("stem_neck", [-0.9, 2.8, -0.9], [0.9, 4.8, 0.9], uv_stem),
        make_cube("cap_rim",   [-2.8, 4.2, -2.8], [2.8, 5.6, 2.8], uv_cap),
        make_cube("cap_dome",  [-2.1, 5.4, -2.1], [2.1, 6.7, 2.1], uv_cap),
        make_cube("mini_stem", [1.6, 0.0, 0.8],   [2.6, 2.4, 1.8], uv_stem, rot=(0, 15, -10)),
        make_cube("mini_cap",  [0.9, 2.1, 0.1],   [3.3, 3.3, 2.5], uv_cap,  rot=(0, 15, -10)),
    ]
    return cubes, img


def build_wild_herb():
    rng = random.Random(603)
    img = Image(32, 32)
    # [0..16, 0..32]: aromatic fresh green herb stems & leaves
    img.fill_rect(0, 0, 16, 32, (74, 148, 66), rng, 14)
    # [16..32, 0..20]: warm golden wild grain/blossom heads
    img.fill_rect(16, 0, 32, 20, (226, 188, 76), rng, 16)
    # [16..32, 20..32]: hemp twine wrap
    img.fill_rect(16, 20, 32, 32, (164, 128, 82), rng, 10)
    uv_leaf = [0.5, 0.5, 15.5, 31.5]
    uv_gold = [16.5, 0.5, 31.5, 19.5]
    uv_tie  = [16.5, 20.5, 31.5, 31.5]
    cubes = [
        make_cube("tie",      [-1.3, 1.4, -1.3], [1.3, 2.4, 1.3], uv_tie),
        make_cube("stalk_0",  [-0.9, 0.0, -0.8], [0.1, 5.2, 0.2], uv_leaf, rot=(8, 12, -10)),
        make_cube("stalk_1",  [-0.1, 0.0, -0.9], [0.9, 5.6, 0.1], uv_leaf, rot=(-10, -15, 10)),
        make_cube("stalk_2",  [-0.8, 0.0,  0.0], [0.2, 4.9, 1.0], uv_leaf, rot=(10, -18, 8)),
        make_cube("stalk_3",  [ 0.0, 0.0,  0.0], [1.0, 5.4, 1.0], uv_leaf, rot=(-8, 22, -12)),
        make_cube("head_0",   [-1.7, 4.6, -1.2], [0.1, 6.8, 0.6], uv_gold, rot=(10, 12, -12)),
        make_cube("head_1",   [ 0.1, 5.0, -1.4], [1.9, 7.2, 0.4], uv_gold, rot=(-12, -15, 12)),
        make_cube("head_2",   [-1.2, 4.4,  0.2], [0.6, 6.6, 2.0], uv_gold, rot=(12, -18, 10)),
        make_cube("head_3",   [ 0.2, 4.8,  0.1], [2.0, 7.0, 1.9], uv_gold, rot=(-10, 22, -14)),
    ]
    return cubes, img


def main():
    root = Path(__file__).resolve().parent.parent
    out_dirs = [root / "assets" / "models" / "tools"]
    for extra in ("build/debug/assets/models/tools", "build/release/assets/models/tools"):
        p = root / extra
        if p.exists():
            out_dirs.append(p)

    builders = {
        "wild_berry":    build_wild_berry,
        "wild_mushroom": build_wild_mushroom,
        "wild_herb":     build_wild_herb,
    }
    for name, fn in builders.items():
        cubes, img = fn()
        for d in out_dirs:
            write_tool_bbmodel(d / f"{name}.bbmodel", name, cubes)
            img.save(d / f"{name}.png")
    print(f"Generated {len(builders)} 3D forage food item .bbmodel + .png files into {len(out_dirs)} dirs.")


if __name__ == "__main__":
    main()
