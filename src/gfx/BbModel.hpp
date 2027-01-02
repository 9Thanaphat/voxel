#pragma once

#include "core/Types.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace voxel {

struct BbVertex {
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
};

struct BbBone {
    std::string name;
    std::string uuid;
    i32 parentIndex = -1;
    glm::vec3 pivot{0.0f};      // Model-space pivot in meters (Blockbench origin / 16)
    glm::vec3 bindRotDeg{0.0f}; // Bind-pose Euler rotation in degrees
    std::vector<BbVertex> vertices;
    std::vector<u32> indices;
};

struct BbKeyframe {
    f32 time = 0.0f;
    glm::vec3 value{0.0f};
    bool catmullRom = false;
};

struct BbBoneTrack {
    i32 boneIndex = -1;
    std::vector<BbKeyframe> rotationDeg;
    std::vector<BbKeyframe> positionPx;
};

struct BbAnimationClip {
    std::string name;
    f32 length = 1.0f;
    bool loop = true;
    std::vector<BbBoneTrack> tracks;
};

struct BbModelData {
    std::vector<BbBone> bones; // Topologically sorted (parentIndex < childIndex)
    std::vector<BbAnimationClip> animations;

    [[nodiscard]] i32 findBone(std::string_view name) const noexcept;
    [[nodiscard]] const BbAnimationClip* findAnimation(std::string_view name) const noexcept;
};

struct BbPoseOverride {
    std::string_view boneName;
    glm::vec3 addRotDeg{0.0f};
    glm::vec3 addPosMeters{0.0f};
};

enum class PlayerActionAnim : u8 {
    None = 0,
    GenericSwing = 1,
    AxeAttack = 2,
    AxeChop = 3,
    PickaxeMine = 4,
    ShovelDig = 5,
    HoeTill = 6,
    KnifeCut = 7,
};

enum class PlayerStance : u8 {
    Standing = 0,
    Sneaking = 1,
    Crouching = 2,
    Prone = 3,
    Swimming = 4,
    Diving = 5,
    Climbing = 6,
};

struct BbPoseInput {
    glm::mat4 rootTransform{1.0f};
    f32 animTimeSec = 0.0f;
    f32 locomotionSpeed01 = 0.0f; // 0 = idle, 1 = full walk/run
    bool isRunning = false;
    bool isFlying = false;
    f32 sneakBlend = 0.0f;        // 0..1 smooth blend into sneak_idle/sneak_walk
    f32 crouchBlend = 0.0f;       // 0..1 smooth blend into crouch_idle/crouch_walk
    f32 proneBlend = 0.0f;        // 0..1 smooth blend into prone_idle/prone_crawl
    f32 swimBlend = 0.0f;         // 0..1 smooth blend into swimming/diving clips
    f32 diveBlend = 0.0f;         // 0 = surface swim (tread/freestyle), 1 = underwater dive (hover/breaststroke)
    f32 swimPitchDeg = 0.0f;      // -35..+35 deg dynamic body dive/ascend tilt on pelvis
    f32 climbBlend = 0.0f;        // 0..1 smooth blend into 2-block ledge mantle climb_mantle
    f32 climbProgress01 = 0.0f;   // 0..1 normalized progress through climb_mantle clip
    PlayerActionAnim actionAnim = PlayerActionAnim::None;
    f32 swingProgress01 = 0.0f;   // 0 = not active, (0..1] = active action clip progress
    f32 upperBodyDampen01 = 0.0f; // 0..1 dampens walk/idle on torso & arms when procedural combat pose drives them
    f32 rightArmDampen01 = 0.0f;  // 0..1 stabilizes right arm (e.g. steady torch carry) without freezing left arm/torso
    std::span<const BbPoseOverride> overrides{};
};

/// Loads a Blockbench `.bbmodel` (Bedrock / Generic) file into CPU bone meshes + keyframe clips.
[[nodiscard]] BbModelData loadBbModel(const std::filesystem::path& path);

/// Evaluates blended keyframe animations + procedural overrides into world-space bone matrices.
void evaluateBbPose(
    const BbModelData& model,
    const BbPoseInput& input,
    std::vector<glm::mat4>& outWorldMatrices);

} // namespace voxel
