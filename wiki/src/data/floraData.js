// Auto-generated from src/world/PlantRegistry.cpp via tools/export_flora_wiki.py
// 134 Real-World Terrestrial Flora Species (+ 40 Aquatic/Marine Flora = 174 Total!)

export const FLORA_SUMMARY = {
  terrestrialTotal: 134,
  tier1Count: 86,
  tier2Count: 48,
  aquaticTotal: 40,
  grandTotal: 174,
  edibleCount: 37,
  bioluminescentCount: 4,
};

export const FLORA_CATEGORIES = [
  {
    "id": "all",
    "label": "ทั้งหมด (134)"
  },
  {
    "id": "tier2",
    "label": "โมเดล 3D (48)"
  },
  {
    "id": "edible",
    "label": "เก็บกินได้ [F] (37)"
  },
  {
    "id": "glow",
    "label": "เรืองแสงกลางคืน (4)"
  },
  {
    "id": "wildflower",
    "label": "ดอกไม้ป่า"
  },
  {
    "id": "grass",
    "label": "หญ้า & กก"
  },
  {
    "id": "fern",
    "label": "เฟิร์น & มอส"
  },
  {
    "id": "herb",
    "label": "สมุนไพร & ใบกว้าง"
  },
  {
    "id": "berry",
    "label": "พุ่มเบอร์รี่ 3D"
  },
  {
    "id": "cactus",
    "label": "กระบองเพชร 3D"
  },
  {
    "id": "mushroom",
    "label": "เห็ดป่า 3D"
  },
  {
    "id": "shrub",
    "label": "ไม้พุ่ม & อากาเว่ 3D"
  },
  {
    "id": "crop",
    "label": "พืชป่าเก็บเกี่ยว 3D"
  }
];

export const TERRESTRIAL_FLORA = [
  {
    "id": 0,
    "name": "Meadow Fescue",
    "nameTh": "หญ้าเฟสคิวทุ่ง",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_32.png",
    "color": "#f4ffef",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Meadow",
      "Steppe Prairie",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 1,
    "name": "Golden Oatgrass",
    "nameTh": "หญ้าโอ๊ตป่าทอง",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_33.png",
    "color": "#fff9e5",
    "heightRange": "0.8–1.4m",
    "biomes": [
      "Meadow",
      "Steppe Prairie",
      "Savanna"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 2,
    "name": "White Clover",
    "nameTh": "โคลเวอร์ขาว",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_34.png",
    "color": "#ffffff",
    "heightRange": "0.3–0.5m",
    "biomes": [
      "Meadow",
      "Flower Valley",
      "Birch Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 3,
    "name": "Red Clover",
    "nameTh": "โคลเวอร์แดง",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_35.png",
    "color": "#ffffff",
    "heightRange": "0.3–0.6m",
    "biomes": [
      "Meadow",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 4,
    "name": "Oxeye Daisy",
    "nameTh": "เดซี่ทุ่งขาว",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_36.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Meadow",
      "Flower Valley",
      "Chalk Cliffs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 5,
    "name": "Wild Dandelion",
    "nameTh": "แดนดิไลออน",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_37.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Meadow",
      "Flower Valley",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 6,
    "name": "Meadow Buttercup",
    "nameTh": "บัตเตอร์คัพทอง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_38.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Meadow",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 7,
    "name": "Corn Poppy",
    "nameTh": "ป๊อปปี้แดง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_39.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Meadow",
      "Flower Valley",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 8,
    "name": "Blue Cornflower",
    "nameTh": "คอร์นฟลาวเวอร์น้ำเงิน",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_40.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Meadow",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 9,
    "name": "Wild Lupine",
    "nameTh": "ลูปินม่วง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_41.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Flower Valley",
      "Taiga",
      "Highland Moor"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 10,
    "name": "Pink Lupine",
    "nameTh": "ลูปินชมพู",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_42.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Flower Valley",
      "Cherry Blossom Grove"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 11,
    "name": "Wild Tulip (Red)",
    "nameTh": "ทิวลิปป่าแดง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_43.png",
    "color": "#ffffff",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Flower Valley",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 12,
    "name": "Wild Tulip (Gold)",
    "nameTh": "ทิวลิปป่าทอง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_44.png",
    "color": "#ffffff",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Flower Valley",
      "Meadow"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 13,
    "name": "Goldenrod",
    "nameTh": "สร้อยทองทุ่ง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_45.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Meadow",
      "Autumn Forest",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 14,
    "name": "Wild Chamomile",
    "nameTh": "คาโมมายล์ป่า",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_46.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Meadow",
      "Flower Valley",
      "Mediterranean Hills"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 15,
    "name": "Yarrow Herb",
    "nameTh": "ยาร์โรว์สมุนไพร",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_47.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Meadow",
      "Highland Moor",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 16,
    "name": "Wild Sunflower",
    "nameTh": "ทานตะวันป่า",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_48.png",
    "color": "#ffffff",
    "heightRange": "1.4–1.9m",
    "biomes": [
      "Meadow",
      "Steppe Prairie",
      "Savanna"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 17,
    "name": "Japanese Camellia",
    "nameTh": "ดอกคาเมลเลีย",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#ffc6db",
    "heightRange": "0.8–1.3m",
    "biomes": [
      "Cherry Blossom Grove"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 18,
    "name": "Red Spider Lily",
    "nameTh": "พลับพลึงแดงฮิกังบานะ",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_49.png",
    "color": "#ffffff",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Cherry Blossom Grove",
      "Bamboo Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 19,
    "name": "Japanese Anemone",
    "nameTh": "อะนีโมนีซากุระ",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_50.png",
    "color": "#ffffff",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Cherry Blossom Grove",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 20,
    "name": "Wild Emmer Wheat",
    "nameTh": "ข้าวสาลีป่า",
    "category": "crop",
    "categoryTh": "พืชป่าเก็บเกี่ยว 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_wild_crop.bbmodel",
    "color": "#ffefa3",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Meadow",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 12,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 21,
    "name": "Wild Blue Flax",
    "nameTh": "ป่านฟลักซ์ป่า",
    "category": "crop",
    "categoryTh": "พืชป่าเก็บเกี่ยว 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_wild_crop.bbmodel",
    "color": "#c6efff",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Meadow",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 6,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 22,
    "name": "Bracken Fern",
    "nameTh": "เฟิร์นกูดป่า",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_51.png",
    "color": "#f9ffea",
    "heightRange": "0.8–1.4m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Autumn Forest",
      "Redwood Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 23,
    "name": "Sword Fern",
    "nameTh": "เฟิร์นดาบเรดวูด",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_52.png",
    "color": "#efffef",
    "heightRange": "0.7–1.2m",
    "biomes": [
      "Redwood Forest",
      "Taiga",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 24,
    "name": "Lady Fern",
    "nameTh": "เฟิร์นขนนกอ่อน",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_53.png",
    "color": "#f9ffef",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Redwood Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 25,
    "name": "Woodland Bluebell",
    "nameTh": "บลูเบลล์ป่า",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_54.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 26,
    "name": "Lily of the Valley",
    "nameTh": "ลิลลี่ออฟเดอะวัลเลย์",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_55.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Birch Forest",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 27,
    "name": "Purple Foxglove",
    "nameTh": "ฟ็อกซ์โกลฟ",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_56.png",
    "color": "#ffffff",
    "heightRange": "1.1–1.6m",
    "biomes": [
      "Temperate Forest",
      "Redwood Forest",
      "Autumn Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 28,
    "name": "Wood Sorrel",
    "nameTh": "ส้มกบป่า",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_57.png",
    "color": "#ffffff",
    "heightRange": "0.3–0.5m",
    "biomes": [
      "Redwood Forest",
      "Taiga",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 29,
    "name": "White Trillium",
    "nameTh": "ทริลเลียมสามกลีบ",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_58.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.7m",
    "biomes": [
      "Redwood Forest",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 30,
    "name": "Wild Garlic (Ramsons)",
    "nameTh": "กระเทียมป่า",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_59.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 31,
    "name": "Stinging Nettle",
    "nameTh": "ตำแยป่า",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_60.png",
    "color": "#f4ffef",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Temperate Forest",
      "Swamp",
      "Birch Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 32,
    "name": "Woodland Violet",
    "nameTh": "ไวโอเล็ตป่า",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_61.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.6m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Autumn Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 33,
    "name": "Autumn Crocus",
    "nameTh": "โครคัสฤดูใบไม้ร่วง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_62.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Autumn Forest",
      "Meadow"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 34,
    "name": "Wild Blackberry Bush",
    "nameTh": "พุ่มแบล็กเบอร์รี่",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#b7a3d6",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Autumn Forest"
    ],
    "glow": false,
    "foodRestore": 16,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 35,
    "name": "Wild Raspberry Bush",
    "nameTh": "พุ่มราสป์เบอร์รี่",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ffadc1",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Flower Valley"
    ],
    "glow": false,
    "foodRestore": 16,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 36,
    "name": "Red Currant Bush",
    "nameTh": "พุ่มเคอร์แรนต์แดง",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ff9e93",
    "heightRange": "0.8–1.1m",
    "biomes": [
      "Birch Forest",
      "Autumn Forest",
      "Taiga"
    ],
    "glow": false,
    "foodRestore": 14,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 37,
    "name": "Black Currant Bush",
    "nameTh": "พุ่มเคอร์แรนต์ดำ",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#a8b7c6",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Temperate Forest",
      "Swamp",
      "Birch Forest"
    ],
    "glow": false,
    "foodRestore": 14,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 38,
    "name": "Porcini Mushroom",
    "nameTh": "เห็ดพอร์ชินี",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#b77f56",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Temperate Forest",
      "Birch Forest",
      "Autumn Forest"
    ],
    "glow": false,
    "foodRestore": 18,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 39,
    "name": "Golden Chanterelle",
    "nameTh": "เห็ดชานเทอเรลทอง",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cluster.bbmodel",
    "color": "#ffd63d",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Birch Forest",
      "Temperate Forest",
      "Redwood Forest"
    ],
    "glow": false,
    "foodRestore": 20,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 40,
    "name": "Black Morel",
    "nameTh": "เห็ดมอเรลรังผึ้ง",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cluster.bbmodel",
    "color": "#7a604c",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Autumn Forest",
      "Temperate Forest",
      "Volcanic Wasteland"
    ],
    "glow": false,
    "foodRestore": 22,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 41,
    "name": "Parasol Mushroom",
    "nameTh": "เห็ดร่มใหญ่",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#f4e5c6",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Meadow",
      "Birch Forest",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 15,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 42,
    "name": "Oyster Mushroom",
    "nameTh": "เห็ดนางรมป่า",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cluster.bbmodel",
    "color": "#efeadb",
    "heightRange": "0.5–0.9m",
    "biomes": [
      "Redwood Forest",
      "Temperate Forest",
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 16,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 43,
    "name": "Shiitake Cluster",
    "nameTh": "เห็ดหอมชิตาเกะ",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#936b4c",
    "heightRange": "0.5–0.9m",
    "biomes": [
      "Bamboo Forest",
      "Cherry Blossom Grove",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 18,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 44,
    "name": "Wild Carrot",
    "nameTh": "แครอทป่า",
    "category": "crop",
    "categoryTh": "พืชป่าเก็บเกี่ยว 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_wild_crop.bbmodel",
    "color": "#f4ffef",
    "heightRange": "0.7–1.0m",
    "biomes": [
      "Meadow",
      "Birch Forest",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 16,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 45,
    "name": "Wild Onion",
    "nameTh": "หอมป่า",
    "category": "crop",
    "categoryTh": "พืชป่าเก็บเกี่ยว 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_wild_crop.bbmodel",
    "color": "#ead1ff",
    "heightRange": "0.7–1.0m",
    "biomes": [
      "Steppe Prairie",
      "Temperate Forest",
      "Meadow"
    ],
    "glow": false,
    "foodRestore": 14,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 46,
    "name": "Scottish Heather",
    "nameTh": "ดอกเฮเทอร์ม่วง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_63.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Highland Moor",
      "Taiga"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 47,
    "name": "White Heather",
    "nameTh": "เฮเทอร์ขาว",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_64.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.8m",
    "biomes": [
      "Highland Moor",
      "Alpine Tundra"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 48,
    "name": "Moorland Cotton Grass",
    "nameTh": "หญ้าปุยฝ้าย",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_65.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Highland Moor",
      "Polar Tundra",
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 49,
    "name": "Boreal Fireweed",
    "nameTh": "ไฟร์วีดชมพู",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_66.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Taiga",
      "Alpine Tundra",
      "Volcanic Wasteland"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 50,
    "name": "Alpine Edelweiss",
    "nameTh": "เอเดลไวส์เทือกเขาแอลป์",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_67.png",
    "color": "#ffffff",
    "heightRange": "0.3–0.6m",
    "biomes": [
      "Alpine Tundra",
      "Snow Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 51,
    "name": "Alpine Gentian",
    "nameTh": "เจนเชียนน้ำเงินแอลป์",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_68.png",
    "color": "#ffffff",
    "heightRange": "0.3–0.6m",
    "biomes": [
      "Alpine Tundra",
      "Highland Moor"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 52,
    "name": "Arctic Poppy",
    "nameTh": "ป๊อปปี้อาร์กติก",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_69.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.6m",
    "biomes": [
      "Polar Tundra",
      "Alpine Tundra",
      "Glacier Ice Sheet"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 53,
    "name": "Purple Saxifrage",
    "nameTh": "แซกซิฟราจขั้วโลก",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_70.png",
    "color": "#ffffff",
    "heightRange": "0.2–0.4m",
    "biomes": [
      "Polar Tundra",
      "Glacier Ice Sheet",
      "Snow Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 54,
    "name": "Reindeer Lichen",
    "nameTh": "ไลเคนกวางเรนเดียร์",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_71.png",
    "color": "#ffffff",
    "heightRange": "0.2–0.4m",
    "biomes": [
      "Polar Tundra",
      "Taiga",
      "Alpine Tundra",
      "Glacier Ice Sheet"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 55,
    "name": "Boreal Feather Moss",
    "nameTh": "มอสขนนกไทกา",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_72.png",
    "color": "#ffffff",
    "heightRange": "0.2–0.4m",
    "biomes": [
      "Taiga",
      "Redwood Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 56,
    "name": "Tundra Sedge",
    "nameTh": "กกทุนดรา",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_73.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Polar Tundra",
      "Alpine Tundra",
      "Snow Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 57,
    "name": "Mountain Arnica",
    "nameTh": "อาร์นิกาภูเขา",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_74.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Alpine Tundra",
      "Highland Moor"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 58,
    "name": "Wild Blueberry Bush",
    "nameTh": "พุ่มบลูเบอร์รี่ป่า",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#a8c6ff",
    "heightRange": "0.7–1.0m",
    "biomes": [
      "Taiga",
      "Highland Moor",
      "Birch Forest"
    ],
    "glow": false,
    "foodRestore": 16,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 59,
    "name": "Lingonberry Bush",
    "nameTh": "พุ่มลิงกอนเบอร์รี่",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ff8e93",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Taiga",
      "Polar Tundra"
    ],
    "glow": false,
    "foodRestore": 15,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 60,
    "name": "Arctic Cloudberry",
    "nameTh": "พุ่มคลาวด์เบอร์รี่",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ffd170",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Polar Tundra",
      "Highland Moor",
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 18,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 61,
    "name": "Juniper Shrub",
    "nameTh": "พุ่มจูนิเปอร์",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#add1c6",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Taiga",
      "Highland Moor",
      "Alpine Tundra"
    ],
    "glow": false,
    "foodRestore": 8,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 62,
    "name": "Yellow Gorse Bush",
    "nameTh": "พุ่มกอร์สหนามทอง",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#fff46b",
    "heightRange": "0.7–1.2m",
    "biomes": [
      "Highland Moor",
      "Rocky Coast",
      "Chalk Cliffs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 63,
    "name": "Dwarf Alpine Azalea",
    "nameTh": "อาซาเลียแคระแอลป์",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#ffa3d6",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Alpine Tundra",
      "Highland Moor",
      "Snow Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 64,
    "name": "Fly Agaric (Amanita)",
    "nameTh": "เห็ดอะมานิต้าแดงจุดขาว",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#ff473d",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Taiga",
      "Birch Forest",
      "Redwood Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 65,
    "name": "Red Russula",
    "nameTh": "เห็ดรัซซูลาแดง",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#f97075",
    "heightRange": "0.5–0.9m",
    "biomes": [
      "Taiga",
      "Temperate Forest"
    ],
    "glow": false,
    "foodRestore": 10,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 66,
    "name": "Monstera Deliciosa",
    "nameTh": "มอนสเตอร่าใบแฉก",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_75.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.6m",
    "biomes": [
      "Tropical Rainforest",
      "Karst Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 67,
    "name": "Giant Elephant Ear",
    "nameTh": "บอนยักษ์อโลคาเซีย",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_76.png",
    "color": "#ffffff",
    "heightRange": "1.1–1.7m",
    "biomes": [
      "Tropical Rainforest",
      "Mangrove Swamp",
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 68,
    "name": "Bird of Paradise",
    "nameTh": "ปักษาสวรรค์",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_77.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Tropical Rainforest",
      "Desert Oasis"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 69,
    "name": "Lobster-Claw Heliconia",
    "nameTh": "ธรรมรักษาเฮลิโคเนีย",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_78.png",
    "color": "#ffffff",
    "heightRange": "1.1–1.6m",
    "biomes": [
      "Tropical Rainforest",
      "Bamboo Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 70,
    "name": "Red Torch Ginger",
    "nameTh": "ดาหลาแดง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_79.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.4m",
    "biomes": [
      "Tropical Rainforest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 71,
    "name": "Wild Hibiscus",
    "nameTh": "ชบาป่าเขตร้อน",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_80.png",
    "color": "#ffffff",
    "heightRange": "0.8–1.3m",
    "biomes": [
      "Tropical Rainforest",
      "Mangrove Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 72,
    "name": "Tropical Orchid",
    "nameTh": "กล้วยไม้ป่าสีบานเย็น",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_81.png",
    "color": "#ffffff",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Tropical Rainforest",
      "Karst Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 73,
    "name": "Guilin Cliff Orchid",
    "nameTh": "กล้วยไม้ผาหินปูนขาว",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_82.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Karst Peaks",
      "Bamboo Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 74,
    "name": "Rafflesia Arnoldii",
    "nameTh": "บัวผุดยักษ์",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_83.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Tropical Rainforest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 75,
    "name": "Nepenthes Pitcher",
    "nameTh": "หม้อข้าวหม้อแกงลิง",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_84.png",
    "color": "#ffffff",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Tropical Rainforest",
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 76,
    "name": "Tree Fern Frond",
    "nameTh": "เฟิร์นต้นกูดยักษ์",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_51.png",
    "color": "#b7ffad",
    "heightRange": "1.1–1.8m",
    "biomes": [
      "Tropical Rainforest",
      "Karst Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 77,
    "name": "Maidenhair Fern",
    "nameTh": "เฟิร์นก้านดำ",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_53.png",
    "color": "#d1ffcc",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Karst Peaks",
      "Bamboo Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 78,
    "name": "Young Bamboo Shoots",
    "nameTh": "หน่อไผ่ป่า",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_85.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.6m",
    "biomes": [
      "Bamboo Forest",
      "Karst Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 79,
    "name": "Asian Wild Ginger",
    "nameTh": "ขิงป่าเขตร้อน",
    "category": "crop",
    "categoryTh": "พืชป่าเก็บเกี่ยว 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_wild_crop.bbmodel",
    "color": "#e0ffb7",
    "heightRange": "0.8–1.1m",
    "biomes": [
      "Bamboo Forest",
      "Tropical Rainforest"
    ],
    "glow": false,
    "foodRestore": 14,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 80,
    "name": "Cobra Lily",
    "nameTh": "ว่านงูเห่าป่า",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_84.png",
    "color": "#dbffd1",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Bamboo Forest",
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 81,
    "name": "Mangrove Fern",
    "nameTh": "ปรงทะเลชายเลน",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_52.png",
    "color": "#d6f9b7",
    "heightRange": "0.8–1.3m",
    "biomes": [
      "Mangrove Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 82,
    "name": "Tropical Spider Lily",
    "nameTh": "พลับพลึงทะเลขาว",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_50.png",
    "color": "#ffffff",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Mangrove Swamp",
      "Beach"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 83,
    "name": "Giant Bromeliad",
    "nameTh": "สับปะรดสีป่า",
    "category": "agave",
    "categoryTh": "อากาเว่ & ปาล์มแคระ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_agave_rosette.bbmodel",
    "color": "#ffa37a",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Tropical Rainforest",
      "Karst Peaks"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 84,
    "name": "Wild Coffee Bush",
    "nameTh": "พุ่มกาแฟป่า",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ff8475",
    "heightRange": "0.9–1.3m",
    "biomes": [
      "Tropical Rainforest",
      "Karst Peaks"
    ],
    "glow": false,
    "foodRestore": 14,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 85,
    "name": "Tropical Guava Shrub",
    "nameTh": "พุ่มฝรั่งป่า",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#d1ffa3",
    "heightRange": "0.9–1.3m",
    "biomes": [
      "Tropical Rainforest",
      "Savanna"
    ],
    "glow": false,
    "foodRestore": 18,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 86,
    "name": "Bioluminescent Mycena",
    "nameTh": "เห็ดไมซีนาเรืองแสง",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cluster.bbmodel",
    "color": "#60ffea",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Tropical Rainforest",
      "Swamp",
      "Mangrove Swamp"
    ],
    "glow": true,
    "foodRestore": 8,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 87,
    "name": "Ghost Fungus",
    "nameTh": "เห็ดผีเรืองแสง",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#9effc6",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Redwood Forest",
      "Swamp",
      "Bamboo Forest"
    ],
    "glow": true,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 88,
    "name": "Veiled Lady Mushroom",
    "nameTh": "เห็ดเยื่อไผ่",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cap.bbmodel",
    "color": "#fffff4",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Bamboo Forest",
      "Tropical Rainforest"
    ],
    "glow": false,
    "foodRestore": 20,
    "forageable": true,
    "nearTree": true
  },
  {
    "id": 89,
    "name": "Wild Caladium",
    "nameTh": "บอนสีป่า",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_86.png",
    "color": "#ffffff",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Tropical Rainforest",
      "Mangrove Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 90,
    "name": "Saguaro Cactus",
    "nameTh": "กระบองเพชรซากัวโร",
    "category": "cactus",
    "categoryTh": "กระบองเพชร 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_cactus_tall.bbmodel",
    "color": "#f4ffea",
    "heightRange": "0.8–1.5m",
    "biomes": [
      "Desert",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 10,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 91,
    "name": "Organ Pipe Cactus",
    "nameTh": "กระบองเพชรไปป์ออร์แกน",
    "category": "cactus",
    "categoryTh": "กระบองเพชร 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_cactus_tall.bbmodel",
    "color": "#d1fff4",
    "heightRange": "0.7–1.3m",
    "biomes": [
      "Red Desert",
      "Desert"
    ],
    "glow": false,
    "foodRestore": 10,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 92,
    "name": "Red Outback Cactus",
    "nameTh": "กระบองเพชรทะเลทรายแดง",
    "category": "cactus",
    "categoryTh": "กระบองเพชร 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_cactus_tall.bbmodel",
    "color": "#eff4cc",
    "heightRange": "0.7–1.2m",
    "biomes": [
      "Red Desert",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 8,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 93,
    "name": "Golden Barrel Cactus",
    "nameTh": "กระบองเพชรถังทอง",
    "category": "cactus",
    "categoryTh": "กระบองเพชร 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_cactus_barrel.bbmodel",
    "color": "#ffffdb",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Desert",
      "Red Desert",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 8,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 94,
    "name": "Prickly Pear Cactus",
    "nameTh": "กระบองเพชรแพดเดิล",
    "category": "cactus",
    "categoryTh": "กระบองเพชร 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_cactus_barrel.bbmodel",
    "color": "#ffd6c1",
    "heightRange": "0.6–1.1m",
    "biomes": [
      "Desert",
      "Savanna",
      "Mediterranean Hills"
    ],
    "glow": false,
    "foodRestore": 14,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 95,
    "name": "Hedgehog Cactus",
    "nameTh": "กระบองเพชรเม่นดอกแดง",
    "category": "cactus",
    "categoryTh": "กระบองเพชร 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_cactus_barrel.bbmodel",
    "color": "#ffbce0",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Red Desert",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 10,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 96,
    "name": "Blue Agave",
    "nameTh": "อากาเว่สีฟ้า",
    "category": "agave",
    "categoryTh": "อากาเว่ & ปาล์มแคระ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_agave_rosette.bbmodel",
    "color": "#b7f4ff",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Desert",
      "Badlands",
      "Mediterranean Hills"
    ],
    "glow": false,
    "foodRestore": 8,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 97,
    "name": "Wild Aloe Vera",
    "nameTh": "ว่านหางจระเข้ป่า",
    "category": "agave",
    "categoryTh": "อากาเว่ & ปาล์มแคระ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_agave_rosette.bbmodel",
    "color": "#c6ffc1",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Desert",
      "Desert Oasis",
      "Savanna"
    ],
    "glow": false,
    "foodRestore": 12,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 98,
    "name": "Desert Yucca",
    "nameTh": "ยัคคาทะเลทราย",
    "category": "agave",
    "categoryTh": "อากาเว่ & ปาล์มแคระ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_agave_rosette.bbmodel",
    "color": "#eaffd1",
    "heightRange": "0.8–1.3m",
    "biomes": [
      "Desert",
      "Red Desert",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 6,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 99,
    "name": "Desert Sagebrush",
    "nameTh": "พุ่มเซจทะเลทราย",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#dbead6",
    "heightRange": "0.6–1.1m",
    "biomes": [
      "Desert",
      "Badlands",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 100,
    "name": "Tumbleweed Scrub",
    "nameTh": "พุ่มไม้กลิ้งทะเลทราย",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_87.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.9m",
    "biomes": [
      "Desert",
      "Red Desert",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 101,
    "name": "Desert Marigold",
    "nameTh": "ดาวเรืองทะเลทราย",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_74.png",
    "color": "#ffffdb",
    "heightRange": "0.4–0.8m",
    "biomes": [
      "Desert",
      "Badlands",
      "Desert Oasis"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 102,
    "name": "Sturt's Desert Pea",
    "nameTh": "ถั่วทะเลทรายแดง",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_88.png",
    "color": "#ffffff",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Red Desert"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 103,
    "name": "Spinifex Grass",
    "nameTh": "หญ้าหนามสปินิเฟ็กซ์",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_89.png",
    "color": "#fff4d6",
    "heightRange": "0.6–1.1m",
    "biomes": [
      "Red Desert",
      "Savanna"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 104,
    "name": "Savanna Elephant Grass",
    "nameTh": "หญ้าช้างสะวันนา",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_89.png",
    "color": "#f4ffcc",
    "heightRange": "1.2–1.9m",
    "biomes": [
      "Savanna"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 105,
    "name": "Savanna Thornbush",
    "nameTh": "พุ่มหนามสะวันนา",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#d1c68e",
    "heightRange": "0.8–1.3m",
    "biomes": [
      "Savanna",
      "Red Desert"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 106,
    "name": "African Red Hot Poker",
    "nameTh": "ดอกคบเพลิงสะวันนา",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_90.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Savanna",
      "Desert Oasis"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 107,
    "name": "Wild Lavender",
    "nameTh": "ลาเวนเดอร์เมดิเตอร์เรเนียน",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_91.png",
    "color": "#ffffff",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Mediterranean Hills"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 108,
    "name": "Wild Rosemary",
    "nameTh": "โรสแมรี่ป่า",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#c6efd6",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Mediterranean Hills"
    ],
    "glow": false,
    "foodRestore": 8,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 109,
    "name": "Mediterranean Thyme",
    "nameTh": "ไทม์ป่า",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_70.png",
    "color": "#e0f4e0",
    "heightRange": "0.2–0.4m",
    "biomes": [
      "Mediterranean Hills",
      "Chalk Cliffs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 110,
    "name": "Wild Oleander",
    "nameTh": "ยี่โถเมดิเตอร์เรเนียน",
    "category": "shrub",
    "categoryTh": "ไม้พุ่ม 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_woody_shrub.bbmodel",
    "color": "#ffbce0",
    "heightRange": "0.8–1.3m",
    "biomes": [
      "Mediterranean Hills",
      "Desert Oasis"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 111,
    "name": "Steppe Feather Grass",
    "nameTh": "หญ้าขนนกสเตปป์",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_33.png",
    "color": "#ffffef",
    "heightRange": "0.9–1.5m",
    "biomes": [
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 112,
    "name": "Wild Wormwood",
    "nameTh": "โกฐจุฬาลัมพาสเตปป์",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_47.png",
    "color": "#dbf4db",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Steppe Prairie",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 113,
    "name": "Oasis Date Sprout",
    "nameTh": "หน่อปาล์มโอเอซิส",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_92.png",
    "color": "#ffffff",
    "heightRange": "0.9–1.4m",
    "biomes": [
      "Desert Oasis"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 114,
    "name": "Salt Glasswort",
    "nameTh": "ผักเบี้ยทะเลเกลือ",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_95.png",
    "color": "#b7db9e",
    "heightRange": "0.3–0.5m",
    "biomes": [
      "Salt Flats",
      "Mangrove Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 115,
    "name": "Desert Caper Bush",
    "nameTh": "พุ่มเคเปอร์",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#d6f9c6",
    "heightRange": "0.6–1.0m",
    "biomes": [
      "Mediterranean Hills",
      "Desert Oasis",
      "Badlands"
    ],
    "glow": false,
    "foodRestore": 12,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 116,
    "name": "Marram Dune Grass",
    "nameTh": "หญ้าสันทรายชายหาด",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_32.png",
    "color": "#eaffcc",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Beach",
      "Chalk Cliffs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 117,
    "name": "Sea Oats",
    "nameTh": "ข้าวโอ๊ตทะเล",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_33.png",
    "color": "#fff9db",
    "heightRange": "0.9–1.4m",
    "biomes": [
      "Beach"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 118,
    "name": "Beach Morning Glory",
    "nameTh": "ผักบุ้งทะเล",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_35.png",
    "color": "#fff4ff",
    "heightRange": "0.3–0.5m",
    "biomes": [
      "Beach"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 119,
    "name": "Sea Thrift (Armeria)",
    "nameTh": "ซีธริฟต์ริมผา",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_50.png",
    "color": "#ffdbf9",
    "heightRange": "0.4–0.6m",
    "biomes": [
      "Chalk Cliffs",
      "Rocky Coast"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 120,
    "name": "Sea Holly",
    "nameTh": "ซีฮอลลี่สีฟ้าเหล็ก",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_93.png",
    "color": "#ffffff",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Beach",
      "Rocky Coast",
      "Chalk Cliffs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 121,
    "name": "Chalk Hill Violet",
    "nameTh": "ไวโอเล็ตผาชอล์ก",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_61.png",
    "color": "#f9f4ff",
    "heightRange": "0.4–0.6m",
    "biomes": [
      "Chalk Cliffs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 122,
    "name": "Coastal Rock Samphire",
    "nameTh": "แซมไฟร์ผาหิน",
    "category": "herb",
    "categoryTh": "สมุนไพร",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_46.png",
    "color": "#dbffd6",
    "heightRange": "0.4–0.7m",
    "biomes": [
      "Rocky Coast",
      "Chalk Cliffs",
      "Salt Flats"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 123,
    "name": "Sea Buckthorn Bush",
    "nameTh": "พุ่มซีบัคธอร์น",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ffc656",
    "heightRange": "0.7–1.2m",
    "biomes": [
      "Rocky Coast",
      "Beach",
      "Steppe Prairie"
    ],
    "glow": false,
    "foodRestore": 16,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 124,
    "name": "Swamp Cranberry Bush",
    "nameTh": "พุ่มแครนเบอร์รี่พรุ",
    "category": "berry",
    "categoryTh": "พุ่มเบอร์รี่ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_berry_bush.bbmodel",
    "color": "#ff6b7a",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Swamp",
      "Highland Moor"
    ],
    "glow": false,
    "foodRestore": 15,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 125,
    "name": "Trumpet Pitcher",
    "nameTh": "ทรัมเป็ตพิทเชอร์",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_84.png",
    "color": "#ffead6",
    "heightRange": "0.7–1.1m",
    "biomes": [
      "Swamp"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 126,
    "name": "Marsh Marigold",
    "nameTh": "ดาวเรืองหนองน้ำ",
    "category": "wildflower",
    "categoryTh": "ดอกไม้ป่า",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_38.png",
    "color": "#fff9d1",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Swamp",
      "Lake"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 127,
    "name": "Swamp Skunk Cabbage",
    "nameTh": "กะหล่ำพรุ",
    "category": "broadleaf",
    "categoryTh": "พืชใบกว้าง & ทรอปิคอล",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_76.png",
    "color": "#d1f4bc",
    "heightRange": "0.8–1.2m",
    "biomes": [
      "Swamp",
      "Redwood Forest"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 128,
    "name": "Lava Pioneer Fern",
    "nameTh": "เฟิร์นบุกเบิกลาวา",
    "category": "fern",
    "categoryTh": "เฟิร์น & มอส",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_94.png",
    "color": "#ffffff",
    "heightRange": "0.5–0.9m",
    "biomes": [
      "Volcanic Wasteland",
      "Geothermal Springs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 129,
    "name": "Volcanic Silversword",
    "nameTh": "ซิลเวอร์ซอร์ดปล่องภูเขาไฟ",
    "category": "agave",
    "categoryTh": "อากาเว่ & ปาล์มแคระ 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_agave_rosette.bbmodel",
    "color": "#f9ffff",
    "heightRange": "0.6–0.9m",
    "biomes": [
      "Volcanic Wasteland"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 130,
    "name": "Charred Fire Moss",
    "nameTh": "มอสเถ้าภูเขาไฟ",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_95.png",
    "color": "#b78e5b",
    "heightRange": "0.2–0.4m",
    "biomes": [
      "Volcanic Wasteland"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 131,
    "name": "Geothermal Sulfur Lichen",
    "nameTh": "ไลเคนกำมะถัน",
    "category": "rosette",
    "categoryTh": "พืชใบเรียง & ไลเคน",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_95.png",
    "color": "#ffffd6",
    "heightRange": "0.2–0.4m",
    "biomes": [
      "Geothermal Springs",
      "Volcanic Wasteland"
    ],
    "glow": true,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  },
  {
    "id": 132,
    "name": "Sulfur Tuft Mushroom",
    "nameTh": "เห็ดกำมะถันเรืองแสง",
    "category": "mushroom",
    "categoryTh": "เห็ดป่า & เรืองแสง 3D",
    "tier": 2,
    "tierLabel": "3D Model",
    "archetype": "flora_mushroom_cluster.bbmodel",
    "color": "#fff451",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Geothermal Springs",
      "Volcanic Wasteland"
    ],
    "glow": true,
    "foodRestore": 0,
    "forageable": true,
    "nearTree": false
  },
  {
    "id": 133,
    "name": "Hot-Spring Alkali Grass",
    "nameTh": "หญ้าน้ำแร่ทนร้อน",
    "category": "grass",
    "categoryTh": "หญ้า & กก",
    "tier": 1,
    "tierLabel": "Sprite Card",
    "archetype": "grass_73.png",
    "color": "#bcf4ea",
    "heightRange": "0.5–0.8m",
    "biomes": [
      "Geothermal Springs"
    ],
    "glow": false,
    "foodRestore": 0,
    "forageable": false,
    "nearTree": false
  }
];
