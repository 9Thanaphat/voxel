#include "world/MeleeCombat.hpp"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <variant>

namespace voxel {

namespace {

constexpr f32 kInputBufferWindowSec     = 0.15f;
constexpr f32 kStaminaRegenPerSecIdle   = 26.0f;
constexpr f32 kStaminaRegenPerSecBlock  = 5.0f;
constexpr f32 kStaminaRegenDelayAfterUse = 0.45f;
constexpr f32 kShieldBrokenCooldownSec  = 6.0f;
constexpr f32 kMinChargeToReleaseHeavy  = 0.01f;

[[nodiscard]] WeightTier clampWeightTier(int v) noexcept {
    const int c = std::clamp(v, 0, 3);
    return static_cast<WeightTier>(c);
}

[[nodiscard]] const AttackMoveConfig& activeMoveConfig(
    const WeaponMeleeConfig& weapon,
    MeleeAttackKind kind) noexcept {
    return (kind == MeleeAttackKind::Stab) ? weapon.stab : weapon.slash;
}

void transitionToState(
    CombatRuntimeState& state,
    CombatState nextState,
    f32 durationSec) noexcept {
    state.state = nextState;
    state.stateTimerSec = 0.0f;
    state.stateDurationSec = std::max(0.0f, durationSec);
}

void beginAttackWindup(
    CombatRuntimeState& state,
    const WeaponMeleeConfig& weapon,
    MeleeAttackKind kind,
    CombatStepEvents& events) noexcept {
    if (kind == MeleeAttackKind::Slash || kind == MeleeAttackKind::HeavyCharged) {
        if (state.comboWindowSec > 0.0f) {
            state.slashComboStep = static_cast<u8>((state.slashComboStep + 1U) % 4U);
        } else {
            state.slashComboStep = 0U;
        }
        state.comboWindowSec = 1.35f;
    }
    state.activeAttack = kind;
    state.chargeHeldSec = 0.0f;
    state.chargeRatio = 0.0f;
    state.hitConfirmedThisSwing = false;
    const AttackMoveConfig& move = activeMoveConfig(weapon, kind);
    transitionToState(state, CombatState::Windup, move.windupSec);
    events.enteredWindup = true;
    events.attackKind = kind;
}

void beginBlockState(
    CombatRuntimeState& state,
    CombatStepEvents& events) noexcept {
    state.activeAttack = MeleeAttackKind::None;
    state.chargeHeldSec = 0.0f;
    state.chargeRatio = 0.0f;
    state.blockHeldSec = 0.0f;
    transitionToState(state, CombatState::Block, 0.0f);
    events.enteredBlock = true;
}

// ---------------------------------------------------------------------------
// Minimal self-contained JSON parser (keeps src/world/ 0 external deps!)
// ---------------------------------------------------------------------------
struct MiniJson;
using MiniArray  = std::vector<MiniJson>;
using MiniObject = std::unordered_map<std::string, MiniJson>;

struct MiniJson {
    std::variant<std::nullptr_t, bool, f64, std::string, MiniArray, MiniObject> v{nullptr};

    [[nodiscard]] const MiniJson* find(const std::string& key) const noexcept {
        const auto* obj = std::get_if<MiniObject>(&v);
        if (!obj) {
            return nullptr;
        }
        const auto it = obj->find(key);
        return (it == obj->end()) ? nullptr : &it->second;
    }

    [[nodiscard]] f32 asFloat(f32 fb = 0.0f) const noexcept {
        if (const auto* d = std::get_if<f64>(&v)) {
            return static_cast<f32>(*d);
        }
        return fb;
    }

    [[nodiscard]] int asInt(int fb = 0) const noexcept {
        if (const auto* d = std::get_if<f64>(&v)) {
            return static_cast<int>(std::lround(*d));
        }
        return fb;
    }

    [[nodiscard]] bool asBool(bool fb = false) const noexcept {
        if (const auto* b = std::get_if<bool>(&v)) {
            return *b;
        }
        return fb;
    }

    [[nodiscard]] std::string asString(std::string_view fb = {}) const {
        if (const auto* s = std::get_if<std::string>(&v)) {
            return *s;
        }
        return std::string(fb);
    }
};

class MiniJsonParser {
public:
    explicit MiniJsonParser(std::string_view src) noexcept : s_(src) {}

    [[nodiscard]] bool parse(MiniJson& out) {
        skipWs();
        return parseVal(out);
    }

private:
    void skipWs() noexcept {
        while (p_ < s_.size()) {
            const char c = s_[p_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++p_;
            } else {
                break;
            }
        }
    }

    [[nodiscard]] char peek() const noexcept { return (p_ < s_.size()) ? s_[p_] : '\0'; }

    bool parseVal(MiniJson& out) {
        skipWs();
        const char c = peek();
        if (c == '{') return parseObj(out);
        if (c == '[') return parseArr(out);
        if (c == '"') {
            std::string str;
            if (!parseStr(str)) return false;
            out.v = std::move(str);
            return true;
        }
        if (c == 't' && s_.substr(p_, 4U) == "true") {
            p_ += 4U;
            out.v = true;
            return true;
        }
        if (c == 'f' && s_.substr(p_, 5U) == "false") {
            p_ += 5U;
            out.v = false;
            return true;
        }
        if (c == 'n' && s_.substr(p_, 4U) == "null") {
            p_ += 4U;
            out.v = nullptr;
            return true;
        }
        return parseNum(out);
    }

    bool parseStr(std::string& out) {
        if (peek() != '"') return false;
        ++p_;
        out.clear();
        while (p_ < s_.size()) {
            const char c = s_[p_++];
            if (c == '"') return true;
            if (c == '\\' && p_ < s_.size()) {
                const char e = s_[p_++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseNum(MiniJson& out) {
        const std::size_t start = p_;
        if (peek() == '-') ++p_;
        while (p_ < s_.size()) {
            const char c = s_[p_];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                ++p_;
            } else {
                break;
            }
        }
        if (p_ == start) return false;
        const std::string tok(s_.substr(start, p_ - start));
        char* end = nullptr;
        const f64 val = std::strtod(tok.c_str(), &end);
        if (end == tok.c_str()) return false;
        out.v = val;
        return true;
    }

    bool parseArr(MiniJson& out) {
        ++p_; // '['
        MiniArray arr;
        skipWs();
        if (peek() == ']') {
            ++p_;
            out.v = std::move(arr);
            return true;
        }
        while (p_ < s_.size()) {
            MiniJson elem;
            if (!parseVal(elem)) return false;
            arr.push_back(std::move(elem));
            skipWs();
            if (peek() == ',') {
                ++p_;
                continue;
            }
            if (peek() == ']') {
                ++p_;
                out.v = std::move(arr);
                return true;
            }
            return false;
        }
        return false;
    }

    bool parseObj(MiniJson& out) {
        ++p_; // '{'
        MiniObject obj;
        skipWs();
        if (peek() == '}') {
            ++p_;
            out.v = std::move(obj);
            return true;
        }
        while (p_ < s_.size()) {
            skipWs();
            std::string key;
            if (!parseStr(key)) return false;
            skipWs();
            if (peek() != ':') return false;
            ++p_;
            MiniJson val;
            if (!parseVal(val)) return false;
            obj.emplace(std::move(key), std::move(val));
            skipWs();
            if (peek() == ',') {
                ++p_;
                continue;
            }
            if (peek() == '}') {
                ++p_;
                out.v = std::move(obj);
                return true;
            }
            return false;
        }
        return false;
    }

    std::string_view s_;
    std::size_t p_ = 0U;
};

[[nodiscard]] AttackMoveConfig parseMoveConfig(const MiniJson* j, const AttackMoveConfig& fb) noexcept {
    if (!j) return fb;
    AttackMoveConfig m = fb;
    if (const auto* f = j->find("windup_sec"))        m.windupSec = f->asFloat(m.windupSec);
    if (const auto* f = j->find("active_sec"))        m.activeSec = f->asFloat(m.activeSec);
    if (const auto* f = j->find("recovery_sec"))      m.recoverySec = f->asFloat(m.recoverySec);
    if (const auto* f = j->find("base_damage"))       m.baseDamage = f->asFloat(m.baseDamage);
    if (const auto* f = j->find("max_charge_damage")) m.maxChargeDamage = f->asFloat(m.maxChargeDamage);
    if (const auto* f = j->find("charge_time_sec"))   m.chargeTimeSec = f->asFloat(m.chargeTimeSec);
    if (const auto* f = j->find("heavy_threshold"))   m.heavyThreshold = f->asFloat(m.heavyThreshold);
    if (const auto* f = j->find("range_meters"))      m.rangeMeters = f->asFloat(m.rangeMeters);
    if (const auto* f = j->find("sweep_arc_deg"))     m.sweepArcDeg = f->asFloat(m.sweepArcDeg);
    if (const auto* f = j->find("sphere_radius"))     m.sphereRadius = f->asFloat(m.sphereRadius);
    if (const auto* f = j->find("stamina_cost"))      m.staminaCost = f->asFloat(m.staminaCost);
    if (const auto* f = j->find("stamina_damage"))    m.staminaDamage = f->asFloat(m.staminaDamage);
    if (const auto* f = j->find("hitstop_sec"))       m.hitstopSec = f->asFloat(m.hitstopSec);
    if (const auto* f = j->find("clank_stun_sec"))    m.clankStunSec = f->asFloat(m.clankStunSec);
    if (const auto* f = j->find("can_clank"))         m.canClank = f->asBool(m.canClank);
    return m;
}

} // namespace

const char* combatStateName(CombatState st) noexcept {
    switch (st) {
    case CombatState::Idle:         return "IDLE";
    case CombatState::Windup:       return "WINDUP";
    case CombatState::Active:       return "ACTIVE";
    case CombatState::Recovery:     return "RECOVERY";
    case CombatState::Block:        return "BLOCK";
    case CombatState::ParrySuccess: return "PARRY";
    case CombatState::Stagger:      return "STAGGER";
    case CombatState::Clank:        return "CLANK";
    }
    return "IDLE";
}

const char* defenseResultName(DefenseResult res) noexcept {
    switch (res) {
    case DefenseResult::Hit:         return "HIT";
    case DefenseResult::ChipHit:     return "CHIP HIT";
    case DefenseResult::Blocked:     return "BLOCKED";
    case DefenseResult::GuardBroken: return "GUARD BROKEN";
    case DefenseResult::Parried:     return "PARRIED";
    }
    return "HIT";
}

const char* weightTierName(WeightTier tier) noexcept {
    switch (tier) {
    case WeightTier::Light:   return "LIGHT";
    case WeightTier::Medium:  return "MEDIUM";
    case WeightTier::Heavy:   return "HEAVY";
    case WeightTier::Massive: return "MASSIVE";
    }
    return "MEDIUM";
}

const WeaponMeleeConfig* MeleeConfigDatabase::findWeapon(std::string_view id) const noexcept {
    for (const WeaponMeleeConfig& w : weapons) {
        if (w.id == id) return &w;
    }
    return weapons.empty() ? nullptr : &weapons.front();
}

const ShieldConfig* MeleeConfigDatabase::findShield(std::string_view id) const noexcept {
    for (const ShieldConfig& s : shields) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

MeleeConfigDatabase makeDefaultMeleeConfigDatabase() {
    MeleeConfigDatabase db{};

    // 1) Stone Spear (Tier 0 Light — narrow tunnel specialist!)
    {
        WeaponMeleeConfig w{};
        w.id = "stone_spear";
        w.displayName = "STONE SPEAR";
        w.era = "stone";
        w.weightTier = WeightTier::Light;
        w.guardTier = WeightTier::Light;
        w.parryWindowSec = 0.16f;
        w.parrySuccessSec = 0.24f;
        w.weaponChipRatio = 0.35f;
        w.blockStaminaMult = 1.25f;
        w.slash = {0.24f, 0.12f, 0.30f, 12.0f, 22.0f, 0.70f, 0.50f, 2.35f, 62.0f, 0.22f, 12.0f, 14.0f, 0.03f, 0.35f, true};
        w.stab  = {0.15f, 0.12f, 0.24f, 20.0f, 20.0f, 0.00f, 1.00f, 2.95f,  0.0f, 0.22f, 11.0f, 16.0f, 0.035f, 0.0f, false};
        db.weapons.push_back(std::move(w));
    }

    // 2) Battle Axe (Tier 2 Heavy — strong cleave & heavy guard pressure)
    {
        WeaponMeleeConfig w{};
        w.id = "battle_axe";
        w.displayName = "BATTLE AXE";
        w.era = "medieval";
        w.weightTier = WeightTier::Heavy;
        w.guardTier = WeightTier::Medium;
        w.parryWindowSec = 0.15f;
        w.parrySuccessSec = 0.26f;
        w.weaponChipRatio = 0.28f;
        w.blockStaminaMult = 1.10f;
        w.slash = {0.32f, 0.15f, 0.38f, 30.0f, 58.0f, 0.85f, 0.45f, 2.15f, 80.0f, 0.26f, 20.0f, 32.0f, 0.045f, 0.35f, true};
        w.stab  = {0.20f, 0.10f, 0.28f, 15.0f, 15.0f, 0.00f, 1.00f, 1.75f,  0.0f, 0.22f, 13.0f, 16.0f, 0.03f, 0.0f, false};
        db.weapons.push_back(std::move(w));
    }

    // 3) Longsword (Tier 1 Medium — versatile slash, thrust, and crisp parry window)
    {
        WeaponMeleeConfig w{};
        w.id = "longsword";
        w.displayName = "LONGSWORD";
        w.era = "medieval";
        w.weightTier = WeightTier::Medium;
        w.guardTier = WeightTier::Medium;
        w.parryWindowSec = 0.20f;
        w.parrySuccessSec = 0.28f;
        w.weaponChipRatio = 0.22f;
        w.blockStaminaMult = 0.90f;
        w.slash = {0.22f, 0.14f, 0.28f, 24.0f, 45.0f, 0.72f, 0.45f, 2.35f, 76.0f, 0.24f, 15.0f, 22.0f, 0.04f, 0.35f, true};
        w.stab  = {0.17f, 0.12f, 0.24f, 22.0f, 22.0f, 0.00f, 1.00f, 2.55f,  0.0f, 0.20f, 13.0f, 18.0f, 0.035f, 0.0f, false};
        db.weapons.push_back(std::move(w));
    }

    // 4) Warhammer (Tier 3 Massive — crushing guard-breaker!)
    {
        WeaponMeleeConfig w{};
        w.id = "warhammer";
        w.displayName = "WARHAMMER";
        w.era = "medieval";
        w.weightTier = WeightTier::Massive;
        w.guardTier = WeightTier::Heavy;
        w.parryWindowSec = 0.12f;
        w.parrySuccessSec = 0.24f;
        w.weaponChipRatio = 0.20f;
        w.blockStaminaMult = 1.05f;
        w.slash = {0.42f, 0.16f, 0.48f, 38.0f, 74.0f, 1.05f, 0.40f, 2.10f, 70.0f, 0.28f, 28.0f, 48.0f, 0.05f, 0.35f, true};
        w.stab  = {0.24f, 0.10f, 0.32f, 18.0f, 18.0f, 0.00f, 1.00f, 1.80f,  0.0f, 0.24f, 16.0f, 24.0f, 0.035f, 0.0f, false};
        db.weapons.push_back(std::move(w));
    }

    // Shield 1: Wooden Shield (Tier 1 Medium)
    db.shields.push_back(ShieldConfig{
        "wooden_shield", "WOODEN SHIELD", "medieval",
        WeightTier::Medium, 120.0f, 0.08f, 0.55f, 0.18f, true, false
    });

    // Shield 2: Heavy Iron Shield (Tier 3 Massive — blocks industrial Bullets!)
    db.shields.push_back(ShieldConfig{
        "iron_shield", "HEAVY IRON SHIELD", "industrial",
        WeightTier::Massive, 320.0f, 0.10f, 0.40f, 0.10f, true, true
    });

    return db;
}

MeleeConfigDatabase loadMeleeConfigDatabase(const std::filesystem::path& jsonPath) {
    std::ifstream in(jsonPath, std::ios::binary);
    if (!in) {
        return makeDefaultMeleeConfigDatabase();
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string src = ss.str();

    MiniJson root;
    MiniJsonParser parser(src);
    if (!parser.parse(root)) {
        return makeDefaultMeleeConfigDatabase();
    }

    MeleeConfigDatabase db{};
    if (const MiniJson* wArr = root.find("weapons")) {
        if (const auto* arr = std::get_if<MiniArray>(&wArr->v)) {
            for (const MiniJson& item : *arr) {
                WeaponMeleeConfig w{};
                w.id = item.find("id") ? item.find("id")->asString() : "";
                if (w.id.empty()) continue;
                w.displayName = item.find("display_name") ? item.find("display_name")->asString(w.id) : w.id;
                w.era = item.find("era") ? item.find("era")->asString("medieval") : "medieval";
                w.weightTier = clampWeightTier(item.find("weight_tier") ? item.find("weight_tier")->asInt(1) : 1);
                w.guardTier  = clampWeightTier(item.find("guard_tier") ? item.find("guard_tier")->asInt(1) : 1);
                w.parryWindowSec   = item.find("parry_window_sec") ? item.find("parry_window_sec")->asFloat(0.18f) : 0.18f;
                w.parrySuccessSec  = item.find("parry_success_sec") ? item.find("parry_success_sec")->asFloat(0.26f) : 0.26f;
                w.weaponChipRatio  = item.find("weapon_chip_ratio") ? item.find("weapon_chip_ratio")->asFloat(0.25f) : 0.25f;
                w.blockStaminaMult = item.find("block_stamina_mult") ? item.find("block_stamina_mult")->asFloat(1.0f) : 1.0f;
                AttackMoveConfig defaultStab{};
                defaultStab.canClank = false;
                defaultStab.chargeTimeSec = 0.0f;
                defaultStab.sweepArcDeg = 0.0f;
                w.slash = parseMoveConfig(item.find("slash"), AttackMoveConfig{});
                w.stab  = parseMoveConfig(item.find("stab"), defaultStab);
                db.weapons.push_back(std::move(w));
            }
        }
    }

    if (const MiniJson* sArr = root.find("shields")) {
        if (const auto* arr = std::get_if<MiniArray>(&sArr->v)) {
            for (const MiniJson& item : *arr) {
                ShieldConfig s{};
                s.id = item.find("id") ? item.find("id")->asString() : "";
                if (s.id.empty()) continue;
                s.displayName = item.find("display_name") ? item.find("display_name")->asString(s.id) : s.id;
                s.era = item.find("era") ? item.find("era")->asString("medieval") : "medieval";
                s.weightTier = clampWeightTier(item.find("weight_tier") ? item.find("weight_tier")->asInt(1) : 1);
                s.maxDurability       = item.find("max_durability") ? item.find("max_durability")->asFloat(120.0f) : 120.0f;
                s.parryWindowBonusSec = item.find("parry_window_bonus_sec") ? item.find("parry_window_bonus_sec")->asFloat(0.08f) : 0.08f;
                s.blockStaminaMult    = item.find("block_stamina_mult") ? item.find("block_stamina_mult")->asFloat(0.55f) : 0.55f;
                s.chipDamageRatio     = item.find("chip_damage_ratio") ? item.find("chip_damage_ratio")->asFloat(0.18f) : 0.18f;
                s.canBlockProjectile  = item.find("can_block_projectile") ? item.find("can_block_projectile")->asBool(true) : true;
                s.canBlockBullet      = item.find("can_block_bullet") ? item.find("can_block_bullet")->asBool(false) : false;
                db.shields.push_back(std::move(s));
            }
        }
    }

    if (db.weapons.empty() || db.shields.empty()) {
        return makeDefaultMeleeConfigDatabase();
    }
    return db;
}

// ===========================================================================
// 1. Unified Player & NPC Melee Combat FSM (Data-Oriented, Pure CPU)
// ===========================================================================
CombatStepEvents updateCombat(
    f32 dt,
    const CombatInput& input,
    const WeaponMeleeConfig& weapon,
    const ShieldConfig* shield,
    const CombatWorldHooks& hooks,
    CombatRuntimeState& state) {
    CombatStepEvents events{};
    if (dt <= 0.0f) {
        return events;
    }

    // -----------------------------------------------------------------------
    // Step 1: Capture 3-Button Input Buffer (~0.15s) even during Recovery/Hitstop
    // -----------------------------------------------------------------------
    if (state.bufferTimerSec > 0.0f) {
        state.bufferTimerSec = std::max(0.0f, state.bufferTimerSec - dt);
        if (state.bufferTimerSec <= 0.0f) {
            state.bufferedAction = BufferedCombatAction::None;
        }
    }
    if (state.state != CombatState::Idle && state.state != CombatState::Block) {
        if (input.stabPulse) {
            state.bufferedAction = BufferedCombatAction::Stab;
            state.bufferTimerSec = kInputBufferWindowSec;
        } else if (input.lmbPressed) {
            state.bufferedAction = BufferedCombatAction::Slash;
            state.bufferTimerSec = kInputBufferWindowSec;
        } else if (input.rmbHeld && state.bufferedAction == BufferedCombatAction::None) {
            state.bufferedAction = BufferedCombatAction::Block;
            state.bufferTimerSec = kInputBufferWindowSec;
        }
    }

    // -----------------------------------------------------------------------
    // Step 2: Hitstop Gate (0.03-0.05s freeze on confirmed melee impact)
    // Pauses FSM timers cleanly so the weapon visibly bites into the target!
    // -----------------------------------------------------------------------
    if (state.hitstopTimerSec > 0.0f) {
        state.hitstopTimerSec = std::max(0.0f, state.hitstopTimerSec - dt);
        return events;
    }

    // -----------------------------------------------------------------------
    // Step 3: Shield Cooldown & Stamina Regeneration
    // -----------------------------------------------------------------------
    if (state.shieldBrokenCooldownSec > 0.0f) {
        state.shieldBrokenCooldownSec = std::max(0.0f, state.shieldBrokenCooldownSec - dt);
        if (state.shieldBrokenCooldownSec <= 0.0f && shield != nullptr && state.shieldDurability <= 0.0f) {
            // Restore shield readiness after temporary break cooldown (or caller swaps shield)
            state.shieldDurability = shield->maxDurability * 0.35f;
        }
    }
    if (state.staminaRegenDelaySec > 0.0f) {
        state.staminaRegenDelaySec = std::max(0.0f, state.staminaRegenDelaySec - dt);
    } else if (state.state == CombatState::Idle) {
        state.stamina = std::min(state.maxStamina, state.stamina + kStaminaRegenPerSecIdle * dt);
    } else if (state.state == CombatState::Block) {
        state.stamina = std::min(state.maxStamina, state.stamina + kStaminaRegenPerSecBlock * dt);
    }
    if (state.state == CombatState::Idle && state.comboWindowSec > 0.0f) {
        state.comboWindowSec = std::max(0.0f, state.comboWindowSec - dt);
    }

    // Helper: consume either buffered input or live input when entering from Idle / end of Recovery
    auto tryStartNextAction = [&]() noexcept -> bool {
        const BufferedCombatAction queued = (state.bufferTimerSec > 0.0f)
            ? state.bufferedAction
            : BufferedCombatAction::None;

        const bool wantStab  = (queued == BufferedCombatAction::Stab) || input.stabPulse;
        const bool wantSlash = (queued == BufferedCombatAction::Slash) || input.lmbPressed || input.lmbHeld;
        const bool wantBlock = (queued == BufferedCombatAction::Block) || input.rmbHeld;

        if (wantStab && state.stamina >= weapon.stab.staminaCost * 0.5f) {
            state.bufferedAction = BufferedCombatAction::None;
            state.bufferTimerSec = 0.0f;
            beginAttackWindup(state, weapon, MeleeAttackKind::Stab, events);
            return true;
        }
        if (wantSlash && state.stamina >= weapon.slash.staminaCost * 0.5f) {
            state.bufferedAction = BufferedCombatAction::None;
            state.bufferTimerSec = 0.0f;
            beginAttackWindup(state, weapon, MeleeAttackKind::Slash, events);
            return true;
        }
        if (wantBlock) {
            state.bufferedAction = BufferedCombatAction::None;
            state.bufferTimerSec = 0.0f;
            beginBlockState(state, events);
            return true;
        }
        return false;
    };

    // -----------------------------------------------------------------------
    // Step 4: Finite State Machine Transitions
    // -----------------------------------------------------------------------
    switch (state.state) {
    case CombatState::Idle: {
        (void)tryStartNextAction();
        break;
    }

    case CombatState::Windup: {
        state.stateTimerSec += dt;
        const AttackMoveConfig& move = activeMoveConfig(weapon, state.activeAttack);

        // Early feint cancel into Block (first 45% of Windup)
        if (input.rmbHeld && state.stateTimerSec < move.windupSec * 0.45f) {
            beginBlockState(state, events);
            break;
        }

        // LMB Charge accumulation for Slash -> HeavyCharged (Stab has chargeTimeSec == 0 -> never charges)
        bool readyToRelease = (state.stateTimerSec >= move.windupSec);
        if (state.activeAttack == MeleeAttackKind::Slash || state.activeAttack == MeleeAttackKind::HeavyCharged) {
            if (move.chargeTimeSec > kMinChargeToReleaseHeavy && input.lmbHeld && !input.lmbReleased) {
                state.chargeHeldSec += dt;
                state.chargeRatio = std::clamp(state.chargeHeldSec / move.chargeTimeSec, 0.0f, 1.0f);
                if (state.chargeRatio >= move.heavyThreshold) {
                    state.activeAttack = MeleeAttackKind::HeavyCharged;
                }
                // Hold in Windup while charging until player releases LMB or reaches 100% full charge
                if (state.chargeRatio < 1.0f) {
                    readyToRelease = false;
                }
            }
        }

        if (readyToRelease) {
            // Spend stamina and launch Active hit frames
            const f32 chargeStaminaMult = 1.0f + 0.45f * state.chargeRatio;
            state.stamina = std::max(0.0f, state.stamina - move.staminaCost * chargeStaminaMult);
            state.staminaRegenDelaySec = kStaminaRegenDelayAfterUse;
            state.hitConfirmedThisSwing = false;
            transitionToState(state, CombatState::Active, move.activeSec);
            events.enteredActive = true;
            events.attackKind = state.activeAttack;
            events.chargeRatioAtRelease = state.chargeRatio;
        }
        break;
    }

    case CombatState::Active: {
        state.stateTimerSec += dt;
        const AttackMoveConfig& move = activeMoveConfig(weapon, state.activeAttack);

        // Evaluate spatial sweep / spherecast once per swing (until hit or wall clank)
        if (!state.hitConfirmedThisSwing) {
            SweepHitQueryResult hit{};
            const bool isStab = (state.activeAttack == MeleeAttackKind::Stab);
            if (isStab) {
                // Tunnel Advantage: Single center SphereCast, canClank == false
                if (hooks.sphereCastStab) {
                    hit = hooks.sphereCastStab(move.rangeMeters, move.sphereRadius);
                }
            } else {
                // Horizontal Slash Arc Sweep: detects narrow mine walls before targets
                if (hooks.sweepSlashArc) {
                    hit = hooks.sweepSlashArc(move.rangeMeters, move.sweepArcDeg, move.sphereRadius);
                }
            }

            // Mine-Tunnel Wall Clank Rule: Slash hits wall before enemy & weapon allows clank!
            if (hit.hitWallFirst && move.canClank) {
                state.hitConfirmedThisSwing = true;
                state.lastEventWorldPos = hit.hitPoint;
                events.wallClanked = true;
                events.impactPoint = hit.hitPoint;
                events.resolvedDamage = 0.0f;
                // Hard cancel into Clank state (0 damage, ~0.35s recoil stun)
                transitionToState(state, CombatState::Clank, move.clankStunSec);
                break;
            }

            if (hit.hitTarget) {
                state.hitConfirmedThisSwing = true;
                state.lastEventWorldPos = hit.hitPoint;
                const f32 dmg = isStab
                    ? move.baseDamage
                    : (move.baseDamage + (move.maxChargeDamage - move.baseDamage) * state.chargeRatio);
                const f32 stamDmg = move.staminaDamage * (1.0f + 0.55f * state.chargeRatio);

                // Upgrade effective weight tier by +1 (clamped to Massive) on a fully HeavyCharged strike
                const int rawTier = static_cast<int>(weapon.weightTier) +
                    ((state.activeAttack == MeleeAttackKind::HeavyCharged) ? 1 : 0);

                events.targetHit = true;
                events.targetEntityId = hit.targetEntityId;
                events.attackKind = state.activeAttack;
                events.attackClass = isStab
                    ? AttackClass::MeleeStab
                    : ((state.activeAttack == MeleeAttackKind::HeavyCharged)
                           ? AttackClass::HeavyCharged
                           : AttackClass::MeleeSlash);
                events.effectiveTier = clampWeightTier(rawTier);
                events.resolvedDamage = dmg;
                events.resolvedStaminaDamage = stamDmg;
                events.chargeRatioAtRelease = state.chargeRatio;
                events.impactPoint = hit.hitPoint;

                // Trigger tactile Hitstop freeze (0.03-0.05s) on confirmed melee impact!
                state.hitstopTimerSec = move.hitstopSec;
            }
        }

        if (state.stateTimerSec >= state.stateDurationSec) {
            if (state.activeAttack == MeleeAttackKind::Slash ||
                state.activeAttack == MeleeAttackKind::HeavyCharged) {
                state.comboWindowSec = 1.25f;
            }
            transitionToState(state, CombatState::Recovery, move.recoverySec);
        }
        break;
    }

    case CombatState::Recovery: {
        state.stateTimerSec += dt;
        if (state.stateTimerSec >= state.stateDurationSec) {
            state.activeAttack = MeleeAttackKind::None;
            state.chargeHeldSec = 0.0f;
            state.chargeRatio = 0.0f;
            // Seamlessly chain buffered input (0-frame lag) or return to Idle
            if (!tryStartNextAction()) {
                transitionToState(state, CombatState::Idle, 0.0f);
            }
        }
        break;
    }

    case CombatState::Block: {
        state.stateTimerSec += dt;
        state.blockHeldSec += dt;
        if (!input.rmbHeld) {
            transitionToState(state, CombatState::Idle, 0.0f);
            (void)tryStartNextAction();
        }
        break;
    }

    case CombatState::ParrySuccess: {
        state.stateTimerSec += dt;
        // Allow fast riposte counter-attack during second half of ParrySuccess!
        if (state.stateTimerSec >= state.stateDurationSec * 0.45f) {
            if (tryStartNextAction()) {
                break;
            }
        }
        if (state.stateTimerSec >= state.stateDurationSec) {
            transitionToState(state, CombatState::Idle, 0.0f);
        }
        break;
    }

    case CombatState::Stagger:
    case CombatState::Clank: {
        state.stateTimerSec += dt;
        if (state.stateTimerSec >= state.stateDurationSec) {
            state.activeAttack = MeleeAttackKind::None;
            state.chargeHeldSec = 0.0f;
            state.chargeRatio = 0.0f;
            if (!tryStartNextAction()) {
                transitionToState(state, CombatState::Idle, 0.0f);
            }
        }
        break;
    }
    }

    return events;
}

// ===========================================================================
// 1B. Continuous Smooth Combat Pose Evaluator (Zero-Snap across all 8 States)
// ===========================================================================
void updateCombatAnimPose(
    f32 dt,
    const CombatRuntimeState& state,
    f32 animTimeSec,
    bool weaponReadyIdle,
    CombatAnimPose& pose) noexcept {
    if (dt <= 0.0f) {
        return;
    }
    // Freeze pose cleanly during tactile Hitstop so the weapon visibly bites into the target!
    if (state.hitstopTimerSec > 0.0f) {
        return;
    }

    auto smooth01 = [](f32 x) noexcept -> f32 {
        const f32 t = std::clamp(x, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    auto easeOutCubic = [](f32 x) noexcept -> f32 {
        const f32 t = 1.0f - std::clamp(x, 0.0f, 1.0f);
        return 1.0f - t * t * t;
    };

    const f32 prog = (state.stateDurationSec > 1e-4f)
        ? std::clamp(state.stateTimerSec / state.stateDurationSec, 0.0f, 1.0f)
        : 0.0f;
    const f32 breath = std::sin(animTimeSec * 2.4f);

    // Default combat-ready stance (arms poised slightly forward, ready to slash/stab/block)
    CombatAnimPose ready{};
    ready.torsoRotDeg    = glm::vec3{-4.0f + 1.2f * breath, -6.0f, 0.0f};
    ready.armUpperR      = glm::vec3{22.0f + 1.5f * breath, -4.0f, 4.0f};
    ready.armLowerR      = glm::vec3{34.0f, 0.0f, 0.0f};
    ready.armUpperL      = glm::vec3{16.0f - 1.5f * breath, 6.0f, -6.0f};
    ready.armLowerL      = glm::vec3{28.0f, 0.0f, 0.0f};
    ready.weaponPitchDeg = 0.0f;
    ready.weaponRollDeg  = 6.0f;
    ready.blendWeight    = weaponReadyIdle ? 0.55f : 0.0f;

    CombatAnimPose target = ready;
    f32 blendSpeed = 10.0f;

    const bool isStab  = (state.activeAttack == MeleeAttackKind::Stab);
    const bool isHeavy = (state.activeAttack == MeleeAttackKind::HeavyCharged);

    // 4 FK-verified alternating slash directions (cycles 0 -> 1 -> 2 -> 3 on chained swings!):
    //   [0] High-Right -> Low-Left Diagonal Cleave
    //   [1] Low-Left   -> High-Right Backhand Return (flows seamlessly out of [0]!)
    //   [2] Wide Horizontal Right -> Left Sweep
    //   [3] Overhead Vertical Downward Chop Finisher
    struct SlashPoseKey {
        glm::vec3 torsoRotDeg{0.0f};
        glm::vec3 armUpperR{0.0f};
        glm::vec3 armLowerR{0.0f};
        glm::vec3 armUpperL{0.0f};
        glm::vec3 armLowerL{0.0f};
        glm::vec3 armOffsetR{0.0f};
        f32 weaponPitchDeg = 0.0f;
        f32 weaponRollDeg  = 0.0f;
    };
    struct SlashPattern {
        SlashPoseKey windup;
        SlashPoseKey mid;
        SlashPoseKey end;
    };
    auto getSlashPattern = [](u8 step, f32 hBoost) noexcept -> SlashPattern {
        switch (step & 3U) {
        case 1U: // Low-Left -> High-Right Backhand Return Slash!
            return SlashPattern{
                {{-10.0f,  32.0f * hBoost, -6.0f}, { 38.0f,  56.0f * hBoost, -22.0f}, {42.0f, 0.0f, 0.0f}, {18.0f, -14.0f, -12.0f}, {32.0f, 0.0f, 0.0f}, {-0.05f, -0.02f,  0.02f}, -42.0f, -72.0f},
                {{ -2.0f,   0.0f,           0.0f}, { 70.0f,   8.0f,           -4.0f}, {24.0f, 0.0f, 0.0f}, {24.0f,  10.0f,  -8.0f}, {34.0f, 0.0f, 0.0f}, { 0.02f,  0.01f, -0.06f}, -72.0f, -66.0f},
                {{  8.0f, -30.0f * hBoost,  6.0f}, {104.0f, -38.0f * hBoost,  22.0f}, {16.0f, 0.0f, 0.0f}, {16.0f,  24.0f, -10.0f}, {28.0f, 0.0f, 0.0f}, { 0.06f,  0.03f, -0.02f}, -56.0f, -54.0f},
            };
        case 2U: // Wide Horizontal Right -> Left Sweep!
            return SlashPattern{
                {{ -4.0f, -34.0f * hBoost,  4.0f}, { 62.0f, -44.0f * hBoost,  32.0f}, {38.0f, 0.0f, 0.0f}, {26.0f,  20.0f, -10.0f}, {38.0f, 0.0f, 0.0f}, { 0.07f,  0.00f,  0.05f}, -56.0f,  86.0f},
                {{ -8.0f,   2.0f,           0.0f}, { 76.0f,   6.0f,            4.0f}, {18.0f, 0.0f, 0.0f}, {22.0f,  -4.0f, -12.0f}, {32.0f, 0.0f, 0.0f}, { 0.02f,  0.00f, -0.08f}, -82.0f,  88.0f},
                {{-10.0f,  38.0f * hBoost, -4.0f}, { 66.0f,  54.0f * hBoost, -24.0f}, {22.0f, 0.0f, 0.0f}, {14.0f, -22.0f, -16.0f}, {26.0f, 0.0f, 0.0f}, {-0.06f,  0.00f, -0.03f}, -72.0f,  88.0f},
            };
        case 3U: // Overhead Vertical Downward Chop Finisher!
            return SlashPattern{
                {{ 14.0f * hBoost, -8.0f,  2.0f}, {142.0f,   6.0f,   4.0f}, {44.0f, 0.0f, 0.0f}, {46.0f,  16.0f, -10.0f}, {42.0f, 0.0f, 0.0f}, { 0.00f,  0.04f,  0.05f}, -18.0f,   0.0f},
                {{ -4.0f,           4.0f,  0.0f}, { 82.0f,  10.0f,  -2.0f}, {18.0f, 0.0f, 0.0f}, {26.0f,   0.0f, -12.0f}, {30.0f, 0.0f, 0.0f}, { 0.00f,  0.02f, -0.08f}, -78.0f,   0.0f},
                {{-18.0f * hBoost, 12.0f, -2.0f}, { 22.0f,  14.0f,  -4.0f}, {16.0f, 0.0f, 0.0f}, {12.0f, -12.0f, -14.0f}, {24.0f, 0.0f, 0.0f}, {-0.02f, -0.03f, -0.04f}, -52.0f,   0.0f},
            };
        default: // [0] High-Right -> Low-Left Diagonal Cleave
            return SlashPattern{
                {{  9.0f, -28.0f * hBoost,  4.0f}, {102.0f, -24.0f * hBoost,  16.0f}, {48.0f, 0.0f, 0.0f}, {28.0f,  18.0f, -10.0f}, {40.0f, 0.0f, 0.0f}, { 0.04f,  0.02f,  0.04f}, -24.0f,  48.0f},
                {{ -2.0f,   4.0f,          -2.0f}, { 66.0f,  16.0f,            0.0f}, {30.0f, 0.0f, 0.0f}, {22.0f,   0.0f, -12.0f}, {34.0f, 0.0f, 0.0f}, { 0.02f,  0.00f, -0.07f}, -58.0f,  56.0f},
                {{-14.0f,  34.0f * hBoost, -6.0f}, { 26.0f,  52.0f * hBoost, -16.0f}, {18.0f, 0.0f, 0.0f}, {12.0f, -16.0f, -14.0f}, {26.0f, 0.0f, 0.0f}, {-0.04f, -0.02f, -0.02f}, -44.0f,  62.0f},
            };
        }
    };
    auto mixSlashKey = [](const SlashPoseKey& a, const SlashPoseKey& b, f32 t) noexcept -> SlashPoseKey {
        return SlashPoseKey{
            glm::mix(a.torsoRotDeg, b.torsoRotDeg, t),
            glm::mix(a.armUpperR, b.armUpperR, t),
            glm::mix(a.armLowerR, b.armLowerR, t),
            glm::mix(a.armUpperL, b.armUpperL, t),
            glm::mix(a.armLowerL, b.armLowerL, t),
            glm::mix(a.armOffsetR, b.armOffsetR, t),
            glm::mix(a.weaponPitchDeg, b.weaponPitchDeg, t),
            glm::mix(a.weaponRollDeg, b.weaponRollDeg, t),
        };
    };
    auto bezierSlashKey = [&](const SlashPattern& pat, f32 t) noexcept -> SlashPoseKey {
        return mixSlashKey(mixSlashKey(pat.windup, pat.mid, t), mixSlashKey(pat.mid, pat.end, t), t);
    };
    auto applySlashKey = [](CombatAnimPose& dst, const SlashPoseKey& k) noexcept {
        dst.torsoRotDeg    = k.torsoRotDeg;
        dst.armUpperR      = k.armUpperR;
        dst.armLowerR      = k.armLowerR;
        dst.armUpperL      = k.armUpperL;
        dst.armLowerL      = k.armLowerL;
        dst.armOffsetR     = k.armOffsetR;
        dst.weaponPitchDeg = k.weaponPitchDeg;
        dst.weaponRollDeg  = k.weaponRollDeg;
    };

    switch (state.state) {
    case CombatState::Idle: {
        target = ready;
        blendSpeed = 9.0f;
        break;
    }

    case CombatState::Windup: {
        target.blendWeight = 1.0f;
        const f32 u = smooth01(prog);
        if (isStab) {
            // FK-verified straight-line thrust windup:
            // Pull elbow cleanly back to right hip while leveling the blade horizontally dead-forward (-Z)!
            target.torsoRotDeg    = glm::vec3{-6.0f, -20.0f * u, 0.0f};
            target.armUpperR      = glm::vec3{22.0f - 48.0f * u, -4.0f + 24.0f * u, 4.0f + 4.0f * u};
            target.armLowerR      = glm::vec3{34.0f + 70.0f * u, 0.0f, 0.0f};
            target.armUpperL      = glm::vec3{20.0f + 16.0f * u, 16.0f * u, -8.0f};
            target.armLowerL      = glm::vec3{32.0f + 14.0f * u, 0.0f, 0.0f};
            target.armOffsetR     = glm::vec3{0.0f, -0.02f * u, 0.10f * u};
            target.weaponPitchDeg = -94.0f * u;
            target.weaponRollDeg  = 0.0f;
            blendSpeed = 24.0f;
        } else {
            // Multi-directional Slash & HeavyCharged windup coil!
            const f32 c = std::clamp(state.chargeRatio, 0.0f, 1.0f);
            const f32 hBoost = 1.0f + 0.24f * c;
            const SlashPattern pat = getSlashPattern(state.slashComboStep, hBoost);
            const SlashPoseKey readyKey{
                ready.torsoRotDeg, ready.armUpperR, ready.armLowerR,
                ready.armUpperL, ready.armLowerL, ready.armOffsetR,
                ready.weaponPitchDeg, ready.weaponRollDeg,
            };
            const f32 coil = std::clamp(u + 0.35f * c, 0.0f, 1.0f);
            SlashPoseKey k = mixSlashKey(readyKey, pat.windup, coil);
            if (c > 0.30f) {
                const f32 tremble = std::sin(animTimeSec * 30.0f) * 2.0f * c;
                k.armUpperR.x += tremble;
                k.torsoRotDeg.y *= (1.0f + 0.15f * c);
            }
            applySlashKey(target, k);
            blendSpeed = 18.0f;
        }
        break;
    }

    case CombatState::Active: {
        target.blendWeight = 1.0f;
        const f32 s = easeOutCubic(prog);
        if (isStab) {
            // FK-verified explosive straight forward lunge down the crosshair!
            // Blade stays locked dead-horizontal along -Z (blade_dir ≈ (0, 0, -1)) from windup to full 1.8m extension!
            target.torsoRotDeg    = glm::vec3{-6.0f - 4.0f * s, -20.0f + 40.0f * s, 0.0f};
            target.armUpperR      = glm::vec3{-26.0f + 110.0f * s, 20.0f - 38.0f * s, 8.0f - 12.0f * s};
            target.armLowerR      = glm::vec3{104.0f - 92.0f * s, 0.0f, 0.0f};
            target.armUpperL      = glm::vec3{36.0f - 28.0f * s, 16.0f - 26.0f * s, -10.0f};
            target.armLowerL      = glm::vec3{46.0f - 24.0f * s, 0.0f, 0.0f};
            target.armOffsetR     = glm::vec3{0.0f, -0.02f + 0.04f * s, 0.10f - 0.26f * s};
            target.weaponPitchDeg = -94.0f - 14.0f * s;
            target.weaponRollDeg  = 0.0f;
            blendSpeed = 46.0f;
        } else {
            // 3-point quadratic Bezier arc so every slash sweeps wide OUTWARD in front of the player!
            const f32 hBoost = isHeavy ? 1.20f : 1.0f;
            const SlashPattern pat = getSlashPattern(state.slashComboStep, hBoost);
            applySlashKey(target, bezierSlashKey(pat, s));
            blendSpeed = 40.0f;
        }
        break;
    }

    case CombatState::Recovery: {
        // Hold follow-through briefly (0..0.18), then smoothly retract back to ready stance (0.18..1.0)!
        const f32 r = smooth01((prog - 0.18f) / 0.82f);
        CombatAnimPose endPose{};
        if (isStab) {
            endPose.torsoRotDeg    = glm::vec3{-10.0f, 20.0f, 0.0f};
            endPose.armUpperR      = glm::vec3{84.0f, -18.0f, -4.0f};
            endPose.armLowerR      = glm::vec3{12.0f, 0.0f, 0.0f};
            endPose.armUpperL      = glm::vec3{8.0f, -10.0f, -10.0f};
            endPose.armLowerL      = glm::vec3{22.0f, 0.0f, 0.0f};
            endPose.armOffsetR     = glm::vec3{0.0f, 0.02f, -0.16f};
            endPose.weaponPitchDeg = -108.0f;
            endPose.weaponRollDeg  = 0.0f;
        } else {
            const f32 hBoost = isHeavy ? 1.20f : 1.0f;
            const SlashPattern pat = getSlashPattern(state.slashComboStep, hBoost);
            applySlashKey(endPose, pat.end);
        }
        target.torsoRotDeg    = glm::mix(endPose.torsoRotDeg, ready.torsoRotDeg, r);
        target.armUpperR      = glm::mix(endPose.armUpperR, ready.armUpperR, r);
        target.armLowerR      = glm::mix(endPose.armLowerR, ready.armLowerR, r);
        target.armUpperL      = glm::mix(endPose.armUpperL, ready.armUpperL, r);
        target.armLowerL      = glm::mix(endPose.armLowerL, ready.armLowerL, r);
        target.armOffsetR     = glm::mix(endPose.armOffsetR, ready.armOffsetR, r);
        target.weaponPitchDeg = glm::mix(endPose.weaponPitchDeg, ready.weaponPitchDeg, r);
        target.weaponRollDeg  = glm::mix(endPose.weaponRollDeg, ready.weaponRollDeg, r);
        target.blendWeight    = glm::mix(1.0f, ready.blendWeight, r);
        blendSpeed = 14.0f;
        break;
    }

    case CombatState::Block: {
        // FK-verified diagonal weapon & shield guard held cleanly out in front of the chest!
        target.torsoRotDeg    = glm::vec3{-7.0f, 12.0f, 0.0f};
        target.armUpperR      = glm::vec3{54.0f, 26.0f, -16.0f};
        target.armLowerR      = glm::vec3{44.0f, 10.0f, 22.0f};
        target.armUpperL      = glm::vec3{62.0f, -26.0f, 14.0f};
        target.armLowerL      = glm::vec3{46.0f, 0.0f, 0.0f};
        target.weaponPitchDeg = -55.0f;
        target.weaponRollDeg  = -58.0f;
        target.blendWeight    = 1.0f;
        blendSpeed = 18.0f;
        break;
    }

    case CombatState::ParrySuccess: {
        // Sharp outward deflection snap -> smooth settle into counter-ready stance
        const f32 p = smooth01(prog);
        const f32 kick = std::sin(std::min(1.0f, prog * 1.4f) * 3.14159265f);
        target.torsoRotDeg    = glm::mix(glm::vec3{-4.0f, -22.0f * kick, 0.0f}, ready.torsoRotDeg, p * 0.65f);
        target.armUpperR      = glm::mix(glm::vec3{76.0f, -26.0f * kick, 18.0f * kick}, ready.armUpperR, p * 0.65f);
        target.armLowerR      = glm::mix(glm::vec3{26.0f, 0.0f, 0.0f}, ready.armLowerR, p * 0.65f);
        target.armUpperL      = glm::mix(glm::vec3{42.0f, -14.0f, -12.0f}, ready.armUpperL, p * 0.65f);
        target.armLowerL      = glm::mix(glm::vec3{34.0f, 0.0f, 0.0f}, ready.armLowerL, p * 0.65f);
        target.weaponPitchDeg = -14.0f * kick;
        target.weaponRollDeg  = -22.0f * kick;
        target.blendWeight    = 1.0f;
        blendSpeed = 28.0f;
        break;
    }

    case CombatState::Clank: {
        // Crisp wall-bounce recoil (0.35s): jerks blade backward and settles smoothly
        const f32 k = std::sin(prog * 3.14159265f);
        const f32 r = smooth01(prog);
        target.torsoRotDeg    = glm::mix(glm::vec3{14.0f * k, -20.0f * k, 4.0f * k}, ready.torsoRotDeg, r * 0.55f);
        target.armUpperR      = glm::mix(glm::vec3{68.0f * k + 24.0f, -34.0f * k, 22.0f * k}, ready.armUpperR, r * 0.55f);
        target.armLowerR      = glm::mix(glm::vec3{46.0f * k + 18.0f, 0.0f, 0.0f}, ready.armLowerR, r * 0.55f);
        target.armUpperL      = ready.armUpperL + glm::vec3{18.0f * k, 12.0f * k, -10.0f * k};
        target.armLowerL      = ready.armLowerL;
        target.weaponPitchDeg = -28.0f * k;
        target.weaponRollDeg  = 34.0f * k;
        target.blendWeight    = 1.0f;
        blendSpeed = 26.0f;
        break;
    }

    case CombatState::Stagger: {
        // Heavy knockback reel (arms thrown wide, chest knocked back) -> smooth recovery
        const f32 k = std::sin(prog * 3.14159265f);
        target.torsoRotDeg    = glm::vec3{24.0f * k, -16.0f * k, 0.0f};
        target.armUpperR      = glm::vec3{52.0f * k + 14.0f, -30.0f * k, 26.0f * k};
        target.armLowerR      = glm::vec3{20.0f + 16.0f * k, 0.0f, 0.0f};
        target.armUpperL      = glm::vec3{44.0f * k + 14.0f, 28.0f * k, -26.0f * k};
        target.armLowerL      = glm::vec3{22.0f + 14.0f * k, 0.0f, 0.0f};
        target.weaponPitchDeg = -22.0f * k;
        target.weaponRollDeg  = -18.0f * k;
        target.blendWeight    = 1.0f;
        blendSpeed = 16.0f;
        break;
    }
    }

    const f32 alpha = 1.0f - std::exp(-blendSpeed * dt);
    pose.torsoRotDeg    += (target.torsoRotDeg - pose.torsoRotDeg) * alpha;
    pose.armUpperR      += (target.armUpperR - pose.armUpperR) * alpha;
    pose.armLowerR      += (target.armLowerR - pose.armLowerR) * alpha;
    pose.armUpperL      += (target.armUpperL - pose.armUpperL) * alpha;
    pose.armLowerL      += (target.armLowerL - pose.armLowerL) * alpha;
    pose.armOffsetR     += (target.armOffsetR - pose.armOffsetR) * alpha;
    pose.weaponPitchDeg += (target.weaponPitchDeg - pose.weaponPitchDeg) * alpha;
    pose.weaponRollDeg  += (target.weaponRollDeg - pose.weaponRollDeg) * alpha;
    pose.blendWeight    += (target.blendWeight - pose.blendWeight) * alpha;
}

// ===========================================================================
// 2. Cross-Era Weight-Tier Defense Resolver (100% Pure, Zero Side-Effects)
// ===========================================================================
DefenseOutcome resolveDefense(
    const IncomingAttack& attack,
    const DefenderGuardSnapshot& defender) noexcept {
    DefenseOutcome out{};
    out.result = DefenseResult::Hit;
    out.finalHpDamage = std::max(0.0f, attack.rawDamage);

    // Rule 0: Must actively block AND face the incoming strike!
    if (!defender.isBlocking || !attack.facingAttack || defender.weapon == nullptr) {
        return out;
    }

    const WeaponMeleeConfig& weapon = *defender.weapon;
    const bool hasActiveShield =
        (defender.shield != nullptr) &&
        !defender.shieldBroken &&
        (defender.shieldDurability > 0.0f);

    const int attackTierInt = static_cast<int>(attack.attackTier);
    const int weaponGuardTierInt = static_cast<int>(weapon.guardTier);
    const int shieldTierInt = hasActiveShield ? static_cast<int>(defender.shield->weightTier) : -1;
    const int effectiveGuardTierInt = hasActiveShield
        ? std::max(weaponGuardTierInt, shieldTierInt)
        : weaponGuardTierInt;

    // Weight-Tier difference: <= 0 defender outmatches/matches; +1 heavier attack; >= +2 overwhelming!
    const int tierDelta = attackTierInt - effectiveGuardTierInt;

    const f32 effectiveParryWindow = weapon.parryWindowSec +
        (hasActiveShield ? defender.shield->parryWindowBonusSec : 0.0f);
    const bool inParryWindow = (defender.blockElapsedSec >= 0.0f) &&
        (defender.blockElapsedSec <= effectiveParryWindow);

    const f32 staminaMult = hasActiveShield
        ? defender.shield->blockStaminaMult
        : weapon.blockStaminaMult;
    const f32 chipRatio = hasActiveShield
        ? defender.shield->chipDamageRatio
        : weapon.weaponChipRatio;

    // Helper: apply stamina + separate shield durability drain, upgrading to GuardBroken on collapse
    auto finalizeGuardImpact = [&](
        DefenseResult baseResult,
        f32 hpChipFrac,
        f32 stamScale,
        f32 durScale) noexcept -> DefenseOutcome {
        DefenseOutcome res{};
        res.result = baseResult;
        res.finalHpDamage = std::max(0.0f, attack.rawDamage * hpChipFrac);
        res.staminaCost = std::max(0.0f, attack.staminaDamage * staminaMult * stamScale);

        if (hasActiveShield) {
            res.shieldDurabilityDamage = std::max(0.0f, attack.rawDamage * durScale);
            if (defender.shieldDurability - res.shieldDurabilityDamage <= 0.0f) {
                res.shieldJustBroke = true;
                res.result = DefenseResult::GuardBroken;
                res.defenderStaggerSec = 0.72f;
                res.finalHpDamage = std::max(res.finalHpDamage, attack.rawDamage * 0.35f);
                return res;
            }
        }

        if (baseResult == DefenseResult::GuardBroken || defender.stamina < res.staminaCost) {
            res.result = DefenseResult::GuardBroken;
            res.defenderStaggerSec = 0.65f;
            res.finalHpDamage = std::max(res.finalHpDamage, attack.rawDamage * std::max(chipRatio, 0.30f));
        }
        return res;
    };

    // -----------------------------------------------------------------------
    // Class A: Explosion — NEVER parried; only Massive Tier 3 Shield mitigates to ChipHit
    // -----------------------------------------------------------------------
    if (attack.attackClass == AttackClass::Explosion) {
        if (hasActiveShield && defender.shield->weightTier >= WeightTier::Massive) {
            return finalizeGuardImpact(DefenseResult::ChipHit, 0.35f, 1.50f, 1.65f);
        }
        return out; // Full Hit
    }

    // -----------------------------------------------------------------------
    // Class B: Bullet (Industrial Era) — NEVER parried; ONLY Tier 3 Iron Shield blocks!
    // -----------------------------------------------------------------------
    if (attack.attackClass == AttackClass::Bullet) {
        if (hasActiveShield &&
            defender.shield->canBlockBullet &&
            defender.shield->weightTier >= WeightTier::Massive) {
            return finalizeGuardImpact(DefenseResult::Blocked, 0.0f, 1.35f, 1.30f);
        }
        return out; // Pierces bare weapons & wooden shields completely
    }

    // -----------------------------------------------------------------------
    // Class C: Projectile (Arrows / Crossbow Bolts) — Shield blocks or parries!
    // -----------------------------------------------------------------------
    if (attack.attackClass == AttackClass::Projectile) {
        if (!hasActiveShield || !defender.shield->canBlockProjectile) {
            return out; // Cannot block arrows without a shield
        }
        if (inParryWindow && tierDelta <= 1) {
            DefenseOutcome p{};
            p.result = DefenseResult::Parried;
            p.finalHpDamage = 0.0f;
            p.staminaCost = attack.staminaDamage * 0.15f;
            p.shieldDurabilityDamage = attack.rawDamage * 0.20f;
            return p;
        }
        if (tierDelta <= 1) {
            return finalizeGuardImpact(DefenseResult::Blocked, 0.0f, 0.75f, 0.85f);
        }
        return finalizeGuardImpact(DefenseResult::ChipHit, chipRatio, 1.15f, 1.25f);
    }

    // -----------------------------------------------------------------------
    // Class D: Melee (MeleeSlash / MeleeStab / HeavyCharged) — Pure Tier-Delta Table!
    // -----------------------------------------------------------------------
    const bool isHeavy = (attack.attackClass == AttackClass::HeavyCharged);

    // 1) Parry Window Evaluation
    if (inParryWindow) {
        // Without shield: can parry Light-Medium standard melee (attackTier <= Medium & tierDelta <= 0).
        // HeavyCharged with attackTier >= Heavy CANNOT be parried by a bare weapon!
        // With shield: expanded parry covers Slash/Stab up to tierDelta <= 1, and HeavyCharged up to tierDelta <= 0!
        const bool canParry = hasActiveShield
            ? (isHeavy ? (tierDelta <= 0) : (tierDelta <= 1))
            : (!isHeavy && attack.attackTier <= WeightTier::Medium && tierDelta <= 0);

        if (canParry) {
            DefenseOutcome p{};
            p.result = DefenseResult::Parried;
            p.finalHpDamage = 0.0f;
            p.staminaCost = 0.0f;
            p.shieldDurabilityDamage = hasActiveShield ? (attack.rawDamage * 0.15f) : 0.0f;
            p.attackerStaggerSec = isHeavy ? 0.85f : 0.65f;
            return p;
        }
    }

    // 2) Sustained Block Evaluation via Weight-Tier Delta Matrix
    // Shift effective tier delta by +1 on HeavyCharged (charging adds crushing guard-break weight),
    // and grant -1 stability advantage when holding an active Shield!
    const int effectiveDelta = tierDelta + (isHeavy ? 1 : 0) - (hasActiveShield ? 1 : 0);

    if (effectiveDelta <= 0) {
        // Clean full block (0 HP damage)
        return finalizeGuardImpact(
            DefenseResult::Blocked,
            0.0f,
            isHeavy ? 1.15f : 0.85f,
            isHeavy ? 1.00f : 0.65f);
    }
    if (effectiveDelta == 1) {
        // Overpowered slightly: Chip damage leaks through guard!
        return finalizeGuardImpact(
            DefenseResult::ChipHit,
            chipRatio * (isHeavy ? 1.25f : 1.0f),
            1.35f,
            1.25f);
    }
    // effectiveDelta >= 2: Overwhelming Weight Tier gap -> Instant Guard Break!
    return finalizeGuardImpact(
        DefenseResult::GuardBroken,
        std::max(chipRatio * 1.4f, 0.35f),
        1.65f,
        1.60f);
}

void applyDefenseOutcome(
    const DefenseOutcome& outcome,
    const WeaponMeleeConfig& defenderWeapon,
    CombatRuntimeState& defenderState,
    CombatRuntimeState* attackerState) noexcept {
    defenderState.stamina = std::max(0.0f, defenderState.stamina - outcome.staminaCost);
    if (outcome.staminaCost > 0.0f) {
        defenderState.staminaRegenDelaySec = kStaminaRegenDelayAfterUse;
    }

    if (outcome.shieldDurabilityDamage > 0.0f) {
        defenderState.shieldDurability = std::max(0.0f, defenderState.shieldDurability - outcome.shieldDurabilityDamage);
    }
    if (outcome.shieldJustBroke) {
        defenderState.shieldDurability = 0.0f;
        defenderState.shieldBrokenCooldownSec = kShieldBrokenCooldownSec;
    }

    if (outcome.result == DefenseResult::Parried) {
        transitionToState(defenderState, CombatState::ParrySuccess, defenderWeapon.parrySuccessSec);
        if (attackerState != nullptr && outcome.attackerStaggerSec > 0.0f) {
            attackerState->activeAttack = MeleeAttackKind::None;
            transitionToState(*attackerState, CombatState::Stagger, outcome.attackerStaggerSec);
        }
    } else if (outcome.result == DefenseResult::GuardBroken) {
        defenderState.activeAttack = MeleeAttackKind::None;
        transitionToState(defenderState, CombatState::Stagger, std::max(0.45f, outcome.defenderStaggerSec));
    }
}

} // namespace voxel
