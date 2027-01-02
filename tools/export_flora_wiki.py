#!/usr/bin/env python3
"""Export all 134 real-world terrestrial flora species from src/world/PlantRegistry.cpp
into wiki/src/data/floraData.js so the Wiki stays 100% single-source-of-truth synced."""

from __future__ import annotations

import json
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC_PATH = ROOT / "src" / "world" / "PlantRegistry.cpp"
OUT_PATH = ROOT / "wiki" / "src" / "data" / "floraData.js"

BIOME_DISPLAY = {
    "B_Beach": "Beach",
    "B_Rocky": "Rocky Coast",
    "B_Lake": "Lake",
    "B_Swamp": "Swamp",
    "B_Meadow": "Meadow",
    "B_Flower": "Flower Valley",
    "B_Temp": "Temperate Forest",
    "B_Autumn": "Autumn Forest",
    "B_Redwood": "Redwood Forest",
    "B_Taiga": "Taiga",
    "B_Moor": "Highland Moor",
    "B_Alpine": "Alpine Tundra",
    "B_Snow": "Snow Peaks",
    "B_Savanna": "Savanna",
    "B_Desert": "Desert",
    "B_Badland": "Badlands",
    "B_Jungle": "Tropical Rainforest",
    "B_Bamboo": "Bamboo Forest",
    "B_Mangr": "Mangrove Swamp",
    "B_Sakura": "Cherry Blossom Grove",
    "B_Birch": "Birch Forest",
    "B_Medit": "Mediterranean Hills",
    "B_Steppe": "Steppe Prairie",
    "B_Polar": "Polar Tundra",
    "B_Glacier": "Glacier Ice Sheet",
    "B_RedDes": "Red Desert",
    "B_Salt": "Salt Flats",
    "B_Oasis": "Desert Oasis",
    "B_Volc": "Volcanic Wasteland",
    "B_Geo": "Geothermal Springs",
    "B_Karst": "Karst Peaks",
    "B_Chalk": "Chalk Cliffs",
}

CAT_MAP = {
    "Grass": ("grass", "หญ้า & กก"),
    "Wildflower": ("wildflower", "ดอกไม้ป่า"),
    "Fern": ("fern", "เฟิร์น & มอส"),
    "Herb": ("herb", "สมุนไพร"),
    "Rosette": ("rosette", "พืชใบเรียง & ไลเคน"),
    "Broadleaf": ("broadleaf", "พืชใบกว้าง & ทรอปิคอล"),
    "BerryBush": ("berry", "พุ่มเบอร์รี่ 3D"),
    "Cactus": ("cactus", "กระบองเพชร 3D"),
    "Mushroom": ("mushroom", "เห็ดป่า & เรืองแสง 3D"),
    "WoodyShrub": ("shrub", "ไม้พุ่ม 3D"),
    "AgaveRosette": ("agave", "อากาเว่ & ปาล์มแคระ 3D"),
    "WildCrop": ("crop", "พืชป่าเก็บเกี่ยว 3D"),
}

ARCHETYPE_MAP = {
    "kBerry": "flora_berry_bush.bbmodel",
    "kCactT": "flora_cactus_tall.bbmodel",
    "kCactB": "flora_cactus_barrel.bbmodel",
    "kMushCap": "flora_mushroom_cap.bbmodel",
    "kMushClu": "flora_mushroom_cluster.bbmodel",
    "kShrub": "flora_woody_shrub.bbmodel",
    "kAgave": "flora_agave_rosette.bbmodel",
    "kCrop": "flora_wild_crop.bbmodel",
}

# Match each catalog row: { id, "NameEn", "NameTh", FC::..., FT::..., FM::..., FS::..., slot, {r, g, b}, ... }
ROW_RE = re.compile(
    r'\{\s*(\d+)\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*'
    r'FC::(\w+)\s*,\s*FT::(\w+)\s*,\s*FM::(\w+)\s*,\s*FS::(\w+)\s*,\s*'
    r'([^,]+?)\s*,\s*\{([^}]+)\}\s*,\s*'
    r'([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*'
    r'([^,]+?)\s*,\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*([0-9.]+)f?\s*,\s*'
    r'(true|false)\s*,\s*(true|false)\s*\}'
)


def main() -> None:
    src = SRC_PATH.read_text(encoding="utf-8")
    items = []
    for m in ROW_RE.finditer(src):
        (
            sid,
            name_en,
            name_th,
            cat,
            tier,
            mode,
            sub,
            slot,
            rgb_str,
            hmin,
            hmax,
            _wmin,
            _wmax,
            bmask,
            _weight,
            glow,
            food,
            forag,
            near_tree,
        ) = m.groups()
        r, g, b = [float(x.strip().rstrip("f")) for x in rgb_str.split(",")]
        hex_col = "#{:02x}{:02x}{:02x}".format(
            int(min(1.0, max(0.0, r)) * 255),
            int(min(1.0, max(0.0, g)) * 255),
            int(min(1.0, max(0.0, b)) * 255),
        )
        biomes = []
        for bm_key in re.findall(r"bm\((B_\w+)\)", bmask):
            bname = BIOME_DISPLAY.get(bm_key, bm_key)
            if bname not in biomes:
                biomes.append(bname)
        cat_id, cat_th = CAT_MAP[cat]
        is_3d = tier == "Tier2Prop3D"
        slot_clean = slot.strip()
        items.append(
            {
                "id": int(sid),
                "name": name_en,
                "nameTh": name_th,
                "category": cat_id,
                "categoryTh": cat_th,
                "tier": 2 if is_3d else 1,
                "tierLabel": "3D Model" if is_3d else "Sprite Card",
                "archetype": ARCHETYPE_MAP.get(slot_clean, f"grass_{slot_clean}.png"),
                "color": hex_col,
                "heightRange": f"{float(hmin):.1f}–{float(hmax):.1f}m",
                "biomes": biomes,
                "glow": float(glow) > 0.25,
                "foodRestore": int(round(float(food))),
                "forageable": forag == "true",
                "nearTree": near_tree == "true",
            }
        )

    assert len(items) == 134, f"Expected 134 flora species, parsed {len(items)}"
    t1 = sum(1 for x in items if x["tier"] == 1)
    t2 = sum(1 for x in items if x["tier"] == 2)
    edible = sum(1 for x in items if x["forageable"] and x["foodRestore"] > 0)
    glow_cnt = sum(1 for x in items if x["glow"])

    categories = [
        {"id": "all", "label": f"ทั้งหมด ({len(items)})"},
        {"id": "tier2", "label": f"โมเดล 3D ({t2})"},
        {"id": "edible", "label": f"เก็บกินได้ [F] ({edible})"},
        {"id": "glow", "label": f"เรืองแสงกลางคืน ({glow_cnt})"},
        {"id": "wildflower", "label": "ดอกไม้ป่า"},
        {"id": "grass", "label": "หญ้า & กก"},
        {"id": "fern", "label": "เฟิร์น & มอส"},
        {"id": "herb", "label": "สมุนไพร & ใบกว้าง"},
        {"id": "berry", "label": "พุ่มเบอร์รี่ 3D"},
        {"id": "cactus", "label": "กระบองเพชร 3D"},
        {"id": "mushroom", "label": "เห็ดป่า 3D"},
        {"id": "shrub", "label": "ไม้พุ่ม & อากาเว่ 3D"},
        {"id": "crop", "label": "พืชป่าเก็บเกี่ยว 3D"},
    ]

    js_lines = [
        "// Auto-generated from src/world/PlantRegistry.cpp via tools/export_flora_wiki.py",
        "// 134 Real-World Terrestrial Flora Species (+ 40 Aquatic/Marine Flora = 174 Total!)",
        "",
        "export const FLORA_SUMMARY = {",
        f"  terrestrialTotal: {len(items)},",
        f"  tier1Count: {t1},",
        f"  tier2Count: {t2},",
        "  aquaticTotal: 40,",
        f"  grandTotal: {len(items) + 40},",
        f"  edibleCount: {edible},",
        f"  bioluminescentCount: {glow_cnt},",
        "};",
        "",
        f"export const FLORA_CATEGORIES = {json.dumps(categories, ensure_ascii=False, indent=2)};",
        "",
        f"export const TERRESTRIAL_FLORA = {json.dumps(items, ensure_ascii=False, indent=2)};",
        "",
    ]
    OUT_PATH.write_text("\n".join(js_lines), encoding="utf-8")
    print(f"Exported {len(items)} flora species (T1={t1}, T2={t2}, edible={edible}, glow={glow_cnt}) -> {OUT_PATH}")


if __name__ == "__main__":
    main()
