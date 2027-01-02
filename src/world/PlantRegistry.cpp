#include "world/PlantRegistry.hpp"

#include <array>
#include <vector>

namespace voxel {

namespace {

[[nodiscard]] constexpr u64 bm(BiomeId b) noexcept {
    return 1ULL << static_cast<u32>(b);
}

constexpr int kBerry   = static_cast<int>(GroundPropKind::FloraBerryBush);
constexpr int kCactT   = static_cast<int>(GroundPropKind::FloraCactusTall);
constexpr int kCactB   = static_cast<int>(GroundPropKind::FloraCactusBarrel);
constexpr int kMushCap = static_cast<int>(GroundPropKind::FloraMushroomCap);
constexpr int kMushClu = static_cast<int>(GroundPropKind::FloraMushroomCluster);
constexpr int kShrub   = static_cast<int>(GroundPropKind::FloraWoodyShrub);
constexpr int kAgave   = static_cast<int>(GroundPropKind::FloraAgaveRosette);
constexpr int kCrop    = static_cast<int>(GroundPropKind::FloraWildCrop);

using FC = FloraCategory;
using FT = FloraTier;
using FM = FloraShaderMode;
using FS = FloraSubstrate;

constexpr BiomeId B_Beach   = BiomeId::Beach;
constexpr BiomeId B_Rocky   = BiomeId::RockyCoast;
constexpr BiomeId B_Lake    = BiomeId::Lake;
constexpr BiomeId B_Swamp   = BiomeId::Swamp;
constexpr BiomeId B_Meadow  = BiomeId::Meadow;
constexpr BiomeId B_Flower  = BiomeId::FlowerValley;
constexpr BiomeId B_Temp    = BiomeId::TemperateForest;
constexpr BiomeId B_Autumn  = BiomeId::AutumnForest;
constexpr BiomeId B_Redwood = BiomeId::RedwoodForest;
constexpr BiomeId B_Taiga   = BiomeId::Taiga;
constexpr BiomeId B_Moor    = BiomeId::HighlandMoor;
constexpr BiomeId B_Alpine  = BiomeId::AlpineTundra;
constexpr BiomeId B_Snow    = BiomeId::SnowPeaks;
constexpr BiomeId B_Savanna = BiomeId::Savanna;
constexpr BiomeId B_Desert  = BiomeId::Desert;
constexpr BiomeId B_Badland = BiomeId::Badlands;
constexpr BiomeId B_Jungle  = BiomeId::TropicalRainforest;
constexpr BiomeId B_Bamboo  = BiomeId::BambooForest;
constexpr BiomeId B_Mangr   = BiomeId::MangroveSwamp;
constexpr BiomeId B_Sakura  = BiomeId::CherryBlossomGrove;
constexpr BiomeId B_Birch   = BiomeId::BirchForest;
constexpr BiomeId B_Medit   = BiomeId::MediterraneanChaparral;
constexpr BiomeId B_Steppe  = BiomeId::SteppePrairie;
constexpr BiomeId B_Polar   = BiomeId::PolarTundra;
constexpr BiomeId B_Glacier = BiomeId::GlacierIceSheet;
constexpr BiomeId B_RedDes  = BiomeId::RedDesert;
constexpr BiomeId B_Salt    = BiomeId::SaltFlats;
constexpr BiomeId B_Oasis   = BiomeId::DesertOasis;
constexpr BiomeId B_Volc    = BiomeId::VolcanicWasteland;
constexpr BiomeId B_Geo     = BiomeId::GeothermalSprings;
constexpr BiomeId B_Karst   = BiomeId::KarstPeaks;
constexpr BiomeId B_Chalk   = BiomeId::ChalkCliffs;

// Master table of all 134 Real-World Terrestrial Flora Species (0..133):
//   92 Tier-1 Card Species (u_GrassArray layers 32..95)
// + 42 Tier-2 3D Volumetric Species (8 sculpted Blockbench .bbmodel archetypes)
// = 134 Terrestrial Species (+ 40 existing Aquatic/Marine Flora = 174 Total!)
const std::array<FloraSpeciesDef, kTerrestrialFloraCount> kFloraCatalog{{
    // === Group 1: Meadow, Flower Valley & Cherry Blossom Grove (0..21 — 22 species) ===
    {  0, "Meadow Fescue",          "หญ้าเฟสคิวทุ่ง",          FC::Grass,      FT::Tier1Card,   FM::NormalGrass,    FS::FertileSoil, 32, {0.96f, 1.00f, 0.94f}, 0.55f, 0.95f, 0.85f, 1.20f, bm(B_Meadow)|bm(B_Steppe)|bm(B_Flower), 1.40f, 0.0f, 0.0f, false, false},
    {  1, "Golden Oatgrass",        "หญ้าโอ๊ตป่าทอง",          FC::Grass,      FT::Tier1Card,   FM::NormalGrass,    FS::FertileSoil, 33, {1.00f, 0.98f, 0.90f}, 0.85f, 1.45f, 0.85f, 1.18f, bm(B_Meadow)|bm(B_Steppe)|bm(B_Savanna), 1.25f, 0.0f, 0.0f, false, false},
    {  2, "White Clover",           "โคลเวอร์ขาว",             FC::Rosette,    FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 34, {1.00f, 1.00f, 1.00f}, 0.32f, 0.52f, 0.90f, 1.25f, bm(B_Meadow)|bm(B_Flower)|bm(B_Birch), 1.20f, 0.0f, 0.0f, false, false},
    {  3, "Red Clover",             "โคลเวอร์แดง",             FC::Rosette,    FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 35, {1.00f, 1.00f, 1.00f}, 0.35f, 0.56f, 0.90f, 1.25f, bm(B_Meadow)|bm(B_Flower), 1.05f, 0.0f, 0.0f, false, false},
    {  4, "Oxeye Daisy",            "เดซี่ทุ่งขาว",             FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 36, {1.00f, 1.00f, 1.00f}, 0.58f, 0.96f, 0.88f, 1.18f, bm(B_Meadow)|bm(B_Flower)|bm(B_Chalk), 1.35f, 0.0f, 0.0f, false, false},
    {  5, "Wild Dandelion",         "แดนดิไลออน",             FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 37, {1.00f, 1.00f, 1.00f}, 0.45f, 0.78f, 0.85f, 1.15f, bm(B_Meadow)|bm(B_Flower)|bm(B_Temp), 1.25f, 0.0f, 0.0f, false, false},
    {  6, "Meadow Buttercup",       "บัตเตอร์คัพทอง",          FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 38, {1.00f, 1.00f, 1.00f}, 0.48f, 0.82f, 0.85f, 1.15f, bm(B_Meadow)|bm(B_Flower), 1.15f, 0.0f, 0.0f, false, false},
    {  7, "Corn Poppy",             "ป๊อปปี้แดง",              FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 39, {1.00f, 1.00f, 1.00f}, 0.62f, 1.02f, 0.86f, 1.16f, bm(B_Meadow)|bm(B_Flower)|bm(B_Steppe), 1.10f, 0.0f, 0.0f, false, false},
    {  8, "Blue Cornflower",        "คอร์นฟลาวเวอร์น้ำเงิน",    FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 40, {1.00f, 1.00f, 1.00f}, 0.58f, 0.96f, 0.86f, 1.16f, bm(B_Meadow)|bm(B_Flower), 1.15f, 0.0f, 0.0f, false, false},
    {  9, "Wild Lupine",            "ลูปินม่วง",               FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 41, {1.00f, 1.00f, 1.00f}, 0.95f, 1.52f, 0.86f, 1.18f, bm(B_Flower)|bm(B_Taiga)|bm(B_Moor), 1.25f, 0.0f, 0.0f, false, false},
    { 10, "Pink Lupine",            "ลูปินชมพู",              FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 42, {1.00f, 1.00f, 1.00f}, 0.92f, 1.48f, 0.86f, 1.18f, bm(B_Flower)|bm(B_Sakura), 1.25f, 0.0f, 0.0f, false, false},
    { 11, "Wild Tulip (Red)",       "ทิวลิปป่าแดง",            FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 43, {1.00f, 1.00f, 1.00f}, 0.56f, 0.88f, 0.84f, 1.12f, bm(B_Flower)|bm(B_Steppe), 1.10f, 0.0f, 0.0f, false, false},
    { 12, "Wild Tulip (Gold)",      "ทิวลิปป่าทอง",            FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 44, {1.00f, 1.00f, 1.00f}, 0.56f, 0.88f, 0.84f, 1.12f, bm(B_Flower)|bm(B_Meadow), 1.05f, 0.0f, 0.0f, false, false},
    { 13, "Goldenrod",              "สร้อยทองทุ่ง",            FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 45, {1.00f, 1.00f, 1.00f}, 0.92f, 1.46f, 0.88f, 1.20f, bm(B_Meadow)|bm(B_Autumn)|bm(B_Steppe), 1.10f, 0.0f, 0.0f, false, false},
    { 14, "Wild Chamomile",         "คาโมมายล์ป่า",            FC::Herb,       FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 46, {1.00f, 1.00f, 1.00f}, 0.44f, 0.72f, 0.85f, 1.15f, bm(B_Meadow)|bm(B_Flower)|bm(B_Medit), 1.00f, 0.0f, 0.0f, false, false},
    { 15, "Yarrow Herb",            "ยาร์โรว์สมุนไพร",         FC::Herb,       FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 47, {1.00f, 1.00f, 1.00f}, 0.62f, 1.00f, 0.86f, 1.16f, bm(B_Meadow)|bm(B_Moor)|bm(B_Steppe), 1.00f, 0.0f, 0.0f, false, false},
    { 16, "Wild Sunflower",         "ทานตะวันป่า",             FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 48, {1.00f, 1.00f, 1.00f}, 1.38f, 1.92f, 0.92f, 1.24f, bm(B_Meadow)|bm(B_Steppe)|bm(B_Savanna), 0.72f, 0.0f, 0.0f, false, false},
    { 17, "Japanese Camellia",      "ดอกคาเมลเลีย",            FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kShrub, {1.05f, 0.78f, 0.86f}, 0.82f, 1.28f, 0.85f, 1.25f, bm(B_Sakura), 1.20f, 0.0f, 0.0f, true, false},
    { 18, "Red Spider Lily",        "พลับพลึงแดงฮิกังบานะ",    FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 49, {1.00f, 1.00f, 1.00f}, 0.68f, 1.08f, 0.88f, 1.18f, bm(B_Sakura)|bm(B_Bamboo), 1.20f, 0.0f, 0.0f, false, false},
    { 19, "Japanese Anemone",       "อะนีโมนีซากุระ",          FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 50, {1.00f, 1.00f, 1.00f}, 0.68f, 1.10f, 0.86f, 1.16f, bm(B_Sakura)|bm(B_Flower), 1.30f, 0.0f, 0.0f, false, false},
    { 20, "Wild Emmer Wheat",       "ข้าวสาลีป่า",             FC::WildCrop,   FT::Tier2Prop3D, FM::NormalGrass,    FS::FertileSoil, kCrop,  {1.06f, 0.94f, 0.64f}, 0.85f, 1.22f, 0.85f, 1.22f, bm(B_Meadow)|bm(B_Steppe), 1.05f, 0.0f, 12.0f, true, false},
    { 21, "Wild Blue Flax",         "ป่านฟลักซ์ป่า",           FC::WildCrop,   FT::Tier2Prop3D, FM::Flower,         FS::FertileSoil, kCrop,  {0.78f, 0.94f, 1.12f}, 0.82f, 1.18f, 0.82f, 1.18f, bm(B_Meadow)|bm(B_Flower), 1.05f, 0.0f, 6.0f,  true, false},

    // === Group 2: Temperate, Birch, Autumn & Redwood Forests (22..45 — 24 species) ===
    { 22, "Bracken Fern",           "เฟิร์นกูดป่า",             FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 51, {0.98f, 1.00f, 0.92f}, 0.82f, 1.42f, 0.92f, 1.28f, bm(B_Temp)|bm(B_Birch)|bm(B_Autumn)|bm(B_Redwood), 1.50f, 0.0f, 0.0f, false, false},
    { 23, "Sword Fern",             "เฟิร์นดาบเรดวูด",          FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 52, {0.94f, 1.00f, 0.94f}, 0.72f, 1.25f, 0.94f, 1.32f, bm(B_Redwood)|bm(B_Taiga)|bm(B_Temp), 1.55f, 0.0f, 0.0f, false, false},
    { 24, "Lady Fern",              "เฟิร์นขนนกอ่อน",           FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 53, {0.98f, 1.02f, 0.94f}, 0.65f, 1.12f, 0.90f, 1.24f, bm(B_Temp)|bm(B_Birch)|bm(B_Redwood), 1.25f, 0.0f, 0.0f, false, false},
    { 25, "Woodland Bluebell",      "บลูเบลล์ป่า",              FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 54, {1.00f, 1.00f, 1.00f}, 0.48f, 0.80f, 0.85f, 1.15f, bm(B_Temp)|bm(B_Birch)|bm(B_Flower), 1.20f, 0.0f, 0.0f, false, false},
    { 26, "Lily of the Valley",     "ลิลลี่ออฟเดอะวัลเลย์",     FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 55, {1.00f, 1.00f, 1.00f}, 0.42f, 0.68f, 0.84f, 1.12f, bm(B_Birch)|bm(B_Temp), 1.05f, 0.0f, 0.0f, false, false},
    { 27, "Purple Foxglove",        "ฟ็อกซ์โกลฟ",              FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 56, {1.00f, 1.00f, 1.00f}, 1.05f, 1.62f, 0.86f, 1.18f, bm(B_Temp)|bm(B_Redwood)|bm(B_Autumn), 1.00f, 0.0f, 0.0f, false, false},
    { 28, "Wood Sorrel",            "ส้มกบป่า",                FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 57, {1.00f, 1.00f, 1.00f}, 0.28f, 0.48f, 0.88f, 1.22f, bm(B_Redwood)|bm(B_Taiga)|bm(B_Temp), 1.20f, 0.0f, 0.0f, false, false},
    { 29, "White Trillium",         "ทริลเลียมสามกลีบ",         FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 58, {1.00f, 1.00f, 1.00f}, 0.46f, 0.72f, 0.85f, 1.15f, bm(B_Redwood)|bm(B_Temp), 0.95f, 0.0f, 0.0f, false, false},
    { 30, "Wild Garlic (Ramsons)",  "กระเทียมป่า",             FC::Herb,       FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 59, {1.00f, 1.00f, 1.00f}, 0.52f, 0.84f, 0.88f, 1.18f, bm(B_Temp)|bm(B_Birch), 1.00f, 0.0f, 0.0f, false, false},
    { 31, "Stinging Nettle",        "ตำแยป่า",                 FC::Herb,       FT::Tier1Card,   FM::NormalGrass,    FS::FertileSoil, 60, {0.96f, 1.00f, 0.94f}, 0.65f, 1.10f, 0.86f, 1.16f, bm(B_Temp)|bm(B_Swamp)|bm(B_Birch), 0.95f, 0.0f, 0.0f, false, false},
    { 32, "Woodland Violet",        "ไวโอเล็ตป่า",              FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 61, {1.00f, 1.00f, 1.00f}, 0.36f, 0.58f, 0.84f, 1.14f, bm(B_Temp)|bm(B_Birch)|bm(B_Autumn), 1.10f, 0.0f, 0.0f, false, false},
    { 33, "Autumn Crocus",          "โครคัสฤดูใบไม้ร่วง",       FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 62, {1.00f, 1.00f, 1.00f}, 0.40f, 0.66f, 0.84f, 1.14f, bm(B_Autumn)|bm(B_Meadow), 1.35f, 0.0f, 0.0f, false, false},
    { 34, "Wild Blackberry Bush",   "พุ่มแบล็กเบอร์รี่",        FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {0.72f, 0.64f, 0.84f}, 0.82f, 1.24f, 0.88f, 1.26f, bm(B_Temp)|bm(B_Birch)|bm(B_Autumn), 1.15f, 0.0f, 16.0f, true, false},
    { 35, "Wild Raspberry Bush",    "พุ่มราสป์เบอร์รี่",         FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {1.08f, 0.68f, 0.76f}, 0.78f, 1.18f, 0.84f, 1.20f, bm(B_Temp)|bm(B_Birch)|bm(B_Flower), 1.10f, 0.0f, 16.0f, true, false},
    { 36, "Red Currant Bush",       "พุ่มเคอร์แรนต์แดง",        FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {1.12f, 0.62f, 0.58f}, 0.76f, 1.14f, 0.82f, 1.18f, bm(B_Birch)|bm(B_Autumn)|bm(B_Taiga), 1.05f, 0.0f, 14.0f, true, false},
    { 37, "Black Currant Bush",     "พุ่มเคอร์แรนต์ดำ",         FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {0.66f, 0.72f, 0.78f}, 0.78f, 1.16f, 0.84f, 1.18f, bm(B_Temp)|bm(B_Swamp)|bm(B_Birch), 0.95f, 0.0f, 14.0f, true, false},
    { 38, "Porcini Mushroom",       "เห็ดพอร์ชินี",             FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushCap, {0.72f, 0.50f, 0.34f}, 0.58f, 0.96f, 0.62f, 0.98f, bm(B_Temp)|bm(B_Birch)|bm(B_Autumn), 1.20f, 0.0f, 18.0f, true, true},
    { 39, "Golden Chanterelle",     "เห็ดชานเทอเรลทอง",        FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushClu, {1.06f, 0.84f, 0.24f}, 0.55f, 0.92f, 0.58f, 0.95f, bm(B_Birch)|bm(B_Temp)|bm(B_Redwood), 1.25f, 0.0f, 20.0f, true, true},
    { 40, "Black Morel",            "เห็ดมอเรลรังผึ้ง",          FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::Volcanic,    kMushClu, {0.48f, 0.38f, 0.30f}, 0.55f, 0.90f, 0.55f, 0.88f, bm(B_Autumn)|bm(B_Temp)|bm(B_Volc), 0.95f, 0.0f, 22.0f, true, true},
    { 41, "Parasol Mushroom",       "เห็ดร่มใหญ่",              FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushCap, {0.96f, 0.90f, 0.78f}, 0.78f, 1.18f, 0.72f, 1.10f, bm(B_Meadow)|bm(B_Birch)|bm(B_Temp), 0.90f, 0.0f, 15.0f, true, true},
    { 42, "Oyster Mushroom",        "เห็ดนางรมป่า",             FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushClu, {0.94f, 0.92f, 0.86f}, 0.54f, 0.88f, 0.62f, 0.96f, bm(B_Redwood)|bm(B_Temp)|bm(B_Swamp), 1.05f, 0.0f, 16.0f, true, true},
    { 43, "Shiitake Cluster",       "เห็ดหอมชิตาเกะ",           FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushCap, {0.58f, 0.42f, 0.30f}, 0.54f, 0.88f, 0.60f, 0.92f, bm(B_Bamboo)|bm(B_Sakura)|bm(B_Temp), 1.10f, 0.0f, 18.0f, true, true},
    { 44, "Wild Carrot",            "แครอทป่า",                FC::WildCrop,   FT::Tier2Prop3D, FM::Flower,         FS::FertileSoil, kCrop,  {0.96f, 1.02f, 0.94f}, 0.68f, 1.02f, 0.74f, 1.06f, bm(B_Meadow)|bm(B_Birch)|bm(B_Temp), 0.95f, 0.0f, 16.0f, true, false},
    { 45, "Wild Onion",             "หอมป่า",                  FC::WildCrop,   FT::Tier2Prop3D, FM::Flower,         FS::FertileSoil, kCrop,  {0.92f, 0.82f, 1.06f}, 0.65f, 0.98f, 0.70f, 1.02f, bm(B_Steppe)|bm(B_Temp)|bm(B_Meadow), 0.90f, 0.0f, 14.0f, true, false},

    // === Group 3: Taiga, Highland Moor, Alpine Tundra, Polar Tundra, Snow & Glacier (46..65 — 20 species) ===
    { 46, "Scottish Heather",       "ดอกเฮเทอร์ม่วง",           FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  63, {1.00f, 1.00f, 1.00f}, 0.46f, 0.82f, 0.90f, 1.24f, bm(B_Moor)|bm(B_Taiga), 1.65f, 0.0f, 0.0f, false, false},
    { 47, "White Heather",          "เฮเทอร์ขาว",              FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  64, {1.00f, 1.00f, 1.00f}, 0.44f, 0.78f, 0.88f, 1.20f, bm(B_Moor)|bm(B_Alpine), 0.90f, 0.0f, 0.0f, false, false},
    { 48, "Moorland Cotton Grass",  "หญ้าปุยฝ้าย",             FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  65, {1.00f, 1.00f, 1.00f}, 0.56f, 0.96f, 0.86f, 1.18f, bm(B_Moor)|bm(B_Polar)|bm(B_Swamp), 1.35f, 0.0f, 0.0f, false, false},
    { 49, "Boreal Fireweed",        "ไฟร์วีดชมพู",             FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::Volcanic,    66, {1.00f, 1.00f, 1.00f}, 0.95f, 1.50f, 0.86f, 1.18f, bm(B_Taiga)|bm(B_Alpine)|bm(B_Volc), 1.20f, 0.0f, 0.0f, false, false},
    { 50, "Alpine Edelweiss",       "เอเดลไวส์เทือกเขาแอลป์",   FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  67, {1.00f, 1.00f, 1.00f}, 0.34f, 0.58f, 0.82f, 1.12f, bm(B_Alpine)|bm(B_Snow), 1.35f, 0.0f, 0.0f, false, false},
    { 51, "Alpine Gentian",         "เจนเชียนน้ำเงินแอลป์",     FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  68, {1.00f, 1.00f, 1.00f}, 0.32f, 0.56f, 0.82f, 1.12f, bm(B_Alpine)|bm(B_Moor), 1.25f, 0.0f, 0.0f, false, false},
    { 52, "Arctic Poppy",           "ป๊อปปี้อาร์กติก",          FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  69, {1.00f, 1.00f, 1.00f}, 0.36f, 0.62f, 0.82f, 1.12f, bm(B_Polar)|bm(B_Alpine)|bm(B_Glacier), 1.40f, 0.0f, 0.0f, false, false},
    { 53, "Purple Saxifrage",       "แซกซิฟราจขั้วโลก",        FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  70, {1.00f, 1.00f, 1.00f}, 0.24f, 0.42f, 0.86f, 1.18f, bm(B_Polar)|bm(B_Glacier)|bm(B_Snow), 1.30f, 0.0f, 0.0f, false, false},
    { 54, "Reindeer Lichen",        "ไลเคนกวางเรนเดียร์",      FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  71, {1.00f, 1.00f, 1.00f}, 0.24f, 0.44f, 0.90f, 1.28f, bm(B_Polar)|bm(B_Taiga)|bm(B_Alpine)|bm(B_Glacier), 1.55f, 0.0f, 0.0f, false, false},
    { 55, "Boreal Feather Moss",    "มอสขนนกไทกา",            FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 72, {1.00f, 1.00f, 1.00f}, 0.22f, 0.40f, 0.92f, 1.30f, bm(B_Taiga)|bm(B_Redwood), 1.35f, 0.0f, 0.0f, false, false},
    { 56, "Tundra Sedge",           "กกทุนดรา",               FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::AlpineCold,  73, {1.00f, 1.00f, 1.00f}, 0.40f, 0.70f, 0.86f, 1.18f, bm(B_Polar)|bm(B_Alpine)|bm(B_Snow), 1.45f, 0.0f, 0.0f, false, false},
    { 57, "Mountain Arnica",        "อาร์นิกาภูเขา",           FC::Herb,       FT::Tier1Card,   FM::Flower,         FS::AlpineCold,  74, {1.00f, 1.00f, 1.00f}, 0.48f, 0.80f, 0.84f, 1.14f, bm(B_Alpine)|bm(B_Moor), 1.10f, 0.0f, 0.0f, false, false},
    { 58, "Wild Blueberry Bush",    "พุ่มบลูเบอร์รี่ป่า",        FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::AlpineCold,  kBerry, {0.66f, 0.78f, 1.08f}, 0.65f, 1.02f, 0.74f, 1.10f, bm(B_Taiga)|bm(B_Moor)|bm(B_Birch), 1.35f, 0.0f, 16.0f, true, false},
    { 59, "Lingonberry Bush",       "พุ่มลิงกอนเบอร์รี่",       FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::AlpineCold,  kBerry, {1.08f, 0.56f, 0.58f}, 0.56f, 0.88f, 0.66f, 0.98f, bm(B_Taiga)|bm(B_Polar), 1.25f, 0.0f, 15.0f, true, false},
    { 60, "Arctic Cloudberry",      "พุ่มคลาวด์เบอร์รี่",       FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::AlpineCold,  kBerry, {1.10f, 0.82f, 0.44f}, 0.52f, 0.82f, 0.64f, 0.94f, bm(B_Polar)|bm(B_Moor)|bm(B_Swamp), 1.15f, 0.0f, 18.0f, true, false},
    { 61, "Juniper Shrub",          "พุ่มจูนิเปอร์",            FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::AlpineCold,  kShrub, {0.68f, 0.82f, 0.78f}, 0.68f, 1.12f, 0.78f, 1.18f, bm(B_Taiga)|bm(B_Moor)|bm(B_Alpine), 1.15f, 0.0f, 8.0f,  true, false},
    { 62, "Yellow Gorse Bush",      "พุ่มกอร์สหนามทอง",        FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::RockyCliff,  kShrub, {1.08f, 0.96f, 0.42f}, 0.74f, 1.18f, 0.80f, 1.22f, bm(B_Moor)|bm(B_Rocky)|bm(B_Chalk), 1.20f, 0.0f, 0.0f,  true, false},
    { 63, "Dwarf Alpine Azalea",    "อาซาเลียแคระแอลป์",       FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::AlpineCold,  kShrub, {1.06f, 0.64f, 0.84f}, 0.48f, 0.78f, 0.62f, 0.94f, bm(B_Alpine)|bm(B_Moor)|bm(B_Snow), 1.10f, 0.0f, 0.0f,  true, false},
    { 64, "Fly Agaric (Amanita)",   "เห็ดอะมานิต้าแดงจุดขาว",   FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushCap, {1.08f, 0.28f, 0.24f}, 0.62f, 1.02f, 0.62f, 1.00f, bm(B_Taiga)|bm(B_Birch)|bm(B_Redwood), 1.15f, 0.0f, 0.0f, true, true},
    { 65, "Red Russula",            "เห็ดรัซซูลาแดง",           FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushCap, {0.98f, 0.44f, 0.46f}, 0.52f, 0.86f, 0.56f, 0.88f, bm(B_Taiga)|bm(B_Temp), 0.95f, 0.0f, 10.0f, true, true},

    // === Group 4: Tropical Rainforest, Bamboo, Mangrove & Karst Peaks (66..89 — 24 species) ===
    { 66, "Monstera Deliciosa",     "มอนสเตอร่าใบแฉก",         FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 75, {1.00f, 1.00f, 1.00f}, 0.95f, 1.55f, 1.05f, 1.42f, bm(B_Jungle)|bm(B_Karst), 1.55f, 0.0f, 0.0f, false, false},
    { 67, "Giant Elephant Ear",     "บอนยักษ์อโลคาเซีย",       FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 76, {1.00f, 1.00f, 1.00f}, 1.05f, 1.68f, 1.08f, 1.48f, bm(B_Jungle)|bm(B_Mangr)|bm(B_Swamp), 1.45f, 0.0f, 0.0f, false, false},
    { 68, "Bird of Paradise",       "ปักษาสวรรค์",             FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 77, {1.00f, 1.00f, 1.00f}, 0.95f, 1.52f, 0.92f, 1.25f, bm(B_Jungle)|bm(B_Oasis), 1.15f, 0.0f, 0.0f, false, false},
    { 69, "Lobster-Claw Heliconia", "ธรรมรักษาเฮลิโคเนีย",     FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 78, {1.00f, 1.00f, 1.00f}, 1.05f, 1.65f, 0.92f, 1.25f, bm(B_Jungle)|bm(B_Bamboo), 1.20f, 0.0f, 0.0f, false, false},
    { 70, "Red Torch Ginger",       "ดาหลาแดง",               FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 79, {1.00f, 1.00f, 1.00f}, 0.92f, 1.45f, 0.90f, 1.22f, bm(B_Jungle), 1.10f, 0.0f, 0.0f, false, false},
    { 71, "Wild Hibiscus",          "ชบาป่าเขตร้อน",           FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 80, {1.00f, 1.00f, 1.00f}, 0.80f, 1.26f, 0.92f, 1.24f, bm(B_Jungle)|bm(B_Mangr), 1.15f, 0.0f, 0.0f, false, false},
    { 72, "Tropical Orchid",        "กล้วยไม้ป่าสีบานเย็น",     FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 81, {1.00f, 1.00f, 1.00f}, 0.65f, 1.05f, 0.86f, 1.18f, bm(B_Jungle)|bm(B_Karst), 1.10f, 0.0f, 0.0f, false, false},
    { 73, "Guilin Cliff Orchid",    "กล้วยไม้ผาหินปูนขาว",      FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::RockyCliff,  82, {1.00f, 1.00f, 1.00f}, 0.62f, 1.00f, 0.86f, 1.16f, bm(B_Karst)|bm(B_Bamboo), 1.30f, 0.0f, 0.0f, false, false},
    { 74, "Rafflesia Arnoldii",     "บัวผุดยักษ์",              FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 83, {1.00f, 1.00f, 1.00f}, 0.42f, 0.66f, 1.12f, 1.48f, bm(B_Jungle), 0.35f, 0.0f, 0.0f, false, false},
    { 75, "Nepenthes Pitcher",      "หม้อข้าวหม้อแกงลิง",      FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 84, {1.00f, 1.00f, 1.00f}, 0.68f, 1.12f, 0.88f, 1.18f, bm(B_Jungle)|bm(B_Swamp), 0.90f, 0.0f, 0.0f, false, false},
    { 76, "Tree Fern Frond",        "เฟิร์นต้นกูดยักษ์",        FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 51, {0.72f, 1.04f, 0.68f}, 1.15f, 1.75f, 1.08f, 1.46f, bm(B_Jungle)|bm(B_Karst), 1.40f, 0.0f, 0.0f, false, false},
    { 77, "Maidenhair Fern",        "เฟิร์นก้านดำ",             FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::RockyCliff,  53, {0.82f, 1.06f, 0.80f}, 0.56f, 0.96f, 0.88f, 1.20f, bm(B_Karst)|bm(B_Bamboo), 1.35f, 0.0f, 0.0f, false, false},
    { 78, "Young Bamboo Shoots",    "หน่อไผ่ป่า",              FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 85, {1.00f, 1.00f, 1.00f}, 0.95f, 1.65f, 0.90f, 1.22f, bm(B_Bamboo)|bm(B_Karst), 1.65f, 0.0f, 0.0f, false, false},
    { 79, "Asian Wild Ginger",      "ขิงป่าเขตร้อน",           FC::WildCrop,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kCrop,  {0.88f, 1.02f, 0.72f}, 0.76f, 1.14f, 0.78f, 1.14f, bm(B_Bamboo)|bm(B_Jungle), 1.15f, 0.0f, 14.0f, true, false},
    { 80, "Cobra Lily",             "ว่านงูเห่าป่า",            FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 84, {0.86f, 1.02f, 0.82f}, 0.65f, 1.06f, 0.86f, 1.16f, bm(B_Bamboo)|bm(B_Swamp), 0.95f, 0.0f, 0.0f, false, false},
    { 81, "Mangrove Fern",          "ปรงทะเลชายเลน",           FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 52, {0.84f, 0.98f, 0.72f}, 0.78f, 1.32f, 0.94f, 1.28f, bm(B_Mangr), 1.60f, 0.0f, 0.0f, false, false},
    { 82, "Tropical Spider Lily",   "พลับพลึงทะเลขาว",         FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    50, {1.06f, 1.06f, 1.04f}, 0.68f, 1.12f, 0.90f, 1.22f, bm(B_Mangr)|bm(B_Beach), 1.10f, 0.0f, 0.0f, false, false},
    { 83, "Giant Bromeliad",        "สับปะรดสีป่า",            FC::AgaveRosette,FT::Tier2Prop3D,FM::HardyEvergreen, FS::FertileSoil, kAgave, {1.08f, 0.64f, 0.48f}, 0.62f, 0.98f, 0.72f, 1.08f, bm(B_Jungle)|bm(B_Karst), 1.15f, 0.0f, 0.0f,  true, false},
    { 84, "Wild Coffee Bush",       "พุ่มกาแฟป่า",             FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {1.06f, 0.52f, 0.46f}, 0.88f, 1.32f, 0.88f, 1.28f, bm(B_Jungle)|bm(B_Karst), 1.10f, 0.0f, 14.0f, true, false},
    { 85, "Tropical Guava Shrub",   "พุ่มฝรั่งป่า",             FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {0.82f, 1.06f, 0.64f}, 0.86f, 1.28f, 0.88f, 1.26f, bm(B_Jungle)|bm(B_Savanna), 1.00f, 0.0f, 18.0f, true, false},
    { 86, "Bioluminescent Mycena",  "เห็ดไมซีนาเรืองแสง",      FC::Mushroom,   FT::Tier2Prop3D, FM::Bioluminescent, FS::FertileSoil, kMushClu, {0.38f, 1.08f, 0.92f}, 0.48f, 0.82f, 0.54f, 0.88f, bm(B_Jungle)|bm(B_Swamp)|bm(B_Mangr), 1.00f, 0.88f, 8.0f, true, true},
    { 87, "Ghost Fungus",           "เห็ดผีเรืองแสง",           FC::Mushroom,   FT::Tier2Prop3D, FM::Bioluminescent, FS::FertileSoil, kMushCap, {0.62f, 1.06f, 0.78f}, 0.56f, 0.90f, 0.60f, 0.94f, bm(B_Redwood)|bm(B_Swamp)|bm(B_Bamboo), 0.90f, 0.76f, 0.0f, true, true},
    { 88, "Veiled Lady Mushroom",   "เห็ดเยื่อไผ่",             FC::Mushroom,   FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kMushCap, {1.04f, 1.02f, 0.96f}, 0.62f, 0.96f, 0.56f, 0.88f, bm(B_Bamboo)|bm(B_Jungle), 0.80f, 0.0f, 20.0f, true, true},
    { 89, "Wild Caladium",          "บอนสีป่า",                FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 86, {1.00f, 1.00f, 1.00f}, 0.65f, 1.08f, 0.92f, 1.26f, bm(B_Jungle)|bm(B_Mangr), 1.15f, 0.0f, 0.0f, false, false},

    // === Group 5: Desert, Red Desert, Badlands, Oasis, Salt Flats, Savanna, Mediterranean & Steppe (90..115 — 26 species) ===
    { 90, "Saguaro Cactus",         "กระบองเพชรซากัวโร",        FC::Cactus,     FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kCactT, {0.96f, 1.02f, 0.92f}, 0.85f, 1.52f, 0.82f, 1.25f, bm(B_Desert)|bm(B_Badland), 1.45f, 0.0f, 10.0f, true, false},
    { 91, "Organ Pipe Cactus",      "กระบองเพชรไปป์ออร์แกน",    FC::Cactus,     FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kCactT, {0.82f, 1.04f, 0.96f}, 0.72f, 1.28f, 0.88f, 1.32f, bm(B_RedDes)|bm(B_Desert), 1.30f, 0.0f, 10.0f, true, false},
    { 92, "Red Outback Cactus",     "กระบองเพชรทะเลทรายแดง",   FC::Cactus,     FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kCactT, {0.94f, 0.96f, 0.80f}, 0.68f, 1.18f, 0.80f, 1.16f, bm(B_RedDes)|bm(B_Badland), 1.25f, 0.0f, 8.0f,  true, false},
    { 93, "Golden Barrel Cactus",   "กระบองเพชรถังทอง",        FC::Cactus,     FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kCactB, {1.02f, 1.02f, 0.86f}, 0.68f, 1.15f, 0.76f, 1.22f, bm(B_Desert)|bm(B_RedDes)|bm(B_Badland), 1.40f, 0.0f, 8.0f, true, false},
    { 94, "Prickly Pear Cactus",    "กระบองเพชรแพดเดิล",       FC::Cactus,     FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kCactB, {1.04f, 0.84f, 0.76f}, 0.64f, 1.06f, 0.88f, 1.30f, bm(B_Desert)|bm(B_Savanna)|bm(B_Medit), 1.30f, 0.0f, 14.0f, true, false},
    { 95, "Hedgehog Cactus",        "กระบองเพชรเม่นดอกแดง",    FC::Cactus,     FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kCactB, {1.08f, 0.74f, 0.88f}, 0.48f, 0.82f, 0.64f, 1.00f, bm(B_RedDes)|bm(B_Badland), 1.15f, 0.0f, 10.0f, true, false},
    { 96, "Blue Agave",             "อากาเว่สีฟ้า",            FC::AgaveRosette,FT::Tier2Prop3D,FM::HardyEvergreen, FS::AridSand,    kAgave, {0.72f, 0.96f, 1.06f}, 0.76f, 1.22f, 0.84f, 1.28f, bm(B_Desert)|bm(B_Badland)|bm(B_Medit), 1.25f, 0.0f, 8.0f, true, false},
    { 97, "Wild Aloe Vera",         "ว่านหางจระเข้ป่า",         FC::AgaveRosette,FT::Tier2Prop3D,FM::HardyEvergreen, FS::AridSand,    kAgave, {0.78f, 1.06f, 0.76f}, 0.58f, 0.96f, 0.68f, 1.04f, bm(B_Desert)|bm(B_Oasis)|bm(B_Savanna), 1.20f, 0.0f, 12.0f, true, false},
    { 98, "Desert Yucca",           "ยัคคาทะเลทราย",           FC::AgaveRosette,FT::Tier2Prop3D,FM::HardyEvergreen, FS::AridSand,    kAgave, {0.92f, 1.00f, 0.82f}, 0.84f, 1.32f, 0.82f, 1.22f, bm(B_Desert)|bm(B_RedDes)|bm(B_Steppe), 1.15f, 0.0f, 6.0f, true, false},
    { 99, "Desert Sagebrush",       "พุ่มเซจทะเลทราย",         FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kShrub, {0.86f, 0.92f, 0.84f}, 0.64f, 1.06f, 0.78f, 1.22f, bm(B_Desert)|bm(B_Badland)|bm(B_Steppe), 1.35f, 0.0f, 0.0f, true, false},
    {100, "Tumbleweed Scrub",       "พุ่มไม้กลิ้งทะเลทราย",     FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    87, {1.00f, 1.00f, 1.00f}, 0.52f, 0.88f, 0.86f, 1.22f, bm(B_Desert)|bm(B_RedDes)|bm(B_Badland), 1.45f, 0.0f, 0.0f, false, false},
    {101, "Desert Marigold",        "ดาวเรืองทะเลทราย",        FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::AridSand,    74, {1.06f, 1.02f, 0.86f}, 0.44f, 0.76f, 0.82f, 1.14f, bm(B_Desert)|bm(B_Badland)|bm(B_Oasis), 1.15f, 0.0f, 0.0f, false, false},
    {102, "Sturt's Desert Pea",     "ถั่วทะเลทรายแดง",         FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::AridSand,    88, {1.00f, 1.00f, 1.00f}, 0.42f, 0.72f, 0.86f, 1.18f, bm(B_RedDes), 1.55f, 0.0f, 0.0f, false, false},
    {103, "Spinifex Grass",         "หญ้าหนามสปินิเฟ็กซ์",      FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    89, {1.00f, 0.96f, 0.84f}, 0.58f, 1.06f, 0.92f, 1.28f, bm(B_RedDes)|bm(B_Savanna), 1.55f, 0.0f, 0.0f, false, false},
    {104, "Savanna Elephant Grass", "หญ้าช้างสะวันนา",         FC::Grass,      FT::Tier1Card,   FM::NormalGrass,    FS::FertileSoil, 89, {0.96f, 1.02f, 0.80f}, 1.25f, 1.92f, 0.95f, 1.32f, bm(B_Savanna), 1.50f, 0.0f, 0.0f, false, false},
    {105, "Savanna Thornbush",      "พุ่มหนามสะวันนา",         FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kShrub, {0.82f, 0.78f, 0.56f}, 0.78f, 1.26f, 0.88f, 1.34f, bm(B_Savanna)|bm(B_RedDes), 1.25f, 0.0f, 0.0f, true, false},
    {106, "African Red Hot Poker",  "ดอกคบเพลิงสะวันนา",       FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 90, {1.00f, 1.00f, 1.00f}, 0.95f, 1.50f, 0.86f, 1.18f, bm(B_Savanna)|bm(B_Oasis), 1.15f, 0.0f, 0.0f, false, false},
    {107, "Wild Lavender",          "ลาเวนเดอร์เมดิเตอร์เรเนียน",FC::Wildflower,FT::Tier1Card,   FM::HardyEvergreen, FS::RockyCliff,  91, {1.00f, 1.00f, 1.00f}, 0.58f, 0.96f, 0.88f, 1.20f, bm(B_Medit), 1.75f, 0.0f, 0.0f, false, false},
    {108, "Wild Rosemary",          "โรสแมรี่ป่า",             FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::RockyCliff,  kShrub, {0.78f, 0.94f, 0.84f}, 0.68f, 1.08f, 0.76f, 1.14f, bm(B_Medit), 1.45f, 0.0f, 8.0f, true, false},
    {109, "Mediterranean Thyme",    "ไทม์ป่า",                 FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::RockyCliff,  70, {0.88f, 0.96f, 0.88f}, 0.24f, 0.42f, 0.86f, 1.20f, bm(B_Medit)|bm(B_Chalk), 1.25f, 0.0f, 0.0f, false, false},
    {110, "Wild Oleander",          "ยี่โถเมดิเตอร์เรเนียน",    FC::WoodyShrub, FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kShrub, {1.06f, 0.74f, 0.88f}, 0.85f, 1.32f, 0.86f, 1.26f, bm(B_Medit)|bm(B_Oasis), 1.15f, 0.0f, 0.0f, true, false},
    {111, "Steppe Feather Grass",   "หญ้าขนนกสเตปป์",          FC::Grass,      FT::Tier1Card,   FM::NormalGrass,    FS::FertileSoil, 33, {1.04f, 1.02f, 0.94f}, 0.90f, 1.48f, 0.88f, 1.22f, bm(B_Steppe), 1.65f, 0.0f, 0.0f, false, false},
    {112, "Wild Wormwood",          "โกฐจุฬาลัมพาสเตปป์",      FC::Herb,       FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    47, {0.86f, 0.96f, 0.86f}, 0.56f, 0.92f, 0.84f, 1.16f, bm(B_Steppe)|bm(B_Badland), 1.15f, 0.0f, 0.0f, false, false},
    {113, "Oasis Date Sprout",      "หน่อปาล์มโอเอซิส",        FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    92, {1.00f, 1.00f, 1.00f}, 0.88f, 1.42f, 0.96f, 1.32f, bm(B_Oasis), 1.55f, 0.0f, 0.0f, false, false},
    {114, "Salt Glasswort",         "ผักเบี้ยทะเลเกลือ",        FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::Saline,      95, {0.72f, 0.86f, 0.62f}, 0.28f, 0.50f, 0.82f, 1.16f, bm(B_Salt)|bm(B_Mangr), 1.40f, 0.0f, 0.0f, false, false},
    {115, "Desert Caper Bush",      "พุ่มเคเปอร์",              FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::AridSand,    kBerry, {0.84f, 0.98f, 0.78f}, 0.64f, 1.02f, 0.74f, 1.12f, bm(B_Medit)|bm(B_Oasis)|bm(B_Badland), 1.05f, 0.0f, 12.0f, true, false},

    // === Group 6: Beach, Rocky Coast, Chalk Cliffs, Swamp & Volcanic/Geothermal (116..133 — 18 species) ===
    {116, "Marram Dune Grass",      "หญ้าสันทรายชายหาด",       FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    32, {0.92f, 1.02f, 0.80f}, 0.65f, 1.14f, 0.86f, 1.18f, bm(B_Beach)|bm(B_Chalk), 1.55f, 0.0f, 0.0f, false, false},
    {117, "Sea Oats",               "ข้าวโอ๊ตทะเล",            FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    33, {1.02f, 0.98f, 0.86f}, 0.88f, 1.42f, 0.86f, 1.18f, bm(B_Beach), 1.25f, 0.0f, 0.0f, false, false},
    {118, "Beach Morning Glory",    "ผักบุ้งทะเล",              FC::Rosette,    FT::Tier1Card,   FM::Flower,         FS::AridSand,    35, {1.00f, 0.96f, 1.06f}, 0.30f, 0.50f, 0.92f, 1.28f, bm(B_Beach), 1.15f, 0.0f, 0.0f, false, false},
    {119, "Sea Thrift (Armeria)",   "ซีธริฟต์ริมผา",            FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::RockyCliff,  50, {1.04f, 0.86f, 0.98f}, 0.36f, 0.62f, 0.84f, 1.14f, bm(B_Chalk)|bm(B_Rocky), 1.45f, 0.0f, 0.0f, false, false},
    {120, "Sea Holly",              "ซีฮอลลี่สีฟ้าเหล็ก",       FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::AridSand,    93, {1.00f, 1.00f, 1.00f}, 0.56f, 0.92f, 0.86f, 1.16f, bm(B_Beach)|bm(B_Rocky)|bm(B_Chalk), 1.15f, 0.0f, 0.0f, false, false},
    {121, "Chalk Hill Violet",      "ไวโอเล็ตผาชอล์ก",          FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::RockyCliff,  61, {0.98f, 0.96f, 1.08f}, 0.36f, 0.60f, 0.84f, 1.14f, bm(B_Chalk), 1.35f, 0.0f, 0.0f, false, false},
    {122, "Coastal Rock Samphire",  "แซมไฟร์ผาหิน",            FC::Herb,       FT::Tier1Card,   FM::HardyEvergreen, FS::Saline,      46, {0.86f, 1.02f, 0.84f}, 0.40f, 0.68f, 0.84f, 1.14f, bm(B_Rocky)|bm(B_Chalk)|bm(B_Salt), 1.30f, 0.0f, 0.0f, false, false},
    {123, "Sea Buckthorn Bush",     "พุ่มซีบัคธอร์น",           FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::RockyCliff,  kBerry, {1.12f, 0.78f, 0.34f}, 0.74f, 1.18f, 0.80f, 1.18f, bm(B_Rocky)|bm(B_Beach)|bm(B_Steppe), 1.15f, 0.0f, 16.0f, true, false},
    {124, "Swamp Cranberry Bush",   "พุ่มแครนเบอร์รี่พรุ",       FC::BerryBush,  FT::Tier2Prop3D, FM::HardyEvergreen, FS::FertileSoil, kBerry, {1.08f, 0.42f, 0.48f}, 0.56f, 0.90f, 0.72f, 1.06f, bm(B_Swamp)|bm(B_Moor), 1.25f, 0.0f, 15.0f, true, false},
    {125, "Trumpet Pitcher",        "ทรัมเป็ตพิทเชอร์",         FC::Wildflower, FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 84, {1.02f, 0.92f, 0.84f}, 0.68f, 1.12f, 0.86f, 1.18f, bm(B_Swamp), 1.20f, 0.0f, 0.0f, false, false},
    {126, "Marsh Marigold",         "ดาวเรืองหนองน้ำ",         FC::Wildflower, FT::Tier1Card,   FM::Flower,         FS::FertileSoil, 38, {1.06f, 0.98f, 0.82f}, 0.46f, 0.78f, 0.88f, 1.18f, bm(B_Swamp)|bm(B_Lake), 1.30f, 0.0f, 0.0f, false, false},
    {127, "Swamp Skunk Cabbage",    "กะหล่ำพรุ",               FC::Broadleaf,  FT::Tier1Card,   FM::HardyEvergreen, FS::FertileSoil, 76, {0.82f, 0.96f, 0.74f}, 0.76f, 1.24f, 0.96f, 1.32f, bm(B_Swamp)|bm(B_Redwood), 1.20f, 0.0f, 0.0f, false, false},
    {128, "Lava Pioneer Fern",      "เฟิร์นบุกเบิกลาวา",        FC::Fern,       FT::Tier1Card,   FM::HardyEvergreen, FS::Volcanic,    94, {1.00f, 1.00f, 1.00f}, 0.48f, 0.88f, 0.86f, 1.18f, bm(B_Volc)|bm(B_Geo), 1.55f, 0.0f, 0.0f, false, false},
    {129, "Volcanic Silversword",   "ซิลเวอร์ซอร์ดปล่องภูเขาไฟ",FC::AgaveRosette,FT::Tier2Prop3D,FM::HardyEvergreen, FS::Volcanic,    kAgave, {0.98f, 1.02f, 1.06f}, 0.56f, 0.94f, 0.66f, 1.02f, bm(B_Volc), 1.35f, 0.0f, 0.0f, true, false},
    {130, "Charred Fire Moss",      "มอสเถ้าภูเขาไฟ",          FC::Rosette,    FT::Tier1Card,   FM::HardyEvergreen, FS::Volcanic,    95, {0.72f, 0.56f, 0.36f}, 0.22f, 0.38f, 0.86f, 1.22f, bm(B_Volc), 1.30f, 0.0f, 0.0f, false, false},
    {131, "Geothermal Sulfur Lichen","ไลเคนกำมะถัน",           FC::Rosette,    FT::Tier1Card,   FM::Bioluminescent, FS::Volcanic,    95, {1.06f, 1.06f, 0.84f}, 0.22f, 0.40f, 0.88f, 1.24f, bm(B_Geo)|bm(B_Volc), 1.55f, 0.32f, 0.0f, false, false},
    {132, "Sulfur Tuft Mushroom",   "เห็ดกำมะถันเรืองแสง",      FC::Mushroom,   FT::Tier2Prop3D, FM::Bioluminescent, FS::Volcanic,    kMushClu, {1.08f, 0.96f, 0.32f}, 0.48f, 0.82f, 0.54f, 0.88f, bm(B_Geo)|bm(B_Volc), 1.30f, 0.68f, 0.0f, true, false},
    {133, "Hot-Spring Alkali Grass","หญ้าน้ำแร่ทนร้อน",         FC::Grass,      FT::Tier1Card,   FM::HardyEvergreen, FS::Volcanic,    73, {0.74f, 0.96f, 0.92f}, 0.46f, 0.82f, 0.84f, 1.16f, bm(B_Geo), 1.45f, 0.0f, 0.0f, false, false},
}};

struct BiomeFloraIndex {
    std::array<std::vector<u16>, kBiomeCount> tier1{};
    std::array<std::vector<u16>, kBiomeCount> tier2{};

    BiomeFloraIndex() {
        for (const FloraSpeciesDef& def : kFloraCatalog) {
            for (std::size_t bi = 0U; bi < kBiomeCount; ++bi) {
                if ((def.biomeMask & (1ULL << bi)) != 0ULL) {
                    if (def.tier == FloraTier::Tier1Card) {
                        tier1[bi].push_back(def.id);
                    } else {
                        tier2[bi].push_back(def.id);
                    }
                }
            }
        }
    }
};

const BiomeFloraIndex& getBiomeFloraIndex() noexcept {
    static const BiomeFloraIndex index{};
    return index;
}

} // namespace

std::span<const FloraSpeciesDef> allTerrestrialFlora() noexcept {
    return kFloraCatalog;
}

const FloraSpeciesDef* findTerrestrialFlora(u16 id) noexcept {
    if (id >= kFloraCatalog.size()) {
        return nullptr;
    }
    return &kFloraCatalog[id];
}

std::span<const u16> biomeFloraCandidates(BiomeId biome, FloraTier tier) noexcept {
    const std::size_t bi = static_cast<std::size_t>(biome);
    if (bi >= kBiomeCount) {
        return {};
    }
    const auto& idx = getBiomeFloraIndex();
    return (tier == FloraTier::Tier1Card) ? std::span<const u16>{idx.tier1[bi]} : std::span<const u16>{idx.tier2[bi]};
}

bool blockSupportsFloraSubstrate(BlockId surfaceBlock, FloraSubstrate sub) noexcept {
    const BlockId b = baseBlock(surfaceBlock);
    switch (sub) {
        case FloraSubstrate::FertileSoil:
            return isPlantableLandBlock(b);
        case FloraSubstrate::AridSand:
            return b == BlockId::Sand || b == BlockId::RedSand || b == BlockId::DryDirt ||
                   b == BlockId::Terracotta || b == BlockId::OchreTerracotta ||
                   b == BlockId::Sandstone || b == BlockId::RedSandstone || isPlantableLandBlock(b);
        case FloraSubstrate::RockyCliff:
            return b == BlockId::Limestone || b == BlockId::Chalk || b == BlockId::Stone ||
                   b == BlockId::Granite || b == BlockId::Slate || b == BlockId::Gravel ||
                   b == BlockId::MossyStone || b == BlockId::Basalt || isPlantableLandBlock(b);
        case FloraSubstrate::Volcanic:
            return b == BlockId::VolcanicAsh || b == BlockId::BasaltScoria || b == BlockId::Basalt ||
                   b == BlockId::Travertine || b == BlockId::SulfurCrust || b == BlockId::DryDirt ||
                   isPlantableLandBlock(b);
        case FloraSubstrate::Saline:
            return b == BlockId::SaltCrust || b == BlockId::Sand || b == BlockId::Clay || b == BlockId::Mud;
        case FloraSubstrate::AlpineCold:
            return b == BlockId::Snow || b == BlockId::HeatherGrass || b == BlockId::Gravel ||
                   b == BlockId::Granite || b == BlockId::Slate || b == BlockId::Ice ||
                   b == BlockId::PackedGlacierIce || isPlantableLandBlock(b);
    }
    return isPlantableLandBlock(b);
}

const char* floraCategoryName(FloraCategory cat) noexcept {
    switch (cat) {
        case FloraCategory::Grass:        return "GRASS";
        case FloraCategory::Wildflower:   return "WILDFLOWER";
        case FloraCategory::Fern:         return "FERN";
        case FloraCategory::Herb:         return "HERB";
        case FloraCategory::Rosette:      return "MOSS / ROSETTE";
        case FloraCategory::Broadleaf:    return "TROPICAL BROADLEAF";
        case FloraCategory::BerryBush:    return "BERRY BUSH";
        case FloraCategory::Cactus:       return "CACTUS";
        case FloraCategory::Mushroom:     return "MUSHROOM";
        case FloraCategory::WoodyShrub:   return "SHRUB";
        case FloraCategory::AgaveRosette: return "SUCCULENT";
        case FloraCategory::WildCrop:     return "WILD CROP";
    }
    return "FLORA";
}

FloraGrowthTraits floraGrowthTraits(const FloraSpeciesDef& def) noexcept {
    FloraGrowthTraits t{};
    switch (def.category) {
        case FloraCategory::BerryBush:
            t.regrowDays = 5.5f;
            t.regrowsInPlace = true;
            t.usesUvFruitSplit = true;
            t.rainAccelerated = false;
            break;
        case FloraCategory::Mushroom:
            t.regrowDays = 3.0f;
            t.regrowsInPlace = false;
            t.usesUvFruitSplit = false;
            t.rainAccelerated = true;
            break;
        case FloraCategory::WildCrop:
            t.regrowDays = 6.5f;
            t.regrowsInPlace = false;
            t.usesUvFruitSplit = true;
            t.rainAccelerated = false;
            break;
        case FloraCategory::WoodyShrub:
            t.regrowDays = 6.0f;
            t.regrowsInPlace = true;
            t.usesUvFruitSplit = true;
            t.rainAccelerated = false;
            break;
        case FloraCategory::Cactus:
            t.regrowDays = 9.5f;
            t.regrowsInPlace = true;
            t.usesUvFruitSplit = true;
            t.rainAccelerated = false;
            break;
        case FloraCategory::AgaveRosette:
            t.regrowDays = 8.0f;
            t.regrowsInPlace = true;
            t.usesUvFruitSplit = true;
            t.rainAccelerated = false;
            break;
        default:
            t.regrowDays = 5.0f;
            t.regrowsInPlace = true;
            t.usesUvFruitSplit = false;
            t.rainAccelerated = false;
            break;
    }

    // Desert, arctic, volcanic, saline, tropical-only & hardy evergreen species resist Winter dormancy
    const u64 kWarmOrExtremeMask =
        bm(B_Desert) | bm(B_RedDes) | bm(B_Badland) | bm(B_Oasis) |
        bm(B_Jungle) | bm(B_Mangr) | bm(B_Bamboo) |
        bm(B_Volc) | bm(B_Geo) | bm(B_Salt) | bm(B_Polar) | bm(B_Glacier) | bm(B_Snow);
    const bool warmOrExtremeOnly = (def.biomeMask != 0ULL) && ((def.biomeMask & ~kWarmOrExtremeMask) == 0ULL);
    t.evergreenHardy =
        (def.category == FloraCategory::Cactus ||
         def.category == FloraCategory::AgaveRosette ||
         def.category == FloraCategory::Fern ||
         def.substrate == FloraSubstrate::AridSand ||
         def.substrate == FloraSubstrate::Saline ||
         def.substrate == FloraSubstrate::Volcanic ||
         def.substrate == FloraSubstrate::AlpineCold ||
         warmOrExtremeOnly);
    return t;
}

} // namespace voxel
