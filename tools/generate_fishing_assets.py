"""Generates low-poly Blockbench 5.0 (.bbmodel) + 32x32 PNG textures for:
  1. fishing_rod.bbmodel    - 4-segment flexible reel-less rustic wooden fishing pole
  2. fishing_bobber.bbmodel - Simple cork & crimson floating bobber
  3. raw_fish.bbmodel       - Low-poly raw fish item for hotbar / hand / inventory
"""
import base64
import json
import os
import struct
import uuid
import zlib

OUT_DIR = os.path.join("assets", "models", "tools")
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


def det_hash(x, y, seed):
    h = (x * 374761393 + y * 668265263 + seed * 2147483647) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFF) / 255.0


def shade(c, f):
    return (
        max(0, min(255, int(c[0] * f))),
        max(0, min(255, int(c[1] * f))),
        max(0, min(255, int(c[2] * f))),
        255,
    )


def make_cube(name, frm, to, uv_box, rot=(0, 0, 0), origin=(0, 0, 0)):
    u0, v0, u1, v1 = uv_box
    faces = {
        "north": {"uv": [u0, v0, u1, v1], "texture": 0},
        "east":  {"uv": [u0, v0, u1, v1], "texture": 0},
        "south": {"uv": [u0, v0, u1, v1], "texture": 0},
        "west":  {"uv": [u0, v0, u1, v1], "texture": 0},
        "up":    {"uv": [u0, v0, u1, v1], "texture": 0},
        "down":  {"uv": [u0, v0, u1, v1], "texture": 0},
    }
    el_uuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-fishing-{name}-{frm}-{to}"))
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


def write_bbmodel(model_name, bone_specs, png_bytes, png_name):
    """bone_specs: list of (bone_name, origin, cubes_list, parent_name_or_None)"""
    all_cubes = []
    groups = []
    group_map = {}

    for bname, borigin, bcubes, _ in bone_specs:
        guuid = str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-fishing-grp-{model_name}-{bname}"))
        all_cubes.extend(bcubes)
        groups.append({
            "name": bname,
            "origin": list(borigin),
            "rotation": [0, 0, 0],
            "color": 0,
            "uuid": guuid,
            "export": True,
            "visibility": True,
        })
        group_map[bname] = {
            "name": bname,
            "origin": list(borigin),
            "rotation": [0, 0, 0],
            "uuid": guuid,
            "isOpen": True,
            "children": [c["uuid"] for c in bcubes],
        }

    # Build hierarchical outliner
    roots = []
    for bname, _, _, parent_name in bone_specs:
        node = group_map[bname]
        if parent_name and parent_name in group_map:
            group_map[parent_name]["children"].append(node)
        else:
            roots.append(node)

    b64 = base64.b64encode(png_bytes).decode("ascii")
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
        "elements": all_cubes,
        "groups": groups,
        "outliner": roots,
        "textures": [
            {
                "name": png_name,
                "path": os.path.join(OUT_DIR, png_name),
                "folder": "",
                "namespace": "",
                "id": "0",
                "width": 32,
                "height": 32,
                "uv_width": 32,
                "uv_height": 32,
                "saved": True,
                "source": f"data:image/png;base64,{b64}",
                "uuid": str(uuid.uuid5(uuid.NAMESPACE_DNS, f"voxel-fishing-tex-{model_name}")),
            }
        ],
    }
    out_path = os.path.join(OUT_DIR, f"{model_name}.bbmodel")
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(bb, f, indent=2)
    print(f"Wrote {out_path} ({len(all_cubes)} cubes, {len(bone_specs)} bones)")


def build_fishing_rod():
    # 32x32 texture:
    # [0..15, 0..15]  Warm hazel/ash bark wood grain
    # [16..31, 0..15] Pale peeled flexible bamboo/willow upper shaft
    # [0..15, 16..31] Woven hemp twine grip & tip binding
    # [16..31, 16..31] Darker charred/whittled wood butt cap
    px = [[(120, 88, 56, 255) for _ in range(32)] for _ in range(32)]
    for y in range(32):
        for x in range(32):
            n = (det_hash(x, y, 71) - 0.5) * 0.16
            grain = 0.94 if (x % 2 == 0) else 1.05
            if x < 16 and y < 16:
                px[y][x] = shade((132, 92, 56), (1.0 + n) * grain)
            elif x >= 16 and y < 16:
                # Lighter flexible willow/hazel upper pole with subtle wood nodes
                node = 0.80 if (y in (5, 11)) else 1.0
                px[y][x] = shade((176, 138, 86), (1.0 + n) * grain * node)
            elif x < 16 and y >= 16:
                # Rustic hemp twine wrap (horizontal rib texture)
                rib = 0.86 if (y % 2 == 0) else 1.08
                px[y][x] = shade((196, 178, 138), (1.0 + n * 0.7) * rib)
            else:
                px[y][x] = shade((86, 60, 38), 1.0 + n)

    png_bytes = write_png_rgba(os.path.join(OUT_DIR, "fishing_rod.png"), 32, 32, px)

    # Pure reel-less 4-segment tapered wooden fishing pole (~1.62m total = 26 px)
    # Chain along +Y: rod_base -> rod_mid1 -> rod_mid2 -> rod_tip (flexes smoothly under tension!)
    c_base = [
        make_cube("butt_cap",   [-0.58, -2.6, -0.58], [0.58, -1.7, 0.58], [18, 18, 28, 28]),
        make_cube("grip_twine", [-0.62, -1.7, -0.62], [0.62,  1.8, 0.62], [2, 18, 12, 28]),
        make_cube("shaft_0",    [-0.52,  1.8, -0.52], [0.52,  7.2, 0.52], [2, 2, 12, 14]),
    ]
    c_mid1 = [
        make_cube("shaft_1",    [-0.44,  7.0, -0.44], [0.44, 14.0, 0.44], [2, 2, 12, 14]),
        make_cube("node_tie_1", [-0.49, 13.3, -0.49], [0.49, 14.1, 0.49], [2, 18, 12, 24]),
    ]
    c_mid2 = [
        make_cube("shaft_2",    [-0.35, 13.9, -0.35], [0.35, 20.5, 0.35], [18, 2, 28, 14]),
    ]
    c_tip = [
        make_cube("shaft_3",    [-0.25, 20.4, -0.25], [0.25, 25.8, 0.25], [18, 2, 28, 14]),
        make_cube("tip_knot",   [-0.34, 25.1, -0.34], [0.34, 26.0, 0.34], [2, 18, 12, 24]),
    ]

    bones = [
        ("rod_base", [0.0,  0.0, 0.0], c_base, None),
        ("rod_mid1", [0.0,  7.0, 0.0], c_mid1, "rod_base"),
        ("rod_mid2", [0.0, 14.0, 0.0], c_mid2, "rod_mid1"),
        ("rod_tip",  [0.0, 20.5, 0.0], c_tip,  "rod_mid2"),
    ]
    write_bbmodel("fishing_rod", bones, png_bytes, "fishing_rod.png")


def build_fishing_bobber():
    # Simple rustic cork + red-painted top float bobber
    px = [[(200, 170, 125, 255) for _ in range(32)] for _ in range(32)]
    for y in range(32):
        for x in range(32):
            n = (det_hash(x, y, 131) - 0.5) * 0.14
            if y < 14:
                # Bright crimson top (high visibility on water!)
                px[y][x] = shade((218, 52, 46), 1.0 + n)
            elif y < 18:
                # Crisp white band
                px[y][x] = shade((242, 240, 234), 1.0 + n * 0.4)
            else:
                # Natural cork wood bottom
                px[y][x] = shade((196, 152, 102), 1.0 + n)

    png_bytes = write_png_rgba(os.path.join(OUT_DIR, "fishing_bobber.png"), 32, 32, px)

    cubes = [
        make_cube("cork_bottom", [-1.1, -1.6, -1.1], [1.1,  0.1, 1.1], [2, 20, 14, 30]),
        make_cube("white_band",  [-1.15, 0.1, -1.15],[1.15, 0.8, 1.15],[2, 14, 14, 18]),
        make_cube("red_top",     [-1.05, 0.8, -1.05],[1.05, 2.2, 1.05],[2, 2, 14, 12]),
        make_cube("tip_peg",     [-0.32, 2.2, -0.32],[0.32, 3.2, 0.32],[2, 2, 8, 8]),
    ]
    write_bbmodel("fishing_bobber", [("handle", [0.0, 0.0, 0.0], cubes, None)], png_bytes, "fishing_bobber.png")


def build_raw_fish():
    # Crisp silver-blue low-poly raw fish item (oriented upright for Hotbar icon & handheld!)
    px = [[(160, 185, 200, 255) for _ in range(32)] for _ in range(32)]
    for y in range(32):
        for x in range(32):
            n = (det_hash(x, y, 211) - 0.5) * 0.12
            if x < 16 and y < 16:
                # Silver-blue fish flank
                t = y / 15.0
                if t < 0.42:
                    c = (68, 118, 146)
                elif t < 0.72:
                    c = (158, 188, 204)
                else:
                    c = (224, 232, 236)
                px[y][x] = shade(c, 1.0 + n)
            elif x >= 16 and y < 16:
                # Tail & fins (pale translucent steel-blue)
                ray = 0.88 if (y % 2 == 0) else 1.06
                px[y][x] = shade((142, 168, 184), (1.0 + n) * ray)
            else:
                # Subtle coral-pink gill/stripe accent
                px[y][x] = shade((212, 134, 126), 1.0 + n)
    # Single crisp 2x2 eye near head side (x=2..3, y=5..6)
    px[5][2] = (236, 238, 242, 255)
    px[6][2] = (205, 210, 216, 255)
    px[5][3] = (16, 20, 26, 255)
    px[6][3] = (20, 24, 30, 255)

    png_bytes = write_png_rgba(os.path.join(OUT_DIR, "raw_fish.png"), 32, 32, px)

    # Head has eyes ONLY on east (+X) and west (-X) faces; all other faces use clean eye-free flank [7,1,13,14]!
    head_cube = make_cube("fish_head", [-0.95, 2.2, -1.35], [0.95, 5.2, 1.35], [7, 1, 13, 14])
    head_cube["faces"]["east"] = {"uv": [0, 0, 6, 15], "texture": 0}
    head_cube["faces"]["west"] = {"uv": [6, 0, 0, 15], "texture": 0}

    # Fish body oriented along Y (head up, tail down) so it looks super iconic in Hotbar & held in hand!
    cubes = [
        head_cube,
        make_cube("fish_body",  [-1.15, -2.0, -1.65], [1.15,  2.2, 1.65], [7, 0, 15, 15]),
        make_cube("fish_tailb", [-0.70, -4.4, -1.05], [0.70, -2.0, 1.05], [11, 2, 15, 13]),
        make_cube("fish_tailf", [-0.24, -6.8, -1.85], [0.24, -4.2, 1.85], [18, 2, 30, 14]),
        make_cube("fish_dorsal",[-0.20, -1.2, -2.55], [0.20,  1.8, -1.55],[18, 2, 30, 14]),
    ]
    write_bbmodel("raw_fish", [("handle", [0.0, 0.0, 0.0], cubes, None)], png_bytes, "raw_fish.png")


if __name__ == "__main__":
    build_fishing_rod()
    build_fishing_bobber()
    build_raw_fish()
