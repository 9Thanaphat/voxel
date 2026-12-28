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
                for (int c = 0; c < 5; ++c) {
                    if ((bits & static_cast<u8>(1U << (4 - c))) != 0U) {
                        pushUiRect(
                            verts,
                            cursorX + static_cast<f32>(c) * pixelScale,
                            y + static_cast<f32>(r) * pixelScale,
                            pixelScale,
                            pixelScale,
                            color);
                    }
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
        case BlockId::HeatherGrass:    return {31, 1, {1.0f, 1.0f, 1.0f}, {0.42f, 0.50f, 0.26f}, true};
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

/// Draws a crisp 3D Isometric Mini-Cube textured directly from block_atlas.png (half-height for Slabs!).
void pushUiIsometricBlockIcon(
    std::vector<UiVertex>& verts,
    const glm::vec2& center,
    f32 radius,
    BlockId rawId) {
    if (!isSolidBlock(rawId)) {
        return;
    }
    constexpr f32 kAtlasMaterials = 32.0f;
    constexpr f32 kVariantGrid = 3.0f;
    constexpr f32 kTileU = 1.0f / (kAtlasMaterials * kVariantGrid);
    constexpr f32 kTileV = 1.0f / kVariantGrid;

    const BlockIconTiles info = iconTilesForBlock(rawId);
    const bool slab = isSlab(rawId);
    const f32 dx = radius * 0.866f;
    const f32 dy = radius * 0.46f;
    const f32 h = slab ? (radius * 0.50f) : (radius * 0.98f);
    const f32 baseOffsetY = slab ? (radius * 0.72f) : (radius * 0.90f);

    const glm::vec2 bot{center.x, center.y + baseOffsetY};
    const glm::vec2 botL{center.x - dx, bot.y - dy};
    const glm::vec2 botR{center.x + dx, bot.y - dy};
    const glm::vec2 mid{center.x, bot.y - h};
    const glm::vec2 topL{center.x - dx, botL.y - h};
    const glm::vec2 topR{center.x + dx, botR.y - h};
    const glm::vec2 topB{center.x, mid.y - dy * 2.0f};

    auto tileUv = [&](i32 tileIndex, f32 vScale) noexcept -> std::array<glm::vec2, 4> {
        const f32 u0 = static_cast<f32>(tileIndex) * kVariantGrid * kTileU;
        const f32 u1 = u0 + kTileU;
        const f32 v0 = 0.0f;
        const f32 v1 = kTileV * vScale;
        return {{{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}}};
    };

    const f32 sideVScale = slab ? 0.5f : 1.0f;
    const auto uvTop = tileUv(info.topTile, 1.0f);
    const auto uvSide = tileUv(info.sideTile, sideVScale);

    // Top diamond face (brightest)
    pushUiTexturedQuad(
        verts, mid, topR, topB, topL,
        uvTop[0], uvTop[1], uvTop[2], uvTop[3],
        glm::vec4{info.topTint * 1.02f, 1.0f});

    // Left vertical face (medium shade)
    const glm::vec3 sideTint = (baseBlock(rawId) == BlockId::OakLeaves) ? info.topTint : glm::vec3{1.0f};
    pushUiTexturedQuad(
        verts, botL, bot, mid, topL,
        uvSide[0], uvSide[1], uvSide[2], uvSide[3],
        glm::vec4{sideTint * 0.80f, 1.0f});

    // Right vertical face (deeper shade)
    pushUiTexturedQuad(
        verts, bot, botR, topR, mid,
        uvSide[0], uvSide[1], uvSide[2], uvSide[3],
        glm::vec4{sideTint * 0.64f, 1.0f});

    // Grass overhang overlay (atlas tile 2) on left & right sides
    if (info.hasGrassSideOverlay) {
        const auto uvOver = tileUv(2, sideVScale);
        pushUiTexturedQuad(
            verts, botL, bot, mid, topL,
            uvOver[0], uvOver[1], uvOver[2], uvOver[3],
            glm::vec4{info.sideOverlayTint * 0.82f, 1.0f});
        pushUiTexturedQuad(
            verts, bot, botR, topR, mid,
            uvOver[0], uvOver[1], uvOver[2], uvOver[3],
            glm::vec4{info.sideOverlayTint * 0.66f, 1.0f});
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
    };
}

void uploadSkyUniforms(GLuint programId, const SkyUniformLocs& locs, const SkyFrameState& sky) noexcept {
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
    locSkyWind_ = glGetUniformLocation(skyProgram_.id(), "u_WindDirAndSpeed");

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
    grassSkyLocs_ = querySkyUniformLocs(grassProgram_.id());

    grassArrayTex_ = loadRgbaTexture2DArray(
        {
            assetsDir / "textures" / "grass_0.png",
            assetsDir / "textures" / "grass_1.png",
            assetsDir / "textures" / "grass_2.png",
            assetsDir / "textures" / "grass_3.png",
            assetsDir / "textures" / "grass_4.png",
            assetsDir / "textures" / "grass_5.png",
            assetsDir / "textures" / "grass_6.png",
            assetsDir / "textures" / "grass_7.png",
        },
        true);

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

    lilyArrayTex_ = loadRgbaTexture2DArray(
        {
            assetsDir / "textures" / "lily_0.png",
            assetsDir / "textures" / "lily_1.png",
        },
        true);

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
    waterSkyLocs_ = querySkyUniformLocs(waterProgram_.id());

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

    shadowGrassProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "shadow_grass.vert",
        assetsDir / "shaders" / "shadow_grass.frag");
    locShadowGrassLightVp_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_LightViewProj");
    locShadowGrassTimeSec_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_TimeSec");
    locShadowGrassCameraPos_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_CameraPos");
    locShadowGrassFadeStart_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_GrassFadeStart");
    locShadowGrassFadeEnd_ = glGetUniformLocation(shadowGrassProgram_.id(), "u_GrassFadeEnd");

    shadowDepthTex_ = gl::createTexture(GL_TEXTURE_2D);
    glTextureStorage2D(shadowDepthTex_.id(), 1, GL_DEPTH_COMPONENT24, kShadowMapSize, kShadowMapSize);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const std::array<f32, 4> shadowBorder{1.0f, 1.0f, 1.0f, 1.0f};
    glTextureParameterfv(shadowDepthTex_.id(), GL_TEXTURE_BORDER_COLOR, shadowBorder.data());
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTextureParameteri(shadowDepthTex_.id(), GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

    shadowFbo_ = gl::createFramebuffer();
    glNamedFramebufferTexture(shadowFbo_.id(), GL_DEPTH_ATTACHMENT, shadowDepthTex_.id(), 0);
    glNamedFramebufferDrawBuffer(shadowFbo_.id(), GL_NONE);
    glNamedFramebufferReadBuffer(shadowFbo_.id(), GL_NONE);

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

    // 3D Blockbench Prop renderer (Unlit/Lit Campfire)
    propProgram_ = gl::loadShaderProgram(
        assetsDir / "shaders" / "prop.vert",
        assetsDir / "shaders" / "prop.frag");
    locPropViewProj_ = glGetUniformLocation(propProgram_.id(), "u_ViewProj");
    locPropLightViewProj_ = glGetUniformLocation(propProgram_.id(), "u_LightViewProj");
    locPropWorldPos_ = glGetUniformLocation(propProgram_.id(), "u_WorldPos");
    locPropYawRad_ = glGetUniformLocation(propProgram_.id(), "u_YawRad");
    locPropSunDir_ = glGetUniformLocation(propProgram_.id(), "u_SunDir");
    locPropCameraPos_ = glGetUniformLocation(propProgram_.id(), "u_CameraPos");
    locPropFogStart_ = glGetUniformLocation(propProgram_.id(), "u_FogStart");
    locPropFogEnd_ = glGetUniformLocation(propProgram_.id(), "u_FogEnd");
    locPropTimeSec_ = glGetUniformLocation(propProgram_.id(), "u_TimeSec");
    locPropLit_ = glGetUniformLocation(propProgram_.id(), "u_Lit");
    locPropCharAmount_ = glGetUniformLocation(propProgram_.id(), "u_CharAmount");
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
        const std::array<std::filesystem::path, 3> fwTexPaths{{
            assetsDir / "models" / "firewood_oak.png",
            assetsDir / "models" / "firewood_pine.png",
            assetsDir / "models" / "firewood_birch.png",
        }};
        for (std::size_t s = 0; s < fwTexPaths.size(); ++s) {
            if (std::filesystem::exists(fwTexPaths[s])) {
                firewoodTextures_[s] = loadRgbaTexture2D(fwTexPaths[s], true);
            }
        }
    }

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

    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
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

    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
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

RenderStats Renderer::renderFrame(
    const entt::registry& registry,
    entt::entity cameraEntity,
    int framebufferWidth,
    int framebufferHeight,
    ColumnCoord loadedMaskOrigin,
    f32 fogEnd,
    f32 timeSec,
    const SkyFrameState& sky,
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
    const MenuUiState& pauseOverlay) {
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
    const f32 texelWorld = (kShadowHalfExtent * 2.0f) / static_cast<f32>(kShadowMapSize);
    glm::vec4 focusLS = rawLightView * glm::vec4{rawFocus, 1.0f};
    focusLS.x = std::floor(focusLS.x / texelWorld) * texelWorld;
    focusLS.y = std::floor(focusLS.y / texelWorld) * texelWorld;
    const glm::vec3 snappedFocus = glm::vec3(glm::inverse(rawLightView) * focusLS);
    const glm::mat4 lightView = glm::lookAt(snappedFocus + sunDir * 220.0f, snappedFocus, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 lightViewProj = lightProj * lightView;
    const Frustum lightFrustum = Frustum::fromViewProj(lightViewProj);

    // Pre-build near tree shadow casters using pre-baked world-space instances (zero per-frame cos/sin!)
    branchInstances_.clear();
    foliageInstances_.clear();
    const auto treeView = registry.view<const TreeEntity>();
    for (const auto [te, tree] : treeView.each()) {
        (void)te;
        if (tree.shadowBranches.empty() && tree.foliage.empty()) {
            continue;
        }
        if (!lightFrustum.intersectsAabb(tree.boundsMin, tree.boundsMax)) {
            continue;
        }
        const glm::vec3 dTree = tree.basePos - camTransform.position;
        const f32 dTreeSq = glm::dot(dTree, dTree);
        if (dTreeSq > 145.0f * 145.0f) {
            continue;
        }
        branchInstances_.insert(branchInstances_.end(), tree.shadowBranches.begin(), tree.shadowBranches.end());
        if (dTreeSq > 75.0f * 75.0f) {
            for (std::size_t fi = 0; fi < tree.foliage.size(); fi += 2U) {
                foliageInstances_.push_back(tree.foliage[fi]);
            }
        } else {
            foliageInstances_.insert(foliageInstances_.end(), tree.foliage.begin(), tree.foliage.end());
        }
    }
    const u32 shadowBranchCount = uploadInstances(branchMesh_, branchInstances_);
    const u32 shadowFoliageCount = uploadInstances(foliageMesh_, foliageInstances_);

    // Pre-build grass instances once and reuse the uploaded VBO for BOTH Pass 0 (Grass Shadows) & Pass 3.5!
    grassInstances_.clear();
    lilyInstances_.clear();
    constexpr f32 kGrassFadeStart = 245.0f;
    constexpr f32 kGrassFadeEnd = 320.0f;
    constexpr f32 kGrassThinDistSq = 105.0f * 105.0f;
    constexpr f32 kGrassFarThinDistSq = 190.0f * 190.0f;
    constexpr f32 kGrassMaxColDistSq = (kGrassFadeEnd + 16.0f) * (kGrassFadeEnd + 16.0f);
    constexpr f32 kGrassShadowNearDistSq = 65.0f * 65.0f;

    const auto grassView = registry.view<const ColumnGrassData>();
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
        if (distSq <= kGrassThinDistSq) {
            grassInstances_.insert(grassInstances_.end(), gd.instances.begin(), gd.instances.end());
        } else if (distSq <= kGrassFarThinDistSq) {
            for (std::size_t i = 0; i < gd.instances.size(); i += 2U) {
                GrassInstanceData inst = gd.instances[i];
                inst.posAndScale.w *= 1.24f;
                grassInstances_.push_back(inst);
            }
        } else {
            for (std::size_t i = 0; i < gd.instances.size(); i += 3U) {
                GrassInstanceData inst = gd.instances[i];
                inst.posAndScale.w *= 1.42f;
                grassInstances_.push_back(inst);
            }
        }
    }
    const u32 grassCount = uploadInstances(grassMesh_, grassInstances_);

    // Pass 0: Render Directional Sun Shadow Map (2048x2048 depth-only)
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_.id());
    glViewport(0, 0, kShadowMapSize, kShadowMapSize);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);

    const auto chunkView = registry.view<const ChunkTag, const ChunkGpuMesh>();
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
        if (!lightFrustum.intersectsAabb(worldOrigin, worldOrigin + chunkExtent)) {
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
        if (shadowBranchCount > 0U) {
            glProgramUniform1i(shadowTreeProgram_.id(), locShadowTreeIsFoliage_, 0);
            glBindVertexArray(branchMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(branchMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(shadowBranchCount));
        }
        if (shadowFoliageCount > 0U) {
            glDisable(GL_CULL_FACE);
            glBindTextureUnit(2, foliageArrayTex_.id());
            glProgramUniform1i(shadowTreeProgram_.id(), locShadowTreeIsFoliage_, 1);
            glBindVertexArray(foliageMesh_.vao.id());
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(foliageMesh_.indexCount),
                GL_UNSIGNED_INT,
                nullptr,
                static_cast<GLsizei>(shadowFoliageCount));
            glEnable(GL_CULL_FACE);
        }
    }

    if (grassCount > 0U) {
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(3, grassArrayTex_.id());
        glUseProgram(shadowGrassProgram_.id());
        glProgramUniformMatrix4fv(shadowGrassProgram_.id(), locShadowGrassLightVp_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(shadowGrassProgram_.id(), locShadowGrassTimeSec_, timeSec);
        glProgramUniform3fv(shadowGrassProgram_.id(), locShadowGrassCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(shadowGrassProgram_.id(), locShadowGrassFadeStart_, 75.0f);
        glProgramUniform1f(shadowGrassProgram_.id(), locShadowGrassFadeEnd_, 105.0f);
        glBindVertexArray(grassMesh_.vao.id());
        glDrawElementsInstanced(
            GL_TRIANGLES,
            static_cast<GLsizei>(grassMesh_.indexCount),
            GL_UNSIGNED_INT,
            nullptr,
            static_cast<GLsizei>(grassCount));
        glEnable(GL_CULL_FACE);
    }

    glDisable(GL_POLYGON_OFFSET_FILL);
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
    uploadSkyUniforms(blockProgram_.id(), blockSkyLocs_, sky);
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
        if (!frustum.intersectsAabb(worldOrigin, worldOrigin + chunkExtent)) {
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
    uploadSkyUniforms(leafProgram_.id(), leafSkyLocs_, sky);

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
            uploadSkyUniforms(lodProgram_.id(), lodSkyLocs_, sky);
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
                                  bool threeTiers) {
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
                glm::vec4{0.0f, 1.0f, 0.0f, 1.0f},
            });
            if (threeTiers) {
                foliageInstances_.push_back(FoliageInstanceData{
                    glm::vec4{basePos + glm::vec3{cY * 0.15f, height * 0.63f, sY * 0.15f}, crownRad * 0.70f},
                    glm::vec4{crownCenter, yawRad + 2.1f},
                    glm::vec4{leafCol, 0.92f},
                    glm::vec4{0.33f, 1.0f, 1.0f, 1.0f},
                });
            }
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{0.0f, height * 0.84f, 0.0f}, crownRad * 0.46f},
                glm::vec4{crownCenter, yawRad + 4.2f},
                glm::vec4{leafCol, 1.06f},
                glm::vec4{0.67f, 1.0f, 2.0f, 1.0f},
            });
        } else {
            // Asymmetric multi-lobe broadleaf canopy sharing one spherical crownCenter
            const glm::vec3 crownCenter = basePos + glm::vec3{0.0f, height * 0.66f, 0.0f};
            const f32 off = crownRad * 0.36f;
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{-cY * off * 0.6f, height * 0.58f, -sY * off * 0.6f}, crownRad * 0.84f},
                glm::vec4{crownCenter, yawRad},
                glm::vec4{leafCol, 0.82f},
                glm::vec4{0.0f, 0.0f, 0.0f, 1.0f},
            });
            foliageInstances_.push_back(FoliageInstanceData{
                glm::vec4{basePos + glm::vec3{cY * off * 0.85f, height * 0.76f, sY * off * 0.85f}, crownRad * 0.72f},
                glm::vec4{crownCenter, yawRad + 2.2f},
                glm::vec4{leafCol, 1.04f},
                glm::vec4{0.35f, 0.0f, 1.0f, 1.0f},
            });
            if (threeTiers) {
                foliageInstances_.push_back(FoliageInstanceData{
                    glm::vec4{basePos + glm::vec3{-sY * off * 0.85f, height * 0.68f, cY * off * 0.85f}, crownRad * 0.68f},
                    glm::vec4{crownCenter, yawRad + 4.3f},
                    glm::vec4{leafCol, 0.94f},
                    glm::vec4{0.70f, 0.0f, 2.0f, 1.0f},
                });
            }
        }
    };

    // Pass 3: Instanced Procedural 3D Trees using pre-baked world-space instances (10x faster main thread!)
    branchInstances_.clear();
    foliageInstances_.clear();
    for (const auto [entity, tree] : treeView.each()) {
        (void)entity;
        if (tree.branches.empty() && tree.foliage.empty()) {
            continue;
        }
        const glm::vec3 toTree = tree.basePos - camTransform.position;
        const f32 distSq = glm::dot(toTree, toTree);
        if (distSq > 340.0f * 340.0f) {
            continue;
        }
        if (!frustum.intersectsAabb(tree.boundsMin, tree.boundsMax)) {
            continue;
        }

        const bool midLod = (distSq > 70.0f * 70.0f);
        const bool farLod = (distSq > 140.0f * 140.0f);
        ++stats.treesDrawn;

        if (farLod) {
            if (!tree.foliage.empty()) {
                pushLayeredLodTree(
                    tree.basePos,
                    tree.treeHeight,
                    std::max(1.5f, tree.treeRadius * 0.76f),
                    tree.baseTrunkRadius * 1.12f,
                    tree.barkColor,
                    tree.leafColor,
                    tree.foliageLayer,
                    tree.yawRad,
                    true);
            } else {
                branchInstances_.push_back(BranchInstanceData{
                    glm::vec4{tree.basePos, tree.baseTrunkRadius * 1.12f},
                    glm::vec4{tree.basePos + glm::vec3{0.0f, tree.treeHeight * 0.72f, 0.0f}, tree.baseTrunkRadius * 0.42f},
                    glm::vec4{tree.barkColor, 0.0f},
                });
            }
            continue;
        }

        if (midLod) {
            branchInstances_.insert(branchInstances_.end(), tree.shadowBranches.begin(), tree.shadowBranches.end());
            for (std::size_t fi = 0; fi < tree.foliage.size(); fi += 2U) {
                FoliageInstanceData inst = tree.foliage[fi];
                inst.centerAndRadius.w *= 1.24f;
                foliageInstances_.push_back(inst);
            }
        } else {
            branchInstances_.insert(branchInstances_.end(), tree.branches.begin(), tree.branches.end());
            foliageInstances_.insert(foliageInstances_.end(), tree.foliage.begin(), tree.foliage.end());
        }
    }

    // Also push distant LOD forest tree impostors (outside directional near-chunk radius out to 1580m!)
    constexpr f32 kLodTreeMaxDistSq = 1580.0f * 1580.0f;
    constexpr f32 kLodTreeThreeTierDistSq = 820.0f * 820.0f;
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
            const f32 nearTreeCut = 135.0f + (305.0f - 135.0f) * smoothT;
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
                dSq < kLodTreeThreeTierDistSq);
            ++stats.treesDrawn;
        }
    }

    // Also push buoyant FloatingBody wooden logs into the instanced branch pass!
    const auto floatView = registry.view<const FloatingBody>();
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

    const u32 branchCount = uploadInstances(branchMesh_, branchInstances_);
    const u32 foliageCount = uploadInstances(foliageMesh_, foliageInstances_);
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
        uploadSkyUniforms(treeProgram_.id(), treeSkyLocs_, sky);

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
        uploadSkyUniforms(grassProgram_.id(), grassSkyLocs_, sky);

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

    // Pass 3.6: 3D Blockbench Props (Campfires across 3 burn stages + Stacked Horizontal Firewood Logs)
    if ((!campfires.empty() && campfireMeshes_[0].indexCount > 0U) ||
        (!logProps.empty() && firewoodMesh_.indexCount > 0U)) {
        glUseProgram(propProgram_.id());
        glProgramUniformMatrix4fv(propProgram_.id(), locPropViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(propProgram_.id(), locPropLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform3fv(propProgram_.id(), locPropSunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform3fv(propProgram_.id(), locPropCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(propProgram_.id(), locPropFogStart_, fogEnd * 0.52f);
        glProgramUniform1f(propProgram_.id(), locPropFogEnd_, fogEnd);
        glProgramUniform1f(propProgram_.id(), locPropTimeSec_, timeSec);
        uploadSkyUniforms(propProgram_.id(), propSkyLocs_, sky);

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
                glBindVertexArray(stageMesh.vao.id());
                glProgramUniform3fv(propProgram_.id(), locPropWorldPos_, 1, glm::value_ptr(cf.worldPos));
                glProgramUniform1f(propProgram_.id(), locPropYawRad_, cf.yawRad);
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
                const glm::vec3 bMin = lg.worldPos + glm::vec3{-0.55f, 0.0f, -0.55f};
                const glm::vec3 bMax = lg.worldPos + glm::vec3{ 0.55f, 0.30f,  0.55f};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }
                const u8 sp = std::min<u8>(lg.species, 2U);
                if (sp != boundSpecies && firewoodTextures_[sp]) {
                    glBindTextureUnit(0, firewoodTextures_[sp].id());
                    boundSpecies = sp;
                }
                glProgramUniform3fv(propProgram_.id(), locPropWorldPos_, 1, glm::value_ptr(lg.worldPos));
                glProgramUniform1f(propProgram_.id(), locPropYawRad_, lg.yawRad);
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(firewoodMesh_.indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += firewoodMesh_.indexCount / 3U;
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
        if (locSkyWind_ >= 0) {
            glProgramUniform3f(
                skyProgram_.id(),
                locSkyWind_,
                hudWind.globalFlowDirXZ.x,
                hudWind.globalFlowDirXZ.y,
                hudWind.globalSpeedMs);
        }
        glBindVertexArray(skyVao_.id());
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEnable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LESS);
    }

    // Pass 4: Translucent Flowing Rivers, Waterfalls & Oceans
    const auto waterView = registry.view<const WaterColumnTag, const WaterGpuMesh>();
    if (waterView.begin() != waterView.end()) {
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
        uploadSkyUniforms(waterProgram_.id(), waterSkyLocs_, sky);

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

        glEnable(GL_CULL_FACE);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // Pass 4.5: Floating Lily Pads & Lotus Blossoms on calm water (1 Draw Call!)
    const u32 lilyCount = uploadInstances(lilyMesh_, lilyInstances_);
    if (lilyCount > 0U) {
        glDisable(GL_CULL_FACE);
        glBindTextureUnit(3, lilyArrayTex_.id());
        glUseProgram(lilyProgram_.id());
        glProgramUniformMatrix4fv(lilyProgram_.id(), locLilyViewProj_, 1, GL_FALSE, glm::value_ptr(viewProj));
        glProgramUniformMatrix4fv(lilyProgram_.id(), locLilyLightViewProj_, 1, GL_FALSE, glm::value_ptr(lightViewProj));
        glProgramUniform1f(lilyProgram_.id(), locLilyTimeSec_, timeSec);
        glProgramUniform3fv(lilyProgram_.id(), locLilyCameraPos_, 1, glm::value_ptr(camTransform.position));
        glProgramUniform1f(lilyProgram_.id(), locLilyFadeStart_, 180.0f);
        glProgramUniform1f(lilyProgram_.id(), locLilyFadeEnd_, 250.0f);
        glProgramUniform3fv(lilyProgram_.id(), locLilySunDir_, 1, glm::value_ptr(sunDir));
        glProgramUniform1f(lilyProgram_.id(), locLilyFogStart_, fogEnd * 0.42f);
        glProgramUniform1f(lilyProgram_.id(), locLilyFogEnd_, fogEnd);
        uploadSkyUniforms(lilyProgram_.id(), lilySkyLocs_, sky);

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

    // Pass 4.9: 3D Colored Debug Vector Lines (e.g. Wind Vector Field toggled via [V])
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
        renderHud(camTransform.position, camFwd, sky, perfStats, hudWaterSample, hudWind, hudThermo, hotbar, hudBiome, targetedBlock, targetedSoil, pauseOverlay, safeW, safeH);
    }

    glEndQuery(GL_TIME_ELAPSED);
    gpuTimerIssued_[gpuTimerWriteIdx_] = true;
    gpuTimerWriteIdx_ = (gpuTimerWriteIdx_ + 1U) % gpuTimerQueries_.size();
    stats.gpuTimeMs = lastGpuTimeMs_;
    return stats;
}

void Renderer::flushUiVerts(int framebufferWidth, int framebufferHeight) {
    if (uiVerts_.empty()) {
        return;
    }

    const std::size_t count = std::min(uiVerts_.size(), uiVboCapacity_);
    glNamedBufferSubData(
        uiVbo_.id(),
        0,
        static_cast<GLsizeiptr>(count * sizeof(UiVertex)),
        uiVerts_.data());

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glBindTextureUnit(0, blockAtlas_.id());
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

    auto drawButton = [&](const UiRect& r, std::string_view label) {
        const bool hovered = r.contains(menu.mouseX, menu.mouseY);
        pushUiRect(uiVerts_, r.x, r.y, r.w, r.h, hovered ? kBtnHov : kBtnDef);
        pushUiBorderRect(uiVerts_, r.x, r.y, r.w, r.h, 1.0f, hovered ? kBtnBorderHov : kUiBorder);
        constexpr f32 kScale = 2.0f;
        const f32 tw = measureUiTextWidth(label, kScale);
        const f32 th = 7.0f * kScale;
        pushUiText(uiVerts_, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, kScale, label, kUiText);
    };

    if (menu.mode == MenuScreenMode::MainMenu) {
        const MainMenuLayout layout = computeMainMenuLayout(safeW, safeH);
        const UiRect& p = layout.panel;
        pushUiRect(uiVerts_, p.x, p.y, p.w, p.h, kUiBg);
        pushUiBorderRect(uiVerts_, p.x, p.y, p.w, p.h, 1.0f, kUiBorder);

        constexpr f32 kTitleScale = 3.0f;
        const std::string_view title = "VOXEL ENGINE";
        const f32 titleW = measureUiTextWidth(title, kTitleScale);
        pushUiText(uiVerts_, p.x + (p.w - titleW) * 0.5f, p.y + 32.0f, kTitleScale, title, kUiText);

        constexpr f32 kSubScale = 1.5f;
        const std::string_view sub = "3D CUBIC VOXEL WORLD";
        const f32 subW = measureUiTextWidth(sub, kSubScale);
        pushUiText(uiVerts_, p.x + (p.w - subW) * 0.5f, p.y + 68.0f, kSubScale, sub, kUiTextSub);

        drawButton(layout.playBtn, "PLAY");
        drawButton(layout.flatLandBtn, "FLATLAND");
        drawButton(layout.exitBtn, "EXIT");
    } else if (menu.mode == MenuScreenMode::LoadingWorld) {
        const f32 cx = static_cast<f32>(safeW) * 0.5f;
        const f32 cy = static_cast<f32>(safeH) * 0.5f;
        constexpr f32 kPanelW = 480.0f;
        constexpr f32 kPanelH = 166.0f;
        const f32 px = cx - kPanelW * 0.5f;
        const f32 py = cy - kPanelH * 0.5f;

        pushUiRect(uiVerts_, px, py, kPanelW, kPanelH, kUiBg);
        pushUiBorderRect(uiVerts_, px, py, kPanelW, kPanelH, 1.0f, kUiBorder);

        constexpr f32 kTitleScale = 2.5f;
        const std::string_view title = "GENERATING WORLD";
        const f32 titleW = measureUiTextWidth(title, kTitleScale);
        pushUiText(uiVerts_, px + (kPanelW - titleW) * 0.5f, py + 24.0f, kTitleScale, title, kUiText);

        // Progress bar track & crisp white fill
        constexpr f32 kBarW = 408.0f;
        constexpr f32 kBarH = 16.0f;
        const f32 bx = cx - kBarW * 0.5f;
        const f32 by = py + 74.0f;
        const f32 prog = std::clamp(menu.loadingProgress, 0.0f, 1.0f);
        pushUiRect(uiVerts_, bx, by, kBarW, kBarH, kBtnDef);
        if (prog > 0.005f) {
            pushUiRect(uiVerts_, bx + 2.0f, by + 2.0f, (kBarW - 4.0f) * prog, kBarH - 4.0f, kUiText);
        }
        pushUiBorderRect(uiVerts_, bx, by, kBarW, kBarH, 1.0f, kUiBorder);

        // Stage status & percentage readout
        constexpr f32 kSubScale = 1.5f;
        const std::string_view stageStr = (menu.loadingStage != nullptr) ? menu.loadingStage : "LOADING...";
        pushUiText(uiVerts_, bx, by + 28.0f, kSubScale, stageStr, kUiTextSub);

        char pctBuf[32]{};
        std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(std::lround(prog * 100.0f)));
        const f32 pctW = measureUiTextWidth(pctBuf, kSubScale);
        pushUiText(uiVerts_, bx + kBarW - pctW, by + 28.0f, kSubScale, pctBuf, kUiText);

        if (menu.loadedChunks > 0U) {
            char chunkBuf[64]{};
            std::snprintf(chunkBuf, sizeof(chunkBuf), "CHUNKS %u / %u", menu.loadedChunks, menu.targetChunks);
            const f32 cw = measureUiTextWidth(chunkBuf, kSubScale);
            pushUiText(uiVerts_, px + (kPanelW - cw) * 0.5f, by + 54.0f, kSubScale, chunkBuf, kUiTextSub);
        }
    }

    flushUiVerts(safeW, safeH);
}

void Renderer::renderHud(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraFwd,
    const SkyFrameState& sky,
    const PerfStats& perfStats,
    const WaterForceSample& hudWaterSample,
    const WindSample& hudWind,
    const ThermoSample& hudThermo,
    const HotbarState& hotbar,
    BiomeId hudBiome,
    const std::optional<BlockHit>& targetedBlock,
    const std::optional<SoilData>& targetedSoil,
    const MenuUiState& pauseOverlay,
    int framebufferWidth,
    int framebufferHeight) {
    // Unified monochrome UI theme (translucent black + subtle white border + crisp white text)
    constexpr glm::vec4 kUiBg{0.02f, 0.02f, 0.03f, 0.78f};
    constexpr glm::vec4 kUiBorder{1.0f, 1.0f, 1.0f, 0.24f};
    constexpr glm::vec4 kUiText{1.0f, 1.0f, 1.0f, 0.96f};
    constexpr glm::vec4 kUiTextSub{0.76f, 0.76f, 0.78f, 0.88f};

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
    char timeLine[64]{};
    std::snprintf(timeLine, sizeof(timeLine), "TIME %02d:%02d %s", hh, mm, phaseStr);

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
    const bool showWaterLine = hudWaterSample.hasWater;
    if (showWaterLine) {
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

    // Top-left monochrome performance telemetry panel (FPS, CPU, GPU, RAM)
    {
        char fpsLine[64]{};
        std::snprintf(fpsLine, sizeof(fpsLine), "FPS %.0f  (%.1f MS)", perfStats.fps, perfStats.frameMs);
        char cpuLine[64]{};
        std::snprintf(cpuLine, sizeof(cpuLine), "CPU %.1f%%", perfStats.cpuUsagePercent);
        char gpuLine[64]{};
        std::snprintf(gpuLine, sizeof(gpuLine), "GPU %.1f%%  (%.1f MS)", perfStats.gpuUsagePercent, perfStats.gpuTimeMs);
        char memLine[64]{};
        std::snprintf(memLine, sizeof(memLine), "MEM %.0f MB", perfStats.memoryMb);

        const f32 wFps = measureUiTextWidth(fpsLine, kScaleSub);
        const f32 wCpu = measureUiTextWidth(cpuLine, kScaleSub);
        const f32 wGpu = measureUiTextWidth(gpuLine, kScaleSub);
        const f32 wMem = measureUiTextWidth(memLine, kScaleSub);
        const f32 perfW = std::max({wFps, wCpu, wGpu, wMem}) + kPadX * 2.0f;
        const f32 perfH = subStep * 4.0f + kPadY * 2.0f - 6.0f;
        const f32 perfX = kMargin;
        const f32 perfY = kMargin;

        pushUiRect(uiVerts_, perfX, perfY, perfW, perfH, kUiBg);
        pushUiBorderRect(uiVerts_, perfX, perfY, perfW, perfH, 1.0f, kUiBorder);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY, kScaleSub, fpsLine, kUiText);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep, kScaleSub, cpuLine, kUiTextSub);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep * 2.0f, kScaleSub, gpuLine, kUiTextSub);
        pushUiText(uiVerts_, perfX + kPadX, perfY + kPadY + subStep * 3.0f, kScaleSub, memLine, kUiTextSub);
    }

    // Center crosshair (+) so the player can aim precisely at any block or slab
    const f32 cx = static_cast<f32>(framebufferWidth) * 0.5f;
    const f32 cy = static_cast<f32>(framebufferHeight) * 0.5f;
    constexpr f32 kCrossArm = 7.0f;
    constexpr f32 kCrossThick = 2.0f;
    pushUiRect(uiVerts_, cx - kCrossArm - 1.0f, cy - kCrossThick * 0.5f - 1.0f, kCrossArm * 2.0f + 2.0f, kCrossThick + 2.0f, kUiBg);
    pushUiRect(uiVerts_, cx - kCrossThick * 0.5f - 1.0f, cy - kCrossArm - 1.0f, kCrossThick + 2.0f, kCrossArm * 2.0f + 2.0f, kUiBg);
    pushUiRect(uiVerts_, cx - kCrossArm, cy - kCrossThick * 0.5f, kCrossArm * 2.0f, kCrossThick, kUiText);
    pushUiRect(uiVerts_, cx - kCrossThick * 0.5f, cy - kCrossArm, kCrossThick, kCrossArm * 2.0f, kUiText);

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

        char soilLine[96]{};
        const bool showSoilLine = targetedSoil.has_value();
        if (showSoilLine) {
            std::snprintf(
                soilLine,
                sizeof(soilLine),
                "N %.0f%%  P %.0f%%  K %.0f%%  PH %.1f  (%s)",
                targetedSoil->nitrogen,
                targetedSoil->phosphorus,
                targetedSoil->potassium,
                targetedSoil->ph,
                targetedSoil->fertilityLabel);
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

    // Bottom-center 9-slot Monochrome Hotbar with textured 3D Isometric Mini-Cube block icons
    const HotbarLayout hbLayout = computeHotbarLayout(framebufferWidth, framebufferHeight);
    {
        constexpr glm::vec4 kSlotBg{0.09f, 0.09f, 0.11f, 0.80f};
        constexpr glm::vec4 kSlotHovBg{0.16f, 0.16f, 0.19f, 0.88f};
        constexpr glm::vec4 kSlotSelBg{0.22f, 0.22f, 0.25f, 0.92f};
        constexpr glm::vec4 kSlotSelBorder{1.0f, 1.0f, 1.0f, 0.94f};
        constexpr std::size_t kSlotCount = 9U;

        // Selected block label pill directly above the hotbar (hidden while Creative Catalog is open)
        if (pauseOverlay.mode == MenuScreenMode::None) {
            const BlockId activeBlock = hotbar.slots[std::min(hotbar.selectedSlot, kSlotCount - 1U)];
            if (isSolidBlock(activeBlock)) {
                char selLabel[96]{};
                if (isSlab(activeBlock)) {
                    std::snprintf(selLabel, sizeof(selLabel), "%s SLAB", blockName(activeBlock));
                } else {
                    std::snprintf(selLabel, sizeof(selLabel), "%s", blockName(activeBlock));
                }
                const f32 wLbl = measureUiTextWidth(selLabel, kScaleSub);
                const f32 lblW = wLbl + 16.0f;
                const f32 lblH = 7.0f * kScaleSub + 10.0f;
                const f32 lblX = cx - lblW * 0.5f;
                const f32 lblY = hbLayout.bar.y - lblH - 6.0f;
                pushUiRect(uiVerts_, lblX, lblY, lblW, lblH, kUiBg);
                pushUiBorderRect(uiVerts_, lblX, lblY, lblW, lblH, 1.0f, kUiBorder);
                pushUiText(uiVerts_, lblX + 8.0f, lblY + 5.0f, kScaleSub, selLabel, kUiText);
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

            const BlockId slotBlock = hotbar.slots[i];
            if (isSolidBlock(slotBlock)) {
                pushUiIsometricBlockIcon(
                    uiVerts_,
                    glm::vec2{sr.x + sr.w * 0.5f, sr.y + sr.h * 0.52f},
                    16.0f,
                    slotBlock);
            }

            char digit[2]{static_cast<char>('1' + static_cast<int>(i)), '\0'};
            pushUiText(uiVerts_, sr.x + 4.0f, sr.y + 4.0f, 1.0f, digit, selected ? kUiText : kUiTextSub);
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
            std::snprintf(searchDisplay, sizeof(searchDisplay), "SEARCH BLOCKS...%s", blinkOn ? "-" : "");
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

        // Filtered block grid (6x5 = 30 slots)
        BlockId hoveredBlock = BlockId::Air;
        const std::size_t maxVisible = static_cast<std::size_t>(CreativeCatalogLayout::kCols * CreativeCatalogLayout::kRows);
        const std::size_t totalVisible = std::min(pauseOverlay.filteredBlocks.size(), maxVisible);
        for (std::size_t idx = 0; idx < maxVisible; ++idx) {
            const i32 col = static_cast<i32>(idx % static_cast<std::size_t>(CreativeCatalogLayout::kCols));
            const i32 row = static_cast<i32>(idx / static_cast<std::size_t>(CreativeCatalogLayout::kCols));
            const UiRect cr = cat.cellRect(col, row);
            const bool hasBlock = (idx < totalVisible);
            const bool hov = hasBlock && cr.contains(pauseOverlay.mouseX, pauseOverlay.mouseY);
            pushUiRect(uiVerts_, cr.x, cr.y, cr.w, cr.h, hov ? kBtnHov : kBtnDef);
            pushUiBorderRect(uiVerts_, cr.x, cr.y, cr.w, cr.h, 1.0f, hov ? kBtnBorderHov : kUiBorder);

            if (hasBlock) {
                const BlockId bid = pauseOverlay.filteredBlocks[idx];
                pushUiIsometricBlockIcon(
                    uiVerts_,
                    glm::vec2{cr.x + cr.w * 0.5f, cr.y + cr.h * 0.52f},
                    17.0f,
                    bid);
                if (hov) {
                    hoveredBlock = bid;
                }
            }
        }

        // Footer hint or hovered block name
        const f32 footerY = cat.panel.y + cat.panel.h - 24.0f;
        if (isSolidBlock(hoveredBlock)) {
            char hovBuf[96]{};
            std::snprintf(hovBuf, sizeof(hovBuf), "%s  -  CLICK TO PICK / SHIFT-CLICK TO HOTBAR", blockName(hoveredBlock));
            pushUiText(uiVerts_, cat.panel.x + 18.0f, footerY, 1.35f, hovBuf, kUiText);
        } else {
            pushUiText(
                uiVerts_,
                cat.panel.x + 18.0f,
                footerY,
                1.35f,
                "CLICK BLOCK THEN HOTBAR SLOT  /  RMB SLOT CLEAR  /  ESC CLOSE",
                kUiTextSub);
        }

        // Floating 3D mini-cube icon attached to cursor when holding a picked block
        if (isSolidBlock(pauseOverlay.cursorBlock) && pauseOverlay.mouseX >= 0.0f) {
            pushUiIsometricBlockIcon(
                uiVerts_,
                glm::vec2{pauseOverlay.mouseX, pauseOverlay.mouseY},
                18.0f,
                pauseOverlay.cursorBlock);
        }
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
        drawPauseBtn(layout.mainMenuBtn, "MAIN MENU");
        drawPauseBtn(layout.exitBtn, "EXIT");
    }

    flushUiVerts(framebufferWidth, framebufferHeight);
}

} // namespace voxel
