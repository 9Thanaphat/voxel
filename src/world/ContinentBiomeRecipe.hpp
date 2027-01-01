#pragma once

#include "core/Types.hpp"

#include <array>
#include <cstddef>

namespace voxel {

/// Specialized geomorphological landforms layered on top of physically eroded continent regions.
enum class LandformKind : u8 {
    Standard = 0,        // Pure stream-power eroded ranges, valleys & river floodplains
    Fjords = 1,          // Drowned glacial coastal troughs & granite sea cliffs
    CanyonMesas = 2,     // Banded terracotta mesas, buttes & spires over arid desert floors
    SandDunes = 3,       // Wind-sculpted sweeping desert sand-sea ridges & crescents
    KarstTowers = 4,     // Rounded limestone/slate karst towers & sinkhole uplands
    ChalkCoast = 5,      // Raised coastal chalk downs ending in sheer white sea cliffs
    PlateauGorge = 6,    // High tablelands deeply incised by sheer river canyons
    AtollLagoon = 7,     // Volcanic island / barrier reef coves with shallow turquoise lagoons
    Peatland = 8,        // Lowland wet marshes, bogs, sloughs & cypress swamps
    VolcanicCaldera = 9, // Geothermal volcanic highlands & rift basins (Sulfide Acid Pools!)
};

inline constexpr std::size_t kLandformKindCount = 10U;

/// Physical geomorphology & climate recipe driving each region's tectonic uplift,
/// Braun & Willett stream-power erosion, glaciation, hydrology, and biome assignment.
struct PhysicalBiomeRecipe {
    const char* name = "TEMPERATE VALLEY";
    BiomeId primaryBiome = BiomeId::TemperateForest;
    LandformKind landform = LandformKind::Standard;

    // Tectonic & Erosion Physics
    f32 reliefMeters = 95.0f;       // Summit elevation (98th percentile) above regional lowland
    f32 valleySpacingM = 460.0f;    // Characteristic spacing between first-order valleys (m)
    f32 hardness = 0.50f;           // [0..1] rock resistance to fluvial incision (0=soft, 1=granite)
    f32 upliftContrast = 0.55f;     // [0..1] ridged tectonic belt concentration
    f32 concavity = 0.45f;          // Stream-power drainage area exponent m (Braun & Willett)
    u32 erosionSteps = 38U;         // Implicit stream-power iterations per region
    f32 glaciation = 0.0f;          // [0..1] U-valley widening, stepped cirques & ribbon-lake scour
    f32 basinDepth = 10.0f;         // Max glacial/moraine basin scour depth (m)
    f32 volcanism = 0.0f;           // [0..1] shield-volcano cone uplift & geothermal vents

    // Climate & Hydrology
    f32 precipitationMm = 1100.0f;  // Annual rainfall driving river discharge Q (mm/yr)
    f32 baseTemp01 = 0.50f;         // [0..1] sea-level normalized temperature
    f32 baseMoist01 = 0.55f;        // [0..1] normalized moisture
    f32 forestCover01 = 0.55f;      // [0..1] woodland canopy density
    f32 weirdnessBias = 0.0f;       // [-0.6..+0.6] drives Autumn (-), FlowerValley (+), Badlands (-)
    f32 riverAreaKm2 = 0.34f;       // Catchment threshold (km^2) where a stream becomes a river
    f32 riverWidthMul = 1.05f;      // Multiplier on hydraulic channel width
    f32 meanderStrength = 0.65f;    // [0..1.4] lowland river sinuosity
    f32 lakeShare = 0.35f;          // [0..1] density of valley-dammed & river-fed lakes
    f32 lakeMinDepth = 0.85f;       // Minimum depression depth (m) kept as a lake

    // Continent Layout Placement
    f32 coastPreference = 0.0f;     // +1 prefers coastal rim, -1 prefers deep inland, 0 neutral
    f32 regionWeight = 1.0f;        // Power-diagram relative region size weight
};

inline constexpr std::size_t kBiomeRecipeCount = 14U;

/// Curated real-world-inspired continent region recipes spanning every biome in `voxel-game`:
/// Alpine Himalayas/Tetons (up to ~420m peaks!), Nordic Fjords, Redwood Coast, Scottish Highland Glens,
/// Autumn Blue Ridge, Spring Flower Valleys, Lake Country Taiga, Tropical Lagoon/Meadow Coast,
/// Wetland Swamp/Everglades, Savanna Kopjes, Desert Sand Sea, Monument Valley Badlands,
/// Chalk Sea Cliffs, and Geothermal Volcanic Highlands (home to Sulfide Acid Pools!).
inline constexpr std::array<PhysicalBiomeRecipe, kBiomeRecipeCount> kBiomeRecipes{{
    // 0: Alpine Peaks & Glacial Massifs (Himalayas / Grand Tetons — dramatic 340-440m snow peaks!)
    {"ALPINE MASSIF", BiomeId::SnowPeaks, LandformKind::Standard,
     390.0f, 520.0f, 0.78f, 0.72f, 0.44f, 44U, 0.88f, 18.0f, 0.05f,
     1350.0f, 0.16f, 0.56f, 0.18f, 0.0f, 0.36f, 0.92f, 0.25f, 0.55f, 1.0f, -0.95f, 1.15f},

    // 1: Temperate River Valley & Broadleaf Forest (Appalachian / European foothills)
    {"TEMPERATE VALLEY", BiomeId::TemperateForest, LandformKind::Standard,
     92.0f, 420.0f, 0.46f, 0.48f, 0.46f, 38U, 0.12f, 7.0f, 0.0f,
     1220.0f, 0.50f, 0.62f, 0.72f, 0.05f, 0.26f, 1.15f, 0.88f, 0.38f, 0.75f, 0.35f, 1.15f},

    // 2: Sunlit Meadow & Flower Valley (Rolling green hills, wide meandering rivers & blossoms)
    {"FLOWER MEADOW", BiomeId::FlowerValley, LandformKind::Standard,
     58.0f, 480.0f, 0.38f, 0.40f, 0.48f, 34U, 0.08f, 6.0f, 0.0f,
     1150.0f, 0.54f, 0.50f, 0.16f, 0.46f, 0.24f, 1.18f, 1.05f, 0.34f, 0.70f, 0.55f, 1.10f},

    // 3: Autumn Blue Ridge (Rounded russet ridges, crimson maples & golden birches)
    {"AUTUMN RIDGE", BiomeId::AutumnForest, LandformKind::Standard,
     128.0f, 410.0f, 0.54f, 0.54f, 0.45f, 40U, 0.18f, 8.0f, 0.0f,
     1180.0f, 0.44f, 0.56f, 0.68f, -0.45f, 0.30f, 1.08f, 0.72f, 0.42f, 0.80f, -0.15f, 1.05f},

    // 4: Redwood Fog Coast (Towering coastal ridges & deep misty redwood canyons)
    {"REDWOOD COAST", BiomeId::RedwoodForest, LandformKind::Standard,
     168.0f, 380.0f, 0.56f, 0.58f, 0.45f, 42U, 0.10f, 7.0f, 0.0f,
     1680.0f, 0.36f, 0.82f, 0.84f, 0.0f, 0.24f, 1.12f, 0.62f, 0.32f, 0.85f, 0.80f, 1.05f},

    // 5: Boreal Taiga & Lake Country (Finland / Canadian Shield — endless lakes & spruce forests)
    {"BOREAL LAKE COUNTRY", BiomeId::Taiga, LandformKind::Standard,
     86.0f, 440.0f, 0.64f, 0.44f, 0.45f, 36U, 0.76f, 16.0f, 0.0f,
     1080.0f, 0.24f, 0.66f, 0.74f, 0.0f, 0.28f, 1.05f, 0.78f, 0.88f, 0.65f, -0.25f, 1.10f},

    // 6: Nordic Glacial Fjords (Steep granite mountains sliced by drowned sea troughs)
    {"NORDIC FJORDS", BiomeId::RockyCoast, LandformKind::Fjords,
     235.0f, 430.0f, 0.76f, 0.66f, 0.44f, 42U, 0.85f, 18.0f, 0.0f,
     1320.0f, 0.26f, 0.62f, 0.36f, 0.0f, 0.34f, 0.95f, 0.35f, 0.52f, 0.90f, 0.95f, 1.00f},

    // 7: Scottish Highland Moor & Glens (Sweeping heather uplands, tarns & karst gorges)
    {"HIGHLAND GLENS", BiomeId::HighlandMoor, LandformKind::KarstTowers,
     175.0f, 460.0f, 0.66f, 0.56f, 0.45f, 40U, 0.58f, 14.0f, 0.0f,
     1260.0f, 0.34f, 0.44f, 0.20f, 0.12f, 0.30f, 1.04f, 0.65f, 0.64f, 0.80f, -0.35f, 1.05f},

    // 8: Bayou Wetland & Everglades Swamp (Flat meandering sloughs, lakes & bald cypress)
    {"CYPRESS WETLANDS", BiomeId::Swamp, LandformKind::Peatland,
     22.0f, 520.0f, 0.26f, 0.28f, 0.50f, 28U, 0.05f, 5.0f, 0.0f,
     1540.0f, 0.54f, 0.88f, 0.56f, 0.0f, 0.20f, 1.32f, 1.25f, 0.78f, 0.55f, 0.70f, 0.95f},

    // 9: Monument Valley Badlands & Red Canyons (Terraced red-rock mesas & incised river gorges)
    {"RED CANYON BADLANDS", BiomeId::Badlands, LandformKind::CanyonMesas,
     155.0f, 480.0f, 0.68f, 0.52f, 0.44f, 38U, 0.0f, 4.0f, 0.08f,
     460.0f, 0.78f, 0.18f, 0.06f, -0.42f, 0.44f, 0.94f, 0.52f, 0.12f, 1.20f, -0.70f, 1.00f},

    // 10: Golden Savanna & River Gorge Plateau (Warm grasslands, acacia plains & incised gorges)
    {"SAVANNA PLATEAU", BiomeId::Savanna, LandformKind::PlateauGorge,
     82.0f, 540.0f, 0.52f, 0.42f, 0.47f, 34U, 0.0f, 4.0f, 0.0f,
     680.0f, 0.72f, 0.34f, 0.22f, 0.10f, 0.36f, 1.06f, 0.82f, 0.22f, 0.95f, -0.10f, 1.05f},

    // 11: Desert Erg & Dune Sea (Sweeping golden wind-carved sand dunes & arid basins)
    {"GOLDEN DUNE SEA", BiomeId::Desert, LandformKind::SandDunes,
     74.0f, 560.0f, 0.34f, 0.36f, 0.48f, 30U, 0.0f, 3.0f, 0.0f,
     220.0f, 0.88f, 0.10f, 0.02f, 0.25f, 0.65f, 0.85f, 0.45f, 0.06f, 1.40f, -0.35f, 0.95f},

    // 12: White Chalk Coast & Sunny Beaches (Sweeping sandy beaches, chalk downs & sea stacks)
    {"CHALK COAST", BiomeId::Meadow, LandformKind::ChalkCoast,
     68.0f, 460.0f, 0.48f, 0.42f, 0.47f, 34U, 0.0f, 5.0f, 0.0f,
     980.0f, 0.56f, 0.52f, 0.28f, 0.18f, 0.32f, 1.05f, 0.80f, 0.24f, 0.85f, 0.90f, 0.95f},

    // 13: Volcanic Geothermal Highlands (Volcanic cones, basalt ridges & Sulfide Acid Pools!)
    {"VOLCANIC CALDERA", BiomeId::AlpineTundra, LandformKind::VolcanicCaldera,
     255.0f, 440.0f, 0.72f, 0.64f, 0.44f, 42U, 0.24f, 11.0f, 0.88f,
     960.0f, 0.36f, 0.42f, 0.16f, -0.22f, 0.38f, 0.95f, 0.42f, 0.48f, 0.90f, -0.60f, 0.95f},
}};

[[nodiscard]] inline const PhysicalBiomeRecipe& biomeRecipe(std::size_t idx) noexcept {
    return kBiomeRecipes[idx < kBiomeRecipeCount ? idx : 0U];
}

} // namespace voxel
