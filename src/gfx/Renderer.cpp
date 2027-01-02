#include "gfx/Renderer.hpp"

#include "gfx/Shader.hpp"
#include "gfx/TextureLoader.hpp"
#include "gfx/UiGeometryBuilder.hpp"
#if defined(VOXEL_HAS_VULKAN) && VOXEL_HAS_VULKAN
#include "gfx/vk/VkContext.hpp"
#include "gfx/vk/VkRenderer.hpp"
#endif

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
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

#ifndef NDEBUG
void GLAD_API_PTR glDebugCallback(
    GLenum source,
    GLenum type,
    GLuint id,
    GLenum severity,
    GLsizei length,
    const GLchar* message,
    const void* userParam) {
    (void)source;
    (void)type;
    (void)id;
    (void)length;
    (void)userParam;
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) {
        return;
    }
    std::fprintf(stderr, "[GL DEBUG] %s\n", message);
}
#endif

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
        glGetUniformLocation(programId, "u_WeatherParams"),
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
    if (locs.weatherParams >= 0) {
        glProgramUniform4fv(programId, locs.weatherParams, 1, glm::value_ptr(sky.weatherParams));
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

GraphicsBootstrap prepareGraphicsBackend(GraphicsBackend requested) {
    GraphicsBootstrap out{};
    out.requestedBackend = requested;
#if defined(VOXEL_HAS_VULKAN) && VOXEL_HAS_VULKAN
    if (requested != GraphicsBackend::OpenGL) {
        const auto probe = vk::probeVulkan13Support();
        if (probe.supported) {
            out.resolvedBackend = GraphicsBackend::Vulkan;
            out.windowFlags = SDL_WINDOW_VULKAN;
            return out;
        }
        out.fallbackNotice =
            "Vulkan 1.3 unavailable (" + probe.reason + "); falling back to OpenGL 4.6 DSA.";
    }
#else
    if (requested == GraphicsBackend::Vulkan) {
        out.fallbackNotice = "Vulkan backend disabled at build time; falling back to OpenGL 4.6 DSA.";
    }
#endif
    out.resolvedBackend = GraphicsBackend::OpenGL;
    out.windowFlags = SDL_WINDOW_OPENGL;

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 6);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#ifndef NDEBUG
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif
    return out;
}

std::unique_ptr<IRenderer> createRenderer(
    GraphicsBackend resolvedBackend,
    SDL_Window* window,
    const std::filesystem::path& assetsDir) {
#if defined(VOXEL_HAS_VULKAN) && VOXEL_HAS_VULKAN
    if (resolvedBackend == GraphicsBackend::Vulkan) {
        return std::make_unique<vk::VkRenderer>(window, assetsDir);
    }
#else
    (void)resolvedBackend;
#endif
    return std::make_unique<Renderer>(window, assetsDir);
}

Renderer::Renderer(SDL_Window* window, const std::filesystem::path& assetsDir)
    : window_(window),
      glContext_(window) {
    if (!SDL_GL_MakeCurrent(window_, glContext_.get())) {
        throw std::runtime_error(std::string("SDL_GL_MakeCurrent failed: ") + SDL_GetError());
    }
    SDL_GL_SetSwapInterval(0); // Uncapped by default (use /vsync off|adaptive|on in console)

    const int glVer = gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress));
    if (glVer == 0) {
        throw std::runtime_error("Failed to initialize OpenGL 4.6 via GLAD");
    }

#ifndef NDEBUG
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(glDebugCallback, nullptr);
#endif

    const auto* gpuRenderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const auto* gpuVersion = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    gpuDeviceName_ = gpuRenderer ? gpuRenderer : "unknown";
    std::printf(
        "OpenGL initialized: %s | %s\n",
        gpuDeviceName_.c_str(),
        gpuVersion ? gpuVersion : "unknown");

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
    locSkyWeather_ = glGetUniformLocation(skyProgram_.id(), "u_WeatherParams");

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

        const std::array<std::pair<ToolKind, const char*>, 16> kToolFiles{{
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
            {ToolKind::WildBerry,     "wild_berry.bbmodel"},
            {ToolKind::WildMushroom,  "wild_mushroom.bbmodel"},
            {ToolKind::WildHerb,      "wild_herb.bbmodel"},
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

        // Load 8 Volumetric 3D Terrestrial Flora Archetypes (42 species via PlantRegistry!)
        constexpr std::array<const char*, kFloraPropKindCount> kFloraPropFiles{{
            "flora_berry_bush", "flora_cactus_tall", "flora_cactus_barrel", "flora_mushroom_cap",
            "flora_mushroom_cluster", "flora_woody_shrub", "flora_agave_rosette", "flora_wild_crop",
        }};
        for (std::size_t fi = 0U; fi < kFloraPropKindCount; ++fi) {
            const std::filesystem::path bbPath = propsDir / (std::string(kFloraPropFiles[fi]) + ".bbmodel");
            const std::filesystem::path pngPath = propsDir / (std::string(kFloraPropFiles[fi]) + ".png");
            if (!std::filesystem::exists(bbPath)) {
                continue;
            }
            if (std::filesystem::exists(pngPath)) {
                floraPropTex_[fi] = loadRgbaTexture2D(pngPath, true);
            }
            const BbModelData mdl = loadBbModel(bbPath);
            const i32 bi = mdl.findBone("prop_0");
            if (bi >= 0) {
                const BbBone& bone = mdl.bones[static_cast<std::size_t>(bi)];
                floraPropMeshes_[fi] = uploadInstancedPropMesh(bone.vertices, bone.indices);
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

    // Bake crisp anti-aliased TrueType UI Font Atlas (512x512 RGBA8, linear filtering)
    uiFont_.init(assetsDir);
    uiFontTex_ = gl::createTexture(GL_TEXTURE_2D);
    glTextureStorage2D(
        uiFontTex_.id(),
        1,
        GL_RGBA8,
        static_cast<GLsizei>(uiFont_.width()),
        static_cast<GLsizei>(uiFont_.height()));
    glTextureSubImage2D(
        uiFontTex_.id(),
        0,
        0,
        0,
        static_cast<GLsizei>(uiFont_.width()),
        static_cast<GLsizei>(uiFont_.height()),
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        uiFont_.rgbaPixels().data());
    glTextureParameteri(uiFontTex_.id(), GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(uiFontTex_.id(), GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(uiFontTex_.id(), GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(uiFontTex_.id(), GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
}

i32 Renderer::setVsyncMode(i32 mode) noexcept {
    if (mode == 0) {
        SDL_GL_SetSwapInterval(0);
        return 0;
    }
    if (mode < 0) {
        if (SDL_GL_SetSwapInterval(-1)) {
            return -1;
        }
        SDL_GL_SetSwapInterval(1);
        return 1;
    }
    SDL_GL_SetSwapInterval(1);
    return 1;
}

void Renderer::presentFrame() noexcept {
    if (window_ != nullptr) {
        SDL_GL_SwapWindow(window_);
    }
}

bool Renderer::captureFramebufferRgb(int width, int height, std::vector<u8>& outTopDownRgb) const {
    if (width <= 0 || height <= 0) {
        return false;
    }
    const std::size_t rowBytes = static_cast<std::size_t>(width) * 3U;
    const std::size_t totalBytes = rowBytes * static_cast<std::size_t>(height);
    std::vector<u8> rawRgb(totalBytes);
    outTopDownRgb.resize(totalBytes);

    glFinish();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, rawRgb.data());
    glPixelStorei(GL_PACK_ALIGNMENT, 4);

    for (int row = 0; row < height; ++row) {
        const std::size_t srcRow = static_cast<std::size_t>(height - 1 - row) * rowBytes;
        const std::size_t dstRow = static_cast<std::size_t>(row) * rowBytes;
        std::memcpy(outTopDownRgb.data() + dstRow, rawRgb.data() + srcRow, rowBytes);
    }
    return true;
}

bool Renderer::checkGpuErrors(std::string& outError) const {
    const GLenum glErr = glGetError();
    if (glErr == GL_NO_ERROR) {
        outError.clear();
        return true;
    }
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "GL error 0x%X", static_cast<unsigned>(glErr));
    outError = buf;
    return false;
}

void Renderer::releaseMesh(u64 meshId) noexcept {
    if (meshId != 0ULL) {
        pooledMeshes_.erase(meshId);
    }
}

const Renderer::GlPooledMesh* Renderer::lookupMesh(u64 meshId) const noexcept {
    if (meshId == 0ULL) {
        return nullptr;
    }
    const auto it = pooledMeshes_.find(meshId);
    return (it != pooledMeshes_.end()) ? &it->second : nullptr;
}

ChunkGpuMesh Renderer::uploadChunkMesh(const ChunkMeshData& meshData) {
    ChunkGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    GlPooledMesh pooled{};
    pooled.vao = gl::createVertexArray();
    pooled.vbo = gl::createBuffer();
    pooled.ebo = gl::createBuffer();

    glNamedBufferStorage(
        pooled.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(ChunkVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        pooled.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(pooled.vao.id(), 0, pooled.vbo.id(), 0, static_cast<GLsizei>(sizeof(ChunkVertex)));
    glVertexArrayElementBuffer(pooled.vao.id(), pooled.ebo.id());

    glEnableVertexArrayAttrib(pooled.vao.id(), 0);
    glVertexArrayAttribFormat(pooled.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, pos)));
    glVertexArrayAttribBinding(pooled.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 1);
    glVertexArrayAttribFormat(pooled.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, normal)));
    glVertexArrayAttribBinding(pooled.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 2);
    glVertexArrayAttribFormat(pooled.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, uv)));
    glVertexArrayAttribBinding(pooled.vao.id(), 2, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 3);
    glVertexArrayAttribFormat(pooled.vao.id(), 3, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, biomeColor)));
    glVertexArrayAttribBinding(pooled.vao.id(), 3, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 4);
    glVertexArrayAttribFormat(pooled.vao.id(), 4, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, tintMode)));
    glVertexArrayAttribBinding(pooled.vao.id(), 4, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 5);
    glVertexArrayAttribFormat(pooled.vao.id(), 5, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(ChunkVertex, ao)));
    glVertexArrayAttribBinding(pooled.vao.id(), 5, 0);

    const u64 meshId = nextMeshId_++;
    pooledMeshes_.emplace(meshId, std::move(pooled));
    gpu.mesh = GpuMeshToken{this, meshId};
    gpu.opaqueIndexCount = meshData.opaqueIndexCount;
    gpu.indexCount = static_cast<u32>(meshData.indices.size());
    return gpu;
}

LodGpuMesh Renderer::uploadLodMesh(const LodMeshData& meshData) {
    LodGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    GlPooledMesh pooled{};
    pooled.vao = gl::createVertexArray();
    pooled.vbo = gl::createBuffer();
    pooled.ebo = gl::createBuffer();

    glNamedBufferStorage(
        pooled.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(LodVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        pooled.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(pooled.vao.id(), 0, pooled.vbo.id(), 0, static_cast<GLsizei>(sizeof(LodVertex)));
    glVertexArrayElementBuffer(pooled.vao.id(), pooled.ebo.id());

    glEnableVertexArrayAttrib(pooled.vao.id(), 0);
    glVertexArrayAttribFormat(pooled.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, pos)));
    glVertexArrayAttribBinding(pooled.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 1);
    glVertexArrayAttribFormat(pooled.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, normal)));
    glVertexArrayAttribBinding(pooled.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 2);
    glVertexArrayAttribFormat(pooled.vao.id(), 2, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, color)));
    glVertexArrayAttribBinding(pooled.vao.id(), 2, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 3);
    glVertexArrayAttribFormat(pooled.vao.id(), 3, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, waterMeta)));
    glVertexArrayAttribBinding(pooled.vao.id(), 3, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 4);
    glVertexArrayAttribFormat(pooled.vao.id(), 4, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(LodVertex, detailMeta)));
    glVertexArrayAttribBinding(pooled.vao.id(), 4, 0);

    const u64 meshId = nextMeshId_++;
    pooledMeshes_.emplace(meshId, std::move(pooled));
    gpu.mesh = GpuMeshToken{this, meshId};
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

WaterGpuMesh Renderer::uploadWaterMesh(const WaterMeshData& meshData) {
    WaterGpuMesh gpu{};
    if (meshData.empty()) {
        return gpu;
    }

    GlPooledMesh pooled{};
    pooled.vao = gl::createVertexArray();
    pooled.vbo = gl::createBuffer();
    pooled.ebo = gl::createBuffer();

    glNamedBufferStorage(
        pooled.vbo.id(),
        static_cast<GLsizeiptr>(meshData.vertices.size() * sizeof(WaterVertex)),
        meshData.vertices.data(),
        0);
    glNamedBufferStorage(
        pooled.ebo.id(),
        static_cast<GLsizeiptr>(meshData.indices.size() * sizeof(u32)),
        meshData.indices.data(),
        0);

    glVertexArrayVertexBuffer(pooled.vao.id(), 0, pooled.vbo.id(), 0, static_cast<GLsizei>(sizeof(WaterVertex)));
    glVertexArrayElementBuffer(pooled.vao.id(), pooled.ebo.id());

    glEnableVertexArrayAttrib(pooled.vao.id(), 0);
    glVertexArrayAttribFormat(pooled.vao.id(), 0, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, pos)));
    glVertexArrayAttribBinding(pooled.vao.id(), 0, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 1);
    glVertexArrayAttribFormat(pooled.vao.id(), 1, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, normal)));
    glVertexArrayAttribBinding(pooled.vao.id(), 1, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 2);
    glVertexArrayAttribFormat(pooled.vao.id(), 2, 2, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, flowVel)));
    glVertexArrayAttribBinding(pooled.vao.id(), 2, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 3);
    glVertexArrayAttribFormat(pooled.vao.id(), 3, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, depth)));
    glVertexArrayAttribBinding(pooled.vao.id(), 3, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 4);
    glVertexArrayAttribFormat(pooled.vao.id(), 4, 1, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, foam)));
    glVertexArrayAttribBinding(pooled.vao.id(), 4, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 5);
    glVertexArrayAttribFormat(pooled.vao.id(), 5, 3, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, waterTint)));
    glVertexArrayAttribBinding(pooled.vao.id(), 5, 0);

    glEnableVertexArrayAttrib(pooled.vao.id(), 6);
    glVertexArrayAttribFormat(pooled.vao.id(), 6, 4, GL_FLOAT, GL_FALSE, static_cast<GLuint>(offsetof(WaterVertex, oceanWaveMeta)));
    glVertexArrayAttribBinding(pooled.vao.id(), 6, 0);

    const u64 meshId = nextMeshId_++;
    pooledMeshes_.emplace(meshId, std::move(pooled));
    gpu.mesh = GpuMeshToken{this, meshId};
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
    const std::array<std::vector<BirdRenderInstance>, kBirdArchetypeCount>* birdBuckets,
    std::span<const GroundPlacedItemRenderInstance> placedGroundItems) {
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
    // Exact analytic sky ray-basis matrix (zero glm::inverse / near-far float32 cancellation -> rock-solid sky!)
    const glm::mat3 invRotView = glm::transpose(glm::mat3(viewMat));
    const f32 tanHalfY = std::tan(glm::radians(camera.fovDeg) * 0.5f);
    const f32 tanHalfX = tanHalfY * aspect;
    glm::mat4 invRotViewProj{0.0f};
    invRotViewProj[0] = glm::vec4(invRotView[0] * tanHalfX, 0.0f);
    invRotViewProj[1] = glm::vec4(invRotView[1] * tanHalfY, 0.0f);
    invRotViewProj[2] = glm::vec4(-invRotView[2],           0.0f);
    invRotViewProj[3] = glm::vec4(0.0f, 0.0f, 0.0f,         1.0f);
    const Frustum frustum = Frustum::fromViewProj(viewProj);
    const glm::vec3 sunDir = sky.shadowLightDir;
    const glm::vec3 chunkExtent{static_cast<f32>(kChunkSize), static_cast<f32>(kChunkSize) + 1.05f, static_cast<f32>(kChunkSize)};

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
        const glm::vec3 rawRight = glm::cross(camFwd, glm::vec3{0.0f, 1.0f, 0.0f});
        const glm::vec3 rightVec = (glm::dot(rawRight, rawRight) > 1e-5f) ? glm::normalize(rawRight) : glm::vec3{1.0f, 0.0f, 0.0f};
        const glm::vec3 torchPos = playerState.hideHead
            ? (camTransform.position + camFwd * 0.55f + rightVec * 0.28f - glm::vec3{0.0f, 0.06f, 0.0f})
            : (playerState.worldPos + glm::vec3{0.0f, 1.48f, 0.0f} + camFwd * 0.42f + rightVec * 0.30f);
        const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
        pointLights.posRadius[outIdx] = glm::vec4{torchPos, 18.5f * (0.96f + 0.04f * flicker)};
        pointLights.color[outIdx] = glm::vec4{glm::vec3{5.40f, 2.65f, 0.96f} * flicker, 1.0f};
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
                const f32 radius = 19.5f * (0.95f + 0.05f * flicker);
                const glm::vec3 lightRgb = glm::vec3{4.60f, 2.10f, 0.72f} * (flicker * stageBoost);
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
                    ? glm::vec3{0.0f, 0.68f, 0.0f}
                    : glm::vec3{
                          static_cast<f32>(pt.attachNormal.x) * 0.24f,
                          0.50f,
                          static_cast<f32>(pt.attachNormal.z) * 0.24f,
                      };
                const glm::vec3 lightPos = pt.worldPos + tipOffset;
                const std::size_t outIdx = static_cast<std::size_t>(pointLights.count);
                pointLights.posRadius[outIdx] = glm::vec4{lightPos, 17.5f * (0.96f + 0.04f * flicker)};
                pointLights.color[outIdx] = glm::vec4{glm::vec3{5.10f, 2.48f, 0.88f} * flicker, 1.0f};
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
        const GlPooledMesh* pm = lookupMesh(gpuMesh.mesh.id());
        if (pm == nullptr) {
            continue;
        }
        const glm::mat4 model = glm::translate(glm::mat4{1.0f}, worldOrigin);
        glProgramUniformMatrix4fv(shadowBlockProgram_.id(), locShadowBlockModel_, 1, GL_FALSE, glm::value_ptr(model));
        glBindVertexArray(pm->vao.id());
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
                hudWind.globalSpeedMs);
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
        const GlPooledMesh* pm = lookupMesh(gpuMesh.mesh.id());
        if (pm == nullptr) {
            continue;
        }
        const glm::vec3 d = (worldOrigin + glm::vec3{8.0f}) - camTransform.position;
        visibleChunks.push_back(VisibleChunkDraw{
            worldOrigin,
            pm->vao.id(),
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
            const GlPooledMesh* pm = lookupMesh(gpuMesh.mesh.id());
            if (pm == nullptr) {
                continue;
            }
            const glm::vec3 center = (tag.boundsMin + tag.boundsMax) * 0.5f;
            const glm::vec3 d = center - camTransform.position;
            visibleLod.push_back(VisibleLodDraw{
                pm->vao.id(),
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
                hudWind.globalSpeedMs);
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
                hudWind.globalSpeedMs);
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
    const bool drawPlacedGroundItems = !placedGroundItems.empty();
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
        drawPlacedGroundItems ||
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
            const bool useTorchHoldPose =
                !useFireActionAnim &&
                !useEquipAnim &&
                !useCombatPose &&
                !useFishingPose &&
                playerState.heldItem.isTool() &&
                (playerState.heldItem.tool == ToolKind::TorchLit ||
                 playerState.heldItem.tool == ToolKind::TorchUnlit) &&
                (playerState.swingProgress01 <= 0.0f);
            const f32 combatBlendW = useCombatPose ? std::clamp(playerState.combatPose.blendWeight, 0.0f, 1.0f) : 0.0f;
            f32 rightArmDampen = 0.0f;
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
                    // TorchDip: smoothly reach out and hold/dip the torch head steadily into the fire source for 1.5s!
                    const f32 ease = std::clamp(p / 0.22f, 0.0f, 1.0f);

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
                        glm::vec3{66.0f * ease + fpsPitch, 14.0f * ease, -6.0f * ease},
                        glm::vec3{0.0f, -0.02f * ease, -0.10f * ease},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{22.0f * ease, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -34.0f * ease;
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
            } else if (useTorchHoldPose) {
                // Steady upright torch-bearer hold: completely cancels right-arm walk/run/idle swing & torso sway
                const f32 uprightScale = 1.0f - std::max({
                    std::clamp(playerState.proneBlend, 0.0f, 1.0f),
                    std::clamp(playerState.swimBlend, 0.0f, 1.0f),
                    std::clamp(playerState.climbBlend, 0.0f, 1.0f)});
                rightArmDampen = uprightScale;
                if (playerState.hideHead) {
                    const f32 pitchAssist = std::clamp(playerState.headPitchDeg * 0.35f, -20.0f, 26.0f);
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{(44.0f + pitchAssist) * uprightScale, 4.0f * uprightScale, -6.0f * uprightScale},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{28.0f * uprightScale, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = (-6.0f - pitchAssist * 0.65f) * uprightScale;
                } else {
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{48.0f * uprightScale, 4.0f * uprightScale, -4.0f * uprightScale},
                        glm::vec3{0.0f},
                    };
                    overrides[overrideCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{28.0f * uprightScale, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -10.0f * uprightScale;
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
            pose.rightArmDampen01 = rightArmDampen;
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
                    f32 wristPitchDeg = (useFireActionAnim || useEquipAnim || useFishingPose || useTorchHoldPose)
                        ? equipWristPitchDeg
                        : (useCombatPose ? (playerState.combatPose.weaponPitchDeg * combatBlendW) : 0.0f);
                    f32 wristRollDeg  = (useFireActionAnim || useEquipAnim || useFishingPose || useTorchHoldPose)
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
                        glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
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
                                    glProgramUniform1f(propProgram_.id(), locPropLit_, 1.0f);
                                    glProgramUniform3f(propProgram_.id(), locPropTintColor_, 2.65f * fl, 1.48f * fl, 0.42f * fl);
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
                        glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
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

        if (drawPlacedGroundItems) {
            if (locPropCharAmount_ >= 0) {
                glProgramUniform1f(propProgram_.id(), locPropCharAmount_, 0.0f);
            }
            std::vector<glm::mat4> itemMats;
            itemMats.reserve(16U);
            for (const GroundPlacedItemRenderInstance& gi : placedGroundItems) {
                const glm::vec3 bMin = gi.worldPos - glm::vec3{0.65f, 0.15f, 0.65f};
                const glm::vec3 bMax = gi.worldPos + glm::vec3{0.65f, 1.35f, 0.65f};
                if (!frustum.intersectsAabb(bMin, bMax)) {
                    continue;
                }
                const std::size_t idx = static_cast<std::size_t>(gi.tool);
                if (idx >= toolModels_.size()) continue;
                const ToolGpuModel& tm = toolModels_[idx];
                if (tm.handleMesh.indexCount == 0U && tm.bladeMesh.indexCount == 0U) continue;
                const bool hasTex = static_cast<bool>(tm.texture);
                glBindTextureUnit(0, hasTex ? tm.texture.id() : whiteTex_.id());
                const MetalMaterialInfo mi = metalMaterialInfo(isFlintOnlyTool(gi.tool) ? MetalType::Flint : gi.metal);

                itemMats.clear();
                appendPlacedGroundItemMatrices(gi, tm.boundsMin, tm.boundsMax, itemMats);
                for (const glm::mat4& mat : itemMats) {
                    glProgramUniformMatrix4fv(propProgram_.id(), locPropModel_, 1, GL_FALSE, glm::value_ptr(mat));
                    if (tm.handleMesh.indexCount > 0U) {
                        glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
                        if (locPropTintColor_ >= 0) {
                            const glm::vec3 ht = hasTex ? glm::vec3{1.0f} : glm::vec3{0.46f, 0.30f, 0.16f};
                            glProgramUniform3fv(propProgram_.id(), locPropTintColor_, 1, glm::value_ptr(ht));
                        }
                        glBindVertexArray(tm.handleMesh.vao.id());
                        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.handleMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                        stats.trianglesDrawn += tm.handleMesh.indexCount / 3U;
                    }
                    if (tm.bladeMesh.indexCount > 0U) {
                        glm::vec3 bladeCol = mi.bladeColor;
                        f32 bladeLit = 0.0f;
                        if (gi.tool == ToolKind::TorchLit) {
                            const f32 fl = 0.90f + 0.10f * std::sin(timeSec * 19.0f);
                            bladeCol = glm::vec3{2.65f * fl, 1.48f * fl, 0.42f * fl};
                            bladeLit = 1.0f;
                        } else if (gi.tool == ToolKind::TorchUnlit) {
                            bladeCol = glm::vec3{0.30f, 0.25f, 0.22f};
                        } else if (gi.tool == ToolKind::Paintbrush) {
                            bladeCol = gi.paintTipColor;
                        } else if (hasTex && (isFlintOnlyTool(gi.tool) || isFireStarterTool(gi.tool))) {
                            bladeCol = glm::vec3{1.0f};
                        } else if (hasTex) {
                            bladeCol = glm::min(glm::vec3(1.45f), mi.bladeColor * 1.28f);
                        }
                        glProgramUniform1f(propProgram_.id(), locPropLit_, bladeLit);
                        if (locPropTintColor_ >= 0) {
                            glProgramUniform3fv(propProgram_.id(), locPropTintColor_, 1, glm::value_ptr(bladeCol));
                        }
                        glBindVertexArray(tm.bladeMesh.vao.id());
                        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(tm.bladeMesh.indexCount), GL_UNSIGNED_INT, nullptr);
                        stats.trianglesDrawn += tm.bladeMesh.indexCount / 3U;
                    }
                }
            }
            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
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
                            glProgramUniform1f(propProgram_.id(), locPropLit_, 1.0f);
                            glProgramUniform3f(propProgram_.id(), locPropTintColor_, 2.65f * fl, 1.48f * fl, 0.42f * fl);
                        } else {
                            glProgramUniform1f(propProgram_.id(), locPropLit_, 0.0f);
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
        glBlendFunc(GL_DST_COLOR, GL_ZERO); // Multiplicative darken â€” authentic Minecraft destroy_stage look!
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
            for (std::size_t fi = 0U; fi < kFloraPropKindCount; ++fi) {
                floraPropInstances_[fi].clear();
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
                    if (isFloraPropKind(prop.kind) && prop.scale.y < 0.02f) {
                        continue;
                    }
                    const glm::vec3 d = prop.worldPos - camTransform.position;
                    if (glm::dot(d, d) > kMaxPropDistSq) {
                        continue;
                    }
                    const std::size_t vIdx = static_cast<std::size_t>(prop.variant % 4U);
                    const f32 packedW = isFloraPropKind(prop.kind)
                        ? (static_cast<f32>(prop.fruitMode) + std::clamp(prop.swayWeight, 0.0f, 0.90f))
                        : std::clamp(prop.swayWeight, 0.0f, 0.90f);
                    const GroundPropGpuInstance inst{
                        glm::vec4{prop.worldPos, prop.yawRad},
                        glm::vec4{prop.scale, packedW},
                        glm::vec4{prop.tint, 1.0f + prop.glowStrength},
                    };
                    if (isFloraPropKind(prop.kind)) {
                        floraPropInstances_[floraPropKindIndex(prop.kind)].push_back(inst);
                    } else if (isReefPropKind(prop.kind)) {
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
            if (!anyGroundProps) {
                for (std::size_t fi = 0U; fi < kFloraPropKindCount; ++fi) {
                    if (!floraPropInstances_[fi].empty()) {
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

                // Draw all 8 3D Volumetric Terrestrial Flora Archetypes (42 species via PlantRegistry!)
                for (std::size_t fi = 0U; fi < kFloraPropKindCount; ++fi) {
                    const auto& insts = floraPropInstances_[fi];
                    InstancedTreeMesh& m = floraPropMeshes_[fi];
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
                    glBindTextureUnit(0, floraPropTex_[fi] ? floraPropTex_[fi].id() : whiteTex_.id());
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

    // Pass 3.8: Procedural Skybox (4-stop gradient + Sun + Twinkling Stars; Aurora disabled for now)
    // Drawn AFTER all opaque geometry with GL_LEQUAL & depthMask=false -> zero overdraw on terrain pixels!
    constexpr bool kEnableAuroraPass = false;
    if (kEnableAuroraPass && sky.nightVisibility > 0.002f) {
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
        if (locSkyWeather_ >= 0) {
            glProgramUniform4fv(skyProgram_.id(), locSkyWeather_, 1, glm::value_ptr(sky.weatherParams));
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
            if (const GlPooledMesh* pm = lookupMesh(wgpu.mesh.id()); pm != nullptr) {
                glBindVertexArray(pm->vao.id());
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(wgpu.indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += wgpu.indexCount / 3U;
            }
        }

        if (!dynamicWaterMesh_.empty()) {
            if (const GlPooledMesh* pm = lookupMesh(dynamicWaterMesh_.mesh.id()); pm != nullptr) {
                glBindVertexArray(pm->vao.id());
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(dynamicWaterMesh_.indexCount), GL_UNSIGNED_INT, nullptr);
                stats.trianglesDrawn += dynamicWaterMesh_.indexCount / 3U;
            }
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
                        ic.paintTipColor.r,
                        ic.paintTipColor.g,
                        ic.paintTipColor.b);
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

void Renderer::renderUiFrame(int framebufferWidth, int framebufferHeight, const UiFrameData& frame) {
    // Layer 0: base monochrome glass panels, icons & anti-aliased TTF text
    if (!frame.baseGeom.empty()) {
        uiVerts_ = frame.baseGeom;
        flushUiVerts(framebufferWidth, framebufferHeight, blockAtlas_.id());
    }
    if (!frame.baseText.empty()) {
        uiVerts_ = frame.baseText;
        flushUiVerts(framebufferWidth, framebufferHeight, uiFontTex_.id());
    }
    // 3D Blockbench slot tool icons + optional live 3D Character Portrait
    if (!frame.baseToolIcons.empty()) {
        renderUiToolIcons(framebufferWidth, framebufferHeight, frame.baseToolIcons);
    }
    if (frame.charPreview.has_value()) {
        const UiCharacterPreviewReq& cp = *frame.charPreview;
        activePaintIconTipColor_ = cp.paintTipColor;
        renderUiPlayerPreview(
            framebufferWidth,
            framebufferHeight,
            cp.box,
            cp.mouseX,
            cp.mouseY,
            cp.timeSec,
            cp.heldItem,
            cp.backHolster,
            cp.bodyType,
            cp.hairStyleIdx,
            cp.hairColor,
            cp.overrideYawDeg);
    }
    // Layer 1: top overlays (tooltips, dragged cursor icons, modal dialogs, world map)
    if (!frame.overlayGeom.empty()) {
        uiVerts_ = frame.overlayGeom;
        flushUiVerts(framebufferWidth, framebufferHeight, blockAtlas_.id());
    }
    if (!frame.overlayText.empty()) {
        uiVerts_ = frame.overlayText;
        flushUiVerts(framebufferWidth, framebufferHeight, uiFontTex_.id());
    }
    if (!frame.overlayToolIcons.empty()) {
        renderUiToolIcons(framebufferWidth, framebufferHeight, frame.overlayToolIcons);
    }
    uiVerts_.clear();
}

void Renderer::renderMenuScreen(int framebufferWidth, int framebufferHeight, const MenuUiState& menu) {
    const int safeW = std::max(1, framebufferWidth);
    const int safeH = std::max(1, framebufferHeight);
    glViewport(0, 0, safeW, safeH);
    glClearColor(0.02f, 0.024f, 0.036f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    UiBackendBadgeInfo badge{};
    badge.backendName = backendDisplayName();
    badge.deviceName = gpuDeviceName_;
    badge.gpuTimeMs = lastGpuTimeMs_;
    badge.hasScaffoldModel = (scaffoldIconModel_.handleMesh.indexCount > 0U);
    UiComposer::composeMenu(uiFont_, safeW, safeH, menu, badge, uiFrame_);
    renderUiFrame(safeW, safeH, uiFrame_);
}

void Renderer::renderHud(
    const glm::vec3& cameraPos,
    const glm::vec3& cameraForward,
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
    activePaintIconTipColor_ = playerState.paintBrushTipColor;
    UiBackendBadgeInfo badge{};
    badge.backendName = backendDisplayName();
    badge.deviceName = gpuDeviceName_;
    badge.gpuTimeMs = lastGpuTimeMs_;
    badge.hasScaffoldModel = (scaffoldIconModel_.handleMesh.indexCount > 0U);
    UiComposer::composeHud(
        uiFont_,
        framebufferWidth,
        framebufferHeight,
        cameraPos,
        cameraForward,
        viewProj,
        perfStats,
        sky,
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
        badge,
        uiFrame_);
    renderUiFrame(framebufferWidth, framebufferHeight, uiFrame_);
}

void Renderer::warmupShadersAndCaches() {
    // Force OpenGL GPU driver (especially AMD Windows OpenGL) to finish lazy shader ISA microcode compilation
    // and page all core texture arrays / 3D noise textures into VRAM during the Loading Screen!
    gl::Framebuffer tmpFbo = gl::createFramebuffer();
    gl::Texture tmpColor = gl::createTexture(GL_TEXTURE_2D);
    gl::Texture tmpDepth = gl::createTexture(GL_TEXTURE_2D);
    gl::VertexArray tmpVao = gl::createVertexArray();
    gl::Buffer tmpVbo = gl::createBuffer();

    glTextureStorage2D(tmpColor.id(), 1, GL_RGBA8, 4, 4);
    glTextureStorage2D(tmpDepth.id(), 1, GL_DEPTH_COMPONENT24, 4, 4);
    glNamedFramebufferTexture(tmpFbo.id(), GL_COLOR_ATTACHMENT0, tmpColor.id(), 0);
    glNamedFramebufferTexture(tmpFbo.id(), GL_DEPTH_ATTACHMENT, tmpDepth.id(), 0);

    std::array<f32, 128> zeroVerts{};
    glNamedBufferStorage(tmpVbo.id(), static_cast<GLsizeiptr>(zeroVerts.size() * sizeof(f32)), zeroVerts.data(), 0);
    glVertexArrayVertexBuffer(tmpVao.id(), 0, tmpVbo.id(), 0, static_cast<GLsizei>(16U * sizeof(f32)));
    for (GLuint loc = 0U; loc < 7U; ++loc) {
        glEnableVertexArrayAttrib(tmpVao.id(), loc);
        glVertexArrayAttribFormat(tmpVao.id(), loc, 4, GL_FLOAT, GL_FALSE, 0U);
        glVertexArrayAttribBinding(tmpVao.id(), loc, 0U);
    }

    GLint prevViewport[4]{0, 0, 1280, 720};
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    glBindFramebuffer(GL_FRAMEBUFFER, tmpFbo.id());
    glViewport(0, 0, 4, 4);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    // Bind valid matching-target textures across all shared texture units (0..7)
    if (blockAtlas_) glBindTextureUnit(0, blockAtlas_.id());
    if (loadedColumnMaskTex_) glBindTextureUnit(1, loadedColumnMaskTex_.id());
    if (foliageArrayTex_) glBindTextureUnit(2, foliageArrayTex_.id());
    if (grassArrayTex_) glBindTextureUnit(3, grassArrayTex_.id());
    if (shadowDepthTex_) glBindTextureUnit(4, shadowDepthTex_.id());
    if (skyNoise3DTex_) glBindTextureUnit(5, skyNoise3DTex_.id());
    if (skyVoronoi3DTex_) glBindTextureUnit(6, skyVoronoi3DTex_.id());
    if (auroraColorTex_) glBindTextureUnit(7, auroraColorTex_.id());

    auto warmDraw = [&](const gl::Program& prog, GLuint vaoId) {
        if (!prog || vaoId == 0U) return;
        glUseProgram(prog.id());
        glBindVertexArray(vaoId);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    };

    warmDraw(skyProgram_, skyVao_.id());
    warmDraw(blockProgram_, tmpVao.id());
    warmDraw(leafProgram_, tmpVao.id());
    warmDraw(lodProgram_, tmpVao.id());
    warmDraw(treeProgram_, tmpVao.id());
    warmDraw(grassProgram_, tmpVao.id());
    if (lilyArrayTex_) glBindTextureUnit(3, lilyArrayTex_.id());
    warmDraw(lilyProgram_, tmpVao.id());
    if (fishArrayTex_) glBindTextureUnit(3, fishArrayTex_.id());
    warmDraw(fishProgram_, tmpVao.id());
    if (birdArrayTex_) glBindTextureUnit(3, birdArrayTex_.id());
    warmDraw(birdProgram_, tmpVao.id());
    if (grassArrayTex_) glBindTextureUnit(3, grassArrayTex_.id());
    warmDraw(waterProgram_, tmpVao.id());
    warmDraw(paintOverlayProgram_, tmpVao.id());
    warmDraw(propProgram_, tmpVao.id());
    warmDraw(groundPropProgram_, tmpVao.id());
    warmDraw(thermalCubeProgram_, tmpVao.id());
    warmDraw(outlineProgram_, tmpVao.id());
    warmDraw(debugLineProgram_, tmpVao.id());
    warmDraw(uiProgram_, tmpVao.id());

    // Depth-only shadow programs
    if (shadowFbo_) {
        glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_.id());
        glViewport(0, 0, 4, 4);
        warmDraw(shadowBlockProgram_, tmpVao.id());
        warmDraw(shadowTreeProgram_, tmpVao.id());
        warmDraw(shadowGrassProgram_, tmpVao.id());
    }

    glUseProgram(0);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glFinish();
}

} // namespace voxel
