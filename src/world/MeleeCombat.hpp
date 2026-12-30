#pragma once

#include "core/Types.hpp"

#include <glm/vec3.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace voxel {

/// Cross-era mass/impact weight tier used by both Melee FSM & Defense Resolver.
enum class WeightTier : u8 {
    Light   = 0, // Stone Spear, Knives, Daggers
    Medium  = 1, // Longsword, Wooden Shield
    Heavy   = 2, // Battle Axe
    Massive = 3, // Warhammer, Heavy Iron Shield
};

/// Unified Melee Combat Finite State Machine shared by Player and NPCs.
enum class CombatState : u8 {
    Idle = 0,
    Windup,
    Active,
    Recovery,
    Block,
    ParrySuccess,
    Stagger,
    Clank,
};

/// Concrete melee swing type currently executed by the FSM.
enum class MeleeAttackKind : u8 {
    None = 0,
    Slash,        // LMB tap/release: horizontal arc sweep (can wall-clank)
    HeavyCharged, // LMB held past heavyThreshold: charged slash (higher damage & impact tier)
    Stab,         // Pulse input (Q / MMB / AI): center SphereCast thrust (can_clank = false)
};

/// Broad cross-era attack classification evaluated by resolveDefense(...).
enum class AttackClass : u8 {
    MeleeSlash = 0,
    MeleeStab,
    HeavyCharged,
    Projectile,   // Arrows & Crossbow bolts
    Bullet,       // Industrial firearms
    Explosion,    // Gunpowder / Blast
};

/// Pure outcome produced by resolveDefense(...).
enum class DefenseResult : u8 {
    Hit = 0,      // Unblocked full HP damage
    ChipHit,      // Partially mitigated, residual HP damage leaks through
    Blocked,      // Fully mitigated HP damage (costs Stamina and/or Shield Durability)
    GuardBroken,  // Guard shattered (defender Staggered + partial HP damage)
    Parried,      // Timed deflection inside parry_window (0 HP damage + attacker Staggered)
};

/// Queued intent stored inside the ~0.15s input buffer during Recovery/Hitstop/ParrySuccess.
enum class BufferedCombatAction : u8 {
    None = 0,
    Slash,
    Stab,
    Block,
};

/// Immutable data-driven tuning for one melee move (Slash or Stab).
struct AttackMoveConfig {
    f32 windupSec       = 0.22f;
    f32 activeSec       = 0.14f;
    f32 recoverySec     = 0.28f;
    f32 baseDamage      = 22.0f;
    f32 maxChargeDamage = 44.0f;
    f32 chargeTimeSec   = 0.72f; // 0.0f = non-chargeable (Stab)
    f32 heavyThreshold  = 0.45f; // chargeRatio >= threshold upgrades Slash -> HeavyCharged
    f32 rangeMeters     = 2.30f;
    f32 sweepArcDeg     = 72.0f; // Horizontal arc width for Slash
    f32 sphereRadius    = 0.24f; // SphereCast radius for both Slash sweep & Stab thrust
    f32 staminaCost     = 14.0f;
    f32 staminaDamage   = 20.0f;
    f32 hitstopSec      = 0.04f; // 0.03-0.05s hit freeze on confirmed impact
    f32 clankStunSec    = 0.35f; // Recoil stun duration on wall clank
    bool canClank       = true;  // True for Slash, False for Stab (tunnel advantage)
};

/// Immutable data-driven weapon config loaded from JSON (separated cleanly from runtime state).
struct WeaponMeleeConfig {
    std::string id;
    std::string displayName;
    std::string era;
    WeightTier weightTier  = WeightTier::Medium;
    WeightTier guardTier   = WeightTier::Medium;
    f32 parryWindowSec     = 0.18f;
    f32 parrySuccessSec    = 0.26f;
    f32 weaponChipRatio    = 0.25f;
    f32 blockStaminaMult   = 1.0f;
    AttackMoveConfig slash{};
    AttackMoveConfig stab{};
};

/// Immutable data-driven shield config loaded from JSON.
struct ShieldConfig {
    std::string id;
    std::string displayName;
    std::string era;
    WeightTier weightTier   = WeightTier::Medium;
    f32 maxDurability       = 120.0f;
    f32 parryWindowBonusSec = 0.08f;
    f32 blockStaminaMult    = 0.55f;
    f32 chipDamageRatio     = 0.18f;
    bool canBlockProjectile = true;
    bool canBlockBullet     = false; // True only for Tier 3 Heavy Iron Shield
};

/// Pure per-entity runtime combat state (usable identically by Player and NPCs).
struct CombatRuntimeState {
    CombatState state               = CombatState::Idle;
    MeleeAttackKind activeAttack    = MeleeAttackKind::None;
    f32 stateTimerSec               = 0.0f;
    f32 stateDurationSec            = 0.0f;
    f32 chargeHeldSec               = 0.0f;
    f32 chargeRatio                 = 0.0f; // 0..1 continuous charge level
    f32 blockHeldSec                = 0.0f; // Elapsed time since Block began (parry window check)
    f32 hitstopTimerSec             = 0.0f; // >0 freezes FSM clock briefly on hit impact
    bool hitConfirmedThisSwing      = false;
    u8 slashComboStep               = 0U;   // 0=Diag R->L, 1=Backhand L->R, 2=Horiz R->L, 3=Overhead Chop
    f32 comboWindowSec              = 0.0f; // >0 chains next slash into next combo direction

    // Resource pools (Shield Durability is tracked strictly separately from Stamina)
    f32 stamina                     = 100.0f;
    f32 maxStamina                  = 100.0f;
    f32 staminaRegenDelaySec        = 0.0f;
    f32 shieldDurability            = 0.0f;
    f32 shieldBrokenCooldownSec     = 0.0f; // >0 temporarily disables broken shield

    // Input Buffer (~0.15s) for crisp recovery-canceling / chaining
    BufferedCombatAction bufferedAction = BufferedCombatAction::None;
    f32 bufferTimerSec                  = 0.0f;

    glm::vec3 lastEventWorldPos{0.0f};
};

/// Fixed 3-button input snapshot fed into updateCombat(...) by either Player or NPC AI.
struct CombatInput {
    bool lmbHeld     = false;
    bool lmbPressed  = false;
    bool lmbReleased = false;
    bool stabPulse   = false; // Non-charging thrust pulse (Q / MMB / AI)
    bool rmbHeld     = false;
};

/// Spatial query result returned by world sweep / spherecast callbacks.
struct SweepHitQueryResult {
    bool hitWallFirst  = false; // True when solid voxel geometry intercepts before any combatant
    bool hitTarget     = false;
    u64 targetEntityId = 0ULL;
    f32 hitDistance    = 0.0f;
    glm::vec3 hitPoint{0.0f};
};

/// Pure CPU world-query hooks injected by caller (mockable in tests, wired to ChunkWorld in App).
struct CombatWorldHooks {
    std::function<SweepHitQueryResult(f32 rangeMeters, f32 arcDeg, f32 sphereRadius)> sweepSlashArc;
    std::function<SweepHitQueryResult(f32 rangeMeters, f32 sphereRadius)> sphereCastStab;
};

/// Discrete events emitted during a single updateCombat(...) tick for audio, VFX, camera punch & damage dispatch.
struct CombatStepEvents {
    bool enteredWindup    = false;
    bool enteredActive    = false;
    bool enteredBlock     = false;
    bool wallClanked      = false;
    bool targetHit        = false;
    MeleeAttackKind attackKind = MeleeAttackKind::None;
    AttackClass attackClass    = AttackClass::MeleeSlash;
    WeightTier effectiveTier   = WeightTier::Light;
    u64 targetEntityId         = 0ULL;
    f32 resolvedDamage         = 0.0f;
    f32 resolvedStaminaDamage  = 0.0f;
    f32 chargeRatioAtRelease   = 0.0f;
    glm::vec3 impactPoint{0.0f};
};

/// Pure input describing an incoming strike evaluated by resolveDefense(...).
struct IncomingAttack {
    AttackClass attackClass = AttackClass::MeleeSlash;
    WeightTier attackTier   = WeightTier::Medium;
    f32 rawDamage           = 20.0f;
    f32 staminaDamage       = 20.0f;
    bool facingAttack       = true; // Defender must face incoming direction to block/parry
};

/// Pure immutable snapshot of the defender's guard state evaluated by resolveDefense(...).
struct DefenderGuardSnapshot {
    bool isBlocking            = false;
    f32 blockElapsedSec        = 0.0f;
    f32 stamina                = 100.0f;
    const WeaponMeleeConfig* weapon = nullptr;
    const ShieldConfig* shield      = nullptr; // nullptr when fighting without a shield
    f32 shieldDurability       = 0.0f;
    bool shieldBroken          = false;
};

/// Pure result returned by resolveDefense(...) without mutating any state.
struct DefenseOutcome {
    DefenseResult result       = DefenseResult::Hit;
    f32 finalHpDamage          = 0.0f;
    f32 staminaCost            = 0.0f;
    f32 shieldDurabilityDamage = 0.0f;
    bool shieldJustBroke       = false;
    f32 attackerStaggerSec     = 0.0f;
    f32 defenderStaggerSec     = 0.0f;
};

/// Immutable config database loaded from `assets/config/melee_weapons.json`.
struct MeleeConfigDatabase {
    std::vector<WeaponMeleeConfig> weapons;
    std::vector<ShieldConfig> shields;

    [[nodiscard]] const WeaponMeleeConfig* findWeapon(std::string_view id) const noexcept;
    [[nodiscard]] const ShieldConfig* findShield(std::string_view id) const noexcept;
};

[[nodiscard]] const char* combatStateName(CombatState st) noexcept;
[[nodiscard]] const char* defenseResultName(DefenseResult res) noexcept;
[[nodiscard]] const char* weightTierName(WeightTier tier) noexcept;

/// Loads weapon & shield configs from JSON file (falls back to built-in defaults if missing/malformed).
[[nodiscard]] MeleeConfigDatabase loadMeleeConfigDatabase(const std::filesystem::path& jsonPath);

/// Built-in default database (4 weapons + 2 shields) matching `assets/config/melee_weapons.json`.
[[nodiscard]] MeleeConfigDatabase makeDefaultMeleeConfigDatabase();

/// Advances the unified Player/NPC Melee Combat FSM by `dt` seconds.
[[nodiscard]] CombatStepEvents updateCombat(
    f32 dt,
    const CombatInput& input,
    const WeaponMeleeConfig& weapon,
    const ShieldConfig* shield,
    const CombatWorldHooks& hooks,
    CombatRuntimeState& state);

/// Smoothly interpolated per-entity upper-body combat pose (shared by Player and NPCs).
/// Eliminates hard cuts between Idle / Windup / Active / Recovery / Block / Parry / Clank / Stagger.
struct CombatAnimPose {
    glm::vec3 torsoRotDeg{0.0f};
    glm::vec3 armUpperR{0.0f};
    glm::vec3 armLowerR{0.0f};
    glm::vec3 armUpperL{0.0f};
    glm::vec3 armLowerL{0.0f};
    glm::vec3 armOffsetR{0.0f}; // Extra right-shoulder thrust reach in meters (-Z = forward lunge)
    f32 weaponPitchDeg = 0.0f;
    f32 weaponRollDeg  = 0.0f;
    f32 blendWeight    = 0.0f; // 0 = pure locomotion/idle, 1 = full combat posture
};

/// Advances and smoothly blends `pose` toward the continuous keyframed posture of `state`.
/// Freezes pose during Hitstop so melee impacts visibly stick before sweeping through Recovery.
void updateCombatAnimPose(
    f32 dt,
    const CombatRuntimeState& state,
    f32 animTimeSec,
    bool weaponReadyIdle,
    CombatAnimPose& pose) noexcept;

/// Pure, side-effect-free Weight-Tier Defense Resolver (100% unit-testable in isolation).
[[nodiscard]] DefenseOutcome resolveDefense(
    const IncomingAttack& attack,
    const DefenderGuardSnapshot& defender) noexcept;

/// Applies a resolved DefenseOutcome to defender & attacker runtime states (Stamina, Shield Durability, Parry/Stagger).
void applyDefenseOutcome(
    const DefenseOutcome& outcome,
    const WeaponMeleeConfig& defenderWeapon,
    CombatRuntimeState& defenderState,
    CombatRuntimeState* attackerState = nullptr) noexcept;

} // namespace voxel
