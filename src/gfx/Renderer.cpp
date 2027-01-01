#include "gfx/Renderer.hpp"

#include "gfx/Shader.hpp"
#include "gfx/TextureLoader.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace voxel {

namespace {

struct CpuBranchVertex {
    glm::vec3 pos;
    glm::vec3 normal;
};

struct CpuFoliageVertex {
    glm::vec3 pos;
    glm::vec2 uv;
    glm::vec3 normal;
};

struct CpuPropVertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
};

struct PropCpuMesh {
    std::vector<CpuPropVertex> vertices;
    std::vector<u32> indices;
};

/// Minimal zero-dependency Wavefront .OBJ loader for Blockbench exported 3D props.
[[nodiscard]] PropCpuMesh loadObjPropMesh(const std::filesystem::path& objPath) {
    PropCpuMesh out{};
    std::ifstream in(objPath);
    if (!in.is_open()) {
        return out;
    }

    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> texCoords;
    std::vector<glm::vec3> normals;
    std::string line;

    while (std::getline(in, line)) {
        if (line.size() < 2U || line[0] == '#') {
            continue;
        }
        std::istringstream ss(line);
        std::string tag;
        ss >> tag;
        if (tag == "v") {
            glm::vec3 p{0.0f};
            ss >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (tag == "vt") {
            glm::vec2 uv{0.0f};
            ss >> uv.x >> uv.y;
            // Flip V to match top-down SDL_LoadPNG texture orientation
            texCoords.push_back(glm::vec2{uv.x, 1.0f - uv.y});
        } else if (tag == "vn") {
            glm::vec3 n{0.0f, 1.0f, 0.0f};
            ss >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (tag == "f") {
            std::vector<u32> faceVerts;
            std::string tok;
            while (ss >> tok) {
                int vi = 0;
                int vti = 0;
                int vni = 0;
                const std::size_t s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vi = std::stoi(tok);
                } else {
                    vi = std::stoi(tok.substr(0, s1));
                    const std::size_t s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        if (s1 + 1 < tok.size()) {
                            vti = std::stoi(tok.substr(s1 + 1));
                        }
                    } else {
                        if (s2 > s1 + 1) {
                            vti = std::stoi(tok.substr(s1 + 1, s2 - s1 - 1));
                        }
                        if (s2 + 1 < tok.size()) {
                            vni = std::stoi(tok.substr(s2 + 1));
                        }
                    }
                }
                CpuPropVertex vert{};
                if (vi > 0 && static_cast<std::size_t>(vi) <= positions.size()) {
                    vert.pos = positions[static_cast<std::size_t>(vi - 1)];
                }
                if (vti > 0 && static_cast<std::size_t>(vti) <= texCoords.size()) {
                    vert.uv = texCoords[static_cast<std::size_t>(vti - 1)];
                }
                if (vni > 0 && static_cast<std::size_t>(vni) <= normals.size()) {
                    vert.normal = normals[static_cast<std::size_t>(vni - 1)];
                } else {
                    vert.normal = glm::vec3{0.0f, 1.0f, 0.0f};
                }
                faceVerts.push_back(static_cast<u32>(out.vertices.size()));
                out.vertices.push_back(vert);
            }
            for (std::size_t i = 1; i + 1 < faceVerts.size(); ++i) {
                out.indices.push_back(faceVerts[0]);
                out.indices.push_back(faceVerts[i]);
                out.indices.push_back(faceVerts[i + 1]);
            }
        }
    }
    return out;
}

struct BranchUnitMesh {
    std::vector<CpuBranchVertex> vertices;
    std::vector<u32> indices;
};

struct FoliageUnitMesh {
    std::vector<CpuFoliageVertex> vertices;
    std::vector<u32> indices;
};

[[nodiscard]] BranchUnitMesh buildBranchUnitMesh() {
    BranchUnitMesh mesh;
    // Crisp 4-sided square voxel log prism so trunks & limbs harmonize 1:1 with voxel blocks & slabs
    constexpr i32 kSides = 4;
    constexpr f32 kRad = 1.05f;
    constexpr f32 kTwoPi = 6.28318530718f;
    constexpr f32 kAngleOffset = 0.78539816f; // 45 deg -> axis-aligned square cross-section!
    std::array<glm::vec3, kSides> bot{};
    std::array<glm::vec3, kSides> top{};
    for (i32 i = 0; i < kSides; ++i) {
        const f32 ang = kAngleOffset + (static_cast<f32>(i) / static_cast<f32>(kSides)) * kTwoPi;
        const f32 x = -std::sin(ang) * kRad;
        const f32 z =  std::cos(ang) * kRad;
        bot[static_cast<std::size_t>(i)] = glm::vec3{x, 0.0f, z};
        top[static_cast<std::size_t>(i)] = glm::vec3{x, 1.0f, z};
    }

    for (i32 i = 0; i < kSides; ++i) {
        const std::size_t i0 = static_cast<std::size_t>(i);
        const std::size_t i1 = static_cast<std::size_t>((i + 1) % kSides);
        const glm::vec3 p0 = bot[i0];
        const glm::vec3 p1 = bot[i1];
        const glm::vec3 p2 = top[i1];
        const glm::vec3 p3 = top[i0];
        const glm::vec3 n = glm::normalize(glm::cross(p3 - p0, p1 - p0));
        const u32 base = static_cast<u32>(mesh.vertices.size());
        mesh.vertices.push_back(CpuBranchVertex{p0, n});
        mesh.vertices.push_back(CpuBranchVertex{p3, n});
        mesh.vertices.push_back(CpuBranchVertex{p2, n});
        mesh.vertices.push_back(CpuBranchVertex{p1, n});
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 1U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 3U);
    }

    const u32 topCenter = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back(CpuBranchVertex{{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}});
    for (i32 i = 0; i < kSides; ++i) {
        mesh.vertices.push_back(CpuBranchVertex{top[static_cast<std::size_t>(i)], {0.0f, 1.0f, 0.0f}});
    }
    for (i32 i = 0; i < kSides; ++i) {
        const u32 a = topCenter + 1U + static_cast<u32>(i);
        const u32 b = topCenter + 1U + static_cast<u32>((i + 1) % kSides);
        mesh.indices.push_back(topCenter);
        mesh.indices.push_back(b);
        mesh.indices.push_back(a);
    }

    const u32 botCenter = static_cast<u32>(mesh.vertices.size());
    mesh.vertices.push_back(CpuBranchVertex{{0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}});
    for (i32 i = 0; i < kSides; ++i) {
        mesh.vertices.push_back(CpuBranchVertex{bot[static_cast<std::size_t>(i)], {0.0f, -1.0f, 0.0f}});
    }
    for (i32 i = 0; i < kSides; ++i) {
        const u32 a = botCenter + 1U + static_cast<u32>(i);
        const u32 b = botCenter + 1U + static_cast<u32>((i + 1) % kSides);
        mesh.indices.push_back(botCenter);
        mesh.indices.push_back(a);
        mesh.indices.push_back(b);
    }
    return mesh;
}

[[nodiscard]] FoliageUnitMesh buildFoliageCrossMesh() {
    // 3 intersecting crossed-X textured leaf cards (0, 60, 120 deg with gentle tilt)
    // forming fluffy leafy bush clusters from side, 3/4, top-down, and bottom-up views!
    FoliageUnitMesh mesh;
    auto appendQuad = [&](const glm::vec3& botLeft,
                          const glm::vec3& botRight,
                          const glm::vec3& topRight,
                          const glm::vec3& topLeft) {
        const glm::vec3 normal = glm::normalize(glm::cross(botRight - botLeft, topLeft - botLeft));
        const u32 base = static_cast<u32>(mesh.vertices.size());
        mesh.vertices.push_back(CpuFoliageVertex{botLeft,  {0.0f, 1.0f}, normal});
        mesh.vertices.push_back(CpuFoliageVertex{botRight, {1.0f, 1.0f}, normal});
        mesh.vertices.push_back(CpuFoliageVertex{topRight, {1.0f, 0.0f}, normal});
        mesh.vertices.push_back(CpuFoliageVertex{topLeft,  {0.0f, 0.0f}, normal});
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 1U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 0U);
        mesh.indices.push_back(base + 2U);
        mesh.indices.push_back(base + 3U);
    };

    constexpr f32 kHalfW = 0.82f;
    constexpr f32 kHalfH = 0.76f;
    constexpr std::array<f32, 3> kYaws = {0.0f, 1.04719755f, 2.09439510f};
    constexpr std::array<f32, 3> kTilts = {0.28f, -0.30f, 0.26f};

    for (std::size_t p = 0; p < 3; ++p) {
        const f32 cy = std::cos(kYaws[p]);
        const f32 sy = std::sin(kYaws[p]);
        const f32 ct = std::cos(kTilts[p]);
        const f32 st = std::sin(kTilts[p]);
        const glm::vec3 rightAxis{cy * kHalfW, 0.0f, sy * kHalfW};
        const glm::vec3 upAxis{-sy * st * kHalfH, ct * kHalfH, cy * st * kHalfH};
        appendQuad(-rightAxis - upAxis, rightAxis - upAxis, rightAxis + upAxis, -rightAxis + upAxis);
    }
    return mesh;
}

struct CpuGrassVertex {
    glm::vec3 pos;
    glm::vec2 uv;
};

struct GrassUnitMesh {
    std::vector<CpuGrassVertex> vertices;
    std::vector<u32> indices;
};

[[nodiscard]] GrassUnitMesh buildGrassUnitMesh() {
    // 2 crossed-X vertical cards (45 deg & 135 deg) anchored at y = 0, top at y = 1
    GrassUnitMesh m{};
    constexpr f32 kHalf = 0.42f;
    auto pushCard = [&](f32 angleRad) {
        const f32 c = std::cos(angleRad) * kHalf;
        const f32 s = std::sin(angleRad) * kHalf;
        const u32 base = static_cast<u32>(m.vertices.size());
        m.vertices.push_back(CpuGrassVertex{{-c, 0.0f, -s}, {0.0f, 0.0f}});
        m.vertices.push_back(CpuGrassVertex{{ c, 0.0f,  s}, {1.0f, 0.0f}});
        m.vertices.push_back(CpuGrassVertex{{ c, 1.0f,  s}, {1.0f, 1.0f}});
        m.vertices.push_back(CpuGrassVertex{{-c, 1.0f, -s}, {0.0f, 1.0f}});
        m.indices.push_back(base + 0U);
        m.indices.push_back(base + 1U);
        m.indices.push_back(base + 2U);
        m.indices.push_back(base + 0U);
        m.indices.push_back(base + 2U);
        m.indices.push_back(base + 3U);
    };
    pushCard(0.78539816f);  // 45 deg
    pushCard(2.35619449f);  // 135 deg
    return m;
}

[[nodiscard]] BranchUnitMesh buildUnitCubeMesh() {
    BranchUnitMesh m{};
    auto pushFace = [&](const glm::vec3& p0,
                        const glm::vec3& p1,
                        const glm::vec3& p2,
                        const glm::vec3& p3,
                        const glm::vec3& n) {
        const u32 base = static_cast<u32>(m.vertices.size());
        m.vertices.push_back(CpuBranchVertex{p0, n});
        m.vertices.push_back(CpuBranchVertex{p1, n});
        m.vertices.push_back(CpuBranchVertex{p2, n});
        m.vertices.push_back(CpuBranchVertex{p3, n});
        m.indices.push_back(base + 0U);
        m.indices.push_back(base + 1U);
        m.indices.push_back(base + 2U);
        m.indices.push_back(base + 0U);
        m.indices.push_back(base + 2U);
        m.indices.push_back(base + 3U);
    };
    constexpr f32 h = 0.5f;
    // +X, -X, +Y, -Y, +Z, -Z (CCW outward winding)
    pushFace({ h, -h,  h}, { h, -h, -h}, { h,  h, -h}, { h,  h,  h}, { 1,  0,  0});
    pushFace({-h, -h, -h}, {-h, -h,  h}, {-h,  h,  h}, {-h,  h, -h}, {-1,  0,  0});
    pushFace({-h,  h,  h}, { h,  h,  h}, { h,  h, -h}, {-h,  h, -h}, { 0,  1,  0});
    pushFace({-h, -h, -h}, { h, -h, -h}, { h, -h,  h}, {-h, -h,  h}, { 0, -1,  0});
    pushFace({-h, -h,  h}, { h, -h,  h}, { h,  h,  h}, {-h,  h,  h}, { 0,  0,  1});
    pushFace({ h, -h, -h}, {-h, -h, -h}, {-h,  h, -h}, { h,  h, -h}, { 0,  0, -1});
    return m;
}

[[nodiscard]] GrassUnitMesh buildLilyUnitMesh() {
    // Flat horizontal quad centered at (0, 0, 0) for floating lily pads & lotus blossoms
    GrassUnitMesh m{};
    m.vertices = {
        CpuGrassVertex{{-0.5f, 0.0f,  0.5f}, {0.0f, 1.0f}},
        CpuGrassVertex{{ 0.5f, 0.0f,  0.5f}, {1.0f, 1.0f}},
        CpuGrassVertex{{ 0.5f, 0.0f, -0.5f}, {1.0f, 0.0f}},
        CpuGrassVertex{{-0.5f, 0.0f, -0.5f}, {0.0f, 0.0f}},
    };
    m.indices = {0U, 1U, 2U, 0U, 2U, 3U};
    return m;
}

template <typename T>
u32 uploadInstances(InstancedTreeMesh& mesh, const std::vector<T>& data) {
    if (data.empty()) {
        return 0U;
    }
    if (data.size() > mesh.instanceCapacity) {
        mesh.instanceCapacity = std::max(data.size() + 1024U, mesh.instanceCapacity * 2U);
        mesh.instanceVbo = gl::createBuffer();
        glNamedBufferStorage(
            mesh.instanceVbo.id(),
            static_cast<GLsizeiptr>(mesh.instanceCapacity * sizeof(T)),
            nullptr,
            GL_DYNAMIC_STORAGE_BIT);
        glVertexArrayVertexBuffer(mesh.vao.id(), 1, mesh.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(T)));
    }
    glNamedBufferSubData(
        mesh.instanceVbo.id(),
        0,
        static_cast<GLsizeiptr>(data.size() * sizeof(T)),
        data.data());
    return static_cast<u32>(data.size());
}

/// Compact 5x7 pixel-art bitmap glyph rows (5 bits per row, MSB = left pixel).
[[nodiscard]] std::array<u8, 7> glyph5x7(char rawCh) noexcept {
    const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(rawCh)));
    switch (ch) {
        case '0': return {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
        case '1': return {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E};
        case '2': return {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F};
        case '3': return {0x1F, 0x02, 0x04, 0x06, 0x01, 0x11, 0x0E};
        case '4': return {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02};
        case '5': return {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E};
        case '6': return {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E};
        case '7': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08};
        case '8': return {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E};
        case '9': return {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C};
        case 'A': return {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
        case 'B': return {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E};
        case 'C': return {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E};
        case 'D': return {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C};
        case 'E': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F};
        case 'F': return {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10};
        case 'G': return {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F};
        case 'H': return {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
        case 'I': return {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E};
        case 'J': return {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C};
        case 'K': return {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11};
        case 'L': return {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F};
        case 'M': return {0x11, 0x1B, 0x15, 0x11, 0x11, 0x11, 0x11};
        case 'N': return {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11};
        case 'O': return {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
        case 'P': return {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10};
        case 'Q': return {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D};
        case 'R': return {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11};
        case 'S': return {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E};
        case 'T': return {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
        case 'U': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E};
        case 'V': return {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04};
        case 'W': return {0x11, 0x11, 0x11, 0x11, 0x15, 0x1B, 0x11};
        case 'X': return {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11};
        case 'Y': return {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04};
        case 'Z': return {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F};
        case '/': return {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10};
        case '-': return {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
        case '.': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
        case ',': return {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08};
        case ':': return {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00};
        case '%': return {0x19, 0x1A, 0x04, 0x04, 0x0B, 0x13, 0x00};
        case '(': return {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
        case ')': return {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
        case '[': return {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E};
        case ']': return {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E};
        case '+': return {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
        case '|': return {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
        case '!': return {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
        case '?': return {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04};
        case '&': return {0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D};
        case '_': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F};
        default:  return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    }
}

void pushUiRect(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 h, const glm::vec4& color) {
    const glm::vec2 p0{x, y};
    const glm::vec2 p1{x + w, y};
    const glm::vec2 p2{x + w, y + h};
    const glm::vec2 p3{x, y + h};
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p2, color});
    verts.push_back(UiVertex{p1, color});
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p3, color});
    verts.push_back(UiVertex{p2, color});
}

void pushUiBorderRect(std::vector<UiVertex>& verts, f32 x, f32 y, f32 w, f32 h, f32 t, const glm::vec4& color) {
    pushUiRect(verts, x, y, w, t, color);
    pushUiRect(verts, x, y + h - t, w, t, color);
    pushUiRect(verts, x, y + t, t, h - t * 2.0f, color);
    pushUiRect(verts, x + w - t, y + t, t, h - t * 2.0f, color);
}

void pushUiText(
    std::vector<UiVertex>& verts,
    f32 x,
    f32 y,
    f32 pixelScale,
    std::string_view text,
    const glm::vec4& color) {
    f32 cursorX = x;
    const f32 advance = 6.0f * pixelScale;
    for (const char ch : text) {
        if (ch != ' ') {
            const auto rows = glyph5x7(ch);
            for (int r = 0; r < 7; ++r) {
                const u8 bits = rows[static_cast<std::size_t>(r)];
                if (bits == 0U) {
                    continue;
                }
                // Merge horizontal lit pixel runs per scanline (~2.5x fewer UI vertices!)
                int c = 0;
                while (c < 5) {
                    if ((bits & static_cast<u8>(1U << (4 - c))) == 0U) {
                        ++c;
                        continue;
                    }
                    const int runStart = c;
                    while (c < 5 && (bits & static_cast<u8>(1U << (4 - c))) != 0U) {
                        ++c;
                    }
                    pushUiRect(
                        verts,
                        cursorX + static_cast<f32>(runStart) * pixelScale,
                        y + static_cast<f32>(r) * pixelScale,
                        static_cast<f32>(c - runStart) * pixelScale,
                        pixelScale,
                        color);
                }
            }
        }
        cursorX += advance;
    }
}

[[nodiscard]] f32 measureUiTextWidth(std::string_view text, f32 pixelScale) noexcept {
    if (text.empty()) {
        return 0.0f;
    }
    return static_cast<f32>(text.size()) * 6.0f * pixelScale - pixelScale;
}

/// Draws a crisp 2D monochrome directional arrow centered at `center` pointing in unit screen-space `dir`.
void pushUiWindArrow(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    glm::vec2 dir,
    const glm::vec4& arrowColor,
    const glm::vec4& ringColor) {
    const f32 len = glm::length(dir);
    if (len < 1e-4f) {
        dir = glm::vec2{0.0f, -1.0f};
    } else {
        dir /= len;
    }
    const glm::vec2 perp{-dir.y, dir.x};

    // Subtle monochrome compass frame around the arrow
    const f32 boxHalf = radius + 2.0f;
    pushUiBorderRect(verts, center.x - boxHalf, center.y - boxHalf, boxHalf * 2.0f, boxHalf * 2.0f, 1.0f, ringColor);

    // Rotated arrow shaft (tail to neck)
    const glm::vec2 tail = center - dir * (radius * 0.72f);
    const glm::vec2 neck = center + dir * (radius * 0.16f);
    const glm::vec2 halfW = perp * 1.35f;
    const glm::vec2 s0 = tail - halfW;
    const glm::vec2 s1 = tail + halfW;
    const glm::vec2 s2 = neck + halfW;
    const glm::vec2 s3 = neck - halfW;
    verts.push_back(UiVertex{s0, arrowColor});
    verts.push_back(UiVertex{s2, arrowColor});
    verts.push_back(UiVertex{s1, arrowColor});
    verts.push_back(UiVertex{s0, arrowColor});
    verts.push_back(UiVertex{s3, arrowColor});
    verts.push_back(UiVertex{s2, arrowColor});

    // Crisp triangular arrowhead
    const glm::vec2 tip = center + dir * (radius * 0.86f);
    const glm::vec2 headBase = center + dir * (radius * 0.02f);
    const glm::vec2 headL = headBase - perp * (radius * 0.56f);
    const glm::vec2 headR = headBase + perp * (radius * 0.56f);
    verts.push_back(UiVertex{tip, arrowColor});
    verts.push_back(UiVertex{headL, arrowColor});
    verts.push_back(UiVertex{headR, arrowColor});
}

struct BlockIconTiles {
    i32 topTile = 3;
    i32 sideTile = 3;
    glm::vec3 topTint{1.0f};
    glm::vec3 sideOverlayTint{1.0f};
    bool hasGrassSideOverlay = false;
};

[[nodiscard]] BlockIconTiles iconTilesForBlock(BlockId rawId) noexcept {
    switch (baseBlock(rawId)) {
        case BlockId::Grass:           return {0, 1, {0.48f, 0.74f, 0.30f}, {0.48f, 0.74f, 0.30f}, true};
        case BlockId::Dirt:            return {3, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Subsoil:         return {4, 4, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Gravel:          return {5, 5, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Sand:            return {6, 6, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Stone:           return {7, 7, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::DeepStone:       return {8, 8, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Snow:            return {9, 9, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Clay:            return {10, 10, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Podzol:          return {11, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::ForestLitter:    return {12, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Mud:             return {13, 13, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::DryDirt:         return {14, 14, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RedSand:         return {15, 15, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Sandstone:       return {16, 16, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RedSandstone:    return {17, 17, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Terracotta:      return {18, 18, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Limestone:       return {19, 19, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::MossyStone:      return {20, 20, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Ice:             return {21, 21, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OakLog:          return {22, 22, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PineLog:         return {23, 23, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::BirchLog:        return {24, 24, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OakLeaves:       return {25, 25, {0.36f, 0.62f, 0.25f}, {}, false};
        case BlockId::PineLeaves:      return {26, 26, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::AutumnLeaves:    return {27, 27, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Granite:         return {28, 28, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Basalt:          return {29, 29, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OchreTerracotta: return {30, 30, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::HeatherGrass:      return {31, 1, {1.0f, 1.0f, 1.0f}, {0.42f, 0.50f, 0.26f}, true};
        case BlockId::StoneBrick:        return {32, 32, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::CrackedStoneBrick: return {33, 33, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Farmland:          return {34, 3, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::OakPlanks:         return {35, 35, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PinePlanks:        return {36, 36, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::MapleLog:          return {37, 37, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::SakuraLog:         return {38, 38, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::AcaciaLog:         return {39, 39, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::WillowLog:         return {40, 40, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RedwoodLog:        return {41, 41, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::CypressLog:        return {42, 42, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::DeadwoodLog:       return {43, 43, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Scaffold:          return {35, 22, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::CopperOre:         return {44, 44, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::RiverPebbles:      return {45, 45, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::AlluvialSilt:      return {46, 46, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Slate:             return {47, 47, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Shale:             return {48, 48, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Chalk:             return {49, 49, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Scree:             return {50, 50, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::PackedGlacierIce:  return {51, 51, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::WetMossyCobble:    return {52, 52, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::SulfurCrust:       return {53, 53, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Travertine:        return {54, 54, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::BasaltScoria:      return {55, 55, {1.0f, 1.0f, 1.0f}, {}, false};
        case BlockId::Air:             break;
    }
    return {3, 3, {1.0f, 1.0f, 1.0f}, {}, false};
}

void pushUiTexturedQuad(
    std::vector<UiVertex>& verts,
    const glm::vec2& p0,
    const glm::vec2& p1,
    const glm::vec2& p2,
    const glm::vec2& p3,
    const glm::vec2& uv0,
    const glm::vec2& uv1,
    const glm::vec2& uv2,
    const glm::vec2& uv3,
    const glm::vec4& color) {
    verts.push_back(UiVertex{p0, color, uv0});
    verts.push_back(UiVertex{p2, color, uv2});
    verts.push_back(UiVertex{p1, color, uv1});
    verts.push_back(UiVertex{p0, color, uv0});
    verts.push_back(UiVertex{p3, color, uv3});
    verts.push_back(UiVertex{p2, color, uv2});
}

void pushUiThickSegment(
    std::vector<UiVertex>& verts,
    const glm::vec2& a,
    const glm::vec2& b,
    f32 thickness,
    const glm::vec4& color) {
    const glm::vec2 diff = b - a;
    const f32 len = std::sqrt(diff.x * diff.x + diff.y * diff.y);
    if (len < 1e-4f) {
        return;
    }
    const glm::vec2 perp{-diff.y / len * (thickness * 0.5f), diff.x / len * (thickness * 0.5f)};
    const glm::vec2 p0 = a - perp;
    const glm::vec2 p1 = a + perp;
    const glm::vec2 p2 = b + perp;
    const glm::vec2 p3 = b - perp;
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p2, color});
    verts.push_back(UiVertex{p1, color});
    verts.push_back(UiVertex{p0, color});
    verts.push_back(UiVertex{p3, color});
    verts.push_back(UiVertex{p2, color});
}

void pushUiAnnularWedge(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 rIn,
    f32 rOut,
    f32 startAng,
    f32 endAng,
    i32 segments,
    const glm::vec4& fillColor,
    const glm::vec4& borderColor,
    f32 borderThick) {
    const i32 segs = std::max(4, segments);
    for (i32 i = 0; i < segs; ++i) {
        const f32 t0 = static_cast<f32>(i) / static_cast<f32>(segs);
        const f32 t1 = static_cast<f32>(i + 1) / static_cast<f32>(segs);
        const f32 a0 = startAng + (endAng - startAng) * t0;
        const f32 a1 = startAng + (endAng - startAng) * t1;
        const glm::vec2 d0{std::cos(a0), std::sin(a0)};
        const glm::vec2 d1{std::cos(a1), std::sin(a1)};
        const glm::vec2 i0 = center + d0 * rIn;
        const glm::vec2 o0 = center + d0 * rOut;
        const glm::vec2 o1 = center + d1 * rOut;
        const glm::vec2 i1 = center + d1 * rIn;

        verts.push_back(UiVertex{i0, fillColor});
        verts.push_back(UiVertex{o1, fillColor});
        verts.push_back(UiVertex{o0, fillColor});
        verts.push_back(UiVertex{i0, fillColor});
        verts.push_back(UiVertex{i1, fillColor});
        verts.push_back(UiVertex{o1, fillColor});

        pushUiThickSegment(verts, o0, o1, borderThick, borderColor);
        pushUiThickSegment(verts, i0, i1, std::max(1.0f, borderThick * 0.75f), borderColor);
    }
    const glm::vec2 dStart{std::cos(startAng), std::sin(startAng)};
    const glm::vec2 dEnd{std::cos(endAng), std::sin(endAng)};
    pushUiThickSegment(verts, center + dStart * rIn, center + dStart * rOut, borderThick, borderColor);
    pushUiThickSegment(verts, center + dEnd * rIn, center + dEnd * rOut, borderThick, borderColor);
}

void pushUiCircle(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    i32 segments,
    const glm::vec4& fillColor,
    const glm::vec4& borderColor,
    f32 borderThick) {
    constexpr f32 kTwoPi = 6.28318530718f;
    const i32 segs = std::max(8, segments);
    for (i32 i = 0; i < segs; ++i) {
        const f32 a0 = kTwoPi * static_cast<f32>(i) / static_cast<f32>(segs);
        const f32 a1 = kTwoPi * static_cast<f32>(i + 1) / static_cast<f32>(segs);
        const glm::vec2 p0 = center + glm::vec2{std::cos(a0), std::sin(a0)} * radius;
        const glm::vec2 p1 = center + glm::vec2{std::cos(a1), std::sin(a1)} * radius;
        verts.push_back(UiVertex{center, fillColor});
        verts.push_back(UiVertex{p0, fillColor});
        verts.push_back(UiVertex{p1, fillColor});
        if (borderThick > 0.0f && borderColor.a > 0.0f) {
            pushUiThickSegment(verts, p0, p1, borderThick, borderColor);
        }
    }
}

/// Draws a crisp 3D Isometric Mini-Block textured directly from block_atlas.png
/// supporting Full Blocks, Slabs, Centered Walls, Side-Flush Vertical Slabs, 2-Step Stairs, and 45-deg Roofs!
void pushUiIsometricBlockIcon(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    BlockId rawId) {
    if (!isSolidBlock(rawId)) {
        return;
    }
    constexpr f32 kAtlasMaterials = 56.0f;
    constexpr f32 kVariantGrid = 3.0f;
    constexpr f32 kTileU = 1.0f / (kAtlasMaterials * kVariantGrid);
    constexpr f32 kTileV = 1.0f / kVariantGrid;

    const BlockIconTiles info = iconTilesForBlock(rawId);
    const f32 dx = radius * 0.866f;
    const f32 dy = radius * 0.46f;
    const f32 h = radius * 0.98f;
    const f32 yBias = isBottomSlab(rawId) ? (radius * 0.16f) : 0.0f;

    auto iso = [&](f32 lx, f32 ly, f32 lz) noexcept -> glm::vec2 {
        const f32 cx0 = lx - 0.5f;
        const f32 cy0 = ly - 0.5f;
        const f32 cz0 = lz - 0.5f;
        return glm::vec2{
            center.x + (cx0 - cz0) * dx,
            center.y + (cx0 + cz0) * dy - cy0 * h + yBias,
        };
    };

    auto tileUvRect = [&](i32 tileIndex, f32 lu0, f32 lu1, f32 lv0, f32 lv1) noexcept -> std::array<glm::vec2, 4> {
        const f32 baseU = static_cast<f32>(tileIndex) * kVariantGrid * kTileU;
        const f32 u0 = baseU + lu0 * kTileU;
        const f32 u1 = baseU + lu1 * kTileU;
        const f32 v0 = lv0 * kTileV;
        const f32 v1 = lv1 * kTileV;
        return {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}};
    };

    const glm::vec3 sideTint = (baseBlock(rawId) == BlockId::OakLeaves) ? info.topTint : glm::vec3{1.0f};

    auto drawIsoBox = [&](const BlockLocalBounds& bx) {
        const glm::vec2 bot  = iso(bx.maxX, bx.minY, bx.maxZ);
        const glm::vec2 botL = iso(bx.minX, bx.minY, bx.maxZ);
        const glm::vec2 botR = iso(bx.maxX, bx.minY, bx.minZ);
        const glm::vec2 mid  = iso(bx.maxX, bx.maxY, bx.maxZ);
        const glm::vec2 topL = iso(bx.minX, bx.maxY, bx.maxZ);
        const glm::vec2 topR = iso(bx.maxX, bx.maxY, bx.minZ);
        const glm::vec2 topB = iso(bx.minX, bx.maxY, bx.minZ);

        const f32 hSpan = std::max(0.1f, bx.maxY - bx.minY);
        const auto uvTop = tileUvRect(info.topTile, bx.minX, bx.maxX, bx.minZ, bx.maxZ);
        const auto uvLeft = tileUvRect(info.sideTile, bx.minX, bx.maxX, 0.0f, hSpan);
        const auto uvRight = tileUvRect(info.sideTile, 1.0f - bx.maxZ, 1.0f - bx.minZ, 0.0f, hSpan);

        pushUiTexturedQuad(verts, mid, topR, topB, topL, uvTop[0], uvTop[1], uvTop[2], uvTop[3], glm::vec4{info.topTint * 1.02f, 1.0f});
        pushUiTexturedQuad(verts, botL, bot, mid, topL, uvLeft[0], uvLeft[1], uvLeft[2], uvLeft[3], glm::vec4{sideTint * 0.80f, 1.0f});
        pushUiTexturedQuad(verts, bot, botR, topR, mid, uvRight[0], uvRight[1], uvRight[2], uvRight[3], glm::vec4{sideTint * 0.64f, 1.0f});

        if (info.hasGrassSideOverlay) {
            const auto uvOverL = tileUvRect(2, bx.minX, bx.maxX, 0.0f, hSpan);
            const auto uvOverR = tileUvRect(2, 1.0f - bx.maxZ, 1.0f - bx.minZ, 0.0f, hSpan);
            pushUiTexturedQuad(verts, botL, bot, mid, topL, uvOverL[0], uvOverL[1], uvOverL[2], uvOverL[3], glm::vec4{info.sideOverlayTint * 0.82f, 1.0f});
            pushUiTexturedQuad(verts, bot, botR, topR, mid, uvOverR[0], uvOverR[1], uvOverR[2], uvOverR[3], glm::vec4{info.sideOverlayTint * 0.66f, 1.0f});
        }
    };

    // 1) 4-Tier Voxel Stepped Roof 3D Isometric Icon (bottom-to-top painter's order!)
    if (isRoof(rawId)) {
        drawIsoBox(BlockLocalBounds{0.0f, 0.00f, 0.00f, 1.0f, 0.25f, 1.00f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.25f, 0.00f, 1.0f, 0.50f, 0.75f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.50f, 0.00f, 1.0f, 0.75f, 0.50f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.75f, 0.00f, 1.0f, 1.00f, 0.25f});
        return;
    }

    // 2) 2-Step Stair 3D Isometric Icon (back tall step + front half step, painter's order!)
    if (isStair(rawId)) {
        drawIsoBox(BlockLocalBounds{0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.5f});
        drawIsoBox(BlockLocalBounds{0.0f, 0.0f, 0.5f, 1.0f, 0.5f, 1.0f});
        return;
    }

    // 2.5) Sculpted 3D Plowed Farmland Icon (recessed earth base + 4 raised furrow ridges, back-to-front!)
    if (isTilledFarmland(rawId)) {
        drawIsoBox(BlockLocalBounds{0.0f, 0.0f, 0.0f, 1.0f, 0.84f, 1.0f});
        for (i32 r = 0; r < 4; ++r) {
            const f32 z0 = static_cast<f32>(r) * 0.25f + 0.075f;
            const f32 z1 = static_cast<f32>(r) * 0.25f + 0.215f;
            drawIsoBox(BlockLocalBounds{0.0f, 0.84f, z0, 1.0f, 0.96f, z1});
        }
        return;
    }

    // 3) Full, Slab, Centered Wall, Pillar, Side-Flush Vertical Slab
    const BlockLocalBounds b = blockLocalBounds(rawId);
    const bool showVoxelFrame = isWall(rawId) || isPillar(rawId) || isVertSlab(rawId);

    if (showVoxelFrame) {
        const glm::vec4 ghostBack{1.0f, 1.0f, 1.0f, 0.18f};
        const glm::vec2 g000 = iso(0.0f, 0.0f, 0.0f);
        const glm::vec2 g100 = iso(1.0f, 0.0f, 0.0f);
        const glm::vec2 g001 = iso(0.0f, 0.0f, 1.0f);
        const glm::vec2 g010 = iso(0.0f, 1.0f, 0.0f);
        const glm::vec2 g110 = iso(1.0f, 1.0f, 0.0f);
        const glm::vec2 g011 = iso(0.0f, 1.0f, 1.0f);
        pushUiThickSegment(verts, g000, g100, 1.0f, ghostBack);
        pushUiThickSegment(verts, g000, g001, 1.0f, ghostBack);
        pushUiThickSegment(verts, g000, g010, 1.0f, ghostBack);
        pushUiThickSegment(verts, g010, g110, 1.0f, ghostBack);
        pushUiThickSegment(verts, g010, g011, 1.0f, ghostBack);
    }

    drawIsoBox(b);

    if (showVoxelFrame) {
        const glm::vec4 ghostFront{1.0f, 1.0f, 1.0f, 0.28f};
        const glm::vec2 g101 = iso(1.0f, 0.0f, 1.0f);
        const glm::vec2 g001 = iso(0.0f, 0.0f, 1.0f);
        const glm::vec2 g100 = iso(1.0f, 0.0f, 0.0f);
        const glm::vec2 g111 = iso(1.0f, 1.0f, 1.0f);
        const glm::vec2 g011 = iso(0.0f, 1.0f, 1.0f);
        const glm::vec2 g110 = iso(1.0f, 1.0f, 0.0f);
        pushUiThickSegment(verts, g101, g001, 1.0f, ghostFront);
        pushUiThickSegment(verts, g101, g100, 1.0f, ghostFront);
        pushUiThickSegment(verts, g101, g111, 1.0f, ghostFront);
        pushUiThickSegment(verts, g111, g011, 1.0f, ghostFront);
        pushUiThickSegment(verts, g111, g110, 1.0f, ghostFront);
        pushUiThickSegment(verts, g001, g011, 1.0f, ghostFront);
        pushUiThickSegment(verts, g100, g110, 1.0f, ghostFront);
    }
}

struct Frustum {
    std::array<glm::vec4, 6> planes{};

    [[nodiscard]] static Frustum fromViewProj(const glm::mat4& m) noexcept {
        Frustum f{};
        const glm::vec4 r0{m[0][0], m[1][0], m[2][0], m[3][0]};
        const glm::vec4 r1{m[0][1], m[1][1], m[2][1], m[3][1]};
        const glm::vec4 r2{m[0][2], m[1][2], m[2][2], m[3][2]};
        const glm::vec4 r3{m[0][3], m[1][3], m[2][3], m[3][3]};
        f.planes[0] = r3 + r0; // Left
        f.planes[1] = r3 - r0; // Right
        f.planes[2] = r3 + r1; // Bottom
        f.planes[3] = r3 - r1; // Top
        f.planes[4] = r3 + r2; // Near
        f.planes[5] = r3 - r2; // Far
        for (auto& p : f.planes) {
            const f32 len = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
            if (len > 1e-6f) {
                p /= len;
            }
        }
        return f;
    }

    [[nodiscard]] bool intersectsAabb(const glm::vec3& minB, const glm::vec3& maxB) const noexcept {
        for (const glm::vec4& p : planes) {
            const glm::vec3 positive{
                p.x >= 0.0f ? maxB.x : minB.x,
                p.y >= 0.0f ? maxB.y : minB.y,
                p.z >= 0.0f ? maxB.z : minB.z,
            };
            if (p.x * positive.x + p.y * positive.y + p.z * positive.z + p.w < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

[[nodiscard]] SkyUniformLocs querySkyUniformLocs(GLuint programId) noexcept {
    return SkyUniformLocs{
        glGetUniformLocation(programId, "u_SkyStops[0]"),
        glGetUniformLocation(programId, "u_SkyStopPos"),
        glGetUniformLocation(programId, "u_SunColor"),
        glGetUniformLocation(programId, "u_AmbientGround"),
        glGetUniformLocation(programId, "u_AmbientSky"),
        glGetUniformLocation(programId, "u_ValleyFogParams"),
        glGetUniformLocation(programId, "u_UnderwaterParams"),
        glGetUniformLocation(programId, "u_PointLightCount"),
        glGetUniformLocation(programId, "u_PointLightPosRadius[0]"),
        glGetUniformLocation(programId, "u_PointLightColor[0]"),
        glGetUniformLocation(programId, "u_SeasonParams"),
        glGetUniformLocation(programId, "u_SeasonWeights"),
    };
}

void uploadSkyUniforms(
    GLuint programId,
    const SkyUniformLocs& locs,
    const SkyFrameState& sky,
    const PointLightBatch& pointLights) noexcept {
    if (locs.skyStops >= 0) {
        glProgramUniform3fv(programId, locs.skyStops, 4, glm::value_ptr(sky.colorStops[0]));
    }
    if (locs.skyStopPos >= 0) {
        glProgramUniform4fv(programId, locs.skyStopPos, 1, glm::value_ptr(sky.stopPositions));
    }
    if (locs.sunColor >= 0) {
        glProgramUniform3fv(programId, locs.sunColor, 1, glm::value_ptr(sky.directLightColor));
    }
    if (locs.ambientGround >= 0) {
        glProgramUniform3fv(programId, locs.ambientGround, 1, glm::value_ptr(sky.ambientGround));
    }
    if (locs.ambientSky >= 0) {
        glProgramUniform3fv(programId, locs.ambientSky, 1, glm::value_ptr(sky.ambientSky));
    }
    if (locs.valleyFogParams >= 0) {
        glProgramUniform4fv(programId, locs.valleyFogParams, 1, glm::value_ptr(sky.valleyFogParams));
    }
    if (locs.underwaterParams >= 0) {
        glProgramUniform4fv(programId, locs.underwaterParams, 1, glm::value_ptr(sky.underwaterParams));
    }
    if (locs.pointLightCount >= 0) {
        const int clampedCount = std::clamp(pointLights.count, 0, static_cast<int>(PointLightBatch::kMaxLights));
        glProgramUniform1i(programId, locs.pointLightCount, clampedCount);
        if (clampedCount > 0) {
            if (locs.pointLightPosRadius >= 0) {
                glProgramUniform4fv(
                    programId,
                    locs.pointLightPosRadius,
                    static_cast<GLsizei>(clampedCount),
                    glm::value_ptr(pointLights.posRadius[0]));
            }
            if (locs.pointLightColor >= 0) {
                glProgramUniform4fv(
                    programId,
                    locs.pointLightColor,
                    static_cast<GLsizei>(clampedCount),
                    glm::value_ptr(pointLights.color[0]));
            }
        }
    }
    if (locs.seasonParams >= 0) {
        const glm::vec4 sp = sky.season.shaderParams();
        glProgramUniform4fv(programId, locs.seasonParams, 1, glm::value_ptr(sp));
    }
    if (locs.seasonWeights >= 0) {
        const glm::vec4 sw = sky.season.shaderWeights();
        glProgramUniform4fv(programId, locs.seasonWeights, 1, glm::value_ptr(sw));
    }
}

[[nodiscard]] gl::Texture uploadSkyVolume3D(i32 size, const std::vector<u8>& data) {
    gl::Texture tex = gl::createTexture(GL_TEXTURE_3D);
    glTextureStorage3D(tex.id(), 1, GL_R8, size, size, size);
    glTextureParameteri(tex.id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex.id(), GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex.id(), GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTextureParameteri(tex.id(), GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTextureParameteri(tex.id(), GL_TEXTURE_WRAP_R, GL_REPEAT);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage3D(tex.id(), 0, 0, 0, 0, size, size, size, GL_RED, GL_UNSIGNED_BYTE, data.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return tex;
}

} // namespace

Renderer::Renderer(const std::filesystem::path& assetsDir) {
    // Procedural Skybox (4-stop gradient + sun + 3D-Voronoi twinkling stars + 25% res Aurora FBO)
    skyProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "sky.vert",
        assetsDir / "shaders" / "sky.frag");
    locSkyInvVp_ = glGetUniformLocation(skyProgram_.id(), "u_InvRotViewProj");
    locSkyStops_ = glGetUniformLocation(skyProgram_.id(), "u_SkyStops[0]");
    locSkyStopPos_ = glGetUniformLocation(skyProgram_.id(), "u_SkyStopPos");
    locSkySunDir_ = glGetUniformLocation(skyProgram_.id(), "u_SunDir");
    locSkySunDiskColor_ = glGetUniformLocation(skyProgram_.id(), "u_SunDiskColor");
    locSkySunColor_ = glGetUniformLocation(skyProgram_.id(), "u_SunColor");
    locSkyAmbientSky_ = glGetUniformLocation(skyProgram_.id(), "u_AmbientSky");
    locSkyCameraPos_ = glGetUniformLocation(skyProgram_.id(), "u_CameraPos");
    locSkySunDiskStrength_ = glGetUniformLocation(skyProgram_.id(), "u_SunDiskStrength");
    locSkySunDiskSharpness_ = glGetUniformLocation(skyProgram_.id(), "u_SunDiskSharpness");
    locSkyNightVis_ = glGetUniformLocation(skyProgram_.id(), "u_NightVis");
    locSkyTimeSec_ = glGetUniformLocation(skyProgram_.id(), "u_TimeSec");
    locSkyCloudDrift_ = glGetUniformLocation(skyProgram_.id(), "u_CloudDriftXZ");
    locSkyUnderwater_ = glGetUniformLocation(skyProgram_.id(), "u_UnderwaterParams");

    auroraProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "sky.vert",
        assetsDir / "shaders" / "aurora.frag");
    locAuroraInvVp_ = glGetUniformLocation(auroraProgram_.id(), "u_InvRotViewProj");
    locAuroraTimeSec_ = glGetUniformLocation(auroraProgram_.id(), "u_TimeSec");

    skyVao_ = gl::createVertexArray();
    skyNoise3DTex_ = uploadSkyVolume3D(64, generateSkyNoise3D(64));
    skyVoronoi3DTex_ = uploadSkyVolume3D(64, generateSkyVoronoi3D(64));
    ensureAuroraFbo(320, 180);
    for (auto& q : gpuTimerQueries_) {
        q = gl::createQuery(GL_TIME_ELAPSED);
    }

    blockProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "block.vert",
        assetsDir / "shaders" / "block.frag");

    blockAtlas_ = loadRgbaTexture2D(
        assetsDir / "textures" / "block_atlas.png",
        true);

    locViewProj_ = glGetUniformLocation(blockProgram_.id(), "u_ViewProj");
    locLightViewProj_ = glGetUniformLocation(blockProgram_.id(), "u_LightViewProj");
    locModel_ = glGetUniformLocation(blockProgram_.id(), "u_Model");
    locSunDir_ = glGetUniformLocation(blockProgram_.id(), "u_SunDir");
    locCameraPos_ = glGetUniformLocation(blockProgram_.id(), "u_CameraPos");
    locSkyColor_ = -1;
    locTimeSec_ = glGetUniformLocation(blockProgram_.id(), "u_TimeSec");
    locFogStart_ = glGetUniformLocation(blockProgram_.id(), "u_FogStart");
    locFogEnd_ = glGetUniformLocation(blockProgram_.id(), "u_FogEnd");
    blockSkyLocs_ = querySkyUniformLocs(blockProgram_.id());

    leafProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "block.vert",
        assetsDir / "shaders" / "leaf.frag");
    locLeafViewProj_ = glGetUniformLocation(leafProgram_.id(), "u_ViewProj");
    locLeafLightViewProj_ = glGetUniformLocation(leafProgram_.id(), "u_LightViewProj");
    locLeafModel_ = glGetUniformLocation(leafProgram_.id(), "u_Model");
    locLeafSunDir_ = glGetUniformLocation(leafProgram_.id(), "u_SunDir");
    locLeafCameraPos_ = glGetUniformLocation(leafProgram_.id(), "u_CameraPos");
    locLeafSkyColor_ = -1;
    locLeafTimeSec_ = glGetUniformLocation(leafProgram_.id(), "u_TimeSec");
    locLeafFogStart_ = glGetUniformLocation(leafProgram_.id(), "u_FogStart");
    locLeafFogEnd_ = glGetUniformLocation(leafProgram_.id(), "u_FogEnd");
    leafSkyLocs_ = querySkyUniformLocs(leafProgram_.id());

    lodProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "lod.vert",
        assetsDir / "shaders" / "lod.frag");
    locLodViewProj_ = glGetUniformLocation(lodProgram_.id(), "u_ViewProj");
    locLodLightViewProj_ = glGetUniformLocation(lodProgram_.id(), "u_LightViewProj");
    locLodSunDir_ = glGetUniformLocation(lodProgram_.id(), "u_SunDir");
    locLodCameraPos_ = glGetUniformLocation(lodProgram_.id(), "u_CameraPos");
    locLodSkyColor_ = -1;
    locLodTimeSec_ = glGetUniformLocation(lodProgram_.id(), "u_TimeSec");
    locLodLoadedOrigin_ = glGetUniformLocation(lodProgram_.id(), "u_LoadedOrigin");
    locLodFogStart_ = glGetUniformLocation(lodProgram_.id(), "u_FogStart");
    locLodFogEnd_ = glGetUniformLocation(lodProgram_.id(), "u_FogEnd");
    lodSkyLocs_ = querySkyUniformLocs(lodProgram_.id());

    loadedColumnMaskTex_ = gl::createTexture(GL_TEXTURE_2D);
    glTextureStorage2D(loadedColumnMaskTex_.id(), 1, GL_R8, 64, 64);
    glTextureParameteri(loadedColumnMaskTex_.id(), GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(loadedColumnMaskTex_.id(), GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(loadedColumnMaskTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(loadedColumnMaskTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    const std::array<u8, 64U * 64U> zeroMask{};
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(loadedColumnMaskTex_.id(), 0, 0, 0, 64, 64, GL_RED, GL_UNSIGNED_BYTE, zeroMask.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    // Instanced procedural 3D tree shader, foliage texture array, and unit meshes
    treeProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "tree.vert",
        assetsDir / "shaders" / "tree.frag");
    locTreeViewProj_ = glGetUniformLocation(treeProgram_.id(), "u_ViewProj");
    locTreeLightViewProj_ = glGetUniformLocation(treeProgram_.id(), "u_LightViewProj");
    locTreeTimeSec_ = glGetUniformLocation(treeProgram_.id(), "u_TimeSec");
    locTreeIsFoliage_ = glGetUniformLocation(treeProgram_.id(), "u_IsFoliage");
    locTreeCameraPos_ = glGetUniformLocation(treeProgram_.id(), "u_CameraPos");
    locTreeSkyColor_ = -1;
    locTreeSunDir_ = glGetUniformLocation(treeProgram_.id(), "u_SunDir");
    locTreeFogStart_ = glGetUniformLocation(treeProgram_.id(), "u_FogStart");
    locTreeFogEnd_ = glGetUniformLocation(treeProgram_.id(), "u_FogEnd");
    locTreeWind_ = glGetUniformLocation(treeProgram_.id(), "u_WindDirAndSpeed");
    locTreePlayerBend_ = glGetUniformLocation(treeProgram_.id(), "u_PlayerBendPos");
    treeSkyLocs_ = querySkyUniformLocs(treeProgram_.id());

    foliageArrayTex_ = loadRgbaTexture2DArray(
        {assetsDir / "textures" / "foliage_oak.png", assetsDir / "textures" / "foliage_pine.png"},
        true);

    // Instanced 1-block & 2-block grass shader, 4-layer PS1 texture array, and Crossed-X VAO
    grassProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "grass.vert",
        assetsDir / "shaders" / "grass.frag");
    locGrassViewProj_ = glGetUniformLocation(grassProgram_.id(), "u_ViewProj");
    locGrassLightViewProj_ = glGetUniformLocation(grassProgram_.id(), "u_LightViewProj");
    locGrassTimeSec_ = glGetUniformLocation(grassProgram_.id(), "u_TimeSec");
    locGrassCameraPos_ = glGetUniformLocation(grassProgram_.id(), "u_CameraPos");
    locGrassFadeStart_ = glGetUniformLocation(grassProgram_.id(), "u_GrassFadeStart");
    locGrassFadeEnd_ = glGetUniformLocation(grassProgram_.id(), "u_GrassFadeEnd");
    locGrassSkyColor_ = -1;
    locGrassSunDir_ = glGetUniformLocation(grassProgram_.id(), "u_SunDir");
    locGrassFogStart_ = glGetUniformLocation(grassProgram_.id(), "u_FogStart");
    locGrassFogEnd_ = glGetUniformLocation(grassProgram_.id(), "u_FogEnd");
    locGrassWind_ = glGetUniformLocation(grassProgram_.id(), "u_WindDirAndSpeed");
    locGrassPlayerBend_ = glGetUniformLocation(grassProgram_.id(), "u_PlayerBendPos");
    grassSkyLocs_ = querySkyUniformLocs(grassProgram_.id());

    {
        std::vector<std::filesystem::path> grassTexPaths;
        grassTexPaths.reserve(PlantLayer::kCount);
        for (std::size_t i = 0U; i < PlantLayer::kCount; ++i) {
            grassTexPaths.push_back(assetsDir / "textures" / ("grass_" + std::to_string(i) + ".png"));
        }
        grassArrayTex_ = loadRgbaTexture2DArray(grassTexPaths, true);
    }

    // Floating Lily Pads & Lotus Blossoms (Pass 4.5, 1 Draw Call)
    lilyProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "lily.vert",
        assetsDir / "shaders" / "lily.frag");
    locLilyViewProj_ = glGetUniformLocation(lilyProgram_.id(), "u_ViewProj");
    locLilyLightViewProj_ = glGetUniformLocation(lilyProgram_.id(), "u_LightViewProj");
    locLilyTimeSec_ = glGetUniformLocation(lilyProgram_.id(), "u_TimeSec");
    locLilyCameraPos_ = glGetUniformLocation(lilyProgram_.id(), "u_CameraPos");
    locLilyFadeStart_ = glGetUniformLocation(lilyProgram_.id(), "u_FadeStart");
    locLilyFadeEnd_ = glGetUniformLocation(lilyProgram_.id(), "u_FadeEnd");
    locLilySkyColor_ = -1;
    locLilySunDir_ = glGetUniformLocation(lilyProgram_.id(), "u_SunDir");
    locLilyFogStart_ = glGetUniformLocation(lilyProgram_.id(), "u_FogStart");
    locLilyFogEnd_ = glGetUniformLocation(lilyProgram_.id(), "u_FogEnd");
    lilySkyLocs_ = querySkyUniformLocs(lilyProgram_.id());

    {
        std::vector<std::filesystem::path> lilyTexPaths;
        lilyTexPaths.reserve(LilyLayer::kCount);
        for (std::size_t i = 0U; i < LilyLayer::kCount; ++i) {
            lilyTexPaths.push_back(assetsDir / "textures" / ("lily_" + std::to_string(i) + ".png"));
        }
        lilyArrayTex_ = loadRgbaTexture2DArray(lilyTexPaths, true);
    }

    {
        const GrassUnitMesh lm = buildLilyUnitMesh();
        lilyMesh_.vao = gl::createVertexArray();
        lilyMesh_.vbo = gl::createBuffer();
        lilyMesh_.ebo = gl::createBuffer();
        lilyMesh_.instanceVbo = gl::createBuffer();
        lilyMesh_.instanceCapacity = 8192U;
        lilyMesh_.indexCount = static_cast<u32>(lm.indices.size());

        glNamedBufferStorage(lilyMesh_.vbo.id(), static_cast<GLsizeiptr>(lm.vertices.size() * sizeof(CpuGrassVertex)), lm.vertices.data(), 0);
        glNamedBufferStorage(lilyMesh_.ebo.id(), static_cast<GLsizeiptr>(lm.indices.size() * sizeof(u32)), lm.indices.data(), 0);
        glNamedBufferStorage(lilyMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(lilyMesh_.instanceCapacity * sizeof(GrassInstanceData)), nullptr, GL_DYNAMIC_STORAGE_BIT);

        glVertexArrayVertexBuffer(lilyMesh_.vao.id(), 0, lilyMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuGrassVertex)));
        glVertexArrayVertexBuffer(lilyMesh_.vao.id(), 1, lilyMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(GrassInstanceData)));
        glVertexArrayElementBuffer(lilyMesh_.vao.id(), lilyMesh_.ebo.id());

        glEnableVertexArrayAttrib(lilyMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(lilyMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuGrassVertex, pos)));
        glVertexArrayAttribBinding(lilyMesh_.vao.id(), 0, 0);

        glEnableVertexArrayAttrib(lilyMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(lilyMesh_.vao.id(), 1, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuGrassVertex, uv)));
        glVertexArrayAttribBinding(lilyMesh_.vao.id(), 1, 0);

        glVertexArrayBindingDivisor(lilyMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(lilyMesh_.vao.id(), 2);
        glVertexArrayAttribFormat(lilyMesh_.vao.id(), 2, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, posAndScale)));
        glVertexArrayAttribBinding(lilyMesh_.vao.id(), 2, 1);

        glEnableVertexArrayAttrib(lilyMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(lilyMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, heightYawVar)));
        glVertexArrayAttribBinding(lilyMesh_.vao.id(), 3, 1);

        glEnableVertexArrayAttrib(lilyMesh_.vao.id(), 4);
        glVertexArrayAttribFormat(lilyMesh_.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, tintAndShade)));
        glVertexArrayAttribBinding(lilyMesh_.vao.id(), 4, 1);

        glEnableVertexArrayAttrib(lilyMesh_.vao.id(), 5);
        glVertexArrayAttribFormat(lilyMesh_.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, waterFlow)));
        glVertexArrayAttribBinding(lilyMesh_.vao.id(), 5, 1);
    }

    {
        const GrassUnitMesh gm = buildGrassUnitMesh();
        grassMesh_.vao = gl::createVertexArray();
        grassMesh_.vbo = gl::createBuffer();
        grassMesh_.ebo = gl::createBuffer();
        grassMesh_.instanceVbo = gl::createBuffer();
        grassMesh_.instanceCapacity = 65536U;
        grassMesh_.indexCount = static_cast<u32>(gm.indices.size());

        glNamedBufferStorage(grassMesh_.vbo.id(), static_cast<GLsizeiptr>(gm.vertices.size() * sizeof(CpuGrassVertex)), gm.vertices.data(), 0);
        glNamedBufferStorage(grassMesh_.ebo.id(), static_cast<GLsizeiptr>(gm.indices.size() * sizeof(u32)), gm.indices.data(), 0);
        glNamedBufferStorage(grassMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(grassMesh_.instanceCapacity * sizeof(GrassInstanceData)), nullptr, GL_DYNAMIC_STORAGE_BIT);

        glVertexArrayVertexBuffer(grassMesh_.vao.id(), 0, grassMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuGrassVertex)));
        glVertexArrayVertexBuffer(grassMesh_.vao.id(), 1, grassMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(GrassInstanceData)));
        glVertexArrayElementBuffer(grassMesh_.vao.id(), grassMesh_.ebo.id());

        glEnableVertexArrayAttrib(grassMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(grassMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuGrassVertex, pos)));
        glVertexArrayAttribBinding(grassMesh_.vao.id(), 0, 0);

        glEnableVertexArrayAttrib(grassMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(grassMesh_.vao.id(), 1, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuGrassVertex, uv)));
        glVertexArrayAttribBinding(grassMesh_.vao.id(), 1, 0);

        glVertexArrayBindingDivisor(grassMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(grassMesh_.vao.id(), 2);
        glVertexArrayAttribFormat(grassMesh_.vao.id(), 2, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, posAndScale)));
        glVertexArrayAttribBinding(grassMesh_.vao.id(), 2, 1);

        glEnableVertexArrayAttrib(grassMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(grassMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, heightYawVar)));
        glVertexArrayAttribBinding(grassMesh_.vao.id(), 3, 1);

        glEnableVertexArrayAttrib(grassMesh_.vao.id(), 4);
        glVertexArrayAttribFormat(grassMesh_.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, tintAndShade)));
        glVertexArrayAttribBinding(grassMesh_.vao.id(), 4, 1);

        glEnableVertexArrayAttrib(grassMesh_.vao.id(), 5);
        glVertexArrayAttribFormat(grassMesh_.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GrassInstanceData, waterFlow)));
        glVertexArrayAttribBinding(grassMesh_.vao.id(), 5, 1);
    }

    // 12-Species Freshwater & Saltwater Fish (7 Low-Poly Blockbench Archetypes + GPU Spine-Wag Instancing!)
    fishProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "fish.vert",
        assetsDir / "shaders" / "fish.frag");
    locFishViewProj_ = glGetUniformLocation(fishProgram_.id(), "u_ViewProj");
    locFishLightViewProj_ = glGetUniformLocation(fishProgram_.id(), "u_LightViewProj");
    locFishCameraPos_ = glGetUniformLocation(fishProgram_.id(), "u_CameraPos");
    locFishSunDir_ = glGetUniformLocation(fishProgram_.id(), "u_SunDir");
    locFishTimeSec_ = glGetUniformLocation(fishProgram_.id(), "u_TimeSec");
    locFishFogStart_ = glGetUniformLocation(fishProgram_.id(), "u_FogStart");
    locFishFogEnd_ = glGetUniformLocation(fishProgram_.id(), "u_FogEnd");
    fishSkyLocs_ = querySkyUniformLocs(fishProgram_.id());

    {
        std::vector<std::filesystem::path> fishTexPaths;
        fishTexPaths.reserve(kFishSpeciesCount);
        for (std::size_t si = 0U; si < kFishSpeciesCount; ++si) {
            const FishSpeciesDef& def = fishSpeciesDef(static_cast<FishSpecies>(si));
            fishTexPaths.push_back(assetsDir / "models" / "fish" / def.textureFile);
        }
        fishArrayTex_ = loadRgbaTexture2DArray(fishTexPaths, true);

        for (std::size_t ai = 0U; ai < kFishArchetypeCount; ++ai) {
            const std::filesystem::path modelPath =
                assetsDir / "models" / "fish" / fishArchetypeModelFile(static_cast<FishArchetype>(ai));
            const BbModelData bb = loadBbModel(modelPath);
            std::vector<BbVertex> verts;
            std::vector<u32> indices;
            for (const BbBone& bone : bb.bones) {
                const u32 baseVert = static_cast<u32>(verts.size());
                verts.insert(verts.end(), bone.vertices.begin(), bone.vertices.end());
                for (const u32 idx : bone.indices) {
                    indices.push_back(baseVert + idx);
                }
            }
            if (verts.empty() || indices.empty()) {
                continue;
            }
            InstancedTreeMesh& fm = fishArchetypeMeshes_[ai];
            fm.vao = gl::createVertexArray();
            fm.vbo = gl::createBuffer();
            fm.ebo = gl::createBuffer();
            fm.instanceVbo = gl::createBuffer();
            fm.instanceCapacity = 384U;
            fm.indexCount = static_cast<u32>(indices.size());

            glNamedBufferStorage(fm.vbo.id(), static_cast<GLsizeiptr>(verts.size() * sizeof(BbVertex)), verts.data(), 0);
            glNamedBufferStorage(fm.ebo.id(), static_cast<GLsizeiptr>(indices.size() * sizeof(u32)), indices.data(), 0);
            glNamedBufferStorage(fm.instanceVbo.id(), static_cast<GLsizeiptr>(fm.instanceCapacity * sizeof(FishRenderInstance)), nullptr, GL_DYNAMIC_STORAGE_BIT);

            glVertexArrayVertexBuffer(fm.vao.id(), 0, fm.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
            glVertexArrayVertexBuffer(fm.vao.id(), 1, fm.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(FishRenderInstance)));
            glVertexArrayElementBuffer(fm.vao.id(), fm.ebo.id());

            glEnableVertexArrayAttrib(fm.vao.id(), 0);
            glVertexArrayAttribFormat(fm.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
            glVertexArrayAttribBinding(fm.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(fm.vao.id(), 1);
            glVertexArrayAttribFormat(fm.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
            glVertexArrayAttribBinding(fm.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(fm.vao.id(), 2);
            glVertexArrayAttribFormat(fm.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
            glVertexArrayAttribBinding(fm.vao.id(), 2, 0);

            glVertexArrayBindingDivisor(fm.vao.id(), 1, 1);
            glEnableVertexArrayAttrib(fm.vao.id(), 3);
            glVertexArrayAttribFormat(fm.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FishRenderInstance, worldPosScale)));
            glVertexArrayAttribBinding(fm.vao.id(), 3, 1);

            glEnableVertexArrayAttrib(fm.vao.id(), 4);
            glVertexArrayAttribFormat(fm.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FishRenderInstance, yawPitchPhaseSpeed)));
            glVertexArrayAttribBinding(fm.vao.id(), 4, 1);

            glEnableVertexArrayAttrib(fm.vao.id(), 5);
            glVertexArrayAttribFormat(fm.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FishRenderInstance, speciesWagFlags)));
            glVertexArrayAttribBinding(fm.vao.id(), 5, 1);
        }
    }

    // 12-Species Multi-Biome Bird Ecosystem (6 Blockbench Archetypes, GPU Wing Kinematics)
    birdProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "bird.vert",
        assetsDir / "shaders" / "bird.frag");
    locBirdViewProj_ = glGetUniformLocation(birdProgram_.id(), "u_ViewProj");
    locBirdLightViewProj_ = glGetUniformLocation(birdProgram_.id(), "u_LightViewProj");
    locBirdCameraPos_ = glGetUniformLocation(birdProgram_.id(), "u_CameraPos");
    locBirdSunDir_ = glGetUniformLocation(birdProgram_.id(), "u_SunDir");
    locBirdNightVis_ = glGetUniformLocation(birdProgram_.id(), "u_NightVis");
    locBirdFogStart_ = glGetUniformLocation(birdProgram_.id(), "u_FogStart");
    locBirdFogEnd_ = glGetUniformLocation(birdProgram_.id(), "u_FogEnd");
    birdSkyLocs_ = querySkyUniformLocs(birdProgram_.id());

    {
        std::vector<std::filesystem::path> birdTexPaths;
        birdTexPaths.reserve(kBirdSpeciesCount);
        for (std::size_t si = 0U; si < kBirdSpeciesCount; ++si) {
            const BirdSpeciesDef& def = birdSpeciesDef(static_cast<BirdSpecies>(si));
            birdTexPaths.push_back(assetsDir / "models" / "birds" / def.textureFile);
        }
        birdArrayTex_ = loadRgbaTexture2DArray(birdTexPaths, true);

        for (std::size_t ai = 0U; ai < kBirdArchetypeCount; ++ai) {
            const std::filesystem::path modelPath =
                assetsDir / "models" / "birds" / birdArchetypeModelFile(static_cast<BirdArchetype>(ai));
            const BbModelData bb = loadBbModel(modelPath);
            std::vector<BbVertex> verts;
            std::vector<u32> indices;
            for (const BbBone& bone : bb.bones) {
                const u32 baseVert = static_cast<u32>(verts.size());
                verts.insert(verts.end(), bone.vertices.begin(), bone.vertices.end());
                for (const u32 idx : bone.indices) {
                    indices.push_back(baseVert + idx);
                }
            }
            if (verts.empty() || indices.empty()) {
                continue;
            }
            InstancedTreeMesh& bm = birdArchetypeMeshes_[ai];
            bm.vao = gl::createVertexArray();
            bm.vbo = gl::createBuffer();
            bm.ebo = gl::createBuffer();
            bm.instanceVbo = gl::createBuffer();
            bm.instanceCapacity = 192U;
            bm.indexCount = static_cast<u32>(indices.size());

            glNamedBufferStorage(bm.vbo.id(), static_cast<GLsizeiptr>(verts.size() * sizeof(BbVertex)), verts.data(), 0);
            glNamedBufferStorage(bm.ebo.id(), static_cast<GLsizeiptr>(indices.size() * sizeof(u32)), indices.data(), 0);
            glNamedBufferStorage(bm.instanceVbo.id(), static_cast<GLsizeiptr>(bm.instanceCapacity * sizeof(BirdRenderInstance)), nullptr, GL_DYNAMIC_STORAGE_BIT);

            glVertexArrayVertexBuffer(bm.vao.id(), 0, bm.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
            glVertexArrayVertexBuffer(bm.vao.id(), 1, bm.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(BirdRenderInstance)));
            glVertexArrayElementBuffer(bm.vao.id(), bm.ebo.id());

            glEnableVertexArrayAttrib(bm.vao.id(), 0);
            glVertexArrayAttribFormat(bm.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
            glVertexArrayAttribBinding(bm.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(bm.vao.id(), 1);
            glVertexArrayAttribFormat(bm.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
            glVertexArrayAttribBinding(bm.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(bm.vao.id(), 2);
            glVertexArrayAttribFormat(bm.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
            glVertexArrayAttribBinding(bm.vao.id(), 2, 0);

            glVertexArrayBindingDivisor(bm.vao.id(), 1, 1);
            glEnableVertexArrayAttrib(bm.vao.id(), 3);
            glVertexArrayAttribFormat(bm.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BirdRenderInstance, worldPosScale)));
            glVertexArrayAttribBinding(bm.vao.id(), 3, 1);

            glEnableVertexArrayAttrib(bm.vao.id(), 4);
            glVertexArrayAttribFormat(bm.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BirdRenderInstance, yawPitchRollPhase)));
            glVertexArrayAttribBinding(bm.vao.id(), 4, 1);

            glEnableVertexArrayAttrib(bm.vao.id(), 5);
            glVertexArrayAttribFormat(bm.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BirdRenderInstance, speciesPostureFlags)));
            glVertexArrayAttribBinding(bm.vao.id(), 5, 1);
        }
    }

    waterProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "water.vert",
        assetsDir / "shaders" / "water.frag");
    locWaterViewProj_ = glGetUniformLocation(waterProgram_.id(), "u_ViewProj");
    locWaterLightViewProj_ = glGetUniformLocation(waterProgram_.id(), "u_LightViewProj");
    locWaterTimeSec_ = glGetUniformLocation(waterProgram_.id(), "u_TimeSec");
    locWaterCameraPos_ = glGetUniformLocation(waterProgram_.id(), "u_CameraPos");
    locWaterSkyColor_ = -1;
    locWaterSunDir_ = glGetUniformLocation(waterProgram_.id(), "u_SunDir");
    locWaterFogStart_ = glGetUniformLocation(waterProgram_.id(), "u_FogStart");
    locWaterFogEnd_ = glGetUniformLocation(waterProgram_.id(), "u_FogEnd");
    locWaterWind_ = glGetUniformLocation(waterProgram_.id(), "u_WindDirAndSpeed");
    locWaterPlayerRing_ = glGetUniformLocation(waterProgram_.id(), "u_PlayerWaterRing");
    locWaterRippleCount_ = glGetUniformLocation(waterProgram_.id(), "u_WaterRippleCount");
    locWaterRipples_ = glGetUniformLocation(waterProgram_.id(), "u_WaterRipples[0]");
    waterSkyLocs_ = querySkyUniformLocs(waterProgram_.id());

    // Per-block 16x16 Pixel Paint Overlay shader (greedy merged quads with full sun/shadow/point lights/fog!)
    paintOverlayProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "paint_overlay.vert",
        assetsDir / "shaders" / "paint_overlay.frag");
    locPaintViewProj_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_ViewProj");
    locPaintLightViewProj_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_LightViewProj");
    locPaintSunDir_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_SunDir");
    locPaintCameraPos_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_CameraPos");
    locPaintTimeSec_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_TimeSec");
    locPaintFogStart_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_FogStart");
    locPaintFogEnd_ = glGetUniformLocation(paintOverlayProgram_.id(), "u_FogEnd");
    paintOverlaySkyLocs_ = querySkyUniformLocs(paintOverlayProgram_.id());

    // 2048x2048 OpenGL 4.6 DSA Directional Sun Shadow Map + Hardware PCF (pure depth-only opaque pass!)
    shadowBlockProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "shadow_block.vert",
        assetsDir / "shaders" / "shadow_opaque.frag");
    locShadowBlockLightVp_ = glGetUniformLocation(shadowBlockProgram_.id(), "u_LightViewProj");
    locShadowBlockModel_ = glGetUniformLocation(shadowBlockProgram_.id(), "u_Model");
    locShadowBlockIsFoliage_ = -1;

    shadowTreeProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "shadow_tree.vert",
        assetsDir / "shaders" / "shadow.frag");
    locShadowTreeLightVp_ = glGetUniformLocation(shadowTreeProgram_.id(), "u_LightViewProj");
    locShadowTreeTimeSec_ = glGetUniformLocation(shadowTreeProgram_.id(), "u_TimeSec");
    locShadowTreeIsFoliage_ = glGetUniformLocation(shadowTreeProgram_.id(), "u_IsFoliage");
    locShadowTreeWind_ = glGetUniformLocation(shadowTreeProgram_.id(), "u_WindDirAndSpeed");
    locShadowTreeSeasonParams_ = glGetUniformLocation(shadowTreeProgram_.id(), "u_SeasonParams");

    shadowGrassProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "shadow_grass.vert",
        assetsDir / "shaders" / "shadow_grass.frag");
    locShadowGrassLightVp_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_LightViewProj");
    locShadowGrassTimeSec_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_TimeSec");
    locShadowGrassCameraPos_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_CameraPos");
    locShadowGrassFadeStart_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_GrassFadeStart");
    locShadowGrassFadeEnd_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_GrassFadeEnd");
    locShadowGrassPlayerBend_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_PlayerBendPos");

    shadowFbo_ = gl::createFramebuffer();
    recreateShadowMap(shadowMapSize_);

    // Setup instanced branch VAO
    {
        const BranchUnitMesh bm = buildBranchUnitMesh();
        branchMesh_.vao = gl::createVertexArray();
        branchMesh_.vbo = gl::createBuffer();
        branchMesh_.ebo = gl::createBuffer();
        branchMesh_.instanceVbo = gl::createBuffer();
        branchMesh_.instanceCapacity = 8192U;
        branchMesh_.indexCount = static_cast<u32>(bm.indices.size());

        glNamedBufferStorage(branchMesh_.vbo.id(), static_cast<GLsizeiptr>(bm.vertices.size() * sizeof(CpuBranchVertex)), bm.vertices.data(), 0);
        glNamedBufferStorage(branchMesh_.ebo.id(), static_cast<GLsizeiptr>(bm.indices.size() * sizeof(u32)), bm.indices.data(), 0);
        glNamedBufferStorage(branchMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(branchMesh_.instanceCapacity * sizeof(BranchInstanceData)), nullptr, GL_DYNAMIC_STORAGE_BIT);

        glVertexArrayVertexBuffer(branchMesh_.vao.id(), 0, branchMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuBranchVertex)));
        glVertexArrayVertexBuffer(branchMesh_.vao.id(), 1, branchMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(BranchInstanceData)));
        glVertexArrayElementBuffer(branchMesh_.vao.id(), branchMesh_.ebo.id());

        glEnableVertexArrayAttrib(branchMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(branchMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuBranchVertex, pos)));
        glVertexArrayAttribBinding(branchMesh_.vao.id(), 0, 0);

        glEnableVertexArrayAttrib(branchMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(branchMesh_.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuBranchVertex, normal)));
        glVertexArrayAttribBinding(branchMesh_.vao.id(), 1, 0);

        glVertexArrayBindingDivisor(branchMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(branchMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(branchMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BranchInstanceData, startAndR0)));
        glVertexArrayAttribBinding(branchMesh_.vao.id(), 3, 1);

        glEnableVertexArrayAttrib(branchMesh_.vao.id(), 4);
        glVertexArrayAttribFormat(branchMesh_.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BranchInstanceData, endAndR1)));
        glVertexArrayAttribBinding(branchMesh_.vao.id(), 4, 1);

        glEnableVertexArrayAttrib(branchMesh_.vao.id(), 5);
        glVertexArrayAttribFormat(branchMesh_.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BranchInstanceData, barkColorAndPhase)));
        glVertexArrayAttribBinding(branchMesh_.vao.id(), 5, 1);

        // Dedicated Shadow-Pass Branch VAO/VBO (zero GPU-CPU buffer contention with main pass!)
        shadowBranchMesh_.vao = gl::createVertexArray();
        shadowBranchMesh_.instanceVbo = gl::createBuffer();
        shadowBranchMesh_.instanceCapacity = 8192U;
        shadowBranchMesh_.indexCount = branchMesh_.indexCount;
        glNamedBufferStorage(shadowBranchMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(shadowBranchMesh_.instanceCapacity * sizeof(BranchInstanceData)), nullptr, GL_DYNAMIC_STORAGE_BIT);
        glVertexArrayVertexBuffer(shadowBranchMesh_.vao.id(), 0, branchMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuBranchVertex)));
        glVertexArrayVertexBuffer(shadowBranchMesh_.vao.id(), 1, shadowBranchMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(BranchInstanceData)));
        glVertexArrayElementBuffer(shadowBranchMesh_.vao.id(), branchMesh_.ebo.id());
        glEnableVertexArrayAttrib(shadowBranchMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(shadowBranchMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuBranchVertex, pos)));
        glVertexArrayAttribBinding(shadowBranchMesh_.vao.id(), 0, 0);
        glEnableVertexArrayAttrib(shadowBranchMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(shadowBranchMesh_.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuBranchVertex, normal)));
        glVertexArrayAttribBinding(shadowBranchMesh_.vao.id(), 1, 0);
        glVertexArrayBindingDivisor(shadowBranchMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(shadowBranchMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(shadowBranchMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BranchInstanceData, startAndR0)));
        glVertexArrayAttribBinding(shadowBranchMesh_.vao.id(), 3, 1);
        glEnableVertexArrayAttrib(shadowBranchMesh_.vao.id(), 4);
        glVertexArrayAttribFormat(shadowBranchMesh_.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BranchInstanceData, endAndR1)));
        glVertexArrayAttribBinding(shadowBranchMesh_.vao.id(), 4, 1);
        glEnableVertexArrayAttrib(shadowBranchMesh_.vao.id(), 5);
        glVertexArrayAttribFormat(shadowBranchMesh_.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BranchInstanceData, barkColorAndPhase)));
        glVertexArrayAttribBinding(shadowBranchMesh_.vao.id(), 5, 1);
    }

    // Setup instanced foliage VAO
    {
        const FoliageUnitMesh fm = buildFoliageCrossMesh();
        foliageMesh_.vao = gl::createVertexArray();
        foliageMesh_.vbo = gl::createBuffer();
        foliageMesh_.ebo = gl::createBuffer();
        foliageMesh_.instanceVbo = gl::createBuffer();
        foliageMesh_.instanceCapacity = 16384U;
        foliageMesh_.indexCount = static_cast<u32>(fm.indices.size());

        glNamedBufferStorage(foliageMesh_.vbo.id(), static_cast<GLsizeiptr>(fm.vertices.size() * sizeof(CpuFoliageVertex)), fm.vertices.data(), 0);
        glNamedBufferStorage(foliageMesh_.ebo.id(), static_cast<GLsizeiptr>(fm.indices.size() * sizeof(u32)), fm.indices.data(), 0);
        glNamedBufferStorage(foliageMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(foliageMesh_.instanceCapacity * sizeof(FoliageInstanceData)), nullptr, GL_DYNAMIC_STORAGE_BIT);

        glVertexArrayVertexBuffer(foliageMesh_.vao.id(), 0, foliageMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuFoliageVertex)));
        glVertexArrayVertexBuffer(foliageMesh_.vao.id(), 1, foliageMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(FoliageInstanceData)));
        glVertexArrayElementBuffer(foliageMesh_.vao.id(), foliageMesh_.ebo.id());

        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuFoliageVertex, pos)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 0, 0);

        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 1, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuFoliageVertex, uv)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 1, 0);

        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 2);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 2, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuFoliageVertex, normal)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 2, 0);

        glVertexArrayBindingDivisor(foliageMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, centerAndRadius)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 3, 1);

        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 4);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, crownAndRot)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 4, 1);

        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 5);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, tintAndShade)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 5, 1);

        glEnableVertexArrayAttrib(foliageMesh_.vao.id(), 6);
        glVertexArrayAttribFormat(foliageMesh_.vao.id(), 6, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, phaseLayerVar)));
        glVertexArrayAttribBinding(foliageMesh_.vao.id(), 6, 1);

        // Dedicated Shadow-Pass Foliage VAO/VBO (zero GPU-CPU buffer contention with main pass!)
        shadowFoliageMesh_.vao = gl::createVertexArray();
        shadowFoliageMesh_.instanceVbo = gl::createBuffer();
        shadowFoliageMesh_.instanceCapacity = 16384U;
        shadowFoliageMesh_.indexCount = foliageMesh_.indexCount;
        glNamedBufferStorage(shadowFoliageMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(shadowFoliageMesh_.instanceCapacity * sizeof(FoliageInstanceData)), nullptr, GL_DYNAMIC_STORAGE_BIT);
        glVertexArrayVertexBuffer(shadowFoliageMesh_.vao.id(), 0, foliageMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuFoliageVertex)));
        glVertexArrayVertexBuffer(shadowFoliageMesh_.vao.id(), 1, shadowFoliageMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(FoliageInstanceData)));
        glVertexArrayElementBuffer(shadowFoliageMesh_.vao.id(), foliageMesh_.ebo.id());
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuFoliageVertex, pos)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 0, 0);
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 1, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuFoliageVertex, uv)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 1, 0);
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 2);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 2, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuFoliageVertex, normal)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 2, 0);
        glVertexArrayBindingDivisor(shadowFoliageMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, centerAndRadius)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 3, 1);
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 4);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, crownAndRot)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 4, 1);
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 5);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, tintAndShade)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 5, 1);
        glEnableVertexArrayAttrib(shadowFoliageMesh_.vao.id(), 6);
        glVertexArrayAttribFormat(shadowFoliageMesh_.vao.id(), 6, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(FoliageInstanceData, phaseLayerVar)));
        glVertexArrayAttribBinding(shadowFoliageMesh_.vao.id(), 6, 1);
    }

    uiProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "ui.vert",
        assetsDir / "shaders" / "ui.frag");
    locUiViewport_ = glGetUniformLocation(uiProgram_.id(), "u_Viewport");

    uiVao_ = gl::createVertexArray();
    uiVbo_ = gl::createBuffer();
    uiVboCapacity_ = 32768U;
    glNamedBufferStorage(
        uiVbo_.id(),
        static_cast<GLsizeiptr>(uiVboCapacity_ * sizeof(UiVertex)),
        nullptr,
        GL_DYNAMIC_STORAGE_BIT);
    glVertexArrayVertexBuffer(uiVao_.id(), 0, uiVbo_.id(), 0, static_cast<GLsizei>(sizeof(UiVertex)));

    glEnableVertexArrayAttrib(uiVao_.id(), 0);
    glVertexArrayAttribFormat(uiVao_.id(), 0, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(UiVertex, pos)));
    glVertexArrayAttribBinding(uiVao_.id(), 0, 0);

    glEnableVertexArrayAttrib(uiVao_.id(), 1);
    glVertexArrayAttribFormat(uiVao_.id(), 1, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(UiVertex, color)));
    glVertexArrayAttribBinding(uiVao_.id(), 1, 0);

    glEnableVertexArrayAttrib(uiVao_.id(), 2);
    glVertexArrayAttribFormat(uiVao_.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(UiVertex, uv)));
    glVertexArrayAttribBinding(uiVao_.id(), 2, 0);

    // 3D shape-aware block selection wireframe box (12 edges = 24 vertices in unit [0..1]^3 space)
    outlineProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "outline.vert",
        assetsDir / "shaders" / "outline.frag");
    locOutlineViewProj_ = glGetUniformLocation(outlineProgram_.id(), "u_ViewProj");
    locOutlineBoxMin_ = glGetUniformLocation(outlineProgram_.id(), "u_BoxMin");
    locOutlineBoxMax_ = glGetUniformLocation(outlineProgram_.id(), "u_BoxMax");
    locOutlineColor_ = glGetUniformLocation(outlineProgram_.id(), "u_Color");

    constexpr std::array<glm::vec3, 24> kUnitBoxEdges{{
        // Bottom loop (y = 0)
        {0, 0, 0}, {1, 0, 0},  {1, 0, 0}, {1, 0, 1},
        {1, 0, 1}, {0, 0, 1},  {0, 0, 1}, {0, 0, 0},
        // Top loop (y = 1)
        {0, 1, 0}, {1, 1, 0},  {1, 1, 0}, {1, 1, 1},
        {1, 1, 1}, {0, 1, 1},  {0, 1, 1}, {0, 1, 0},
        // Vertical pillars
        {0, 0, 0}, {0, 1, 0},  {1, 0, 0}, {1, 1, 0},
        {1, 0, 1}, {1, 1, 1},  {0, 0, 1}, {0, 1, 1},
    }};
    outlineVao_ = gl::createVertexArray();
    outlineVbo_ = gl::createBuffer();
    glNamedBufferStorage(
        outlineVbo_.id(),
        static_cast<GLsizeiptr>(kUnitBoxEdges.size() * sizeof(glm::vec3)),
        kUnitBoxEdges.data(),
        0);
    glVertexArrayVertexBuffer(outlineVao_.id(), 0, outlineVbo_.id(), 0, static_cast<GLsizei>(sizeof(glm::vec3)));
    glEnableVertexArrayAttrib(outlineVao_.id(), 0);
    glVertexArrayAttribFormat(outlineVao_.id(), 0, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(outlineVao_.id(), 0, 0);

    // 3D colored debug line renderer (Wind Vector Field overlay)
    debugLineProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "debug_line.vert",
        assetsDir / "shaders" / "debug_line.frag");
    locDebugLineViewProj_ = glGetUniformLocation(debugLineProgram_.id(), "u_ViewProj");

    debugLineVao_ = gl::createVertexArray();
    debugLineVbo_ = gl::createBuffer();
    debugLineCapacity_ = 32768U;
    glNamedBufferStorage(
        debugLineVbo_.id(),
        static_cast<GLsizeiptr>(debugLineCapacity_ * sizeof(DebugLineVertex)),
        nullptr,
        GL_DYNAMIC_STORAGE_BIT);
    glVertexArrayVertexBuffer(
        debugLineVao_.id(), 0, debugLineVbo_.id(), 0, static_cast<GLsizei>(sizeof(DebugLineVertex)));
    glEnableVertexArrayAttrib(debugLineVao_.id(), 0);
    glVertexArrayAttribFormat(
        debugLineVao_.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(DebugLineVertex, pos)));
    glVertexArrayAttribBinding(debugLineVao_.id(), 0, 0);
    glEnableVertexArrayAttrib(debugLineVao_.id(), 1);
    glVertexArrayAttribFormat(
        debugLineVao_.id(), 1, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(DebugLineVertex, color)));
    glVertexArrayAttribBinding(debugLineVao_.id(), 1, 0);

    // 3D volumetric translucent voxel heatmap renderer (1 instanced draw call!)
    thermalCubeProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "thermal_cube.vert",
        assetsDir / "shaders" / "thermal_cube.frag");
    locThermalCubeViewProj_ = glGetUniformLocation(thermalCubeProgram_.id(), "u_ViewProj");
    {
        const BranchUnitMesh cm = buildUnitCubeMesh();
        thermalCubeMesh_.vao = gl::createVertexArray();
        thermalCubeMesh_.vbo = gl::createBuffer();
        thermalCubeMesh_.ebo = gl::createBuffer();
        thermalCubeMesh_.instanceVbo = gl::createBuffer();
        thermalCubeMesh_.instanceCapacity = 16384U;
        thermalCubeMesh_.indexCount = static_cast<u32>(cm.indices.size());

        glNamedBufferStorage(thermalCubeMesh_.vbo.id(), static_cast<GLsizeiptr>(cm.vertices.size() * sizeof(CpuBranchVertex)), cm.vertices.data(), 0);
        glNamedBufferStorage(thermalCubeMesh_.ebo.id(), static_cast<GLsizeiptr>(cm.indices.size() * sizeof(u32)), cm.indices.data(), 0);
        glNamedBufferStorage(thermalCubeMesh_.instanceVbo.id(), static_cast<GLsizeiptr>(thermalCubeMesh_.instanceCapacity * sizeof(ThermalCubeInstance)), nullptr, GL_DYNAMIC_STORAGE_BIT);

        glVertexArrayVertexBuffer(thermalCubeMesh_.vao.id(), 0, thermalCubeMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuBranchVertex)));
        glVertexArrayVertexBuffer(thermalCubeMesh_.vao.id(), 1, thermalCubeMesh_.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(ThermalCubeInstance)));
        glVertexArrayElementBuffer(thermalCubeMesh_.vao.id(), thermalCubeMesh_.ebo.id());

        glEnableVertexArrayAttrib(thermalCubeMesh_.vao.id(), 0);
        glVertexArrayAttribFormat(thermalCubeMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuBranchVertex, pos)));
        glVertexArrayAttribBinding(thermalCubeMesh_.vao.id(), 0, 0);

        glEnableVertexArrayAttrib(thermalCubeMesh_.vao.id(), 1);
        glVertexArrayAttribFormat(thermalCubeMesh_.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuBranchVertex, normal)));
        glVertexArrayAttribBinding(thermalCubeMesh_.vao.id(), 1, 0);

        glVertexArrayBindingDivisor(thermalCubeMesh_.vao.id(), 1, 1);
        glEnableVertexArrayAttrib(thermalCubeMesh_.vao.id(), 2);
        glVertexArrayAttribFormat(thermalCubeMesh_.vao.id(), 2, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ThermalCubeInstance, posAndScale)));
        glVertexArrayAttribBinding(thermalCubeMesh_.vao.id(), 2, 1);

        glEnableVertexArrayAttrib(thermalCubeMesh_.vao.id(), 3);
        glVertexArrayAttribFormat(thermalCubeMesh_.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ThermalCubeInstance, colorAndAlpha)));
        glVertexArrayAttribBinding(thermalCubeMesh_.vao.id(), 3, 1);
    }

    // 3D Blockbench Prop renderer (Campfires, Firewood Logs & Articulated Player Rig)
    propProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "prop.vert",
        assetsDir / "shaders" / "prop.frag");
    locPropViewProj_ = glGetUniformLocation(propProgram_.id(), "u_ViewProj");
    locPropLightViewProj_ = glGetUniformLocation(propProgram_.id(), "u_LightViewProj");
    locPropModel_ = glGetUniformLocation(propProgram_.id(), "u_Model");
    locPropSunDir_ = glGetUniformLocation(propProgram_.id(), "u_SunDir");
    locPropCameraPos_ = glGetUniformLocation(propProgram_.id(), "u_CameraPos");
    locPropFogStart_ = glGetUniformLocation(propProgram_.id(), "u_FogStart");
    locPropFogEnd_ = glGetUniformLocation(propProgram_.id(), "u_FogEnd");
    locPropTimeSec_ = glGetUniformLocation(propProgram_.id(), "u_TimeSec");
    locPropLit_ = glGetUniformLocation(propProgram_.id(), "u_Lit");
    locPropCharAmount_ = glGetUniformLocation(propProgram_.id(), "u_CharAmount");
    locPropGhostAlpha_ = glGetUniformLocation(propProgram_.id(), "u_GhostAlpha");
    locPropTintColor_ = glGetUniformLocation(propProgram_.id(), "u_TintColor");
    propSkyLocs_ = querySkyUniformLocs(propProgram_.id());

    const std::filesystem::path campfirePngPath = assetsDir / "models" / "campfire_unlit.png";
    if (std::filesystem::exists(campfirePngPath)) {
        campfireTex_ = loadRgbaTexture2D(campfirePngPath, true);
        const std::array<std::filesystem::path, 3> stagePaths{{
            assetsDir / "models" / "campfire_unlit.obj",
            assetsDir / "models" / "campfire_low.obj",
            assetsDir / "models" / "campfire_empty.obj",
        }};
        for (std::size_t s = 0; s < stagePaths.size(); ++s) {
            if (!std::filesystem::exists(stagePaths[s])) {
                continue;
            }
            const PropCpuMesh cfMesh = loadObjPropMesh(stagePaths[s]);
            if (cfMesh.vertices.empty() || cfMesh.indices.empty()) {
                continue;
            }
            PropGpuMesh& dst = campfireMeshes_[s];
            dst.vao = gl::createVertexArray();
            dst.vbo = gl::createBuffer();
            dst.ebo = gl::createBuffer();
            dst.indexCount = static_cast<u32>(cfMesh.indices.size());

            glNamedBufferStorage(
                dst.vbo.id(),
                static_cast<GLsizeiptr>(cfMesh.vertices.size() * sizeof(CpuPropVertex)),
                cfMesh.vertices.data(),
                0);
            glNamedBufferStorage(
                dst.ebo.id(),
                static_cast<GLsizeiptr>(cfMesh.indices.size() * sizeof(u32)),
                cfMesh.indices.data(),
                0);
            glVertexArrayVertexBuffer(dst.vao.id(), 0, dst.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuPropVertex)));
            glVertexArrayElementBuffer(dst.vao.id(), dst.ebo.id());

            glEnableVertexArrayAttrib(dst.vao.id(), 0);
            glVertexArrayAttribFormat(dst.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuPropVertex, pos)));
            glVertexArrayAttribBinding(dst.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(dst.vao.id(), 1);
            glVertexArrayAttribFormat(dst.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuPropVertex, normal)));
            glVertexArrayAttribBinding(dst.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(dst.vao.id(), 2);
            glVertexArrayAttribFormat(dst.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuPropVertex, uv)));
            glVertexArrayAttribBinding(dst.vao.id(), 2, 0);
        }
    }

    // Load Blockbench Firewood Log prop mesh & 3 wood-species textures (Oak, Pine, Birch)
    const std::filesystem::path firewoodObjPath = assetsDir / "models" / "firewood_log.obj";
    if (std::filesystem::exists(firewoodObjPath)) {
        const PropCpuMesh fwMesh = loadObjPropMesh(firewoodObjPath);
        if (!fwMesh.vertices.empty() && !fwMesh.indices.empty()) {
            firewoodMesh_.vao = gl::createVertexArray();
            firewoodMesh_.vbo = gl::createBuffer();
            firewoodMesh_.ebo = gl::createBuffer();
            firewoodMesh_.indexCount = static_cast<u32>(fwMesh.indices.size());

            glNamedBufferStorage(
                firewoodMesh_.vbo.id(),
                static_cast<GLsizeiptr>(fwMesh.vertices.size() * sizeof(CpuPropVertex)),
                fwMesh.vertices.data(),
                0);
            glNamedBufferStorage(
                firewoodMesh_.ebo.id(),
                static_cast<GLsizeiptr>(fwMesh.indices.size() * sizeof(u32)),
                fwMesh.indices.data(),
                0);
            glVertexArrayVertexBuffer(firewoodMesh_.vao.id(), 0, firewoodMesh_.vbo.id(), 0, static_cast<GLsizei>(sizeof(CpuPropVertex)));
            glVertexArrayElementBuffer(firewoodMesh_.vao.id(), firewoodMesh_.ebo.id());

            glEnableVertexArrayAttrib(firewoodMesh_.vao.id(), 0);
            glVertexArrayAttribFormat(firewoodMesh_.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuPropVertex, pos)));
            glVertexArrayAttribBinding(firewoodMesh_.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(firewoodMesh_.vao.id(), 1);
            glVertexArrayAttribFormat(firewoodMesh_.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuPropVertex, normal)));
            glVertexArrayAttribBinding(firewoodMesh_.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(firewoodMesh_.vao.id(), 2);
            glVertexArrayAttribFormat(firewoodMesh_.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(CpuPropVertex, uv)));
            glVertexArrayAttribBinding(firewoodMesh_.vao.id(), 2, 0);
        }
        const std::array<std::filesystem::path, 10> fwTexPaths{{
            assetsDir / "models" / "firewood_oak.png",
            assetsDir / "models" / "firewood_pine.png",
            assetsDir / "models" / "firewood_birch.png",
            assetsDir / "models" / "firewood_maple.png",
            assetsDir / "models" / "firewood_sakura.png",
            assetsDir / "models" / "firewood_acacia.png",
            assetsDir / "models" / "firewood_willow.png",
            assetsDir / "models" / "firewood_redwood.png",
            assetsDir / "models" / "firewood_cypress.png",
            assetsDir / "models" / "firewood_deadwood.png",
        }};
        for (std::size_t s = 0; s < fwTexPaths.size(); ++s) {
            if (std::filesystem::exists(fwTexPaths[s])) {
                firewoodTextures_[s] = loadRgbaTexture2D(fwTexPaths[s], true);
            }
        }
    }

    // Load Blockbench Articulated Player Rigs (Male + Female sharing 12 bones, 21 animations & 64x64 UV!)
    auto uploadPlayerRigMeshes = [](const BbModelData& mdl, std::vector<PropGpuMesh>& outMeshes) {
        outMeshes.clear();
        outMeshes.resize(mdl.bones.size());
        for (std::size_t bi = 0; bi < mdl.bones.size(); ++bi) {
            const BbBone& bone = mdl.bones[bi];
            if (bone.vertices.empty() || bone.indices.empty()) {
                continue;
            }
            PropGpuMesh& dst = outMeshes[bi];
            dst.vao = gl::createVertexArray();
            dst.vbo = gl::createBuffer();
            dst.ebo = gl::createBuffer();
            dst.indexCount = static_cast<u32>(bone.indices.size());

            glNamedBufferStorage(
                dst.vbo.id(),
                static_cast<GLsizeiptr>(bone.vertices.size() * sizeof(BbVertex)),
                bone.vertices.data(),
                0);
            glNamedBufferStorage(
                dst.ebo.id(),
                static_cast<GLsizeiptr>(bone.indices.size() * sizeof(u32)),
                bone.indices.data(),
                0);
            glVertexArrayVertexBuffer(dst.vao.id(), 0, dst.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
            glVertexArrayElementBuffer(dst.vao.id(), dst.ebo.id());

            glEnableVertexArrayAttrib(dst.vao.id(), 0);
            glVertexArrayAttribFormat(dst.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
            glVertexArrayAttribBinding(dst.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(dst.vao.id(), 1);
            glVertexArrayAttribFormat(dst.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
            glVertexArrayAttribBinding(dst.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(dst.vao.id(), 2);
            glVertexArrayAttribFormat(dst.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
            glVertexArrayAttribBinding(dst.vao.id(), 2, 0);
        }
    };

    const std::filesystem::path playerModelPath = assetsDir / "models" / "player.bbmodel";
    const std::filesystem::path playerFemaleModelPath = assetsDir / "models" / "player_female.bbmodel";
    const std::filesystem::path playerTexPath = assetsDir / "models" / "player.png";
    if (std::filesystem::exists(playerModelPath) && std::filesystem::exists(playerTexPath)) {
        playerTex_ = loadRgbaTexture2D(playerTexPath, true);
        playerModel_ = loadBbModel(playerModelPath);
        uploadPlayerRigMeshes(playerModel_, playerBoneMeshes_);
        playerBoneMatrices_.resize(playerModel_.bones.size(), glm::mat4{1.0f});
    }
    if (std::filesystem::exists(playerFemaleModelPath)) {
        playerFemaleModel_ = loadBbModel(playerFemaleModelPath);
        uploadPlayerRigMeshes(playerFemaleModel_, playerFemaleBoneMeshes_);
        if (playerFemaleModel_.bones.size() > playerBoneMatrices_.size()) {
            playerBoneMatrices_.resize(playerFemaleModel_.bones.size(), glm::mat4{1.0f});
        }
    }

    // Load 8 Attachable 3D Low-Poly Hairstyles (assets/models/hair/hair_1..8.bbmodel + hair_tex.png)
    {
        const std::filesystem::path hairDir = assetsDir / "models" / "hair";
        const std::filesystem::path hairTexPath = hairDir / "hair_tex.png";
        if (std::filesystem::exists(hairTexPath)) {
            hairTex_ = loadRgbaTexture2D(hairTexPath, true);
        }
        for (u8 hi = 1U; hi < kHairStyleCount; ++hi) {
            const std::filesystem::path hp = hairDir / ("hair_" + std::to_string(hi) + ".bbmodel");
            if (!std::filesystem::exists(hp)) {
                continue;
            }
            const BbModelData hmdl = loadBbModel(hp);
            const i32 bi = hmdl.findBone("hair");
            if (bi >= 0) {
                const BbBone& bone = hmdl.bones[static_cast<std::size_t>(bi)];
                if (!bone.vertices.empty() && !bone.indices.empty()) {
                    PropGpuMesh& dst = hairMeshes_[hi];
                    dst.vao = gl::createVertexArray();
                    dst.vbo = gl::createBuffer();
                    dst.ebo = gl::createBuffer();
                    dst.indexCount = static_cast<u32>(bone.indices.size());
                    glNamedBufferStorage(dst.vbo.id(), static_cast<GLsizeiptr>(bone.vertices.size() * sizeof(BbVertex)), bone.vertices.data(), 0);
                    glNamedBufferStorage(dst.ebo.id(), static_cast<GLsizeiptr>(bone.indices.size() * sizeof(u32)), bone.indices.data(), 0);
                    glVertexArrayVertexBuffer(dst.vao.id(), 0, dst.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
                    glVertexArrayElementBuffer(dst.vao.id(), dst.ebo.id());
                    glEnableVertexArrayAttrib(dst.vao.id(), 0);
                    glVertexArrayAttribFormat(dst.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
                    glVertexArrayAttribBinding(dst.vao.id(), 0, 0);
                    glEnableVertexArrayAttrib(dst.vao.id(), 1);
                    glVertexArrayAttribFormat(dst.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
                    glVertexArrayAttribBinding(dst.vao.id(), 1, 0);
                    glEnableVertexArrayAttrib(dst.vao.id(), 2);
                    glVertexArrayAttribFormat(dst.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
                    glVertexArrayAttribBinding(dst.vao.id(), 2, 0);
                }
            }
        }
    }

    // Load Blockbench Articulated Skeleton Warrior Rig (assets/models/skeleton.bbmodel + skeleton.png)
    const std::filesystem::path skelModelPath = assetsDir / "models" / "skeleton.bbmodel";
    const std::filesystem::path skelTexPath = assetsDir / "models" / "skeleton.png";
    if (std::filesystem::exists(skelModelPath) && std::filesystem::exists(skelTexPath)) {
        skeletonTex_ = loadRgbaTexture2D(skelTexPath, true);
        skeletonModel_ = loadBbModel(skelModelPath);
        skeletonBoneMeshes_.resize(skeletonModel_.bones.size());
        skeletonBoneLocalCenter_.assign(skeletonModel_.bones.size(), glm::vec3{0.0f});
        skeletonBoneLocalHalfExtents_.assign(skeletonModel_.bones.size(), glm::vec3{0.06f});
        skeletonBoneMatrices_.resize(skeletonModel_.bones.size(), glm::mat4{1.0f});
        for (std::size_t bi = 0; bi < skeletonModel_.bones.size(); ++bi) {
            const BbBone& bone = skeletonModel_.bones[bi];
            if (bone.vertices.empty() || bone.indices.empty()) {
                continue;
            }
            glm::vec3 bMin{1e9f};
            glm::vec3 bMax{-1e9f};
            for (const BbVertex& v : bone.vertices) {
                bMin = glm::min(bMin, v.pos);
                bMax = glm::max(bMax, v.pos);
            }
            skeletonBoneLocalCenter_[bi] = 0.5f * (bMin + bMax);
            skeletonBoneLocalHalfExtents_[bi] = glm::max(0.5f * (bMax - bMin), glm::vec3{0.025f});
            PropGpuMesh& dst = skeletonBoneMeshes_[bi];
            dst.vao = gl::createVertexArray();
            dst.vbo = gl::createBuffer();
            dst.ebo = gl::createBuffer();
            dst.indexCount = static_cast<u32>(bone.indices.size());

            glNamedBufferStorage(
                dst.vbo.id(),
                static_cast<GLsizeiptr>(bone.vertices.size() * sizeof(BbVertex)),
                bone.vertices.data(),
                0);
            glNamedBufferStorage(
                dst.ebo.id(),
                static_cast<GLsizeiptr>(bone.indices.size() * sizeof(u32)),
                bone.indices.data(),
                0);
            glVertexArrayVertexBuffer(dst.vao.id(), 0, dst.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
            glVertexArrayElementBuffer(dst.vao.id(), dst.ebo.id());

            glEnableVertexArrayAttrib(dst.vao.id(), 0);
            glVertexArrayAttribFormat(dst.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
            glVertexArrayAttribBinding(dst.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(dst.vao.id(), 1);
            glVertexArrayAttribFormat(dst.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
            glVertexArrayAttribBinding(dst.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(dst.vao.id(), 2);
            glVertexArrayAttribFormat(dst.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
            glVertexArrayAttribBinding(dst.vao.id(), 2, 0);
        }
    }

    // 1x1 crisp white texture + Load all 7 Blockbench Tool Models (assets/models/tools/*.bbmodel)
    // Each .bbmodel has 2 groups: "handle" (warm wood) and "blade" (dynamically tinted by MetalType!).
    {
        whiteTex_ = gl::createTexture(GL_TEXTURE_2D);
        glTextureStorage2D(whiteTex_.id(), 1, GL_RGBA8, 1, 1);
        const u8 whitePx[4]{255U, 255U, 255U, 255U};
        glTextureSubImage2D(whiteTex_.id(), 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
        glTextureParameteri(whiteTex_.id(), GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTextureParameteri(whiteTex_.id(), GL_TEXTURE_MAG_FILTER, GL_NEAREST);

        auto uploadBoneMesh = [](const std::vector<BbVertex>& verts, const std::vector<u32>& indices) -> PropGpuMesh {
            PropGpuMesh m{};
            if (verts.empty() || indices.empty()) {
                return m;
            }
            m.vao = gl::createVertexArray();
            m.vbo = gl::createBuffer();
            m.ebo = gl::createBuffer();
            m.indexCount = static_cast<u32>(indices.size());
            glNamedBufferStorage(m.vbo.id(), static_cast<GLsizeiptr>(verts.size() * sizeof(BbVertex)), verts.data(), 0);
            glNamedBufferStorage(m.ebo.id(), static_cast<GLsizeiptr>(indices.size() * sizeof(u32)), indices.data(), 0);
            glVertexArrayVertexBuffer(m.vao.id(), 0, m.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
            glVertexArrayElementBuffer(m.vao.id(), m.ebo.id());
            glEnableVertexArrayAttrib(m.vao.id(), 0);
            glVertexArrayAttribFormat(m.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
            glVertexArrayAttribBinding(m.vao.id(), 0, 0);
            glEnableVertexArrayAttrib(m.vao.id(), 1);
            glVertexArrayAttribFormat(m.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
            glVertexArrayAttribBinding(m.vao.id(), 1, 0);
            glEnableVertexArrayAttrib(m.vao.id(), 2);
            glVertexArrayAttribFormat(m.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
            glVertexArrayAttribBinding(m.vao.id(), 2, 0);
            return m;
        };

        const std::array<std::pair<ToolKind, const char*>, 13> kToolFiles{{
            {ToolKind::FlintKnife,    "flint_knife.bbmodel"},
            {ToolKind::FlintAxe,      "flint_axe.bbmodel"},
            {ToolKind::MetalAxe,      "metal_axe.bbmodel"},
            {ToolKind::MetalPickaxe,  "metal_pickaxe.bbmodel"},
            {ToolKind::MetalShovel,   "metal_shovel.bbmodel"},
            {ToolKind::MetalHoe,      "metal_hoe.bbmodel"},
            {ToolKind::MetalSword,    "metal_sword.bbmodel"},
            {ToolKind::Firestarter,   "firestarter.bbmodel"},
            {ToolKind::FlintAndSteel, "flint_and_steel.bbmodel"},
            {ToolKind::TorchUnlit,    "torch.bbmodel"},
            {ToolKind::TorchLit,      "torch.bbmodel"},
            {ToolKind::RawFish,       "raw_fish.bbmodel"},
            {ToolKind::Paintbrush,    "paintbrush.bbmodel"},
        }};

        const std::filesystem::path toolsDir = assetsDir / "models" / "tools";
        for (const auto& [kind, fname] : kToolFiles) {
            const std::filesystem::path p = toolsDir / fname;
            if (!std::filesystem::exists(p)) {
                continue;
            }
            const BbModelData mdl = loadBbModel(p);
            const std::size_t idx = static_cast<std::size_t>(kind);
            if (idx >= toolModels_.size()) {
                continue;
            }
            glm::vec3 bMin{1e9f};
            glm::vec3 bMax{-1e9f};
            bool anyVert = false;
            for (const BbBone& bone : mdl.bones) {
                for (const BbVertex& v : bone.vertices) {
                    bMin = glm::min(bMin, v.pos);
                    bMax = glm::max(bMax, v.pos);
                    anyVert = true;
                }
                if (bone.name == "handle") {
                    toolModels_[idx].handleMesh = uploadBoneMesh(bone.vertices, bone.indices);
                } else if (bone.name == "blade") {
                    toolModels_[idx].bladeMesh = uploadBoneMesh(bone.vertices, bone.indices);
                }
            }
            if (anyVert) {
                toolModels_[idx].boundsMin = bMin;
                toolModels_[idx].boundsMax = bMax;
            }
            std::filesystem::path texPath = p;
            texPath.replace_extension(".png");
            if (std::filesystem::exists(texPath)) {
                toolModels_[idx].texture = loadRgbaTexture2D(texPath, true);
            }
        }

        // Load 4-segment flexible reel-less wooden Fishing Rod (flexes dynamically under tension!)
        // plus merged static mesh for Hotbar / Creative Catalog 3D icon & Back Holster!
        {
            const std::filesystem::path rodPath = toolsDir / "fishing_rod.bbmodel";
            if (std::filesystem::exists(rodPath)) {
                const BbModelData mdl = loadBbModel(rodPath);
                constexpr std::array<const char*, 4> kSegNames{{"rod_base", "rod_mid1", "rod_mid2", "rod_tip"}};
                std::vector<BbVertex> mergedVerts;
                std::vector<u32> mergedIndices;
                glm::vec3 bMin{1e9f};
                glm::vec3 bMax{-1e9f};
                bool anyVert = false;
                for (std::size_t si = 0U; si < 4U; ++si) {
                    const i32 bi = mdl.findBone(kSegNames[si]);
                    if (bi < 0) {
                        continue;
                    }
                    const BbBone& bone = mdl.bones[static_cast<std::size_t>(bi)];
                    fishingRodSegMeshes_[si] = uploadBoneMesh(bone.vertices, bone.indices);
                    fishingRodSegPivots_[si] = bone.pivot;
                    const u32 baseV = static_cast<u32>(mergedVerts.size());
                    for (const BbVertex& v : bone.vertices) {
                        BbVertex mv = v;
                        mv.pos += bone.pivot;
                        bMin = glm::min(bMin, mv.pos);
                        bMax = glm::max(bMax, mv.pos);
                        mergedVerts.push_back(mv);
                        anyVert = true;
                    }
                    for (const u32 ix : bone.indices) {
                        mergedIndices.push_back(baseV + ix);
                    }
                }
                const std::size_t rodIdx = static_cast<std::size_t>(ToolKind::FishingRod);
                if (rodIdx < toolModels_.size() && !mergedVerts.empty()) {
                    toolModels_[rodIdx].handleMesh = uploadBoneMesh(mergedVerts, mergedIndices);
                    if (anyVert) {
                        toolModels_[rodIdx].boundsMin = bMin;
                        toolModels_[rodIdx].boundsMax = bMax;
                        fishingRodTipLenMeters_ = std::max(0.20f, bMax.y - fishingRodSegPivots_[3].y);
                    }
                    const std::filesystem::path rodTex = toolsDir / "fishing_rod.png";
                    if (std::filesystem::exists(rodTex)) {
                        toolModels_[rodIdx].texture = loadRgbaTexture2D(rodTex, true);
                    }
                }
            }

            const std::filesystem::path bobPath = toolsDir / "fishing_bobber.bbmodel";
            if (std::filesystem::exists(bobPath)) {
                const BbModelData mdl = loadBbModel(bobPath);
                if (!mdl.bones.empty()) {
                    fishingBobberMesh_ = uploadBoneMesh(mdl.bones[0].vertices, mdl.bones[0].indices);
                }
                const std::filesystem::path bobTex = toolsDir / "fishing_bobber.png";
                if (std::filesystem::exists(bobTex)) {
                    fishingBobberTex_ = loadRgbaTexture2D(bobTex, true);
                }
            }
        }

        // Load Blockbench Medieval Scaffolding 3D model + texture for authentic Hotbar & Creative Catalog icon!
        const std::filesystem::path scaffoldPath = assetsDir / "models" / "blocks" / "medieval_scaffold.bbmodel";
        if (std::filesystem::exists(scaffoldPath)) {
            const BbModelData mdl = loadBbModel(scaffoldPath);
            std::vector<BbVertex> mergedVerts;
            std::vector<u32> mergedIndices;
            glm::vec3 bMin{1e9f};
            glm::vec3 bMax{-1e9f};
            bool anyVert = false;
            for (const BbBone& bone : mdl.bones) {
                // Show iconic core medieval scaffold frame + X-braces + rope lashings + slatted deck in the icon!
                if (bone.name.rfind("guard_", 0) == 0) {
                    continue;
                }
                const u32 baseV = static_cast<u32>(mergedVerts.size());
                for (const BbVertex& v : bone.vertices) {
                    mergedVerts.push_back(v);
                    bMin = glm::min(bMin, v.pos);
                    bMax = glm::max(bMax, v.pos);
                    anyVert = true;
                }
                for (const u32 idxV : bone.indices) {
                    mergedIndices.push_back(baseV + idxV);
                }
            }
            if (anyVert && !mergedIndices.empty()) {
                scaffoldIconModel_.handleMesh = uploadBoneMesh(mergedVerts, mergedIndices);
                scaffoldIconModel_.boundsMin = bMin;
                scaffoldIconModel_.boundsMax = bMax;
            }
            std::filesystem::path sTexPath = scaffoldPath;
            sTexPath.replace_extension(".png");
            if (std::filesystem::exists(sTexPath)) {
                scaffoldIconModel_.texture = loadRgbaTexture2D(sTexPath, true);
            }
        }

        // Load Instanced Blockbench Ground Props (4 Cobblestone variants + 4 Under-Tree Stick variants)
        groundPropProgram_ = gl::loadShaderProgram(
            assetsDir / "shaders" / "ground_prop.vert",
            assetsDir / "shaders" / "ground_prop.frag");
        locGroundPropViewProj_ = glGetUniformLocation(groundPropProgram_.id(), "u_ViewProj");
        locGroundPropLightViewProj_ = glGetUniformLocation(groundPropProgram_.id(), "u_LightViewProj");
        locGroundPropSunDir_ = glGetUniformLocation(groundPropProgram_.id(), "u_SunDir");
        locGroundPropCameraPos_ = glGetUniformLocation(groundPropProgram_.id(), "u_CameraPos");
        locGroundPropFogStart_ = glGetUniformLocation(groundPropProgram_.id(), "u_FogStart");
        locGroundPropFogEnd_ = glGetUniformLocation(groundPropProgram_.id(), "u_FogEnd");
        groundPropSkyLocs_ = querySkyUniformLocs(groundPropProgram_.id());

        auto uploadInstancedPropMesh = [](const std::vector<BbVertex>& verts, const std::vector<u32>& indices) -> InstancedTreeMesh {
            InstancedTreeMesh m{};
            if (verts.empty() || indices.empty()) {
                return m;
            }
            m.vao = gl::createVertexArray();
            m.vbo = gl::createBuffer();
            m.ebo = gl::createBuffer();
            m.instanceVbo = gl::createBuffer();
            m.instanceCapacity = 256U;
            m.indexCount = static_cast<u32>(indices.size());

            glNamedBufferStorage(m.vbo.id(), static_cast<GLsizeiptr>(verts.size() * sizeof(BbVertex)), verts.data(), 0);
            glNamedBufferStorage(m.ebo.id(), static_cast<GLsizeiptr>(indices.size() * sizeof(u32)), indices.data(), 0);
            glNamedBufferStorage(
                m.instanceVbo.id(),
                static_cast<GLsizeiptr>(m.instanceCapacity * sizeof(GroundPropGpuInstance)),
                nullptr,
                GL_DYNAMIC_STORAGE_BIT);

            glVertexArrayVertexBuffer(m.vao.id(), 0, m.vbo.id(), 0, static_cast<GLsizei>(sizeof(BbVertex)));
            glVertexArrayVertexBuffer(m.vao.id(), 1, m.instanceVbo.id(), 0, static_cast<GLsizei>(sizeof(GroundPropGpuInstance)));
            glVertexArrayElementBuffer(m.vao.id(), m.ebo.id());

            glEnableVertexArrayAttrib(m.vao.id(), 0);
            glVertexArrayAttribFormat(m.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, pos)));
            glVertexArrayAttribBinding(m.vao.id(), 0, 0);

            glEnableVertexArrayAttrib(m.vao.id(), 1);
            glVertexArrayAttribFormat(m.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, normal)));
            glVertexArrayAttribBinding(m.vao.id(), 1, 0);

            glEnableVertexArrayAttrib(m.vao.id(), 2);
            glVertexArrayAttribFormat(m.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(BbVertex, uv)));
            glVertexArrayAttribBinding(m.vao.id(), 2, 0);

            glVertexArrayBindingDivisor(m.vao.id(), 1, 1);
            glEnableVertexArrayAttrib(m.vao.id(), 3);
            glVertexArrayAttribFormat(m.vao.id(), 3, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GroundPropGpuInstance, posAndYaw)));
            glVertexArrayAttribBinding(m.vao.id(), 3, 1);

            glEnableVertexArrayAttrib(m.vao.id(), 4);
            glVertexArrayAttribFormat(m.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GroundPropGpuInstance, scaleAndPad)));
            glVertexArrayAttribBinding(m.vao.id(), 4, 1);

            glEnableVertexArrayAttrib(m.vao.id(), 5);
            glVertexArrayAttribFormat(m.vao.id(), 5, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(GroundPropGpuInstance, tintAndPad)));
            glVertexArrayAttribBinding(m.vao.id(), 5, 1);
            return m;
        };

        auto loadVariantPropSet = [&](
            const std::filesystem::path& bbPath,
            const std::filesystem::path& pngPath,
            const char* groupPrefix,
            std::array<InstancedTreeMesh, 4>& outMeshes,
            gl::Texture& outTex,
            ToolKind resourceToolKind) {
            if (!std::filesystem::exists(bbPath)) {
                return;
            }
            if (std::filesystem::exists(pngPath)) {
                outTex = loadRgbaTexture2D(pngPath, true);
            }
            const BbModelData mdl = loadBbModel(bbPath);
            for (std::size_t v = 0U; v < 4U; ++v) {
                const std::string gName = std::string(groupPrefix) + std::to_string(v);
                const i32 bi = mdl.findBone(gName);
                if (bi < 0) {
                    continue;
                }
                const BbBone& bone = mdl.bones[static_cast<std::size_t>(bi)];
                outMeshes[v] = uploadInstancedPropMesh(bone.vertices, bone.indices);

                // Also register variant 0 as the 3D Hotbar/Catalog icon & held-in-hand mesh!
                if (v == 0U && !bone.vertices.empty()) {
                    const std::size_t tIdx = static_cast<std::size_t>(resourceToolKind);
                    if (tIdx < toolModels_.size()) {
                        toolModels_[tIdx].handleMesh = uploadBoneMesh(bone.vertices, bone.indices);
                        glm::vec3 bMin{1e9f};
                        glm::vec3 bMax{-1e9f};
                        for (const BbVertex& vert : bone.vertices) {
                            bMin = glm::min(bMin, vert.pos);
                            bMax = glm::max(bMax, vert.pos);
                        }
                        toolModels_[tIdx].boundsMin = bMin;
                        toolModels_[tIdx].boundsMax = bMax;
                        if (std::filesystem::exists(pngPath)) {
                            toolModels_[tIdx].texture = loadRgbaTexture2D(pngPath, true);
                        }
                    }
                }
            }
        };

        const std::filesystem::path propsDir = assetsDir / "models" / "props";
        loadVariantPropSet(
            propsDir / "ground_cobble.bbmodel",
            propsDir / "ground_cobble.png",
            "cobble_",
            cobbleVariantMeshes_,
            cobblePropTex_,
            ToolKind::Cobblestone);
        loadVariantPropSet(
            propsDir / "ground_flint.bbmodel",
            propsDir / "ground_flint.png",
            "flint_",
            flintVariantMeshes_,
            flintPropTex_,
            ToolKind::Flint);
        loadVariantPropSet(
            propsDir / "ground_copper.bbmodel",
            propsDir / "ground_copper.png",
            "copper_",
            copperBitVariantMeshes_,
            copperBitPropTex_,
            ToolKind::CopperNugget);
        loadVariantPropSet(
            propsDir / "ground_stick.bbmodel",
            propsDir / "ground_stick.png",
            "stick_",
            stickVariantMeshes_,
            stickPropTex_,
            ToolKind::Stick);

        // Load 6 Volumetric 3D Marine Coral Reef & Benthos Props
        constexpr std::array<const char*, kReefPropKindCount> kReefPropFiles{{
            "reef_brain_coral",
            "reef_table_coral",
            "reef_tube_sponge",
            "reef_giant_clam",
            "reef_sea_urchin",
            "reef_starfish",
        }};
        for (std::size_t ri = 0U; ri < kReefPropKindCount; ++ri) {
            const std::filesystem::path bbPath = propsDir / (std::string(kReefPropFiles[ri]) + ".bbmodel");
            const std::filesystem::path pngPath = propsDir / (std::string(kReefPropFiles[ri]) + ".png");
            if (!std::filesystem::exists(bbPath)) {
                continue;
            }
            if (std::filesystem::exists(pngPath)) {
                reefPropTex_[ri] = loadRgbaTexture2D(pngPath, true);
            }
            const BbModelData mdl = loadBbModel(bbPath);
            const i32 bi = mdl.findBone("prop_0");
            if (bi >= 0) {
                const BbBone& bone = mdl.bones[static_cast<std::size_t>(bi)];
                reefPropMeshes_[ri] = uploadInstancedPropMesh(bone.vertices, bone.indices);
            }
        }
    }

    // Dynamic single-draw-call VBO for 3D Voronoi block fracture shards
    shardVao_ = gl::createVertexArray();
    shardVbo_ = gl::createBuffer();
    shardVboCapacity_ = 24576U;
    glNamedBufferStorage(
        shardVbo_.id(),
        static_cast<GLsizeiptr>(shardVboCapacity_ * sizeof(ShardVertex)),
        nullptr,
        GL_DYNAMIC_STORAGE_BIT);
    glVertexArrayVertexBuffer(shardVao_.id(), 0, shardVbo_.id(), 0, static_cast<GLsizei>(sizeof(ShardVertex)));
    glEnableVertexArrayAttrib(shardVao_.id(), 0);
    glVertexArrayAttribFormat(shardVao_.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ShardVertex, pos)));
    glVertexArrayAttribBinding(shardVao_.id(), 0, 0);
    glEnableVertexArrayAttrib(shardVao_.id(), 1);
    glVertexArrayAttribFormat(shardVao_.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ShardVertex, normal)));
    glVertexArrayAttribBinding(shardVao_.id(), 1, 0);
    glEnableVertexArrayAttrib(shardVao_.id(), 2);
    glVertexArrayAttribFormat(shardVao_.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ShardVertex, uv)));
    glVertexArrayAttribBinding(shardVao_.id(), 2, 0);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
}

ChunkGpuMesh Renderer::uploadChunkMesh(const ChunkMeshData& meshData) const {
    ChunkGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    gpu.vao = gl::createVertexArray();
    gpu.vbo = gl::createBuffer();
    gpu.ebo = gl::createBuffer();

    glNamedBufferStorage(
        gpu.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(ChunkVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        gpu.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(gpu.vao.id(), 0, gpu.vbo.id(), 0, static_cast<GLsizei>(sizeof(ChunkVertex)));
    glVertexArrayElementBuffer(gpu.vao.id(), gpu.ebo.id());

    glEnableVertexArrayAttrib(gpu.vao.id(), 0);
    glVertexArrayAttribFormat(gpu.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, pos)));
    glVertexArrayAttribBinding(gpu.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 1);
    glVertexArrayAttribFormat(gpu.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, normal)));
    glVertexArrayAttribBinding(gpu.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 2);
    glVertexArrayAttribFormat(gpu.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, uv)));
    glVertexArrayAttribBinding(gpu.vao.id(), 2, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 3);
    glVertexArrayAttribFormat(gpu.vao.id(), 3, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, biomeColor)));
    glVertexArrayAttribBinding(gpu.vao.id(), 3, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 4);
    glVertexArrayAttribFormat(gpu.vao.id(), 4, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, tintMode)));
    glVertexArrayAttribBinding(gpu.vao.id(), 4, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 5);
    glVertexArrayAttribFormat(gpu.vao.id(), 5, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, ao)));
    glVertexArrayAttribBinding(gpu.vao.id(), 5, 0);

    gpu.opaqueIndexCount = meshData.opaqueIndexCount;
    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

LodGpuMesh Renderer::uploadLodMesh(const LodMeshData& meshData) const {
    LodGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    gpu.vao = gl::createVertexArray();
    gpu.vbo = gl::createBuffer();
    gpu.ebo = gl::createBuffer();

    glNamedBufferStorage(
        gpu.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(LodVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        gpu.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(gpu.vao.id(), 0, gpu.vbo.id(), 0, static_cast<GLsizei>(sizeof(LodVertex)));
    glVertexArrayElementBuffer(gpu.vao.id(), gpu.ebo.id());

    glEnableVertexArrayAttrib(gpu.vao.id(), 0);
    glVertexArrayAttribFormat(gpu.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, pos)));
    glVertexArrayAttribBinding(gpu.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 1);
    glVertexArrayAttribFormat(gpu.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, normal)));
    glVertexArrayAttribBinding(gpu.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 2);
    glVertexArrayAttribFormat(gpu.vao.id(), 2, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, color)));
    glVertexArrayAttribBinding(gpu.vao.id(), 2, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 3);
    glVertexArrayAttribFormat(gpu.vao.id(), 3, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, waterMeta)));
    glVertexArrayAttribBinding(gpu.vao.id(), 3, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 4);
    glVertexArrayAttribFormat(gpu.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, detailMeta)));
    glVertexArrayAttribBinding(gpu.vao.id(), 4, 0);

    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

void Renderer::recreateShadowMap(GLsizei size) {
    const GLsizei safeSize = std::clamp(size, static_cast<GLsizei>(16), static_cast<GLsizei>(4096));
    shadowMapSize_ = safeSize;
    shadowDepthTex_ = gl::createTexture(GL_TEXTURE_2D);
    glTextureStorage2D(shadowDepthTex_.id(), 1, GL_DEPTH_COMPONENT24, shadowMapSize_, shadowMapSize_);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const std::array<f32, 4> shadowBorder{1.0f, 1.0f, 1.0f, 1.0f};
    glTextureParameterfv(shadowDepthTex_.id(), GL_TEXTURE_BORDER_COLOR, shadowBorder.data());
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

    glNamedFramebufferTexture(shadowFbo_.id(), GL_DEPTH_ATTACHMENT, shadowDepthTex_.id(), 0);
    glNamedFramebufferDrawBuffer(shadowFbo_.id(), GL_NONE);
    glNamedFramebufferReadBuffer(shadowFbo_.id(), GL_NONE);
}

void Renderer::applyGraphicsSettings(const GraphicsSettings& settings) {
    const bool wantShadows = (settings.shadowQuality != ShadowQuality::Off);
    const GLsizei wantShadowSize = wantShadows ? static_cast<GLsizei>(settings.shadowMapResolution()) : static_cast<GLsizei>(16);
    if (wantShadowSize != shadowMapSize_) {
        recreateShadowMap(wantShadowSize);
        cachedShadowCamPos_ = glm::vec3{1e9f};
    }
    if (wantShadows != shadowsEnabled_) {
        shadowsEnabled_ = wantShadows;
        cachedShadowCamPos_ = glm::vec3{1e9f};
    }
    if (std::abs(grassFadeEndM_ - settings.grassDistanceM) > 1.0f) {
        grassFadeEndM_ = std::clamp(settings.grassDistanceM, 80.0f, 440.0f);
        cachedGrassTotalCount_ = std::numeric_limits<std::size_t>::max(); // Force instant grass VBO rebuild
    }
    fogDensityScale_ = settings.fogMultiplier();
    nearChunkRadiusM_ = static_cast<f32>(std::clamp(settings.renderDistanceChunks, 8, 24) * kChunkSize);
    if (lodTreeQuality_ != settings.lodTreeQuality) {
        lodTreeQuality_ = settings.lodTreeQuality;
        cachedLodTileCount_ = std::numeric_limits<std::size_t>::max(); // Force instant LOD tree refresh
    }
}

WaterGpuMesh Renderer::uploadWaterMesh(const WaterMeshData& meshData) const {
    WaterGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    gpu.vao = gl::createVertexArray();
    gpu.vbo = gl::createBuffer();
    gpu.ebo = gl::createBuffer();

    glNamedBufferStorage(
        gpu.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(WaterVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        gpu.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(gpu.vao.id(), 0, gpu.vbo.id(), 0, static_cast<GLsizei>(sizeof(WaterVertex)));
    glVertexArrayElementBuffer(gpu.vao.id(), gpu.ebo.id());

    glEnableVertexArrayAttrib(gpu.vao.id(), 0);
    glVertexArrayAttribFormat(gpu.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, pos)));
    glVertexArrayAttribBinding(gpu.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 1);
    glVertexArrayAttribFormat(gpu.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, normal)));
    glVertexArrayAttribBinding(gpu.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 2);
    glVertexArrayAttribFormat(gpu.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, flowVel)));
    glVertexArrayAttribBinding(gpu.vao.id(), 2, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 3);
    glVertexArrayAttribFormat(gpu.vao.id(), 3, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, depth)));
    glVertexArrayAttribBinding(gpu.vao.id(), 3, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 4);
    glVertexArrayAttribFormat(gpu.vao.id(), 4, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, foam)));
    glVertexArrayAttribBinding(gpu.vao.id(), 4, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 5);
    glVertexArrayAttribFormat(gpu.vao.id(), 5, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, waterTint)));
    glVertexArrayAttribBinding(gpu.vao.id(), 5, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 6);
    glVertexArrayAttribFormat(gpu.vao.id(), 6, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, oceanWaveMeta)));
    glVertexArrayAttribBinding(gpu.vao.id(), 6, 0);

    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

void Renderer::updateDynamicWaterMesh(const WaterMeshData& meshData) {
    dynamicWaterMesh_ = uploadWaterMesh(meshData);
}

void Renderer::updatePaintOverlayMesh(const PaintOverlayMeshData& meshData) {
    PropGpuMesh gpu{};
    if (meshData.vertices.empty() || meshData.indices.empty()) {
        paintOverlayMesh_ = std::move(gpu);
        return;
    }
    gpu.vao = gl::createVertexArray();
    gpu.vbo = gl::createBuffer();
    gpu.ebo = gl::createBuffer();
    gpu.indexCount = static_cast<u32>(meshData.indices.size());

    glNamedBufferStorage(
        gpu.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(PaintOverlayVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        gpu.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(gpu.vao.id(), 0, gpu.vbo.id(), 0, static_cast<GLsizei>(sizeof(PaintOverlayVertex)));
    glVertexArrayElementBuffer(gpu.vao.id(), gpu.ebo.id());

    glEnableVertexArrayAttrib(gpu.vao.id(), 0);
    glVertexArrayAttribFormat(gpu.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(PaintOverlayVertex, position)));
    glVertexArrayAttribBinding(gpu.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 1);
    glVertexArrayAttribFormat(gpu.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(PaintOverlayVertex, normal)));
    glVertexArrayAttribBinding(gpu.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(gpu.vao.id(), 2);
    glVertexArrayAttribFormat(gpu.vao.id(), 2, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(PaintOverlayVertex, color)));
    glVertexArrayAttribBinding(gpu.vao.id(), 2, 0);

    paintOverlayMesh_ = std::move(gpu);
}

void Renderer::updateLoadedColumnMask(const std::array<u8, 64U * 64U>& mask, ColumnCoord origin) const noexcept {
    (void)origin;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTextureSubImage2D(
        loadedColumnMaskTex_.id(), 0, 0, 0, 64, 64,
        GL_RED, GL_UNSIGNED_BYTE, mask.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void Renderer::ensureAuroraFbo(int framebufferWidth, int framebufferHeight) {
    const int targetW = std::max(2, framebufferWidth / 4);
    const int targetH = std::max(2, framebufferHeight / 4);
    if (auroraFbo_ && targetW == auroraWidth_ && targetH == auroraHeight_) {
        return;
    }
    auroraWidth_ = targetW;
    auroraHeight_ = targetH;

    auroraColorTex_ = gl::createTexture(GL_TEXTURE_2D);
    glTextureStorage2D(auroraColorTex_.id(), 1, GL_RGBA16F, auroraWidth_, auroraHeight_);
    glTextureParameteri(auroraColorTex_.id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(auroraColorTex_.id(), GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(auroraColorTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(auroraColorTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    auroraFbo_ = gl::createFramebuffer();
    glNamedFramebufferTexture(auroraFbo_.id(), GL_COLOR_ATTACHMENT0, auroraColorTex_.id(), 0);
}

std::vector<SkeletonBoneSpawnTransform>
Renderer::captureSkeletonDeathPieces(const SkeletonRenderInstance& sk) const {
    std::vector<SkeletonBoneSpawnTransform> out;
    if (skeletonModel_.bones.empty() || skeletonBoneMeshes_.empty()) {
        return out;
    }

    const glm::mat4 skRoot =
        glm::translate(glm::mat4{1.0f}, sk.worldPos) *
        glm::rotate(glm::mat4{1.0f}, sk.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});

    const f32 walkPhase = sk.animTimeSec * 6.5f;
    const f32 legSwing = std::sin(walkPhase) * 32.0f * sk.moveSpeed01;
    const f32 armWalkSwing = std::sin(walkPhase) * 14.0f * sk.moveSpeed01 *
        (1.0f - std::clamp(sk.combatPose.blendWeight, 0.0f, 1.0f) * 0.75f);
    const f32 breath = std::sin(sk.animTimeSec * 2.6f);
    const f32 jawChatter = (sk.combatState == CombatState::Windup || sk.combatState == CombatState::Active)
        ? (-18.0f - 6.0f * std::sin(sk.animTimeSec * 18.0f))
        : (-4.0f - 3.0f * std::max(0.0f, breath));

    std::array<BbPoseOverride, 10> skOverrides{{
        BbPoseOverride{"torso", sk.combatPose.torsoRotDeg, glm::vec3{0.0f}},
        BbPoseOverride{"jaw", glm::vec3{jawChatter, 0.0f, 0.0f}, glm::vec3{0.0f}},
        BbPoseOverride{"arm_upper_r", sk.combatPose.armUpperR + glm::vec3{-armWalkSwing, 0.0f, 0.0f}, sk.combatPose.armOffsetR},
        BbPoseOverride{"arm_lower_r", sk.combatPose.armLowerR, glm::vec3{0.0f}},
        BbPoseOverride{"arm_upper_l", sk.combatPose.armUpperL + glm::vec3{armWalkSwing, 0.0f, 0.0f}, glm::vec3{0.0f}},
        BbPoseOverride{"arm_lower_l", sk.combatPose.armLowerL, glm::vec3{0.0f}},
        BbPoseOverride{"leg_upper_r", glm::vec3{legSwing, 0.0f, 2.0f}, glm::vec3{0.0f}},
        BbPoseOverride{"leg_lower_r", glm::vec3{-std::max(0.0f, -legSwing) * 0.9f, 0.0f, 0.0f}, glm::vec3{0.0f}},
        BbPoseOverride{"leg_upper_l", glm::vec3{-legSwing, 0.0f, -2.0f}, glm::vec3{0.0f}},
        BbPoseOverride{"leg_lower_l", glm::vec3{-std::max(0.0f, legSwing) * 0.9f, 0.0f, 0.0f}, glm::vec3{0.0f}},
    }};
    BbPoseInput skPose{};
    skPose.rootTransform = skRoot;
    skPose.animTimeSec = sk.animTimeSec;
    skPose.overrides = skOverrides;

    std::vector<glm::mat4> boneMats(skeletonModel_.bones.size(), glm::mat4{1.0f});
    evaluateBbPose(skeletonModel_, skPose, boneMats);

    out.reserve(skeletonModel_.bones.size() + 1U);
    for (std::size_t bi = 0U; bi < skeletonBoneMeshes_.size(); ++bi) {
        if (skeletonBoneMeshes_[bi].indexCount == 0U) {
            continue;
        }
        const glm::mat4& m = boneMats[bi];
        const glm::vec3 lc = skeletonBoneLocalCenter_[bi];
        const glm::vec3 he = skeletonBoneLocalHalfExtents_[bi];
        const std::string& bname = skeletonModel_.bones[bi].name;
        out.push_back(SkeletonBoneSpawnTransform{
            static_cast<i32>(bi),
            glm::vec3(m * glm::vec4(lc, 1.0f)),
            glm::normalize(glm::quat_cast(glm::mat3(m))),
            lc,
            he,
            (bname == "head" || bname == "jaw"),
        });
    }

    // Also detach the skeleton's rusty medieval iron sword right out of hand_r!
    const std::size_t swordIdx = static_cast<std::size_t>(ToolKind::MetalSword);
    const i32 skelHandIdx = skeletonModel_.findBone("hand_r");
    if (swordIdx < toolModels_.size() && skelHandIdx >= 0 &&
        static_cast<std::size_t>(skelHandIdx) < boneMats.size() &&
        (toolModels_[swordIdx].handleMesh.indexCount > 0U || toolModels_[swordIdx].bladeMesh.indexCount > 0U)) {
        const ToolGpuModel& sw = toolModels_[swordIdx];
        glm::mat4 swMat = boneMats[static_cast<std::size_t>(skelHandIdx)];
        swMat = glm::translate(swMat, glm::vec3{0.0f, -0.10f, -0.04f});
        swMat = glm::rotate(swMat, glm::radians(-70.0f + sk.combatPose.weaponPitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
        swMat = glm::rotate(swMat, glm::radians(180.0f), glm::vec3{0.0f, 1.0f, 0.0f});
        if (std::abs(sk.combatPose.weaponRollDeg) > 1e-3f) {
            swMat = glm::rotate(swMat, glm::radians(sk.combatPose.weaponRollDeg), glm::vec3{0.0f, 0.0f, 1.0f});
        }
        const glm::vec3 swCenter = 0.5f * (sw.boundsMin + sw.boundsMax);
        const glm::vec3 swHalf = glm::max(0.5f * (sw.boundsMax - sw.boundsMin), glm::vec3{0.025f});
        out.push_back(SkeletonBoneSpawnTransform{
            -1,
            glm::vec3(swMat * glm::vec4(swCenter, 1.0f)),
            glm::normalize(glm::quat_cast(glm::mat3(swMat))),
            swCenter,
            swHalf,
            false,
        });
    }
    return out;
}

RenderStats Renderer::renderFrame(
    const entt::registry& registry,
    entt::entity cameraEntity,
    int framebufferWidth,
    int framebufferHeight,
    ColumnCoord loadedMaskOrigin,
    f32 fogEnd,
    f32 timeSec,
    const SkyFrameState& skyIn,
    const PerfStats& perfStats,
    const WaterForceSample& hudWaterSample,
    const WindSample& hudWind,
    const ThermoSample& hudThermo,
    const HotbarState& hotbar,
    BiomeId hudBiome,
    const std::optional<BlockHit>& targetedBlock,
    const std::optional<SoilData>& targetedSoil,
    const std::vector<DebugLineVertex>& debugLines,
    const std::vector<ThermalCubeInstance>& thermalCubes,
    const std::vector<CampfireRenderInstance>& campfires,
    const std::vector<LogRenderInstance>& logProps,
    const PlayerRenderState& playerState,
    const std::vector<ShardVertex>& fractureShards,
    const std::vector<GhostBlueprintRenderInstance>& ghostBlueprints,
    const MenuUiState& pauseOverlay,
    const std::vector<ShardVertex>& crackOverlayVerts,
    std::span<const SkeletonRenderInstance> skeletons,
    std::span<const SkeletonBoneDebrisRenderInstance> skeletonDebris,
    std::span<const FloatingCombatTextRender> floatingCombatTexts,
    std::span<const PlacedTorchRenderInstance> placedTorches,
    const std::array<std::vector<FishRenderInstance>, kFishArchetypeCount>* fishBuckets,
    const std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount>* birdBuckets) {
    RenderStats stats{};

    // Non-stalling readback of GPU timer from 2 frames ago + start timing current frame
    const std::size_t readIdx = (gpuTimerWriteIdx_ + 1U) % gpuTimerQueries_.size();
    if (gpuTimerIssued_[readIdx]) {
        GLuint available = 0U;
        glGetQueryObjectuiv(gpuTimerQueries_[readIdx].id(), GL_QUERY_RESULT_AVAILABLE, &available);
        if (available != 0U) {
            GLuint64 elapsedNs = 0ULL;
            glGetQueryObjectui64v(gpuTimerQueries_[readIdx].id(), GL_QUERY_RESULT, &elapsedNs);
            lastGpuTimeMs_ = static_cast<f32>(elapsedNs) * 1e-6f;
        }
    }
    glBeginQuery(GL_TIME_ELAPSED, gpuTimerQueries_[gpuTimerWriteIdx_].id());

    const int safeW = std::max(1, framebufferWidth);
    const int safeH = std::max(1, framebufferHeight);
    glViewport(0, 0, safeW, safeH);

    SkyFrameState sky = skyIn;
    sky.valleyFogParams.x *= fogDensityScale_;
    const glm::vec3 skyColor = sky.horizonColor;
    glClearColor(skyColor.r, skyColor.g, skyColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const auto& camTransform = registry.get<Transform>(cameraEntity);
    const auto& camera = registry.get<Camera>(cameraEntity);
    const f32 aspect = static_cast<f32>(safeW) / static_cast<f32>(safeH);
    const glm::mat4 projMat = camera.projectionMatrix(aspect);
    const glm::mat4 viewMat = camera.viewMatrix(camTransform);
    const glm::mat4 viewProj = projMat * viewMat;
    const glm::mat4 invRotViewProj = glm::inverse(projMat * glm::mat4(glm::mat3(viewMat)));
    const Frustum frustum = Frustum::fromViewProj(viewProj);
    const glm::vec3 sunDir = sky.shadowLightDir;
    const glm::vec3 chunkExtent{static_cast<f32>(kChunkSize)};

    // Texel-snapped orthographic directional shadow frustum (260m x 260m centered ahead of camera: sharper + faster!)
    constexpr f32 kShadowHalfExtent = 130.0f;
    const glm::vec3 camFwd = camTransform.forward();
    glm::vec3 fwdXZ{camFwd.x, 0.0f, camFwd.z};
    const f32 fwdLen = glm::length(fwdXZ);
    if (fwdLen > 1e-4f) {
        fwdXZ /= fwdLen;
    } else {
        fwdXZ = glm::vec3{0.0f, 0.0f, -1.0f};
    }
    const glm::vec3 rawFocus = camTransform.position + fwdXZ * 48.0f;
    const glm::mat4 rawLightView = glm::lookAt(rawFocus + sunDir * 220.0f, rawFocus, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 lightProj = glm::ortho(
        -kShadowHalfExtent, kShadowHalfExtent,
        -kShadowHalfExtent, kShadowHalfExtent,
        10.0f, 560.0f);
    // Snap focus in light-space texel increments so shadows NEVER crawl or shimmer as camera moves!
    const f32 texelWorld = (kShadowHalfExtent * 2.0f) / static_cast<f32>(std::max<GLsizei>(shadowMapSize_, 16));
    glm::vec4 focusLS = rawLightView * glm::vec4{rawFocus, 1.0f};
    focusLS.x = std::floor(focusLS.x / texelWorld) * texelWorld;
    focusLS.y = std::floor(focusLS.y / texelWorld) * texelWorld;
    const glm::vec3 snappedFocus = glm::vec3(glm::inverse(rawLightView) * focusLS);
    const glm::mat4 lightView = glm::lookAt(snappedFocus + sunDir * 220.0f, snappedFocus, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 lightViewProj = lightProj * lightView;
    const Frustum lightFrustum = Frustum::fromViewProj(lightViewProj);

    // Build dynamic flickering warm point-light batch (up to 8 lights):
    // Priority 1: Handheld Lit Torch + Active Fire-Starting ember/spark glow
    // Priority 2: Nearest lit Campfires & Placed Torches sorted by distance
    PointLightBatch pointLights{};
    if (playerState.visible && playerState.heldItem.isTool() && playerState.heldItem.tool == ToolKind::TorchLit) {
        const f32 flicker =
            0.91f +
            0.05f * std::sin(timeSec * 9.7f) +
            0.04f * std::cos(timeSec * 17.3f);
        const glm::vec3 rightVec = glm::normalize(glm::cross(camFwd, glm::vec3{0.0f, 1.0f, 0.0f}));
        const glm::vec3 torchPos = playerState.hideHead
            ? (camTransform.position + camFwd * 0.55f + rightVec * 0.28f - glm::vec3{0.0f, 0.06f, 0.0f})
            : (playerState.worldPos + glm::vec3{0.0f, 1.42f, 0.0f} + camFwd * 0.42f + rightVec * 0.30f);
        const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
        pointLights.posRadius[outIdx] = glm::vec4{torchPos, 13.5f * (0.96f + 0.04f * flicker)};
        pointLights.color[outIdx] = glm::vec4{glm::vec3{2.85f, 1.28f, 0.40f} * flicker, 1.0f};
        ++pointLights.count;
    }
    if (playerState.fireAction != FireActionKind::None &&
        playerState.fireActionProgress01 > 0.32f &&
        pointLights.count < static_cast<int>(PointLightBatch::kMaxLights)) {
        const f32 glow = std::clamp((playerState.fireActionProgress01 - 0.32f) / 0.68f, 0.0f, 1.0f);
        const f32 sparkFlick = 0.78f + 0.22f * std::sin(timeSec * 36.0f);
        const glm::vec3 emberRgb = (playerState.fireAction == FireActionKind::FlintStrike)
            ? glm::vec3{3.6f, 2.5f, 0.95f}
            : glm::vec3{2.6f, 0.95f, 0.28f};
        const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
        pointLights.posRadius[outIdx] = glm::vec4{playerState.fireActionWorldPos + glm::vec3{0.0f, 0.22f, 0.0f}, 4.5f + 4.5f * glow};
        pointLights.color[outIdx] = glm::vec4{emberRgb * (glow * sparkFlick), 1.0f};
        ++pointLights.count;
    }
    if (!campfires.empty() || !placedTorches.empty()) {
        struct LitCandidate {
            bool isTorch = false;
            std::size_t idx = 0U;
            f32 distSq = 0.0f;
        };
        std::vector<LitCandidate> litCands;
        litCands.reserve(campfires.size() + placedTorches.size());
        for (std::size_t i = 0U; i < campfires.size(); ++i) {
            if (!campfires[i].lit) continue;
            const glm::vec3 d = campfires[i].worldPos - camTransform.position;
            const f32 distSq = glm::dot(d, d);
            if (distSq <= 160.0f * 160.0f) {
                litCands.push_back(LitCandidate{false, i, distSq});
            }
        }
        for (std::size_t i = 0U; i < placedTorches.size(); ++i) {
            if (!placedTorches[i].lit) continue;
            const glm::vec3 d = placedTorches[i].worldPos - camTransform.position;
            const f32 distSq = glm::dot(d, d);
            if (distSq <= 120.0f * 120.0f) {
                litCands.push_back(LitCandidate{true, i, distSq});
            }
        }
        const std::size_t availSlots = static_cast<std::size_t>(
            std::max(0, static_cast<int>(PointLightBatch::kMaxLights) - pointLights.count));
        if (litCands.size() > availSlots) {
            std::partial_sort(
                litCands.begin(),
                litCands.begin() + static_cast<std::ptrdiff_t>(availSlots),
                litCands.end(),
                [](const LitCandidate& a, const LitCandidate& b) noexcept {
                    return a.distSq < b.distSq;
                });
            litCands.resize(availSlots);
        }
        for (const LitCandidate& cand : litCands) {
            if (pointLights.count >= static_cast<int>(PointLightBatch::kMaxLights)) break;
            if (!cand.isTorch) {
                const CampfireRenderInstance& cf = campfires[cand.idx];
                const f32 phase = cf.worldPos.x * 1.73f + cf.worldPos.z * 2.41f;
                const f32 flicker =
                    0.88f +
                    0.07f * std::sin(timeSec * 8.3f + phase) +
                    0.04f * std::sin(timeSec * 15.7f + phase * 1.7f) +
                    0.03f * std::cos(timeSec * 23.1f + phase * 0.6f);
                const f32 stageBoost = (cf.burnStage == 0U) ? 1.0f : 0.78f;
                const glm::vec3 lightPos = cf.worldPos + glm::vec3{
                    0.025f * std::sin(timeSec * 11.2f + phase),
                    0.62f + 0.03f * std::sin(timeSec * 14.5f + phase),
                    0.025f * std::cos(timeSec * 9.8f + phase),
                };
                const f32 radius = 16.0f * (0.95f + 0.05f * flicker);
                const glm::vec3 lightRgb = glm::vec3{3.20f, 1.38f, 0.44f} * (flicker * stageBoost);
                const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
                pointLights.posRadius[outIdx] = glm::vec4{lightPos, radius};
                pointLights.color[outIdx] = glm::vec4{lightRgb, 1.0f};
                ++pointLights.count;
            } else {
                const PlacedTorchRenderInstance& pt = placedTorches[cand.idx];
                const f32 phase = pt.worldPos.x * 2.17f + pt.worldPos.z * 1.91f + pt.worldPos.y * 0.73f;
                const f32 flicker =
                    0.90f +
                    0.06f * std::sin(timeSec * 10.4f + phase) +
                    0.04f * std::cos(timeSec * 19.2f + phase * 1.4f);
                const glm::vec3 tipOffset = (pt.attachNormal.y > 0)
                    ? glm::vec3{0.0f, 0.66f, 0.0f}
                    : glm::vec3{
                          static_cast<f32>(pt.attachNormal.x) * 0.24f,
                          0.48f,
                          static_cast<f32>(pt.attachNormal.z) * 0.24f,
                      };
                const glm::vec3 lightPos = pt.worldPos + tipOffset;
                const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
                pointLights.posRadius[outIdx] = glm::vec4{lightPos, 12.5f * (0.96f + 0.04f * flicker)};
                pointLights.color[outIdx] = glm::vec4{glm::vec3{2.70f, 1.22f, 0.38f} * flicker, 1.0f};
                ++pointLights.count;
            }
        }
    }

    // Inject dynamic golden/crimson weapon glint point lights during Skeleton Parry Telegraph & Player Parry Flash!
    for (const SkeletonRenderInstance& sk : skeletons) {
        if (sk.telegraphIntensity01 <= 0.05f ||
            pointLights.count >= static_cast<int>(PointLightBatch::kMaxLights)) {
            continue;
        }
        const f32 tI = sk.telegraphIntensity01;
        const glm::vec3 glintPos = sk.worldPos + glm::vec3{0.0f, 1.65f, 0.0f};
        const glm::vec3 glintCol = sk.telegraphIsHeavy
            ? (glm::vec3{4.20f, 0.85f, 0.30f} * tI)
            : (glm::vec3{3.90f, 3.30f, 1.25f} * tI);
        const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
        pointLights.posRadius[outIdx] = glm::vec4{glintPos, 5.5f + 2.5f * tI};
        pointLights.color[outIdx] = glm::vec4{glintCol, 1.0f};
        ++pointLights.count;
    }
    if (playerState.combatFeedbackFlash > 0.08f &&
        pointLights.count < static_cast<int>(PointLightBatch::kMaxLights)) {
        const glm::vec3 flashPos = camTransform.position + camFwd * 1.15f;
        const glm::vec3 flashCol = playerState.combatFeedbackColor * (3.6f * playerState.combatFeedbackFlash);
        const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
        pointLights.posRadius[outIdx] = glm::vec4{flashPos, 6.5f};
        pointLights.color[outIdx] = glm::vec4{flashCol, 1.0f};
        ++pointLights.count;
    }

    // Helper: emits dynamic branch & foliage instances for chopped (notched), shaking, falling, or stumped trees
    auto emitDynamicTreeGeometry = [](
        const TreeEntity& tree,
        bool shadowPass,
        bool midLod,
        std::vector<BranchInstanceData>& outBranches,
        std::vector<FoliageInstanceData>& outFoliage) {
        const auto& srcBranches = (shadowPass || midLod) ? tree.shadowBranches : tree.branches;
        const f32 cutY = tree.basePos.y + tree.chopCutY;
        const glm::vec3 pivot{tree.basePos.x, cutY, tree.basePos.z};
        const glm::vec3 freshWood{0.80f, 0.64f, 0.39f};
        const glm::vec3 coreWood{0.74f, 0.56f, 0.32f};

        auto lerpSegY = [](const glm::vec3& a, f32 ra, const glm::vec3& b, f32 rb, f32 targetY, glm::vec3& outP, f32& outR) noexcept {
            const f32 dy = b.y - a.y;
            const f32 t = (std::abs(dy) > 1e-4f) ? std::clamp((targetY - a.y) / dy, 0.0f, 1.0f) : 0.5f;
            outP = a + (b - a) * t;
            outR = ra + (rb - ra) * t;
        };

        // 1) Stump-Only state (after tree fell and burst into harvestable logs!)
        if (tree.stumpOnly) {
            bool emittedCap = false;
            for (const BranchInstanceData& br : srcBranches) {
                glm::vec3 s{br.startAndR0.x, br.startAndR0.y, br.startAndR0.z};
                glm::vec3 e{br.endAndR1.x, br.endAndR1.y, br.endAndR1.z};
                f32 r0 = br.startAndR0.w;
                f32 r1 = br.endAndR1.w;
                if (std::min(s.y, e.y) >= cutY - 0.01f) {
                    continue;
                }
                if (std::max(s.y, e.y) > cutY) {
                    if (s.y > e.y) { std::swap(s, e); std::swap(r0, r1); }
                    glm::vec3 pCut{}; f32 rCut = r1;
                    lerpSegY(s, r0, e, r1, cutY, pCut, rCut);
                    outBranches.push_back(BranchInstanceData{
                        glm::vec4{s, r0},
                        glm::vec4{pCut, rCut},
                        br.barkColorAndPhase,
                    });
                    if (!emittedCap) {
                        outBranches.push_back(BranchInstanceData{
                            glm::vec4{pCut - glm::vec3{0.0f, 0.03f, 0.0f}, rCut * 0.96f},
                            glm::vec4{pCut + glm::vec3{0.0f, 0.015f, 0.0f}, rCut * 0.94f},
                            glm::vec4{freshWood, 0.0f},
                        });
                        emittedCap = true;
                    }
                } else {
                    outBranches.push_back(br);
                }
            }
            return;
        }

        // 2) Falling Tree state: stationary cut stump below pivot + gravity-tipping upper tree above pivot!
        if (tree.falling) {
            const glm::vec3 fallAxis{tree.fallDirXZ.y, 0.0f, -tree.fallDirXZ.x};
            const glm::mat4 fallMat =
                glm::translate(glm::mat4{1.0f}, pivot) *
                glm::rotate(glm::mat4{1.0f}, tree.fallAngleRad, fallAxis) *
                glm::translate(glm::mat4{1.0f}, -pivot);
            auto xformPt = [&](const glm::vec3& p) noexcept -> glm::vec3 {
                return glm::vec3(fallMat * glm::vec4(p, 1.0f));
            };

            bool emittedCap = false;
            for (const BranchInstanceData& br : srcBranches) {
                glm::vec3 s{br.startAndR0.x, br.startAndR0.y, br.startAndR0.z};
                glm::vec3 e{br.endAndR1.x, br.endAndR1.y, br.endAndR1.z};
                f32 r0 = br.startAndR0.w;
                f32 r1 = br.endAndR1.w;
                const f32 minY = std::min(s.y, e.y);
                const f32 maxY = std::max(s.y, e.y);
                if (maxY <= cutY + 0.015f) {
                    outBranches.push_back(br);
                } else if (minY < cutY && maxY > cutY) {
                    if (s.y > e.y) { std::swap(s, e); std::swap(r0, r1); }
                    glm::vec3 pCut{}; f32 rCut = r0;
                    lerpSegY(s, r0, e, r1, cutY, pCut, rCut);
                    outBranches.push_back(BranchInstanceData{
                        glm::vec4{s, r0},
                        glm::vec4{pCut, rCut},
                        br.barkColorAndPhase,
                    });
                    if (!emittedCap) {
                        outBranches.push_back(BranchInstanceData{
                            glm::vec4{pCut - glm::vec3{0.0f, 0.03f, 0.0f}, rCut * 0.96f},
                            glm::vec4{pCut + glm::vec3{0.0f, 0.015f, 0.0f}, rCut * 0.94f},
                            glm::vec4{freshWood, 0.0f},
                        });
                        outBranches.push_back(BranchInstanceData{
                            glm::vec4{xformPt(pCut), rCut * 0.94f},
                            glm::vec4{xformPt(pCut + glm::vec3{0.0f, 0.05f, 0.0f}), rCut * 0.96f},
                            glm::vec4{freshWood, 0.0f},
                        });
                        emittedCap = true;
                    }
                    outBranches.push_back(BranchInstanceData{
                        glm::vec4{xformPt(pCut + glm::vec3{0.0f, 0.04f, 0.0f}), rCut},
                        glm::vec4{xformPt(e), r1},
                        br.barkColorAndPhase,
                    });
                } else {
                    outBranches.push_back(BranchInstanceData{
                        glm::vec4{xformPt(s), r0},
                        glm::vec4{xformPt(e), r1},
                        br.barkColorAndPhase,
                    });
                }
            }
            const std::size_t step = midLod ? 2U : 1U;
            for (std::size_t fi = 0; fi < tree.foliage.size(); fi += step) {
                FoliageInstanceData inst = tree.foliage[fi];
                const glm::vec3 c = xformPt(glm::vec3{inst.centerAndRadius.x, inst.centerAndRadius.y, inst.centerAndRadius.z});
                const glm::vec3 cr = xformPt(glm::vec3{inst.crownAndRot.x, inst.crownAndRot.y, inst.crownAndRot.z});
                inst.centerAndRadius = glm::vec4{c, inst.centerAndRadius.w * (midLod ? 1.24f : 1.0f)};
                inst.crownAndRot = glm::vec4{cr, inst.crownAndRot.w};
                outFoliage.push_back(inst);
            }
            return;
        }

        // 3) Standing tree with progressive Chop Notch and/or damped Axe Impact Shudder!
        const bool hasShake = (tree.shakeTimer > 0.0f);
        glm::mat4 shakeMat{1.0f};
        if (hasShake) {
            const f32 amp = std::clamp(tree.shakeTimer / 0.24f, 0.0f, 1.0f);
            const f32 ang = std::sin(tree.shakeTimer * 48.0f) * amp * 0.048f;
            const glm::vec2 dirXZ = -tree.chopFromDirXZ;
            const glm::vec3 shakeAxis{dirXZ.y, 0.0f, -dirXZ.x};
            shakeMat =
                glm::translate(glm::mat4{1.0f}, pivot) *
                glm::rotate(glm::mat4{1.0f}, ang, shakeAxis) *
                glm::translate(glm::mat4{1.0f}, -pivot);
        }
        auto xformShake = [&](const glm::vec3& p) noexcept -> glm::vec3 {
            return hasShake ? glm::vec3(shakeMat * glm::vec4(p, 1.0f)) : p;
        };

        const f32 chopAmt = std::clamp(tree.chopProgress, 0.0f, 0.96f);
        const f32 notchHalfH = std::clamp(0.11f + chopAmt * 0.08f, 0.11f, 0.20f);
        const f32 y0 = cutY - notchHalfH;
        const f32 y1 = cutY + notchHalfH;
        const glm::vec3 notchShift{-tree.chopFromDirXZ.x, 0.0f, -tree.chopFromDirXZ.y};

        for (const BranchInstanceData& br : srcBranches) {
            glm::vec3 s{br.startAndR0.x, br.startAndR0.y, br.startAndR0.z};
            glm::vec3 e{br.endAndR1.x, br.endAndR1.y, br.endAndR1.z};
            f32 r0 = br.startAndR0.w;
            f32 r1 = br.endAndR1.w;
            const f32 minY = std::min(s.y, e.y);
            const f32 maxY = std::max(s.y, e.y);
            const f32 hDistSq = (s.x - tree.basePos.x) * (s.x - tree.basePos.x) +
                                (s.z - tree.basePos.z) * (s.z - tree.basePos.z);

            if (chopAmt > 0.01f && minY < y1 && maxY > y0 && hDistSq <= (tree.baseTrunkRadius * 1.6f) * (tree.baseTrunkRadius * 1.6f)) {
                if (s.y > e.y) { std::swap(s, e); std::swap(r0, r1); }
                glm::vec3 pLow{}, pHigh{};
                f32 rLow = r0, rHigh = r1;
                lerpSegY(s, r0, e, r1, y0, pLow, rLow);
                lerpSegY(s, r0, e, r1, y1, pHigh, rHigh);
                const f32 rMid = 0.5f * (rLow + rHigh);

                if (y0 > s.y + 0.02f) {
                    outBranches.push_back(BranchInstanceData{glm::vec4{s, r0}, glm::vec4{pLow, rLow}, br.barkColorAndPhase});
                }
                // Pale fresh-cut bottom notch lip
                outBranches.push_back(BranchInstanceData{
                    glm::vec4{pLow, rLow * 0.97f},
                    glm::vec4{pLow + glm::vec3{0.0f, 0.036f, 0.0f}, rLow * 0.88f},
                    glm::vec4{freshWood, 0.0f},
                });
                // Pinched exposed heartwood core offset AWAY from axe side -> visible wedge cut mark!
                const f32 coreRad = std::max(0.055f, rMid * (1.0f - 0.68f * chopAmt));
                const glm::vec3 off = notchShift * (rMid * 0.44f * chopAmt);
                outBranches.push_back(BranchInstanceData{
                    glm::vec4{pLow + off + glm::vec3{0.0f, 0.028f, 0.0f}, coreRad},
                    glm::vec4{xformShake(pHigh + off - glm::vec3{0.0f, 0.028f, 0.0f}), coreRad},
                    glm::vec4{coreWood, 0.0f},
                });
                // Pale fresh-cut top notch lip
                outBranches.push_back(BranchInstanceData{
                    glm::vec4{xformShake(pHigh - glm::vec3{0.0f, 0.036f, 0.0f}), rHigh * 0.88f},
                    glm::vec4{xformShake(pHigh), rHigh * 0.97f},
                    glm::vec4{freshWood, 0.0f},
                });
                if (e.y > y1 + 0.02f) {
                    outBranches.push_back(BranchInstanceData{glm::vec4{xformShake(pHigh), rHigh}, glm::vec4{xformShake(e), r1}, br.barkColorAndPhase});
                }
            } else if (minY >= cutY - 0.02f && hasShake) {
                outBranches.push_back(BranchInstanceData{
                    glm::vec4{xformShake(s), r0},
                    glm::vec4{xformShake(e), r1},
                    br.barkColorAndPhase,
                });
            } else {
                outBranches.push_back(br);
            }
        }
        const std::size_t step = midLod ? 2U : 1U;
        for (std::size_t fi = 0; fi < tree.foliage.size(); fi += step) {
            FoliageInstanceData inst = tree.foliage[fi];
            if (hasShake) {
                const glm::vec3 c = xformShake(glm::vec3{inst.centerAndRadius.x, inst.centerAndRadius.y, inst.centerAndRadius.z});
                const glm::vec3 cr = xformShake(glm::vec3{inst.crownAndRot.x, inst.crownAndRot.y, inst.crownAndRot.z});
                inst.centerAndRadius = glm::vec4{c, inst.centerAndRadius.w * (midLod ? 1.24f : 1.0f)};
                inst.crownAndRot = glm::vec4{cr, inst.crownAndRot.w};
            } else if (midLod) {
                inst.centerAndRadius.w *= 1.24f;
            }
            outFoliage.push_back(inst);
        }
    };

    // Cached GPU-resident Shadow Tree instances (dedicated VBOs -> zero per-frame copy & zero pipeline stall!)
    const auto treeView = registry.view<const TreeEntity>();
    const std::size_t treeEntityCount = treeView.size();
    u64 treeVersionSum = 0ULL;
    bool anyTreeAnimating = false;
    for (const auto [te, tr] : treeView.each()) {
        (void)te;
        treeVersionSum += static_cast<u64>(tr.visualVersion);
        if (tr.falling || tr.shakeTimer > 0.0f) {
            anyTreeAnimating = true;
        }
    }
    const glm::vec3 shadowCamDelta = camTransform.position - cachedShadowCamPos_;
    const glm::vec3 shadowSunDelta = sunDir - cachedShadowSunDir_;
    const bool rebuildShadowTrees =
        anyTreeAnimating ||
        (treeVersionSum != cachedShadowTreeVersionSum_) ||
        (treeEntityCount != cachedShadowTreeCount_) ||
        (glm::dot(shadowCamDelta, shadowCamDelta) > 3.5f * 3.5f) ||
        (glm::dot(shadowSunDelta, shadowSunDelta) > 0.005f * 0.005f);

    if (rebuildShadowTrees) {
        branchInstances_.clear();
        foliageInstances_.clear();
        for (const auto [te, tree] : treeView.each()) {
            (void)te;
            if (tree.shadowBranches.empty() && tree.foliage.empty()) {
                continue;
            }
            const glm::vec3 dTree = tree.basePos - camTransform.position;
            const f32 dTreeSq = glm::dot(dTree, dTree);
            if (dTreeSq > 165.0f * 165.0f) {
                continue;
            }
            if (!tree.falling && !lightFrustum.intersectsAabb(tree.boundsMin, tree.boundsMax)) {
                continue;
            }
            if (tree.chopProgress > 0.0f || tree.falling || tree.stumpOnly || tree.shakeTimer > 0.0f) {
                emitDynamicTreeGeometry(tree, true, false, branchInstances_, foliageInstances_);
                continue;
            }
            branchInstances_.insert(branchInstances_.end(), tree.shadowBranches.begin(), tree.shadowBranches.end());
            foliageInstances_.insert(foliageInstances_.end(), tree.foliage.begin(), tree.foliage.end());
        }
        cachedShadowBranchCount_ = uploadInstances(shadowBranchMesh_, branchInstances_);
        cachedShadowFoliageCount_ = uploadInstances(shadowFoliageMesh_, foliageInstances_);
        cachedShadowCamPos_ = camTransform.position;
        cachedShadowSunDir_ = sunDir;
        cachedShadowTreeCount_ = treeEntityCount;
        cachedShadowTreeVersionSum_ = treeVersionSum;
    }
    const u32 shadowBranchCount = cachedShadowBranchCount_;
    const u32 shadowFoliageCount = cachedShadowFoliageCount_;

    // Cached GPU-resident Grass & Lily Pad VBOs dynamically scaled by Graphics Settings!
    const f32 kGrassFadeEnd = std::clamp(grassFadeEndM_, 80.0f, 440.0f);
    const f32 kGrassFadeStart = std::max(40.0f, kGrassFadeEnd * 0.76f);
    const f32 kGrassMaxColDistSq = (kGrassFadeEnd + 24.0f) * (kGrassFadeEnd + 24.0f);
    constexpr f32 kGrassShadowNearDistSq = 92.0f * 92.0f;

    const auto grassView = registry.view<const ColumnGrassData>();
    std::size_t totalGrassEntities = 0U;
    for (const auto [ge, gd] : grassView.each()) {
        (void)ge;
        totalGrassEntities += gd.instances.size() + gd.lilyPads.size();
    }
    const glm::vec3 grassCamDelta = camTransform.position - cachedGrassCamPos_;
    const bool rebuildGrass =
        (totalGrassEntities != cachedGrassTotalCount_) ||
        (glm::dot(grassCamDelta, grassCamDelta) > 2.2f * 2.2f) ||
        (glm::dot(camFwd, cachedGrassCamFwd_) < 0.992f);

    if (rebuildGrass) {
        grassInstances_.clear();
        grassFarScratch_.clear();
        lilyInstances_.clear();

        for (const auto [ge, gd] : grassView.each()) {
            (void)ge;
            if (gd.instances.empty() && gd.lilyPads.empty()) {
                continue;
            }
            const glm::vec3 center = (gd.boundsMin + gd.boundsMax) * 0.5f;
            const glm::vec3 diff = center - camTransform.position;
            const f32 distSq = glm::dot(diff, diff);
            if (distSq > kGrassMaxColDistSq) {
                continue;
            }
            const bool inCam = frustum.intersectsAabb(gd.boundsMin, gd.boundsMax);
            const bool inShadowNear = (distSq <= kGrassShadowNearDistSq) && lightFrustum.intersectsAabb(gd.boundsMin, gd.boundsMax);
            if (!inCam && !inShadowNear) {
                continue;
            }
            if (inCam && !gd.lilyPads.empty()) {
                lilyInstances_.insert(lilyInstances_.end(), gd.lilyPads.begin(), gd.lilyPads.end());
            }
            if (gd.instances.empty()) {
                continue;
            }
            if (distSq <= kGrassShadowNearDistSq) {
                grassInstances_.insert(grassInstances_.end(), gd.instances.begin(), gd.instances.end());
            } else {
                grassFarScratch_.insert(grassFarScratch_.end(), gd.instances.begin(), gd.instances.end());
            }
        }
        cachedGrassShadowCount_ = static_cast<u32>(grassInstances_.size());
        grassInstances_.insert(grassInstances_.end(), grassFarScratch_.begin(), grassFarScratch_.end());
        cachedGrassCount_ = uploadInstances(grassMesh_, grassInstances_);
        cachedLilyCount_ = uploadInstances(lilyMesh_, lilyInstances_);
        cachedGrassCamPos_ = camTransform.position;
        cachedGrassCamFwd_ = camFwd;
        cachedGrassTotalCount_ = totalGrassEntities;
    }
    const u32 grassCount = cachedGrassCount_;
    const u32 grassShadowCount = cachedGrassShadowCount_;

    // Pass 0: Render Directional Sun Shadow Map (dynamic Off / 1024 / 2048 / 4096 depth-only)
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_.id());
    glViewport(0, 0, shadowMapSize_, shadowMapSize_);
    glClear(GL_DEPTH_BUFFER_BIT);
    const auto chunkView = registry.view<const ChunkTag, const ChunkGpuMesh>();
    if (shadowsEnabled_) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.0f, 4.0f);

        glUseProgram(shadowBlockProgram_.id());
    glProgramUniformMatrix4fv(shadowBlockProgram_.id(), locShadowBlockLightVp_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
    for (const auto [entity, tag, gpuMesh] : chunkView.each()) {
        (void)entity;
        if (gpuMesh.opaqueIndexCount == 0U) {
            continue;
        }
        const glm::vec3 worldOrigin{
            static_cast<f32>(tag.coord.x * kChunkSize),
            static_cast<f32>(tag.coord.y * kChunkSize),
            static_cast<f32>(tag.coord.z * kChunkSize),
        };
        if (!lightFrustum.intersectsAabb(worldOrigin - glm::vec3{0.0f, 0.5f, 0.0f}, worldOrigin + chunkExtent)) {
            continue;
        }
        const glm::mat4 model = glm::translate(glm::mat4{1.0f}, worldOrigin);
        glProgramUniformMatrix4fv(shadowBlockProgram_.id(), locShadowBlockModel_, 1, GL_FALSE, glm::value_ptr(model));
        glBindVertexArray(gpuMesh.vao.id());
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(gpuMesh.opaqueIndexCount), GL_UNSIGNED_INT, nullptr);
    }

    if (shadowBranchCount > 0U || shadowFoliageCount > 0U) {
        glUseProgram(shadowTreeProgram_.id());
        glProgramUniformMatrix4fv(shadowTreeProgram_.id(), locShadowTreeLightVp_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(shadowTreeProgram_.id(), locShadowTreeTimeSec_, timeSec);
        if (locShadowTreeWind_ >= 0) {
            glProgramUniform3f(
                shadowTreeProgram_.id(),
                locShadowTreeWind_,
                hudWind.globalFlowDirXZ.x,
                hudWind.globalFlowDirXZ.y,
                hudWind.localSpeedMs);
        }
        if (locShadowTreeSeasonParams_ >= 0) {
            const glm::vec4 sp = sky.season.shaderParams();
            glProgramUniform4fv(shadowTreeProgram_.id(), locShadowTreeSeasonParams_, 1, glm::value_ptr(sp));
        }
        if (shadowBranchCount > 0U) {
            glProgramUniform1i(shadowTreeProgram_.id(), locShadowTreeIsFoliage_, 0);
            glBindVertexArray(shadowBranchMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(shadowBranchMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(shadowBranchCount));
        }
        if (shadowFoliageCount > 0U) {
            glDisable(GL_CULL_FACE);
            glBindTextureUnit(2, foliageArrayTex_.id());
            glProgramUniform1i(shadowTreeProgram_.id(), locShadowTreeIsFoliage_, 1);
            glBindVertexArray(shadowFoliageMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(shadowFoliageMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(shadowFoliageCount));
            glEnable(GL_CULL_FACE);
        }
    }

    if (grassShadowCount > 0U) {
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(3, grassArrayTex_.id());
        glUseProgram(shadowGrassProgram_.id());
        glProgramUniformMatrix4fv(shadowGrassProgram_.id(), locShadowGrassLightVp_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(shadowGrassProgram_.id(), locShadowGrassTimeSec_, timeSec);
        glProgramUniform3fv(shadowGrassProgram_.id(), locShadowGrassCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(shadowGrassProgram_.id(), locShadowGrassFadeStart_, 75.0f);
        glProgramUniform1f(shadowGrassProgram_.id(), locShadowGrassFadeEnd_, 95.0f);
        if (locShadowGrassPlayerBend_ >= 0) {
            const glm::vec4 bend = playerState.visible
                ? glm::vec4{playerState.worldPos + glm::vec3{0.0f, 0.85f, 0.0f}, 1.35f}
                : glm::vec4{0.0f};
            glProgramUniform4fv(shadowGrassProgram_.id(), locShadowGrassPlayerBend_, 1, glm::value_ptr(bend));
        }
        glBindVertexArray(grassMesh_.vao.id());
        glDrawElementsInstanced(
            GL_TRIANGLES,
            static_cast<GLsizei>(grassMesh_.indexCount),
            GL_UNSIGNED_INT,
            nullptr,
            static_cast<GLsizei>(grassShadowCount));
        glEnable(GL_CULL_FACE);
    }

    glDisable(GL_POLYGON_OFFSET_FILL);
    } // end if (shadowsEnabled_)
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, safeW, safeH);
    glClearColor(skyColor.r, skyColor.g, skyColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBindTextureUnit(4, shadowDepthTex_.id());

    glUseProgram(blockProgram_.id());
    glProgramUniformMatrix4fv(blockProgram_.id(), locViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
    glProgramUniformMatrix4fv(blockProgram_.id(), locLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
    glProgramUniform3fv(blockProgram_.id(), locSunDir_, 1, glm::value_ptr(sunDir));
    glProgramUniform3fv(blockProgram_.id(), locCameraPos_, 1, glm::value_ptr(camTransform.position));
    glProgramUniform1f(blockProgram_.id(), locTimeSec_, timeSec);
    glProgramUniform1f(blockProgram_.id(), locFogStart_, fogEnd * 0.52f);
    glProgramUniform1f(blockProgram_.id(), locFogEnd_, fogEnd);
    uploadSkyUniforms(blockProgram_.id(), blockSkyLocs_, sky, pointLights);
    glBindTextureUnit(0, blockAtlas_.id());
    glBindTextureUnit(2, foliageArrayTex_.id());

    // Collect frustum-visible near 3D chunks and sort front-to-back for hardware Early-Z rejection!
    struct VisibleChunkDraw {
        glm::vec3 worldOrigin;
        GLuint vao;
        u32 opaqueIndexCount;
        u32 indexCount;
        f32 distSq;
    };
    std::vector<VisibleChunkDraw> visibleChunks;
    visibleChunks.reserve(256);

    for (const auto [entity, tag, gpuMesh] : chunkView.each()) {
        (void)entity;
        if (gpuMesh.empty()) {
            continue;
        }
        const glm::vec3 worldOrigin{
            static_cast<f32>(tag.coord.x * kChunkSize),
            static_cast<f32>(tag.coord.y * kChunkSize),
            static_cast<f32>(tag.coord.z * kChunkSize),
        };
        if (!frustum.intersectsAabb(worldOrigin - glm::vec3{0.0f, 0.5f, 0.0f}, worldOrigin + chunkExtent)) {
            ++stats.chunksCulled;
            continue;
        }
        const glm::vec3 d = (worldOrigin + glm::vec3{8.0f}) - camTransform.position;
        visibleChunks.push_back(VisibleChunkDraw{
            worldOrigin,
            gpuMesh.vao.id(),
            gpuMesh.opaqueIndexCount,
            gpuMesh.indexCount,
            d.x * d.x + d.y * d.y + d.z * d.z,
        });
    }

    std::sort(
        visibleChunks.begin(),
        visibleChunks.end(),
        [](const VisibleChunkDraw& a, const VisibleChunkDraw& b) noexcept { return a.distSq < b.distSq; });

    // Pass 1A: Pure Opaque Terrain & Trunks (ZERO discard -> 100% Hardware Early-Z!)
    for (const VisibleChunkDraw& draw : visibleChunks) {
        if (draw.opaqueIndexCount == 0U) {
            continue;
        }
        const glm::mat4 model = glm::translate(glm::mat4{1.0f}, draw.worldOrigin);
        glProgramUniformMatrix4fv(blockProgram_.id(), locModel_, 1, GL_FALSE, glm::value_ptr(model));
        glBindVertexArray(draw.vao);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(draw.opaqueIndexCount), GL_UNSIGNED_INT, nullptr);
        ++stats.chunksDrawn;
        stats.trianglesDrawn += draw.opaqueIndexCount / 3U;
    }

    // Pass 1B: Fluffy Crossed-X Voxel Leaves (drawn AFTER opaque terrain so hidden leaves are Early-Z rejected!)
    glDisable(GL_CULL_FACE);
    glBindTextureUnit(2, foliageArrayTex_.id());
    glUseProgram(leafProgram_.id());
    glProgramUniformMatrix4fv(leafProgram_.id(), locLeafViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
    glProgramUniformMatrix4fv(leafProgram_.id(), locLeafLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
    glProgramUniform3fv(leafProgram_.id(), locLeafSunDir_, 1, glm::value_ptr(sunDir));
    glProgramUniform3fv(leafProgram_.id(), locLeafCameraPos_, 1, glm::value_ptr(camTransform.position));
    glProgramUniform1f(leafProgram_.id(), locLeafTimeSec_, timeSec);
    glProgramUniform1f(leafProgram_.id(), locLeafFogStart_, fogEnd * 0.52f);
    glProgramUniform1f(leafProgram_.id(), locLeafFogEnd_, fogEnd);
    uploadSkyUniforms(leafProgram_.id(), leafSkyLocs_, sky, pointLights);

    for (const VisibleChunkDraw& draw : visibleChunks) {
        if (draw.indexCount <= draw.opaqueIndexCount) {
            continue;
        }
        const u32 leafCount = draw.indexCount - draw.opaqueIndexCount;
        const glm::mat4 model = glm::translate(glm::mat4{1.0f}, draw.worldOrigin);
        glProgramUniformMatrix4fv(leafProgram_.id(), locLeafModel_, 1, GL_FALSE, glm::value_ptr(model));
        glBindVertexArray(draw.vao);
        const std::uintptr_t byteOffset = static_cast<std::uintptr_t>(draw.opaqueIndexCount) * sizeof(u32);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(leafCount),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(byteOffset));
        stats.trianglesDrawn += leafCount / 3U;
    }
    glEnable(GL_CULL_FACE);

    // Pass 1.5: Per-Block 16x16 Pixel Paint Overlays (1 draw call, polygon-offset flush on top of block meshes!)
    if (paintOverlayMesh_.indexCount > 0U) {
        glUseProgram(paintOverlayProgram_.id());
        glBindTextureUnit(4, shadowDepthTex_.id());
        glProgramUniformMatrix4fv(paintOverlayProgram_.id(), locPaintViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(paintOverlayProgram_.id(), locPaintLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform3fv(paintOverlayProgram_.id(), locPaintSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform3fv(paintOverlayProgram_.id(), locPaintCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(paintOverlayProgram_.id(), locPaintTimeSec_, timeSec);
        glProgramUniform1f(paintOverlayProgram_.id(), locPaintFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(paintOverlayProgram_.id(), locPaintFogEnd_, fogEnd);
        uploadSkyUniforms(paintOverlayProgram_.id(), paintOverlaySkyLocs_, sky, pointLights);

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.5f, -6.0f);
        glBindVertexArray(paintOverlayMesh_.vao.id());
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(paintOverlayMesh_.indexCount), GL_UNSIGNED_INT, nullptr);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        stats.trianglesDrawn += paintOverlayMesh_.indexCount / 3U;
    }

    // Pass 2: Distant Multi-Tier Voxel LOD Rings (frustum-culled & sorted front-to-back for Early-Z!)
    const auto lodView = registry.view<const LodTileTag, const LodGpuMesh>();
    if (lodView.begin() != lodView.end()) {
        struct VisibleLodDraw {
            GLuint vao;
            u32 indexCount;
            f32 distSq;
        };
        std::vector<VisibleLodDraw> visibleLod;
        visibleLod.reserve(96);

        for (const auto [entity, tag, gpuMesh] : lodView.each()) {
            (void)entity;
            if (gpuMesh.empty()) {
                continue;
            }
            if (!frustum.intersectsAabb(tag.boundsMin, tag.boundsMax)) {
                continue;
            }
            const glm::vec3 center = (tag.boundsMin + tag.boundsMax) * 0.5f;
            const glm::vec3 d = center - camTransform.position;
            visibleLod.push_back(VisibleLodDraw{
                gpuMesh.vao.id(),
                gpuMesh.indexCount,
                d.x * d.x + d.y * d.y + d.z * d.z,
            });
        }

        if (!visibleLod.empty()) {
            std::sort(
                visibleLod.begin(),
                visibleLod.end(),
                [](const VisibleLodDraw& a, const VisibleLodDraw& b) noexcept { return a.distSq < b.distSq; });

            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(1.0f, 1.0f);
            glUseProgram(lodProgram_.id());
            glProgramUniformMatrix4fv(lodProgram_.id(), locLodViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
            glProgramUniformMatrix4fv(lodProgram_.id(), locLodLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
            glProgramUniform3fv(lodProgram_.id(), locLodSunDir_, 1, glm::value_ptr(sunDir));
            glProgramUniform3fv(lodProgram_.id(), locLodCameraPos_, 1, glm::value_ptr(camTransform.position));
            glProgramUniform1f(lodProgram_.id(), locLodTimeSec_, timeSec);
            glProgramUniform2i(lodProgram_.id(), locLodLoadedOrigin_, loadedMaskOrigin.x, loadedMaskOrigin.z);
            glProgramUniform1f(lodProgram_.id(), locLodFogStart_, fogEnd * 0.52f);
            glProgramUniform1f(lodProgram_.id(), locLodFogEnd_, fogEnd);
            uploadSkyUniforms(lodProgram_.id(), lodSkyLocs_, sky, pointLights);
            glBindTextureUnit(1, loadedColumnMaskTex_.id());

            for (const VisibleLodDraw& draw : visibleLod) {
                glBindVertexArray(draw.vao);
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(draw.indexCount), GL_UNSIGNED_INT, nullptr);
                ++stats.lodTilesDrawn;
                stats.trianglesDrawn += draw.indexCount / 3U;
            }
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
    }

    // Shared multi-tier volumetric LOD tree builder (eliminates "single-ball lollipop" distant trees!)
    auto pushLayeredLodTree = [&](const glm::vec3& basePos,
                                  f32 height,
                                  f32 crownRad,
                                  f32 trunkRad,
                                  const glm::vec3& barkCol,
                                  const glm::vec3& leafCol,
                                  f32 foliageLayer,
                                  f32 yawRad,
                                  bool threeTiers,
                                  f32 speciesId) {
        const bool isConifer = (foliageLayer > 0.5f);
        branchInstances_.push_back(BranchInstanceData{
            glm::vec4{basePos, trunkRad},
            glm::vec4{basePos + glm::vec3{0.0f, height * (isConifer ? 0.82f : 0.64f), 0.0f}, trunkRad * 0.35f},
            glm::vec4{barkCol, 0.0f},
        });

        const f32 cY = std::cos(yawRad);
        const f32 sY = std::sin(yawRad);
        if (isConifer) {
            // Tiered conical evergreen spire (wide shaded skirt -> mid tier -> sunlit spire peak)
            const glm::vec3 crownCenter = basePos + glm::vec3{0.0f, height * 0.54f, 0.0f};
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{0.0f, height * 0.40f, 0.0f}, crownRad * 0.92f},
                glm::vec4{crownCenter, yawRad},
                glm::vec4{leafCol, 0.78f},
                glm::vec4{0.0f, 1.0f, 0.0f, speciesId},
            });
            if (threeTiers) {
                foliageInstances_.push_back(FoliageInstanceData{
                    glm::vec4{basePos + glm::vec3{cY * 0.15f, height * 0.63f, sY * 0.15f}, crownRad * 0.70f},
                    glm::vec4{crownCenter, yawRad + 2.1f},
                    glm::vec4{leafCol, 0.92f},
                    glm::vec4{0.33f, 1.0f, 1.0f, speciesId},
                });
            }
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{0.0f, height * 0.84f, 0.0f}, crownRad * 0.46f},
                glm::vec4{crownCenter, yawRad + 4.2f},
                glm::vec4{leafCol, 1.06f},
                glm::vec4{0.67f, 1.0f, 2.0f, speciesId},
            });
        } else {
            // Asymmetric multi-lobe broadleaf canopy sharing one spherical crownCenter
            const glm::vec3 crownCenter = basePos + glm::vec3{0.0f, height * 0.66f, 0.0f};
            const f32 off = crownRad * 0.36f;
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{-cY * off * 0.6f, height * 0.58f, -sY * off * 0.6f}, crownRad * 0.84f},
                glm::vec4{crownCenter, yawRad},
                glm::vec4{leafCol, 0.82f},
                glm::vec4{0.0f, 0.0f, 0.0f, speciesId},
            });
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{cY * off * 0.85f, height * 0.76f, sY * off * 0.85f}, crownRad * 0.72f},
                glm::vec4{crownCenter, yawRad + 2.2f},
                glm::vec4{leafCol, 1.04f},
                glm::vec4{0.35f, 0.0f, 1.0f, speciesId},
            });
            if (threeTiers) {
                foliageInstances_.push_back(FoliageInstanceData{
                    glm::vec4{basePos + glm::vec3{-sY * off * 0.85f, height * 0.68f, cY * off * 0.85f}, crownRad * 0.68f},
                    glm::vec4{crownCenter, yawRad + 4.3f},
                    glm::vec4{leafCol, 0.94f},
                    glm::vec4{0.70f, 0.0f, 2.0f, speciesId},
                });
            }
        }
    };

    // Pass 3: GPU-Resident Cached Instanced 3D Trees (rebuilds only on camera/world delta or active FloatingBody!)
    const auto floatView = registry.view<const FloatingBody>();
    const std::size_t lodTileCount = lodView.size_hint();
    const glm::vec3 treeCamDelta = camTransform.position - cachedTreeCamPos_;
    const bool rebuildMainTrees =
        anyTreeAnimating ||
        (treeVersionSum != cachedTreeVersionSum_) ||
        (floatView.begin() != floatView.end()) ||
        (treeEntityCount != cachedTreeEntityCount_) ||
        (lodTileCount != cachedLodTileCount_) ||
        (glm::dot(treeCamDelta, treeCamDelta) > 2.2f * 2.2f) ||
        (glm::dot(camFwd, cachedTreeCamFwd_) < 0.992f);

    if (rebuildMainTrees) {
        branchInstances_.clear();
        foliageInstances_.clear();
        u32 treesDrawnCount = 0U;
        for (const auto [entity, tree] : treeView.each()) {
            (void)entity;
            if (tree.branches.empty() && tree.foliage.empty()) {
                continue;
            }
            const glm::vec3 toTree = tree.basePos - camTransform.position;
            const f32 distSq = glm::dot(toTree, toTree);
            if (distSq > 512.0f * 512.0f) {
                continue;
            }
            if (!tree.falling && !frustum.intersectsAabb(tree.boundsMin, tree.boundsMax)) {
                continue;
            }

            const bool isDynamicTree = (tree.chopProgress > 0.0f || tree.falling || tree.stumpOnly || tree.shakeTimer > 0.0f);
            ++treesDrawnCount;

            if (isDynamicTree) {
                emitDynamicTreeGeometry(tree, false, false, branchInstances_, foliageInstances_);
                continue;
            }

            // Full 3D detail across entire visible line of sight (zero midLod thinning or farLod blob downgrade!)
            branchInstances_.insert(branchInstances_.end(), tree.branches.begin(), tree.branches.end());
            foliageInstances_.insert(foliageInstances_.end(), tree.foliage.begin(), tree.foliage.end());
        }

        // Also push distant LOD forest tree impostors (outside directional near-chunk radius out to 1650m!)
        if (lodTreeQuality_ != LodTreeQuality::Off) {
            const f32 maxLodTreeDist = (lodTreeQuality_ == LodTreeQuality::High) ? 1650.0f : 920.0f;
            const f32 kLodTreeMaxDistSq = maxLodTreeDist * maxLodTreeDist;
            constexpr f32 kLodTreeThreeTierDistSq = 820.0f * 820.0f;
            const f32 nearBackCut = std::max(80.0f, nearChunkRadiusM_ - 56.0f);
            const f32 nearFwdCut = nearChunkRadiusM_ + 48.0f;
            for (const auto [le, ltag, lgpu] : lodView.each()) {
                (void)le;
                (void)lgpu;
                if (ltag.trees.empty()) {
                    continue;
                }
                if (!frustum.intersectsAabb(ltag.boundsMin, ltag.boundsMax)) {
                    continue;
                }
                for (const LodTreeImpostor& imp : ltag.trees) {
                    const glm::vec3 d = imp.basePos - camTransform.position;
                    const f32 dSq = glm::dot(d, d);
                    if (dSq > kLodTreeMaxDistSq) {
                        continue;
                    }
                    const f32 horizDist = std::hypot(d.x, d.z);
                    const f32 dotFwd = (horizDist > 1.0f) ? ((d.x * fwdXZ.x + d.z * fwdXZ.z) / horizDist) : 1.0f;
                    const f32 coneT = std::clamp((dotFwd + 0.25f) / 0.90f, 0.0f, 1.0f);
                    const f32 smoothT = coneT * coneT * (3.0f - 2.0f * coneT);
                    const f32 nearTreeCut = nearBackCut + (nearFwdCut - nearBackCut) * smoothT;
                    if (horizDist < nearTreeCut) {
                        continue;
                    }
                    const f32 trunkRad = std::max(0.24f, imp.crownRadius * 0.14f);
                    pushLayeredLodTree(
                        imp.basePos,
                        imp.height,
                        imp.crownRadius,
                        trunkRad,
                        glm::vec3{0.31f, 0.23f, 0.16f},
                        imp.foliageColor,
                        imp.foliageLayer,
                        imp.yawRad,
                        dSq < kLodTreeThreeTierDistSq,
                        static_cast<f32>(static_cast<u8>(imp.species)));
                    ++treesDrawnCount;
                }
            }
        }

        // Also push buoyant FloatingBody wooden logs into the instanced branch pass!
        for (const auto [fe, fb] : floatView.each()) {
            (void)fe;
            const glm::vec3 axis{std::cos(fb.yawRad), 0.0f, std::sin(fb.yawRad)};
            const glm::vec3 halfAxis = axis * (fb.length * 0.5f);
            branchInstances_.push_back(BranchInstanceData{
                glm::vec4{fb.position - halfAxis, fb.radius},
                glm::vec4{fb.position + halfAxis, fb.radius},
                glm::vec4{0.56f, 0.36f, 0.18f, 0.0f},
            });
        }

        cachedBranchCount_ = uploadInstances(branchMesh_, branchInstances_);
        cachedFoliageCount_ = uploadInstances(foliageMesh_, foliageInstances_);
        cachedTreesDrawn_ = treesDrawnCount;
        cachedTreeCamPos_ = camTransform.position;
        cachedTreeCamFwd_ = camFwd;
        cachedTreeEntityCount_ = treeEntityCount;
        cachedTreeVersionSum_ = treeVersionSum;
        cachedLodTileCount_ = lodTileCount;
    }

    stats.treesDrawn += cachedTreesDrawn_;
    const u32 branchCount = cachedBranchCount_;
    const u32 foliageCount = cachedFoliageCount_;
    if (branchCount > 0U || foliageCount > 0U) {
        glUseProgram(treeProgram_.id());
        glProgramUniformMatrix4fv(treeProgram_.id(), locTreeViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(treeProgram_.id(), locTreeLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(treeProgram_.id(), locTreeTimeSec_, timeSec);
        glProgramUniform3fv(treeProgram_.id(), locTreeCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform3fv(treeProgram_.id(), locTreeSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform1f(treeProgram_.id(), locTreeFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(treeProgram_.id(), locTreeFogEnd_, fogEnd);
        if (locTreeWind_ >= 0) {
            glProgramUniform3f(
                treeProgram_.id(),
                locTreeWind_,
                hudWind.globalFlowDirXZ.x,
                hudWind.globalFlowDirXZ.y,
                hudWind.localSpeedMs);
        }
        if (locTreePlayerBend_ >= 0) {
            const glm::vec4 bend = playerState.visible
                ? glm::vec4{playerState.worldPos + glm::vec3{0.0f, 1.0f, 0.0f}, 1.65f}
                : glm::vec4{0.0f};
            glProgramUniform4fv(treeProgram_.id(), locTreePlayerBend_, 1, glm::value_ptr(bend));
        }
        uploadSkyUniforms(treeProgram_.id(), treeSkyLocs_, sky, pointLights);

        if (branchCount > 0U) {
            glProgramUniform1i(treeProgram_.id(), locTreeIsFoliage_, 0);
            glBindVertexArray(branchMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(branchMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(branchCount));
            stats.trianglesDrawn += (branchMesh_.indexCount / 3U) * branchCount;
        }
        if (foliageCount > 0U) {
            glDisable(GL_CULL_FACE);
            glBindTextureUnit(2, foliageArrayTex_.id());
            glProgramUniform1i(treeProgram_.id(), locTreeIsFoliage_, 1);
            glBindVertexArray(foliageMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(foliageMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(foliageCount));
            stats.trianglesDrawn += (foliageMesh_.indexCount / 3U) * foliageCount;
            glEnable(GL_CULL_FACE);
        }
    }

    // Pass 3.5: Instanced 1-Block Short Grass & 2-Block Tall Forest/Meadow Grass (1 Draw Call, VBO already uploaded!)
    if (grassCount > 0U) {
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(3, grassArrayTex_.id());
        glUseProgram(grassProgram_.id());
        glProgramUniformMatrix4fv(grassProgram_.id(), locGrassViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(grassProgram_.id(), locGrassLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(grassProgram_.id(), locGrassTimeSec_, timeSec);
        glProgramUniform3fv(grassProgram_.id(), locGrassCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(grassProgram_.id(), locGrassFadeStart_, kGrassFadeStart);
        glProgramUniform1f(grassProgram_.id(), locGrassFadeEnd_, kGrassFadeEnd);
        glProgramUniform3fv(grassProgram_.id(), locGrassSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform1f(grassProgram_.id(), locGrassFogStart_, fogEnd * 0.42f);
        glProgramUniform1f(grassProgram_.id(), locGrassFogEnd_, fogEnd);
        if (locGrassWind_ >= 0) {
            glProgramUniform3f(
                grassProgram_.id(),
                locGrassWind_,
                hudWind.globalFlowDirXZ.x,
                hudWind.globalFlowDirXZ.y,
                hudWind.localSpeedMs);
        }
        if (locGrassPlayerBend_ >= 0) {
            const glm::vec4 bend = playerState.visible
                ? glm::vec4{playerState.worldPos + glm::vec3{0.0f, 0.85f, 0.0f}, 1.35f}
                : glm::vec4{0.0f};
            glProgramUniform4fv(grassProgram_.id(), locGrassPlayerBend_, 1, glm::value_ptr(bend));
        }
        uploadSkyUniforms(grassProgram_.id(), grassSkyLocs_, sky, pointLights);

        glBindVertexArray(grassMesh_.vao.id());
        glDrawElementsInstanced(
            GL_TRIANGLES,
            static_cast<GLsizei>(grassMesh_.indexCount),
            GL_UNSIGNED_INT,
            nullptr,
            static_cast<GLsizei>(grassCount));
        stats.trianglesDrawn += (grassMesh_.indexCount / 3U) * grassCount;
        glEnable(GL_CULL_FACE);
    }

    // Pass 3.6: 3D Blockbench Props (Campfires, Firewood Logs, Player Rig, Skeleton Warriors, Shattered Bones & Shards)
    const bool drawPlayer = playerState.visible && !playerBoneMeshes_.empty() && static_cast<bool>(playerTex_);
    const bool drawSkeletons = !skeletons.empty() && !skeletonBoneMeshes_.empty() && static_cast<bool>(skeletonTex_);
    const bool drawSkeletonDebris = !skeletonDebris.empty() && !skeletonBoneMeshes_.empty() && static_cast<bool>(skeletonTex_);
    const bool drawPlacedTorches = !placedTorches.empty() &&
        (toolModels_[static_cast<std::size_t>(ToolKind::TorchLit)].handleMesh.indexCount > 0U);
    const bool drawShards = !fractureShards.empty();
    const bool hasSolidGhostBase = std::any_of(
        ghostBlueprints.begin(),
        ghostBlueprints.end(),
        [](const GhostBlueprintRenderInstance& gb) noexcept {
            return gb.kind == BlueprintKind::Campfire && gb.stonesComplete;
        });
    if ((!campfires.empty() && campfireMeshes_[0].indexCount > 0U) ||
        (!logProps.empty() && firewoodMesh_.indexCount > 0U) ||
        drawPlayer ||
        drawSkeletons ||
        drawSkeletonDebris ||
        drawPlacedTorches ||
        drawShards ||
        (hasSolidGhostBase && campfireMeshes_[2].indexCount > 0U)) {
        glUseProgram(propProgram_.id());
        glProgramUniformMatrix4fv(propProgram_.id(), locPropViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(propProgram_.id(), locPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform3fv(propProgram_.id(), locPropSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform3fv(propProgram_.id(), locPropCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(propProgram_.id(), locPropFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(propProgram_.id(), locPropFogEnd_, fogEnd);
        glProgramUniform1f(propProgram_.id(), locPropTimeSec_, timeSec);
        if (locPropGhostAlpha_ >= 0) {
            glProgramUniform1f(propProgram_.id(), locPropGhostAlpha_, 1.0f);
        }
        if (locPropTintColor_ >= 0) {
            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
        }
        uploadSkyUniforms(propProgram_.id(), propSkyLocs_, sky, pointLights);

        if (hasSolidGhostBase && campfireMeshes_[2].indexCount > 0U) {
            glBindTextureUnit(0, campfireTex_.id());
            glBindVertexArray(campfireMeshes_[2].vao.id());
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            for (const GhostBlueprintRenderInstance& gb : ghostBlueprints) {
                if (gb.kind != BlueprintKind::Campfire || !gb.stonesComplete) {
                    continue;
                }
                const glm::mat4 model =
                    glm::translate(glm::mat4{1.0f}, gb.worldPos) *
                    glm::rotate(glm::mat4{1.0f}, gb.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
                glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(model));
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(campfireMeshes_[2].indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += campfireMeshes_[2].indexCount / 3U;
            }
        }

        if (!campfires.empty() && campfireMeshes_[0].indexCount > 0U) {
            glBindTextureUnit(0, campfireTex_.id());
            for (const CampfireRenderInstance& cf : campfires) {
                const glm::vec3 bMin = cf.worldPos + glm::vec3{-0.55f, 0.0f, -0.55f};
                const glm::vec3 bMax = cf.worldPos + glm::vec3{ 0.55f, 0.65f,  0.55f};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }
                const std::size_t stageIdx = std::min<std::size_t>(cf.burnStage, 2U);
                const PropGpuMesh& stageMesh = (campfireMeshes_[stageIdx].indexCount > 0U)
                    ? campfireMeshes_[stageIdx]
                    : campfireMeshes_[0];
                const glm::mat4 model =
                    glm::translate(glm::mat4{1.0f}, cf.worldPos) *
                    glm::rotate(glm::mat4{1.0f}, cf.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
                glBindVertexArray(stageMesh.vao.id());
                glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(model));
                glProgramUniform1f(propProgram_.id(), locPropLit_, cf.lit ? 1.0f : 0.0f);
                if (locPropCharAmount_ >= 0) {
                    glProgramUniform1f(propProgram_.id(), locPropCharAmount_, cf.charAmount);
                }
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(stageMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += stageMesh.indexCount / 3U;
            }
        }

        if (!logProps.empty() && firewoodMesh_.indexCount > 0U) {
            glBindVertexArray(firewoodMesh_.vao.id());
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            u8 boundSpecies = 255U;
            for (const LogRenderInstance& lg : logProps) {
                const f32 sc = std::max(0.25f, lg.scale);
                const glm::vec3 bMin = lg.worldPos + glm::vec3{-0.55f * sc, 0.0f, -0.55f * sc};
                const glm::vec3 bMax = lg.worldPos + glm::vec3{ 0.55f * sc, 0.30f * sc,  0.55f * sc};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }
                const u8 sp = std::min<u8>(lg.species, static_cast<u8>(firewoodTextures_.size() - 1U));
                if (sp != boundSpecies && firewoodTextures_[sp]) {
                    glBindTextureUnit(0, firewoodTextures_[sp].id());
                    boundSpecies = sp;
                }
                const glm::mat4 model =
                    glm::translate(glm::mat4{1.0f}, lg.worldPos) *
                    glm::rotate(glm::mat4{1.0f}, lg.yawRad, glm::vec3{0.0f, 1.0f, 0.0f}) *
                    glm::scale(glm::mat4{1.0f}, glm::vec3{sc});
                glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(model));
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(firewoodMesh_.indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += firewoodMesh_.indexCount / 3U;
            }
        }

        if (drawPlayer) {
            glBindTextureUnit(0, playerTex_.id());
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }

            const glm::mat4 rootMat =
                glm::translate(glm::mat4{1.0f}, playerState.worldPos) *
                glm::rotate(glm::mat4{1.0f}, playerState.bodyYawRad, glm::vec3{0.0f, 1.0f, 0.0f});

            std::array<BbPoseOverride, 8> overrides{};
            std::size_t overrideCount = 0U;
            overrides[overrideCount++] = BbPoseOverride{
                "head",
                glm::vec3{playerState.headPitchDeg, playerState.headYawOffsetDeg, 0.0f},
                glm::vec3{0.0f},
            };

            const bool useFireActionAnim =
                (playerState.fireAction != FireActionKind::None) &&
                (playerState.fireActionProgress01 > 0.0f);
            const bool useEquipAnim =
                !useFireActionAnim &&
                (playerState.equipPhase != EquipAnimPhase::None) &&
                (playerState.equipProgress01 > 0.0f && playerState.equipProgress01 < 1.0f);
            const bool useCombatPose =
                !useFireActionAnim &&
                !useEquipAnim &&
                (playerState.combatPose.blendWeight > 0.01f) &&
                (playerState.swingProgress01 <= 0.0f);
            const bool useFishingPose =
                !useFireActionAnim &&
                !useEquipAnim &&
                !useCombatPose &&
                (playerState.heldItem.tool == ToolKind::FishingRod) &&
                (playerState.fishing.state != FishingState::Idle);
            const f32 combatBlendW = useCombatPose ? std::clamp(playerState.combatPose.blendWeight, 0.0f, 1.0f) : 0.0f;
            f32 equipDampen = 0.0f;
            f32 equipWristPitchDeg = 0.0f;
            f32 equipWristRollDeg = 0.0f;

            if (useFireActionAnim) {
                const f32 p = std::clamp(playerState.fireActionProgress01, 0.0f, 1.0f);
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.55f);
                equipDampen = 1.0f;
                if (playerState.fireAction == FireActionKind::FirestarterSpin) {
                    // Authentic two-handed wooden hand-drill spinning animation!
                    const f32 spinSpeed = 24.0f + 12.0f * p;
                    const f32 rub = std::sin(timeSec * spinSpeed);
                    overrides[overrideCount++] = BbPoseOverride{
                        "torso",
                        glm::vec3{-20.0f * uprightKeep, 4.0f * rub, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{52.0f + 5.0f * rub, 22.0f, -14.0f},
                        glm::vec3{-0.04f, -0.02f, -0.05f + 0.03f * rub},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{46.0f - 4.0f * rub, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_l",
                        glm::vec3{52.0f - 5.0f * rub, -22.0f, 14.0f},
                        glm::vec3{0.04f, -0.02f, -0.05f - 0.03f * rub},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_l",
                        glm::vec3{46.0f + 4.0f * rub, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = 52.0f; // Keep spindle vertical pointing down into hearth board!
                    equipWristRollDeg  = 28.0f * rub;
                } else if (playerState.fireAction == FireActionKind::FlintStrike) {
                    // Crisp two-handed Flint & Steel downward spark strikes!
                    const f32 cycle = std::fmod(p * 2.0f, 1.0f);
                    const f32 snap = std::sin(cycle * 3.14159265f);
                    overrides[overrideCount++] = BbPoseOverride{
                        "torso",
                        glm::vec3{-12.0f * uprightKeep, -8.0f + 16.0f * snap, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{74.0f - 26.0f * snap, 18.0f + 14.0f * snap, -12.0f},
                        glm::vec3{0.0f, 0.0f, -0.06f * snap},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{52.0f - 20.0f * snap, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_l",
                        glm::vec3{56.0f, -24.0f, 12.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_l",
                        glm::vec3{48.0f, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -18.0f - 32.0f * snap;
                    equipWristRollDeg  = 24.0f * snap;
                } else {
                    // TorchDip: smoothly reach out and hold/dip the torch head right into the fire source for 1.5s!
                    const f32 ease = std::clamp(p / 0.22f, 0.0f, 1.0f);
                    const f32 sway = std::sin(timeSec * 5.2f) * 2.5f;
                    const f32 fpsPitch = playerState.hideHead
                        ? std::clamp(playerState.headPitchDeg * 0.45f, -35.0f, 35.0f)
                        : 0.0f;
                    overrides[overrideCount++] = BbPoseOverride{
                        "torso",
                        glm::vec3{-10.0f * ease * uprightKeep, 10.0f * ease, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{66.0f * ease + fpsPitch + sway, 14.0f * ease, -6.0f * ease},
                        glm::vec3{0.0f, -0.02f * ease, -0.10f * ease},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{22.0f * ease, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -34.0f * ease + sway;
                    equipWristRollDeg  = 12.0f * ease;
                }
            } else if (useEquipAnim) {
                // Smooth over-the-shoulder draw (unsheathe) & holster (sheathe) animation!
                // Bell curve peaks at t = 0.50 right when the palm touches the tool hilt on the back.
                const f32 p = std::clamp(playerState.equipProgress01, 0.0f, 1.0f);
                const f32 rawBell = std::sin(p * 3.14159265f);
                const f32 reach = rawBell * rawBell * (3.0f - 2.0f * rawBell);
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.55f);
                const bool leftShoulder = (playerState.equipHolsterSlot == 1U);
                equipDampen = std::clamp(reach * 1.15f, 0.0f, 1.0f);

                const glm::vec3 torsoTwist = leftShoulder
                    ? glm::vec3{4.0f, 18.0f, 0.0f}
                    : glm::vec3{4.0f, -14.0f, 0.0f};
                const glm::vec3 armUpReach = leftShoulder
                    ? glm::vec3{148.0f, 10.0f, 26.0f}
                    : glm::vec3{148.0f, -6.0f, 12.0f};
                const glm::vec3 armLowReach = leftShoulder
                    ? glm::vec3{114.0f, 0.0f, 0.0f}
                    : glm::vec3{116.0f, 0.0f, 0.0f};

                const glm::vec3 baseUp = playerState.hideHead
                    ? glm::vec3{20.0f + std::clamp(playerState.headPitchDeg * 0.35f, -20.0f, 25.0f), 0.0f, -4.0f}
                    : glm::vec3{18.0f, 0.0f, 2.0f};
                const glm::vec3 baseLow{26.0f, 0.0f, 0.0f};

                overrides[overrideCount++] = BbPoseOverride{
                    "torso",
                    torsoTwist * (reach * uprightKeep),
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_upper_r",
                    glm::mix(baseUp, armUpReach, reach),
                    glm::vec3{0.0f, 0.03f * reach, 0.04f * reach},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_lower_r",
                    glm::mix(baseLow, armLowReach, reach),
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_upper_l",
                    glm::vec3{16.0f * reach, -10.0f * reach, -8.0f * reach},
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_lower_l",
                    glm::vec3{28.0f * reach, 0.0f, 0.0f},
                    glm::vec3{0.0f},
                };
                equipWristPitchDeg = -58.0f * reach;
                equipWristRollDeg  = (leftShoulder ? -36.0f : 36.0f) * reach;
            } else if (useCombatPose) {
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.65f);
                const f32 fpsPitch = playerState.hideHead
                    ? std::clamp(playerState.headPitchDeg * 0.45f, -30.0f, 38.0f)
                    : 0.0f;
                overrides[overrideCount++] = BbPoseOverride{
                    "torso",
                    playerState.combatPose.torsoRotDeg * (combatBlendW * uprightKeep),
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_upper_r",
                    playerState.combatPose.armUpperR * combatBlendW + glm::vec3{fpsPitch, 0.0f, 0.0f},
                    playerState.combatPose.armOffsetR * combatBlendW,
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_lower_r",
                    playerState.combatPose.armLowerR * combatBlendW,
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_upper_l",
                    playerState.combatPose.armUpperL * combatBlendW,
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_lower_l",
                    playerState.combatPose.armLowerL * combatBlendW,
                    glm::vec3{0.0f},
                };
            } else if (useFishingPose) {
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.55f);
                const f32 fpsPitch = playerState.hideHead
                    ? std::clamp(playerState.headPitchDeg * 0.42f, -26.0f, 32.0f)
                    : 0.0f;
                const FishingRenderState& fs = playerState.fishing;
                equipDampen = 0.85f;
                if (fs.state == FishingState::ChargingCast) {
                    const f32 c = std::clamp(fs.castCharge01, 0.0f, 1.0f);
                    overrides[overrideCount++] = BbPoseOverride{
                        "torso",
                        glm::vec3{10.0f * c * uprightKeep, -16.0f * c, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{52.0f + 74.0f * c + fpsPitch, -14.0f * c, -8.0f},
                        glm::vec3{0.0f, 0.03f * c, 0.04f * c},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{34.0f + 36.0f * c, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -46.0f * c;
                } else if (fs.state == FishingState::Fighting) {
                    const f32 tens = std::clamp(fs.lineTension01, 0.0f, 1.0f);
                    const f32 shake = (tens > 0.55f) ? std::sin(timeSec * 34.0f) * (tens - 0.55f) * 6.5f : 0.0f;
                    const f32 counterTwist = std::clamp(fs.aimYawOffsetDeg * 0.18f, -14.0f, 14.0f);
                    const f32 reelCrank = fs.isReeling ? std::sin(timeSec * 14.0f) * 7.0f : 0.0f;
                    // Lean back heroically against the fish's pull!
                    overrides[overrideCount++] = BbPoseOverride{
                        "torso",
                        glm::vec3{12.0f * tens * uprightKeep, counterTwist * uprightKeep, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{62.0f + 22.0f * tens + fpsPitch + shake, 8.0f - counterTwist * 0.4f, -6.0f},
                        glm::vec3{0.0f, 0.02f * tens, 0.03f * tens},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{46.0f + 16.0f * tens + reelCrank * 0.5f, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_l",
                        glm::vec3{52.0f + 14.0f * tens + fpsPitch, -18.0f, 12.0f},
                        glm::vec3{0.05f, -0.02f, -0.06f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_l",
                        glm::vec3{54.0f + reelCrank, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -32.0f + 14.0f * tens + shake * 0.5f;
                    equipWristRollDeg = fs.rodBendLocalXZ.x * 16.0f;
                } else {
                    // Casting follow-through / Bobbing / Biting / CatchLanding
                    const f32 biteJolt = (fs.state == FishingState::Biting) ? std::sin(timeSec * 28.0f) * 5.0f : 0.0f;
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{46.0f + fpsPitch + biteJolt, 4.0f, -4.0f},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{26.0f + biteJolt * 0.6f, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -36.0f + biteJolt * 0.5f;
                }
            } else if (playerState.hideHead) {
                // True-FPS Vintage Story feel: raise arm with camera pitch, yielding cleanly to two-handed actions, prone & swimming!
                const f32 p = std::clamp(playerState.swingProgress01, 0.0f, 1.0f);
                const f32 swingLift = std::sin(p * 3.14159265f);
                const f32 pitchAssist = std::clamp(playerState.headPitchDeg * 0.55f, -35.0f, 45.0f);
                const bool isAxeAction = (p > 0.0f) &&
                    (playerState.actionAnim == PlayerActionAnim::AxeChop ||
                     playerState.actionAnim == PlayerActionAnim::AxeAttack);
                const f32 uprightScale = 1.0f - std::max({
                    std::clamp(playerState.proneBlend, 0.0f, 1.0f),
                    std::clamp(playerState.swimBlend, 0.0f, 1.0f),
                    std::clamp(playerState.climbBlend, 0.0f, 1.0f)});
                const f32 baseLiftScale = (isAxeAction ? (1.0f - 0.80f * swingLift) : 1.0f) * uprightScale;
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_upper_r",
                    glm::vec3{18.0f * baseLiftScale + pitchAssist * (0.35f + 0.45f * swingLift) * uprightScale, 0.0f, -4.0f * baseLiftScale},
                    glm::vec3{0.0f},
                };
                overrides[overrideCount++] = BbPoseOverride{
                    "arm_lower_r",
                    glm::vec3{22.0f * baseLiftScale, 0.0f, 0.0f},
                    glm::vec3{0.0f},
                };
            }

            BbPoseInput pose{};
            pose.rootTransform = rootMat;
            pose.animTimeSec = playerState.animTimeSec;
            pose.locomotionSpeed01 = playerState.locomotionSpeed01;
            pose.isRunning = playerState.isRunning;
            pose.isFlying = playerState.isFlying;
            pose.sneakBlend = playerState.sneakBlend;
            pose.crouchBlend = playerState.crouchBlend;
            pose.proneBlend = playerState.proneBlend;
            pose.swimBlend = playerState.swimBlend;
            pose.diveBlend = playerState.diveBlend;
            pose.swimPitchDeg = playerState.swimPitchDeg;
            pose.climbBlend = playerState.climbBlend;
            pose.climbProgress01 = playerState.climbProgress01;
            pose.actionAnim = playerState.actionAnim;
            pose.swingProgress01 = playerState.swingProgress01;
            pose.upperBodyDampen01 = std::max(combatBlendW, equipDampen);
            pose.overrides = std::span<const BbPoseOverride>(overrides.data(), overrideCount);

            const bool useFemaleRig =
                (playerState.bodyType == BodyType::Female) && !playerFemaleBoneMeshes_.empty();
            const BbModelData& activePlayerModel = useFemaleRig ? playerFemaleModel_ : playerModel_;
            const std::vector<PropGpuMesh>& activeBoneMeshes = useFemaleRig ? playerFemaleBoneMeshes_ : playerBoneMeshes_;

            evaluateBbPose(activePlayerModel, pose, playerBoneMatrices_);

            for (std::size_t bi = 0; bi < activeBoneMeshes.size(); ++bi) {
                const PropGpuMesh& boneMesh = activeBoneMeshes[bi];
                if (boneMesh.indexCount == 0U) {
                    continue;
                }
                if (playerState.hideHead && activePlayerModel.bones[bi].name == "head") {
                    continue;
                }
                glBindVertexArray(boneMesh.vao.id());
                glProgramUniformMatrix4fv(
                    propProgram_.id(),
                    locPropModel_,
                    1,
                    GL_FALSE,
                    glm::value_ptr(playerBoneMatrices_[bi]));
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(boneMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += boneMesh.indexCount / 3U;
            }

            // Render 3D Attachable Hairstyle parented directly to the "head" bone (hidden in True-FPS!)
            if (!playerState.hideHead &&
                playerState.hairStyleIdx > 0U &&
                playerState.hairStyleIdx < kHairStyleCount &&
                hairMeshes_[playerState.hairStyleIdx].indexCount > 0U) {
                const i32 headBoneIdx = activePlayerModel.findBone("head");
                if (headBoneIdx >= 0 && static_cast<std::size_t>(headBoneIdx) < playerBoneMatrices_.size()) {
                    const PropGpuMesh& hm = hairMeshes_[playerState.hairStyleIdx];
                    glBindTextureUnit(0, hairTex_ ? hairTex_.id() : whiteTex_.id());
                    if (locPropTintColor_ >= 0) {
                        glProgramUniform3fv(propProgram_.id(), locPropTintColor_, 1, glm::value_ptr(playerState.hairColor));
                    }
                    glProgramUniformMatrix4fv(
                        propProgram_.id(),
                        locPropModel_,
                        1,
                        GL_FALSE,
                        glm::value_ptr(playerBoneMatrices_[static_cast<std::size_t>(headBoneIdx)]));
                    glBindVertexArray(hm.vao.id());
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(hm.indexCount), GL_UNSIGNED_INT, nullptr);
                    stats.trianglesDrawn += hm.indexCount / 3U;
                    if (locPropTintColor_ >= 0) {
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                    }
                    glBindTextureUnit(0, playerTex_.id());
                }
            }

            // Render up to 2 Smart Auto-Holstered 3D Tools strapped cleanly across the player's back (TPS only!)
            if (!playerState.hideHead) {
                if (const i32 torsoBoneIdx = activePlayerModel.findBone("torso");
                    torsoBoneIdx >= 0 && static_cast<std::size_t>(torsoBoneIdx) < playerBoneMatrices_.size()) {
                    renderBackHolsteredTools(
                        playerBoneMatrices_[static_cast<std::size_t>(torsoBoneIdx)],
                        playerState.backHolster,
                        &stats.trianglesDrawn);
                }
            }

            if (playerState.heldItem.isTool() || playerState.heldItem.isResource()) {
                const std::size_t tIdx = static_cast<std::size_t>(playerState.heldItem.tool);
                const i32 handBoneIdx = activePlayerModel.findBone("arm_lower_r");
                if (tIdx < toolModels_.size() && handBoneIdx >= 0 &&
                    static_cast<std::size_t>(handBoneIdx) < playerBoneMatrices_.size()) {
                    const ToolGpuModel& tm = toolModels_[tIdx];
                    const MetalMaterialInfo mi = metalMaterialInfo(
                        isFlintOnlyTool(playerState.heldItem.tool) ? MetalType::Flint : playerState.heldItem.metal);

                    // Procedural wrist pitch & blade roll synced 1:1 with FireAction, EquipAnim, FishingPose, CombatAnimPose, or harvesting clips
                    f32 wristPitchDeg = (useFireActionAnim || useEquipAnim || useFishingPose)
                        ? equipWristPitchDeg
                        : (useCombatPose ? (playerState.combatPose.weaponPitchDeg * combatBlendW) : 0.0f);
                    f32 wristRollDeg  = (useFireActionAnim || useEquipAnim || useFishingPose)
                        ? equipWristRollDeg
                        : (useCombatPose ? (playerState.combatPose.weaponRollDeg * combatBlendW) : 0.0f);
                    if (playerState.swingProgress01 > 0.0f) {
                        const f32 p = std::clamp(playerState.swingProgress01, 0.0f, 1.0f);
                        auto sampleCurve = [](f32 t, const std::array<glm::vec3, 6>& pts, std::size_t count, f32& outA, f32& outB) noexcept {
                            // pts[i] = {time01, pitchDeg, rollDeg}
                            if (t <= pts[0].x) { outA = pts[0].y; outB = pts[0].z; return; }
                            for (std::size_t i = 0; i + 1U < count; ++i) {
                                if (t <= pts[i + 1U].x) {
                                    const f32 u = std::clamp((t - pts[i].x) / std::max(1e-4f, pts[i + 1U].x - pts[i].x), 0.0f, 1.0f);
                                    const f32 s = u * u * (3.0f - 2.0f * u);
                                    outA = pts[i].y + (pts[i + 1U].y - pts[i].y) * s;
                                    outB = pts[i].z + (pts[i + 1U].z - pts[i].z) * s;
                                    return;
                                }
                            }
                            outA = pts[count - 1U].y;
                            outB = pts[count - 1U].z;
                        };
                        if (playerState.actionAnim == PlayerActionAnim::AxeChop) {
                            constexpr std::array<glm::vec3, 6> kChopWrist{{
                                {0.00f,   0.0f, 20.0f},
                                {0.436f, -14.0f, 56.0f},
                                {0.513f,   8.0f, 64.0f},
                                {0.590f,  20.0f, 68.0f},
                                {0.692f,  12.0f, 58.0f},
                                {1.00f,    0.0f,  0.0f},
                            }};
                            sampleCurve(p, kChopWrist, 6U, wristPitchDeg, wristRollDeg);
                        } else if (playerState.actionAnim == PlayerActionAnim::AxeAttack) {
                            constexpr std::array<glm::vec3, 6> kAtkWrist{{
                                {0.00f,   0.0f,  0.0f},
                                {0.238f, -18.0f, 12.0f},
                                {0.524f,  26.0f, 22.0f},
                                {0.714f,  18.0f, 14.0f},
                                {1.00f,   0.0f,  0.0f},
                                {1.00f,   0.0f,  0.0f},
                            }};
                            sampleCurve(p, kAtkWrist, 5U, wristPitchDeg, wristRollDeg);
                        } else if (playerState.actionAnim == PlayerActionAnim::PickaxeMine) {
                            // Matches pickaxe_mine keyframes (0.00 -> 0.16 -> 0.32 -> 0.39 -> 0.43 -> 0.52 -> 0.76s)
                            constexpr std::array<glm::vec3, 7> kPickWrist{{
                                {0.000f,   0.0f, 0.0f},
                                {0.211f, -14.0f, 0.0f},
                                {0.421f, -28.0f, 0.0f},
                                {0.513f,  12.0f, 0.0f},
                                {0.566f,  32.0f, 0.0f},
                                {0.684f,  18.0f, 0.0f},
                                {1.000f,   0.0f, 0.0f},
                            }};
                            if (p <= kPickWrist[0].x) {
                                wristPitchDeg = kPickWrist[0].y;
                            } else {
                                wristPitchDeg = kPickWrist.back().y;
                                for (std::size_t wi = 0U; wi + 1U < kPickWrist.size(); ++wi) {
                                    if (p <= kPickWrist[wi + 1U].x) {
                                        const f32 u = std::clamp(
                                            (p - kPickWrist[wi].x) / std::max(1e-4f, kPickWrist[wi + 1U].x - kPickWrist[wi].x),
                                            0.0f,
                                            1.0f);
                                        const f32 s = u * u * (3.0f - 2.0f * u);
                                        wristPitchDeg = kPickWrist[wi].y + (kPickWrist[wi + 1U].y - kPickWrist[wi].y) * s;
                                        break;
                                    }
                                }
                            }
                            wristRollDeg = 0.0f;
                        } else if (playerState.actionAnim == PlayerActionAnim::ShovelDig) {
                            // Matches smooth 0.62s shovel_dig: neutral(0) -> cock/aim down -> plunge into dirt -> scoop lift -> recover!
                            constexpr std::array<glm::vec3, 6> kShovelWrist{{
                                {0.000f,   0.0f,  0.0f},
                                {0.226f, -62.0f,  0.0f},
                                {0.484f, -94.0f,  0.0f},
                                {0.726f, -86.0f, 16.0f},
                                {0.880f, -32.0f,  6.0f},
                                {1.000f,   0.0f,  0.0f},
                            }};
                            sampleCurve(p, kShovelWrist, 6U, wristPitchDeg, wristRollDeg);
                        } else if (playerState.actionAnim == PlayerActionAnim::HoeTill) {
                            // Matches hoe_till keyframes (0.00 -> 0.20 raise -> 0.33 chop -> 0.46 pull-back drag -> 0.64s)
                            constexpr std::array<glm::vec3, 6> kHoeWrist{{
                                {0.000f,   0.0f, 0.0f},
                                {0.313f, -18.0f, 0.0f},
                                {0.516f,  18.0f, 0.0f},
                                {0.719f,  28.0f, 0.0f},
                                {1.000f,   0.0f, 0.0f},
                                {1.000f,   0.0f, 0.0f},
                            }};
                            sampleCurve(p, kHoeWrist, 5U, wristPitchDeg, wristRollDeg);
                        } else if (playerState.actionAnim == PlayerActionAnim::KnifeCut) {
                            // Horizontal stalk-slicing knife orientation (roll +78 deg flat blade sweeping right -> left!)
                            constexpr std::array<glm::vec3, 6> kKnifeWrist{{
                                {0.000f,  0.0f, 12.0f},
                                {0.288f, 10.0f, 74.0f},
                                {0.538f, 16.0f, 82.0f},
                                {0.731f,  8.0f, 52.0f},
                                {1.000f,  0.0f,  0.0f},
                                {1.000f,  0.0f,  0.0f},
                            }};
                            sampleCurve(p, kKnifeWrist, 5U, wristPitchDeg, wristRollDeg);
                        }
                    }

                    // arm_lower_r bone matrix is already at elbow pivot (5.6, 16.5, 0)px;
                    // palm/fist sits at bone-local (0, -0.28m, -0.05m).
                    // Player faces -Z; rotate 180Y (edge forward) then (-68 + wristPitch)X, then wristRoll Z!
                    glm::mat4 toolMat = playerBoneMatrices_[static_cast<std::size_t>(handBoneIdx)];
                    toolMat = glm::translate(toolMat, glm::vec3{0.0f, -0.28f, -0.05f});
                    if (playerState.heldItem.tool == ToolKind::Cobblestone ||
                        playerState.heldItem.tool == ToolKind::Flint ||
                        playerState.heldItem.tool == ToolKind::CopperNugget) {
                        toolMat = glm::rotate(toolMat, glm::radians(-20.0f + wristPitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
                        toolMat = glm::scale(toolMat, glm::vec3{0.58f});
                        toolMat = glm::translate(toolMat, glm::vec3{0.0f, -0.08f, -0.04f});
                    } else if (playerState.heldItem.tool == ToolKind::Stick) {
                        toolMat = glm::rotate(toolMat, glm::radians(-62.0f + wristPitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
                        toolMat = glm::rotate(toolMat, glm::radians(90.0f), glm::vec3{0.0f, 0.0f, 1.0f});
                        toolMat = glm::scale(toolMat, glm::vec3{0.85f});
                        toolMat = glm::translate(toolMat, glm::vec3{0.16f, -0.03f, 0.0f});
                    } else {
                        toolMat = glm::rotate(toolMat, glm::radians(-68.0f + wristPitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
                        toolMat = glm::rotate(toolMat, glm::radians(180.0f), glm::vec3{0.0f, 1.0f, 0.0f});
                        if (std::abs(wristRollDeg) > 1e-3f) {
                            toolMat = glm::rotate(toolMat, glm::radians(wristRollDeg), glm::vec3{0.0f, 0.0f, 1.0f});
                        }
                    }

                    const bool hasTex = static_cast<bool>(tm.texture);
                    glBindTextureUnit(0, hasTex ? tm.texture.id() : whiteTex_.id());

                    // Special 4-segment flexible reel-less wooden Fishing Rod!
                    if (playerState.heldItem.tool == ToolKind::FishingRod &&
                        fishingRodSegMeshes_[0].indexCount > 0U) {
                        if (locPropTintColor_ >= 0) {
                            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                        }
                        const FishingRenderState& fs = playerState.fishing;
                        const glm::vec2 bendXZ = fs.rodBendLocalXZ;
                        constexpr std::array<f32, 4> kBendWeights{{0.0f, 0.16f, 0.34f, 0.50f}};

                        // True 3D directional rod flex: when line is out (Bobbing / FishBiting / Fighting / CatchLanding),
                        // compute the exact 3D pull vector from the rod handle to the fish/bobber in rod-local space
                        // so the flexible wooden rod bows DIRECTLY toward wherever the fish pulls (left, right, forward, or deep)!
                        const bool use3DPullBend =
                            (fs.state == FishingState::Bobbing ||
                             fs.state == FishingState::Biting ||
                             fs.state == FishingState::Fighting ||
                             fs.state == FishingState::CatchLanding);

                        glm::vec3 pullAxisLocal{1.0f, 0.0f, 0.0f};
                        f32 pullBendRad = 0.0f;
                        if (use3DPullBend) {
                            const glm::vec3 rodRootW = glm::vec3(toolMat * glm::vec4{0.0f, 0.35f, 0.0f, 1.0f});
                            const glm::vec3 toLineW = fs.lineEndPos - rodRootW;
                            const f32 toLineLen = glm::length(toLineW);
                            if (toLineLen > 0.15f) {
                                const glm::mat3 invRodRot = glm::inverse(glm::mat3(toolMat));
                                const glm::vec3 pullLocal = glm::normalize(invRodRot * (toLineW / toLineLen));
                                const glm::vec3 rawAxis = glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, pullLocal);
                                const f32 axisLen = glm::length(rawAxis);
                                if (axisLen > 1e-4f) {
                                    pullAxisLocal = rawAxis / axisLen;
                                }
                                const f32 angleToLine = std::acos(std::clamp(pullLocal.y, -1.0f, 1.0f));
                                f32 desiredBend = 0.24f; // Gentle bobber weight droop
                                if (fs.state == FishingState::Biting) {
                                    desiredBend = 0.58f + 0.24f * std::sin(timeSec * 22.0f);
                                } else if (fs.state == FishingState::Fighting) {
                                    const f32 thrash = std::sin(timeSec * 24.0f) * (0.04f + 0.07f * fs.lineTension01);
                                    // Strong dramatic bow directly toward the fish: ~38 deg tired -> ~84 deg max tension!
                                    desiredBend = 0.66f + 0.80f * fs.lineTension01 + thrash;
                                } else if (fs.state == FishingState::CatchLanding) {
                                    desiredBend = 0.45f;
                                }
                                // Physically a rod bent by a taut line bows toward the line without overshooting past it!
                                pullBendRad = std::clamp(desiredBend, 0.0f, std::max(0.18f, angleToLine * 0.94f));
                            }
                        }

                        const f32 baseIdleBow = (fs.state == FishingState::Idle) ? 0.16f : 0.0f;
                        const f32 bendFwdRad = (bendXZ.y + baseIdleBow) * 1.32f;
                        const f32 bendLatRad = bendXZ.x * 0.68f;

                        glm::mat4 segMat = toolMat;
                        for (std::size_t si = 0U; si < 4U; ++si) {
                            if (si > 0U) {
                                const glm::vec3 delta = fishingRodSegPivots_[si] - fishingRodSegPivots_[si - 1U];
                                segMat = glm::translate(segMat, delta);
                                const f32 w = kBendWeights[si];
                                if (use3DPullBend) {
                                    if (std::abs(pullBendRad * w) > 1e-4f) {
                                        segMat = glm::rotate(segMat, pullBendRad * w, pullAxisLocal);
                                    }
                                } else {
                                    if (std::abs(bendFwdRad * w) > 1e-4f) {
                                        segMat = glm::rotate(segMat, bendFwdRad * w, glm::vec3{1.0f, 0.0f, 0.0f});
                                    }
                                    if (std::abs(bendLatRad * w) > 1e-4f) {
                                        segMat = glm::rotate(segMat, bendLatRad * w, glm::vec3{0.0f, 0.0f, 1.0f});
                                    }
                                }
                            }
                            glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(segMat));
                            glBindVertexArray(fishingRodSegMeshes_[si].vao.id());
                            glDrawElements(
                                GL_TRIANGLES,
                                static_cast<GLsizei>(fishingRodSegMeshes_[si].indexCount),
                                GL_UNSIGNED_INT,
                                nullptr);
                            stats.trianglesDrawn += fishingRodSegMeshes_[si].indexCount / 3U;
                        }
                        // Capture exact flexed 3D world-space rod tip for the catenary fishing line!
                        lastRodTipWorldPos_ = glm::vec3(segMat * glm::vec4{0.0f, fishingRodTipLenMeters_, 0.0f, 1.0f});
                        hasLastRodTipWorldPos_ = true;
                    } else {
                        glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(toolMat));

                        if (tm.handleMesh.indexCount > 0U) {
                            if (locPropTintColor_ >= 0) {
                                if (hasTex) {
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                                } else {
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.46f, 0.30f, 0.16f);
                                }
                            }
                            glBindVertexArray(tm.handleMesh.vao.id());
                            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                            stats.trianglesDrawn += tm.handleMesh.indexCount / 3U;
                        }
                        if (tm.bladeMesh.indexCount > 0U) {
                            if (locPropTintColor_ >= 0) {
                                if (playerState.heldItem.tool == ToolKind::TorchLit) {
                                    const f32 fl = 0.90f + 0.10f * std::sin(timeSec * 19.0f);
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 2.10f * fl, 1.15f * fl, 0.30f * fl);
                                } else if (playerState.heldItem.tool == ToolKind::TorchUnlit) {
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.30f, 0.25f, 0.22f);
                                } else if (playerState.heldItem.tool == ToolKind::Paintbrush) {
                                    const glm::vec3 tip = playerState.paintBrushTipColor;
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, tip.r, tip.g, tip.b);
                                } else if (hasTex && (isFlintOnlyTool(playerState.heldItem.tool) || isFireStarterTool(playerState.heldItem.tool))) {
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                                } else if (hasTex) {
                                    // Metal tools use neutral forged-metal grayscale (~0.78 mid, ~0.96 edge) multiplied by alloy hue!
                                    const glm::vec3 alloyTint = glm::min(glm::vec3(1.45f), mi.bladeColor * 1.28f);
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, alloyTint.r, alloyTint.g, alloyTint.b);
                                } else {
                                    glProgramUniform3f(
                                        propProgram_.id(),
                                        locPropTintColor_,
                                        mi.bladeColor.r,
                                        mi.bladeColor.g,
                                        mi.bladeColor.b);
                                }
                            }
                            glBindVertexArray(tm.bladeMesh.vao.id());
                            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                            stats.trianglesDrawn += tm.bladeMesh.indexCount / 3U;
                        }
                        if (locPropTintColor_ >= 0) {
                            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                        }
                    }
                }
            }
        }

        // Render floating 3D cork-and-red Fishing Bobber during Casting / Bobbing / Biting!
        if ((playerState.fishing.state == FishingState::Casting ||
             playerState.fishing.state == FishingState::Bobbing ||
             playerState.fishing.state == FishingState::Biting) &&
            fishingBobberMesh_.indexCount > 0U) {
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            if (locPropTintColor_ >= 0) {
                glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
            }
            glBindTextureUnit(0, fishingBobberTex_ ? fishingBobberTex_.id() : whiteTex_.id());
            const f32 wobble = (playerState.fishing.state == FishingState::Biting)
                ? std::sin(timeSec * 24.0f) * 0.42f
                : std::sin(timeSec * 2.8f) * 0.10f;
            glm::mat4 bobMat = glm::translate(glm::mat4{1.0f}, playerState.fishing.lineEndPos);
            bobMat = glm::rotate(bobMat, wobble, glm::vec3{1.0f, 0.0f, 0.5f});
            glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(bobMat));
            glBindVertexArray(fishingBobberMesh_.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(fishingBobberMesh_.indexCount), GL_UNSIGNED_INT, nullptr);
            stats.trianglesDrawn += fishingBobberMesh_.indexCount / 3U;
        }

        if (drawSkeletons) {
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            const std::size_t swordIdx = static_cast<std::size_t>(ToolKind::MetalSword);
            const i32 skelHandIdx = skeletonModel_.findBone("hand_r");

            for (const SkeletonRenderInstance& sk : skeletons) {
                const glm::vec3 bMin = sk.worldPos + glm::vec3{-0.75f, 0.0f, -0.75f};
                const glm::vec3 bMax = sk.worldPos + glm::vec3{ 0.75f, 2.15f,  0.75f};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }

                const glm::mat4 skRoot =
                    glm::translate(glm::mat4{1.0f}, sk.worldPos) *
                    glm::rotate(glm::mat4{1.0f}, sk.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});

                const f32 walkPhase = sk.animTimeSec * 6.5f;
                const f32 legSwing = std::sin(walkPhase) * 32.0f * sk.moveSpeed01;
                const f32 armWalkSwing = std::sin(walkPhase) * 14.0f * sk.moveSpeed01 * (1.0f - std::clamp(sk.combatPose.blendWeight, 0.0f, 1.0f) * 0.75f);
                const f32 breath = std::sin(sk.animTimeSec * 2.6f);
                const f32 jawChatter = (sk.combatState == CombatState::Windup || sk.combatState == CombatState::Active)
                    ? (-18.0f - 6.0f * std::sin(sk.animTimeSec * 18.0f))
                    : (-4.0f - 3.0f * std::max(0.0f, breath));

                const glm::vec3 torsoRot = sk.combatPose.torsoRotDeg;
                const glm::vec3 armUpR   = sk.combatPose.armUpperR + glm::vec3{-armWalkSwing, 0.0f, 0.0f};
                const glm::vec3 armLowR  = sk.combatPose.armLowerR;
                const glm::vec3 armUpL   = sk.combatPose.armUpperL + glm::vec3{armWalkSwing, 0.0f, 0.0f};
                const glm::vec3 armLowL  = sk.combatPose.armLowerL;

                std::array<BbPoseOverride, 10> skOverrides{{
                    BbPoseOverride{"torso", torsoRot, glm::vec3{0.0f}},
                    BbPoseOverride{"jaw", glm::vec3{jawChatter, 0.0f, 0.0f}, glm::vec3{0.0f}},
                    BbPoseOverride{"arm_upper_r", armUpR, sk.combatPose.armOffsetR},
                    BbPoseOverride{"arm_lower_r", armLowR, glm::vec3{0.0f}},
                    BbPoseOverride{"arm_upper_l", armUpL, glm::vec3{0.0f}},
                    BbPoseOverride{"arm_lower_l", armLowL, glm::vec3{0.0f}},
                    BbPoseOverride{"leg_upper_r", glm::vec3{legSwing, 0.0f, 2.0f}, glm::vec3{0.0f}},
                    BbPoseOverride{"leg_lower_r", glm::vec3{-std::max(0.0f, -legSwing) * 0.9f, 0.0f, 0.0f}, glm::vec3{0.0f}},
                    BbPoseOverride{"leg_upper_l", glm::vec3{-legSwing, 0.0f, -2.0f}, glm::vec3{0.0f}},
                    BbPoseOverride{"leg_lower_l", glm::vec3{-std::max(0.0f, legSwing) * 0.9f, 0.0f, 0.0f}, glm::vec3{0.0f}},
                }};
                BbPoseInput skPose{};
                skPose.rootTransform = skRoot;
                skPose.animTimeSec = sk.animTimeSec;
                skPose.overrides = skOverrides;
                evaluateBbPose(skeletonModel_, skPose, skeletonBoneMatrices_);

                glBindTextureUnit(0, skeletonTex_.id());
                if (locPropTintColor_ >= 0) {
                    const f32 fl = sk.hitFlash01;
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f + 0.45f * fl, 1.0f - 0.55f * fl, 1.0f - 0.55f * fl);
                }
                for (std::size_t bi = 0U; bi < skeletonBoneMeshes_.size(); ++bi) {
                    const PropGpuMesh& bm = skeletonBoneMeshes_[bi];
                    if (bm.indexCount == 0U) continue;
                    glBindVertexArray(bm.vao.id());
                    glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(skeletonBoneMatrices_[bi]));
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(bm.indexCount), GL_UNSIGNED_INT, nullptr);
                    stats.trianglesDrawn += bm.indexCount / 3U;
                }

                // Draw Skeleton's rusty medieval iron sword in its right hand!
                if (swordIdx < toolModels_.size() && skelHandIdx >= 0 &&
                    static_cast<std::size_t>(skelHandIdx) < skeletonBoneMatrices_.size()) {
                    const ToolGpuModel& sw = toolModels_[swordIdx];
                    glm::mat4 swMat = skeletonBoneMatrices_[static_cast<std::size_t>(skelHandIdx)];
                    swMat = glm::translate(swMat, glm::vec3{0.0f, -0.10f, -0.04f});
                    swMat = glm::rotate(swMat, glm::radians(-70.0f + sk.combatPose.weaponPitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
                    swMat = glm::rotate(swMat, glm::radians(180.0f), glm::vec3{0.0f, 1.0f, 0.0f});
                    if (std::abs(sk.combatPose.weaponRollDeg) > 1e-3f) {
                        swMat = glm::rotate(swMat, glm::radians(sk.combatPose.weaponRollDeg), glm::vec3{0.0f, 0.0f, 1.0f});
                    }
                    glBindTextureUnit(0, sw.texture ? sw.texture.id() : whiteTex_.id());
                    glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(swMat));
                    if (sw.handleMesh.indexCount > 0U) {
                        if (locPropTintColor_ >= 0) glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.9f, 0.85f, 0.8f);
                        glBindVertexArray(sw.handleMesh.vao.id());
                        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sw.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                        stats.trianglesDrawn += sw.handleMesh.indexCount / 3U;
                    }
                    if (sw.bladeMesh.indexCount > 0U) {
                        if (locPropTintColor_ >= 0) {
                            // Make Skeleton's sword blade visibly glow gold (Parryable) or crimson (Heavy) during telegraph!
                            const f32 g = sk.telegraphIntensity01;
                            const glm::vec3 baseBlade{0.72f, 0.66f, 0.62f};
                            const glm::vec3 glowTarget = sk.telegraphIsHeavy
                                ? glm::vec3{1.95f, 0.42f, 0.22f}
                                : glm::vec3{1.85f, 1.65f, 0.78f};
                            const glm::vec3 finalBlade = glm::mix(baseBlade, glowTarget, g);
                            glProgramUniform3f(propProgram_.id(), locPropTintColor_, finalBlade.r, finalBlade.g, finalBlade.b);
                        }
                        glBindVertexArray(sw.bladeMesh.vao.id());
                        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sw.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                        stats.trianglesDrawn += sw.bladeMesh.indexCount / 3U;
                    }
                }
                if (locPropTintColor_ >= 0) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                }
            }
        }

        if (drawSkeletonDebris) {
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            const std::size_t swordIdx = static_cast<std::size_t>(ToolKind::MetalSword);
            bool boundSkelTex = false;

            for (const SkeletonBoneDebrisRenderInstance& piece : skeletonDebris) {
                const glm::vec3 pOrigin{piece.modelMatrix[3]};
                const glm::vec3 bMin = pOrigin - glm::vec3{0.65f};
                const glm::vec3 bMax = pOrigin + glm::vec3{0.65f};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }

                if (piece.boneIndex >= 0 &&
                    static_cast<std::size_t>(piece.boneIndex) < skeletonBoneMeshes_.size()) {
                    const PropGpuMesh& bm = skeletonBoneMeshes_[static_cast<std::size_t>(piece.boneIndex)];
                    if (bm.indexCount == 0U) continue;
                    if (!boundSkelTex) {
                        glBindTextureUnit(0, skeletonTex_.id());
                        boundSkelTex = true;
                    }
                    if (locPropTintColor_ >= 0) {
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, piece.tint.r, piece.tint.g, piece.tint.b);
                    }
                    glBindVertexArray(bm.vao.id());
                    glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(piece.modelMatrix));
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(bm.indexCount), GL_UNSIGNED_INT, nullptr);
                    stats.trianglesDrawn += bm.indexCount / 3U;
                } else if (piece.boneIndex < 0 && swordIdx < toolModels_.size()) {
                    const ToolGpuModel& sw = toolModels_[swordIdx];
                    boundSkelTex = false;
                    glBindTextureUnit(0, sw.texture ? sw.texture.id() : whiteTex_.id());
                    glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(piece.modelMatrix));
                    if (sw.handleMesh.indexCount > 0U) {
                        if (locPropTintColor_ >= 0) {
                            glProgramUniform3f(
                                propProgram_.id(),
                                locPropTintColor_,
                                0.9f * piece.tint.r,
                                0.85f * piece.tint.g,
                                0.8f * piece.tint.b);
                        }
                        glBindVertexArray(sw.handleMesh.vao.id());
                        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sw.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                        stats.trianglesDrawn += sw.handleMesh.indexCount / 3U;
                    }
                    if (sw.bladeMesh.indexCount > 0U) {
                        if (locPropTintColor_ >= 0) {
                            glProgramUniform3f(
                                propProgram_.id(),
                                locPropTintColor_,
                                0.72f * piece.tint.r,
                                0.66f * piece.tint.g,
                                0.62f * piece.tint.b);
                        }
                        glBindVertexArray(sw.bladeMesh.vao.id());
                        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sw.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                        stats.trianglesDrawn += sw.bladeMesh.indexCount / 3U;
                    }
                }
            }
            if (locPropTintColor_ >= 0) {
                glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
            }
        }

        if (drawPlacedTorches) {
            const ToolGpuModel& tm = toolModels_[static_cast<std::size_t>(ToolKind::TorchLit)];
            const bool hasTex = static_cast<bool>(tm.texture);
            glBindTextureUnit(0, hasTex ? tm.texture.id() : whiteTex_.id());
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            for (const PlacedTorchRenderInstance& pt : placedTorches) {
                const glm::vec3 bMin = pt.worldPos - glm::vec3{0.45f, 0.10f, 0.45f};
                const glm::vec3 bMax = pt.worldPos + glm::vec3{0.45f, 0.90f, 0.45f};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }
                glm::mat4 m = glm::translate(glm::mat4{1.0f}, pt.worldPos);
                if (pt.attachNormal.y > 0) {
                    // Ground-planted upright torch (shaft bottom at -3.2px = -0.20m)
                    m = glm::translate(m, glm::vec3{0.0f, 0.20f, 0.0f});
                } else {
                    // Wall-mounted torch tilted 24 deg outward from the attached face!
                    const glm::vec3 n{
                        static_cast<f32>(pt.attachNormal.x),
                        0.0f,
                        static_cast<f32>(pt.attachNormal.z),
                    };
                    m = glm::translate(m, glm::vec3{0.0f, 0.16f, 0.0f} + n * 0.10f);
                    const glm::vec3 tiltAxis = glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, n);
                    if (glm::length(tiltAxis) > 0.1f) {
                        m = glm::rotate(m, glm::radians(24.0f), glm::normalize(tiltAxis));
                    }
                }
                glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(m));
                glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
                if (tm.handleMesh.indexCount > 0U) {
                    if (locPropTintColor_ >= 0) {
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                    }
                    glBindVertexArray(tm.handleMesh.vao.id());
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                    stats.trianglesDrawn += tm.handleMesh.indexCount / 3U;
                }
                if (tm.bladeMesh.indexCount > 0U) {
                    if (locPropTintColor_ >= 0) {
                        if (pt.lit) {
                            const f32 ph = pt.worldPos.x * 2.3f + pt.worldPos.z * 1.7f;
                            const f32 fl = 0.90f + 0.10f * std::sin(timeSec * 18.0f + ph);
                            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 2.15f * fl, 1.18f * fl, 0.30f * fl);
                        } else {
                            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.30f, 0.25f, 0.22f);
                        }
                    }
                    glBindVertexArray(tm.bladeMesh.vao.id());
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                    stats.trianglesDrawn += tm.bladeMesh.indexCount / 3U;
                }
            }
            if (locPropTintColor_ >= 0) {
                glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
            }
        }

        if (drawShards) {
            if (fractureShards.size() > shardVboCapacity_) {
                shardVboCapacity_ = std::max(fractureShards.size(), shardVboCapacity_ * 2U);
                shardVbo_ = gl::createBuffer();
                glNamedBufferStorage(
                    shardVbo_.id(),
                    static_cast<GLsizeiptr>(shardVboCapacity_ * sizeof(ShardVertex)),
                    nullptr,
                    GL_DYNAMIC_STORAGE_BIT);
                glVertexArrayVertexBuffer(
                    shardVao_.id(),
                    0,
                    shardVbo_.id(),
                    0,
                    static_cast<GLsizei>(sizeof(ShardVertex)));
            }
            glNamedBufferSubData(
                shardVbo_.id(),
                0,
                static_cast<GLsizeiptr>(fractureShards.size() * sizeof(ShardVertex)),
                fractureShards.data());

            const glm::mat4 identity{1.0f};
            glBindTextureUnit(0, blockAtlas_.id());
            glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(identity));
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            glBindVertexArray(shardVao_.id());
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fractureShards.size()));
            stats.trianglesDrawn += static_cast<u32>(fractureShards.size() / 3U);
        }
    }

    // Pass 3.72: Minecraft-Style 10-Stage Multiplicative Pixelated Block Breaking Crack Overlay
    if (!crackOverlayVerts.empty() && propProgram_) {
        if (crackOverlayVerts.size() > shardVboCapacity_) {
            shardVboCapacity_ = std::max(crackOverlayVerts.size(), shardVboCapacity_ * 2U);
            shardVbo_ = gl::createBuffer();
            glNamedBufferStorage(
                shardVbo_.id(),
                static_cast<GLsizeiptr>(shardVboCapacity_ * sizeof(ShardVertex)),
                nullptr,
                GL_DYNAMIC_STORAGE_BIT);
            glVertexArrayVertexBuffer(
                shardVao_.id(),
                0,
                shardVbo_.id(),
                0,
                static_cast<GLsizei>(sizeof(ShardVertex)));
        }
        glNamedBufferSubData(
            shardVbo_.id(),
            0,
            static_cast<GLsizeiptr>(crackOverlayVerts.size() * sizeof(ShardVertex)),
            crackOverlayVerts.data());

        glEnable(GL_BLEND);
        glBlendFunc(GL_DST_COLOR, GL_ZERO); // Multiplicative darken — authentic Minecraft destroy_stage look!
        glDepthMask(GL_FALSE);
        glUseProgram(propProgram_.id());
        const glm::mat4 identity{1.0f};
        glProgramUniformMatrix4fv(propProgram_.id(), locPropViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(propProgram_.id(), locPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(identity));
        glProgramUniform3fv(propProgram_.id(), locPropSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform3fv(propProgram_.id(), locPropCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(propProgram_.id(), locPropFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(propProgram_.id(), locPropFogEnd_, fogEnd);
        glProgramUniform1f(propProgram_.id(), locPropTimeSec_, timeSec);
        glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
        if (locPropCharAmount_ >= 0) glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
        if (locPropGhostAlpha_ >= 0) glProgramUniform1f(propProgram_.id(), locPropGhostAlpha_, 1.0f);
        if (locPropTintColor_ >= 0) glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.24f, 0.24f, 0.26f);
        uploadSkyUniforms(propProgram_.id(), propSkyLocs_, sky, pointLights);

        glBindTextureUnit(0, whiteTex_.id());
        glBindVertexArray(shardVao_.id());
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(crackOverlayVerts.size()));
        stats.trianglesDrawn += static_cast<u32>(crackOverlayVerts.size() / 3U);

        if (locPropTintColor_ >= 0) glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
        glDepthMask(GL_TRUE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
    }

    // Pass 3.75: Instanced Blockbench Ground Foraging Props (4 Cobblestone + 4 Flint + 4 Under-Tree Stick variants)
    if (groundPropProgram_) {
            for (std::size_t v = 0U; v < 4U; ++v) {
                cobbleInstances_[v].clear();
                flintInstances_[v].clear();
                copperBitInstances_[v].clear();
                stickInstances_[v].clear();
            }
            for (std::size_t ri = 0U; ri < kReefPropKindCount; ++ri) {
                reefPropInstances_[ri].clear();
            }
            constexpr f32 kMaxPropDistSq = 360.0f * 360.0f;
            const auto gpView = registry.view<const ColumnGroundProps>();
            for (const auto [e, gpCol] : gpView.each()) {
                (void)e;
                if (gpCol.props.empty()) {
                    continue;
                }
                const glm::vec3 colCenter = 0.5f * (gpCol.boundsMin + gpCol.boundsMax);
                const glm::vec3 toCol = colCenter - camTransform.position;
                if (glm::dot(toCol, toCol) > (380.0f * 380.0f)) {
                    continue;
                }
                if (!frustum.intersectsAabb(gpCol.boundsMin, gpCol.boundsMax)) {
                    continue;
                }
                for (const GroundPropData& prop : gpCol.props) {
                    const glm::vec3 d = prop.worldPos - camTransform.position;
                    if (glm::dot(d, d) > kMaxPropDistSq) {
                        continue;
                    }
                    const std::size_t vIdx = static_cast<std::size_t>(prop.variant % 4U);
                    const GroundPropGpuInstance inst{
                        glm::vec4{prop.worldPos, prop.yawRad},
                        glm::vec4{prop.scale, 0.0f},
                        glm::vec4{prop.tint, 1.0f},
                    };
                    if (isReefPropKind(prop.kind)) {
                        reefPropInstances_[reefPropKindIndex(prop.kind)].push_back(inst);
                    } else if (prop.kind == GroundPropKind::Cobblestone) {
                        cobbleInstances_[vIdx].push_back(inst);
                    } else if (prop.kind == GroundPropKind::Flint) {
                        flintInstances_[vIdx].push_back(inst);
                    } else if (prop.kind == GroundPropKind::CopperBit) {
                        copperBitInstances_[vIdx].push_back(inst);
                    } else {
                        stickInstances_[vIdx].push_back(inst);
                    }
                }
            }

            bool anyGroundProps = false;
            for (std::size_t v = 0U; v < 4U; ++v) {
                if (!cobbleInstances_[v].empty() || !flintInstances_[v].empty() ||
                    !copperBitInstances_[v].empty() || !stickInstances_[v].empty()) {
                    anyGroundProps = true;
                    break;
                }
            }
            if (!anyGroundProps) {
                for (std::size_t ri = 0U; ri < kReefPropKindCount; ++ri) {
                    if (!reefPropInstances_[ri].empty()) {
                        anyGroundProps = true;
                        break;
                    }
                }
            }

            if (anyGroundProps) {
                glUseProgram(groundPropProgram_.id());
                glProgramUniformMatrix4fv(groundPropProgram_.id(), locGroundPropViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
                glProgramUniformMatrix4fv(groundPropProgram_.id(), locGroundPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
                glProgramUniform3fv(groundPropProgram_.id(), locGroundPropSunDir_, 1, glm::value_ptr(sunDir));
                glProgramUniform3fv(groundPropProgram_.id(), locGroundPropCameraPos_, 1, glm::value_ptr(camTransform.position));
                glProgramUniform1f(groundPropProgram_.id(), locGroundPropFogStart_, fogEnd * 0.42f);
                glProgramUniform1f(groundPropProgram_.id(), locGroundPropFogEnd_, fogEnd);
                uploadSkyUniforms(groundPropProgram_.id(), groundPropSkyLocs_, sky, pointLights);

                auto drawVariantBatch = [&](
                    std::array<InstancedTreeMesh, 4>& meshes,
                    const std::array<std::vector<GroundPropGpuInstance>, 4>& batches,
                    const gl::Texture& tex) {
                    glBindTextureUnit(0, tex ? tex.id() : whiteTex_.id());
                    for (std::size_t v = 0U; v < 4U; ++v) {
                        const auto& insts = batches[v];
                        InstancedTreeMesh& m = meshes[v];
                        if (insts.empty() || m.indexCount == 0U) {
                            continue;
                        }
                        if (insts.size() > m.instanceCapacity) {
                            m.instanceCapacity = std::max(insts.size(), m.instanceCapacity * 2U);
                            m.instanceVbo = gl::createBuffer();
                            glNamedBufferStorage(
                                m.instanceVbo.id(),
                                static_cast<GLsizeiptr>(m.instanceCapacity * sizeof(GroundPropGpuInstance)),
                                nullptr,
                                GL_DYNAMIC_STORAGE_BIT);
                            glVertexArrayVertexBuffer(
                                m.vao.id(),
                                1,
                                m.instanceVbo.id(),
                                0,
                                static_cast<GLsizei>(sizeof(GroundPropGpuInstance)));
                        }
                        glNamedBufferSubData(
                            m.instanceVbo.id(),
                            0,
                            static_cast<GLsizeiptr>(insts.size() * sizeof(GroundPropGpuInstance)),
                            insts.data());
                        glBindVertexArray(m.vao.id());
                        glDrawElementsInstanced(
                            GL_TRIANGLES,
                            static_cast<GLsizei>(m.indexCount),
                            GL_UNSIGNED_INT,
                            nullptr,
                            static_cast<GLsizei>(insts.size()));
                        stats.trianglesDrawn += (m.indexCount / 3U) * static_cast<u32>(insts.size());
                    }
                };

                drawVariantBatch(cobbleVariantMeshes_, cobbleInstances_, cobblePropTex_);
                drawVariantBatch(flintVariantMeshes_, flintInstances_, flintPropTex_);
                drawVariantBatch(copperBitVariantMeshes_, copperBitInstances_, copperBitPropTex_);
                drawVariantBatch(stickVariantMeshes_, stickInstances_, stickPropTex_);

                // Draw all 6 3D Volumetric Marine Coral Reef & Benthos Props (1 instanced draw call per active species!)
                for (std::size_t ri = 0U; ri < kReefPropKindCount; ++ri) {
                    const auto& insts = reefPropInstances_[ri];
                    InstancedTreeMesh& m = reefPropMeshes_[ri];
                    if (insts.empty() || m.indexCount == 0U) {
                        continue;
                    }
                    if (insts.size() > m.instanceCapacity) {
                        m.instanceCapacity = std::max(insts.size(), m.instanceCapacity * 2U);
                        m.instanceVbo = gl::createBuffer();
                        glNamedBufferStorage(
                            m.instanceVbo.id(),
                            static_cast<GLsizeiptr>(m.instanceCapacity * sizeof(GroundPropGpuInstance)),
                            nullptr,
                            GL_DYNAMIC_STORAGE_BIT);
                        glVertexArrayVertexBuffer(
                            m.vao.id(),
                            1,
                            m.instanceVbo.id(),
                            0,
                            static_cast<GLsizei>(sizeof(GroundPropGpuInstance)));
                    }
                    glBindTextureUnit(0, reefPropTex_[ri] ? reefPropTex_[ri].id() : whiteTex_.id());
                    glNamedBufferSubData(
                        m.instanceVbo.id(),
                        0,
                        static_cast<GLsizeiptr>(insts.size() * sizeof(GroundPropGpuInstance)),
                        insts.data());
                    glBindVertexArray(m.vao.id());
                    glDrawElementsInstanced(
                        GL_TRIANGLES,
                        static_cast<GLsizei>(m.indexCount),
                        GL_UNSIGNED_INT,
                        nullptr,
                        static_cast<GLsizei>(insts.size()));
                    stats.trianglesDrawn += (m.indexCount / 3U) * static_cast<u32>(insts.size());
                }
            }
    }

    // Pass 3.8: Procedural Skybox (4-stop gradient + Sun + Twinkling Stars + 25% res Aurora FBO)
    // Drawn AFTER all opaque geometry with GL_LEQUAL & depthMask=false -> zero overdraw on terrain pixels!
    if (sky.nightVisibility > 0.002f) {
        ensureAuroraFbo(safeW, safeH);
        glBindFramebuffer(GL_FRAMEBUFFER, auroraFbo_.id());
        glViewport(0, 0, auroraWidth_, auroraHeight_);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(5, skyNoise3DTex_.id());
        glUseProgram(auroraProgram_.id());
        glProgramUniformMatrix4fv(auroraProgram_.id(), locAuroraInvVp_, 1, GL_FALSE, glm::value_ptr(invRotViewProj));
        glProgramUniform1f(auroraProgram_.id(), locAuroraTimeSec_, timeSec);
        glBindVertexArray(skyVao_.id());
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, safeW, safeH);
        // Dynamic single-draw-call VBO for 3D Voronoi block fracture shards
    shardVao_ = gl::createVertexArray();
    shardVbo_ = gl::createBuffer();
    shardVboCapacity_ = 24576U;
    glNamedBufferStorage(
        shardVbo_.id(),
        static_cast<GLsizeiptr>(shardVboCapacity_ * sizeof(ShardVertex)),
        nullptr,
        GL_DYNAMIC_STORAGE_BIT);
    glVertexArrayVertexBuffer(shardVao_.id(), 0, shardVbo_.id(), 0, static_cast<GLsizei>(sizeof(ShardVertex)));
    glEnableVertexArrayAttrib(shardVao_.id(), 0);
    glVertexArrayAttribFormat(shardVao_.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ShardVertex, pos)));
    glVertexArrayAttribBinding(shardVao_.id(), 0, 0);
    glEnableVertexArrayAttrib(shardVao_.id(), 1);
    glVertexArrayAttribFormat(shardVao_.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ShardVertex, normal)));
    glVertexArrayAttribBinding(shardVao_.id(), 1, 0);
    glEnableVertexArrayAttrib(shardVao_.id(), 2);
    glVertexArrayAttribFormat(shardVao_.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ShardVertex, uv)));
    glVertexArrayAttribBinding(shardVao_.id(), 2, 0);

    glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
    }

    {
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(5, skyNoise3DTex_.id());
        glBindTextureUnit(6, skyVoronoi3DTex_.id());
        glBindTextureUnit(7, auroraColorTex_.id());
        glUseProgram(skyProgram_.id());
        glProgramUniformMatrix4fv(skyProgram_.id(), locSkyInvVp_, 1, GL_FALSE, glm::value_ptr(invRotViewProj));
        glProgramUniform3fv(skyProgram_.id(), locSkyStops_, 4, glm::value_ptr(sky.colorStops[0]));
        glProgramUniform4fv(skyProgram_.id(), locSkyStopPos_, 1, glm::value_ptr(sky.stopPositions));
        glProgramUniform3fv(skyProgram_.id(), locSkySunDir_, 1, glm::value_ptr(sky.sunDir));
        glProgramUniform3fv(skyProgram_.id(), locSkySunDiskColor_, 1, glm::value_ptr(sky.sunDiskColor));
        glProgramUniform3fv(skyProgram_.id(), locSkySunColor_, 1, glm::value_ptr(sky.directLightColor));
        glProgramUniform3fv(skyProgram_.id(), locSkyAmbientSky_, 1, glm::value_ptr(sky.ambientSky));
        glProgramUniform3fv(skyProgram_.id(), locSkyCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(skyProgram_.id(), locSkySunDiskStrength_, sky.sunDiskStrength);
        glProgramUniform1f(skyProgram_.id(), locSkySunDiskSharpness_, sky.sunDiskSharpness);
        glProgramUniform1f(skyProgram_.id(), locSkyNightVis_, sky.nightVisibility);
        glProgramUniform1f(skyProgram_.id(), locSkyTimeSec_, timeSec);
        if (locSkyCloudDrift_ >= 0) {
            glProgramUniform2f(
                skyProgram_.id(),
                locSkyCloudDrift_,
                sky.cloudDriftXZ.x,
                sky.cloudDriftXZ.y);
        }
        if (locSkyUnderwater_ >= 0) {
            glProgramUniform4fv(skyProgram_.id(), locSkyUnderwater_, 1, glm::value_ptr(sky.underwaterParams));
        }
        glBindVertexArray(skyVao_.id());
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
    }

    // Pass 3.9: Freshwater & Saltwater Schooling Fish (drawn BEFORE translucent water so water refracts/blends over them!)
    if (fishBuckets != nullptr && fishProgram_.id() != 0U && fishArrayTex_.id() != 0U) {
        bool anyFish = false;
        for (const auto& bucket : *fishBuckets) {
            if (!bucket.empty()) {
                anyFish = true;
                break;
            }
        }
        if (anyFish) {
            glEnable(GL_CULL_FACE);
            glBindTextureUnit(3, fishArrayTex_.id());
            glBindTextureUnit(4, shadowDepthTex_.id());
            glUseProgram(fishProgram_.id());
            glProgramUniformMatrix4fv(fishProgram_.id(), locFishViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
            glProgramUniformMatrix4fv(fishProgram_.id(), locFishLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
            glProgramUniform3fv(fishProgram_.id(), locFishCameraPos_, 1, glm::value_ptr(camTransform.position));
            glProgramUniform3fv(fishProgram_.id(), locFishSunDir_, 1, glm::value_ptr(sunDir));
            glProgramUniform1f(fishProgram_.id(), locFishTimeSec_, timeSec);
            glProgramUniform1f(fishProgram_.id(), locFishFogStart_, fogEnd * 0.45f);
            glProgramUniform1f(fishProgram_.id(), locFishFogEnd_, fogEnd);
            uploadSkyUniforms(fishProgram_.id(), fishSkyLocs_, sky, pointLights);

            for (std::size_t ai = 0U; ai < kFishArchetypeCount; ++ai) {
                const auto& bucket = (*fishBuckets)[ai];
                const InstancedTreeMesh& fm = fishArchetypeMeshes_[ai];
                if (bucket.empty() || fm.indexCount == 0U || fm.vao.id() == 0U) {
                    continue;
                }
                const u32 drawCount = static_cast<u32>(std::min<std::size_t>(bucket.size(), fm.instanceCapacity));
                glNamedBufferSubData(
                    fm.instanceVbo.id(),
                    0,
                    static_cast<GLsizeiptr>(drawCount * sizeof(FishRenderInstance)),
                    bucket.data());
                glBindVertexArray(fm.vao.id());
                glDrawElementsInstanced(
                    GL_TRIANGLES,
                    static_cast<GLsizei>(fm.indexCount),
                    GL_UNSIGNED_INT,
                    nullptr,
                    static_cast<GLsizei>(drawCount));
                stats.trianglesDrawn += (fm.indexCount / 3U) * drawCount;
            }
        }
    }

    // Pass 4: Translucent Flowing Rivers, Waterfalls, Oceans & Local Dynamic Voxel Water
    const auto waterView = registry.view<const WaterColumnTag, const WaterGpuMesh>();
    if (waterView.begin() != waterView.end() || !dynamicWaterMesh_.empty()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);

        glUseProgram(waterProgram_.id());
        glProgramUniformMatrix4fv(waterProgram_.id(), locWaterViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(waterProgram_.id(), locWaterLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(waterProgram_.id(), locWaterTimeSec_, timeSec);
        glProgramUniform3fv(waterProgram_.id(), locWaterCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform3fv(waterProgram_.id(), locWaterSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform1f(waterProgram_.id(), locWaterFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(waterProgram_.id(), locWaterFogEnd_, fogEnd);
        if (locWaterWind_ >= 0) {
            glProgramUniform3f(
                waterProgram_.id(),
                locWaterWind_,
                hudWind.globalFlowDirXZ.x,
                hudWind.globalFlowDirXZ.y,
                hudWind.globalSpeedMs);
        }
        if (locWaterPlayerRing_ >= 0) {
            glProgramUniform4fv(
                waterProgram_.id(),
                locWaterPlayerRing_,
                1,
                glm::value_ptr(playerState.waterPlayerRing));
        }
        if (locWaterRippleCount_ >= 0) {
            const int cnt = static_cast<int>(std::min<u32>(
                playerState.waterRippleCount,
                static_cast<u32>(PlayerRenderState::kMaxWaterRipples)));
            glProgramUniform1i(waterProgram_.id(), locWaterRippleCount_, cnt);
            if (cnt > 0 && locWaterRipples_ >= 0) {
                glProgramUniform4fv(
                    waterProgram_.id(),
                    locWaterRipples_,
                    cnt,
                    glm::value_ptr(playerState.waterRipples[0]));
            }
        }
        uploadSkyUniforms(waterProgram_.id(), waterSkyLocs_, sky, pointLights);

        for (const auto [we, wtag, wgpu] : waterView.each()) {
            (void)we;
            if (wgpu.empty()) {
                continue;
            }
            if (!frustum.intersectsAabb(wtag.boundsMin, wtag.boundsMax)) {
                continue;
            }
            glBindVertexArray(wgpu.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(wgpu.indexCount), GL_UNSIGNED_INT, nullptr);
            stats.trianglesDrawn += wgpu.indexCount / 3U;
        }

        if (!dynamicWaterMesh_.empty()) {
            glBindVertexArray(dynamicWaterMesh_.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dynamicWaterMesh_.indexCount), GL_UNSIGNED_INT, nullptr);
            stats.trianglesDrawn += dynamicWaterMesh_.indexCount / 3U;
        }

        glEnable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // Pass 4.05: Multi-Biome Birds (drawn AFTER translucent water so floating ducks & soaring sky birds stay crisp!)
    if (birdBuckets != nullptr && birdProgram_.id() != 0U && birdArrayTex_.id() != 0U) {
        bool anyBirds = false;
        for (const auto& bucket : *birdBuckets) {
            if (!bucket.empty()) {
                anyBirds = true;
                break;
            }
        }
        if (anyBirds) {
            glEnable(GL_CULL_FACE);
            glBindTextureUnit(3, birdArrayTex_.id());
            glBindTextureUnit(4, shadowDepthTex_.id());
            glUseProgram(birdProgram_.id());
            glProgramUniformMatrix4fv(birdProgram_.id(), locBirdViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
            glProgramUniformMatrix4fv(birdProgram_.id(), locBirdLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
            glProgramUniform3fv(birdProgram_.id(), locBirdCameraPos_, 1, glm::value_ptr(camTransform.position));
            glProgramUniform3fv(birdProgram_.id(), locBirdSunDir_, 1, glm::value_ptr(sunDir));
            glProgramUniform1f(birdProgram_.id(), locBirdNightVis_, sky.nightVisibility);
            glProgramUniform1f(birdProgram_.id(), locBirdFogStart_, fogEnd * 0.50f);
            glProgramUniform1f(birdProgram_.id(), locBirdFogEnd_, fogEnd * 1.15f);
            uploadSkyUniforms(birdProgram_.id(), birdSkyLocs_, sky, pointLights);

            for (std::size_t ai = 0U; ai < kBirdArchetypeCount; ++ai) {
                const auto& bucket = (*birdBuckets)[ai];
                const InstancedTreeMesh& bm = birdArchetypeMeshes_[ai];
                if (bucket.empty() || bm.indexCount == 0U || bm.vao.id() == 0U) {
                    continue;
                }
                const u32 drawCount = static_cast<u32>(std::min<std::size_t>(bucket.size(), bm.instanceCapacity));
                glNamedBufferSubData(
                    bm.instanceVbo.id(),
                    0,
                    static_cast<GLsizeiptr>(drawCount * sizeof(BirdRenderInstance)),
                    bucket.data());
                glBindVertexArray(bm.vao.id());
                glDrawElementsInstanced(
                    GL_TRIANGLES,
                    static_cast<GLsizei>(bm.indexCount),
                    GL_UNSIGNED_INT,
                    nullptr,
                    static_cast<GLsizei>(drawCount));
                stats.trianglesDrawn += (bm.indexCount / 3U) * drawCount;
            }
        }
    }

    // Pass 4.5: Floating Lily Pads & Lotus Blossoms on calm water (1 Draw Call, VBO already cached!)
    const u32 lilyCount = cachedLilyCount_;
    if (lilyCount > 0U) {
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(3, lilyArrayTex_.id());
        glUseProgram(lilyProgram_.id());
        glProgramUniformMatrix4fv(lilyProgram_.id(), locLilyViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(lilyProgram_.id(), locLilyLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(lilyProgram_.id(), locLilyTimeSec_, timeSec);
        glProgramUniform3fv(lilyProgram_.id(), locLilyCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(lilyProgram_.id(), locLilyFadeStart_, 340.0f);
        glProgramUniform1f(lilyProgram_.id(), locLilyFadeEnd_, 440.0f);
        glProgramUniform3fv(lilyProgram_.id(), locLilySunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform1f(lilyProgram_.id(), locLilyFogStart_, fogEnd * 0.42f);
        glProgramUniform1f(lilyProgram_.id(), locLilyFogEnd_, fogEnd);
        uploadSkyUniforms(lilyProgram_.id(), lilySkyLocs_, sky, pointLights);

        glBindVertexArray(lilyMesh_.vao.id());
        glDrawElementsInstanced(
            GL_TRIANGLES,
            static_cast<GLsizei>(lilyMesh_.indexCount),
            GL_UNSIGNED_INT,
            nullptr,
            static_cast<GLsizei>(lilyCount));
        stats.trianglesDrawn += (lilyMesh_.indexCount / 3U) * lilyCount;
        glEnable(GL_CULL_FACE);
    }

    // Pass 4.6: Translucent Monochrome Ghost Blueprints (Campfire / Firewood Pile under construction!)
    if (!ghostBlueprints.empty()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glUseProgram(propProgram_.id());
        glProgramUniformMatrix4fv(propProgram_.id(), locPropViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(propProgram_.id(), locPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform3fv(propProgram_.id(), locPropSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform3fv(propProgram_.id(), locPropCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(propProgram_.id(), locPropFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(propProgram_.id(), locPropFogEnd_, fogEnd);
        glProgramUniform1f(propProgram_.id(), locPropTimeSec_, timeSec);
        glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
        if (locPropCharAmount_ >= 0) {
            glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
        }
        if (locPropGhostAlpha_ >= 0) {
            glProgramUniform1f(propProgram_.id(), locPropGhostAlpha_, 0.44f);
        }
        uploadSkyUniforms(propProgram_.id(), propSkyLocs_, sky, pointLights);

        for (const GhostBlueprintRenderInstance& gb : ghostBlueprints) {
            const glm::vec3 bMin = gb.worldPos + glm::vec3{-0.60f, 0.0f, -0.60f};
            const glm::vec3 bMax = gb.worldPos + glm::vec3{ 0.60f, 0.70f,  0.60f};
            if (!frustum.intersectsAabb(bMin, bMax)) {
                continue;
            }
            if (gb.kind == BlueprintKind::Campfire && campfireMeshes_[0].indexCount > 0U) {
                glBindTextureUnit(0, campfireTex_.id());
                glBindVertexArray(campfireMeshes_[0].vao.id());
                const glm::mat4 model =
                    glm::translate(glm::mat4{1.0f}, gb.worldPos) *
                    glm::rotate(glm::mat4{1.0f}, gb.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
                glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(model));
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(campfireMeshes_[0].indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += campfireMeshes_[0].indexCount / 3U;
            }
        }
        if (locPropGhostAlpha_ >= 0) {
            glProgramUniform1f(propProgram_.id(), locPropGhostAlpha_, 1.0f);
        }
        if (locPropTintColor_ >= 0) {
            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // Pass 4.8: 3D Shape-Aware Block Selection Wireframe Box (hidden when F1 hides HUD)
    if (targetedBlock.has_value() && !(pauseOverlay.hideHud && pauseOverlay.mode == MenuScreenMode::None)) {
        const glm::vec3 expand{0.004f};
        const glm::vec3 bMin = targetedBlock->boxMin - expand;
        const glm::vec3 bMax = targetedBlock->boxMax + expand;

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glLineWidth(2.0f);
        glUseProgram(outlineProgram_.id());
        glProgramUniformMatrix4fv(outlineProgram_.id(), locOutlineViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniform3fv(outlineProgram_.id(), locOutlineBoxMin_, 1, glm::value_ptr(bMin));
        glProgramUniform3fv(outlineProgram_.id(), locOutlineBoxMax_, 1, glm::value_ptr(bMax));
        glProgramUniform4f(outlineProgram_.id(), locOutlineColor_, 1.0f, 1.0f, 1.0f, 0.88f);
        glBindVertexArray(outlineVao_.id());
        glDrawArrays(GL_LINES, 0, 24);
        glLineWidth(1.0f);
        glDisable(GL_BLEND);
    }

    // Pass 4.9: 3D Colored Debug Vector Lines + Dynamic 3D Catenary Fishing Line!
    const bool drawFishingLine =
        playerState.fishing.state == FishingState::Casting ||
        playerState.fishing.state == FishingState::Bobbing ||
        playerState.fishing.state == FishingState::Biting ||
        playerState.fishing.state == FishingState::Fighting ||
        playerState.fishing.state == FishingState::CatchLanding;
    if (drawFishingLine) {
        const glm::vec3 tipPos = hasLastRodTipWorldPos_
            ? lastRodTipWorldPos_
            : (camTransform.position + camFwd * 1.15f + glm::vec3{0.0f, -0.15f, 0.0f});
        const glm::vec3 endPos = playerState.fishing.lineEndPos;
        const f32 dist = glm::length(endPos - tipPos);
        const f32 tens = std::clamp(playerState.fishing.lineTension01, 0.0f, 1.0f);
        const bool fighting = (playerState.fishing.state == FishingState::Fighting);
        const f32 sag = fighting
            ? std::max(0.01f, (1.0f - tens) * 0.34f)
            : std::clamp(dist * 0.08f, 0.06f, 0.72f);

        glm::vec4 lineColor{0.93f, 0.91f, 0.85f, 0.92f};
        if (fighting) {
            if (tens > 0.78f) {
                const f32 pulse = 0.65f + 0.35f * std::sin(timeSec * 22.0f);
                lineColor = glm::vec4{1.0f, 0.24f * pulse, 0.20f * pulse, 0.98f};
            } else if (tens > 0.48f) {
                const f32 u = (tens - 0.48f) / 0.30f;
                lineColor = glm::mix(glm::vec4{0.95f, 0.93f, 0.86f, 0.94f}, glm::vec4{1.0f, 0.68f, 0.22f, 0.96f}, u);
            }
        }

        constexpr int kLineSegs = 14;
        fishingLineVerts_.clear();
        fishingLineVerts_.reserve(static_cast<std::size_t>(kLineSegs) * 2U);
        auto sampleLinePt = [&](int i) -> glm::vec3 {
            const f32 t = static_cast<f32>(i) / static_cast<f32>(kLineSegs);
            glm::vec3 p = tipPos + (endPos - tipPos) * t;
            const f32 para = 4.0f * t * (1.0f - t);
            p.y -= sag * para;
            if (fighting && tens > 0.62f) {
                const f32 vib = (tens - 0.62f) * 0.045f * std::sin(timeSec * 66.0f + t * 9.0f) * para;
                p.x += vib;
            }
            return p;
        };
        glm::vec3 prevP = sampleLinePt(0);
        for (int i = 1; i <= kLineSegs; ++i) {
            const glm::vec3 curP = sampleLinePt(i);
            fishingLineVerts_.push_back(DebugLineVertex{prevP, lineColor});
            fishingLineVerts_.push_back(DebugLineVertex{curP, lineColor});
            prevP = curP;
        }
        const std::size_t fvCount = std::min(fishingLineVerts_.size(), debugLineCapacity_);
        if (fvCount > 0U) {
            glNamedBufferSubData(
                debugLineVbo_.id(),
                0,
                static_cast<GLsizeiptr>(fvCount * sizeof(DebugLineVertex)),
                fishingLineVerts_.data());
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glLineWidth(fighting ? 2.4f : 1.8f);
            glUseProgram(debugLineProgram_.id());
            glProgramUniformMatrix4fv(debugLineProgram_.id(), locDebugLineViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
            glBindVertexArray(debugLineVao_.id());
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(fvCount));
            glLineWidth(1.0f);
            glDisable(GL_BLEND);
        }
    }

    if (!debugLines.empty()) {
        const std::size_t lineVertCount = std::min(debugLines.size(), debugLineCapacity_);
        glNamedBufferSubData(
            debugLineVbo_.id(),
            0,
            static_cast<GLsizeiptr>(lineVertCount * sizeof(DebugLineVertex)),
            debugLines.data());

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glLineWidth(2.0f);
        glUseProgram(debugLineProgram_.id());
        glProgramUniformMatrix4fv(debugLineProgram_.id(), locDebugLineViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glBindVertexArray(debugLineVao_.id());
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lineVertCount));
        glLineWidth(1.0f);
        glDisable(GL_BLEND);
    }

    // Pass 4.95: 3D Volumetric Translucent Voxel Heatmap (Air-Block Thermodynamics toggled via [K])
    if (!thermalCubes.empty()) {
        const u32 cubeCount = uploadInstances(thermalCubeMesh_, thermalCubes);
        if (cubeCount > 0U) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            glEnable(GL_CULL_FACE);

            glUseProgram(thermalCubeProgram_.id());
            glProgramUniformMatrix4fv(thermalCubeProgram_.id(), locThermalCubeViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
            glBindVertexArray(thermalCubeMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(thermalCubeMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(cubeCount));
            stats.trianglesDrawn += (thermalCubeMesh_.indexCount / 3U) * cubeCount;

            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }
    }

    if (!pauseOverlay.hideHud || pauseOverlay.mode != MenuScreenMode::None) {
        renderHud(
            camTransform.position,
            camFwd,
            viewProj,
            sky,
            perfStats,
            hudWaterSample,
            hudWind,
            hudThermo,
            hotbar,
            hudBiome,
            targetedBlock,
            targetedSoil,
            playerState,
            pauseOverlay,
            skeletons,
            floatingCombatTexts,
            safeW,
            safeH);
    }

    glEndQuery(GL_TIME_ELAPSED);
    gpuTimerIssued_[gpuTimerWriteIdx_] = true;
    gpuTimerWriteIdx_ = (gpuTimerWriteIdx_ + 1U) % gpuTimerQueries_.size();
    stats.gpuTimeMs = lastGpuTimeMs_;
    return stats;
}

void Renderer::flushUiVerts(int framebufferWidth, int framebufferHeight, GLuint textureId) {
    if (uiVerts_.empty()) {
        return;
    }

    if (uiVerts_.size() > uiVboCapacity_) {
        uiVboCapacity_ = std::max(uiVerts_.size(), uiVboCapacity_ * 2U);
        uiVbo_ = gl::createBuffer();
        glNamedBufferStorage(
            uiVbo_.id(),
            static_cast<GLsizeiptr>(uiVboCapacity_ * sizeof(UiVertex)),
            nullptr,
            GL_DYNAMIC_STORAGE_BIT);
        glVertexArrayVertexBuffer(uiVao_.id(), 0, uiVbo_.id(), 0, static_cast<GLsizei>(sizeof(UiVertex)));
    }

    const std::size_t count = uiVerts_.size();
    glNamedBufferSubData(
        uiVbo_.id(),
        0,
        static_cast<GLsizeiptr>(count * sizeof(UiVertex)),
        uiVerts_.data());

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glBindTextureUnit(0, (textureId != 0U) ? textureId : blockAtlas_.id());
    glUseProgram(uiProgram_.id());
    glProgramUniform2f(
        uiProgram_.id(),
        locUiViewport_,
        static_cast<f32>(framebufferWidth),
        static_cast<f32>(framebufferHeight));
    glBindVertexArray(uiVao_.id());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(count));

    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
}

void Renderer::renderUiToolIcons(
    int framebufferWidth,
    int framebufferHeight,
    std::span<const UiToolIconDraw> icons) {
    if (icons.empty() || !propProgram_) {
        return;
    }

    const f32 fbW = static_cast<f32>(std::max(1, framebufferWidth));
    const f32 fbH = static_cast<f32>(std::max(1, framebufferHeight));

    // Standard right-handed orthographic projection (bottom-left origin, +Z toward viewer)
    // so all .bbmodel cubes keep standard CCW back-face culling and crisp 3D depth!
    const glm::mat4 uiOrtho = glm::ortho(0.0f, fbW, 0.0f, fbH, -250.0f, 250.0f);
    // Offset shadow projection outside [0..1] Z so prop.frag skips world shadow sampling (100% clean studio light)
    const glm::mat4 noShadowMat = glm::translate(glm::mat4(1.0f), glm::vec3{0.0f, 0.0f, 5.0f});

    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_BLEND);

    glUseProgram(propProgram_.id());
    glProgramUniformMatrix4fv(propProgram_.id(), locPropViewProj_, 1, GL_FALSE, glm::value_ptr(uiOrtho));
    glProgramUniformMatrix4fv(propProgram_.id(), locPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(noShadowMat));
    const glm::vec3 studioSun = glm::normalize(glm::vec3{0.42f, 0.68f, 0.60f});
    glProgramUniform3fv(propProgram_.id(), locPropSunDir_, 1, glm::value_ptr(studioSun));
    glProgramUniform3f(propProgram_.id(), locPropCameraPos_, fbW * 0.5f, fbH * 0.5f, 200.0f);
    glProgramUniform1f(propProgram_.id(), locPropFogStart_, 1e6f);
    glProgramUniform1f(propProgram_.id(), locPropFogEnd_, 2e6f);
    glProgramUniform1f(propProgram_.id(), locPropTimeSec_, 0.0f);
    if (locPropLit_ >= 0) glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
    if (locPropCharAmount_ >= 0) glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
    if (locPropGhostAlpha_ >= 0) glProgramUniform1f(propProgram_.id(), locPropGhostAlpha_, 1.0f);
    if (propSkyLocs_.sunColor >= 0) glProgramUniform3f(propProgram_.id(), propSkyLocs_.sunColor, 1.08f, 1.06f, 1.00f);
    if (propSkyLocs_.ambientSky >= 0) glProgramUniform3f(propProgram_.id(), propSkyLocs_.ambientSky, 0.62f, 0.64f, 0.68f);
    if (propSkyLocs_.ambientGround >= 0) glProgramUniform3f(propProgram_.id(), propSkyLocs_.ambientGround, 0.36f, 0.36f, 0.38f);
    if (propSkyLocs_.valleyFogParams >= 0) glProgramUniform4f(propProgram_.id(), propSkyLocs_.valleyFogParams, 0.0f, 0.0f, 1.0f, 0.0f);
    if (propSkyLocs_.underwaterParams >= 0) glProgramUniform4f(propProgram_.id(), propSkyLocs_.underwaterParams, 0.0f, 0.0f, 0.0f, 0.0f);
    if (propSkyLocs_.pointLightCount >= 0) glProgramUniform1i(propProgram_.id(), propSkyLocs_.pointLightCount, 0);

    for (const UiToolIconDraw& ic : icons) {
        if (ic.isScaffoldBlock) {
            const ToolGpuModel& sm = scaffoldIconModel_;
            if (sm.handleMesh.indexCount == 0U) {
                continue;
            }
            glm::mat4 rot(1.0f);
            rot = glm::rotate(rot, glm::radians(26.0f), glm::vec3{1.0f, 0.0f, 0.0f});
            rot = glm::rotate(rot, glm::radians(38.0f), glm::vec3{0.0f, 1.0f, 0.0f});
            glm::vec3 rMin{1e9f};
            glm::vec3 rMax{-1e9f};
            for (int mask = 0; mask < 8; ++mask) {
                const glm::vec3 corner{
                    (mask & 1) ? sm.boundsMax.x : sm.boundsMin.x,
                    (mask & 2) ? sm.boundsMax.y : sm.boundsMin.y,
                    (mask & 4) ? sm.boundsMax.z : sm.boundsMin.z,
                };
                const glm::vec3 rc = glm::vec3(rot * glm::vec4(corner, 1.0f));
                rMin = glm::min(rMin, rc);
                rMax = glm::max(rMax, rc);
            }
            const glm::vec3 rotCenter = (rMin + rMax) * 0.5f;
            const f32 maxProj = std::max({rMax.x - rMin.x, rMax.y - rMin.y, 0.05f});
            const f32 scale = (ic.radius * 2.02f) / maxProj;
            const f32 glY = fbH - ic.center.y;
            glm::mat4 model(1.0f);
            model = glm::translate(model, glm::vec3{ic.center.x, glY, 0.0f});
            model = glm::scale(model, glm::vec3{scale});
            model = glm::translate(model, -rotCenter);
            model = model * rot;

            glBindTextureUnit(0, sm.texture ? sm.texture.id() : whiteTex_.id());
            glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(model));
            if (locPropTintColor_ >= 0) {
                glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
            }
            glBindVertexArray(sm.handleMesh.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(sm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
            continue;
        }

        const std::size_t tIdx = static_cast<std::size_t>(ic.tool);
        if (ic.tool == ToolKind::None || tIdx >= toolModels_.size()) {
            continue;
        }
        const ToolGpuModel& tm = toolModels_[tIdx];
        if (tm.handleMesh.indexCount == 0U && tm.bladeMesh.indexCount == 0U) {
            continue;
        }

        // Iconic 3/4 diagonal presentation angle tailored to each tool / resource's principal plane:
        // - Cobblestone: isometric rock angle (+28 pitch, +32 yaw)
        // - Stick: diagonal forest twig (+24 pitch, +18 yaw, -36 tilt)
        // - Shovel scoop spans X -> gentle +24 deg Y yaw shows full broad scoop + thickness
        // - Axe/Pickaxe/Hoe/Sword/Knife profiles span Z -> -70 deg Y yaw shows full profile + 3D thickness
        f32 yawDeg = (ic.tool == ToolKind::MetalShovel) ? 24.0f : -70.0f;
        f32 pitchDeg = (ic.tool == ToolKind::MetalShovel) ? 16.0f : 14.0f;
        f32 tiltDeg = -42.0f;
        if (ic.tool == ToolKind::Cobblestone || ic.tool == ToolKind::Flint ||
            ic.tool == ToolKind::CopperNugget) {
            yawDeg = 32.0f;
            pitchDeg = 28.0f;
            tiltDeg = 0.0f;
        } else if (ic.tool == ToolKind::Stick) {
            yawDeg = 18.0f;
            pitchDeg = 24.0f;
            tiltDeg = -34.0f;
        }

        glm::mat4 rot(1.0f);
        rot = glm::rotate(rot, glm::radians(tiltDeg), glm::vec3{0.0f, 0.0f, 1.0f});
        rot = glm::rotate(rot, glm::radians(pitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
        rot = glm::rotate(rot, glm::radians(yawDeg), glm::vec3{0.0f, 1.0f, 0.0f});

        // Compute exact rotated 2D AABB from the 8 corners of the tool's real 3D mesh bounds
        // so even asymmetric heads (Axe, Hoe) center 100% accurately inside every slot!
        glm::vec3 rMin{1e9f};
        glm::vec3 rMax{-1e9f};
        for (int mask = 0; mask < 8; ++mask) {
            const glm::vec3 corner{
                (mask & 1) ? tm.boundsMax.x : tm.boundsMin.x,
                (mask & 2) ? tm.boundsMax.y : tm.boundsMin.y,
                (mask & 4) ? tm.boundsMax.z : tm.boundsMin.z,
            };
            const glm::vec3 rc = glm::vec3(rot * glm::vec4(corner, 1.0f));
            rMin = glm::min(rMin, rc);
            rMax = glm::max(rMax, rc);
        }
        const glm::vec3 rotCenter = (rMin + rMax) * 0.5f;
        const f32 maxProj = std::max({rMax.x - rMin.x, rMax.y - rMin.y, 0.05f});
        const f32 scale = (ic.radius * 2.02f) / maxProj;

        const f32 glY = fbH - ic.center.y;
        glm::mat4 model(1.0f);
        model = glm::translate(model, glm::vec3{ic.center.x, glY, 0.0f});
        model = glm::scale(model, glm::vec3{scale});
        model = glm::translate(model, -rotCenter);
        model = model * rot;

        const bool hasTex = static_cast<bool>(tm.texture);
        glBindTextureUnit(0, hasTex ? tm.texture.id() : whiteTex_.id());
        glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(model));

        const MetalMaterialInfo mi = metalMaterialInfo(isFlintOnlyTool(ic.tool) ? MetalType::Flint : ic.metal);

        if (tm.handleMesh.indexCount > 0U) {
            if (locPropTintColor_ >= 0) {
                if (hasTex) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                } else {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.46f, 0.30f, 0.16f);
                }
            }
            glBindVertexArray(tm.handleMesh.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
        }
        if (tm.bladeMesh.indexCount > 0U) {
            if (locPropTintColor_ >= 0) {
                if (ic.tool == ToolKind::TorchLit) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.95f, 1.05f, 0.28f);
                } else if (ic.tool == ToolKind::TorchUnlit) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.30f, 0.25f, 0.22f);
                } else if (ic.tool == ToolKind::Paintbrush) {
                    glProgramUniform3f(
                        propProgram_.id(),
                        locPropTintColor_,
                        activePaintIconTipColor_.r,
                        activePaintIconTipColor_.g,
                        activePaintIconTipColor_.b);
                } else if (hasTex && (isFlintOnlyTool(ic.tool) || isFireStarterTool(ic.tool))) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                } else if (hasTex) {
                    const glm::vec3 alloyTint = glm::min(glm::vec3(1.45f), mi.bladeColor * 1.28f);
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, alloyTint.r, alloyTint.g, alloyTint.b);
                } else {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, mi.bladeColor.r, mi.bladeColor.g, mi.bladeColor.b);
                }
            }
            glBindVertexArray(tm.bladeMesh.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
        }
    }
    if (locPropTintColor_ >= 0) {
        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
    }
}

void Renderer::renderBackHolsteredTools(
    const glm::mat4& torsoMat,
    const std::array<BackHolsterSlotRender, 2>& backHolster,
    u32* outTrianglesDrawn) const {
    for (std::size_t slot = 0U; slot < 2U; ++slot) {
        const BackHolsterSlotRender& bh = backHolster[slot];
        if (!bh.visible || bh.tool == ToolKind::None || isResourceItem(bh.tool)) {
            continue;
        }
        const std::size_t tIdx = static_cast<std::size_t>(bh.tool);
        if (tIdx >= toolModels_.size()) {
            continue;
        }
        const ToolGpuModel& tm = toolModels_[tIdx];
        if (tm.handleMesh.indexCount == 0U && tm.bladeMesh.indexCount == 0U) {
            continue;
        }
        const MetalMaterialInfo mi = metalMaterialInfo(isFlintOnlyTool(bh.tool) ? MetalType::Flint : bh.metal);
        const f32 sideSign = (slot == 0U) ? 1.0f : -1.0f; // 0 = Right shoulder diagonal, 1 = Left shoulder X-cross
        const f32 backZ = (slot == 0U) ? 0.168f : 0.210f; // 4.2cm layered separation prevents any Z-fighting!

        glm::mat4 m = torsoMat;
        if (bh.tool == ToolKind::FlintKnife) {
            // Tucked neatly across the lower back belt
            m = glm::translate(m, glm::vec3{0.05f * sideSign, 0.07f, backZ - 0.008f});
            m = glm::rotate(m, glm::radians(-68.0f * sideSign), glm::vec3{0.0f, 0.0f, 1.0f});
            m = glm::rotate(m, glm::radians(90.0f * sideSign), glm::vec3{0.0f, 1.0f, 0.0f});
            m = glm::translate(m, glm::vec3{0.0f, -0.10f, 0.0f});
        } else if (bh.tool == ToolKind::MetalSword) {
            // Iconic medieval back-sheathed sword: hilt/pommel peeking above shoulder, blade angling diagonally down!
            m = glm::translate(m, glm::vec3{0.01f * sideSign, 0.24f, backZ});
            m = glm::rotate(m, glm::radians((180.0f - 36.0f) * sideSign), glm::vec3{0.0f, 0.0f, 1.0f});
            m = glm::rotate(m, glm::radians(90.0f), glm::vec3{0.0f, 1.0f, 0.0f});
            m = glm::translate(m, glm::vec3{0.0f, -0.26f, 0.0f});
        } else if (bh.tool == ToolKind::MetalShovel) {
            // Shovel scoop is flat in XY plane already (no 90Y needed)
            m = glm::translate(m, glm::vec3{0.01f * sideSign, 0.23f, backZ});
            m = glm::rotate(m, glm::radians(-36.0f * sideSign), glm::vec3{0.0f, 0.0f, 1.0f});
            m = glm::translate(m, glm::vec3{0.0f, -0.20f, 0.0f});
        } else if (bh.tool == ToolKind::FishingRod) {
            // Stand straight upright along the side of the back and lower down neatly
            m = glm::translate(m, glm::vec3{0.11f * sideSign, -0.18f, backZ});
        } else {
            // Axe / Pickaxe / Hoe: rotate 90 deg Y so blade/pick head lies 100% flat parallel to back (zero chest poke!)
            m = glm::translate(m, glm::vec3{0.01f * sideSign, 0.24f, backZ});
            m = glm::rotate(m, glm::radians(-36.0f * sideSign), glm::vec3{0.0f, 0.0f, 1.0f});
            m = glm::rotate(m, glm::radians(90.0f * sideSign), glm::vec3{0.0f, 1.0f, 0.0f});
            m = glm::translate(m, glm::vec3{0.0f, -0.15f, 0.0f});
        }

        const bool hasTex = static_cast<bool>(tm.texture);
        glBindTextureUnit(0, hasTex ? tm.texture.id() : whiteTex_.id());
        glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(m));
        if (tm.handleMesh.indexCount > 0U) {
            if (locPropTintColor_ >= 0) {
                if (hasTex) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                } else {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.46f, 0.30f, 0.16f);
                }
            }
            glBindVertexArray(tm.handleMesh.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
            if (outTrianglesDrawn != nullptr) {
                *outTrianglesDrawn += tm.handleMesh.indexCount / 3U;
            }
        }
        if (tm.bladeMesh.indexCount > 0U) {
            if (locPropTintColor_ >= 0) {
                if (hasTex && isFlintOnlyTool(bh.tool)) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                } else if (hasTex) {
                    const glm::vec3 alloyTint = glm::min(glm::vec3(1.45f), mi.bladeColor * 1.28f);
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, alloyTint.r, alloyTint.g, alloyTint.b);
                } else {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, mi.bladeColor.r, mi.bladeColor.g, mi.bladeColor.b);
                }
            }
            glBindVertexArray(tm.bladeMesh.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
            if (outTrianglesDrawn != nullptr) {
                *outTrianglesDrawn += tm.bladeMesh.indexCount / 3U;
            }
        }
    }
    if (locPropTintColor_ >= 0) {
        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
    }
}

void Renderer::updatePlayerSkinTexture(std::span<const u8> rgba64x64) noexcept {
    if (rgba64x64.size() != kCharacterSkinByteCount) {
        return;
    }
    if (!playerTex_) {
        playerTex_ = gl::createTexture(GL_TEXTURE_2D);
        glTextureStorage2D(
            playerTex_.id(),
            1,
            GL_RGBA8,
            static_cast<GLsizei>(kCharacterSkinWidth),
            static_cast<GLsizei>(kCharacterSkinHeight));
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    // Recreate cleanly if initial texture had different dimensions or mip levels
    GLint texW = 0;
    GLint texH = 0;
    glGetTextureLevelParameteriv(playerTex_.id(), 0, GL_TEXTURE_WIDTH, &texW);
    glGetTextureLevelParameteriv(playerTex_.id(), 0, GL_TEXTURE_HEIGHT, &texH);
    if (texW != static_cast<GLint>(kCharacterSkinWidth) || texH != static_cast<GLint>(kCharacterSkinHeight)) {
        playerTex_ = gl::createTexture(GL_TEXTURE_2D);
        glTextureStorage2D(
            playerTex_.id(),
            1,
            GL_RGBA8,
            static_cast<GLsizei>(kCharacterSkinWidth),
            static_cast<GLsizei>(kCharacterSkinHeight));
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(playerTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glTextureSubImage2D(
        playerTex_.id(),
        0,
        0,
        0,
        static_cast<GLsizei>(kCharacterSkinWidth),
        static_cast<GLsizei>(kCharacterSkinHeight),
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        rgba64x64.data());
}

void Renderer::renderUiPlayerPreview(
    int framebufferWidth,
    int framebufferHeight,
    const UiRect& box,
    f32 mouseX,
    f32 mouseY,
    f32 timeSec,
    const HotbarItem& heldItem,
    const std::array<BackHolsterSlotRender, 2>& backHolster,
    BodyType bodyType,
    u8 hairStyleIdx,
    const glm::vec3& hairColor,
    std::optional<f32> overrideYawDeg) {
    const bool useFemaleRig = (bodyType == BodyType::Female) && !playerFemaleBoneMeshes_.empty();
    const BbModelData& activeModel = useFemaleRig ? playerFemaleModel_ : playerModel_;
    const std::vector<PropGpuMesh>& activeBoneMeshes = useFemaleRig ? playerFemaleBoneMeshes_ : playerBoneMeshes_;
    if (!propProgram_ || !playerTex_ || activeBoneMeshes.empty()) {
        return;
    }
    const int vpX = std::max(0, static_cast<int>(std::floor(box.x)));
    const int vpW = std::max(1, static_cast<int>(std::floor(box.w)));
    const int vpH = std::max(1, static_cast<int>(std::floor(box.h)));
    const int vpY = std::max(0, framebufferHeight - static_cast<int>(std::floor(box.y + box.h)));

    glEnable(GL_SCISSOR_TEST);
    glScissor(vpX, vpY, vpW, vpH);
    glViewport(vpX, vpY, vpW, vpH);
    glClear(GL_DEPTH_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_BLEND);

    const f32 aspect = static_cast<f32>(vpW) / static_cast<f32>(vpH);
    const glm::mat4 proj = glm::perspective(glm::radians(30.0f), aspect, 0.1f, 30.0f);
    const f32 camDistZ = overrideYawDeg.has_value() ? 4.35f : 4.15f;
    const glm::mat4 view = glm::lookAt(
        glm::vec3{0.0f, 1.04f, camDistZ},
        glm::vec3{0.0f, 0.96f, 0.0f},
        glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 vp = proj * view;
    const glm::mat4 noShadowMat = glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, 5.0f});

    f32 bodyYawDeg = 180.0f;
    f32 headYawDeg = 0.0f;
    f32 headPitchDeg = 0.0f;
    if (overrideYawDeg.has_value()) {
        bodyYawDeg = *overrideYawDeg + std::sin(timeSec * 0.85f) * 1.5f;
    } else {
        // Minecraft-style smooth mouse cursor look-at tracking for [E] Inventory!
        const f32 boxCx = box.x + box.w * 0.5f;
        const f32 headCy = box.y + box.h * 0.28f;
        const f32 normX = (mouseX >= 0.0f) ? std::clamp((mouseX - boxCx) / 240.0f, -1.0f, 1.0f) : 0.12f;
        const f32 normY = (mouseY >= 0.0f) ? std::clamp((mouseY - headCy) / 210.0f, -1.0f, 1.0f) : 0.0f;
        bodyYawDeg = 180.0f + normX * 22.0f + std::sin(timeSec * 0.9f) * 2.5f;
        headYawDeg = normX * 36.0f;
        headPitchDeg = -normY * 26.0f;
    }

    const glm::mat4 rootMat = glm::rotate(glm::mat4{1.0f}, glm::radians(bodyYawDeg), glm::vec3{0.0f, 1.0f, 0.0f});
    std::array<BbPoseOverride, 1> overrides{{
        BbPoseOverride{"head", glm::vec3{headPitchDeg, headYawDeg, 0.0f}, glm::vec3{0.0f}},
    }};
    BbPoseInput pose{};
    pose.rootTransform = rootMat;
    pose.animTimeSec = timeSec;
    pose.locomotionSpeed01 = 0.0f;
    pose.isRunning = false;
    pose.isFlying = false;
    pose.actionAnim = PlayerActionAnim::None;
    pose.swingProgress01 = 0.0f;
    pose.overrides = overrides;
    evaluateBbPose(activeModel, pose, playerBoneMatrices_);

    glUseProgram(propProgram_.id());
    glProgramUniformMatrix4fv(propProgram_.id(), locPropViewProj_, 1, GL_FALSE, glm::value_ptr(vp));
    glProgramUniformMatrix4fv(propProgram_.id(), locPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(noShadowMat));
    const glm::vec3 studioSun = glm::normalize(glm::vec3{0.38f, 0.66f, 0.64f});
    glProgramUniform3fv(propProgram_.id(), locPropSunDir_, 1, glm::value_ptr(studioSun));
    glProgramUniform3f(propProgram_.id(), locPropCameraPos_, 0.0f, 1.04f, camDistZ);
    glProgramUniform1f(propProgram_.id(), locPropFogStart_, 1e6f);
    glProgramUniform1f(propProgram_.id(), locPropFogEnd_, 2e6f);
    glProgramUniform1f(propProgram_.id(), locPropTimeSec_, timeSec);
    if (locPropLit_ >= 0) glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
    if (locPropCharAmount_ >= 0) glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
    if (locPropGhostAlpha_ >= 0) glProgramUniform1f(propProgram_.id(), locPropGhostAlpha_, 1.0f);
    if (locPropTintColor_ >= 0) glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
    if (propSkyLocs_.sunColor >= 0) glProgramUniform3f(propProgram_.id(), propSkyLocs_.sunColor, 1.05f, 1.04f, 1.00f);
    if (propSkyLocs_.ambientSky >= 0) glProgramUniform3f(propProgram_.id(), propSkyLocs_.ambientSky, 0.58f, 0.60f, 0.64f);
    if (propSkyLocs_.ambientGround >= 0) glProgramUniform3f(propProgram_.id(), propSkyLocs_.ambientGround, 0.34f, 0.34f, 0.36f);
    if (propSkyLocs_.valleyFogParams >= 0) glProgramUniform4f(propProgram_.id(), propSkyLocs_.valleyFogParams, 0.0f, 0.0f, 1.0f, 0.0f);
    if (propSkyLocs_.underwaterParams >= 0) glProgramUniform4f(propProgram_.id(), propSkyLocs_.underwaterParams, 0.0f, 0.0f, 0.0f, 0.0f);
    if (propSkyLocs_.pointLightCount >= 0) glProgramUniform1i(propProgram_.id(), propSkyLocs_.pointLightCount, 0);

    glBindTextureUnit(0, playerTex_.id());
    for (std::size_t bi = 0U; bi < activeBoneMeshes.size(); ++bi) {
        const PropGpuMesh& boneMesh = activeBoneMeshes[bi];
        if (boneMesh.indexCount == 0U) {
            continue;
        }
        glBindVertexArray(boneMesh.vao.id());
        glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(playerBoneMatrices_[bi]));
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(boneMesh.indexCount), GL_UNSIGNED_INT, nullptr);
    }

    // Draw 3D Hairstyle attached to the "head" bone in the UI Preview!
    if (hairStyleIdx > 0U && hairStyleIdx < kHairStyleCount && hairMeshes_[hairStyleIdx].indexCount > 0U) {
        if (const i32 headBoneIdx = activeModel.findBone("head");
            headBoneIdx >= 0 && static_cast<std::size_t>(headBoneIdx) < playerBoneMatrices_.size()) {
            const PropGpuMesh& hm = hairMeshes_[hairStyleIdx];
            glBindTextureUnit(0, hairTex_ ? hairTex_.id() : whiteTex_.id());
            if (locPropTintColor_ >= 0) {
                glProgramUniform3fv(propProgram_.id(), locPropTintColor_, 1, glm::value_ptr(hairColor));
            }
            glProgramUniformMatrix4fv(
                propProgram_.id(),
                locPropModel_,
                1,
                GL_FALSE,
                glm::value_ptr(playerBoneMatrices_[static_cast<std::size_t>(headBoneIdx)]));
            glBindVertexArray(hm.vao.id());
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(hm.indexCount), GL_UNSIGNED_INT, nullptr);
            if (locPropTintColor_ >= 0) {
                glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
            }
            glBindTextureUnit(0, playerTex_.id());
        }
    }

    // Show back-holstered tools peeking cleanly behind the shoulders in the [E] Character Preview too!
    if (const i32 torsoBoneIdx = activeModel.findBone("torso");
        torsoBoneIdx >= 0 && static_cast<std::size_t>(torsoBoneIdx) < playerBoneMatrices_.size()) {
        renderBackHolsteredTools(
            playerBoneMatrices_[static_cast<std::size_t>(torsoBoneIdx)],
            backHolster,
            nullptr);
    }

    // Also render the player's currently held tool/resource right in their hand in the portrait!
    if (heldItem.isTool() || heldItem.isResource()) {
        const std::size_t tIdx = static_cast<std::size_t>(heldItem.tool);
        const i32 handBoneIdx = activeModel.findBone("arm_lower_r");
        if (tIdx < toolModels_.size() && handBoneIdx >= 0 &&
            static_cast<std::size_t>(handBoneIdx) < playerBoneMatrices_.size()) {
            const ToolGpuModel& tm = toolModels_[tIdx];
            const MetalMaterialInfo mi = metalMaterialInfo(
                isFlintOnlyTool(heldItem.tool) ? MetalType::Flint : heldItem.metal);
            glm::mat4 toolMat = playerBoneMatrices_[static_cast<std::size_t>(handBoneIdx)];
            toolMat = glm::translate(toolMat, glm::vec3{0.0f, -0.28f, -0.05f});
            if (heldItem.tool == ToolKind::Cobblestone || heldItem.tool == ToolKind::Flint ||
                heldItem.tool == ToolKind::CopperNugget) {
                toolMat = glm::rotate(toolMat, glm::radians(-20.0f), glm::vec3{1.0f, 0.0f, 0.0f});
                toolMat = glm::scale(toolMat, glm::vec3{0.58f});
                toolMat = glm::translate(toolMat, glm::vec3{0.0f, -0.08f, -0.04f});
            } else if (heldItem.tool == ToolKind::Stick) {
                toolMat = glm::rotate(toolMat, glm::radians(-62.0f), glm::vec3{1.0f, 0.0f, 0.0f});
                toolMat = glm::rotate(toolMat, glm::radians(90.0f), glm::vec3{0.0f, 0.0f, 1.0f});
                toolMat = glm::scale(toolMat, glm::vec3{0.85f});
                toolMat = glm::translate(toolMat, glm::vec3{0.16f, -0.03f, 0.0f});
            } else {
                toolMat = glm::rotate(toolMat, glm::radians(-68.0f), glm::vec3{1.0f, 0.0f, 0.0f});
                toolMat = glm::rotate(toolMat, glm::radians(180.0f), glm::vec3{0.0f, 1.0f, 0.0f});
            }
            const bool hasTex = static_cast<bool>(tm.texture);
            glBindTextureUnit(0, hasTex ? tm.texture.id() : whiteTex_.id());
            glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(toolMat));
            if (tm.handleMesh.indexCount > 0U) {
                if (locPropTintColor_ >= 0) {
                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                }
                glBindVertexArray(tm.handleMesh.vao.id());
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
            }
            if (tm.bladeMesh.indexCount > 0U) {
                if (locPropTintColor_ >= 0) {
                    if (heldItem.tool == ToolKind::TorchLit) {
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 2.0f, 1.10f, 0.30f);
                    } else if (heldItem.tool == ToolKind::TorchUnlit) {
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 0.30f, 0.25f, 0.22f);
                    } else if (heldItem.tool == ToolKind::Paintbrush) {
                        glProgramUniform3f(
                            propProgram_.id(),
                            locPropTintColor_,
                            activePaintIconTipColor_.r,
                            activePaintIconTipColor_.g,
                            activePaintIconTipColor_.b);
                    } else if (hasTex && (isFlintOnlyTool(heldItem.tool) || isFireStarterTool(heldItem.tool))) {
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
                    } else {
                        const glm::vec3 alloyTint = glm::min(glm::vec3(1.45f), mi.bladeColor * 1.28f);
                        glProgramUniform3f(propProgram_.id(), locPropTintColor_, alloyTint.r, alloyTint.g, alloyTint.b);
                    }
                }
                glBindVertexArray(tm.bladeMesh.vao.id());
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
            }
            if (locPropTintColor_ >= 0) {
                glProgramUniform3f(propProgram_.id(), locPropTintColor_, 1.0f, 1.0f, 1.0f);
            }
        }
    }

    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, framebufferWidth, framebufferHeight);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
}

void Renderer::renderMenuScreen(int framebufferWidth, int framebufferHeight, const MenuUiState& menu) {
    const int safeW = std::max(1, framebufferWidth);
    const int safeH = std::max(1, framebufferHeight);
    glViewport(0, 0, safeW, safeH);

    // Clean sleek dark-monochrome solid backdrop
    glClearColor(0.03f, 0.03f, 0.04f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Unified monochrome UI palette (AGENTS.md Section 6)
    constexpr glm::vec4 kUiBg{0.02f, 0.02f, 0.03f, 0.78f};
    constexpr glm::vec4 kUiBorder{1.0f, 1.0f, 1.0f, 0.24f};
    constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
    constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
    constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};
    constexpr glm::vec4 kUiText{1.0f, 1.0f, 1.0f, 0.96f};
    constexpr glm::vec4 kUiTextSub{0.76f, 0.76f, 0.78f, 0.88f};

    uiVerts_.clear();

    auto drawButton = [&](const UiRect& r, std::string_view label, bool active = false, bool enabled = true, f32 scale = 2.0f) {
        const bool hovered = enabled && r.contains(menu.mouseX, menu.mouseY);
        const glm::vec4 fill = !enabled
            ? glm::vec4{0.05f, 0.05f, 0.06f, 0.65f}
            : (active ? glm::vec4{0.24f, 0.24f, 0.28f, 0.94f} : (hovered ? kBtnHov : kBtnDef));
        const glm::vec4 bdr = !enabled
            ? glm::vec4{1.0f, 1.0f, 1.0f, 0.12f}
            : (active ? glm::vec4{1.0f, 1.0f, 1.0f, 0.92f} : (hovered ? kBtnBorderHov : kUiBorder));
        const glm::vec4 txt = enabled ? kUiText : glm::vec4{0.50f, 0.50f, 0.52f, 0.72f};
        pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, fill);
        pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, active ? 1.8f : 1.0f, bdr);
        const f32 tw = measureUiTextWidth(label, scale);
        const f32 th = 7.0f * scale;
        pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, scale, label, txt);
    };

    std::optional<UiRect> menuPreviewBox{};
    CharacterProfile menuPreviewProfile{};
    bool renderMenuPreview3D = false;

    if (menu.mode == MenuScreenMode::MainMenu) {
        const MainMenuLayout layout = computeMainMenuLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        constexpr f32 kTitleScale = 3.0f;
        const std::string_view title = "VOXEL ENGINE";
        const f32 titleW = measureUiTextWidth(title, kTitleScale);
        pushUiText(uiVerts_, p.x + (p.w - titleW) * 0.5f, p.y + 30.0f, kTitleScale, title, kUiText);

        constexpr f32 kSubScale = 1.40f;
        const std::string sub = menu.activeCharacterLabel.empty()
            ? std::string("3D CUBIC VOXEL WORLD")
            : ("ACTIVE SKIN: " + menu.activeCharacterLabel);
        const f32 subW = measureUiTextWidth(sub, kSubScale);
        pushUiText(uiVerts_, p.x + (p.w - subW) * 0.5f, p.y + 68.0f, kSubScale, sub, kUiTextSub);

        drawButton(layout.singlePlayerBtn, "SINGLE PLAYER");
        drawButton(layout.charactersBtn, "CHARACTERS");
        drawButton(layout.multiPlayerBtn, "MULTI PLAYER");
        drawButton(layout.schematicBtn, "SCHEMATIC");
        drawButton(layout.optionsBtn, "OPTIONS");
        drawButton(layout.exitBtn, "EXIT");
    } else if (menu.mode == MenuScreenMode::Options) {
        drawOptionsMenuPanel(safeW, safeH, menu, false);
    } else if (menu.mode == MenuScreenMode::SinglePlayerWorlds) {
        const SinglePlayerLayout layout = computeSinglePlayerLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        const std::string charBtnLabel = menu.activeCharacterLabel.empty()
            ? std::string("CHARACTER")
            : ("SKIN: " + menu.activeCharacterLabel);
        drawButton(layout.changeCharBtn, charBtnLabel, false, true, 1.25f);

        constexpr f32 kTitleScale = 2.15f;
        const std::string_view title = "SINGLE PLAYER";
        const f32 titleW = measureUiTextWidth(title, kTitleScale);
        pushUiText(uiVerts_, p.x + (p.w - titleW) * 0.5f + 54.0f, p.y + 22.0f, kTitleScale, title, kUiText);

        char countBuf[48]{};
        std::snprintf(countBuf, sizeof(countBuf), "%zu SAVED WORLD%s", menu.worldList.size(), menu.worldList.size() == 1U ? "" : "S");
        const f32 countW = measureUiTextWidth(countBuf, 1.20f);
        pushUiText(uiVerts_, p.x + p.w - 22.0f - countW, p.y + 30.0f, 1.20f, countBuf, kUiTextSub);

        if (menu.worldList.empty()) {
            const UiRect emptyBox{p.x + 22.0f, p.y + 68.0f, p.w - 44.0f, 300.0f};
            pushUiRect(uiVerts_, emptyBox.x, emptyBox.y, emptyBox.w, emptyBox.h, kBtnDef);
            pushUiBorderRect(uiVerts_, emptyBox.x, emptyBox.y, emptyBox.w, emptyBox.h, 1.0f, kUiBorder);
            const std::string_view msg1 = "NO SAVED WORLDS YET";
            const std::string_view msg2 = "CLICK CREATE NEW WORLD BELOW TO START";
            pushUiText(uiVerts_, emptyBox.x + (emptyBox.w - measureUiTextWidth(msg1, 1.85f)) * 0.5f, emptyBox.y + 118.0f, 1.85f, msg1, kUiText);
            pushUiText(uiVerts_, emptyBox.x + (emptyBox.w - measureUiTextWidth(msg2, 1.35f)) * 0.5f, emptyBox.y + 154.0f, 1.35f, msg2, kUiTextSub);
        } else {
            const std::size_t startIdx = static_cast<std::size_t>(std::max(0, menu.worldListScroll));
            for (std::size_t i = 0; i < SinglePlayerLayout::kMaxVisible; ++i) {
                const std::size_t worldIdx = startIdx + i;
                const UiRect& r = layout.rows[i];
                if (worldIdx >= menu.worldList.size()) {
                    pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, glm::vec4{0.05f, 0.05f, 0.06f, 0.40f});
                    pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.08f});
                    continue;
                }
                const WorldListItemUi& wi = menu.worldList[worldIdx];
                const bool selected = (static_cast<i32>(worldIdx) == menu.selectedWorldIndex);
                const bool hovered = r.contains(menu.mouseX, menu.mouseY);
                pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, selected ? kBtnHov : (hovered ? glm::vec4{0.15f, 0.15f, 0.18f, 0.88f} : kBtnDef));
                pushUiBorderRect(
                    uiVerts_,
                    r.x,
                    r.y,
                    r.w,
                    r.h,
                    selected ? 2.0f : 1.0f,
                    selected ? glm::vec4{1.0f, 1.0f, 1.0f, 0.94f} : (hovered ? kBtnBorderHov : kUiBorder));

                pushUiText(uiVerts_, r.x + 14.0f, r.y + 11.0f, 1.80f, wi.name, kUiText);
                pushUiText(uiVerts_, r.x + 14.0f, r.y + 36.0f, 1.25f, wi.subtitle, kUiTextSub);

                const char* badge = gameModeName(wi.mode);
                const f32 bw = measureUiTextWidth(badge, 1.25f) + 14.0f;
                const f32 bh = 22.0f;
                const f32 bx = r.x + r.w - bw - 12.0f;
                const f32 by = r.y + 10.0f;
                pushUiRect(uiVerts_, bx, by, bw, bh, selected ? kUiBg : glm::vec4{0.04f, 0.04f, 0.05f, 0.85f});
                pushUiBorderRect(uiVerts_, bx, by, bw, bh, 1.0f, selected ? kBtnBorderHov : kUiBorder);
                pushUiText(uiVerts_, bx + 7.0f, by + 6.0f, 1.25f, badge, kUiText);
            }
        }

        const bool hasSel = (menu.selectedWorldIndex >= 0 &&
                             static_cast<std::size_t>(menu.selectedWorldIndex) < menu.worldList.size());
        drawButton(layout.playBtn, "PLAY SELECTED", false, hasSel, 1.75f);
        drawButton(layout.createBtn, "CREATE NEW WORLD", false, true, 1.75f);
        drawButton(
            layout.deleteBtn,
            menu.confirmDeleteWorld ? "CONFIRM DELETE?" : "DELETE WORLD",
            menu.confirmDeleteWorld,
            hasSel,
            1.65f);
        drawButton(layout.backBtn, "BACK", false, true, 1.65f);
    } else if (menu.mode == MenuScreenMode::CreateWorld) {
        const CreateWorldLayout layout = computeCreateWorldLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        constexpr f32 kTitleScale = 2.25f;
        const std::string_view title = "CREATE NEW WORLD";
        pushUiText(uiVerts_, p.x + (p.w - measureUiTextWidth(title, kTitleScale)) * 0.5f, p.y + 20.0f, kTitleScale, title, kUiText);

        const bool blinkOn = (std::fmod(menu.timeSec, 1.0f) < 0.55f);
        auto drawTextField = [&](const UiRect& r, std::string_view label, std::string_view value, std::string_view placeholder, bool focused) {
            pushUiText(uiVerts_, r.x, r.y - 20.0f, 1.35f, label, kUiTextSub);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, focused ? glm::vec4{0.14f, 0.14f, 0.17f, 0.90f} : kBtnDef);
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, focused ? 1.8f : 1.0f, focused ? glm::vec4{1.0f, 1.0f, 1.0f, 0.90f} : kUiBorder);
            char buf[96]{};
            if (value.empty()) {
                std::snprintf(buf, sizeof(buf), "%.*s%s", static_cast<int>(std::min<std::size_t>(placeholder.size(), 48U)), placeholder.data(), (focused && blinkOn) ? "-" : "");
                pushUiText(uiVerts_, r.x + 12.0f, r.y + 12.0f, 1.55f, buf, kUiTextSub);
            } else {
                std::snprintf(buf, sizeof(buf), "%.*s%s", static_cast<int>(std::min<std::size_t>(value.size(), 40U)), value.data(), (focused && blinkOn) ? "-" : "");
                pushUiText(uiVerts_, r.x + 12.0f, r.y + 12.0f, 1.55f, buf, kUiText);
            }
        };

        drawTextField(layout.nameBox, "WORLD NAME", menu.createWorldName, "NEW WORLD", menu.createWorldFocusedField == 0);

        pushUiText(uiVerts_, layout.survivalBtn.x, layout.survivalBtn.y - 20.0f, 1.35f, "GAME MODE", kUiTextSub);
        drawButton(layout.survivalBtn, "SURVIVAL", menu.createWorldMode == GameMode::Survival, true, 1.75f);
        drawButton(layout.creativeBtn, "CREATIVE", menu.createWorldMode == GameMode::Creative, true, 1.75f);

        pushUiText(uiVerts_, layout.normalTypeBtn.x, layout.normalTypeBtn.y - 20.0f, 1.35f, "WORLD TYPE", kUiTextSub);
        drawButton(layout.normalTypeBtn, "NORMAL", !menu.createWorldFlat, true, 1.75f);
        drawButton(layout.flatTypeBtn, "FLATLAND", menu.createWorldFlat, true, 1.75f);

        drawTextField(layout.seedBox, "SEED (OPTIONAL)", menu.createWorldSeed, "RANDOM SEED", menu.createWorldFocusedField == 1);

        drawButton(layout.createBtn, "CREATE & PLAY", false, true, 1.75f);
        drawButton(layout.cancelBtn, "CANCEL", false, true, 1.75f);
    } else if (menu.mode == MenuScreenMode::MultiPlayer) {
        const MultiPlayerLayout layout = computeMultiPlayerLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        const std::string_view title = "MULTI PLAYER";
        pushUiText(uiVerts_, p.x + (p.w - measureUiTextWidth(title, 2.35f)) * 0.5f, p.y + 30.0f, 2.35f, title, kUiText);

        const std::string_view soon = "COMING SOON";
        pushUiText(uiVerts_, p.x + (p.w - measureUiTextWidth(soon, 2.0f)) * 0.5f, p.y + 96.0f, 2.0f, soon, kUiText);

        const std::string_view sub = "MULTIPLAYER NETWORKING IS IN DEVELOPMENT";
        pushUiText(uiVerts_, p.x + (p.w - measureUiTextWidth(sub, 1.25f)) * 0.5f, p.y + 132.0f, 1.25f, sub, kUiTextSub);

        drawButton(layout.backBtn, "BACK", false, true, 1.85f);
    } else if (menu.mode == MenuScreenMode::LoadingWorld) {
        const f32 cx = static_cast<f32>(safeW) * 0.5f;
        const f32 cy = static_cast<f32>(safeH) * 0.5f;
        constexpr f32 kPanelW = 580.0f;
        constexpr f32 kPanelH = 316.0f;
        const f32 px = cx - kPanelW * 0.5f;
        const f32 py = cy - kPanelH * 0.5f;

        pushUiRect(uiVerts_, px, py, kPanelW, kPanelH, kUiBg);
        pushUiBorderRect(uiVerts_, px, py, kPanelW, kPanelH, 1.0f, kUiBorder);

        constexpr f32 kTitleScale = 2.35f;
        const std::string_view title = menu.loadingTitle.empty() ? "GENERATING WORLD" : menu.loadingTitle;
        const f32 titleW = measureUiTextWidth(title, kTitleScale);
        pushUiText(uiVerts_, px + (kPanelW - titleW) * 0.5f, py + 20.0f, kTitleScale, title, kUiText);

        if (!menu.loadingSubtitle.empty()) {
            const f32 subW = measureUiTextWidth(menu.loadingSubtitle, 1.25f);
            pushUiText(uiVerts_, px + (kPanelW - subW) * 0.5f, py + 48.0f, 1.25f, menu.loadingSubtitle, kUiTextSub);
        }

        // Progress bar track & crisp white fill
        constexpr f32 kBarW = 524.0f;
        constexpr f32 kBarH = 16.0f;
        const f32 bx = cx - kBarW * 0.5f;
        const f32 by = py + 72.0f;
        const f32 prog = std::clamp(menu.loadingProgress, 0.0f, 1.0f);
        pushUiRect(uiVerts_, bx, by, kBarW, kBarH, kBtnDef);
        if (prog > 0.005f) {
            pushUiRect(uiVerts_, bx + 2.0f, by + 2.0f, (kBarW - 4.0f) * prog, kBarH - 4.0f, kUiText);
        }
        pushUiBorderRect(uiVerts_, bx, by, kBarW, kBarH, 1.0f, kUiBorder);

        // Live current stage + percentage
        constexpr f32 kStageScale = 1.50f;
        const std::string_view stageStr = menu.loadingStage.empty() ? "LOADING..." : menu.loadingStage;
        pushUiText(uiVerts_, bx, by + 26.0f, kStageScale, stageStr, kUiText);

        char pctBuf[32]{};
        std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::lround(prog * 100.0f)));
        const f32 pctW = measureUiTextWidth(pctBuf, kStageScale);
        pushUiText(uiVerts_, bx + kBarW - pctW, by + 26.0f, kStageScale, pctBuf, kUiText);

        // Live detail sub-line (exact current operation / restored counts / spawn biome)
        if (!menu.loadingDetail.empty()) {
            pushUiText(uiVerts_, bx, by + 48.0f, 1.22f, menu.loadingDetail, kUiTextSub);
        }

        // 4-Phase Live Step Checklist Box
        const f32 listY = by + 72.0f;
        const f32 listH = 98.0f;
        pushUiRect(uiVerts_, bx, listY, kBarW, listH, glm::vec4{0.05f, 0.05f, 0.06f, 0.72f});
        pushUiBorderRect(uiVerts_, bx, listY, kBarW, listH, 1.0f, kUiBorder);

        constexpr std::array<const char*, 4> kPhaseLabels{{
            "TERRAIN NOISE, BIOMES & RIVER HYDROLOGY",
            "WORLD DATA, SAVED EDITS & SPAWN LOCATION",
            "3D CUBIC CHUNKS, SURFACE COLUMNS & WATER",
            "TREES, VEGETATION & GROUND FORAGING PROPS",
        }};
        for (i32 si = 0; si < 4; ++si) {
            const bool done = (si < menu.loadingStepIndex);
            const bool active = (si == menu.loadingStepIndex);
            const char* tag = done ? "[OK]" : (active ? "[..]" : "[  ]");
            const glm::vec4 col = done
                ? glm::vec4{0.84f, 0.90f, 0.84f, 0.92f}
                : (active ? kUiText : glm::vec4{0.48f, 0.48f, 0.52f, 0.72f});
            char line[96]{};
            std::snprintf(line, sizeof(line), "%s  %s", tag, kPhaseLabels[static_cast<std::size_t>(si)]);
            pushUiText(uiVerts_, bx + 12.0f, listY + 12.0f + static_cast<f32>(si) * 21.0f, 1.25f, line, col);
        }

        // Live Telemetry Counters Footer Bar
        const f32 footY = listY + listH + 14.0f;
        char statsBuf[160]{};
        std::snprintf(
            statsBuf,
            sizeof(statsBuf),
            "CHUNKS %u/%u   COLS %u   WATER %u   TREES %u   PROPS %u   %.1FS",
            menu.loadedChunks,
            menu.targetChunks,
            menu.loadedColumns,
            menu.loadedWaterColumns,
            menu.loadedTrees,
            menu.loadedGroundProps,
            menu.loadingElapsedSec);
        const f32 sw = measureUiTextWidth(statsBuf, 1.22f);
        pushUiText(uiVerts_, px + (kPanelW - sw) * 0.5f, footY, 1.22f, statsBuf, kUiTextSub);
    } else if (menu.mode == MenuScreenMode::CharacterSelect) {
        const CharacterSelectLayout layout = computeCharacterSelectLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        const std::string_view title = menu.characterSelectForPlay ? "SELECT CHARACTER" : "CHARACTERS (SKINS)";
        pushUiText(uiVerts_, p.x + 22.0f, p.y + 18.0f, 2.2f, title, kUiText);
        const std::string_view sub = "SHARED ACROSS ALL WORLDS";
        pushUiText(uiVerts_, p.x + p.w - 22.0f - measureUiTextWidth(sub, 1.25f), p.y + 26.0f, 1.25f, sub, kUiTextSub);

        // Left 3D Turntable Stage
        pushUiRect(uiVerts_, layout.previewBox.x, layout.previewBox.y, layout.previewBox.w, layout.previewBox.h, glm::vec4{0.04f, 0.04f, 0.05f, 0.92f});
        pushUiBorderRect(uiVerts_, layout.previewBox.x, layout.previewBox.y, layout.previewBox.w, layout.previewBox.h, 1.0f, kUiBorder);
        drawButton(layout.rotateLeftBtn, "< ROTATE", false, true, 1.4f);
        drawButton(layout.rotateRightBtn, "ROTATE >", false, true, 1.4f);

        const bool hasSel = (menu.selectedCharacterIndex >= 0 &&
                             static_cast<std::size_t>(menu.selectedCharacterIndex) < menu.characterList.size());
        if (hasSel) {
            menuPreviewProfile = menu.characterList[static_cast<std::size_t>(menu.selectedCharacterIndex)];
            menuPreviewBox = layout.previewBox;
            renderMenuPreview3D = true;

            const std::string badge = menuPreviewProfile.name + "  [" + bodyTypeName(menuPreviewProfile.bodyType) + "]";
            pushUiText(
                uiVerts_,
                layout.previewBox.x + (layout.previewBox.w - measureUiTextWidth(badge, 1.35f)) * 0.5f,
                layout.previewBox.y + layout.previewBox.h - 24.0f,
                1.35f,
                badge,
                kUiText);
        }

        // Right Character Roster List
        const std::size_t startIdx = static_cast<std::size_t>(std::max(0, menu.characterListScroll));
        for (std::size_t i = 0U; i < CharacterSelectLayout::kMaxVisible; ++i) {
            const std::size_t idx = startIdx + i;
            const UiRect& r = layout.rows[i];
            if (idx >= menu.characterList.size()) {
                pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, glm::vec4{0.05f, 0.05f, 0.06f, 0.40f});
                pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.08f});
                continue;
            }
            const CharacterProfile& cp = menu.characterList[idx];
            const bool selected = (static_cast<i32>(idx) == menu.selectedCharacterIndex);
            const bool hovered = r.contains(menu.mouseX, menu.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, selected ? glm::vec4{0.22f, 0.22f, 0.26f, 0.92f} : (hovered ? kBtnHov : kBtnDef));
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, selected ? 1.8f : 1.0f, selected ? glm::vec4{1.0f, 1.0f, 1.0f, 0.92f} : (hovered ? kBtnBorderHov : kUiBorder));
            pushUiText(uiVerts_, r.x + 14.0f, r.y + 11.0f, 1.85f, cp.name, kUiText);
            char detail[96]{};
            std::snprintf(
                detail,
                sizeof(detail),
                "%s   |   HAIR: %s   |   TOP: %s",
                bodyTypeName(cp.bodyType),
                hairStyleName(cp.hairStyleIdx),
                topStyleName(cp.topStyleIdx));
            pushUiText(uiVerts_, r.x + 14.0f, r.y + 36.0f, 1.15f, detail, kUiTextSub);
        }

        drawButton(layout.continueBtn, menu.characterSelectForPlay ? "CONTINUE TO WORLDS" : "USE CHARACTER", hasSel, hasSel, 1.55f);
        drawButton(layout.createBtn, "CREATE NEW", false, true, 1.60f);
        drawButton(layout.editBtn, "EDIT", false, hasSel, 1.50f);
        const bool canDelete = hasSel && menu.characterList.size() > 1U;
        drawButton(layout.deleteBtn, menu.confirmDeleteCharacter ? "CONFIRM?" : "DELETE", menu.confirmDeleteCharacter, canDelete, 1.45f);
        drawButton(layout.backBtn, "BACK", false, true, 1.50f);
    } else if (menu.mode == MenuScreenMode::CharacterCreator) {
        const CharacterCreatorLayout layout = computeCharacterCreatorLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        const CharacterProfile& ep = menu.editingCharacter;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        pushUiText(uiVerts_, p.x + 20.0f, p.y + 16.0f, 2.15f, "CHARACTER CREATOR", kUiText);
        const std::string_view hint = "DRAG PREVIEW TO ROTATE 360";
        pushUiText(uiVerts_, p.x + p.w - 20.0f - measureUiTextWidth(hint, 1.20f), p.y + 24.0f, 1.20f, hint, kUiTextSub);

        // Left Stage: Live 3D Turntable + Name + Male/Female + Randomize
        pushUiRect(uiVerts_, layout.previewBox.x, layout.previewBox.y, layout.previewBox.w, layout.previewBox.h, glm::vec4{0.04f, 0.04f, 0.05f, 0.92f});
        pushUiBorderRect(uiVerts_, layout.previewBox.x, layout.previewBox.y, layout.previewBox.w, layout.previewBox.h, 1.0f, kUiBorder);
        menuPreviewProfile = ep;
        menuPreviewBox = layout.previewBox;
        renderMenuPreview3D = true;

        drawButton(layout.rotateLeftBtn, "< SPIN", false, true, 1.30f);
        drawButton(layout.rotateRightBtn, "SPIN >", false, true, 1.30f);

        pushUiText(uiVerts_, layout.nameBox.x, layout.nameBox.y - 14.0f, 1.15f, "CHARACTER NAME", kUiTextSub);
        const bool nameAct = menu.creatorNameFocused;
        pushUiRect(uiVerts_, layout.nameBox.x, layout.nameBox.y, layout.nameBox.w, layout.nameBox.h, kBtnDef);
        pushUiBorderRect(uiVerts_, layout.nameBox.x, layout.nameBox.y, layout.nameBox.w, layout.nameBox.h, nameAct ? 1.8f : 1.0f, nameAct ? glm::vec4{1.0f, 1.0f, 1.0f, 0.92f} : kUiBorder);
        const std::string nameDisp = ep.name + (nameAct && (std::fmod(menu.timeSec, 1.0f) < 0.55f) ? "_" : "");
        pushUiText(uiVerts_, layout.nameBox.x + 10.0f, layout.nameBox.y + 9.0f, 1.65f, nameDisp, kUiText);

        drawButton(layout.maleBtn, "MALE", ep.bodyType == BodyType::Male, true, 1.50f);
        drawButton(layout.femaleBtn, "FEMALE", ep.bodyType == BodyType::Female, true, 1.50f);
        drawButton(layout.randomizeBtn, "RANDOMIZE", false, true, 1.55f);

        // Right Customizer Rows (2D Skin/Clothing Layers + 3D Hair)
        auto drawSwatches = [&](const auto& rects, u8 activeIdx, auto colorFn) {
            for (std::size_t i = 0; i < rects.size(); ++i) {
                const UiRect& sr = rects[i];
                const glm::vec3 c = colorFn(static_cast<u8>(i));
                const bool sel = (static_cast<u8>(i) == activeIdx);
                const bool hov = sr.contains(menu.mouseX, menu.mouseY);
                pushUiRect(uiVerts_, sr.x, sr.y, sr.w, sr.h, glm::vec4{c, 1.0f});
                pushUiBorderRect(
                    uiVerts_, sr.x, sr.y, sr.w, sr.h,
                    sel ? 2.2f : 1.0f,
                    sel ? glm::vec4{1.0f, 1.0f, 1.0f, 1.0f} : (hov ? kBtnBorderHov : glm::vec4{1.0f, 1.0f, 1.0f, 0.30f}));
            }
        };

        auto drawStyleSelector = [&](f32 labelY, const char* label, const UiRect& prevB, const UiRect& nextB, const char* valText) {
            pushUiText(uiVerts_, prevB.x, labelY, 1.25f, label, kUiTextSub);
            drawButton(prevB, "<", false, true, 1.5f);
            drawButton(nextB, ">", false, true, 1.5f);
            const UiRect mid{prevB.x + prevB.w + 4.0f, prevB.y, (nextB.x - (prevB.x + prevB.w)) - 8.0f, prevB.h};
            pushUiRect(uiVerts_, mid.x, mid.y, mid.w, mid.h, glm::vec4{0.05f, 0.05f, 0.06f, 0.85f});
            pushUiBorderRect(uiVerts_, mid.x, mid.y, mid.w, mid.h, 1.0f, kUiBorder);
            const f32 tw = measureUiTextWidth(valText, 1.32f);
            pushUiText(uiVerts_, mid.x + (mid.w - tw) * 0.5f, mid.y + 9.0f, 1.32f, valText, kUiText);
        };

        // Row 0: Skin Tone
        pushUiText(uiVerts_, layout.skinSwatches[0].x, layout.skinSwatches[0].y - 18.0f, 1.25f, "SKIN TONE (2D BASE LAYER)", kUiTextSub);
        drawSwatches(layout.skinSwatches, ep.skinToneIdx, skinToneColor);

        // Row 1: Eyes
        drawStyleSelector(layout.eyePrevBtn.y - 16.0f, "FACE & EYES (2D LAYER)", layout.eyePrevBtn, layout.eyeNextBtn, eyeStyleName(ep.eyeStyleIdx));
        drawSwatches(layout.eyeSwatches, ep.eyeColorIdx, eyeColorRgb);

        // Row 2: 3D Hair
        drawStyleSelector(layout.hairPrevBtn.y - 16.0f, "HAIRSTYLE (3D MODEL)", layout.hairPrevBtn, layout.hairNextBtn, hairStyleName(ep.hairStyleIdx));
        drawSwatches(layout.hairSwatches, ep.hairColorIdx, hairColorRgb);

        // Row 3: 2D Top
        drawStyleSelector(layout.topPrevBtn.y - 16.0f, "SHIRT / TOP (2D LAYER)", layout.topPrevBtn, layout.topNextBtn, topStyleName(ep.topStyleIdx));
        drawSwatches(layout.topSwatches, ep.topColorIdx, clothColorRgb);

        // Row 4: 2D Bottom
        drawStyleSelector(layout.bottomPrevBtn.y - 16.0f, "PANTS / BOTTOM (2D LAYER)", layout.bottomPrevBtn, layout.bottomNextBtn, bottomStyleName(ep.bottomStyleIdx));
        drawSwatches(layout.bottomSwatches, ep.bottomColorIdx, clothColorRgb);

        // Row 5: 2D Footwear
        drawStyleSelector(layout.bootsPrevBtn.y - 16.0f, "FOOTWEAR (2D LAYER)", layout.bootsPrevBtn, layout.bootsNextBtn, bootsStyleName(ep.bootsStyleIdx));
        drawSwatches(layout.bootsSwatches, ep.bootsColorIdx, clothColorRgb);

        // Row 6: 2D Accessories
        drawStyleSelector(layout.accPrevBtn.y - 16.0f, "ACCESSORIES (2D OVERLAY)", layout.accPrevBtn, layout.accNextBtn, accessoryStyleName(ep.accessoryIdx));

        drawButton(layout.saveBtn, "SAVE CHARACTER", true, true, 1.70f);
        drawButton(layout.cancelBtn, "CANCEL", false, true, 1.70f);
    }

    flushUiVerts(safeW, safeH);

    // Draw Live 3D Turntable Character Preview on top of the preview stage panel!
    if (renderMenuPreview3D && menuPreviewBox.has_value()) {
        renderUiPlayerPreview(
            safeW,
            safeH,
            *menuPreviewBox,
            menu.mouseX,
            menu.mouseY,
            menu.timeSec,
            HotbarItem{},
            {},
            menuPreviewProfile.bodyType,
            menuPreviewProfile.hairStyleIdx,
            hairColorRgb(menuPreviewProfile.hairColorIdx),
            menu.previewYawDeg);
    }
}

void Renderer::renderHud(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraFwd,
    const glm::mat4& viewProj,
    const SkyFrameState& sky,
    const PerfStats& perfStats,
    const WaterForceSample& hudWaterSample,
    const WindSample& hudWind,
    const ThermoSample& hudThermo,
    const HotbarState& hotbar,
    BiomeId hudBiome,
    const std::optional<BlockHit>& targetedBlock,
    const std::optional<SoilData>& targetedSoil,
    const PlayerRenderState& playerState,
    const MenuUiState& pauseOverlay,
    std::span<const SkeletonRenderInstance> skeletons,
    std::span<const FloatingCombatTextRender> floatingCombatTexts,
    int framebufferWidth,
    int framebufferHeight) {
    // Unified monochrome UI theme (translucent black + subtle white border + crisp white text)
    constexpr glm::vec4 kUiBg{0.02f, 0.02f, 0.03f, 0.78f};
    constexpr glm::vec4 kUiBorder{1.0f, 1.0f, 1.0f, 0.24f};
    constexpr glm::vec4 kUiText{1.0f, 1.0f, 1.0f, 0.96f};
    constexpr glm::vec4 kUiTextSub{0.76f, 0.76f, 0.78f, 0.88f};
    activePaintIconTipColor_ = playerState.paintBrushTipColor;

    char xyzLine[96]{};
    std::snprintf(
        xyzLine,
        sizeof(xyzLine),
        "X: %.1f  Y: %.1f  Z: %.1f",
        cameraPos.x,
        cameraPos.y,
        cameraPos.z);

    const ChunkCoord cc = worldToChunkCoord(cameraPos.x, cameraPos.y, cameraPos.z);
    char chunkLine[64]{};
    std::snprintf(chunkLine, sizeof(chunkLine), "CHUNK %d, %d, %d", cc.x, cc.y, cc.z);

    char biomeLine[64]{};
    std::snprintf(biomeLine, sizeof(biomeLine), "BIOME: %s", biomeName(hudBiome));

    // Convert sky timeOfDay01 [0..1] (0=06:00 sunrise, 0.25=12:00 noon, 0.5=18:00 sunset, 0.75=00:00 midnight)
    const i32 totalMins = static_cast<i32>(std::fmod(sky.timeOfDay01 * 1440.0f + 360.0f, 1440.0f));
    const i32 hh = totalMins / 60;
    const i32 mm = totalMins % 60;
    const char* phaseStr = (sky.nightVisibility > 0.35f) ? "NIGHT" : ((sky.sunDir.y < 0.14f) ? "DUSK" : "DAY");
    char timeLine[96]{};
    std::snprintf(
        timeLine,
        sizeof(timeLine),
        "TIME %02d:%02d %s  |  %s D%d/%d",
        hh,
        mm,
        phaseStr,
        seasonName(sky.season.season),
        sky.season.dayInSeason,
        sky.season.daysPerSeason);

    char windLine[96]{};
    const int shelterPct = static_cast<int>(std::lround(std::clamp(hudWind.shelterFactor, 0.0f, 1.0f) * 100.0f));
    if (shelterPct >= 10) {
        std::snprintf(
            windLine,
            sizeof(windLine),
            "WIND FROM %s  %.1f M/S  (SHELTER %d%%)",
            hudWind.compassFrom,
            hudWind.localSpeedMs,
            shelterPct);
    } else {
        std::snprintf(
            windLine,
            sizeof(windLine),
            "WIND FROM %s  %.1f M/S  (%s)",
            hudWind.compassFrom,
            hudWind.localSpeedMs,
            hudWind.exposureLabel);
    }

    char tempLine[96]{};
    if (std::abs(hudThermo.feelsLikeC - hudThermo.airTempC) >= 0.6f) {
        std::snprintf(
            tempLine,
            sizeof(tempLine),
            "TEMP %.1f C  FEELS %.1f C  (%s)",
            hudThermo.airTempC,
            hudThermo.feelsLikeC,
            hudThermo.comfortLabel);
    } else {
        std::snprintf(
            tempLine,
            sizeof(tempLine),
            "TEMP %.1f C  (%s)",
            hudThermo.airTempC,
            hudThermo.comfortLabel);
    }

    char waterLine[96]{};
    const bool isSubmerged = (sky.underwaterParams.x > 0.01f);
    const bool showWaterLine = isSubmerged || hudWaterSample.hasWater;
    if (pauseOverlay.damageFlashAlpha > 0.005f) {
        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            glm::vec4{0.62f, 0.06f, 0.06f, std::clamp(pauseOverlay.damageFlashAlpha, 0.0f, 0.42f)});
    }
    if (isSubmerged) {
        const char* zone = (sky.underwaterParams.x >= 200.0f) ? "ABYSS"
            : ((sky.underwaterParams.x >= 45.0f) ? "TWILIGHT" : "UNDERWATER");
        std::snprintf(waterLine, sizeof(waterLine), "DEPTH %.1f M  (%s)", sky.underwaterParams.x, zone);
    } else if (hudWaterSample.hasWater) {
        const f32 spd = glm::length(hudWaterSample.flowVelocity);
        std::snprintf(
            waterLine,
            sizeof(waterLine),
            "FLOW %.1f M/S  Q %.1f  PWR %.0f KW",
            spd,
            hudWaterSample.dischargeQ,
            hudWaterSample.hydraulicPowerKw);
    }

    constexpr f32 kScaleMain = 2.0f;
    constexpr f32 kScaleSub = 1.5f;
    constexpr f32 kPadX = 12.0f;
    constexpr f32 kPadY = 9.0f;
    constexpr f32 kMargin = 14.0f;
    constexpr f32 kWindArrowSlot = 24.0f;

    const f32 wMain = measureUiTextWidth(xyzLine, kScaleMain);
    const f32 wSub = measureUiTextWidth(chunkLine, kScaleSub);
    const f32 wBiome = measureUiTextWidth(biomeLine, kScaleSub);
    const f32 wTime = measureUiTextWidth(timeLine, kScaleSub);
    const f32 wWind = kWindArrowSlot + measureUiTextWidth(windLine, kScaleSub);
    const f32 wTemp = measureUiTextWidth(tempLine, kScaleSub);
    const f32 wWater = showWaterLine ? measureUiTextWidth(waterLine, kScaleSub) : 0.0f;
    const f32 boxW = std::max({wMain, wSub, wBiome, wTime, wWind, wTemp, wWater}) + kPadX * 2.0f;
    const f32 subStep = 7.0f * kScaleSub + 6.0f;
    const f32 boxH = 7.0f * kScaleMain + 8.0f + subStep * 5.0f +
                     (showWaterLine ? subStep : 0.0f) + kPadY * 2.0f - 6.0f;
    const f32 boxX = static_cast<f32>(framebufferWidth) - boxW - kMargin;
    const f32 boxY = kMargin;

    uiVerts_.clear();
    uiToolIcons_.clear();
    if (pauseOverlay.damageFlashAlpha > 0.005f) {
        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            glm::vec4{0.62f, 0.06f, 0.06f, std::clamp(pauseOverlay.damageFlashAlpha, 0.0f, 0.42f)});
    }
    if (isSubmerged) {
        // Subtle fullscreen underwater color-grade veil (deepens smoothly in abyssal trenches!)
        const f32 depthAlpha = 0.14f + std::clamp(sky.underwaterParams.x / 180.0f, 0.0f, 1.0f) * 0.14f;
        const glm::vec4 uwVeil{
            sky.underwaterParams.y * 0.75f,
            sky.underwaterParams.z * 0.85f,
            sky.underwaterParams.w * 0.95f,
            depthAlpha,
        };
        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            uwVeil);
    }
    pushUiRect(uiVerts_, boxX, boxY, boxW, boxH, kUiBg);
    pushUiBorderRect(uiVerts_, boxX, boxY, boxW, boxH, 1.0f, kUiBorder);
    pushUiText(uiVerts_, boxX + kPadX, boxY + kPadY, kScaleMain, xyzLine, kUiText);
    const f32 yChunk = boxY + kPadY + 7.0f * kScaleMain + 8.0f;
    pushUiText(uiVerts_, boxX + kPadX, yChunk, kScaleSub, chunkLine, kUiTextSub);
    const f32 yBiome = yChunk + subStep;
    pushUiText(uiVerts_, boxX + kPadX, yBiome, kScaleSub, biomeLine, kUiText);
    const f32 yTime = yBiome + subStep;
    pushUiText(uiVerts_, boxX + kPadX, yTime, kScaleSub, timeLine, kUiTextSub);
    const f32 yWind = yTime + subStep;
    {
        // Rotate wind flow arrow relative to camera horizontal heading so arrow points in screen-space flow direction
        glm::vec2 fwdXZ{cameraFwd.x, cameraFwd.z};
        const f32 fwdLen = glm::length(fwdXZ);
        fwdXZ = (fwdLen > 1e-4f) ? (fwdXZ / fwdLen) : glm::vec2{0.0f, -1.0f};
        const glm::vec2 rightXZ{-fwdXZ.y, fwdXZ.x};
        const glm::vec2 arrowScreenDir{
            glm::dot(hudWind.globalFlowDirXZ, rightXZ),
            -glm::dot(hudWind.globalFlowDirXZ, fwdXZ),
        };
        const glm::vec2 arrowCenter{boxX + kPadX + 8.0f, yWind + 3.5f * kScaleSub};
        pushUiWindArrow(uiVerts_, arrowCenter, 6.5f, arrowScreenDir, kUiText, kUiBorder);
        pushUiText(uiVerts_, boxX + kPadX + kWindArrowSlot, yWind, kScaleSub, windLine, kUiText);
    }
    const f32 yTemp = yWind + subStep;
    pushUiText(uiVerts_, boxX + kPadX, yTemp, kScaleSub, tempLine, kUiText);
    if (showWaterLine) {
        pushUiText(uiVerts_, boxX + kPadX, yTemp + subStep, kScaleSub, waterLine, kUiTextSub);
    }

    // Top-left monochrome performance telemetry panel (FPS, CPU, GPU, RAM, VRAM)
    {
        char fpsLine[64]{};
        std::snprintf(fpsLine, sizeof(fpsLine), "FPS %.0f  (%.1f MS)", perfStats.fps, perfStats.frameMs);
        char cpuLine[64]{};
        std::snprintf(cpuLine, sizeof(cpuLine), "CPU %.1f%%", perfStats.cpuUsagePercent);
        char gpuLine[64]{};
        std::snprintf(gpuLine, sizeof(gpuLine), "GPU %.1f%%  (%.1f MS)", perfStats.gpuUsagePercent, perfStats.gpuTimeMs);
        char memLine[64]{};
        std::snprintf(memLine, sizeof(memLine), "MEM %.0f MB", perfStats.memoryMb);
        char vramLine[64]{};
        if (perfStats.vramBudgetMb > 1.0f) {
            std::snprintf(vramLine, sizeof(vramLine), "VRAM %.0f / %.0f MB", perfStats.vramUsedMb, perfStats.vramBudgetMb);
        } else {
            std::snprintf(vramLine, sizeof(vramLine), "VRAM %.0f MB", perfStats.vramUsedMb);
        }

        const f32 wFps = measureUiTextWidth(fpsLine, kScaleSub);
        const f32 wCpu = measureUiTextWidth(cpuLine, kScaleSub);
        const f32 wGpu = measureUiTextWidth(gpuLine, kScaleSub);
        const f32 wMem = measureUiTextWidth(memLine, kScaleSub);
        const f32 wVram = measureUiTextWidth(vramLine, kScaleSub);
        const f32 perfW = std::max({wFps, wCpu, wGpu, wMem, wVram}) + kPadX * 2.0f;
        const f32 perfH = subStep * 5.0f + kPadY * 2.0f - 6.0f;
        const f32 perfX = kMargin;
        const f32 perfY = kMargin;

        pushUiRect(uiVerts_, perfX, perfY, perfW, perfH, kUiBg);
        pushUiBorderRect(uiVerts_, perfX, perfY, perfW, perfH, 1.0f, kUiBorder);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY, kScaleSub, fpsLine, kUiText);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep, kScaleSub, cpuLine, kUiTextSub);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep * 2.0f, kScaleSub, gpuLine, kUiTextSub);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep * 3.0f, kScaleSub, memLine, kUiTextSub);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep * 4.0f, kScaleSub, vramLine, kUiTextSub);
    }

    // Center crosshair (+) so the player can aim precisely at any block or slab
    const f32 cx = static_cast<f32>(framebufferWidth) * 0.5f;
    const f32 cy = static_cast<f32>(framebufferHeight) * 0.5f;

    // 3D-Projected Skeleton World HP Bars & Floating Damage Numbers (drawn cleanly behind crosshair!)
    if (pauseOverlay.mode == MenuScreenMode::None) {
        auto projectWorldToScreen = [&](const glm::vec3& wp, f32& outX, f32& outY) noexcept -> bool {
            const glm::vec4 clip = viewProj * glm::vec4{wp, 1.0f};
            if (clip.w <= 0.12f) {
                return false;
            }
            const glm::vec3 ndc = glm::vec3{clip} / clip.w;
            if (ndc.x < -1.15f || ndc.x > 1.15f || ndc.y < -1.15f || ndc.y > 1.15f || ndc.z < -1.0f || ndc.z > 1.0f) {
                return false;
            }
            outX = (ndc.x * 0.5f + 0.5f) * static_cast<f32>(framebufferWidth);
            outY = (1.0f - (ndc.y * 0.5f + 0.5f)) * static_cast<f32>(framebufferHeight);
            return true;
        };

        // 1) Compact monochrome HP bar floating above each nearby Skeleton Warrior
        for (const SkeletonRenderInstance& sk : skeletons) {
            const f32 dist = glm::length(sk.worldPos - cameraPos);
            if (dist > 22.0f) {
                continue;
            }
            f32 sx = 0.0f;
            f32 sy = 0.0f;
            if (!projectWorldToScreen(sk.worldPos + glm::vec3{0.0f, 2.26f, 0.0f}, sx, sy)) {
                continue;
            }
            const f32 distScale = std::clamp(1.15f - (dist - 4.0f) * 0.03f, 0.72f, 1.08f);
            const f32 barW = 92.0f * distScale;
            const f32 barH = 8.0f * distScale;
            const f32 bx = sx - barW * 0.5f;
            const f32 by = sy;
            const f32 hpF = std::clamp(sk.hpFrac, 0.0f, 1.0f);

            // HP label (e.g. "215 / 260") centered cleanly above the bar
            char hpLbl[48]{};
            std::snprintf(hpLbl, sizeof(hpLbl), "%.0f / %.0f", std::ceil(std::max(0.0f, sk.hp)), std::max(1.0f, sk.maxHp));
            const f32 lblScale = 1.45f * distScale;
            const f32 lblW = measureUiTextWidth(hpLbl, lblScale);
            const f32 lblX = sx - lblW * 0.5f;
            const f32 lblY = by - 7.0f * lblScale - 5.0f;
            pushUiText(uiVerts_, lblX + 1.5f, lblY + 1.5f, lblScale, hpLbl, glm::vec4{0.02f, 0.02f, 0.03f, 0.88f});
            pushUiText(uiVerts_, lblX, lblY, lblScale, hpLbl, kUiText);

            // Monochrome bar frame + crisp fill (shifts from bright ivory to crimson when wounded/flashing)
            pushUiRect(uiVerts_, bx - 2.0f, by - 2.0f, barW + 4.0f, barH + 4.0f, kUiBg);
            pushUiBorderRect(uiVerts_, bx - 2.0f, by - 2.0f, barW + 4.0f, barH + 4.0f, 1.0f, kUiBorder);
            const glm::vec4 hpFillCol = (sk.hitFlash01 > 0.1f)
                ? glm::vec4{1.0f, 0.92f, 0.65f, 0.98f}
                : glm::mix(glm::vec4{0.92f, 0.24f, 0.20f, 0.94f}, glm::vec4{0.92f, 0.92f, 0.94f, 0.94f}, hpF);
            if (hpF > 0.001f) {
                pushUiRect(uiVerts_, bx, by, barW * hpF, barH, hpFillCol);
            }
        }

        // 2) Floating 3D Damage & Combat Result Popups ("-24", "-45!", "-18 BREAK!", "PARRY!")
        for (const FloatingCombatTextRender& ft : floatingCombatTexts) {
            if (ft.text.empty() || ft.color.a <= 0.01f) {
                continue;
            }
            f32 sx = 0.0f;
            f32 sy = 0.0f;
            if (!projectWorldToScreen(ft.worldPos, sx, sy)) {
                continue;
            }
            const f32 tw = measureUiTextWidth(ft.text, ft.scale);
            const f32 th = 7.0f * ft.scale;
            const f32 tx = sx - tw * 0.5f;
            const f32 ty = sy - th * 0.5f;
            const glm::vec4 shadowCol{0.02f, 0.02f, 0.03f, 0.90f * ft.color.a};
            pushUiText(uiVerts_, tx + 2.0f, ty + 2.0f, ft.scale, ft.text, shadowCol);
            pushUiText(uiVerts_, tx - 1.0f, ty + 1.0f, ft.scale, ft.text, shadowCol);
            pushUiText(uiVerts_, tx, ty, ft.scale, ft.text, ft.color);
        }
    }
    constexpr f32 kCrossArm = 7.0f;
    constexpr f32 kCrossThick = 2.0f;
    pushUiRect(uiVerts_, cx - kCrossArm - 1.0f, cy - kCrossThick * 0.5f - 1.0f, kCrossArm * 2.0f + 2.0f, kCrossThick + 2.0f, kUiBg);
    pushUiRect(uiVerts_, cx - kCrossThick * 0.5f - 1.0f, cy - kCrossArm - 1.0f, kCrossThick + 2.0f, kCrossArm * 2.0f + 2.0f, kUiBg);
    pushUiRect(uiVerts_, cx - kCrossArm, cy - kCrossThick * 0.5f, kCrossArm * 2.0f, kCrossThick, kUiText);
    pushUiRect(uiVerts_, cx - kCrossThick * 0.5f, cy - kCrossArm, kCrossThick, kCrossArm * 2.0f, kUiText);

    // Parry Timing Telegraph & Active Parry Window Visual Cues around Crosshair!
    if (pauseOverlay.mode == MenuScreenMode::None) {
        // 1) Incoming Attack Telegraph Diamond: converges inward toward crosshair and flashes bright at Parry Sweet-Spot!
        if (playerState.incomingTelegraph01 > 0.08f) {
            const f32 t = std::clamp(playerState.incomingTelegraph01, 0.0f, 1.0f);
            const bool sweetSpot = (t >= 0.52f);
            const f32 r = 46.0f - 28.0f * t; // Shrinks from 46px -> 18px right at strike release!
            const glm::vec4 col = playerState.incomingIsHeavy
                ? (sweetSpot ? glm::vec4{1.0f, 0.28f, 0.16f, 0.98f} : glm::vec4{1.0f, 0.56f, 0.24f, 0.72f})
                : (sweetSpot ? glm::vec4{1.0f, 0.92f, 0.36f, 0.98f} : glm::vec4{1.0f, 0.96f, 0.78f, 0.68f});
            const f32 thick = sweetSpot ? 3.0f : 2.0f;
            const glm::vec2 pTop{cx, cy - r};
            const glm::vec2 pRight{cx + r, cy};
            const glm::vec2 pBot{cx, cy + r};
            const glm::vec2 pLeft{cx - r, cy};
            pushUiThickSegment(uiVerts_, pTop, pRight, thick, col);
            pushUiThickSegment(uiVerts_, pRight, pBot, thick, col);
            pushUiThickSegment(uiVerts_, pBot, pLeft, thick, col);
            pushUiThickSegment(uiVerts_, pLeft, pTop, thick, col);

            if (sweetSpot) {
                // Bright 4-ray starburst glint + crisp timing callout right above crosshair
                const f32 gl = 12.0f + 16.0f * ((t - 0.52f) / 0.48f);
                const glm::vec4 starCol{1.0f, 0.98f, 0.86f, 0.96f};
                pushUiThickSegment(uiVerts_, {cx - r - gl, cy}, {cx - r + 4.0f, cy}, 2.2f, starCol);
                pushUiThickSegment(uiVerts_, {cx + r - 4.0f, cy}, {cx + r + gl, cy}, 2.2f, starCol);
                pushUiThickSegment(uiVerts_, {cx, cy - r - gl}, {cx, cy - r + 4.0f}, 2.2f, starCol);
                pushUiThickSegment(uiVerts_, {cx, cy + r - 4.0f}, {cx, cy + r + gl}, 2.2f, starCol);

                const char* cue = playerState.incomingIsHeavy ? "HEAVY! SHIELD / DODGE" : "PARRY! [RMB]";
                const f32 cw = measureUiTextWidth(cue, kScaleSub);
                const f32 bw = cw + 14.0f;
                const f32 bh = 7.0f * kScaleSub + 8.0f;
                const f32 bx = cx - bw * 0.5f;
                const f32 by = cy - r - bh - 12.0f;
                pushUiRect(uiVerts_, bx, by, bw, bh, kUiBg);
                pushUiBorderRect(uiVerts_, bx, by, bw, bh, 1.5f, col);
                pushUiText(uiVerts_, bx + 7.0f, by + 4.0f, kScaleSub, cue, col);
            }
        }

        // 2) Active Player Parry Window Brackets (illuminated while RMB is inside parry_window!)
        if (playerState.playerInParryWindow && playerState.playerParryWindowFrac > 0.01f) {
            const f32 br = 19.0f;
            const f32 arm = 8.0f;
            const glm::vec4 pCol{1.0f, 0.93f, 0.42f, 0.95f};
            pushUiThickSegment(uiVerts_, {cx - br, cy - arm}, {cx - br, cy + arm}, 2.6f, pCol);
            pushUiThickSegment(uiVerts_, {cx + br, cy - arm}, {cx + br, cy + arm}, 2.6f, pCol);
            // Tiny shrinking parry-window gauge directly beneath crosshair
            const f32 pw = 48.0f;
            pushUiRect(uiVerts_, cx - pw * 0.5f, cy + 16.0f, pw, 4.0f, kUiBg);
            pushUiRect(uiVerts_, cx - pw * 0.5f, cy + 16.0f, pw * playerState.playerParryWindowFrac, 4.0f, pCol);
        }

        // 3) Brief Expanding Flash Ring on Confirmed Parry / Block / Clank / Guard Break!
        if (playerState.combatFeedbackFlash > 0.05f) {
            const f32 f = std::clamp(playerState.combatFeedbackFlash, 0.0f, 1.0f);
            const f32 expR = 16.0f + (1.0f - f) * 34.0f;
            const glm::vec4 fCol{playerState.combatFeedbackColor, f * 0.92f};
            const glm::vec2 q0{cx, cy - expR};
            const glm::vec2 q1{cx + expR, cy};
            const glm::vec2 q2{cx, cy + expR};
            const glm::vec2 q3{cx - expR, cy};
            pushUiThickSegment(uiVerts_, q0, q1, 2.5f, fCol);
            pushUiThickSegment(uiVerts_, q1, q2, 2.5f, fCol);
            pushUiThickSegment(uiVerts_, q2, q3, 2.5f, fCol);
            pushUiThickSegment(uiVerts_, q3, q0, 2.5f, fCol);
        }
    }

    // Top-center monochrome block inspection pill when pointing at a block or slab
    if (targetedBlock.has_value()) {
        const BlockId hitId = targetedBlock->block;
        char blockTitle[96]{};
        if (targetedBlock->customName != nullptr) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s", targetedBlock->customName);
        } else if (isTopSlab(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s TOP SLAB", blockName(hitId));
        } else if (isSlab(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s SLAB", blockName(hitId));
        } else if (isWall(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s WALL", blockName(hitId));
        } else if (isPillar(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s PILLAR", blockName(hitId));
        } else if (isVertSlab(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s VERT SLAB", blockName(hitId));
        } else if (isTopStair(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s TOP STAIR", blockName(hitId));
        } else if (isStair(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s STAIR", blockName(hitId));
        } else if (isRoof(hitId)) {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s ROOF", blockName(hitId));
        } else {
            std::snprintf(blockTitle, sizeof(blockTitle), "%s", blockName(hitId));
        }
        char posSub[64]{};
        std::snprintf(
            posSub,
            sizeof(posSub),
            "%d, %d, %d",
            targetedBlock->blockPos.x,
            targetedBlock->blockPos.y,
            targetedBlock->blockPos.z);

        char soilLine[128]{};
        const bool showSoilLine = targetedSoil.has_value();
        if (showSoilLine) {
            std::snprintf(
                soilLine,
                sizeof(soilLine),
                "N %.0f%%  P %.0f%%  K %.0f%%  PH %.1f  MOIST %.0f%% (%s)",
                targetedSoil->nitrogen,
                targetedSoil->phosphorus,
                targetedSoil->potassium,
                targetedSoil->ph,
                targetedSoil->moisture,
                targetedSoil->moistureLabel);
        }

        const f32 wTitle = measureUiTextWidth(blockTitle, kScaleMain);
        const f32 wPos = measureUiTextWidth(posSub, kScaleSub);
        const f32 wSoil = showSoilLine ? measureUiTextWidth(soilLine, kScaleSub) : 0.0f;
        const f32 pillW = std::max({wTitle, wPos, wSoil}) + kPadX * 2.0f;
        const f32 pillH = 7.0f * kScaleMain + 7.0f * kScaleSub + 8.0f +
                          (showSoilLine ? subStep : 0.0f) + kPadY * 2.0f;
        const f32 pillX = cx - pillW * 0.5f;
        const f32 pillY = kMargin;

        pushUiRect(uiVerts_, pillX, pillY, pillW, pillH, kUiBg);
        pushUiBorderRect(uiVerts_, pillX, pillY, pillW, pillH, 1.0f, kUiBorder);
        pushUiText(uiVerts_, pillX + (pillW - wTitle) * 0.5f, pillY + kPadY, kScaleMain, blockTitle, kUiText);
        const f32 yPosSub = pillY + kPadY + 7.0f * kScaleMain + 8.0f;
        pushUiText(
            uiVerts_,
            pillX + (pillW - wPos) * 0.5f,
            yPosSub,
            kScaleSub,
            posSub,
            kUiTextSub);
        if (showSoilLine) {
            pushUiText(
                uiVerts_,
                pillX + (pillW - wSoil) * 0.5f,
                yPosSub + subStep,
                kScaleSub,
                soilLine,
                kUiText);
        }
    }

    // Monochrome Fire-Starting / Torch-Dip Hold Progress Bar right below Crosshair!
    if (pauseOverlay.mode == MenuScreenMode::None &&
        playerState.fireAction != FireActionKind::None &&
        playerState.fireActionProgress01 > 0.01f) {
        const f32 p = std::clamp(playerState.fireActionProgress01, 0.0f, 1.0f);
        const char* title = (playerState.fireActionLabel != nullptr) ? playerState.fireActionLabel : "STARTING FIRE";
        char lbl[64]{};
        std::snprintf(lbl, sizeof(lbl), "%s  %d%%", title, static_cast<int>(std::lround(p * 100.0f)));
        const f32 barW = std::max(156.0f, measureUiTextWidth(lbl, 1.35f) + 20.0f);
        const f32 barH = 28.0f;
        const f32 bx = cx - barW * 0.5f;
        const f32 by = cy + 28.0f;
        pushUiRect(uiVerts_, bx, by, barW, barH, kUiBg);
        pushUiBorderRect(uiVerts_, bx, by, barW, barH, 1.0f, kUiBorder);
        const f32 tw = measureUiTextWidth(lbl, 1.35f);
        pushUiText(uiVerts_, cx - tw * 0.5f, by + 5.0f, 1.35f, lbl, kUiText);
        const glm::vec4 fillCol = glm::mix(
            glm::vec4{0.85f, 0.85f, 0.88f, 0.90f},
            glm::vec4{1.00f, 0.62f, 0.22f, 0.96f},
            p);
        pushUiRect(uiVerts_, bx + 6.0f, by + barH - 8.0f, (barW - 12.0f) * p, 4.0f, fillCol);
    }

    // Monochrome Counter-Direction Fishing HUD (Cast Charge / Bite Alert / Tug-of-War Fight Panel)
    if (pauseOverlay.mode == MenuScreenMode::None &&
        playerState.heldItem.tool == ToolKind::FishingRod &&
        playerState.fishing.state != FishingState::Idle) {
        const FishingRenderState& fs = playerState.fishing;
        if (fs.state == FishingState::ChargingCast) {
            const f32 p = std::clamp(fs.castCharge01, 0.0f, 1.0f);
            char lbl[48]{};
            std::snprintf(lbl, sizeof(lbl), "CAST POWER  %d%%", static_cast<int>(std::lround(p * 100.0f)));
            constexpr f32 barW = 190.0f;
            constexpr f32 barH = 28.0f;
            const f32 bx = cx - barW * 0.5f;
            const f32 by = cy + 32.0f;
            pushUiRect(uiVerts_, bx, by, barW, barH, kUiBg);
            pushUiBorderRect(uiVerts_, bx, by, barW, barH, 1.0f, kUiBorder);
            const f32 tw = measureUiTextWidth(lbl, 1.30f);
            pushUiText(uiVerts_, cx - tw * 0.5f, by + 5.0f, 1.30f, lbl, kUiText);
            pushUiRect(uiVerts_, bx + 6.0f, by + barH - 7.0f, (barW - 12.0f) * p, 3.5f, kUiText);
        } else if (fs.state == FishingState::Biting) {
            const f32 pulse = 0.72f + 0.28f * std::sin(pauseOverlay.timeSec * 18.0f);
            const std::string_view biteLbl = "BITE!  PRESS [RMB] TO HOOK!";
            const f32 tw = measureUiTextWidth(biteLbl, 1.55f);
            const f32 bw = tw + 26.0f;
            constexpr f32 bh = 32.0f;
            const f32 bx = cx - bw * 0.5f;
            const f32 by = cy + 32.0f;
            pushUiRect(uiVerts_, bx, by, bw, bh, kUiBg);
            pushUiBorderRect(uiVerts_, bx, by, bw, bh, 1.5f, glm::vec4{1.0f, 0.88f, 0.35f, pulse});
            pushUiText(uiVerts_, cx - tw * 0.5f, by + 6.0f, 1.55f, biteLbl, glm::vec4{1.0f, 0.94f, 0.62f, 0.98f});
            pushUiRect(
                uiVerts_,
                bx + 6.0f,
                by + bh - 6.0f,
                (bw - 12.0f) * std::clamp(fs.biteTimeLeft01, 0.0f, 1.0f),
                3.0f,
                glm::vec4{1.0f, 0.82f, 0.30f, 0.95f});
        } else if (fs.state == FishingState::Fighting) {
            constexpr f32 kPanW = 356.0f;
            constexpr f32 kPanH = 110.0f;
            const f32 px = cx - kPanW * 0.5f;
            const f32 py = cy + 34.0f;
            pushUiRect(uiVerts_, px, py, kPanW, kPanH, kUiBg);
            const bool critTension = (fs.lineTension01 > 0.78f);
            const glm::vec4 frameBorder = critTension
                ? glm::vec4{1.0f, 0.34f, 0.30f, 0.75f + 0.25f * std::sin(pauseOverlay.timeSec * 18.0f)}
                : kUiBorder;
            pushUiBorderRect(uiVerts_, px, py, kPanW, kPanH, critTension ? 1.5f : 1.0f, frameBorder);

            // Header: Species + Rarity + Distance
            char headBuf[96]{};
            std::snprintf(
                headBuf,
                sizeof(headBuf),
                "[%s] %s  |  %.1f M",
                fishRarityName(fs.fishRarity),
                (fs.fishName != nullptr) ? fs.fishName : "FISH",
                static_cast<double>(fs.fishDistMeters));
            const f32 hw = measureUiTextWidth(headBuf, 1.25f);
            pushUiText(uiVerts_, cx - hw * 0.5f, py + 8.0f, 1.25f, headBuf, kUiText);

            // Imperative Counter-Direction Cue
            const char* dirCue = "HOLD [LMB] TO REEL IN";
            glm::vec4 cueCol = kUiText;
            if (fs.pullDir == FishPullDir::Left) {
                dirCue = (fs.counterQuality01 >= 0.45f)
                    ? "COUNTERING RIGHT!  [HOLD LMB]"
                    : (fs.wrongDirection ? "WRONG WAY! TURN RIGHT >>>" : "FISH PULLS LEFT -> TURN RIGHT >>>");
                cueCol = (fs.counterQuality01 >= 0.45f)
                    ? glm::vec4{0.58f, 0.96f, 0.68f, 0.98f}
                    : (fs.wrongDirection ? glm::vec4{1.0f, 0.42f, 0.38f, 0.98f} : glm::vec4{1.0f, 0.92f, 0.56f, 0.98f});
            } else if (fs.pullDir == FishPullDir::Right) {
                dirCue = (fs.counterQuality01 >= 0.45f)
                    ? "COUNTERING LEFT!  [HOLD LMB]"
                    : (fs.wrongDirection ? "<<< TURN LEFT! WRONG WAY!" : "<<< TURN LEFT <- FISH PULLS RIGHT");
                cueCol = (fs.counterQuality01 >= 0.45f)
                    ? glm::vec4{0.58f, 0.96f, 0.68f, 0.98f}
                    : (fs.wrongDirection ? glm::vec4{1.0f, 0.42f, 0.38f, 0.98f} : glm::vec4{1.0f, 0.92f, 0.56f, 0.98f});
            } else if (fs.pullDir == FishPullDir::DiveAway) {
                dirCue = (fs.counterQuality01 >= 0.45f)
                    ? "HOLDING ROD UP!  [HOLD LMB]"
                    : "FISH DIVING!  LOOK UP ^^^";
                cueCol = (fs.counterQuality01 >= 0.45f)
                    ? glm::vec4{0.58f, 0.96f, 0.68f, 0.98f}
                    : glm::vec4{1.0f, 0.88f, 0.48f, 0.98f};
            } else {
                dirCue = "FISH TIRED!  HOLD [LMB] TO REEL FAST!";
                cueCol = glm::vec4{0.68f, 0.96f, 0.82f, 0.98f};
            }
            const f32 cw = measureUiTextWidth(dirCue, 1.28f);
            pushUiText(uiVerts_, cx - cw * 0.5f, py + 26.0f, 1.28f, dirCue, cueCol);

            // Counter-Steer Compass Track (-90 deg .. +90 deg) with highlighted target sweet-spot & live aim needle!
            const f32 trackX = px + 14.0f;
            const f32 trackY = py + 45.0f;
            const f32 trackW = kPanW - 28.0f;
            constexpr f32 trackH = 12.0f;
            pushUiRect(uiVerts_, trackX, trackY, trackW, trackH, glm::vec4{0.08f, 0.08f, 0.10f, 0.88f});
            pushUiBorderRect(uiVerts_, trackX, trackY, trackW, trackH, 1.0f, kUiBorder);

            auto degToTrackX = [&](f32 deg) noexcept -> f32 {
                const f32 u = std::clamp((deg + 90.0f) / 180.0f, 0.0f, 1.0f);
                return trackX + u * trackW;
            };
            // Target sweet-spot highlight zone on the opposite side!
            if (fs.pullDir == FishPullDir::Left) {
                const f32 z0 = degToTrackX(22.0f);
                const f32 z1 = degToTrackX(82.0f);
                pushUiRect(uiVerts_, z0, trackY + 1.0f, z1 - z0, trackH - 2.0f, glm::vec4{0.42f, 0.86f, 0.56f, 0.38f});
            } else if (fs.pullDir == FishPullDir::Right) {
                const f32 z0 = degToTrackX(-82.0f);
                const f32 z1 = degToTrackX(-22.0f);
                pushUiRect(uiVerts_, z0, trackY + 1.0f, z1 - z0, trackH - 2.0f, glm::vec4{0.42f, 0.86f, 0.56f, 0.38f});
            } else {
                const f32 z0 = degToTrackX(-35.0f);
                const f32 z1 = degToTrackX(35.0f);
                pushUiRect(uiVerts_, z0, trackY + 1.0f, z1 - z0, trackH - 2.0f, glm::vec4{0.42f, 0.86f, 0.56f, 0.28f});
            }
            // Center tick (fish position)
            pushUiRect(uiVerts_, cx - 1.0f, trackY, 2.0f, trackH, glm::vec4{1.0f, 1.0f, 1.0f, 0.32f});
            // Player live aim needle
            const f32 needleX = degToTrackX(fs.aimYawOffsetDeg);
            pushUiRect(uiVerts_, needleX - 2.5f, trackY - 2.0f, 5.0f, trackH + 4.0f, cueCol);

            // Bottom Dual Bars: TENSION (left) & FISH STAMINA (right)
            const f32 dualW = (trackW - 10.0f) * 0.5f;
            const f32 barY = py + 66.0f;
            constexpr f32 barH = 15.0f;

            // Line Tension Bar
            pushUiRect(uiVerts_, trackX, barY, dualW, barH, glm::vec4{0.08f, 0.08f, 0.10f, 0.88f});
            const glm::vec4 tensCol = (fs.lineTension01 > 0.78f)
                ? glm::vec4{0.96f, 0.28f, 0.24f, 0.94f}
                : ((fs.lineTension01 > 0.50f) ? glm::vec4{0.96f, 0.70f, 0.24f, 0.90f} : glm::vec4{0.88f, 0.88f, 0.90f, 0.84f});
            pushUiRect(uiVerts_, trackX + 2.0f, barY + 2.0f, (dualW - 4.0f) * std::clamp(fs.lineTension01, 0.0f, 1.0f), barH - 4.0f, tensCol);
            pushUiBorderRect(uiVerts_, trackX, barY, dualW, barH, 1.0f, kUiBorder);
            char tBuf[32]{};
            std::snprintf(tBuf, sizeof(tBuf), "TENSION %d%%", static_cast<int>(std::lround(fs.lineTension01 * 100.0f)));
            pushUiText(uiVerts_, trackX + 6.0f, barY + 4.0f, 1.05f, tBuf, glm::vec4{0.04f, 0.04f, 0.05f, 0.95f});
            pushUiText(uiVerts_, trackX + 5.0f, barY + 3.0f, 1.05f, tBuf, kUiText);

            // Fish Stamina Bar
            const f32 stamX = trackX + dualW + 10.0f;
            pushUiRect(uiVerts_, stamX, barY, dualW, barH, glm::vec4{0.08f, 0.08f, 0.10f, 0.88f});
            pushUiRect(
                uiVerts_,
                stamX + 2.0f,
                barY + 2.0f,
                (dualW - 4.0f) * std::clamp(fs.fishStamina01, 0.0f, 1.0f),
                barH - 4.0f,
                glm::vec4{0.58f, 0.82f, 0.92f, 0.84f});
            pushUiBorderRect(uiVerts_, stamX, barY, dualW, barH, 1.0f, kUiBorder);
            char sBuf[32]{};
            std::snprintf(sBuf, sizeof(sBuf), "FISH STAMINA %d%%", static_cast<int>(std::lround(fs.fishStamina01 * 100.0f)));
            pushUiText(uiVerts_, stamX + 6.0f, barY + 4.0f, 1.05f, sBuf, glm::vec4{0.04f, 0.04f, 0.05f, 0.95f});
            pushUiText(uiVerts_, stamX + 5.0f, barY + 3.0f, 1.05f, sBuf, kUiText);

            const std::string_view hint = "LMB HOLD: REEL  |  TURN OPPOSITE TO BRAKE & TIRE FISH";
            const f32 htw = measureUiTextWidth(hint, 0.95f);
            pushUiText(uiVerts_, cx - htw * 0.5f, py + kPanH - 17.0f, 0.95f, hint, kUiTextSub);
        }
    }

    // Bottom-center 9-slot Monochrome Hotbar (hidden in Top-Down Architect Mode or Survival Inventory, which integrates it!)
    const HotbarLayout hbLayout = computeHotbarLayout(framebufferWidth, framebufferHeight);
    if (!pauseOverlay.topDownArchitectActive && pauseOverlay.mode != MenuScreenMode::SurvivalInventory) {
        constexpr glm::vec4 kSlotBg{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kSlotHovBg{0.16f, 0.16f, 0.19f, 0.88f};
        constexpr glm::vec4 kSlotSelBg{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kSlotSelBorder{1.0f, 1.0f, 1.0f, 0.94f};
        constexpr std::size_t kSlotCount = 9U;

        // Survival Mode Monochrome Vitals Bars (HP left, HUNGER right) directly above the Hotbar
        const bool showSurvivalBars = (pauseOverlay.gameMode == GameMode::Survival &&
                                       pauseOverlay.mode != MenuScreenMode::CreativeInventory);
        f32 vitalsTopY = hbLayout.bar.y;
        if (showSurvivalBars) {
            constexpr f32 kBarH = 18.0f;
            constexpr f32 kBarGap = 10.0f;
            const f32 barW = (hbLayout.bar.w - kBarGap) * 0.5f;
            const f32 barY = hbLayout.bar.y - kBarH - 6.0f;
            vitalsTopY = barY;

            auto drawVitalBar = [&](f32 bx, const char* prefix, f32 val0100, bool pulseWarn) {
                const f32 frac = std::clamp(val0100 / 100.0f, 0.0f, 1.0f);
                const bool blink = pulseWarn && (std::fmod(pauseOverlay.timeSec * 3.0f, 1.0f) < 0.5f);
                pushUiRect(uiVerts_, bx, barY, barW, kBarH, kUiBg);
                if (frac > 0.005f) {
                    const glm::vec4 fillCol = blink
                        ? glm::vec4{0.92f, 0.30f, 0.30f, 0.90f}
                        : glm::vec4{0.84f, 0.84f, 0.88f, 0.82f};
                    pushUiRect(uiVerts_, bx + 2.0f, barY + 2.0f, (barW - 4.0f) * frac, kBarH - 4.0f, fillCol);
                }
                pushUiBorderRect(uiVerts_, bx, barY, barW, kBarH, 1.0f, blink ? glm::vec4{1.0f, 0.5f, 0.5f, 0.85f} : kUiBorder);
                char vBuf[32]{};
                std::snprintf(vBuf, sizeof(vBuf), "%s %d", prefix, static_cast<int>(std::lround(val0100)));
                pushUiText(uiVerts_, bx + 6.0f, barY + 5.0f, 1.15f, vBuf, glm::vec4{0.05f, 0.05f, 0.06f, 0.95f});
                pushUiText(uiVerts_, bx + 5.0f, barY + 4.0f, 1.15f, vBuf, kUiText);
            };
            drawVitalBar(hbLayout.bar.x, "HP", pauseOverlay.playerHealth, pauseOverlay.playerHealth < 26.0f);
            drawVitalBar(hbLayout.bar.x + barW + kBarGap, "HUNGER", pauseOverlay.playerHunger, pauseOverlay.playerHunger < 20.0f);
        }

        // Monochrome Oxygen / Breath bar (visible whenever underwater or recovering oxygen < 99%!)
        const bool showOxygenBar = (pauseOverlay.mode == MenuScreenMode::None) &&
                                   (pauseOverlay.eyesUnderwater || pauseOverlay.playerOxygen < 99.0f);
        if (showOxygenBar) {
            constexpr f32 kOxyH = 16.0f;
            const f32 oxyW = hbLayout.bar.w * 0.56f;
            const f32 oxyX = cx - oxyW * 0.5f;
            const f32 oxyY = vitalsTopY - kOxyH - 6.0f;
            vitalsTopY = oxyY;

            const f32 frac = std::clamp(pauseOverlay.playerOxygen / 100.0f, 0.0f, 1.0f);
            const bool lowOxy = (pauseOverlay.playerOxygen < 25.0f);
            const bool blink = lowOxy && (std::fmod(pauseOverlay.timeSec * 4.0f, 1.0f) < 0.5f);
            pushUiRect(uiVerts_, oxyX, oxyY, oxyW, kOxyH, kUiBg);
            if (frac > 0.005f) {
                const glm::vec4 oxyFill = blink
                    ? glm::vec4{0.94f, 0.28f, 0.26f, 0.92f}
                    : glm::vec4{0.68f, 0.88f, 0.98f, 0.88f};
                pushUiRect(uiVerts_, oxyX + 2.0f, oxyY + 2.0f, (oxyW - 4.0f) * frac, kOxyH - 4.0f, oxyFill);
            }
            pushUiBorderRect(uiVerts_, oxyX, oxyY, oxyW, kOxyH, 1.0f, blink ? glm::vec4{1.0f, 0.45f, 0.45f, 0.90f} : kUiBorder);
            char oxyBuf[32]{};
            std::snprintf(oxyBuf, sizeof(oxyBuf), "OXYGEN %d%%", static_cast<int>(std::lround(pauseOverlay.playerOxygen)));
            pushUiText(uiVerts_, oxyX + 6.0f, oxyY + 4.0f, 1.10f, oxyBuf, glm::vec4{0.03f, 0.03f, 0.04f, 0.95f});
            pushUiText(uiVerts_, oxyX + 5.0f, oxyY + 3.0f, 1.10f, oxyBuf, kUiText);
        }

        // Selected item label pill + Stance indicator pill directly above the hotbar / survival bars
        if (pauseOverlay.mode == MenuScreenMode::None) {
            const f32 lblH = 7.0f * kScaleSub + 10.0f;
            const f32 lblY = vitalsTopY - lblH - 6.0f;

            const char* stanceText = nullptr;
            if (playerState.stance == PlayerStance::Climbing) {
                stanceText = "CLIMBING";
            } else if (playerState.stance == PlayerStance::Diving) {
                stanceText = "DIVING [SPACE UP / SHIFT DOWN]";
            } else if (playerState.stance == PlayerStance::Swimming) {
                stanceText = "SWIMMING [SHIFT DIVE / SPACE JUMP]";
            } else if (playerState.stance == PlayerStance::Prone) {
                stanceText = "PRONE [Z]";
            } else if (playerState.stance == PlayerStance::Crouching) {
                stanceText = "CROUCH [X]";
            } else if (playerState.stance == PlayerStance::Sneaking) {
                stanceText = "SNEAK [SHIFT]";
            } else if (playerState.isRunning) {
                stanceText = "SPRINT [CTRL]";
            }
            if (stanceText != nullptr) {
                const f32 sw = measureUiTextWidth(stanceText, kScaleSub);
                const f32 sbW = sw + 14.0f;
                const f32 sbX = hbLayout.bar.x;
                pushUiRect(uiVerts_, sbX, lblY, sbW, lblH, kUiBg);
                pushUiBorderRect(uiVerts_, sbX, lblY, sbW, lblH, 1.0f, kUiBorder);
                pushUiText(uiVerts_, sbX + 7.0f, lblY + 5.0f, kScaleSub, stanceText, kUiText);
            }

            const HotbarItem& activeItem = hotbar.slots[std::min(hotbar.selectedSlot, kSlotCount - 1U)];
            if (!activeItem.isEmpty()) {
                const std::string selLabel = activeItem.displayName();
                const f32 wLbl = measureUiTextWidth(selLabel, kScaleSub);
                const f32 lblW = wLbl + 16.0f;
                const f32 lblX = cx - lblW * 0.5f;
                pushUiRect(uiVerts_, lblX, lblY, lblW, lblH, kUiBg);
                pushUiBorderRect(uiVerts_, lblX, lblY, lblW, lblH, 1.0f, kUiBorder);
                pushUiText(uiVerts_, lblX + 8.0f, lblY + 5.0f, kScaleSub, selLabel, kUiText);
            }

            // Compact Monochrome Acoustic Noise Panel (left of Hotbar, symmetric to Combat Stamina)
            {
                const f32 nPanelW = 152.0f;
                const f32 nPanelH = 26.0f;
                const f32 nx = hbLayout.bar.x - nPanelW - 10.0f;
                const f32 ny = hbLayout.bar.y + hbLayout.bar.h - nPanelH;
                if (nx > 8.0f) {
                    const f32 nFrac = std::clamp(playerState.noiseLevel01, 0.0f, 1.0f);
                    const bool isLoud = (playerState.noiseRadiusM >= 12.5f);
                    const glm::vec4 nBorder = isLoud
                        ? glm::vec4{1.0f, 1.0f, 1.0f, 0.52f}
                        : kUiBorder;
                    pushUiRect(uiVerts_, nx, ny, nPanelW, nPanelH, kUiBg);
                    pushUiBorderRect(uiVerts_, nx, ny, nPanelW, nPanelH, 1.0f, nBorder);
                    // Subtle empty track + crisp white fill bar
                    pushUiRect(uiVerts_, nx + 6.0f, ny + 15.0f, nPanelW - 12.0f, 5.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.10f});
                    if (nFrac > 0.01f) {
                        const glm::vec4 fillCol = isLoud
                            ? glm::vec4{1.0f, 1.0f, 1.0f, 0.96f}
                            : glm::vec4{0.84f, 0.84f, 0.88f, 0.84f};
                        pushUiRect(uiVerts_, nx + 6.0f, ny + 15.0f, (nPanelW - 12.0f) * nFrac, 5.0f, fillCol);
                    }
                    char nTxt[32]{};
                    std::snprintf(nTxt, sizeof(nTxt), "NOISE %.1fM", static_cast<double>(playerState.noiseRadiusM));
                    pushUiText(uiVerts_, nx + 6.0f, ny + 4.0f, 1.0f, nTxt, kUiTextSub);
                    const char* nLbl = playerState.noiseLabel ? playerState.noiseLabel : "SILENT";
                    const f32 lblW2 = measureUiTextWidth(nLbl, 1.0f);
                    pushUiText(uiVerts_, nx + nPanelW - 6.0f - lblW2, ny + 4.0f, 1.0f, nLbl, isLoud ? kUiText : kUiTextSub);
                }
            }

            // Minimal Monochrome Combat HUD (Stamina, Shield Durability, Crosshair Charge Bar & Combat State Pill)
            if (playerState.combatHudVisible) {
                // 1) Right-aligned Combat State badge (PARRY WINDOW / GUARD / PARRY! / CLANK / STAGGER)
                const char* cStateLbl = nullptr;
                glm::vec4 cBorderCol = kUiBorder;
                glm::vec4 cTextCol = kUiText;
                if (playerState.playerInParryWindow) {
                    cStateLbl = "PARRY WINDOW";
                    cBorderCol = glm::vec4{1.0f, 0.92f, 0.36f, 0.95f};
                    cTextCol = glm::vec4{1.0f, 0.94f, 0.48f, 0.98f};
                } else if (playerState.combatState == CombatState::Block) {
                    cStateLbl = "GUARD [RMB]";
                } else if (playerState.combatState == CombatState::ParrySuccess) {
                    cStateLbl = "PARRY! COUNTER";
                    cBorderCol = glm::vec4{1.0f, 0.92f, 0.36f, 0.95f};
                    cTextCol = glm::vec4{1.0f, 0.96f, 0.62f, 0.98f};
                } else if (playerState.combatState == CombatState::Clank) {
                    cStateLbl = "WALL CLANK!";
                    cBorderCol = glm::vec4{1.0f, 0.62f, 0.18f, 0.92f};
                } else if (playerState.combatState == CombatState::Stagger) {
                    cStateLbl = "STAGGERED";
                    cBorderCol = glm::vec4{1.0f, 0.30f, 0.20f, 0.92f};
                }
                if (cStateLbl != nullptr) {
                    const f32 cw = measureUiTextWidth(cStateLbl, kScaleSub);
                    const f32 cbW = cw + 14.0f;
                    const f32 cbX = hbLayout.bar.x + hbLayout.bar.w - cbW;
                    pushUiRect(uiVerts_, cbX, lblY, cbW, lblH, kUiBg);
                    pushUiBorderRect(uiVerts_, cbX, lblY, cbW, lblH, 1.2f, cBorderCol);
                    pushUiText(uiVerts_, cbX + 7.0f, lblY + 5.0f, kScaleSub, cStateLbl, cTextCol);
                }

                // 2) Compact Stamina + Optional Shield Durability panel right of Hotbar
                const f32 panelW = 148.0f;
                const bool hasShield = (playerState.combatShieldName != nullptr && playerState.combatShieldMaxDurability > 0.0f);
                const f32 panelH = hasShield ? 48.0f : 26.0f;
                const f32 px = hbLayout.bar.x + hbLayout.bar.w + 10.0f;
                const f32 py = hbLayout.bar.y + hbLayout.bar.h - panelH;
                if (px + panelW < static_cast<f32>(framebufferWidth) - 8.0f) {
                    pushUiRect(uiVerts_, px, py, panelW, panelH, kUiBg);
                    pushUiBorderRect(uiVerts_, px, py, panelW, panelH, 1.0f, kUiBorder);
                    const f32 stFrac = std::clamp(playerState.combatStamina / std::max(1.0f, playerState.combatMaxStamina), 0.0f, 1.0f);
                    pushUiRect(uiVerts_, px + 6.0f, py + 15.0f, (panelW - 12.0f) * stFrac, 5.0f, glm::vec4{0.86f, 0.86f, 0.90f, 0.88f});
                    char stTxt[32]{};
                    std::snprintf(stTxt, sizeof(stTxt), "STAMINA %d", static_cast<int>(std::lround(playerState.combatStamina)));
                    pushUiText(uiVerts_, px + 6.0f, py + 4.0f, 1.0f, stTxt, kUiTextSub);

                    if (hasShield) {
                        const f32 shFrac = playerState.combatShieldBroken
                            ? 0.0f
                            : std::clamp(playerState.combatShieldDurability / playerState.combatShieldMaxDurability, 0.0f, 1.0f);
                        pushUiRect(uiVerts_, px + 6.0f, py + 37.0f, (panelW - 12.0f) * shFrac, 5.0f, glm::vec4{0.72f, 0.78f, 0.88f, 0.88f});
                        char shTxt[40]{};
                        if (playerState.combatShieldBroken) {
                            std::snprintf(shTxt, sizeof(shTxt), "SHIELD BROKEN");
                        } else {
                            std::snprintf(shTxt, sizeof(shTxt), "SHIELD %d/%d",
                                static_cast<int>(std::lround(playerState.combatShieldDurability)),
                                static_cast<int>(std::lround(playerState.combatShieldMaxDurability)));
                        }
                        pushUiText(uiVerts_, px + 6.0f, py + 26.0f, 1.0f, shTxt, kUiTextSub);
                    }
                }

                // 3) Crosshair Heavy Slash Charge Gauge when holding LMB
                if (playerState.combatState == CombatState::Windup && playerState.combatChargeRatio > 0.02f) {
                    const f32 gw = 92.0f;
                    const f32 gh = 8.0f;
                    const f32 gx = cx - gw * 0.5f;
                    const f32 gy = cy + 20.0f;
                    const bool isHeavy = (playerState.combatAttackKind == MeleeAttackKind::HeavyCharged);
                    pushUiRect(uiVerts_, gx, gy, gw, gh, kUiBg);
                    pushUiRect(
                        uiVerts_,
                        gx + 1.0f,
                        gy + 1.0f,
                        (gw - 2.0f) * std::clamp(playerState.combatChargeRatio, 0.0f, 1.0f),
                        gh - 2.0f,
                        isHeavy ? glm::vec4{1.0f, 1.0f, 1.0f, 0.96f} : glm::vec4{0.74f, 0.74f, 0.78f, 0.84f});
                    pushUiBorderRect(uiVerts_, gx, gy, gw, gh, 1.0f, kUiBorder);
                }
            }
        }

        // Dim backdrop behind Creative Catalog (keep Hotbar bright & clickable on top!)
        if (pauseOverlay.mode == MenuScreenMode::CreativeInventory) {
            constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.56f};
            pushUiRect(
                uiVerts_,
                0.0f,
                0.0f,
                static_cast<f32>(framebufferWidth),
                static_cast<f32>(framebufferHeight),
                kDimBackdrop);
        }

        // Outer monochrome hotbar panel
        pushUiRect(uiVerts_, hbLayout.bar.x, hbLayout.bar.y, hbLayout.bar.w, hbLayout.bar.h, kUiBg);
        pushUiBorderRect(uiVerts_, hbLayout.bar.x, hbLayout.bar.y, hbLayout.bar.w, hbLayout.bar.h, 1.0f, kUiBorder);

        for (std::size_t i = 0; i < kSlotCount; ++i) {
            const UiRect& sr = hbLayout.slots[i];
            const bool selected = (i == hotbar.selectedSlot);
            const bool hovered = (pauseOverlay.mode == MenuScreenMode::CreativeInventory) &&
                                 sr.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);

            pushUiRect(uiVerts_, sr.x, sr.y, sr.w, sr.h, selected ? kSlotSelBg : (hovered ? kSlotHovBg : kSlotBg));
            pushUiBorderRect(
                uiVerts_,
                sr.x,
                sr.y,
                sr.w,
                sr.h,
                selected ? 2.0f : 1.0f,
                selected ? kSlotSelBorder : (hovered ? glm::vec4{1.0f, 1.0f, 1.0f, 0.65f} : kUiBorder));

            const HotbarItem& slotItem = hotbar.slots[i];
            if (slotItem.isTool() || slotItem.isResource()) {
                uiToolIcons_.push_back(UiToolIconDraw{
                    glm::vec2{sr.x + sr.w * 0.52f, sr.y + sr.h * 0.52f},
                    slotItem.isResource() ? 16.5f : 17.5f,
                    slotItem.tool,
                    slotItem.metal,
                    false,
                });
            } else if (slotItem.isBlock() && isScaffold(slotItem.block) && scaffoldIconModel_.handleMesh.indexCount > 0U) {
                uiToolIcons_.push_back(UiToolIconDraw{
                    glm::vec2{sr.x + sr.w * 0.5f, sr.y + sr.h * 0.52f},
                    16.5f,
                    ToolKind::None,
                    MetalType::Flint,
                    true,
                });
            } else if (slotItem.isBlock()) {
                pushUiIsometricBlockIcon(
                    uiVerts_,
                    glm::vec2{sr.x + sr.w * 0.5f, sr.y + sr.h * 0.52f},
                    16.0f,
                    slotItem.block);
            }

            char digit[2]{static_cast<char>('1' + static_cast<int>(i)), '\0'};
            pushUiText(uiVerts_, sr.x + 4.0f, sr.y + 4.0f, 1.0f, digit, selected ? kUiText : kUiTextSub);

            // Subtle monochrome corner badge indicating this tool is strapped to the player's back!
            const bool isBackMounted =
                (i == playerState.backHolsterHotbarSlot[0] || i == playerState.backHolsterHotbarSlot[1]);
            if (isBackMounted && slotItem.isTool()) {
                const bool currentlyDrawn = selected && !playerState.toolHolstered;
                const glm::vec4 dotCol = currentlyDrawn
                    ? glm::vec4{1.0f, 1.0f, 1.0f, 0.92f}
                    : glm::vec4{0.76f, 0.76f, 0.78f, 0.65f};
                pushUiRect(uiVerts_, sr.x + sr.w - 9.0f, sr.y + 5.0f, 4.0f, 4.0f, dotCol);
            }

            if (pauseOverlay.gameMode == GameMode::Survival &&
                (slotItem.isBlock() || slotItem.isResource() || slotItem.tool == ToolKind::TorchUnlit) &&
                slotItem.count > 1U) {
                char qtyBuf[12]{};
                std::snprintf(qtyBuf, sizeof(qtyBuf), "%u", static_cast<unsigned>(slotItem.count));
                const f32 qw = measureUiTextWidth(qtyBuf, 1.2f);
                pushUiText(uiVerts_, sr.x + sr.w - qw - 4.0f, sr.y + sr.h - 13.0f, 1.2f, qtyBuf, kUiText);
            }
        }
    }

    // Creative Block Catalog Overlay ([E] key): Search Box + 6x5 Textured Block Grid + Drag/Click to Hotbar
    if (pauseOverlay.mode == MenuScreenMode::CreativeInventory) {
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.68f};

        const CreativeCatalogLayout cat = computeCreativeCatalogLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, cat.panel.x, cat.panel.y, cat.panel.w, cat.panel.h, kUiBg);
        pushUiBorderRect(uiVerts_, cat.panel.x, cat.panel.y, cat.panel.w, cat.panel.h, 1.0f, kUiBorder);

        // Header title & Close [X] button
        pushUiText(uiVerts_, cat.panel.x + 18.0f, cat.panel.y + 16.0f, 2.0f, "CREATIVE CATALOG", kUiText);
        const bool closeHov = cat.closeBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
        pushUiRect(uiVerts_, cat.closeBtn.x, cat.closeBtn.y, cat.closeBtn.w, cat.closeBtn.h, closeHov ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, cat.closeBtn.x, cat.closeBtn.y, cat.closeBtn.w, cat.closeBtn.h, 1.0f, closeHov ? kBtnBorderHov : kUiBorder);
        pushUiText(uiVerts_, cat.closeBtn.x + 8.0f, cat.closeBtn.y + 6.0f, 1.5f, "X", kUiText);

        // Search input box
        pushUiRect(uiVerts_, cat.searchBox.x, cat.searchBox.y, cat.searchBox.w, cat.searchBox.h, kBtnDef);
        pushUiBorderRect(uiVerts_, cat.searchBox.x, cat.searchBox.y, cat.searchBox.w, cat.searchBox.h, 1.0f, kBtnBorderHov);

        const bool blinkOn = (std::fmod(pauseOverlay.timeSec, 1.0f) < 0.55f);
        char searchDisplay[96]{};
        if (pauseOverlay.searchQuery.empty()) {
            std::snprintf(searchDisplay, sizeof(searchDisplay), "SEARCH TOOLS & BLOCKS...%s", blinkOn ? "-" : "");
            pushUiText(uiVerts_, cat.searchBox.x + 10.0f, cat.searchBox.y + 10.0f, kScaleSub, searchDisplay, kUiTextSub);
        } else {
            const std::size_t qLen = std::min<std::size_t>(pauseOverlay.searchQuery.size(), 48U);
            std::snprintf(
                searchDisplay,
                sizeof(searchDisplay),
                "SEARCH: %.*s%s",
                static_cast<int>(qLen),
                pauseOverlay.searchQuery.data(),
                blinkOn ? "-" : "");
            pushUiText(uiVerts_, cat.searchBox.x + 10.0f, cat.searchBox.y + 10.0f, kScaleSub, searchDisplay, kUiText);

            const bool clrHov = cat.clearSearchBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, cat.clearSearchBtn.x, cat.clearSearchBtn.y, cat.clearSearchBtn.w, cat.clearSearchBtn.h, clrHov ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, cat.clearSearchBtn.x, cat.clearSearchBtn.y, cat.clearSearchBtn.w, cat.clearSearchBtn.h, 1.0f, clrHov ? kBtnBorderHov : kUiBorder);
            pushUiText(uiVerts_, cat.clearSearchBtn.x + 8.0f, cat.clearSearchBtn.y + 6.0f, 1.5f, "X", kUiText);
        }

        // Filtered Tools & Blocks grid (9x5 = 45 visible slots + mouse-wheel scroll)
        HotbarItem hoveredItem{};
        const std::size_t maxVisible = static_cast<std::size_t>(CreativeCatalogLayout::kCols * CreativeCatalogLayout::kRows);
        const std::size_t startIdx = static_cast<std::size_t>(std::max(0, pauseOverlay.catalogScrollRow)) *
                                     static_cast<std::size_t>(CreativeCatalogLayout::kCols);
        for (std::size_t idx = 0; idx < maxVisible; ++idx) {
            const i32 col = static_cast<i32>(idx % static_cast<std::size_t>(CreativeCatalogLayout::kCols));
            const i32 row = static_cast<i32>(idx / static_cast<std::size_t>(CreativeCatalogLayout::kCols));
            const UiRect cr = cat.cellRect(col, row);
            const std::size_t itemIdx = startIdx + idx;
            const bool hasItem = (itemIdx < pauseOverlay.filteredItems.size());
            const bool hov = hasItem && cr.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, cr.x, cr.y, cr.w, cr.h, hov ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, cr.x, cr.y, cr.w, cr.h, 1.0f, hov ? kBtnBorderHov : kUiBorder);

            if (hasItem) {
                const HotbarItem& item = pauseOverlay.filteredItems[itemIdx];
                if (item.isTool() || item.isResource()) {
                    uiToolIcons_.push_back(UiToolIconDraw{
                        glm::vec2{cr.x + cr.w * 0.5f, cr.y + cr.h * 0.52f},
                        item.isResource() ? 17.0f : 18.0f,
                        item.tool,
                        item.metal,
                        false,
                    });
                } else if (item.isBlock() && isScaffold(item.block) && scaffoldIconModel_.handleMesh.indexCount > 0U) {
                    uiToolIcons_.push_back(UiToolIconDraw{
                        glm::vec2{cr.x + cr.w * 0.5f, cr.y + cr.h * 0.52f},
                        17.0f,
                        ToolKind::None,
                        MetalType::Flint,
                        true,
                    });
                } else if (item.isBlock()) {
                    pushUiIsometricBlockIcon(
                        uiVerts_,
                        glm::vec2{cr.x + cr.w * 0.5f, cr.y + cr.h * 0.52f},
                        17.0f,
                        item.block);
                }
                if (hov) {
                    hoveredItem = item;
                }
            }
        }

        // Footer hint or hovered item name
        const f32 footerY = cat.panel.y + cat.panel.h - 24.0f;
        if (!hoveredItem.isEmpty()) {
            const std::string hName = hoveredItem.displayName();
            char hovBuf[128]{};
            std::snprintf(hovBuf, sizeof(hovBuf), "%s  -  CLICK TO PICK / SHIFT-CLICK TO HOTBAR", hName.c_str());
            pushUiText(uiVerts_, cat.panel.x + 18.0f, footerY, 1.35f, hovBuf, kUiText);
        } else {
            pushUiText(
                uiVerts_,
                cat.panel.x + 18.0f,
                footerY,
                1.35f,
                "SCROLL WHEEL TO BROWSE  /  CLICK ITEM THEN HOTBAR  /  RMB CLEAR  /  ESC CLOSE",
                kUiTextSub);
        }
    }

    // Survival Inventory ([E] in Survival): Minecraft-style 3D Character Portrait + 9x3 Backpack + 9 Hotbar + Craftable Side Tab!
    std::optional<UiRect> survivalCharPreviewRect;
    if (pauseOverlay.mode == MenuScreenMode::SurvivalInventory) {
        constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.56f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.72f};
        constexpr glm::vec4 kSlotSelBg{0.18f, 0.18f, 0.21f, 0.88f};
        constexpr glm::vec4 kSlotSelBorder{1.0f, 1.0f, 1.0f, 0.90f};

        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            kDimBackdrop);

        const SurvivalInventoryLayout sil = computeSurvivalInventoryLayout(framebufferWidth, framebufferHeight);

        // 1) Main Inventory Panel (Left)
        pushUiRect(uiVerts_, sil.invPanel.x, sil.invPanel.y, sil.invPanel.w, sil.invPanel.h, kUiBg);
        pushUiBorderRect(uiVerts_, sil.invPanel.x, sil.invPanel.y, sil.invPanel.w, sil.invPanel.h, 1.0f, kUiBorder);
        pushUiText(uiVerts_, sil.invPanel.x + 18.0f, sil.invPanel.y + 16.0f, 2.0f, "INVENTORY", kUiText);

        const bool closeHov = sil.closeBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
        pushUiRect(uiVerts_, sil.closeBtn.x, sil.closeBtn.y, sil.closeBtn.w, sil.closeBtn.h, closeHov ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, sil.closeBtn.x, sil.closeBtn.y, sil.closeBtn.w, sil.closeBtn.h, 1.0f, closeHov ? kBtnBorderHov : kUiBorder);
        pushUiText(uiVerts_, sil.closeBtn.x + 7.0f, sil.closeBtn.y + 5.0f, 1.45f, "X", kUiText);

        // Character Portrait Box (live 3D Blockbench player rendered cleanly inside!)
        pushUiRect(uiVerts_, sil.charPreviewBox.x, sil.charPreviewBox.y, sil.charPreviewBox.w, sil.charPreviewBox.h, glm::vec4{0.04f, 0.04f, 0.05f, 0.90f});
        pushUiBorderRect(uiVerts_, sil.charPreviewBox.x, sil.charPreviewBox.y, sil.charPreviewBox.w, sil.charPreviewBox.h, 1.0f, kUiBorder);
        survivalCharPreviewRect = sil.charPreviewBox;

        // Character Vitals & Controls Summary Box (top-right inside Inventory panel)
        pushUiRect(uiVerts_, sil.statsBox.x, sil.statsBox.y, sil.statsBox.w, sil.statsBox.h, glm::vec4{0.05f, 0.05f, 0.06f, 0.72f});
        pushUiBorderRect(uiVerts_, sil.statsBox.x, sil.statsBox.y, sil.statsBox.w, sil.statsBox.h, 1.0f, kUiBorder);
        const f32 sx = sil.statsBox.x + 14.0f;
        const f32 sw = sil.statsBox.w - 28.0f;
        pushUiText(uiVerts_, sx, sil.statsBox.y + 12.0f, 1.55f, "SURVIVAL STATUS", kUiText);

        auto drawStatBar = [&](f32 yPos, const char* label, f32 val, const glm::vec4& fillCol) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%s  %.0f/100", label, std::clamp(val, 0.0f, 100.0f));
            pushUiText(uiVerts_, sx, yPos, 1.25f, buf, kUiTextSub);
            const f32 by = yPos + 13.0f;
            pushUiRect(uiVerts_, sx, by, sw, 8.0f, glm::vec4{0.10f, 0.10f, 0.12f, 0.92f});
            pushUiRect(uiVerts_, sx, by, sw * std::clamp(val / 100.0f, 0.0f, 1.0f), 8.0f, fillCol);
            pushUiBorderRect(uiVerts_, sx, by, sw, 8.0f, 1.0f, kUiBorder);
        };
        drawStatBar(sil.statsBox.y + 34.0f, "HEALTH", pauseOverlay.playerHealth, glm::vec4{0.92f, 0.92f, 0.94f, 0.94f});
        drawStatBar(sil.statsBox.y + 66.0f, "HUNGER", pauseOverlay.playerHunger, glm::vec4{0.72f, 0.72f, 0.76f, 0.90f});

        char tempStat[64]{};
        std::snprintf(tempStat, sizeof(tempStat), "FEELS LIKE %.1f C (%s)", hudThermo.feelsLikeC, hudThermo.comfortLabel);
        pushUiText(uiVerts_, sx, sil.statsBox.y + 100.0f, 1.20f, tempStat, kUiTextSub);
        pushUiText(uiVerts_, sx, sil.statsBox.y + 122.0f, 1.15f, "LMB: MOVE/STACK   RMB: SPLIT/1", kUiTextSub);
        pushUiText(uiVerts_, sx, sil.statsBox.y + 138.0f, 1.15f, "SHIFT+LMB: QUICK MOVE   [E]: CLOSE", kUiTextSub);

        HotbarItem hoveredSurvItem{};
        auto drawSurvivalSlot = [&](const UiRect& r, const HotbarItem& slotItem, bool selected, int hotbarDigit) {
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, selected ? kSlotSelBg : (hov ? kBtnHov : kBtnDef));
            pushUiBorderRect(
                uiVerts_,
                r.x,
                r.y,
                r.w,
                r.h,
                selected ? 2.0f : 1.0f,
                selected ? kSlotSelBorder : (hov ? kBtnBorderHov : kUiBorder));

            if (slotItem.isTool() || slotItem.isResource()) {
                uiToolIcons_.push_back(UiToolIconDraw{
                    glm::vec2{r.x + r.w * 0.52f, r.y + r.h * 0.52f},
                    slotItem.isResource() ? 16.0f : 17.0f,
                    slotItem.tool,
                    slotItem.metal,
                    false,
                });
            } else if (slotItem.isBlock() && isScaffold(slotItem.block) && scaffoldIconModel_.handleMesh.indexCount > 0U) {
                uiToolIcons_.push_back(UiToolIconDraw{
                    glm::vec2{r.x + r.w * 0.5f, r.y + r.h * 0.52f},
                    16.0f,
                    ToolKind::None,
                    MetalType::Flint,
                    true,
                });
            } else if (slotItem.isBlock()) {
                pushUiIsometricBlockIcon(
                    uiVerts_,
                    glm::vec2{r.x + r.w * 0.5f, r.y + r.h * 0.52f},
                    15.5f,
                    slotItem.block);
            }

            if (hotbarDigit >= 1 && hotbarDigit <= 9) {
                char digit[2]{static_cast<char>('0' + hotbarDigit), '\0'};
                pushUiText(uiVerts_, r.x + 4.0f, r.y + 4.0f, 1.0f, digit, selected ? kUiText : kUiTextSub);
            }
            if ((slotItem.isBlock() || slotItem.isResource()) && slotItem.count > 0U) {
                char qtyBuf[12]{};
                std::snprintf(qtyBuf, sizeof(qtyBuf), "%u", static_cast<unsigned>(slotItem.count));
                const f32 qw = measureUiTextWidth(qtyBuf, 1.2f);
                pushUiText(uiVerts_, r.x + r.w - qw - 4.0f, r.y + r.h - 13.0f, 1.2f, qtyBuf, kUiText);
            }
            if (hov && !slotItem.isEmpty()) {
                hoveredSurvItem = slotItem;
            }
        };

        // 9x3 Backpack Grid (27 slots)
        for (i32 row = 0; row < SurvivalInventoryLayout::kBackpackRows; ++row) {
            for (i32 col = 0; col < SurvivalInventoryLayout::kCols; ++col) {
                const std::size_t idx = static_cast<std::size_t>(row * SurvivalInventoryLayout::kCols + col);
                drawSurvivalSlot(sil.backpackRect(col, row), pauseOverlay.survivalBackpack[idx], false, 0);
            }
        }
        // Subtle separator line between Backpack & Hotbar
        pushUiRect(uiVerts_, sil.gridX, sil.hotbarY - 5.0f, sil.invPanel.w - 36.0f, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.16f});
        // 9x1 Integrated Hotbar Row
        for (i32 col = 0; col < SurvivalInventoryLayout::kCols; ++col) {
            const std::size_t idx = static_cast<std::size_t>(col);
            drawSurvivalSlot(sil.hotbarRect(col), hotbar.slots[idx], idx == hotbar.selectedSlot, col + 1);
        }

        // Bottom hover name readout inside Inventory panel
        if (!hoveredSurvItem.isEmpty()) {
            const std::string hName = hoveredSurvItem.displayName();
            pushUiText(uiVerts_, sil.gridX, sil.invPanel.y + sil.invPanel.h - 20.0f, 1.30f, hName, kUiText);
        } else {
            pushUiText(uiVerts_, sil.gridX, sil.invPanel.y + sil.invPanel.h - 20.0f, 1.20f, "BACKPACK (27) + HOTBAR (9)", kUiTextSub);
        }

        // 2) Craftable Side Tab Panel (Right)
        pushUiRect(uiVerts_, sil.craftPanel.x, sil.craftPanel.y, sil.craftPanel.w, sil.craftPanel.h, kUiBg);
        pushUiBorderRect(uiVerts_, sil.craftPanel.x, sil.craftPanel.y, sil.craftPanel.w, sil.craftPanel.h, 1.0f, kUiBorder);
        pushUiText(uiVerts_, sil.craftPanel.x + 18.0f, sil.craftPanel.y + 16.0f, 2.0f, "CRAFTING", kUiText);

        auto drawCatTab = [&](const UiRect& r, const char* label, CraftCategory cat) {
            const bool active = (pauseOverlay.craftCategory == cat);
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, active ? kBtnHov : (hov ? glm::vec4{0.15f, 0.15f, 0.18f, 0.88f} : kBtnDef));
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, active ? 2.0f : 1.0f, active ? kSlotSelBorder : (hov ? kBtnBorderHov : kUiBorder));
            const f32 tw = measureUiTextWidth(label, 1.30f);
            pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + 8.0f, 1.30f, label, active ? kUiText : kUiTextSub);
        };
        drawCatTab(sil.tabAllBtn, "ALL", CraftCategory::All);
        drawCatTab(sil.tabToolsBtn, "TOOLS", CraftCategory::Tools);
        drawCatTab(sil.tabMatsBtn, "MATS", CraftCategory::Materials);

        // Filter recipes by selected category
        std::vector<std::size_t> visibleRecipeIndices;
        visibleRecipeIndices.reserve(kSurvivalRecipes.size());
        for (std::size_t ri = 0U; ri < kSurvivalRecipes.size(); ++ri) {
            if (pauseOverlay.craftCategory == CraftCategory::All ||
                kSurvivalRecipes[ri].category == pauseOverlay.craftCategory) {
                visibleRecipeIndices.push_back(ri);
            }
        }

        const std::size_t scrollStart = static_cast<std::size_t>(std::max(0, pauseOverlay.craftScroll));
        for (std::size_t slot = 0U; slot < SurvivalInventoryLayout::kMaxVisibleRecipes; ++slot) {
            const UiRect& rr = sil.recipeRows[slot];
            const std::size_t listIdx = scrollStart + slot;
            if (listIdx >= visibleRecipeIndices.size()) {
                pushUiRect(uiVerts_, rr.x, rr.y, rr.w, rr.h, glm::vec4{0.05f, 0.05f, 0.06f, 0.38f});
                pushUiBorderRect(uiVerts_, rr.x, rr.y, rr.w, rr.h, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.08f});
                continue;
            }
            const std::size_t rIdx = visibleRecipeIndices[listIdx];
            const CraftRecipe& rec = kSurvivalRecipes[rIdx];
            const bool craftable = canCraftRecipe(hotbar.slots, pauseOverlay.survivalBackpack, rec);
            const bool hov = rr.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            const bool isHoldingThis = (pauseOverlay.craftingRecipeIndex == static_cast<i32>(rIdx) &&
                                        pauseOverlay.craftingProgress01 > 0.0f);

            const glm::vec4 rowBg = isHoldingThis
                ? glm::vec4{0.16f, 0.16f, 0.19f, 0.92f}
                : (craftable ? (hov ? kBtnHov : kBtnDef) : glm::vec4{0.05f, 0.05f, 0.06f, 0.66f});
            const glm::vec4 rowBorder = isHoldingThis
                ? kSlotSelBorder
                : (craftable ? (hov ? kBtnBorderHov : glm::vec4{1.0f, 1.0f, 1.0f, 0.38f}) : glm::vec4{1.0f, 1.0f, 1.0f, 0.12f});
            pushUiRect(uiVerts_, rr.x, rr.y, rr.w, rr.h, rowBg);

            // Hold-to-Craft Loading Bar sweeping smoothly across the recipe row!
            if (isHoldingThis) {
                const f32 p = std::clamp(pauseOverlay.craftingProgress01, 0.0f, 1.0f);
                pushUiRect(uiVerts_, rr.x + 1.0f, rr.y + 1.0f, (rr.w - 2.0f) * p, rr.h - 2.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.16f});
                pushUiRect(uiVerts_, rr.x + 1.0f, rr.y + rr.h - 6.0f, (rr.w - 2.0f) * p, 5.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.92f});
            }
            pushUiBorderRect(uiVerts_, rr.x, rr.y, rr.w, rr.h, isHoldingThis ? 2.0f : 1.0f, rowBorder);

            // Output Icon Box on left of row
            const UiRect iconBox{rr.x + 8.0f, rr.y + 8.0f, 46.0f, 46.0f};
            pushUiRect(uiVerts_, iconBox.x, iconBox.y, iconBox.w, iconBox.h, glm::vec4{0.04f, 0.04f, 0.05f, 0.85f});
            pushUiBorderRect(uiVerts_, iconBox.x, iconBox.y, iconBox.w, iconBox.h, 1.0f, craftable ? kUiBorder : glm::vec4{1.0f, 1.0f, 1.0f, 0.10f});
            if (rec.output.isTool() || rec.output.isResource()) {
                uiToolIcons_.push_back(UiToolIconDraw{
                    glm::vec2{iconBox.x + iconBox.w * 0.52f, iconBox.y + iconBox.h * 0.52f},
                    rec.output.isResource() ? 15.0f : 16.5f,
                    rec.output.tool,
                    rec.output.metal,
                    false,
                });
            } else if (rec.output.isBlock() && isScaffold(rec.output.block) && scaffoldIconModel_.handleMesh.indexCount > 0U) {
                uiToolIcons_.push_back(UiToolIconDraw{
                    glm::vec2{iconBox.x + iconBox.w * 0.5f, iconBox.y + iconBox.h * 0.52f},
                    15.5f,
                    ToolKind::None,
                    MetalType::Flint,
                    true,
                });
            } else if (rec.output.isBlock()) {
                pushUiIsometricBlockIcon(
                    uiVerts_,
                    glm::vec2{iconBox.x + iconBox.w * 0.5f, iconBox.y + iconBox.h * 0.52f},
                    15.0f,
                    rec.output.block);
            }

            // Title + Duration badge
            const glm::vec4 titleCol = craftable ? kUiText : glm::vec4{0.54f, 0.54f, 0.58f, 0.82f};
            pushUiText(uiVerts_, rr.x + 62.0f, rr.y + 10.0f, 1.50f, rec.name, titleCol);

            char durBuf[24]{};
            if (isHoldingThis) {
                const int pct = static_cast<int>(std::lround(std::clamp(pauseOverlay.craftingProgress01, 0.0f, 1.0f) * 100.0f));
                std::snprintf(durBuf, sizeof(durBuf), "%d%%", pct);
            } else {
                std::snprintf(durBuf, sizeof(durBuf), "%.1FS", rec.craftDurationSec);
            }
            const f32 durW = measureUiTextWidth(durBuf, 1.25f);
            pushUiText(uiVerts_, rr.x + rr.w - durW - 10.0f, rr.y + 11.0f, 1.25f, durBuf, isHoldingThis ? kUiText : kUiTextSub);

            // Ingredients live count line
            std::string ingLine;
            for (u8 ii = 0U; ii < rec.ingredientCount; ++ii) {
                if (ii > 0U) ingLine += "   ";
                const u32 owned = countCraftIngredient(hotbar.slots, pauseOverlay.survivalBackpack, rec.ingredients[ii]);
                char part[48]{};
                std::snprintf(
                    part,
                    sizeof(part),
                    "%s %u/%u",
                    rec.ingredients[ii].label,
                    static_cast<unsigned>(owned),
                    static_cast<unsigned>(rec.ingredients[ii].count));
                ingLine += part;
            }
            const glm::vec4 ingCol = craftable
                ? glm::vec4{0.84f, 0.88f, 0.84f, 0.94f}
                : glm::vec4{0.62f, 0.56f, 0.56f, 0.82f};
            pushUiText(uiVerts_, rr.x + 62.0f, rr.y + 34.0f, 1.18f, ingLine, ingCol);
        }

        const char* craftHint = (pauseOverlay.craftingRecipeIndex >= 0 && pauseOverlay.craftingProgress01 > 0.0f)
            ? "CRAFTING... KEEP HOLDING LMB"
            : "HOLD LMB ON RECIPE TO CRAFT";
        pushUiText(uiVerts_, sil.craftPanel.x + 18.0f, sil.craftPanel.y + sil.craftPanel.h - 20.0f, 1.20f, craftHint, kUiTextSub);
    }

    // Flush HUD + Hotbar + Creative/Survival Inventory 2D UI, then render actual 3D .bbmodel tool icons
    // AND the live 3D Character Portrait cleanly inside their slots BEFORE modal overlays & cursor item!
    if (!uiToolIcons_.empty() || survivalCharPreviewRect.has_value()) {
        flushUiVerts(framebufferWidth, framebufferHeight);
        uiVerts_.clear();
        if (survivalCharPreviewRect.has_value()) {
            renderUiPlayerPreview(
                framebufferWidth,
                framebufferHeight,
                *survivalCharPreviewRect,
                pauseOverlay.mouseX,
                pauseOverlay.mouseY,
                pauseOverlay.timeSec,
                playerState.heldItem,
                playerState.backHolster,
                playerState.bodyType,
                playerState.hairStyleIdx,
                playerState.hairColor);
        }
        if (!uiToolIcons_.empty()) {
            renderUiToolIcons(framebufferWidth, framebufferHeight, uiToolIcons_);
        }
    }

    // Floating block icon attached to cursor when dragging a picked block in Creative or Survival Inventory
    if ((pauseOverlay.mode == MenuScreenMode::CreativeInventory ||
         pauseOverlay.mode == MenuScreenMode::SurvivalInventory) &&
        pauseOverlay.cursorItem.isBlock() &&
        !(isScaffold(pauseOverlay.cursorItem.block) && scaffoldIconModel_.handleMesh.indexCount > 0U) &&
        pauseOverlay.mouseX >= 0.0f) {
        pushUiIsometricBlockIcon(
            uiVerts_,
            glm::vec2{pauseOverlay.mouseX, pauseOverlay.mouseY},
            18.0f,
            pauseOverlay.cursorItem.block);
        if (pauseOverlay.mode == MenuScreenMode::SurvivalInventory && pauseOverlay.cursorItem.count > 1U) {
            char qtyBuf[12]{};
            std::snprintf(qtyBuf, sizeof(qtyBuf), "%u", static_cast<unsigned>(pauseOverlay.cursorItem.count));
            pushUiText(uiVerts_, pauseOverlay.mouseX + 10.0f, pauseOverlay.mouseY + 8.0f, 1.30f, qtyBuf, kUiText);
        }
    }

    // Build Blueprint Selection Overlay (opened via Shift + RMB on ground)
    if (pauseOverlay.mode == MenuScreenMode::BuildMenu) {
        constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.48f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};

        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            kDimBackdrop);

        const BuildMenuLayout bm = computeBuildMenuLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, bm.panel.x, bm.panel.y, bm.panel.w, bm.panel.h, kUiBg);
        pushUiBorderRect(uiVerts_, bm.panel.x, bm.panel.y, bm.panel.w, bm.panel.h, 1.0f, kUiBorder);

        pushUiText(uiVerts_, bm.panel.x + 18.0f, bm.panel.y + 18.0f, 2.0f, "BUILD BLUEPRINT", kUiText);
        const bool closeHov = bm.closeBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
        pushUiRect(uiVerts_, bm.closeBtn.x, bm.closeBtn.y, bm.closeBtn.w, bm.closeBtn.h, closeHov ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, bm.closeBtn.x, bm.closeBtn.y, bm.closeBtn.w, bm.closeBtn.h, 1.0f, closeHov ? kBtnBorderHov : kUiBorder);
        pushUiText(uiVerts_, bm.closeBtn.x + 8.0f, bm.closeBtn.y + 6.0f, 1.5f, "X", kUiText);

        for (std::size_t i = 0; i < kBlueprints.size(); ++i) {
            const BlueprintDef& def = kBlueprints[i];
            const UiRect& r = bm.items[i];
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, hov ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, hov ? kBtnBorderHov : kUiBorder);
            pushUiText(uiVerts_, r.x + 14.0f, r.y + 12.0f, 1.85f, def.name, kUiText);
            pushUiText(uiVerts_, r.x + 14.0f, r.y + 36.0f, 1.35f, def.recipeLabel, kUiTextSub);
        }

        const f32 footerY = bm.panel.y + bm.panel.h - 24.0f;
        pushUiText(
            uiVerts_,
            bm.panel.x + 18.0f,
            footerY,
            1.35f,
            "CLICK TO PLACE GHOST  /  RMB WITH MATERIALS TO BUILD  /  ESC",
            kUiTextSub);
    }

    // Schematic Editor Mode status bar & toast notifications
    if (pauseOverlay.schematicMode && !pauseOverlay.hideHud) {
        constexpr f32 kHintScale = 1.45f;
        const std::string_view hint = "SCHEMATIC EDITOR  |  [E] BLOCKS  |  [F6] SAVE  |  [F7] LOAD  |  [F8] CLEAR";
        const f32 hw = measureUiTextWidth(hint, kHintScale) + 22.0f;
        const f32 hintH = 26.0f;
        const f32 hx = (static_cast<f32>(framebufferWidth) - hw) * 0.5f;
        const f32 hy = static_cast<f32>(framebufferHeight) - 104.0f;
        pushUiRect(uiVerts_, hx, hy, hw, hintH, kUiBg);
        pushUiBorderRect(uiVerts_, hx, hy, hw, hintH, 1.0f, kUiBorder);
        pushUiText(uiVerts_, hx + 11.0f, hy + 8.0f, kHintScale, hint, kUiText);
    }
    if (!pauseOverlay.toastMessage.empty() && !pauseOverlay.hideHud) {
        constexpr f32 kToastScale = 1.65f;
        const f32 tw = measureUiTextWidth(pauseOverlay.toastMessage, kToastScale) + 26.0f;
        const f32 th = 30.0f;
        const f32 tx = (static_cast<f32>(framebufferWidth) - tw) * 0.5f;
        const f32 ty = static_cast<f32>(framebufferHeight) - (pauseOverlay.schematicMode ? 140.0f : 108.0f);
        pushUiRect(uiVerts_, tx, ty, tw, th, kUiBg);
        pushUiBorderRect(uiVerts_, tx, ty, tw, th, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.55f});
        pushUiText(uiVerts_, tx + 13.0f, ty + 9.0f, kToastScale, pauseOverlay.toastMessage, kUiText);
    }

    // Save Schematic Modal (opened via [F6] in Schematic Editor)
    if (pauseOverlay.mode == MenuScreenMode::SaveSchematic) {
        constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.52f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};

        pushUiRect(uiVerts_, 0.0f, 0.0f, static_cast<f32>(framebufferWidth), static_cast<f32>(framebufferHeight), kDimBackdrop);
        const SaveSchematicLayout sl = computeSaveSchematicLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, sl.panel.x, sl.panel.y, sl.panel.w, sl.panel.h, kUiBg);
        pushUiBorderRect(uiVerts_, sl.panel.x, sl.panel.y, sl.panel.w, sl.panel.h, 1.0f, kUiBorder);
        pushUiText(uiVerts_, sl.panel.x + 18.0f, sl.panel.y + 18.0f, 2.0f, "SAVE SCHEMATIC", kUiText);

        const bool closeHov = sl.closeBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
        pushUiRect(uiVerts_, sl.closeBtn.x, sl.closeBtn.y, sl.closeBtn.w, sl.closeBtn.h, closeHov ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, sl.closeBtn.x, sl.closeBtn.y, sl.closeBtn.w, sl.closeBtn.h, 1.0f, closeHov ? kBtnBorderHov : kUiBorder);
        pushUiText(uiVerts_, sl.closeBtn.x + 8.0f, sl.closeBtn.y + 6.0f, 1.5f, "X", kUiText);

        pushUiRect(uiVerts_, sl.inputBox.x, sl.inputBox.y, sl.inputBox.w, sl.inputBox.h, kBtnDef);
        pushUiBorderRect(uiVerts_, sl.inputBox.x, sl.inputBox.y, sl.inputBox.w, sl.inputBox.h, 1.0f, kBtnBorderHov);
        const bool blinkOn = (std::fmod(pauseOverlay.timeSec, 1.0f) < 0.55f);
        char nameBuf[96]{};
        if (pauseOverlay.schematicNameInput.empty()) {
            std::snprintf(nameBuf, sizeof(nameBuf), "TYPE NAME (E.G. HOUSE)...%s", blinkOn ? "-" : "");
            pushUiText(uiVerts_, sl.inputBox.x + 10.0f, sl.inputBox.y + 13.0f, kScaleSub, nameBuf, kUiTextSub);
        } else {
            const std::size_t nLen = std::min<std::size_t>(pauseOverlay.schematicNameInput.size(), 40U);
            std::snprintf(nameBuf, sizeof(nameBuf), "%.*s.VSCHEM%s", static_cast<int>(nLen), pauseOverlay.schematicNameInput.data(), blinkOn ? "-" : "");
            pushUiText(uiVerts_, sl.inputBox.x + 10.0f, sl.inputBox.y + 13.0f, kScaleSub, nameBuf, kUiText);
        }

        auto drawModalBtn = [&](const UiRect& r, std::string_view label) {
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, hov ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, hov ? kBtnBorderHov : kUiBorder);
            const f32 tw = measureUiTextWidth(label, 1.85f);
            pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + (r.h - 13.0f) * 0.5f, 1.85f, label, kUiText);
        };
        drawModalBtn(sl.saveBtn, "SAVE");
        drawModalBtn(sl.cancelBtn, "CANCEL");
    }

    // Load Schematic Picker (opened via [F7] in Schematic Editor OR normal gameplay!)
    if (pauseOverlay.mode == MenuScreenMode::LoadSchematic) {
        constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.52f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};

        pushUiRect(uiVerts_, 0.0f, 0.0f, static_cast<f32>(framebufferWidth), static_cast<f32>(framebufferHeight), kDimBackdrop);
        const LoadSchematicLayout ll = computeLoadSchematicLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, ll.panel.x, ll.panel.y, ll.panel.w, ll.panel.h, kUiBg);
        pushUiBorderRect(uiVerts_, ll.panel.x, ll.panel.y, ll.panel.w, ll.panel.h, 1.0f, kUiBorder);
        pushUiText(uiVerts_, ll.panel.x + 18.0f, ll.panel.y + 18.0f, 2.0f, "LOAD SCHEMATIC", kUiText);

        const bool closeHov = ll.closeBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
        pushUiRect(uiVerts_, ll.closeBtn.x, ll.closeBtn.y, ll.closeBtn.w, ll.closeBtn.h, closeHov ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, ll.closeBtn.x, ll.closeBtn.y, ll.closeBtn.w, ll.closeBtn.h, 1.0f, closeHov ? kBtnBorderHov : kUiBorder);
        pushUiText(uiVerts_, ll.closeBtn.x + 8.0f, ll.closeBtn.y + 6.0f, 1.5f, "X", kUiText);

        if (pauseOverlay.schematicFiles.empty()) {
            pushUiText(uiVerts_, ll.panel.x + 18.0f, ll.panel.y + 72.0f, kScaleSub, "NO .VSCHEM FILES IN SCHEMATICS/", kUiTextSub);
            pushUiText(uiVerts_, ll.panel.x + 18.0f, ll.panel.y + 98.0f, 1.35f, "BUILD IN SCHEMATIC MODE AND PRESS F6 TO SAVE", kUiTextSub);
        } else {
            const std::size_t count = std::min(pauseOverlay.schematicFiles.size(), LoadSchematicLayout::kMaxVisible);
            for (std::size_t i = 0; i < count; ++i) {
                const UiRect& r = ll.rows[i];
                const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
                pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, hov ? kBtnHov : kBtnDef);
                pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, hov ? kBtnBorderHov : kUiBorder);
                pushUiText(uiVerts_, r.x + 14.0f, r.y + 13.0f, 1.75f, pauseOverlay.schematicFiles[i], kUiText);
            }
        }
        pushUiText(uiVerts_, ll.panel.x + 18.0f, ll.panel.y + ll.panel.h - 24.0f, 1.35f, "CLICK SCHEMATIC TO PASTE IN WORLD  /  ESC CLOSE", kUiTextSub);
    }

    // Top-Down Architect Toolbar Overlay ([M] mode): Tool selector + Reroll + Delete + Undo/Redo + Bottom Guide
    if (pauseOverlay.mode == MenuScreenMode::None && pauseOverlay.topDownArchitectActive) {
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.84f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.94f};
        constexpr glm::vec4 kBtnSel{0.28f, 0.28f, 0.32f, 0.96f};
        constexpr glm::vec4 kBtnBorderSel{1.0f, 1.0f, 1.0f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};

        const ArchitectToolbarLayout tb = computeArchitectToolbarLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, tb.bar.x, tb.bar.y, tb.bar.w, tb.bar.h, kUiBg);
        pushUiBorderRect(uiVerts_, tb.bar.x, tb.bar.y, tb.bar.w, tb.bar.h, 1.0f, kUiBorder);

        auto drawToolBtn = [&](const UiRect& r, std::string_view label, bool selected, bool enabled) {
            const bool hov = enabled && r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            const glm::vec4 bg = selected ? kBtnSel : (hov ? kBtnHov : kBtnDef);
            const glm::vec4 bd = selected ? kBtnBorderSel : (hov ? kBtnBorderHov : kUiBorder);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, bg);
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, selected ? 2.0f : 1.0f, bd);
            constexpr f32 kSc = 1.45f;
            const f32 tw = measureUiTextWidth(label, kSc);
            const f32 th = 7.0f * kSc;
            pushUiText(
                uiVerts_,
                r.x + (r.w - tw) * 0.5f,
                r.y + (r.h - th) * 0.5f,
                kSc,
                label,
                enabled ? kUiText : glm::vec4{0.52f, 0.52f, 0.54f, 0.65f});
        };

        drawToolBtn(tb.castleBtn,   "1 CASTLE",   pauseOverlay.activeArchitectTool == StructureKind::MedievalCastle, true);
        drawToolBtn(tb.farmlandBtn, "2 FARMLAND", pauseOverlay.activeArchitectTool == StructureKind::Farmland, true);
        drawToolBtn(tb.villageBtn,  "3 VILLAGE",  pauseOverlay.activeArchitectTool == StructureKind::MedievalVillage, true);
        drawToolBtn(tb.rerollBtn,   "REROLL R",   false, pauseOverlay.hasSelectedStroke);
        drawToolBtn(tb.deleteBtn,   "DEL ZONE",   false, pauseOverlay.hasSelectedStroke);
        drawToolBtn(tb.undoBtn,     "UNDO",       false, pauseOverlay.activeStrokeCount > 0U);
        drawToolBtn(tb.redoBtn,     "REDO",       false, true);
        drawToolBtn(tb.exitBtn,     "EXIT M",     false, true);

        // Clean bottom control strip
        const char* guide =
            "ARCHITECT MODE: LMB MARK NODE / DRAG HANDLE  |  CLICK #1 CLOSE LOOP  |  RMB/ENTER BUILD  |  WASD PAN  |  WHEEL ZOOM";
        const f32 gw = measureUiTextWidth(guide, 1.35f);
        const f32 gPadX = 16.0f;
        const f32 gh = 28.0f;
        const f32 gx = cx - (gw + gPadX * 2.0f) * 0.5f;
        const f32 gy = static_cast<f32>(framebufferHeight) - gh - 14.0f;
        pushUiRect(uiVerts_, gx, gy, gw + gPadX * 2.0f, gh, kUiBg);
        pushUiBorderRect(uiVerts_, gx, gy, gw + gPadX * 2.0f, gh, 1.0f, kUiBorder);
        pushUiText(uiVerts_, gx + gPadX, gy + 9.0f, 1.35f, guide, kUiTextSub);
    }

    // Hold-[R] 7-Way Radial Placement Mode Wheel (Full / Slab / Wall / Pillar / Vert Slab / Stair / Roof)
    if (pauseOverlay.mode == MenuScreenMode::None &&
        pauseOverlay.radialWheelOpen &&
        isSolidBlock(pauseOverlay.radialWheelBlock)) {
        constexpr f32 kPi = 3.14159265359f;
        constexpr f32 kStep = (2.0f * kPi) / static_cast<f32>(kPlacementModeCount);
        constexpr f32 kHalfSector = kStep * 0.5f;
        constexpr f32 kGap = 0.028f;
        constexpr f32 kInnerR = 58.0f;
        constexpr f32 kOuterR = 176.0f;
        constexpr f32 kHoverBoost = 8.0f;
        constexpr glm::vec4 kWheelDim{0.01f, 0.01f, 0.02f, 0.30f};
        constexpr glm::vec4 kWedgeDef{0.04f, 0.04f, 0.06f, 0.84f};
        constexpr glm::vec4 kWedgeCur{0.10f, 0.10f, 0.13f, 0.88f};
        constexpr glm::vec4 kWedgeHov{0.22f, 0.22f, 0.25f, 0.94f};
        constexpr glm::vec4 kBorderHov{1.0f, 1.0f, 1.0f, 0.94f};
        constexpr glm::vec4 kBorderCur{1.0f, 1.0f, 1.0f, 0.56f};

        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            kWheelDim);

        const glm::vec2 wheelCenter{cx, cy};
        const i32 activeMode = blockPlacementModeIndex(pauseOverlay.radialWheelBlock);
        const BlockId baseMat = baseBlock(pauseOverlay.radialWheelBlock);

        struct RadialOption {
            const char* label;
            BlockId previewBlock;
        };
        const std::array<RadialOption, 7> options{{
            {"FULL",      baseMat},
            {"SLAB",      makeSlab(baseMat)},
            {"WALL",      makeWall(baseMat, false)},
            {"PILLAR",    makePillar(baseMat)},
            {"VERT SLAB", makeVertSlab(baseMat, BlockShape::VertSlabNorth)},
            {"STAIR",     makeStair(baseMat, BlockShape::StairNorth)},
            {"ROOF",      makeRoof(baseMat, BlockShape::RoofNorth)},
        }};

        for (i32 i = 0; i < kPlacementModeCount; ++i) {
            const RadialOption& opt = options[static_cast<std::size_t>(i)];
            const f32 centerAng = -kPi * 0.5f + static_cast<f32>(i) * kStep;
            const bool hovered = (pauseOverlay.radialWheelHovered == i);
            const bool current = (activeMode == i);
            const f32 a0 = centerAng - kHalfSector + kGap;
            const f32 a1 = centerAng + kHalfSector - kGap;
            const f32 rOut = kOuterR + (hovered ? kHoverBoost : 0.0f);
            const glm::vec4 fill = hovered ? kWedgeHov : (current ? kWedgeCur : kWedgeDef);
            const glm::vec4 bdr = hovered ? kBorderHov : (current ? kBorderCur : kUiBorder);
            pushUiAnnularWedge(uiVerts_, wheelCenter, kInnerR, rOut, a0, a1, 12, fill, bdr, hovered ? 2.0f : 1.15f);

            const f32 iconR = (kInnerR + rOut) * 0.52f;
            const glm::vec2 slotPos = wheelCenter + glm::vec2{std::cos(centerAng), std::sin(centerAng)} * iconR;
            pushUiIsometricBlockIcon(uiVerts_, slotPos + glm::vec2{0.0f, -8.0f}, hovered ? 17.5f : 15.5f, opt.previewBlock);

            constexpr f32 kLblScale = 1.25f;
            const f32 lw = measureUiTextWidth(opt.label, kLblScale);
            pushUiText(
                uiVerts_,
                slotPos.x - lw * 0.5f,
                slotPos.y + 15.0f,
                kLblScale,
                opt.label,
                hovered ? kUiText : kUiTextSub);
        }

        // Center hub circle with active/hovered mode title and directional pointer
        const i32 shownIdx = (pauseOverlay.radialWheelHovered >= 0 && pauseOverlay.radialWheelHovered < kPlacementModeCount)
            ? pauseOverlay.radialWheelHovered
            : activeMode;
        pushUiCircle(uiVerts_, wheelCenter, kInnerR - 7.0f, 28, kUiBg, kUiBorder, 1.5f);

        const glm::vec2 off = pauseOverlay.radialCursorOffset;
        const f32 offLen = std::sqrt(off.x * off.x + off.y * off.y);
        if (offLen > 6.0f) {
            const f32 clampLen = std::min(offLen, kInnerR - 12.0f);
            const glm::vec2 dir = off / offLen;
            const glm::vec2 tip = wheelCenter + dir * clampLen;
            pushUiThickSegment(uiVerts_, wheelCenter, tip, 2.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.72f});
            pushUiCircle(uiVerts_, tip, 3.8f, 10, kUiText, kUiText, 0.0f);
        }

        const char* hubTitle = options[static_cast<std::size_t>(shownIdx)].label;
        constexpr f32 kHubScale = 1.35f;
        const f32 hw = measureUiTextWidth(hubTitle, kHubScale);
        pushUiText(uiVerts_, wheelCenter.x - hw * 0.5f, wheelCenter.y - 5.0f, kHubScale, hubTitle, kUiText);

        // Concise monochrome instruction pill below wheel
        const std::string_view hint = "MOVE MOUSE TO SELECT SHAPE  |  RELEASE [R] TO APPLY";
        constexpr f32 kHintScale = 1.35f;
        const f32 tw = measureUiTextWidth(hint, kHintScale) + 22.0f;
        const f32 th = 26.0f;
        const f32 tx = cx - tw * 0.5f;
        const f32 ty = cy + kOuterR + 24.0f;
        pushUiRect(uiVerts_, tx, ty, tw, th, kUiBg);
        pushUiBorderRect(uiVerts_, tx, ty, tw, th, 1.0f, kUiBorder);
        pushUiText(uiVerts_, tx + 11.0f, ty + 8.0f, kHintScale, hint, kUiTextSub);
    }

    auto drawCheckerSwatch = [&](f32 sx, f32 sy, f32 sw, f32 sh) {
        constexpr glm::vec4 kChkA{0.82f, 0.82f, 0.86f, 0.95f};
        constexpr glm::vec4 kChkB{0.34f, 0.34f, 0.38f, 0.95f};
        constexpr i32 kCols = 4;
        constexpr i32 kRows = 3;
        const f32 cw = sw / static_cast<f32>(kCols);
        const f32 ch = sh / static_cast<f32>(kRows);
        for (i32 r = 0; r < kRows; ++r) {
            for (i32 c = 0; c < kCols; ++c) {
                pushUiRect(
                    uiVerts_,
                    sx + static_cast<f32>(c) * cw,
                    sy + static_cast<f32>(r) * ch,
                    cw + 0.5f,
                    ch + 0.5f,
                    ((r + c) % 2 == 0) ? kChkA : kChkB);
            }
        }
        // Subtle crisp red-white diagonal erase slash across checkerboard
        pushUiThickSegment(
            uiVerts_,
            glm::vec2{sx + 3.0f, sy + sh - 3.0f},
            glm::vec2{sx + sw - 3.0f, sy + 3.0f},
            1.8f,
            glm::vec4{0.92f, 0.24f, 0.24f, 0.92f});
    };

    // Active Paintbrush compact HUD badge above hotbar (shows live swatch, opacity, mode & [R] shortcut)
    if (pauseOverlay.mode == MenuScreenMode::None &&
        !pauseOverlay.hideHud &&
        !pauseOverlay.paintMenuOpen &&
        !pauseOverlay.radialWheelOpen &&
        !pauseOverlay.worldMapOpen &&
        !pauseOverlay.topDownArchitectActive &&
        playerState.heldItem.isTool() &&
        playerState.heldItem.tool == ToolKind::Paintbrush) {
        const std::size_t colIdx = static_cast<std::size_t>(
            std::clamp(pauseOverlay.paintColorIndex, 0, static_cast<i32>(kPaintPaletteCount) - 1));
        const PaintSwatch& sw = kPaintPalette[colIdx];
        const f32 op = std::clamp(pauseOverlay.paintOpacity, 0.10f, 1.0f);
        const i32 opPct = static_cast<i32>(std::lround(op * 100.0f));
        char brushHud[144]{};
        if (sw.isEraser()) {
            std::snprintf(
                brushHud,
                sizeof(brushHud),
                "%s  |  SIZE: %s  |  [R] PALETTE",
                sw.name,
                paintBrushModeName(pauseOverlay.paintBrushMode));
        } else {
            std::snprintf(
                brushHud,
                sizeof(brushHud),
                "%s %d%%  |  SIZE: %s  |  [R] PALETTE",
                sw.name,
                opPct,
                paintBrushModeName(pauseOverlay.paintBrushMode));
        }
        constexpr f32 kBScale = 1.35f;
        const f32 txtW = measureUiTextWidth(brushHud, kBScale);
        constexpr f32 kSwBox = 16.0f;
        const f32 pillW = txtW + kSwBox + 30.0f;
        constexpr f32 kPillH = 26.0f;
        const HotbarLayout hb = computeHotbarLayout(framebufferWidth, framebufferHeight);
        const f32 px = cx - pillW * 0.5f;
        const f32 py = hb.bar.y - kPillH - 36.0f;
        pushUiRect(uiVerts_, px, py, pillW, kPillH, kUiBg);
        pushUiBorderRect(uiVerts_, px, py, pillW, kPillH, 1.0f, kUiBorder);
        const f32 sx = px + 8.0f;
        const f32 sy = py + (kPillH - kSwBox) * 0.5f;
        if (sw.isEraser()) {
            drawCheckerSwatch(sx, sy, kSwBox, kSwBox);
        } else {
            if (op < 0.99f) {
                drawCheckerSwatch(sx, sy, kSwBox, kSwBox);
            }
            const glm::vec4 c = sw.toVec4();
            pushUiRect(uiVerts_, sx, sy, kSwBox, kSwBox, glm::vec4{c.r, c.g, c.b, op});
        }
        pushUiBorderRect(uiVerts_, sx, sy, kSwBox, kSwBox, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.55f});
        pushUiText(uiVerts_, sx + kSwBox + 9.0f, py + 8.0f, kBScale, brushHud, kUiText);
    }

    // [R] Paintbrush Size, Opacity & Color Palette Studio Overlay (unified monochrome theme)
    if (pauseOverlay.mode == MenuScreenMode::None && pauseOverlay.paintMenuOpen) {
        constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.42f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnAct{0.26f, 0.26f, 0.30f, 0.96f};
        constexpr glm::vec4 kBdrAct{1.0f, 1.0f, 1.0f, 0.92f};

        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            kDimBackdrop);

        const PaintMenuLayout pm = computePaintMenuLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, pm.panel.x, pm.panel.y, pm.panel.w, pm.panel.h, kUiBg);
        pushUiBorderRect(uiVerts_, pm.panel.x, pm.panel.y, pm.panel.w, pm.panel.h, 1.2f, kUiBorder);

        pushUiText(uiVerts_, pm.panel.x + 18.0f, pm.panel.y + 15.0f, 1.75f, "PAINTBRUSH PALETTE", kUiText);

        // Close [X] button
        const bool closeHov = pm.closeBtn.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
        pushUiRect(uiVerts_, pm.closeBtn.x, pm.closeBtn.y, pm.closeBtn.w, pm.closeBtn.h, closeHov ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, pm.closeBtn.x, pm.closeBtn.y, pm.closeBtn.w, pm.closeBtn.h, 1.0f, closeHov ? kBdrAct : kUiBorder);
        const f32 xw = measureUiTextWidth("X", 1.5f);
        pushUiText(uiVerts_, pm.closeBtn.x + (pm.closeBtn.w - xw) * 0.5f, pm.closeBtn.y + 6.0f, 1.5f, "X", kUiText);

        // Section 1: Brush Size selector (1 PX / 2 PX / 4 PX / FACE / BLOCK)
        pushUiText(uiVerts_, pm.panel.x + 18.0f, pm.panel.y + 44.0f, 1.25f, "BRUSH SIZE", kUiTextSub);
        for (i32 i = 0; i < kPaintBrushModeCount; ++i) {
            const UiRect& r = pm.sizeBtns[static_cast<std::size_t>(i)];
            const bool active = (static_cast<i32>(pauseOverlay.paintBrushMode) == i);
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, active ? kBtnAct : (hov ? kBtnHov : kBtnDef));
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, active ? 1.6f : 1.0f, active ? kBdrAct : (hov ? kBdrAct : kUiBorder));
            const char* lbl = paintBrushModeName(static_cast<PaintBrushMode>(i));
            const f32 lw = measureUiTextWidth(lbl, 1.40f);
            pushUiText(uiVerts_, r.x + (r.w - lw) * 0.5f, r.y + 10.0f, 1.40f, lbl, (active || hov) ? kUiText : kUiTextSub);
        }

        // Section 2: Opacity Slider (10% .. 100%, lets underlying block texture shine through!)
        const f32 op = std::clamp(pauseOverlay.paintOpacity, 0.10f, 1.0f);
        const i32 opPct = static_cast<i32>(std::lround(op * 100.0f));
        char opLbl[48]{};
        std::snprintf(opLbl, sizeof(opLbl), "OPACITY: %d%%", opPct);
        pushUiText(uiVerts_, pm.panel.x + 18.0f, pm.panel.y + 104.0f, 1.25f, opLbl, kUiText);
        {
            const UiRect& tr = pm.opacityTrack;
            const f32 frac = std::clamp((op - 0.10f) / 0.90f, 0.0f, 1.0f);
            const bool trHov = tr.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, tr.x, tr.y + 5.0f, tr.w, 8.0f, kBtnDef);
            pushUiRect(uiVerts_, tr.x, tr.y + 5.0f, tr.w * frac, 8.0f, glm::vec4{0.84f, 0.84f, 0.88f, 0.90f});
            pushUiBorderRect(uiVerts_, tr.x, tr.y + 5.0f, tr.w, 8.0f, 1.0f, trHov ? kBdrAct : kUiBorder);
            const f32 knobX = tr.x + tr.w * frac - 6.0f;
            pushUiRect(uiVerts_, knobX, tr.y + 1.0f, 12.0f, 16.0f, kUiText);
            pushUiBorderRect(uiVerts_, knobX, tr.y + 1.0f, 12.0f, 16.0f, 1.0f, glm::vec4{0.05f, 0.05f, 0.07f, 0.92f});
        }

        // Section 3: 32-Swatch Color Palette (Index 0 = Transparent Eraser)
        pushUiText(uiVerts_, pm.panel.x + 18.0f, pm.panel.y + 150.0f, 1.25f, "COLOR PALETTE  (FIRST SWATCH = CLEAR / ERASE)", kUiTextSub);
        const i32 selColorIdx = std::clamp(pauseOverlay.paintColorIndex, 0, static_cast<i32>(kPaintPaletteCount) - 1);
        i32 hoveredSwatch = -1;
        for (std::size_t i = 0U; i < kPaintPaletteCount; ++i) {
            const UiRect& r = pm.colorSwatches[i];
            const PaintSwatch& sw = kPaintPalette[i];
            const bool active = (static_cast<i32>(i) == selColorIdx);
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            if (hov) {
                hoveredSwatch = static_cast<i32>(i);
            }
            if (sw.isEraser()) {
                drawCheckerSwatch(r.x + 2.0f, r.y + 2.0f, r.w - 4.0f, r.h - 4.0f);
            } else {
                pushUiRect(uiVerts_, r.x + 2.0f, r.y + 2.0f, r.w - 4.0f, r.h - 4.0f, sw.toVec4());
            }
            pushUiBorderRect(
                uiVerts_,
                r.x,
                r.y,
                r.w,
                r.h,
                active ? 2.4f : (hov ? 1.8f : 1.0f),
                active ? kBdrAct : (hov ? glm::vec4{1.0f, 1.0f, 1.0f, 0.72f} : kUiBorder));
        }

        // Footer: Live translucent preview swatch (over checkerboard!) + name + controls guide
        const std::size_t shownIdx = static_cast<std::size_t>((hoveredSwatch >= 0) ? hoveredSwatch : selColorIdx);
        const PaintSwatch& shownSw = kPaintPalette[shownIdx];
        const f32 footY = pm.panel.y + pm.panel.h - 46.0f;
        const f32 swBox = 24.0f;
        if (shownSw.isEraser()) {
            drawCheckerSwatch(pm.panel.x + 18.0f, footY + 4.0f, swBox, swBox);
        } else {
            if (op < 0.99f) {
                drawCheckerSwatch(pm.panel.x + 18.0f, footY + 4.0f, swBox, swBox);
            }
            const glm::vec4 c = shownSw.toVec4();
            pushUiRect(uiVerts_, pm.panel.x + 18.0f, footY + 4.0f, swBox, swBox, glm::vec4{c.r, c.g, c.b, op});
        }
        pushUiBorderRect(uiVerts_, pm.panel.x + 18.0f, footY + 4.0f, swBox, swBox, 1.2f, kBdrAct);

        char footTitle[112]{};
        if (shownSw.isEraser()) {
            std::snprintf(
                footTitle,
                sizeof(footTitle),
                "%s  |  SIZE: %s",
                shownSw.name,
                paintBrushModeName(pauseOverlay.paintBrushMode));
        } else {
            std::snprintf(
                footTitle,
                sizeof(footTitle),
                "%s  (%d%%)  |  SIZE: %s",
                shownSw.name,
                opPct,
                paintBrushModeName(pauseOverlay.paintBrushMode));
        }
        pushUiText(uiVerts_, pm.panel.x + 52.0f, footY + 4.0f, 1.40f, footTitle, kUiText);
        pushUiText(
            uiVerts_,
            pm.panel.x + 52.0f,
            footY + 21.0f,
            1.15f,
            "LMB: PAINT/ERASE  |  RMB: PICK COLOR  |  [R] OR ESC: CLOSE",
            kUiTextSub);
    }

    // Pause Overlay (when ESC is pressed during gameplay)
    if (pauseOverlay.mode == MenuScreenMode::Paused) {
        constexpr glm::vec4 kDimBackdrop{0.01f, 0.01f, 0.02f, 0.56f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};

        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            kDimBackdrop);

        const PauseMenuLayout layout = computePauseMenuLayout(framebufferWidth, framebufferHeight);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        constexpr f32 kTitleScale = 2.5f;
        const std::string_view title = "PAUSED";
        const f32 titleW = measureUiTextWidth(title, kTitleScale);
        pushUiText(uiVerts_, p.x + (p.w - titleW) * 0.5f, p.y + 32.0f, kTitleScale, title, kUiText);

        auto drawPauseBtn = [&](const UiRect& r, std::string_view label) {
            const bool hovered = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, hovered ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, hovered ? kBtnBorderHov : kUiBorder);
            constexpr f32 kScale = 2.0f;
            const f32 tw = measureUiTextWidth(label, kScale);
            const f32 th = 7.0f * kScale;
            pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, kScale, label, kUiText);
        };

        drawPauseBtn(layout.resumeBtn, "RESUME");
        drawPauseBtn(layout.optionsBtn, "OPTIONS");
        drawPauseBtn(layout.mainMenuBtn, pauseOverlay.hasSavedWorld ? "SAVE & MAIN MENU" : "MAIN MENU");
        drawPauseBtn(layout.exitBtn, "EXIT");
    }

    // Live Graphics Options Overlay (when ESC -> OPTIONS is open over the live 3D world!)
    if (pauseOverlay.mode == MenuScreenMode::Options) {
        drawOptionsMenuPanel(framebufferWidth, framebufferHeight, pauseOverlay, true);
    }

    // Survival Death & Respawn Overlay
    if (pauseOverlay.mode == MenuScreenMode::DeadRespawn) {
        constexpr glm::vec4 kDeathDim{0.08f, 0.01f, 0.01f, 0.62f};
        constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.84f};
        constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.94f};
        constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.72f};

        pushUiRect(uiVerts_, 0.0f, 0.0f, static_cast<f32>(framebufferWidth), static_cast<f32>(framebufferHeight), kDeathDim);
        const RespawnOverlayLayout rl = computeRespawnOverlayLayout(framebufferWidth, framebufferHeight);
        pushUiRect(uiVerts_, rl.panel.x, rl.panel.y, rl.panel.w, rl.panel.h, kUiBg);
        pushUiBorderRect(uiVerts_, rl.panel.x, rl.panel.y, rl.panel.w, rl.panel.h, 1.0f, kUiBorder);

        const std::string_view diedTitle = "YOU DIED";
        pushUiText(uiVerts_, rl.panel.x + (rl.panel.w - measureUiTextWidth(diedTitle, 2.6f)) * 0.5f, rl.panel.y + 28.0f, 2.6f, diedTitle, kUiText);

        const std::string_view reasonStr = (pauseOverlay.deathReason != nullptr) ? pauseOverlay.deathReason : "SURVIVAL ENDED";
        pushUiText(uiVerts_, rl.panel.x + (rl.panel.w - measureUiTextWidth(reasonStr, 1.35f)) * 0.5f, rl.panel.y + 70.0f, 1.35f, reasonStr, kUiTextSub);

        auto drawDeathBtn = [&](const UiRect& r, std::string_view label) {
            const bool hov = r.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, hov ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, hov ? kBtnBorderHov : kUiBorder);
            const f32 tw = measureUiTextWidth(label, 1.85f);
            pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + (r.h - 13.0f) * 0.5f, 1.85f, label, kUiText);
        };
        drawDeathBtn(rl.respawnBtn, "RESPAWN");
        drawDeathBtn(rl.mainMenuBtn, pauseOverlay.hasSavedWorld ? "SAVE & MAIN MENU" : "MAIN MENU");
    }

    // In-Game Monochrome Command Console ([/] or [Enter]) + recent command log
    if (pauseOverlay.mode == MenuScreenMode::None &&
        (pauseOverlay.consoleOpen || (!pauseOverlay.consoleLog.empty() && pauseOverlay.consoleLogVisibleSec > 0.05f))) {
        constexpr f32 kConW = 540.0f;
        constexpr f32 kInputH = 30.0f;
        const f32 conX = 16.0f;
        const f32 inputY = static_cast<f32>(framebufferHeight) - 118.0f;

        // Recent console log lines above the input bar
        if (!pauseOverlay.consoleLog.empty()) {
            const f32 lineH = 18.0f;
            const std::size_t maxLines = pauseOverlay.consoleOpen ? 6U : 3U;
            const std::size_t count = std::min(pauseOverlay.consoleLog.size(), maxLines);
            const f32 logH = static_cast<f32>(count) * lineH + 10.0f;
            const f32 logY = inputY - logH - 6.0f;
            const f32 fade = pauseOverlay.consoleOpen
                ? 1.0f
                : std::clamp(pauseOverlay.consoleLogVisibleSec / 1.5f, 0.0f, 1.0f);
            pushUiRect(uiVerts_, conX, logY, kConW, logH, glm::vec4{kUiBg.r, kUiBg.g, kUiBg.b, kUiBg.a * fade});
            pushUiBorderRect(uiVerts_, conX, logY, kConW, logH, 1.0f, glm::vec4{kUiBorder.r, kUiBorder.g, kUiBorder.b, kUiBorder.a * fade});
            const std::size_t startI = pauseOverlay.consoleLog.size() - count;
            for (std::size_t i = 0U; i < count; ++i) {
                pushUiText(
                    uiVerts_,
                    conX + 8.0f,
                    logY + 6.0f + static_cast<f32>(i) * lineH,
                    1.15f,
                    pauseOverlay.consoleLog[startI + i],
                    glm::vec4{kUiText.r, kUiText.g, kUiText.b, kUiText.a * fade});
            }
        }

        // Active command input box
        if (pauseOverlay.consoleOpen) {
            pushUiRect(uiVerts_, conX, inputY, kConW, kInputH, kUiBg);
            pushUiBorderRect(uiVerts_, conX, inputY, kConW, kInputH, 1.2f, glm::vec4{1.0f, 1.0f, 1.0f, 0.56f});
            const bool blinkOn = (std::fmod(pauseOverlay.timeSec, 0.9f) < 0.5f);
            char cmdLine[128]{};
            std::snprintf(
                cmdLine,
                sizeof(cmdLine),
                "> %.*s%s",
                static_cast<int>(std::min<std::size_t>(pauseOverlay.consoleInput.size(), 96U)),
                pauseOverlay.consoleInput.data(),
                blinkOn ? "_" : "");
            pushUiText(uiVerts_, conX + 8.0f, inputY + 8.0f, 1.35f, cmdLine, kUiText);
            pushUiText(
                uiVerts_,
                conX + 4.0f,
                inputY + kInputH + 5.0f,
                1.05f,
                "ENTER: RUN   TAB: AUTOCOMPLETE   ESC: CLOSE   EX: summon skeleton_warrior",
                kUiTextSub);
        }
    }

    flushUiVerts(framebufferWidth, framebufferHeight);

    // Fullscreen Monochrome World Map Overlay ([M])
    if (pauseOverlay.mode == MenuScreenMode::None && pauseOverlay.worldMapOpen) {
        const f32 fbW = static_cast<f32>(framebufferWidth);
        const f32 fbH = static_cast<f32>(framebufferHeight);
        const f32 mapSize = std::clamp(std::min(fbW - 100.0f, fbH - 130.0f), 260.0f, 680.0f);
        const f32 pad = 16.0f;
        const f32 headerH = 34.0f;
        const f32 footerH = 26.0f;
        const f32 panelW = mapSize + pad * 2.0f;
        const f32 panelH = mapSize + headerH + footerH + pad * 2.0f;
        const f32 panelX = std::floor((fbW - panelW) * 0.5f);
        const f32 panelY = std::floor((fbH - panelH) * 0.5f);
        const f32 mapX = panelX + pad;
        const f32 mapY = panelY + pad + headerH;

        // 1) Backdrop dim + outer monochrome panel
        uiVerts_.clear();
        pushUiRect(uiVerts_, 0.0f, 0.0f, fbW, fbH, glm::vec4{0.0f, 0.0f, 0.0f, 0.42f});
        pushUiRect(uiVerts_, panelX, panelY, panelW, panelH, kUiBg);
        pushUiBorderRect(uiVerts_, panelX, panelY, panelW, panelH, 1.0f, kUiBorder);
        pushUiRect(uiVerts_, mapX, mapY, mapSize, mapSize, glm::vec4{0.04f, 0.05f, 0.06f, 0.96f});
        flushUiVerts(framebufferWidth, framebufferHeight);

        // 2) Upload & render terrain hillshade texture if ready
        const i32 cells = pauseOverlay.worldMapCells;
        const std::size_t expectedPx = (cells > 0)
            ? static_cast<std::size_t>(cells) * static_cast<std::size_t>(cells)
            : 0U;
        if (cells > 0 && pauseOverlay.worldMapColors.size() == expectedPx) {
            if (worldMapTex_.id() == 0U || worldMapTexCells_ != cells) {
                worldMapTex_ = gl::createTexture(GL_TEXTURE_2D);
                glTextureStorage2D(worldMapTex_.id(), 1, GL_RGBA8, cells, cells);
                glTextureParameteri(worldMapTex_.id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTextureParameteri(worldMapTex_.id(), GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glTextureParameteri(worldMapTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTextureParameteri(worldMapTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                worldMapTexCells_ = cells;
                worldMapUploadedData_ = nullptr;
            }
            const bool needsUpload =
                (worldMapUploadedData_ != pauseOverlay.worldMapColors.data()) ||
                (worldMapUploadedOrigin_ != pauseOverlay.worldMapOriginXZ) ||
                (worldMapUploadedBpc_ != pauseOverlay.worldMapBlocksPerCell);
            if (needsUpload) {
                worldMapRgbaScratch_.resize(expectedPx * 4U);
                for (std::size_t i = 0U; i < expectedPx; ++i) {
                    const glm::vec4& c = pauseOverlay.worldMapColors[i];
                    worldMapRgbaScratch_[i * 4U + 0U] = static_cast<u8>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
                    worldMapRgbaScratch_[i * 4U + 1U] = static_cast<u8>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
                    worldMapRgbaScratch_[i * 4U + 2U] = static_cast<u8>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
                    worldMapRgbaScratch_[i * 4U + 3U] = 255U;
                }
                glTextureSubImage2D(
                    worldMapTex_.id(),
                    0,
                    0,
                    0,
                    cells,
                    cells,
                    GL_RGBA,
                    GL_UNSIGNED_BYTE,
                    worldMapRgbaScratch_.data());
                worldMapUploadedData_ = pauseOverlay.worldMapColors.data();
                worldMapUploadedOrigin_ = pauseOverlay.worldMapOriginXZ;
                worldMapUploadedBpc_ = pauseOverlay.worldMapBlocksPerCell;
            }

            uiVerts_.clear();
            pushUiTexturedQuad(
                uiVerts_,
                glm::vec2{mapX, mapY},
                glm::vec2{mapX + mapSize, mapY},
                glm::vec2{mapX + mapSize, mapY + mapSize},
                glm::vec2{mapX, mapY + mapSize},
                glm::vec2{0.0f, 0.0f},
                glm::vec2{1.0f, 0.0f},
                glm::vec2{1.0f, 1.0f},
                glm::vec2{0.0f, 1.0f},
                glm::vec4{1.0f, 1.0f, 1.0f, 1.0f});
            flushUiVerts(framebufferWidth, framebufferHeight, worldMapTex_.id());
        }

        // 3) Crisp map frame, subtle grid, compass labels, player heading marker, header & footer
        uiVerts_.clear();
        pushUiBorderRect(uiVerts_, mapX, mapY, mapSize, mapSize, 1.0f, kUiBorder);

        // Subtle 4x4 grid lines over the map
        const glm::vec4 gridCol{1.0f, 1.0f, 1.0f, 0.10f};
        for (i32 g = 1; g < 4; ++g) {
            const f32 frac = static_cast<f32>(g) * 0.25f;
            pushUiRect(uiVerts_, mapX + mapSize * frac, mapY, 1.0f, mapSize, gridCol);
            pushUiRect(uiVerts_, mapX, mapY + mapSize * frac, mapSize, 1.0f, gridCol);
        }

        // Cardinal compass labels inside map rim
        pushUiText(uiVerts_, mapX + mapSize * 0.5f - 4.0f, mapY + 6.0f, 1.35f, "N", kUiText);
        pushUiText(uiVerts_, mapX + mapSize * 0.5f - 4.0f, mapY + mapSize - 16.0f, 1.35f, "S", kUiTextSub);
        pushUiText(uiVerts_, mapX + 7.0f, mapY + mapSize * 0.5f - 5.0f, 1.35f, "W", kUiTextSub);
        pushUiText(uiVerts_, mapX + mapSize - 15.0f, mapY + mapSize * 0.5f - 5.0f, 1.35f, "E", kUiTextSub);

        // Player position & look direction arrow (+X right, +Z down)
        if (cells > 0 && pauseOverlay.worldMapBlocksPerCell > 0.0f) {
            const f32 spanMeters = static_cast<f32>(cells) * pauseOverlay.worldMapBlocksPerCell;
            const glm::vec2 uv = (pauseOverlay.worldMapPlayerXZ - pauseOverlay.worldMapOriginXZ) / spanMeters;
            if (uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f) {
                const glm::vec2 p{mapX + uv.x * mapSize, mapY + uv.y * mapSize};
                const f32 yawRad = glm::radians(pauseOverlay.worldMapPlayerYawDeg);
                const glm::vec2 dir{std::cos(yawRad), std::sin(yawRad)};
                const glm::vec2 perp{-dir.y, dir.x};
                const glm::vec2 tip = p + dir * 9.5f;
                const glm::vec2 tailL = p - dir * 5.5f - perp * 5.5f;
                const glm::vec2 tailR = p - dir * 5.5f + perp * 5.5f;
                const glm::vec2 notch = p - dir * 2.2f;
                // Dark outline + crisp white chevron
                const glm::vec4 outlineCol{0.02f, 0.02f, 0.03f, 0.92f};
                pushUiThickSegment(uiVerts_, tip, tailL, 3.0f, outlineCol);
                pushUiThickSegment(uiVerts_, tip, tailR, 3.0f, outlineCol);
                pushUiThickSegment(uiVerts_, tailL, notch, 2.5f, outlineCol);
                pushUiThickSegment(uiVerts_, tailR, notch, 2.5f, outlineCol);
                uiVerts_.push_back(UiVertex{tip, kUiText});
                uiVerts_.push_back(UiVertex{tailL, kUiText});
                uiVerts_.push_back(UiVertex{notch, kUiText});
                uiVerts_.push_back(UiVertex{tip, kUiText});
                uiVerts_.push_back(UiVertex{notch, kUiText});
                uiVerts_.push_back(UiVertex{tailR, kUiText});
            }
        }

        // Header bar: Title + Player Coordinates + Scale span
        pushUiText(uiVerts_, mapX, panelY + pad + 8.0f, 1.80f, "WORLD MAP", kUiText);
        const f32 activeBpc = (pauseOverlay.worldMapViewBlocksPerCell > 0.0f)
            ? pauseOverlay.worldMapViewBlocksPerCell
            : 8.0f;
        const i32 viewSpanM = static_cast<i32>(std::lround(192.0f * activeBpc));
        char spanBuf[24]{};
        if (viewSpanM >= 10000) {
            std::snprintf(spanBuf, sizeof(spanBuf), "%.1f KM", static_cast<f32>(viewSpanM) / 1000.0f);
        } else {
            std::snprintf(spanBuf, sizeof(spanBuf), "%dM", viewSpanM);
        }
        char mapInfo[128]{};
        std::snprintf(
            mapInfo,
            sizeof(mapInfo),
            "X: %.0f  Z: %.0f  |  %s  |  %s%s",
            pauseOverlay.worldMapPlayerXZ.x,
            pauseOverlay.worldMapPlayerXZ.y,
            biomeName(hudBiome),
            spanBuf,
            pauseOverlay.worldMapBuilding ? "  (SCANNING...)" : "");
        const f32 infoW = measureUiTextWidth(mapInfo, 1.15f);
        pushUiText(uiVerts_, mapX + mapSize - infoW, panelY + pad + 11.0f, 1.15f, mapInfo, kUiTextSub);

        // Footer bar: Controls hint + Scale bar
        const f32 footerY = mapY + mapSize + 10.0f;
        pushUiText(uiVerts_, mapX, footerY, 1.15f, "[SCROLL] ZOOM   [M / ESC] CLOSE", kUiTextSub);

        // 1/4-map scale bar on bottom-right
        const f32 barPx = mapSize * 0.25f;
        const i32 barMeters = static_cast<i32>(std::lround(static_cast<f32>(viewSpanM) * 0.25f));
        char scaleBuf[32]{};
        if (barMeters >= 3000) {
            std::snprintf(scaleBuf, sizeof(scaleBuf), "%.1f KM", static_cast<f32>(barMeters) / 1000.0f);
        } else {
            std::snprintf(scaleBuf, sizeof(scaleBuf), "%d M", barMeters);
        }
        const f32 scaleTextW = measureUiTextWidth(scaleBuf, 1.10f);
        const f32 barX = mapX + mapSize - barPx;
        const f32 barY = footerY + 5.0f;
        pushUiRect(uiVerts_, barX, barY, barPx, 2.0f, kUiText);
        pushUiRect(uiVerts_, barX, barY - 3.0f, 2.0f, 8.0f, kUiText);
        pushUiRect(uiVerts_, barX + barPx - 2.0f, barY - 3.0f, 2.0f, 8.0f, kUiText);
        pushUiText(uiVerts_, barX - scaleTextW - 8.0f, footerY + 1.0f, 1.10f, scaleBuf, kUiTextSub);

        flushUiVerts(framebufferWidth, framebufferHeight);
    }

    // Floating 3D tool / resource / scaffold icon attached to cursor on top of everything when dragging
    if ((pauseOverlay.mode == MenuScreenMode::CreativeInventory ||
         pauseOverlay.mode == MenuScreenMode::SurvivalInventory) &&
        pauseOverlay.mouseX >= 0.0f) {
        if (pauseOverlay.cursorItem.isTool() || pauseOverlay.cursorItem.isResource()) {
            const std::array<UiToolIconDraw, 1> cursorTool{{
                UiToolIconDraw{
                    glm::vec2{pauseOverlay.mouseX, pauseOverlay.mouseY},
                    pauseOverlay.cursorItem.isResource() ? 17.5f : 19.0f,
                    pauseOverlay.cursorItem.tool,
                    pauseOverlay.cursorItem.metal,
                    false,
                },
            }};
            renderUiToolIcons(framebufferWidth, framebufferHeight, cursorTool);
        } else if (pauseOverlay.cursorItem.isBlock() &&
                   isScaffold(pauseOverlay.cursorItem.block) &&
                   scaffoldIconModel_.handleMesh.indexCount > 0U) {
            const std::array<UiToolIconDraw, 1> cursorScaff{{
                UiToolIconDraw{
                    glm::vec2{pauseOverlay.mouseX, pauseOverlay.mouseY},
                    18.0f,
                    ToolKind::None,
                    MetalType::Flint,
                    true,
                },
            }};
            renderUiToolIcons(framebufferWidth, framebufferHeight, cursorScaff);
        }
        if (pauseOverlay.mode == MenuScreenMode::SurvivalInventory &&
            (pauseOverlay.cursorItem.isResource() ||
             (pauseOverlay.cursorItem.isBlock() && isScaffold(pauseOverlay.cursorItem.block))) &&
            pauseOverlay.cursorItem.count > 1U) {
            uiVerts_.clear();
            char qtyBuf[12]{};
            std::snprintf(qtyBuf, sizeof(qtyBuf), "%u", static_cast<unsigned>(pauseOverlay.cursorItem.count));
            pushUiText(uiVerts_, pauseOverlay.mouseX + 10.0f, pauseOverlay.mouseY + 8.0f, 1.30f, qtyBuf, kUiText);
            flushUiVerts(framebufferWidth, framebufferHeight);
        }
    }
}

void Renderer::drawOptionsMenuPanel(
    int framebufferWidth,
    int framebufferHeight,
    const MenuUiState& menu,
    bool dimBackdrop) {
    // Unified monochrome UI palette (AGENTS.md Section 6)
    constexpr glm::vec4 kDimBg{0.01f, 0.01f, 0.02f, 0.52f};
    constexpr glm::vec4 kUiBg{0.02f, 0.02f, 0.03f, 0.82f};
    constexpr glm::vec4 kUiBorder{1.0f, 1.0f, 1.0f, 0.24f};
    constexpr glm::vec4 kBtnDef{0.09f, 0.09f, 0.11f, 0.80f};
    constexpr glm::vec4 kBtnHov{0.22f, 0.22f, 0.25f, 0.92f};
    constexpr glm::vec4 kBtnAct{0.26f, 0.26f, 0.30f, 0.95f};
    constexpr glm::vec4 kBtnBorderHov{1.0f, 1.0f, 1.0f, 0.65f};
    constexpr glm::vec4 kBtnBorderAct{1.0f, 1.0f, 1.0f, 0.92f};
    constexpr glm::vec4 kUiText{1.0f, 1.0f, 1.0f, 0.96f};
    constexpr glm::vec4 kUiTextSub{0.76f, 0.76f, 0.78f, 0.88f};
    constexpr glm::vec4 kUiTextDim{0.52f, 0.52f, 0.55f, 0.68f};

    if (dimBackdrop) {
        pushUiRect(
            uiVerts_,
            0.0f,
            0.0f,
            static_cast<f32>(framebufferWidth),
            static_cast<f32>(framebufferHeight),
            kDimBg);
    }

    const OptionsMenuLayout L = computeOptionsMenuLayout(framebufferWidth, framebufferHeight);
    const GraphicsSettings& gs = menu.graphicsSettings;
    const UiRect& p = L.panel;

    pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
    pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

    // Header Title + Live Status Badge
    pushUiText(uiVerts_, p.x + 24.0f, p.y + 20.0f, 2.35f, "OPTIONS", kUiText);
    const std::string presetBadge = std::string("PRESET: ") + std::string(graphicsPresetLabel(gs.preset));
    const f32 badgeW = measureUiTextWidth(presetBadge, 1.25f);
    pushUiText(uiVerts_, p.x + p.w - 24.0f - badgeW, p.y + 28.0f, 1.25f, presetBadge, kUiTextSub);

    // Helper: sleek monochrome button
    auto drawOptBtn = [&](const UiRect& r, std::string_view label, bool active = false, bool enabled = true, f32 scale = 1.45f) {
        const bool hov = enabled && r.contains(menu.mouseX, menu.mouseY);
        const glm::vec4 fill = !enabled
            ? glm::vec4{0.05f, 0.05f, 0.06f, 0.55f}
            : (active ? kBtnAct : (hov ? kBtnHov : kBtnDef));
        const glm::vec4 bdr = !enabled
            ? glm::vec4{1.0f, 1.0f, 1.0f, 0.12f}
            : (active ? kBtnBorderAct : (hov ? kBtnBorderHov : kUiBorder));
        pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, fill);
        pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, active ? 1.6f : 1.0f, bdr);
        const f32 tw = measureUiTextWidth(label, scale);
        const f32 th = 7.0f * scale;
        pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, scale, label, enabled ? kUiText : kUiTextDim);
    };

    // Category tabs (Graphics active; Controls & Audio planned)
    drawOptBtn(L.graphicsTab, "GRAPHICS", true, true, 1.35f);
    drawOptBtn(L.controlsTab, "CONTROLS", false, false, 1.35f);
    drawOptBtn(L.audioTab, "AUDIO", false, false, 1.35f);

    // Thin divider below tabs
    pushUiRect(uiVerts_, p.x + 24.0f, p.y + 94.0f, p.w - 48.0f, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.16f});

    // Preset row
    pushUiText(uiVerts_, p.x + 24.0f, p.y + 113.0f, 1.35f, "QUALITY PRESET", kUiTextSub);
    constexpr std::array<GraphicsPreset, 4U> kPresetVals{{
        GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Ultra
    }};
    for (std::size_t i = 0U; i < OptionsMenuLayout::kPresetCount; ++i) {
        drawOptBtn(
            L.presetBtns[i],
            graphicsPresetLabel(kPresetVals[i]),
            gs.preset == kPresetVals[i],
            true,
            1.35f);
    }

    // Section captions above the 2 columns
    pushUiText(uiVerts_, L.renderDistTrack.x, p.y + 148.0f, 1.20f, "WORLD & DISTANT LOD", kUiTextSub);
    pushUiText(uiVerts_, L.shadowQualityBtn.x, p.y + 148.0f, 1.20f, "QUALITY & DISPLAY", kUiTextSub);
    pushUiRect(uiVerts_, L.renderDistTrack.x, p.y + 161.0f, L.renderDistTrack.w, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.14f});
    pushUiRect(uiVerts_, L.shadowQualityBtn.x, p.y + 161.0f, L.shadowQualityBtn.w, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.14f});

    // Helper: Monochrome horizontal slider (label top-left, value top-right, track + fill + crisp thumb)
    auto drawSlider = [&](const UiRect& track, std::string_view label, std::string_view valueStr, f32 frac01, bool enabled = true) {
        const f32 labelY = track.y - 16.0f;
        pushUiText(uiVerts_, track.x, labelY, 1.20f, label, enabled ? kUiTextSub : kUiTextDim);
        const f32 vw = measureUiTextWidth(valueStr, 1.20f);
        pushUiText(uiVerts_, track.x + track.w - vw, labelY, 1.20f, valueStr, enabled ? kUiText : kUiTextDim);

        const bool hov = enabled && track.contains(menu.mouseX, menu.mouseY);
        const f32 barY = track.y + (track.h - 10.0f) * 0.5f;
        pushUiRect(uiVerts_, track.x, barY, track.w, 10.0f, kBtnDef);
        pushUiBorderRect(uiVerts_, track.x, barY, track.w, 10.0f, 1.0f, hov ? kBtnBorderHov : kUiBorder);

        const f32 t = std::clamp(frac01, 0.0f, 1.0f);
        const f32 fillW = std::max(0.0f, (track.w - 2.0f) * t);
        if (fillW > 0.5f) {
            const glm::vec4 fillCol = enabled
                ? (hov ? glm::vec4{0.92f, 0.92f, 0.96f, 0.92f} : glm::vec4{0.76f, 0.78f, 0.82f, 0.86f})
                : glm::vec4{0.35f, 0.35f, 0.38f, 0.55f};
            pushUiRect(uiVerts_, track.x + 1.0f, barY + 1.0f, fillW, 8.0f, fillCol);
        }
        // Crisp vertical thumb handle
        constexpr f32 kThumbW = 10.0f;
        constexpr f32 kThumbH = 18.0f;
        const f32 thumbX = track.x + t * (track.w - kThumbW);
        const f32 thumbY = track.y + (track.h - kThumbH) * 0.5f;
        pushUiRect(uiVerts_, thumbX, thumbY, kThumbW, kThumbH, enabled ? kUiText : kUiTextDim);
        pushUiBorderRect(uiVerts_, thumbX, thumbY, kThumbW, kThumbH, 1.0f, glm::vec4{0.05f, 0.05f, 0.07f, 0.90f});
    };

    // Helper: Monochrome labeled cycle/toggle button
    auto drawCycleRow = [&](const UiRect& r, std::string_view label, std::string_view valueStr, bool active = false, bool enabled = true) {
        const f32 labelY = r.y - 14.0f;
        pushUiText(uiVerts_, r.x, labelY, 1.20f, label, enabled ? kUiTextSub : kUiTextDim);
        drawOptBtn(r, valueStr, active, enabled, 1.35f);
    };

    char valBuf[48]{};

    // --- Left Column: World & Distant LOD ---
    std::snprintf(valBuf, sizeof(valBuf), "%d CHUNKS (%d M)", gs.renderDistanceChunks, gs.renderDistanceChunks * kChunkSize);
    drawSlider(
        L.renderDistTrack,
        "RENDER DISTANCE",
        valBuf,
        static_cast<f32>(gs.renderDistanceChunks - 8) / 16.0f);

    drawCycleRow(
        L.lodToggleBtn,
        "DISTANT LOD SYSTEM",
        gs.lodEnabled ? "ENABLED" : "DISABLED",
        gs.lodEnabled);

    std::snprintf(valBuf, sizeof(valBuf), "%.1f KM", static_cast<double>(gs.lodDistanceKm));
    drawSlider(
        L.lodHorizonTrack,
        "LOD HORIZON DISTANCE",
        valBuf,
        (gs.lodDistanceKm - 1.5f) / 8.5f,
        gs.lodEnabled);

    drawCycleRow(
        L.lodStyleBtn,
        "LOD TERRAIN STYLE",
        lodStyleLabel(gs.lodStyle),
        false,
        gs.lodEnabled);

    drawCycleRow(
        L.lodTreesBtn,
        "DISTANT LOD TREES",
        lodTreeQualityLabel(gs.lodTreeQuality),
        false,
        gs.lodEnabled);

    // --- Right Column: Quality & Display ---
    drawCycleRow(L.shadowQualityBtn, "SUN SHADOW QUALITY", shadowQualityLabel(gs.shadowQuality));

    std::snprintf(valBuf, sizeof(valBuf), "%.0f M", static_cast<double>(gs.grassDistanceM));
    drawSlider(
        L.grassDistTrack,
        "GRASS & FLORA DISTANCE",
        valBuf,
        (gs.grassDistanceM - 80.0f) / 360.0f);

    std::snprintf(valBuf, sizeof(valBuf), "%.0f DEG", static_cast<double>(gs.fovDeg));
    drawSlider(
        L.fovTrack,
        "FIELD OF VIEW (FOV)",
        valBuf,
        (gs.fovDeg - 55.0f) / 50.0f);

    drawCycleRow(L.fogDensityBtn, "ATMOSPHERIC FOG & MIST", fogDensityLabel(gs.fogDensity));
    drawCycleRow(L.vsyncBtn, "VSYNC", vsyncModeLabel(gs.vsync));
    drawCycleRow(L.displayModeBtn, "DISPLAY MODE", displayModeLabel(gs.displayMode));

    // Footer bar + auto-save note
    pushUiRect(uiVerts_, p.x + 24.0f, L.resetBtn.y - 12.0f, p.w - 48.0f, 1.0f, glm::vec4{1.0f, 1.0f, 1.0f, 0.16f});
    drawOptBtn(L.resetBtn, "RESET DEFAULTS", false, true, 1.40f);
    const std::string_view savedNote = "CHANGES APPLY LIVE & SAVE TO SETTINGS.JSON";
    const f32 noteW = measureUiTextWidth(savedNote, 1.05f);
    pushUiText(uiVerts_, p.x + (p.w - noteW) * 0.5f, L.resetBtn.y + 15.0f, 1.05f, savedNote, kUiTextDim);
    drawOptBtn(L.backBtn, "BACK", false, true, 1.50f);
}

} // namespace voxel
