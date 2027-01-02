#include "gfx/BbModel.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <variant>

namespace voxel {

namespace {

constexpr f32 kPxToMeters = 1.0f / 16.0f;

// ---------------------------------------------------------------------------
// Minimal self-contained JSON value & recursive-descent parser (no external deps)
// ---------------------------------------------------------------------------
struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::unordered_map<std::string, JsonValue>;

struct JsonValue {
    std::variant<std::nullptr_t, bool, f64, std::string, JsonArray, JsonObject> data{nullptr};

    [[nodiscard]] bool isNull() const noexcept { return std::holds_alternative<std::nullptr_t>(data); }
    [[nodiscard]] bool isBool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool isNumber() const noexcept { return std::holds_alternative<f64>(data); }
    [[nodiscard]] bool isString() const noexcept { return std::holds_alternative<std::string>(data); }
    [[nodiscard]] bool isArray() const noexcept { return std::holds_alternative<JsonArray>(data); }
    [[nodiscard]] bool isObject() const noexcept { return std::holds_alternative<JsonObject>(data); }

    [[nodiscard]] f32 asFloat(f32 fallback = 0.0f) const noexcept {
        if (const auto* n = std::get_if<f64>(&data)) {
            return static_cast<f32>(*n);
        }
        if (const auto* s = std::get_if<std::string>(&data)) {
            char* end = nullptr;
            const f64 v = std::strtod(s->c_str(), &end);
            if (end != s->c_str()) {
                return static_cast<f32>(v);
            }
        }
        return fallback;
    }

    [[nodiscard]] bool asBool(bool fallback = false) const noexcept {
        if (const auto* b = std::get_if<bool>(&data)) {
            return *b;
        }
        return fallback;
    }

    [[nodiscard]] std::string asString(std::string_view fallback = {}) const {
        if (const auto* s = std::get_if<std::string>(&data)) {
            return *s;
        }
        return std::string(fallback);
    }

    [[nodiscard]] const JsonValue* find(const std::string& key) const noexcept {
        const auto* obj = std::get_if<JsonObject>(&data);
        if (!obj) {
            return nullptr;
        }
        const auto it = obj->find(key);
        return it == obj->end() ? nullptr : &it->second;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view src) noexcept : src_(src) {}

    [[nodiscard]] JsonValue parse() {
        skipWs();
        return parseValue();
    }

private:
    void skipWs() noexcept {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    [[nodiscard]] char peek() const noexcept {
        return pos_ < src_.size() ? src_[pos_] : '\0';
    }

    [[nodiscard]] JsonValue parseValue() {
        skipWs();
        const char c = peek();
        if (c == '{') {
            return parseObject();
        }
        if (c == '[') {
            return parseArray();
        }
        if (c == '"') {
            JsonValue v;
            v.data = parseString();
            return v;
        }
        if (c == 't') {
            pos_ += 4U;
            JsonValue v;
            v.data = true;
            return v;
        }
        if (c == 'f') {
            pos_ += 5U;
            JsonValue v;
            v.data = false;
            return v;
        }
        if (c == 'n') {
            pos_ += 4U;
            return JsonValue{};
        }
        return parseNumber();
    }

    [[nodiscard]] std::string parseString() {
        if (peek() != '"') {
            throw std::runtime_error("BbModel JSON: expected '\"'");
        }
        ++pos_;
        std::string out;
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return out;
            }
            if (c == '\\' && pos_ < src_.size()) {
                const char esc = src_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u':
                    if (pos_ + 4U <= src_.size()) {
                        pos_ += 4U;
                    }
                    out.push_back('?');
                    break;
                default:
                    out.push_back(esc);
                    break;
                }
            } else {
                out.push_back(c);
            }
        }
        throw std::runtime_error("BbModel JSON: unterminated string");
    }

    [[nodiscard]] JsonValue parseNumber() {
        const std::size_t start = pos_;
        if (peek() == '-') {
            ++pos_;
        }
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                ++pos_;
            } else {
                break;
            }
        }
        const std::string token(src_.substr(start, pos_ - start));
        JsonValue v;
        v.data = std::strtod(token.c_str(), nullptr);
        return v;
    }

    [[nodiscard]] JsonValue parseArray() {
        ++pos_; // '['
        JsonArray arr;
        skipWs();
        if (peek() == ']') {
            ++pos_;
            JsonValue v;
            v.data = std::move(arr);
            return v;
        }
        while (pos_ < src_.size()) {
            arr.push_back(parseValue());
            skipWs();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                break;
            }
            throw std::runtime_error("BbModel JSON: malformed array");
        }
        JsonValue v;
        v.data = std::move(arr);
        return v;
    }

    [[nodiscard]] JsonValue parseObject() {
        ++pos_; // '{'
        JsonObject obj;
        skipWs();
        if (peek() == '}') {
            ++pos_;
            JsonValue v;
            v.data = std::move(obj);
            return v;
        }
        while (pos_ < src_.size()) {
            skipWs();
            std::string key = parseString();
            skipWs();
            if (peek() != ':') {
                throw std::runtime_error("BbModel JSON: expected ':'");
            }
            ++pos_;
            // Optimization: skip huge embedded base64 texture data strings quickly!
            if (key == "source") {
                skipWs();
                if (peek() == '"') {
                    ++pos_;
                    while (pos_ < src_.size()) {
                        const char ch = src_[pos_++];
                        if (ch == '\\' && pos_ < src_.size()) {
                            ++pos_;
                        } else if (ch == '"') {
                            break;
                        }
                    }
                    obj.emplace(std::move(key), JsonValue{});
                } else {
                    obj.emplace(std::move(key), parseValue());
                }
            } else {
                obj.emplace(std::move(key), parseValue());
            }
            skipWs();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                break;
            }
            throw std::runtime_error("BbModel JSON: malformed object");
        }
        JsonValue v;
        v.data = std::move(obj);
        return v;
    }

    std::string_view src_;
    std::size_t pos_ = 0U;
};

[[nodiscard]] glm::vec3 readVec3(const JsonValue* v, const glm::vec3& fallback = glm::vec3(0.0f)) noexcept {
    if (!v || !v->isArray()) {
        return fallback;
    }
    const auto& arr = std::get<JsonArray>(v->data);
    if (arr.size() < 3U) {
        return fallback;
    }
    return glm::vec3(arr[0].asFloat(fallback.x), arr[1].asFloat(fallback.y), arr[2].asFloat(fallback.z));
}

[[nodiscard]] glm::mat4 eulerZyxMat(const glm::vec3& deg) noexcept {
    glm::mat4 m{1.0f};
    if (std::abs(deg.z) > 1e-4f) {
        m = glm::rotate(m, glm::radians(deg.z), glm::vec3(0.0f, 0.0f, 1.0f));
    }
    if (std::abs(deg.y) > 1e-4f) {
        m = glm::rotate(m, glm::radians(deg.y), glm::vec3(0.0f, 1.0f, 0.0f));
    }
    if (std::abs(deg.x) > 1e-4f) {
        m = glm::rotate(m, glm::radians(deg.x), glm::vec3(1.0f, 0.0f, 0.0f));
    }
    return m;
}

struct ParsedCube {
    glm::vec3 from{0.0f};
    glm::vec3 to{0.0f};
    glm::vec3 origin{0.0f};
    glm::vec3 rotationDeg{0.0f};
    f32 inflate = 0.0f;
    struct FaceUv {
        bool present = false;
        f32 u0 = 0.0f;
        f32 v0 = 0.0f;
        f32 u1 = 0.0f;
        f32 v1 = 0.0f;
        i32 rotation = 0;
    };
    FaceUv north{};
    FaceUv east{};
    FaceUv south{};
    FaceUv west{};
    FaceUv up{};
    FaceUv down{};
};

void appendCubeToBone(
    BbBone& bone,
    const ParsedCube& cube,
    f32 texW,
    f32 texH) {
    const glm::vec3 f = (cube.from - glm::vec3(cube.inflate)) * kPxToMeters;
    const glm::vec3 t = (cube.to + glm::vec3(cube.inflate)) * kPxToMeters;
    const glm::vec3 cubeOrigin = cube.origin * kPxToMeters;
    const bool hasCubeRot = glm::dot(cube.rotationDeg, cube.rotationDeg) > 1e-4f;
    const glm::mat4 cubeRotMat = hasCubeRot ? eulerZyxMat(cube.rotationDeg) : glm::mat4(1.0f);
    const glm::mat3 cubeNrmMat = hasCubeRot ? glm::mat3(cubeRotMat) : glm::mat3(1.0f);

    auto toBoneLocal = [&](const glm::vec3& modelPos) -> glm::vec3 {
        glm::vec3 p = modelPos;
        if (hasCubeRot) {
            p = cubeOrigin + glm::vec3(cubeRotMat * glm::vec4(p - cubeOrigin, 1.0f));
        }
        return p - bone.pivot;
    };

    auto addFace = [&](const ParsedCube::FaceUv& face,
                       const glm::vec3& pTL,
                       const glm::vec3& pTR,
                       const glm::vec3& pBR,
                       const glm::vec3& pBL,
                       const glm::vec3& nrm) {
        if (!face.present) {
            return;
        }
        const f32 u0 = face.u0 / texW;
        const f32 v0 = face.v0 / texH;
        const f32 u1 = face.u1 / texW;
        const f32 v1 = face.v1 / texH;

        glm::vec2 uvs[4] = {
            {u0, v0}, // TL
            {u1, v0}, // TR
            {u1, v1}, // BR
            {u0, v1}, // BL
        };
        const i32 rotSteps = ((face.rotation / 90) % 4 + 4) % 4;
        glm::vec2 rotUvs[4];
        for (i32 i = 0; i < 4; ++i) {
            rotUvs[i] = uvs[(i + rotSteps) % 4];
        }

        const glm::vec3 n = glm::normalize(cubeNrmMat * nrm);
        const u32 base = static_cast<u32>(bone.vertices.size());
        bone.vertices.push_back(BbVertex{toBoneLocal(pTL), n, rotUvs[0]});
        bone.vertices.push_back(BbVertex{toBoneLocal(pTR), n, rotUvs[1]});
        bone.vertices.push_back(BbVertex{toBoneLocal(pBR), n, rotUvs[2]});
        bone.vertices.push_back(BbVertex{toBoneLocal(pBL), n, rotUvs[3]});

        // CCW winding: (TL, BL, BR) and (TL, BR, TR)
        bone.indices.push_back(base + 0U);
        bone.indices.push_back(base + 3U);
        bone.indices.push_back(base + 2U);
        bone.indices.push_back(base + 0U);
        bone.indices.push_back(base + 2U);
        bone.indices.push_back(base + 1U);
    };

    const f32 x0 = f.x, y0 = f.y, z0 = f.z;
    const f32 x1 = t.x, y1 = t.y, z1 = t.z;

    // North (-Z)
    addFace(cube.north, {x1, y1, z0}, {x0, y1, z0}, {x0, y0, z0}, {x1, y0, z0}, {0.0f, 0.0f, -1.0f});
    // South (+Z)
    addFace(cube.south, {x0, y1, z1}, {x1, y1, z1}, {x1, y0, z1}, {x0, y0, z1}, {0.0f, 0.0f, 1.0f});
    // East (+X)
    addFace(cube.east, {x1, y1, z1}, {x1, y1, z0}, {x1, y0, z0}, {x1, y0, z1}, {1.0f, 0.0f, 0.0f});
    // West (-X)
    addFace(cube.west, {x0, y1, z0}, {x0, y1, z1}, {x0, y0, z1}, {x0, y0, z0}, {-1.0f, 0.0f, 0.0f});
    // Up (+Y)
    addFace(cube.up, {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}, {0.0f, 1.0f, 0.0f});
    // Down (-Y)
    addFace(cube.down, {x0, y0, z1}, {x1, y0, z1}, {x1, y0, z0}, {x0, y0, z0}, {0.0f, -1.0f, 0.0f});
}

[[nodiscard]] glm::vec3 sampleTrack(
    const std::vector<BbKeyframe>& kfs,
    f32 timeSec,
    f32 clipLength,
    bool loop) noexcept {
    if (kfs.empty()) {
        return glm::vec3(0.0f);
    }
    if (kfs.size() == 1U) {
        return kfs[0].value;
    }

    f32 t = timeSec;
    if (clipLength > 1e-4f) {
        if (loop) {
            t = std::fmod(t, clipLength);
            if (t < 0.0f) {
                t += clipLength;
            }
        } else {
            t = std::clamp(t, 0.0f, clipLength);
        }
    }

    if (t <= kfs.front().time) {
        return kfs.front().value;
    }
    if (t >= kfs.back().time) {
        return kfs.back().value;
    }

    std::size_t idx = 0U;
    while (idx + 1U < kfs.size() && kfs[idx + 1U].time < t) {
        ++idx;
    }
    const BbKeyframe& k1 = kfs[idx];
    const BbKeyframe& k2 = kfs[idx + 1U];
    const f32 span = std::max(1e-5f, k2.time - k1.time);
    const f32 u = std::clamp((t - k1.time) / span, 0.0f, 1.0f);

    if (k1.catmullRom || k2.catmullRom) {
        const std::size_t i0 = (idx > 0U) ? (idx - 1U) : (loop ? (kfs.size() - 2U) : 0U);
        const std::size_t i3 = (idx + 2U < kfs.size()) ? (idx + 2U) : (loop ? 1U : (kfs.size() - 1U));
        const glm::vec3 p0 = kfs[std::min(i0, kfs.size() - 1U)].value;
        const glm::vec3 p1 = k1.value;
        const glm::vec3 p2 = k2.value;
        const glm::vec3 p3 = kfs[std::min(i3, kfs.size() - 1U)].value;
        const f32 u2 = u * u;
        const f32 u3 = u2 * u;
        return 0.5f * ((2.0f * p1) +
                       (-p0 + p2) * u +
                       (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u2 +
                       (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * u3);
    }

    return glm::mix(k1.value, k2.value, u);
}

void accumulateClip(
    const BbAnimationClip* clip,
    f32 timeSec,
    f32 weight,
    std::vector<glm::vec3>& accumRotDeg,
    std::vector<glm::vec3>& accumPosPx) noexcept {
    if (!clip || weight <= 1e-4f) {
        return;
    }
    for (const BbBoneTrack& tr : clip->tracks) {
        if (tr.boneIndex < 0 || static_cast<std::size_t>(tr.boneIndex) >= accumRotDeg.size()) {
            continue;
        }
        const std::size_t bi = static_cast<std::size_t>(tr.boneIndex);
        if (!tr.rotationDeg.empty()) {
            accumRotDeg[bi] += sampleTrack(tr.rotationDeg, timeSec, clip->length, clip->loop) * weight;
        }
        if (!tr.positionPx.empty()) {
            accumPosPx[bi] += sampleTrack(tr.positionPx, timeSec, clip->length, clip->loop) * weight;
        }
    }
}

} // namespace

i32 BbModelData::findBone(std::string_view name) const noexcept {
    for (std::size_t i = 0; i < bones.size(); ++i) {
        if (bones[i].name == name) {
            return static_cast<i32>(i);
        }
    }
    return -1;
}

const BbAnimationClip* BbModelData::findAnimation(std::string_view name) const noexcept {
    for (const BbAnimationClip& clip : animations) {
        if (clip.name == name) {
            return &clip;
        }
    }
    return nullptr;
}

BbModelData loadBbModel(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to open .bbmodel: " + path.string());
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    const std::string content = ss.str();

    JsonParser parser(content);
    const JsonValue root = parser.parse();

    f32 texW = 64.0f;
    f32 texH = 64.0f;
    if (const JsonValue* res = root.find("resolution")) {
        if (const JsonValue* w = res->find("width")) {
            texW = std::max(1.0f, w->asFloat(64.0f));
        }
        if (const JsonValue* h = res->find("height")) {
            texH = std::max(1.0f, h->asFloat(64.0f));
        }
    }

    // 1. Parse all cube elements keyed by uuid
    std::unordered_map<std::string, ParsedCube> cubesByUuid;
    if (const JsonValue* elems = root.find("elements"); elems && elems->isArray()) {
        for (const JsonValue& el : std::get<JsonArray>(elems->data)) {
            const JsonValue* uuidV = el.find("uuid");
            if (!uuidV || !uuidV->isString()) {
                continue;
            }
            ParsedCube cube{};
            cube.from = readVec3(el.find("from"));
            cube.to = readVec3(el.find("to"));
            cube.origin = readVec3(el.find("origin"));
            cube.rotationDeg = readVec3(el.find("rotation"));
            if (const JsonValue* inf = el.find("inflate")) {
                cube.inflate = inf->asFloat(0.0f);
            }
            if (const JsonValue* faces = el.find("faces"); faces && faces->isObject()) {
                auto parseFace = [&](const char* key, ParsedCube::FaceUv& dst) {
                    const JsonValue* fv = faces->find(key);
                    if (!fv || !fv->isObject()) {
                        return;
                    }
                    const JsonValue* uv = fv->find("uv");
                    if (!uv || !uv->isArray()) {
                        return;
                    }
                    const auto& arr = std::get<JsonArray>(uv->data);
                    if (arr.size() < 4U) {
                        return;
                    }
                    dst.present = true;
                    dst.u0 = arr[0].asFloat(0.0f);
                    dst.v0 = arr[1].asFloat(0.0f);
                    dst.u1 = arr[2].asFloat(0.0f);
                    dst.v1 = arr[3].asFloat(0.0f);
                    if (const JsonValue* rot = fv->find("rotation")) {
                        dst.rotation = static_cast<i32>(std::lround(rot->asFloat(0.0f)));
                    }
                };
                parseFace("north", cube.north);
                parseFace("east", cube.east);
                parseFace("south", cube.south);
                parseFace("west", cube.west);
                parseFace("up", cube.up);
                parseFace("down", cube.down);
            }
            cubesByUuid.emplace(uuidV->asString(), cube);
        }
    }

    // 2. Parse top-level groups table (Blockbench 5.x stores group metadata here)
    struct GroupMeta {
        std::string name;
        glm::vec3 origin{0.0f};
        glm::vec3 rotationDeg{0.0f};
    };
    std::unordered_map<std::string, GroupMeta> groupsByUuid;
    if (const JsonValue* grps = root.find("groups"); grps && grps->isArray()) {
        for (const JsonValue& g : std::get<JsonArray>(grps->data)) {
            const JsonValue* uuidV = g.find("uuid");
            if (!uuidV || !uuidV->isString()) {
                continue;
            }
            GroupMeta meta{};
            if (const JsonValue* nv = g.find("name")) {
                meta.name = nv->asString();
            }
            meta.origin = readVec3(g.find("origin"));
            meta.rotationDeg = readVec3(g.find("rotation"));
            groupsByUuid.emplace(uuidV->asString(), std::move(meta));
        }
    }

    // 3. Walk outliner recursively to build topologically ordered BbBone list
    BbModelData model{};
    std::unordered_map<std::string, i32> boneIndexByUuid;
    std::unordered_map<std::string, i32> boneIndexByName;

    auto walkOutliner = [&](auto& self, const JsonValue& node, i32 parentIdx) -> void {
        if (node.isString()) {
            // Cube directly attached to parent bone
            if (parentIdx >= 0) {
                const auto it = cubesByUuid.find(node.asString());
                if (it != cubesByUuid.end()) {
                    appendCubeToBone(model.bones[static_cast<std::size_t>(parentIdx)], it->second, texW, texH);
                }
            }
            return;
        }
        if (!node.isObject()) {
            return;
        }

        BbBone bone{};
        bone.parentIndex = parentIdx;
        if (const JsonValue* uv = node.find("uuid")) {
            bone.uuid = uv->asString();
        }
        if (const auto it = groupsByUuid.find(bone.uuid); it != groupsByUuid.end()) {
            bone.name = it->second.name;
            bone.pivot = it->second.origin * kPxToMeters;
            bone.bindRotDeg = it->second.rotationDeg;
        } else {
            if (const JsonValue* nv = node.find("name")) {
                bone.name = nv->asString();
            }
            bone.pivot = readVec3(node.find("origin")) * kPxToMeters;
            bone.bindRotDeg = readVec3(node.find("rotation"));
        }

        const i32 myIndex = static_cast<i32>(model.bones.size());
        if (!bone.uuid.empty()) {
            boneIndexByUuid.emplace(bone.uuid, myIndex);
        }
        if (!bone.name.empty()) {
            boneIndexByName.emplace(bone.name, myIndex);
        }
        model.bones.push_back(std::move(bone));

        if (const JsonValue* children = node.find("children"); children && children->isArray()) {
            for (const JsonValue& child : std::get<JsonArray>(children->data)) {
                self(self, child, myIndex);
            }
        }
    };

    if (const JsonValue* outliner = root.find("outliner"); outliner && outliner->isArray()) {
        for (const JsonValue& entry : std::get<JsonArray>(outliner->data)) {
            walkOutliner(walkOutliner, entry, -1);
        }
    }

    // 4. Parse animations & keyframes
    if (const JsonValue* anims = root.find("animations"); anims && anims->isArray()) {
        for (const JsonValue& a : std::get<JsonArray>(anims->data)) {
            BbAnimationClip clip{};
            if (const JsonValue* nv = a.find("name")) {
                clip.name = nv->asString();
            }
            if (const JsonValue* lv = a.find("length")) {
                clip.length = std::max(0.01f, lv->asFloat(1.0f));
            }
            if (const JsonValue* loopV = a.find("loop")) {
                if (loopV->isString()) {
                    clip.loop = (loopV->asString() == "loop");
                } else {
                    clip.loop = loopV->asBool(true);
                }
            }

            if (const JsonValue* animators = a.find("animators"); animators && animators->isObject()) {
                for (const auto& [boneUuid, animObj] : std::get<JsonObject>(animators->data)) {
                    i32 boneIdx = -1;
                    if (const auto it = boneIndexByUuid.find(boneUuid); it != boneIndexByUuid.end()) {
                        boneIdx = it->second;
                    } else if (const JsonValue* bn = animObj.find("name")) {
                        if (const auto it2 = boneIndexByName.find(bn->asString()); it2 != boneIndexByName.end()) {
                            boneIdx = it2->second;
                        }
                    }
                    if (boneIdx < 0) {
                        continue;
                    }

                    const JsonValue* kfsV = animObj.find("keyframes");
                    if (!kfsV || !kfsV->isArray()) {
                        continue;
                    }
                    BbBoneTrack track{};
                    track.boneIndex = boneIdx;
                    for (const JsonValue& kf : std::get<JsonArray>(kfsV->data)) {
                        const JsonValue* chV = kf.find("channel");
                        const JsonValue* tV = kf.find("time");
                        const JsonValue* dpV = kf.find("data_points");
                        if (!chV || !tV || !dpV || !dpV->isArray()) {
                            continue;
                        }
                        const auto& dps = std::get<JsonArray>(dpV->data);
                        if (dps.empty() || !dps[0].isObject()) {
                            continue;
                        }
                        const JsonValue& pt = dps[0];
                        BbKeyframe key{};
                        key.time = tV->asFloat(0.0f);
                        key.value = glm::vec3(
                            pt.find("x") ? pt.find("x")->asFloat(0.0f) : 0.0f,
                            pt.find("y") ? pt.find("y")->asFloat(0.0f) : 0.0f,
                            pt.find("z") ? pt.find("z")->asFloat(0.0f) : 0.0f);
                        if (const JsonValue* interp = kf.find("interpolation")) {
                            key.catmullRom = (interp->asString() == "catmullrom");
                        }

                        const std::string channel = chV->asString();
                        if (channel == "rotation") {
                            track.rotationDeg.push_back(key);
                        } else if (channel == "position") {
                            track.positionPx.push_back(key);
                        }
                    }
                    auto byTime = [](const BbKeyframe& lhs, const BbKeyframe& rhs) {
                        return lhs.time < rhs.time;
                    };
                    std::sort(track.rotationDeg.begin(), track.rotationDeg.end(), byTime);
                    std::sort(track.positionPx.begin(), track.positionPx.end(), byTime);
                    if (!track.rotationDeg.empty() || !track.positionPx.empty()) {
                        clip.tracks.push_back(std::move(track));
                    }
                }
            }
            model.animations.push_back(std::move(clip));
        }
    }

    return model;
}

void evaluateBbPose(
    const BbModelData& model,
    const BbPoseInput& input,
    std::vector<glm::mat4>& outWorldMatrices) {
    const std::size_t n = model.bones.size();
    outWorldMatrices.resize(n, input.rootTransform);
    if (n == 0U) {
        return;
    }

    std::vector<glm::vec3> rotDeg(n, glm::vec3(0.0f));
    std::vector<glm::vec3> posPx(n, glm::vec3(0.0f));
    std::vector<glm::vec3> extraPosMeters(n, glm::vec3(0.0f));

    const BbAnimationClip* idleClip = model.findAnimation("idle");
    const BbAnimationClip* walkClip = model.findAnimation("walk");
    const BbAnimationClip* runClip = model.findAnimation("run");
    const BbAnimationClip* sneakIdleClip = model.findAnimation("sneak_idle");
    const BbAnimationClip* sneakWalkClip = model.findAnimation("sneak_walk");
    const BbAnimationClip* crouchIdleClip = model.findAnimation("crouch_idle");
    const BbAnimationClip* crouchWalkClip = model.findAnimation("crouch_walk");
    const BbAnimationClip* proneIdleClip = model.findAnimation("prone_idle");
    const BbAnimationClip* proneCrawlClip = model.findAnimation("prone_crawl");
    const BbAnimationClip* swimTreadClip = model.findAnimation("swim_tread");
    const BbAnimationClip* swimSurfaceClip = model.findAnimation("swim_surface");
    const BbAnimationClip* swimDiveIdleClip = model.findAnimation("swim_dive_idle");
    const BbAnimationClip* swimDiveClip = model.findAnimation("swim_dive");
    const BbAnimationClip* climbMantleClip = model.findAnimation("climb_mantle");
    const BbAnimationClip* swingClip = model.findAnimation("swing");
    const BbAnimationClip* axeAttackClip = model.findAnimation("axe_attack");
    const BbAnimationClip* axeChopClip = model.findAnimation("axe_chop");
    const BbAnimationClip* pickaxeMineClip = model.findAnimation("pickaxe_mine");
    const BbAnimationClip* shovelDigClip = model.findAnimation("shovel_dig");
    const BbAnimationClip* hoeTillClip = model.findAnimation("hoe_till");
    const BbAnimationClip* knifeCutClip = model.findAnimation("knife_cut");

    const f32 speed = std::clamp(input.locomotionSpeed01, 0.0f, 1.0f);
    const f32 climbW = (climbMantleClip != nullptr) ? std::clamp(input.climbBlend, 0.0f, 1.0f) : 0.0f;
    const f32 nonClimbScale = 1.0f - climbW;
    const f32 swimW = std::clamp(input.swimBlend, 0.0f, 1.0f) * nonClimbScale;
    const f32 diveFrac = std::clamp(input.diveBlend, 0.0f, 1.0f);
    const f32 landScale = std::max(0.0f, nonClimbScale - swimW);

    const f32 sneakW = std::clamp(input.sneakBlend, 0.0f, 1.0f);
    const f32 crouchW = std::clamp(input.crouchBlend, 0.0f, 1.0f);
    const f32 proneW = std::clamp(input.proneBlend, 0.0f, 1.0f);
    const f32 nonStandSum = sneakW + crouchW + proneW;
    const f32 normScale = (nonStandSum > 1.0f) ? (1.0f / nonStandSum) : 1.0f;
    const f32 wSneak = sneakW * normScale * landScale;
    const f32 wCrouch = crouchW * normScale * landScale;
    const f32 wProne = proneW * normScale * landScale;
    const f32 wStand = std::max(0.0f, 1.0f - (sneakW + crouchW + proneW) * normScale) * landScale;
    const f32 wSurfaceSwim = swimW * (1.0f - diveFrac);
    const f32 wDiveSwim = swimW * diveFrac;

    if (input.isFlying) {
        // Gentle hover pose in fly mode
        accumulateClip(idleClip, input.animTimeSec, 1.0f, rotDeg, posPx);
        const i32 torsoIdx = model.findBone("torso");
        if (torsoIdx >= 0) {
            rotDeg[static_cast<std::size_t>(torsoIdx)].x -= 10.0f * speed;
        }
        const i32 lr = model.findBone("leg_upper_r");
        const i32 ll = model.findBone("leg_upper_l");
        const i32 kr = model.findBone("leg_lower_r");
        const i32 kl = model.findBone("leg_lower_l");
        if (lr >= 0) rotDeg[static_cast<std::size_t>(lr)].x -= 14.0f * speed + 4.0f;
        if (ll >= 0) rotDeg[static_cast<std::size_t>(ll)].x -= 20.0f * speed + 6.0f;
        if (kr >= 0) rotDeg[static_cast<std::size_t>(kr)].x -= 16.0f + 12.0f * speed;
        if (kl >= 0) rotDeg[static_cast<std::size_t>(kl)].x -= 22.0f + 14.0f * speed;
    } else {
        const f32 idleW = 1.0f - speed;
        if (wStand > 1e-4f) {
            const BbAnimationClip* moveClip = (input.isRunning && runClip) ? runClip : walkClip;
            accumulateClip(idleClip, input.animTimeSec, wStand * idleW, rotDeg, posPx);
            accumulateClip(moveClip, input.animTimeSec, wStand * speed, rotDeg, posPx);
        }
        if (wSneak > 1e-4f) {
            accumulateClip(sneakIdleClip ? sneakIdleClip : idleClip, input.animTimeSec, wSneak * idleW, rotDeg, posPx);
            accumulateClip(sneakWalkClip ? sneakWalkClip : walkClip, input.animTimeSec, wSneak * speed, rotDeg, posPx);
        }
        if (wCrouch > 1e-4f) {
            accumulateClip(crouchIdleClip ? crouchIdleClip : idleClip, input.animTimeSec, wCrouch * idleW, rotDeg, posPx);
            accumulateClip(crouchWalkClip ? crouchWalkClip : walkClip, input.animTimeSec, wCrouch * speed, rotDeg, posPx);
        }
        if (wProne > 1e-4f) {
            accumulateClip(proneIdleClip ? proneIdleClip : idleClip, input.animTimeSec, wProne * idleW, rotDeg, posPx);
            accumulateClip(proneCrawlClip ? proneCrawlClip : walkClip, input.animTimeSec, wProne * speed, rotDeg, posPx);
        }
        if (wSurfaceSwim > 1e-4f) {
            accumulateClip(swimTreadClip ? swimTreadClip : idleClip, input.animTimeSec, wSurfaceSwim * idleW, rotDeg, posPx);
            accumulateClip(swimSurfaceClip ? swimSurfaceClip : walkClip, input.animTimeSec, wSurfaceSwim * speed, rotDeg, posPx);
        }
        if (wDiveSwim > 1e-4f) {
            accumulateClip(swimDiveIdleClip ? swimDiveIdleClip : idleClip, input.animTimeSec, wDiveSwim * idleW, rotDeg, posPx);
            accumulateClip(swimDiveClip ? swimDiveClip : walkClip, input.animTimeSec, wDiveSwim * speed, rotDeg, posPx);
        }
        if (swimW > 1e-3f && std::abs(input.swimPitchDeg) > 1e-3f) {
            if (const i32 pelvIdx = model.findBone("pelvis"); pelvIdx >= 0) {
                rotDeg[static_cast<std::size_t>(pelvIdx)].x += input.swimPitchDeg * swimW * (0.25f + 0.75f * diveFrac);
            }
        }
        if (climbW > 1e-4f && climbMantleClip) {
            const f32 climbT = std::clamp(input.climbProgress01, 0.0f, 1.0f) * climbMantleClip->length;
            accumulateClip(climbMantleClip, climbT, climbW, rotDeg, posPx);
        }
    }

    // Active upper-body action clip (Generic Swing, Normal Axe Attack, or Two-Handed Tool Actions!)
    if (input.swingProgress01 > 0.0f) {
        const PlayerActionAnim kind = (input.actionAnim == PlayerActionAnim::None)
            ? PlayerActionAnim::GenericSwing
            : input.actionAnim;
        const BbAnimationClip* activeClip = swingClip;
        if (kind == PlayerActionAnim::AxeChop && axeChopClip) {
            activeClip = axeChopClip;
        } else if (kind == PlayerActionAnim::AxeAttack && axeAttackClip) {
            activeClip = axeAttackClip;
        } else if (kind == PlayerActionAnim::PickaxeMine && pickaxeMineClip) {
            activeClip = pickaxeMineClip;
        } else if (kind == PlayerActionAnim::ShovelDig && shovelDigClip) {
            activeClip = shovelDigClip;
        } else if (kind == PlayerActionAnim::HoeTill && hoeTillClip) {
            activeClip = hoeTillClip;
        } else if (kind == PlayerActionAnim::KnifeCut && knifeCutClip) {
            activeClip = knifeCutClip;
        }
        if (activeClip) {
            const f32 p = std::clamp(input.swingProgress01, 0.0f, 1.0f);
            const f32 clipTime = p * activeClip->length;

            auto smooth01 = [](f32 x) noexcept -> f32 {
                const f32 t = std::clamp(x, 0.0f, 1.0f);
                return t * t * (3.0f - 2.0f * t);
            };
            const f32 envIn = smooth01(p / 0.14f);
            const f32 envOut = 1.0f - smooth01((p - 0.78f) / 0.22f);
            const f32 env = (kind == PlayerActionAnim::GenericSwing)
                ? std::sin(p * 3.14159265f)
                : (envIn * envOut);

            auto dampenBone = [&](std::string_view name, f32 factor) noexcept {
                const i32 idx = model.findBone(name);
                if (idx >= 0) {
                    rotDeg[static_cast<std::size_t>(idx)] *= (1.0f - factor * env);
                }
            };

            // Preserve pelvis/torso posture when crouching or prone so tool swings never pop the body upright!
            const f32 uprightFactor = 1.0f - std::max(wProne, wCrouch * 0.75f);
            const bool twoHandedAction =
                (kind == PlayerActionAnim::AxeChop ||
                 kind == PlayerActionAnim::PickaxeMine ||
                 kind == PlayerActionAnim::ShovelDig ||
                 kind == PlayerActionAnim::HoeTill ||
                 kind == PlayerActionAnim::KnifeCut);
            dampenBone("arm_upper_r", 0.92f * (1.0f - 0.45f * wProne));
            dampenBone("arm_lower_r", 0.92f * (1.0f - 0.35f * wProne));
            if (twoHandedAction || kind == PlayerActionAnim::AxeAttack) {
                dampenBone("torso", 0.85f * uprightFactor);
                dampenBone("arm_upper_l", (twoHandedAction ? 0.95f : 0.78f) * (1.0f - 0.50f * wProne));
                dampenBone("arm_lower_l", (twoHandedAction ? 0.95f : 0.78f) * (1.0f - 0.40f * wProne));
            }
            if (twoHandedAction) {
                dampenBone("pelvis", 0.60f * uprightFactor);
            }
            accumulateClip(activeClip, clipTime, (wProne > 0.5f) ? 0.65f : 1.0f, rotDeg, posPx);
        }
    }

    // Dampen base locomotion/idle swing on upper-body bones when continuous procedural combat pose is active
    if (input.upperBodyDampen01 > 1e-3f) {
        const f32 d = std::clamp(input.upperBodyDampen01, 0.0f, 1.0f);
        const f32 uprightKeep = 1.0f - std::max(wProne, wCrouch * 0.70f);
        auto damp = [&](std::string_view name, f32 scale) noexcept {
            const i32 idx = model.findBone(name);
            if (idx >= 0) {
                rotDeg[static_cast<std::size_t>(idx)] *= (1.0f - d * scale);
            }
        };
        damp("torso", 0.85f * uprightKeep);
        damp("arm_upper_r", 0.96f);
        damp("arm_lower_r", 0.96f);
        damp("arm_upper_l", 0.90f);
        damp("arm_lower_l", 0.90f);
    }

    // Stabilize right arm alone (e.g. steady torch carry) while keeping legs, torso & left arm animating naturally
    if (input.rightArmDampen01 > 1e-3f && input.swingProgress01 <= 0.0f) {
        const f32 rd = std::clamp(input.rightArmDampen01, 0.0f, 1.0f);
        const i32 armUpR = model.findBone("arm_upper_r");
        const i32 armLowR = model.findBone("arm_lower_r");
        const i32 torsoIdx = model.findBone("torso");
        const i32 pelvisIdx = model.findBone("pelvis");
        if (armUpR >= 0) {
            const std::size_t bi = static_cast<std::size_t>(armUpR);
            rotDeg[bi] *= (1.0f - rd);
            posPx[bi] *= (1.0f - rd);
            // Counter-compensate torso & pelvis walk/run twist so a carried torch stays rock-steady
            glm::vec3 parentRot{0.0f};
            if (torsoIdx >= 0) parentRot += rotDeg[static_cast<std::size_t>(torsoIdx)];
            if (pelvisIdx >= 0) parentRot += rotDeg[static_cast<std::size_t>(pelvisIdx)];
            rotDeg[bi].x -= parentRot.x * (0.85f * rd);
            rotDeg[bi].y -= parentRot.y * rd;
            rotDeg[bi].z -= parentRot.z * rd;
        }
        if (armLowR >= 0) {
            const std::size_t bi = static_cast<std::size_t>(armLowR);
            rotDeg[bi] *= (1.0f - rd);
            posPx[bi] *= (1.0f - rd);
        }
    }

    // Procedural overrides (e.g. head look pitch/yaw, True-FPS arm positioning, continuous combat pose)
    for (const BbPoseOverride& ov : input.overrides) {
        const i32 bi = model.findBone(ov.boneName);
        if (bi >= 0) {
            rotDeg[static_cast<std::size_t>(bi)] += ov.addRotDeg;
            extraPosMeters[static_cast<std::size_t>(bi)] += ov.addPosMeters;
        }
    }

    // Hierarchical forward kinematics (topological order guarantees parent is evaluated first)
    for (std::size_t i = 0; i < n; ++i) {
        const BbBone& bone = model.bones[i];
        const glm::vec3 parentPivot = (bone.parentIndex >= 0)
            ? model.bones[static_cast<std::size_t>(bone.parentIndex)].pivot
            : glm::vec3(0.0f);
        const glm::vec3 offset = (bone.pivot - parentPivot) + posPx[i] * kPxToMeters + extraPosMeters[i];
        const glm::mat4 local =
            glm::translate(glm::mat4(1.0f), offset) *
            eulerZyxMat(bone.bindRotDeg + rotDeg[i]);
        const glm::mat4& parentMat = (bone.parentIndex >= 0)
            ? outWorldMatrices[static_cast<std::size_t>(bone.parentIndex)]
            : input.rootTransform;
        outWorldMatrices[i] = parentMat * local;
    }
}

} // namespace voxel
