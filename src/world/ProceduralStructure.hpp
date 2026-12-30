#pragma once

#include "core/Types.hpp"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace voxel {

/// Supported procedural zone-drag & auto-worldgen structure archetypes.
enum class StructureKind : u8 {
    Farmland = 0,
    MedievalVillage = 1,
    MedievalCastle = 2,
};

[[nodiscard]] constexpr const char* structureKindName(StructureKind kind) noexcept {
    switch (kind) {
        case StructureKind::Farmland:        return "FARMLAND";
        case StructureKind::MedievalVillage: return "MEDIEVAL VILLAGE";
        case StructureKind::MedievalCastle:  return "MEDIEVAL CASTLE";
    }
    return "STRUCTURE";
}

/// Strictly constrained base material palette:
/// - 3 Stone tones (dark / mid+cracked / light)
/// - 2 Wood tones (dark / light)
/// - 1 Roof tone (Basalt, with optional village variety accents)
/// - 1 Moss weathering accent
struct ConstrainedPalette {
    BlockId stoneDark = BlockId::DeepStone;
    BlockId stoneMid = BlockId::StoneBrick;
    BlockId stoneCracked = BlockId::CrackedStoneBrick;
    BlockId stoneLight = BlockId::Limestone;

    BlockId woodDark = BlockId::OakLog;
    BlockId woodLight = BlockId::OakPlanks;

    BlockId roof = BlockId::Basalt;
    BlockId moss = BlockId::MossyStone;

    // Optional village variety accents (used only when VillageRuleSet::allowVarietyAccents is enabled)
    BlockId roofAltWood = BlockId::PinePlanks;
    BlockId roofAltClay = BlockId::OchreTerracotta;
    BlockId shrubGreen = BlockId::OakLeaves;
    BlockId shrubAutumn = BlockId::AutumnLeaves;
};

/// Deterministic spatial + stroke seed: guarantees zero flickering when resizing/dragging a zone.
struct StructureSeed {
    u64 worldSeed = 1337ULL;
    u64 strokeId = 1ULL;

    [[nodiscard]] u32 hashAt(i32 wx, i32 wy, i32 wz, u32 salt = 0U) const noexcept;
    [[nodiscard]] f32 float01(i32 wx, i32 wy, i32 wz, u32 salt = 0U) const noexcept;
    [[nodiscard]] i32 rangeInt(i32 wx, i32 wy, i32 wz, i32 minVal, i32 maxVal, u32 salt = 0U) const noexcept;
};

struct CastleRuleSet {
    i32 wallHeight = 5;       // Curtain wall height above baseY (excluding merlons)
    i32 wallThickness = 3;    // Uniform curtain wall thickness (3 blocks: outer parapet + clear walkable rampart!)
    i32 towerSize = 5;        // Corner/node bastion footprint (5x5 with walkable interior & wall-walk doors)
    i32 towerExtraHeight = 3; // Corner bastion rises above curtain wall
    i32 merlonPeriod = 2;     // Alternating merlon/embrasure spacing
    i32 maxPierDepth = 24;    // Max vertical drop for automatic support piers
    i32 pierSpacing = 3;      // Horizontal spacing between curtain-wall piers
    i32 gateWidth = 3;        // Gatehouse clear width
    i32 gateHeight = 3;       // Gatehouse clear height
    f32 mossChance = 0.24f;   // Pass 4 moss probability near ground/moisture
    f32 chipChance = 0.08f;   // Pass 4 subtle weathered edge chipping
    bool addCornerRoofs = false; // Optional pitched Basalt roofs on corner bastions
    bool fillCourtyard = true;   // Pass 3 enclosed courtyard paving & props
};

struct FarmlandRuleSet {
    i32 furrowSpacing = 4;         // Walkable plank/earth bund spacing between rice plots
    i32 maxTerraceDrop = 20;       // Max retaining wall / stone pier depth on hills
    bool addFencePerimeter = true; // Post-and-rail wooden perimeter fence
    bool addIrrigationDitch = true;// Central stone-lined irrigation ditch
    bool addToolShed = true;       // Corner timber tool shed when zone >= 11x11
    bool plantRiceCrops = true;    // Emit CropSpawnIntent to plant live 10-stage Rice crops
    bool randomizeStages = true;   // Spread crops across Stages 3..8 (false = Stage 0 seeds)
};

struct VillageRuleSet {
    i32 roadWidth = 3;             // Main cobbled street width
    i32 minHouseSize = 6;          // Minimum cottage footprint
    i32 maxHouseSize = 9;          // Maximum townhouse / tavern footprint
    i32 houseSpacing = 3;          // Clearance between adjacent cottages
    i32 maxFoundationDrop = 20;    // Max stone plinth/pier depth on uneven slopes
    bool addCentralPlaza = true;   // Cobbled village square with well & lit campfire
    bool addBackyardGardens = true;// Small rice/crop plots beside cottages
    bool addStreetLanterns = true; // Wooden lantern posts lining the main street
    bool allowVarietyAccents = true; // Allow PineLog/OchreTerracotta roofs + leaf hedges on select houses
};

struct StructureRuleSet {
    ConstrainedPalette palette{};
    CastleRuleSet castle{};
    FarmlandRuleSet farmland{};
    VillageRuleSet village{};
};

/// Pure command-level data describing a user drag-zone or auto-worldgen settlement stroke.
struct ZoneStroke {
    u64 strokeId = 1ULL;
    u64 seedOffset = 0ULL;
    StructureKind kind = StructureKind::MedievalCastle;
    glm::ivec3 startCorner{0, 1, 0};
    glm::ivec3 endCorner{16, 1, 16};

    /// Ordered node waypoints marked in Top-Down Architect Mode or generated by WorldSettlementPlanner.
    /// When `waypoints.size() >= 2`, the polyline/polygon generator is used instead of startCorner..endCorner.
    std::vector<glm::ivec3> waypoints;
    bool closedLoop = false;

    /// Optional road intersection coordinates (XZ) used by Pass 3 to open gates / orient streets.
    std::vector<glm::ivec2> roadEntriesXZ;

    bool useCustomRules = false;
    StructureRuleSet rulesOverride{};

    [[nodiscard]] glm::ivec3 minCorner() const noexcept {
        return glm::ivec3{
            std::min(startCorner.x, endCorner.x),
            std::min(startCorner.y, endCorner.y),
            std::min(startCorner.z, endCorner.z),
        };
    }

    [[nodiscard]] glm::ivec3 maxCorner() const noexcept {
        return glm::ivec3{
            std::max(startCorner.x, endCorner.x),
            std::max(startCorner.y, endCorner.y),
            std::max(startCorner.z, endCorner.z),
        };
    }

    [[nodiscard]] glm::vec2 centerXZ() const noexcept {
        if (!waypoints.empty()) {
            glm::vec2 sum{0.0f};
            for (const glm::ivec3& wp : waypoints) {
                sum += glm::vec2{static_cast<f32>(wp.x), static_cast<f32>(wp.z)};
            }
            return sum / static_cast<f32>(waypoints.size());
        }
        return glm::vec2{
            static_cast<f32>(startCorner.x + endCorner.x) * 0.5f,
            static_cast<f32>(startCorner.z + endCorner.z) * 0.5f,
        };
    }
};

/// Semantic tag per staged voxel so Pass 3 (Context) and Pass 4 (Weathering) can reason cleanly.
enum class StructureCellTag : u8 {
    None = 0,
    PierSupport,
    Foundation,
    Wall,
    Tower,
    Merlon,
    Walkway,
    GateOpening,
    Courtyard,
    Roof,
    Prop,
    FarmlandPlot,
    Irrigation,
    Fence,
    Road,
    Plaza,
    HouseWall,
    HouseFloor,
    Garden,
};

struct Ivec3Hash {
    [[nodiscard]] std::size_t operator()(const glm::ivec3& p) const noexcept {
        u64 h = static_cast<u64>(static_cast<u32>(p.x)) * 73856093ULL;
        h ^= static_cast<u64>(static_cast<u32>(p.y)) * 19349663ULL;
        h ^= static_cast<u64>(static_cast<u32>(p.z)) * 83492791ULL;
        h ^= (h >> 33U);
        h *= 0xFF51AFD7ED558CCDULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

struct StagedVoxel {
    BlockId block = BlockId::Air;
    StructureCellTag tag = StructureCellTag::None;
};

struct VoxelEdit {
    glm::ivec3 pos{0};
    BlockId block = BlockId::Air;
};

/// Side-effect intent emitted by Pass 3 (e.g. plant live 10-stage Rice in CropSystem + hydrate SoilSystem).
struct CropSpawnIntent {
    glm::ivec3 soilPos{0};
    u8 initialStage = 0U;
    f32 soilMoisture = 85.0f;
};

/// Side-effect intent emitted by Pass 3/4 (e.g. village square Campfire or cottage firewood LogPile).
struct PropSpawnIntent {
    enum class Kind : u8 {
        CampfireLit = 0,
        CampfireUnlit = 1,
        LogPileOak = 2,
        LogPileBirch = 3,
    };
    Kind kind = Kind::CampfireLit;
    glm::ivec3 blockPos{0};
    bool alongX = false;
};

/// Complete pure-CPU output of the 4-pass pipeline (blocks + live crops + interactive props).
struct StructureBakeOutput {
    std::vector<VoxelEdit> voxels;
    std::vector<CropSpawnIntent> crops;
    std::vector<PropSpawnIntent> props;

    [[nodiscard]] bool empty() const noexcept {
        return voxels.empty() && crops.empty() && props.empty();
    }
};

/// Shared working buffer passed sequentially through Passes 1 -> 2 -> 3 -> 4.
/// Strictly pure CPU; supports arbitrary cross-chunk coordinates & cross-stroke context.
struct StructureBuildContext {
    using TerrainQueryFn = std::function<BlockId(i32, i32, i32)>;

    ZoneStroke stroke{};
    StructureRuleSet rules{};
    StructureSeed seed{};
    TerrainQueryFn queryTerrain;
    const std::vector<ZoneStroke>* existingStrokes = nullptr;

    std::unordered_map<glm::ivec3, StagedVoxel, Ivec3Hash> staged;
    std::vector<CropSpawnIntent> cropSpawns;
    std::vector<PropSpawnIntent> propSpawns;

    void set(i32 x, i32 y, i32 z, BlockId block, StructureCellTag tag);
    void eraseToAir(i32 x, i32 y, i32 z, StructureCellTag tag = StructureCellTag::GateOpening);
    [[nodiscard]] BlockId getEffective(i32 x, i32 y, i32 z) const;
    [[nodiscard]] StructureCellTag getTag(i32 x, i32 y, i32 z) const noexcept;
};

/// Interface for each stage of the 4-pass procedural rule pipeline.
class IStructurePass {
public:
    virtual ~IStructurePass() = default;
    [[nodiscard]] virtual const char* name() const noexcept = 0;
    virtual void execute(StructureBuildContext& ctx) const = 0;
};

/// Orchestrates the 4 ordered passes for Castle, Farmland, and Medieval Village:
///   Pass 1: Terrain & Support Check
///   Pass 2: Structure Shell
///   Pass 3: Context Rules
///   Pass 4: Weathering & Props
class ProceduralStructurePipeline {
public:
    ProceduralStructurePipeline();

    /// Full output API (voxels + live crop spawns + interactive prop spawns).
    [[nodiscard]] StructureBakeOutput generateOutput(
        const ZoneStroke& stroke,
        const StructureRuleSet& rules,
        u64 worldSeed,
        const StructureBuildContext::TerrainQueryFn& queryTerrain,
        const std::vector<ZoneStroke>* existingStrokes = nullptr) const;

    /// Backward-compatible voxel-only convenience wrapper.
    [[nodiscard]] std::vector<VoxelEdit> generate(
        const ZoneStroke& stroke,
        const StructureRuleSet& rules,
        u64 worldSeed,
        const StructureBuildContext::TerrainQueryFn& queryTerrain) const;

private:
    std::array<std::unique_ptr<IStructurePass>, 4> passes_;
};

/// Single voxel delta recorded for deterministic Undo/Redo across any number of chunks.
struct VoxelUndoRecord {
    glm::ivec3 pos{0};
    BlockId before = BlockId::Air;
    BlockId after = BlockId::Air;
};

struct BakedStrokeTransaction {
    ZoneStroke stroke{};
    std::vector<VoxelUndoRecord> records;
    std::vector<CropSpawnIntent> spawnedCrops;
    std::vector<PropSpawnIntent> spawnedProps;
};

/// Decoupled Stroke/Command History manager (separate from baked Chunk storage).
class StructureHistory {
public:
    using GetBlockFn = std::function<BlockId(i32, i32, i32)>;
    using SetBlockFn = std::function<bool(i32, i32, i32, BlockId)>;
    using SideEffectApplyFn = std::function<void(const std::vector<CropSpawnIntent>&, const std::vector<PropSpawnIntent>&)>;
    using SideEffectRevertFn = std::function<void(const std::vector<CropSpawnIntent>&, const std::vector<PropSpawnIntent>&)>;

    /// Applies `edits` (voxels only) into the world and pushes onto Undo stack.
    std::size_t commitStroke(
        const ZoneStroke& stroke,
        const std::vector<VoxelEdit>& edits,
        const GetBlockFn& getBlock,
        const SetBlockFn& setBlock);

    /// Applies full `StructureBakeOutput` (voxels + crops + props) and records undo transaction.
    std::size_t commitOutput(
        const ZoneStroke& stroke,
        const StructureBakeOutput& output,
        const GetBlockFn& getBlock,
        const SetBlockFn& setBlock,
        const SideEffectApplyFn& applySideEffects = nullptr);

    [[nodiscard]] bool canUndo() const noexcept { return !undoStack_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redoStack_.empty(); }
    [[nodiscard]] std::size_t undoCount() const noexcept { return undoStack_.size(); }
    [[nodiscard]] std::size_t redoCount() const noexcept { return redoStack_.size(); }
    [[nodiscard]] const std::vector<BakedStrokeTransaction>& activeStrokes() const noexcept { return undoStack_; }

    /// Re-bakes an existing committed stroke in-place (reverts old voxels/crops/props, applies new edits with same strokeId).
    std::size_t updateStrokeAt(
        std::size_t strokeIndex,
        const ZoneStroke& updatedStroke,
        const std::function<StructureBakeOutput(const ZoneStroke&)>& generateOutput,
        const GetBlockFn& getBlock,
        const SetBlockFn& setBlock,
        const SideEffectApplyFn& applySideEffects = nullptr,
        const SideEffectRevertFn& revertSideEffects = nullptr);

    /// Removes an existing stroke cleanly (reverts its voxels/crops/props and moves it to the Redo stack).
    std::size_t removeStrokeAt(
        std::size_t strokeIndex,
        const SetBlockFn& setBlock,
        const SideEffectRevertFn& revertSideEffects = nullptr);

    /// Reverts the most recent stroke cleanly across all touched chunks.
    std::size_t undo(
        const SetBlockFn& setBlock,
        const SideEffectRevertFn& revertSideEffects = nullptr);

    /// Re-applies the most recently undone stroke.
    std::size_t redo(
        const SetBlockFn& setBlock,
        const SideEffectApplyFn& applySideEffects = nullptr);

    void clear() noexcept {
        undoStack_.clear();
        redoStack_.clear();
    }

private:
    std::vector<BakedStrokeTransaction> undoStack_;
    std::vector<BakedStrokeTransaction> redoStack_;
};

/// Planned settlement candidate for automatic procedural world generation (zero manual dragging!).
struct PlannedWorldSettlement {
    i32 regionX = 0;
    i32 regionZ = 0;
    glm::ivec3 anchorPos{0};
    StructureKind primaryKind = StructureKind::MedievalVillage;
    std::vector<ZoneStroke> strokes; // e.g. Village + 1-2 surrounding Rice Farmlands, or Hilltop Castle
};

/// Pure-CPU deterministic World Settlement Planner (512m macro cells).
/// Evaluates terrain height, slope flatness, biome, and water proximity to automatically place
/// believable Medieval Villages + flanking Rice Farmlands or Hilltop Castles in normal PLAY worlds!
[[nodiscard]] std::vector<PlannedWorldSettlement> planWorldSettlementsInRegion(
    i32 regionX,
    i32 regionZ,
    u64 worldSeed,
    const std::function<i32(i32 wx, i32 wz)>& sampleSurfaceHeight,
    const std::function<BiomeId(f32 wx, f32 wz)>& sampleBiome,
    const std::function<bool(f32 wx, f32 wz)>& hasWaterAt);

inline constexpr i32 kSettlementRegionSize = 384; // 1 candidate settlement check per 384m x 384m world cell

} // namespace voxel
