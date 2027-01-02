#include "gfx/vk/VkRenderer.hpp"

#include "gfx/vk/VkPipelineBuilder.hpp"
#include "gfx/vk/VkResourceUpload.hpp"
#include "gfx/vk/VkShaderModule.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace voxel::vk {

namespace {

struct ObjPropMesh {
    std::vector<BbVertex> vertices;
    std::vector<u32> indices;
};

[[nodiscard]] ObjPropMesh loadObjPropCpu(const std::filesystem::path& objPath) {
    ObjPropMesh out{};
    std::ifstream in(objPath);
    if (!in.is_open()) {
        return out;
    }
    std::vector<glm::vec3> positions;
    std::vector<glm::vec2> texCoords;
    std::vector<glm::vec3> normals;
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 2U || line[0] == '#') continue;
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
                    const std::size_t s2 = tok.find('/', s1 + 1U);
                    if (s2 == std::string::npos) {
                        if (s1 + 1U < tok.size()) vti = std::stoi(tok.substr(s1 + 1U));
                    } else {
                        if (s2 > s1 + 1U) vti = std::stoi(tok.substr(s1 + 1U, s2 - s1 - 1U));
                        if (s2 + 1U < tok.size()) vni = std::stoi(tok.substr(s2 + 1U));
                    }
                }
                BbVertex v{};
                if (vi > 0 && static_cast<std::size_t>(vi) <= positions.size()) {
                    v.pos = positions[static_cast<std::size_t>(vi - 1)];
                }
                if (vti > 0 && static_cast<std::size_t>(vti) <= texCoords.size()) {
                    v.uv = texCoords[static_cast<std::size_t>(vti - 1)];
                }
                if (vni > 0 && static_cast<std::size_t>(vni) <= normals.size()) {
                    v.normal = normals[static_cast<std::size_t>(vni - 1)];
                } else {
                    v.normal = glm::vec3{0.0f, 1.0f, 0.0f};
                }
                faceVerts.push_back(static_cast<u32>(out.vertices.size()));
                out.vertices.push_back(v);
            }
            for (std::size_t i = 1U; i + 1U < faceVerts.size(); ++i) {
                out.indices.push_back(faceVerts[0]);
                out.indices.push_back(faceVerts[i]);
                out.indices.push_back(faceVerts[i + 1U]);
            }
        }
    }
    return out;
}

} // namespace

VkDescriptorSet VkRenderer::allocatePropMaterialSet(VkImageView texView) {
    if (texView == VK_NULL_HANDLE) {
        return matWhiteSet_;
    }
    for (const auto& entry : propMaterialSets_) {
        if (entry.texView == texView) {
            return entry.set;
        }
    }
    VkDescriptorSetLayout layout = materialSetLayout_.get();
    auto ai = vkStruct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = descriptorPool_.get();
    ai.descriptorSetCount = 1U;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    vkCheck(vkAllocateDescriptorSets(ctx_.device(), &ai, &set), "vkAllocateDescriptorSets(propMat)");
    propMaterialSets_.push_back(PropMaterialEntry{set, texView});
    return set;
}

void VkRenderer::initEntityAndPropPipelines(const std::filesystem::path& spvDir) {
    VkDevice dev = ctx_.device();
    VkPipelineLayout layout = pipelineLayout_.get();
    const VkFormat colorFmt = swapchain_.colorFormat();
    const VkFormat depthFmt = swapchain_.depthFormat();

    auto load = [&](const char* name) {
        return loadSpirvShaderModule(dev, spvDir / name);
    };

    // --- 3D Props, Player, Tools, Campfires, Skeletons, Fracture Shards & Crack Overlay ---
    {
        auto vs = load("prop.vert.spv");
        auto fs = load("prop.frag.spv");

        auto baseProp = [&]() {
            return VkPipelineBuilder()
                .setShaders(vs.get(), fs.get())
                .addVertexBinding(0U, static_cast<u32>(sizeof(BbVertex)))
                .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, pos)))
                .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, normal)))
                .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(BbVertex, uv)))
                .setColorFormat(colorFmt)
                .setDepthFormat(depthFmt);
        };

        pipeProp_ = baseProp()
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setBlendMode(BlendMode::AlphaBlend)
            .build(dev, layout, pipelineCache_.get());

        pipePropNoCull_ = baseProp()
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setBlendMode(BlendMode::AlphaBlend)
            .build(dev, layout, pipelineCache_.get());

        pipePropGhost_ = baseProp()
            .setCullMode(VK_CULL_MODE_NONE)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setBlendMode(BlendMode::AlphaBlend)
            .build(dev, layout, pipelineCache_.get());

        pipeCrack_ = baseProp()
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
            .setDepthBias(true)
            .setBlendMode(BlendMode::Multiply)
            .build(dev, layout, pipelineCache_.get());
    }

    // --- Instanced Ground Props & 3D Marine Coral Reefs ---
    {
        auto vs = load("ground_prop.vert.spv");
        auto fs = load("ground_prop.frag.spv");
        pipeGroundProp_ = VkPipelineBuilder()
            .setShaders(vs.get(), fs.get())
            .addVertexBinding(0U, static_cast<u32>(sizeof(BbVertex)), VK_VERTEX_INPUT_RATE_VERTEX)
            .addVertexBinding(1U, static_cast<u32>(sizeof(GroundPropGpuInstance)), VK_VERTEX_INPUT_RATE_INSTANCE)
            .addVertexAttribute(0U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, pos)))
            .addVertexAttribute(1U, 0U, VK_FORMAT_R32G32B32_SFLOAT, static_cast<u32>(offsetof(BbVertex, normal)))
            .addVertexAttribute(2U, 0U, VK_FORMAT_R32G32_SFLOAT, static_cast<u32>(offsetof(BbVertex, uv)))
            .addVertexAttribute(3U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GroundPropGpuInstance, posAndYaw)))
            .addVertexAttribute(4U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GroundPropGpuInstance, scaleAndPad)))
            .addVertexAttribute(5U, 1U, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<u32>(offsetof(GroundPropGpuInstance, tintAndPad)))
            .setCullMode(VK_CULL_MODE_BACK_BIT)
            .setDepthState(true, true, VK_COMPARE_OP_LESS)
            .setColorFormat(colorFmt)
            .setDepthFormat(depthFmt)
            .build(dev, layout, pipelineCache_.get());
    }
}

void VkRenderer::initEntityAndPropAssets(const std::filesystem::path& assetsDir) {
    auto uploadBbMesh = [&](const std::vector<BbVertex>& verts, const std::vector<u32>& indices) -> StaticMesh {
        StaticMesh m{};
        if (verts.empty() || indices.empty()) {
            return m;
        }
        m.vbo = uploadDeviceBuffer(ctx_, verts.data(), verts.size() * sizeof(BbVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        m.ibo = uploadDeviceBuffer(ctx_, indices.data(), indices.size() * sizeof(u32), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        m.indexCount = static_cast<u32>(indices.size());
        return m;
    };

    // 1. Campfire 3 burn stages
    const std::filesystem::path cfPng = assetsDir / "models" / "campfire_unlit.png";
    if (std::filesystem::exists(cfPng)) {
        campfireTex_ = uploadTexture2DFromFile(ctx_, cfPng, true);
        matCampfire_ = allocatePropMaterialSet(campfireTex_.view());
        const std::array<const char*, 3> stages = {"campfire_unlit.obj", "campfire_low.obj", "campfire_empty.obj"};
        for (std::size_t s = 0U; s < 3U; ++s) {
            const auto objP = assetsDir / "models" / stages[s];
            if (std::filesystem::exists(objP)) {
                const auto cpu = loadObjPropCpu(objP);
                campfireMeshes_[s] = uploadBbMesh(cpu.vertices, cpu.indices);
            }
        }
    }

    // 2. Firewood Log + 10 wood species textures
    const std::filesystem::path fwObj = assetsDir / "models" / "firewood_log.obj";
    if (std::filesystem::exists(fwObj)) {
        const auto cpu = loadObjPropCpu(fwObj);
        firewoodMesh_ = uploadBbMesh(cpu.vertices, cpu.indices);
        const std::array<const char*, 10> fwPngs = {
            "firewood_oak.png", "firewood_pine.png", "firewood_birch.png", "firewood_maple.png", "firewood_sakura.png",
            "firewood_acacia.png", "firewood_willow.png", "firewood_redwood.png", "firewood_cypress.png", "firewood_deadwood.png",
        };
        for (std::size_t i = 0U; i < 10U; ++i) {
            const auto p = assetsDir / "models" / fwPngs[i];
            if (std::filesystem::exists(p)) {
                firewoodTexs_[i] = uploadTexture2DFromFile(ctx_, p, true);
                matFirewood_[i] = allocatePropMaterialSet(firewoodTexs_[i].view());
            } else {
                matFirewood_[i] = matWhiteSet_;
            }
        }
    }

    // 3. Articulated Player Rigs (Male + Female)
    auto uploadRigBones = [&](const BbModelData& mdl, std::vector<StaticMesh>& out) {
        out.clear();
        out.resize(mdl.bones.size());
        for (std::size_t bi = 0U; bi < mdl.bones.size(); ++bi) {
            out[bi] = uploadBbMesh(mdl.bones[bi].vertices, mdl.bones[bi].indices);
        }
    };
    const std::filesystem::path playerPath = assetsDir / "models" / "player.bbmodel";
    const std::filesystem::path playerFemPath = assetsDir / "models" / "player_female.bbmodel";
    const std::filesystem::path playerPng = assetsDir / "models" / "player.png";
    if (std::filesystem::exists(playerPng)) {
        playerSkinTex_ = uploadTexture2DFromFile(ctx_, playerPng, false);
    }
    if (std::filesystem::exists(playerPath)) {
        playerModel_ = loadBbModel(playerPath);
        uploadRigBones(playerModel_, playerBoneMeshes_);
        playerBoneMatrices_.resize(playerModel_.bones.size(), glm::mat4{1.0f});
    }
    if (std::filesystem::exists(playerFemPath)) {
        playerFemaleModel_ = loadBbModel(playerFemPath);
        uploadRigBones(playerFemaleModel_, playerFemaleBoneMeshes_);
        if (playerFemaleModel_.bones.size() > playerBoneMatrices_.size()) {
            playerBoneMatrices_.resize(playerFemaleModel_.bones.size(), glm::mat4{1.0f});
        }
    }

    // 4. 8 Attachable 3D Hairstyles
    {
        const std::filesystem::path hairDir = assetsDir / "models" / "hair";
        const std::filesystem::path hPng = hairDir / "hair_tex.png";
        if (std::filesystem::exists(hPng)) {
            hairTex_ = uploadTexture2DFromFile(ctx_, hPng, true);
            matHair_ = allocatePropMaterialSet(hairTex_.view());
        } else {
            matHair_ = matWhiteSet_;
        }
        for (u8 hi = 1U; hi < kHairStyleCount; ++hi) {
            const auto hp = hairDir / ("hair_" + std::to_string(hi) + ".bbmodel");
            if (!std::filesystem::exists(hp)) continue;
            const BbModelData hmdl = loadBbModel(hp);
            const i32 bi = hmdl.findBone("hair");
            if (bi >= 0) {
                hairMeshes_[hi] = uploadBbMesh(
                    hmdl.bones[static_cast<std::size_t>(bi)].vertices,
                    hmdl.bones[static_cast<std::size_t>(bi)].indices);
            }
        }
    }

    // 5. Skeleton Warrior Rig
    {
        const auto skModelP = assetsDir / "models" / "skeleton.bbmodel";
        const auto skPngP = assetsDir / "models" / "skeleton.png";
        if (std::filesystem::exists(skModelP) && std::filesystem::exists(skPngP)) {
            skeletonTex_ = uploadTexture2DFromFile(ctx_, skPngP, true);
            matSkeleton_ = allocatePropMaterialSet(skeletonTex_.view());
            skeletonModel_ = loadBbModel(skModelP);
            skeletonBoneMeshes_.resize(skeletonModel_.bones.size());
            skeletonBoneLocalCenter_.assign(skeletonModel_.bones.size(), glm::vec3{0.0f});
            skeletonBoneLocalHalfExtents_.assign(skeletonModel_.bones.size(), glm::vec3{0.06f});
            skeletonBoneMatrices_.resize(skeletonModel_.bones.size(), glm::mat4{1.0f});
            for (std::size_t bi = 0U; bi < skeletonModel_.bones.size(); ++bi) {
                const BbBone& bone = skeletonModel_.bones[bi];
                if (bone.vertices.empty() || bone.indices.empty()) continue;
                glm::vec3 bMin{1e9f};
                glm::vec3 bMax{-1e9f};
                for (const BbVertex& v : bone.vertices) {
                    bMin = glm::min(bMin, v.pos);
                    bMax = glm::max(bMax, v.pos);
                }
                skeletonBoneLocalCenter_[bi] = 0.5f * (bMin + bMax);
                skeletonBoneLocalHalfExtents_[bi] = glm::max(0.5f * (bMax - bMin), glm::vec3{0.025f});
                skeletonBoneMeshes_[bi] = uploadBbMesh(bone.vertices, bone.indices);
            }
        }
    }

    // 6. All Tools + 4-Segment Flexible Fishing Rod + Bobber
    {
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
            const auto p = toolsDir / fname;
            const std::size_t idx = static_cast<std::size_t>(kind);
            if (!std::filesystem::exists(p) || idx >= toolModels_.size()) continue;
            const BbModelData mdl = loadBbModel(p);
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
                    toolModels_[idx].handleMesh = uploadBbMesh(bone.vertices, bone.indices);
                } else if (bone.name == "blade") {
                    toolModels_[idx].bladeMesh = uploadBbMesh(bone.vertices, bone.indices);
                }
            }
            if (anyVert) {
                toolModels_[idx].boundsMin = bMin;
                toolModels_[idx].boundsMax = bMax;
            }
            auto texP = p;
            texP.replace_extension(".png");
            if (std::filesystem::exists(texP)) {
                toolModels_[idx].tex = uploadTexture2DFromFile(ctx_, texP, true);
                toolModels_[idx].matSet = allocatePropMaterialSet(toolModels_[idx].tex.view());
            } else {
                toolModels_[idx].matSet = matWhiteSet_;
            }
        }

        // 4-segment flexible Fishing Rod
        const auto rodPath = toolsDir / "fishing_rod.bbmodel";
        if (std::filesystem::exists(rodPath)) {
            const BbModelData mdl = loadBbModel(rodPath);
            constexpr std::array<const char*, 4> kSegNames{{"rod_base", "rod_mid1", "rod_mid2", "rod_tip"}};
            std::vector<BbVertex> mergedV;
            std::vector<u32> mergedI;
            glm::vec3 bMin{1e9f};
            glm::vec3 bMax{-1e9f};
            bool anyVert = false;
            for (std::size_t si = 0U; si < 4U; ++si) {
                const i32 bi = mdl.findBone(kSegNames[si]);
                if (bi < 0) continue;
                const BbBone& bone = mdl.bones[static_cast<std::size_t>(bi)];
                fishingRodSegMeshes_[si] = uploadBbMesh(bone.vertices, bone.indices);
                fishingRodSegPivots_[si] = bone.pivot;
                const u32 baseV = static_cast<u32>(mergedV.size());
                for (const BbVertex& v : bone.vertices) {
                    BbVertex mv = v;
                    mv.pos += bone.pivot;
                    bMin = glm::min(bMin, mv.pos);
                    bMax = glm::max(bMax, mv.pos);
                    anyVert = true;
                    mergedV.push_back(mv);
                }
                for (const u32 ix : bone.indices) mergedI.push_back(baseV + ix);
            }
            const std::size_t rodIdx = static_cast<std::size_t>(ToolKind::FishingRod);
            if (rodIdx < toolModels_.size() && !mergedV.empty()) {
                toolModels_[rodIdx].handleMesh = uploadBbMesh(mergedV, mergedI);
                if (anyVert) {
                    toolModels_[rodIdx].boundsMin = bMin;
                    toolModels_[rodIdx].boundsMax = bMax;
                    fishingRodTipLenMeters_ = std::max(0.20f, bMax.y - fishingRodSegPivots_[3].y);
                }
                const auto rodPng = toolsDir / "fishing_rod.png";
                if (std::filesystem::exists(rodPng)) {
                    toolModels_[rodIdx].tex = uploadTexture2DFromFile(ctx_, rodPng, true);
                    toolModels_[rodIdx].matSet = allocatePropMaterialSet(toolModels_[rodIdx].tex.view());
                } else {
                    toolModels_[rodIdx].matSet = matWhiteSet_;
                }
            }
        }

        // Medieval Scaffolding 3D model for Hotbar & Creative Catalog icon
        const auto scafPath = assetsDir / "models" / "blocks" / "medieval_scaffold.bbmodel";
        if (std::filesystem::exists(scafPath)) {
            const BbModelData mdl = loadBbModel(scafPath);
            std::vector<BbVertex> mergedV;
            std::vector<u32> mergedI;
            glm::vec3 bMin{1e9f};
            glm::vec3 bMax{-1e9f};
            bool anyVert = false;
            for (const BbBone& bone : mdl.bones) {
                if (bone.name.rfind("guard_", 0) == 0) continue;
                const u32 baseV = static_cast<u32>(mergedV.size());
                for (const BbVertex& v : bone.vertices) {
                    mergedV.push_back(v);
                    bMin = glm::min(bMin, v.pos);
                    bMax = glm::max(bMax, v.pos);
                    anyVert = true;
                }
                for (const u32 ix : bone.indices) mergedI.push_back(baseV + ix);
            }
            if (anyVert && !mergedI.empty()) {
                scaffoldIconModel_.handleMesh = uploadBbMesh(mergedV, mergedI);
                scaffoldIconModel_.boundsMin = bMin;
                scaffoldIconModel_.boundsMax = bMax;
            }
            auto scafPng = scafPath;
            scafPng.replace_extension(".png");
            if (std::filesystem::exists(scafPng)) {
                scaffoldIconModel_.tex = uploadTexture2DFromFile(ctx_, scafPng, true);
                scaffoldIconModel_.matSet = allocatePropMaterialSet(scaffoldIconModel_.tex.view());
            } else {
                scaffoldIconModel_.matSet = matWhiteSet_;
            }
        }
        const auto bobPath = toolsDir / "fishing_bobber.bbmodel";
        if (std::filesystem::exists(bobPath)) {
            const BbModelData mdl = loadBbModel(bobPath);
            if (!mdl.bones.empty()) {
                fishingBobberMesh_ = uploadBbMesh(mdl.bones[0].vertices, mdl.bones[0].indices);
            }
            const auto bobPng = toolsDir / "fishing_bobber.png";
            if (std::filesystem::exists(bobPng)) {
                fishingBobberTex_ = uploadTexture2DFromFile(ctx_, bobPng, true);
                matBobber_ = allocatePropMaterialSet(fishingBobberTex_.view());
            } else {
                matBobber_ = matWhiteSet_;
            }
        }
    }

    // 7. Instanced Ground Props (Cobble, Stick, Flint, CopperBit) & 6 3D Marine Reef Corals
    {
        const std::filesystem::path propsDir = assetsDir / "models" / "props";
        struct GpSpec {
            std::size_t slot;
            const char* fileBase;
            const char* prefix;
            ToolKind toolKind;
        };
        const std::array<GpSpec, 4> kGpSpecs{{
            {0U, "ground_cobble", "cobble_", ToolKind::Cobblestone},
            {1U, "ground_stick",  "stick_",  ToolKind::Stick},
            {2U, "ground_flint",  "flint_",  ToolKind::Flint},
            {3U, "ground_copper", "copper_", ToolKind::CopperNugget},
        }};
        for (const auto& sp : kGpSpecs) {
            const auto bbP = propsDir / (std::string(sp.fileBase) + ".bbmodel");
            const auto pngP = propsDir / (std::string(sp.fileBase) + ".png");
            if (!std::filesystem::exists(bbP)) continue;
            auto& dst = groundPropSets_[sp.slot];
            if (std::filesystem::exists(pngP)) {
                dst.tex = uploadTexture2DFromFile(ctx_, pngP, true);
                dst.matSet = allocatePropMaterialSet(dst.tex.view());
            } else {
                dst.matSet = matWhiteSet_;
            }
            const BbModelData mdl = loadBbModel(bbP);
            for (std::size_t v = 0U; v < kGroundPropVariants; ++v) {
                const i32 bi = mdl.findBone(std::string(sp.prefix) + std::to_string(v));
                if (bi < 0) continue;
                const BbBone& bone = mdl.bones[static_cast<std::size_t>(bi)];
                dst.variants[v] = uploadBbMesh(bone.vertices, bone.indices);
                if (v == 0U && !bone.vertices.empty()) {
                    const std::size_t tIdx = static_cast<std::size_t>(sp.toolKind);
                    if (tIdx < toolModels_.size()) {
                        toolModels_[tIdx].handleMesh = uploadBbMesh(bone.vertices, bone.indices);
                        glm::vec3 bMin{1e9f};
                        glm::vec3 bMax{-1e9f};
                        for (const BbVertex& vert : bone.vertices) {
                            bMin = glm::min(bMin, vert.pos);
                            bMax = glm::max(bMax, vert.pos);
                        }
                        toolModels_[tIdx].boundsMin = bMin;
                        toolModels_[tIdx].boundsMax = bMax;
                        toolModels_[tIdx].matSet = dst.matSet;
                    }
                }
            }
        }

        constexpr std::array<const char*, kReefPropKindCount> kReefFiles{{
            "reef_brain_coral", "reef_table_coral", "reef_tube_sponge",
            "reef_giant_clam", "reef_sea_urchin", "reef_starfish",
        }};
        for (std::size_t ri = 0U; ri < kReefPropKindCount; ++ri) {
            const auto bbP = propsDir / (std::string(kReefFiles[ri]) + ".bbmodel");
            const auto pngP = propsDir / (std::string(kReefFiles[ri]) + ".png");
            if (!std::filesystem::exists(bbP)) continue;
            if (std::filesystem::exists(pngP)) {
                reefPropTexs_[ri] = uploadTexture2DFromFile(ctx_, pngP, true);
                matReefProps_[ri] = allocatePropMaterialSet(reefPropTexs_[ri].view());
            } else {
                matReefProps_[ri] = matWhiteSet_;
            }
            const BbModelData mdl = loadBbModel(bbP);
            const i32 bi = mdl.findBone("prop_0");
            if (bi >= 0) {
                reefPropMeshes_[ri] = uploadBbMesh(
                    mdl.bones[static_cast<std::size_t>(bi)].vertices,
                    mdl.bones[static_cast<std::size_t>(bi)].indices);
            }
        }

        // Load 8 Volumetric 3D Real-World Terrestrial Flora Archetypes (42 species via PlantRegistry!)
        constexpr std::array<const char*, kFloraPropKindCount> kFloraFiles{{
            "flora_berry_bush", "flora_cactus_tall", "flora_cactus_barrel", "flora_mushroom_cap",
            "flora_mushroom_cluster", "flora_woody_shrub", "flora_agave_rosette", "flora_wild_crop",
        }};
        for (std::size_t fi = 0U; fi < kFloraPropKindCount; ++fi) {
            const auto bbP = propsDir / (std::string(kFloraFiles[fi]) + ".bbmodel");
            const auto pngP = propsDir / (std::string(kFloraFiles[fi]) + ".png");
            if (!std::filesystem::exists(bbP)) continue;
            if (std::filesystem::exists(pngP)) {
                floraPropTexs_[fi] = uploadTexture2DFromFile(ctx_, pngP, true);
                matFloraProps_[fi] = allocatePropMaterialSet(floraPropTexs_[fi].view());
            } else {
                matFloraProps_[fi] = matWhiteSet_;
            }
            const BbModelData mdl = loadBbModel(bbP);
            const i32 bi = mdl.findBone("prop_0");
            if (bi >= 0) {
                floraPropMeshes_[fi] = uploadBbMesh(
                    mdl.bones[static_cast<std::size_t>(bi)].vertices,
                    mdl.bones[static_cast<std::size_t>(bi)].indices);
            }
        }
    }
}

void VkRenderer::drawPropMesh(
    VkCommandBuffer cmd,
    VkDescriptorSet matSet,
    const StaticMesh& mesh,
    const glm::mat4& modelMat,
    const glm::vec3& tint,
    f32 lit,
    f32 charAmount,
    f32 ghostAlpha) noexcept {
    if (mesh.indexCount == 0U || !mesh.vbo || !mesh.ibo) {
        return;
    }
    VkDescriptorSet bindSet = (matSet != VK_NULL_HANDLE) ? matSet : matWhiteSet_;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &bindSet, 0U, nullptr);
    DrawPushConstants pc{};
    pc.model = modelMat;
    pc.param0 = glm::vec4{lit, charAmount, ghostAlpha, 0.0f};
    pc.param1 = glm::vec4{tint, 1.0f};
    pushConstants(cmd, pc);

    const VkBuffer vbuf = mesh.vbo.get();
    const VkDeviceSize off = 0U;
    vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
    vkCmdBindIndexBuffer(cmd, mesh.ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, mesh.indexCount, 1U, 0U, 0, 0U);
}

void VkRenderer::drawToolItem(
    VkCommandBuffer cmd,
    ToolKind tool,
    MetalType metal,
    const glm::mat4& modelMat,
    const glm::vec3& paintTipColor,
    f32 timeSec,
    f32 ghostAlpha,
    u32* outTrianglesDrawn) noexcept {
    const std::size_t idx = static_cast<std::size_t>(tool);
    if (idx >= toolModels_.size()) return;
    const ToolVkModel& tm = toolModels_[idx];
    const bool hasTex = static_cast<bool>(tm.tex);
    const MetalMaterialInfo mi = metalMaterialInfo(isFlintOnlyTool(tool) ? MetalType::Flint : metal);

    if (tm.handleMesh.indexCount > 0U) {
        const glm::vec3 handleTint = hasTex ? glm::vec3{1.0f} : glm::vec3{0.46f, 0.30f, 0.16f};
        drawPropMesh(cmd, tm.matSet, tm.handleMesh, modelMat, handleTint, 0.0f, 0.0f, ghostAlpha);
        if (outTrianglesDrawn != nullptr) {
            *outTrianglesDrawn += tm.handleMesh.indexCount / 3U;
        }
    }
    if (tm.bladeMesh.indexCount > 0U) {
        glm::vec3 bladeCol = mi.bladeColor;
        f32 bladeLit = 0.0f;
        if (tool == ToolKind::TorchLit) {
            const f32 fl = 0.90f + 0.10f * std::sin(timeSec * 19.0f);
            bladeCol = glm::vec3{2.65f * fl, 1.48f * fl, 0.42f * fl};
            bladeLit = 1.0f;
        } else if (tool == ToolKind::TorchUnlit) {
            bladeCol = glm::vec3{0.30f, 0.25f, 0.22f};
        } else if (tool == ToolKind::Paintbrush) {
            bladeCol = paintTipColor;
        } else if (hasTex && (isFlintOnlyTool(tool) || isFireStarterTool(tool))) {
            bladeCol = glm::vec3{1.0f};
        } else if (hasTex) {
            bladeCol = glm::min(glm::vec3(1.45f), mi.bladeColor * 1.28f);
        }
        drawPropMesh(cmd, tm.matSet, tm.bladeMesh, modelMat, bladeCol, bladeLit, 0.0f, ghostAlpha);
        if (outTrianglesDrawn != nullptr) {
            *outTrianglesDrawn += tm.bladeMesh.indexCount / 3U;
        }
    }
}

void VkRenderer::renderBackHolsteredTools(
    VkCommandBuffer cmd,
    const glm::mat4& torsoMat,
    const std::array<BackHolsterSlotRender, 2>& backHolster,
    const glm::vec3& paintTipColor,
    f32 timeSec,
    u32* outTrianglesDrawn) noexcept {
    for (std::size_t slot = 0U; slot < 2U; ++slot) {
        const BackHolsterSlotRender& bh = backHolster[slot];
        if (!bh.visible || bh.tool == ToolKind::None || isResourceItem(bh.tool)) {
            continue;
        }
        const std::size_t tIdx = static_cast<std::size_t>(bh.tool);
        if (tIdx >= toolModels_.size()) {
            continue;
        }
        const ToolVkModel& tm = toolModels_[tIdx];
        if (tm.handleMesh.indexCount == 0U && tm.bladeMesh.indexCount == 0U) {
            continue;
        }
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
            // Axe / Pickaxe / Hoe / Torch / Paintbrush: rotate 90 deg Y so head lies 100% flat parallel to back!
            m = glm::translate(m, glm::vec3{0.01f * sideSign, 0.24f, backZ});
            m = glm::rotate(m, glm::radians(-36.0f * sideSign), glm::vec3{0.0f, 0.0f, 1.0f});
            m = glm::rotate(m, glm::radians(90.0f * sideSign), glm::vec3{0.0f, 1.0f, 0.0f});
            m = glm::translate(m, glm::vec3{0.0f, -0.15f, 0.0f});
        }

        drawToolItem(cmd, bh.tool, bh.metal, m, paintTipColor, timeSec, 1.0f, outTrianglesDrawn);
    }
}

void VkRenderer::renderGroundAndReefProps(
    VkCommandBuffer cmd,
    u32 slot,
    const entt::registry& registry,
    const glm::vec3& camPos,
    const glm::mat4& /*viewProj*/,
    RenderStats& stats) {
    // Buckets: 0..15 = 4 ground prop kinds x 4 variants, 16..21 = 6 reef corals, 22..29 = 8 3D flora archetypes
    constexpr std::size_t kFloraBase = 16U + kReefPropKindCount;
    constexpr std::size_t kBucketCount = kFloraBase + kFloraPropKindCount;
    std::array<std::vector<GroundPropGpuInstance>, kBucketCount> buckets{};

    constexpr f32 kMaxSmallPropDistSq = 96.0f * 96.0f;
    constexpr f32 kMaxFloraPropDistSq = 152.0f * 152.0f;
    auto viewGp = registry.view<ColumnGroundProps>();
    for (const auto entity : viewGp) {
        const auto& cgp = viewGp.get<ColumnGroundProps>(entity);
        const glm::vec3 center = (cgp.boundsMin + cgp.boundsMax) * 0.5f;
        const glm::vec3 d = center - camPos;
        const f32 colDistSq = d.x * d.x + d.z * d.z;
        if (colDistSq > kMaxFloraPropDistSq) continue;
        const bool allowSmallProps = (colDistSq <= kMaxSmallPropDistSq);
        for (const GroundPropData& p : cgp.props) {
            std::size_t bIdx = kBucketCount;
            if (isFloraPropKind(p.kind)) {
                if (p.scale.y < 0.02f) {
                    continue;
                }
                bIdx = kFloraBase + floraPropKindIndex(p.kind);
            } else if (!allowSmallProps) {
                continue;
            } else if (isReefPropKind(p.kind)) {
                bIdx = 16U + reefPropKindIndex(p.kind);
            } else {
                const std::size_t kindSlot = static_cast<std::size_t>(p.kind);
                const std::size_t var = static_cast<std::size_t>(p.variant % kGroundPropVariants);
                if (kindSlot < 4U) bIdx = kindSlot * 4U + var;
            }
            if (bIdx < kBucketCount) {
                const f32 packedW = isFloraPropKind(p.kind)
                    ? (static_cast<f32>(p.fruitMode) + std::clamp(p.swayWeight, 0.0f, 0.90f))
                    : std::clamp(p.swayWeight, 0.0f, 0.90f);
                buckets[bIdx].push_back(GroundPropGpuInstance{
                    glm::vec4{p.worldPos, p.yawRad},
                    glm::vec4{p.scale, packedW},
                    glm::vec4{p.tint, 1.0f + p.glowStrength},
                });
            }
        }
    }

    // Flatten all buckets into one contiguous dynamic buffer upload (zero buffer stalls!)
    groundPropStaging_.clear();
    std::array<u32, kBucketCount> bucketStart{};
    std::array<u32, kBucketCount> bucketCount{};
    for (std::size_t b = 0U; b < kBucketCount; ++b) {
        bucketStart[b] = static_cast<u32>(groundPropStaging_.size());
        bucketCount[b] = static_cast<u32>(buckets[b].size());
        groundPropStaging_.insert(groundPropStaging_.end(), buckets[b].begin(), buckets[b].end());
    }
    if (groundPropStaging_.empty()) {
        return;
    }

    auto& fb = frameBufs_[slot];
    uploadDynamicData(
        fb.groundPropInst,
        groundPropStaging_.data(),
        groundPropStaging_.size() * sizeof(GroundPropGpuInstance),
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeGroundProp_.get());
    for (std::size_t b = 0U; b < kBucketCount; ++b) {
        if (bucketCount[b] == 0U) continue;
        const StaticMesh* mesh = nullptr;
        VkDescriptorSet matSet = matWhiteSet_;
        if (b < 16U) {
            const auto& set = groundPropSets_[b / 4U];
            mesh = &set.variants[b % 4U];
            matSet = set.matSet;
        } else if (b < kFloraBase) {
            const std::size_t ri = b - 16U;
            mesh = &reefPropMeshes_[ri];
            matSet = matReefProps_[ri];
        } else {
            const std::size_t fi = b - kFloraBase;
            mesh = &floraPropMeshes_[fi];
            matSet = matFloraProps_[fi];
        }
        if (!mesh || mesh->indexCount == 0U) continue;
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matSet, 0U, nullptr);
        const VkBuffer bufs[2] = {mesh->vbo.get(), fb.groundPropInst.buf.get()};
        const VkDeviceSize offs[2] = {0U, static_cast<VkDeviceSize>(bucketStart[b]) * sizeof(GroundPropGpuInstance)};
        vkCmdBindVertexBuffers(cmd, 0U, 2U, bufs, offs);
        vkCmdBindIndexBuffer(cmd, mesh->ibo.get(), 0U, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, mesh->indexCount, bucketCount[b], 0U, 0, 0U);
        stats.trianglesDrawn += (mesh->indexCount / 3U) * bucketCount[b];
    }
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
}

void VkRenderer::renderEntitiesAndProps(
    VkCommandBuffer cmd,
    u32 slot,
    f32 timeSec,
    const glm::vec3& /*camPos*/,
    const std::vector<CampfireRenderInstance>& campfires,
    const std::vector<LogRenderInstance>& logProps,
    const PlayerRenderState& playerState,
    const std::vector<ShardVertex>& fractureShards,
    const std::vector<GhostBlueprintRenderInstance>& ghostBlueprints,
    const std::vector<ShardVertex>& crackOverlayVerts,
    std::span<const SkeletonRenderInstance> skeletons,
    std::span<const SkeletonBoneDebrisRenderInstance> skeletonDebris,
    std::span<const PlacedTorchRenderInstance> placedTorches,
    std::span<const GroundPlacedItemRenderInstance> placedGroundItems,
    RenderStats& stats) {
    hasLastRodTipWorldPos_ = false;
    auto& fb = frameBufs_[slot];

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeProp_.get());

    // 1. Campfires
    for (const auto& cf : campfires) {
        const std::size_t stage = std::min<std::size_t>(cf.burnStage, 2U);
        const StaticMesh& m = campfireMeshes_[stage];
        if (m.indexCount == 0U) continue;
        glm::mat4 mat = glm::translate(glm::mat4{1.0f}, cf.worldPos);
        mat = glm::rotate(mat, cf.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
        drawPropMesh(cmd, matCampfire_, m, mat, glm::vec3{1.0f}, cf.lit ? 1.0f : 0.0f, cf.charAmount, 1.0f);
        stats.trianglesDrawn += m.indexCount / 3U;
    }

    // 2. Fallen Firewood Logs
    if (firewoodMesh_.indexCount > 0U) {
        for (const auto& lg : logProps) {
            const std::size_t sp = std::min<std::size_t>(lg.species, 9U);
            glm::mat4 mat = glm::translate(glm::mat4{1.0f}, lg.worldPos);
            mat = glm::rotate(mat, lg.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
            mat = glm::scale(mat, glm::vec3{lg.scale});
            drawPropMesh(cmd, matFirewood_[sp], firewoodMesh_, mat);
            stats.trianglesDrawn += firewoodMesh_.indexCount / 3U;
        }
    }

    // 3. Placed Torches (ground-planted & wall-mounted)
    if (!placedTorches.empty()) {
        const ToolVkModel& tm = toolModels_[static_cast<std::size_t>(ToolKind::TorchLit)];
        for (const auto& pt : placedTorches) {
            glm::mat4 mat = glm::translate(glm::mat4{1.0f}, pt.worldPos);
            if (pt.attachNormal.y > 0) {
                mat = glm::translate(mat, glm::vec3{0.0f, 0.20f, 0.0f});
            } else {
                const glm::vec3 n{
                    static_cast<f32>(pt.attachNormal.x),
                    0.0f,
                    static_cast<f32>(pt.attachNormal.z),
                };
                mat = glm::translate(mat, glm::vec3{0.0f, 0.16f, 0.0f} + n * 0.10f);
                const glm::vec3 tiltAxis = glm::cross(glm::vec3{0.0f, 1.0f, 0.0f}, n);
                if (glm::length(tiltAxis) > 0.1f) {
                    mat = glm::rotate(mat, glm::radians(24.0f), glm::normalize(tiltAxis));
                }
            }
            if (tm.handleMesh.indexCount > 0U) {
                drawPropMesh(cmd, tm.matSet, tm.handleMesh, mat, glm::vec3{1.0f});
                stats.trianglesDrawn += tm.handleMesh.indexCount / 3U;
            }
            if (tm.bladeMesh.indexCount > 0U) {
                glm::vec3 bCol{0.30f, 0.25f, 0.22f};
                f32 bLit = 0.0f;
                if (pt.lit) {
                    const f32 ph = pt.worldPos.x * 2.3f + pt.worldPos.z * 1.7f;
                    const f32 fl = 0.90f + 0.10f * std::sin(timeSec * 18.0f + ph);
                    bCol = glm::vec3{2.65f * fl, 1.48f * fl, 0.42f * fl};
                    bLit = 1.0f;
                }
                drawPropMesh(cmd, tm.matSet, tm.bladeMesh, mat, bCol, bLit);
                stats.trianglesDrawn += tm.bladeMesh.indexCount / 3U;
            }
        }
    }

    // 3.5. Vintage Story Ground Storage Items, 3D Resource Piles & Wall-Leaning Tools
    if (!placedGroundItems.empty()) {
        std::vector<glm::mat4> itemMats;
        itemMats.reserve(16U);
        for (const GroundPlacedItemRenderInstance& gi : placedGroundItems) {
            const std::size_t idx = static_cast<std::size_t>(gi.tool);
            if (idx >= toolModels_.size()) continue;
            const ToolVkModel& tm = toolModels_[idx];
            if (tm.handleMesh.indexCount == 0U && tm.bladeMesh.indexCount == 0U) continue;
            itemMats.clear();
            appendPlacedGroundItemMatrices(gi, tm.boundsMin, tm.boundsMax, itemMats);
            for (const glm::mat4& mat : itemMats) {
                drawToolItem(cmd, gi.tool, gi.metal, mat, gi.paintTipColor, timeSec, 1.0f, &stats.trianglesDrawn);
            }
        }
    }

    // 4. Articulated Player (Male/Female + 2D Layered Skin + 3D Hair + Back Holster + Held Tools + 4-Segment Fishing Rod)
    if (playerState.visible) {
        const bool useFemale = (playerState.bodyType == BodyType::Female) && !playerFemaleModel_.bones.empty();
        const BbModelData& rigModel = useFemale ? playerFemaleModel_ : playerModel_;
        const auto& rigMeshes = useFemale ? playerFemaleBoneMeshes_ : playerBoneMeshes_;
        if (!rigModel.bones.empty()) {
            const glm::mat4 root =
                glm::translate(glm::mat4{1.0f}, playerState.worldPos) *
                glm::rotate(glm::mat4{1.0f}, playerState.bodyYawRad, glm::vec3{0.0f, 1.0f, 0.0f});

            std::array<BbPoseOverride, 8> overrides{};
            std::size_t ovCount = 0U;
            overrides[ovCount++] = BbPoseOverride{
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
            f32 equipDampen = 0.0f;
            f32 rightArmDampen = 0.0f;
            f32 equipWristPitchDeg = 0.0f;
            f32 equipWristRollDeg = 0.0f;

            if (useFireActionAnim) {
                const f32 p = std::clamp(playerState.fireActionProgress01, 0.0f, 1.0f);
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.55f);
                equipDampen = 1.0f;
                if (playerState.fireAction == FireActionKind::FirestarterSpin) {
                    const f32 spinSpeed = 24.0f + 12.0f * p;
                    const f32 rub = std::sin(timeSec * spinSpeed);
                    overrides[ovCount++] = BbPoseOverride{"torso", glm::vec3{-20.0f * uprightKeep, 4.0f * rub, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::vec3{52.0f + 5.0f * rub, 22.0f, -14.0f}, glm::vec3{-0.04f, -0.02f, -0.05f + 0.03f * rub}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::vec3{46.0f - 4.0f * rub, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_l", glm::vec3{52.0f - 5.0f * rub, -22.0f, 14.0f}, glm::vec3{0.04f, -0.02f, -0.05f - 0.03f * rub}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_l", glm::vec3{46.0f + 4.0f * rub, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    equipWristPitchDeg = 52.0f;
                    equipWristRollDeg  = 28.0f * rub;
                } else if (playerState.fireAction == FireActionKind::FlintStrike) {
                    const f32 cycle = std::fmod(p * 2.0f, 1.0f);
                    const f32 snap = std::sin(cycle * 3.14159265f);
                    overrides[ovCount++] = BbPoseOverride{"torso", glm::vec3{-12.0f * uprightKeep, -8.0f + 16.0f * snap, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::vec3{74.0f - 26.0f * snap, 18.0f + 14.0f * snap, -12.0f}, glm::vec3{0.0f, 0.0f, -0.06f * snap}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::vec3{52.0f - 20.0f * snap, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_l", glm::vec3{56.0f, -24.0f, 12.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_l", glm::vec3{48.0f, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    equipWristPitchDeg = -18.0f - 32.0f * snap;
                    equipWristRollDeg  = 24.0f * snap;
                } else {
                    const f32 ease = std::clamp(p / 0.22f, 0.0f, 1.0f);
                    const f32 fpsPitch = playerState.hideHead
                        ? std::clamp(playerState.headPitchDeg * 0.45f, -35.0f, 35.0f)
                        : 0.0f;
                    overrides[ovCount++] = BbPoseOverride{"torso", glm::vec3{-10.0f * ease * uprightKeep, 10.0f * ease, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::vec3{66.0f * ease + fpsPitch, 14.0f * ease, -6.0f * ease}, glm::vec3{0.0f, -0.02f * ease, -0.10f * ease}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::vec3{22.0f * ease, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    equipWristPitchDeg = -34.0f * ease;
                    equipWristRollDeg  = 12.0f * ease;
                }
            } else if (useEquipAnim) {
                const f32 p = std::clamp(playerState.equipProgress01, 0.0f, 1.0f);
                const f32 rawBell = std::sin(p * 3.14159265f);
                const f32 reach = rawBell * rawBell * (3.0f - 2.0f * rawBell);
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.55f);
                const bool leftShoulder = (playerState.equipHolsterSlot == 1U);
                equipDampen = std::clamp(reach * 1.15f, 0.0f, 1.0f);

                const glm::vec3 torsoTwist = leftShoulder ? glm::vec3{4.0f, 18.0f, 0.0f} : glm::vec3{4.0f, -14.0f, 0.0f};
                const glm::vec3 armUpReach = leftShoulder ? glm::vec3{148.0f, 10.0f, 26.0f} : glm::vec3{148.0f, -6.0f, 12.0f};
                const glm::vec3 armLowReach = leftShoulder ? glm::vec3{114.0f, 0.0f, 0.0f} : glm::vec3{116.0f, 0.0f, 0.0f};
                const glm::vec3 baseUp = playerState.hideHead
                    ? glm::vec3{20.0f + std::clamp(playerState.headPitchDeg * 0.35f, -20.0f, 25.0f), 0.0f, -4.0f}
                    : glm::vec3{18.0f, 0.0f, 2.0f};
                const glm::vec3 baseLow{26.0f, 0.0f, 0.0f};

                overrides[ovCount++] = BbPoseOverride{"torso", torsoTwist * (reach * uprightKeep), glm::vec3{0.0f}};
                overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::mix(baseUp, armUpReach, reach), glm::vec3{0.0f, 0.03f * reach, 0.04f * reach}};
                overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::mix(baseLow, armLowReach, reach), glm::vec3{0.0f}};
                overrides[ovCount++] = BbPoseOverride{"arm_upper_l", glm::vec3{16.0f * reach, -10.0f * reach, -8.0f * reach}, glm::vec3{0.0f}};
                overrides[ovCount++] = BbPoseOverride{"arm_lower_l", glm::vec3{28.0f * reach, 0.0f, 0.0f}, glm::vec3{0.0f}};
                equipWristPitchDeg = -58.0f * reach;
                equipWristRollDeg  = (leftShoulder ? -36.0f : 36.0f) * reach;
            } else if (useCombatPose) {
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.65f);
                const f32 fpsPitch = playerState.hideHead
                    ? std::clamp(playerState.headPitchDeg * 0.45f, -30.0f, 38.0f)
                    : 0.0f;
                overrides[ovCount++] = BbPoseOverride{"torso", playerState.combatPose.torsoRotDeg * (combatBlendW * uprightKeep), glm::vec3{0.0f}};
                overrides[ovCount++] = BbPoseOverride{"arm_upper_r", playerState.combatPose.armUpperR * combatBlendW + glm::vec3{fpsPitch, 0.0f, 0.0f}, playerState.combatPose.armOffsetR * combatBlendW};
                overrides[ovCount++] = BbPoseOverride{"arm_lower_r", playerState.combatPose.armLowerR * combatBlendW, glm::vec3{0.0f}};
                overrides[ovCount++] = BbPoseOverride{"arm_upper_l", playerState.combatPose.armUpperL * combatBlendW, glm::vec3{0.0f}};
                overrides[ovCount++] = BbPoseOverride{"arm_lower_l", playerState.combatPose.armLowerL * combatBlendW, glm::vec3{0.0f}};
            } else if (useFishingPose) {
                const f32 uprightKeep = 1.0f - std::max(playerState.proneBlend, playerState.crouchBlend * 0.55f);
                const f32 fpsPitch = playerState.hideHead
                    ? std::clamp(playerState.headPitchDeg * 0.42f, -26.0f, 32.0f)
                    : 0.0f;
                const FishingRenderState& fs = playerState.fishing;
                equipDampen = 0.85f;
                if (fs.state == FishingState::ChargingCast) {
                    const f32 c = std::clamp(fs.castCharge01, 0.0f, 1.0f);
                    overrides[ovCount++] = BbPoseOverride{"torso", glm::vec3{10.0f * c * uprightKeep, -16.0f * c, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::vec3{52.0f + 74.0f * c + fpsPitch, -14.0f * c, -8.0f}, glm::vec3{0.0f, 0.03f * c, 0.04f * c}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::vec3{34.0f + 36.0f * c, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    equipWristPitchDeg = -46.0f * c;
                } else if (fs.state == FishingState::Fighting) {
                    const f32 tens = std::clamp(fs.lineTension01, 0.0f, 1.0f);
                    const f32 shake = (tens > 0.55f) ? std::sin(timeSec * 34.0f) * (tens - 0.55f) * 6.5f : 0.0f;
                    const f32 counterTwist = std::clamp(fs.aimYawOffsetDeg * 0.18f, -14.0f, 14.0f);
                    const f32 reelCrank = fs.isReeling ? std::sin(timeSec * 14.0f) * 7.0f : 0.0f;
                    overrides[ovCount++] = BbPoseOverride{"torso", glm::vec3{12.0f * tens * uprightKeep, counterTwist * uprightKeep, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::vec3{62.0f + 22.0f * tens + fpsPitch + shake, 8.0f - counterTwist * 0.4f, -6.0f}, glm::vec3{0.0f, 0.02f * tens, 0.03f * tens}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::vec3{46.0f + 16.0f * tens + reelCrank * 0.5f, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_l", glm::vec3{52.0f + 14.0f * tens + fpsPitch, -18.0f, 12.0f}, glm::vec3{0.05f, -0.02f, -0.06f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_l", glm::vec3{54.0f + reelCrank, 0.0f, 0.0f}, glm::vec3{0.0f}};
                    equipWristPitchDeg = -32.0f + 14.0f * tens + shake * 0.5f;
                    equipWristRollDeg = fs.rodBendLocalXZ.x * 16.0f;
                } else {
                    const f32 biteJolt = (fs.state == FishingState::Biting) ? std::sin(timeSec * 28.0f) * 5.0f : 0.0f;
                    overrides[ovCount++] = BbPoseOverride{"arm_upper_r", glm::vec3{46.0f + fpsPitch + biteJolt, 4.0f, -4.0f}, glm::vec3{0.0f}};
                    overrides[ovCount++] = BbPoseOverride{"arm_lower_r", glm::vec3{26.0f + biteJolt * 0.6f, 0.0f, 0.0f}, glm::vec3{0.0f}};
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
                    overrides[ovCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{(44.0f + pitchAssist) * uprightScale, 4.0f * uprightScale, -6.0f * uprightScale},
                        glm::vec3{0.0f},
                    };
                    overrides[ovCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{28.0f * uprightScale, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = (-6.0f - pitchAssist * 0.65f) * uprightScale;
                } else {
                    overrides[ovCount++] = BbPoseOverride{
                        "arm_upper_r",
                        glm::vec3{48.0f * uprightScale, 4.0f * uprightScale, -4.0f * uprightScale},
                        glm::vec3{0.0f},
                    };
                    overrides[ovCount++] = BbPoseOverride{
                        "arm_lower_r",
                        glm::vec3{28.0f * uprightScale, 0.0f, 0.0f},
                        glm::vec3{0.0f},
                    };
                    equipWristPitchDeg = -10.0f * uprightScale;
                }
            } else if (playerState.hideHead) {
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
                overrides[ovCount++] = BbPoseOverride{
                    "arm_upper_r",
                    glm::vec3{18.0f * baseLiftScale + pitchAssist * (0.35f + 0.45f * swingLift) * uprightScale, 0.0f, -4.0f * baseLiftScale},
                    glm::vec3{0.0f},
                };
                overrides[ovCount++] = BbPoseOverride{
                    "arm_lower_r",
                    glm::vec3{22.0f * baseLiftScale, 0.0f, 0.0f},
                    glm::vec3{0.0f},
                };
            }

            BbPoseInput pose{};
            pose.rootTransform = root;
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
            pose.overrides = std::span<const BbPoseOverride>(overrides.data(), ovCount);

            evaluateBbPose(rigModel, pose, playerBoneMatrices_);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipePropNoCull_.get());
            const i32 headIdx = rigModel.findBone("head");
            const i32 armLowerRIdx = rigModel.findBone("arm_lower_r");
            const i32 torsoIdx = rigModel.findBone("torso");

            for (std::size_t bi = 0U; bi < rigModel.bones.size(); ++bi) {
                if (playerState.hideHead && static_cast<i32>(bi) == headIdx) continue;
                if (bi < rigMeshes.size() && rigMeshes[bi].indexCount > 0U) {
                    drawPropMesh(cmd, matPlayerSet_, rigMeshes[bi], playerBoneMatrices_[bi]);
                    stats.trianglesDrawn += rigMeshes[bi].indexCount / 3U;
                }
            }

            // 3D Head-Attached Hair (TPS only)
            if (!playerState.hideHead && headIdx >= 0 &&
                playerState.hairStyleIdx > 0U && playerState.hairStyleIdx < kHairStyleCount) {
                const StaticMesh& hm = hairMeshes_[playerState.hairStyleIdx];
                if (hm.indexCount > 0U) {
                    drawPropMesh(cmd, matHair_, hm, playerBoneMatrices_[static_cast<std::size_t>(headIdx)], playerState.hairColor);
                    stats.trianglesDrawn += hm.indexCount / 3U;
                }
            }

            // Smart Auto-Holstered 3D Tools strapped cleanly across the player's back (TPS only!)
            if (!playerState.hideHead && torsoIdx >= 0 &&
                static_cast<std::size_t>(torsoIdx) < playerBoneMatrices_.size()) {
                renderBackHolsteredTools(
                    cmd,
                    playerBoneMatrices_[static_cast<std::size_t>(torsoIdx)],
                    playerState.backHolster,
                    playerState.paintBrushTipColor,
                    timeSec,
                    &stats.trianglesDrawn);
            }

            // Held Tool / Resource / 4-Segment Flexible Fishing Rod in Right Hand
            if ((playerState.heldItem.isTool() || playerState.heldItem.isResource()) &&
                armLowerRIdx >= 0 &&
                static_cast<std::size_t>(armLowerRIdx) < playerBoneMatrices_.size()) {
                f32 wristPitchDeg = (useFireActionAnim || useEquipAnim || useFishingPose || useTorchHoldPose)
                    ? equipWristPitchDeg
                    : (useCombatPose ? (playerState.combatPose.weaponPitchDeg * combatBlendW) : 0.0f);
                f32 wristRollDeg  = (useFireActionAnim || useEquipAnim || useFishingPose || useTorchHoldPose)
                    ? equipWristRollDeg
                    : (useCombatPose ? (playerState.combatPose.weaponRollDeg * combatBlendW) : 0.0f);

                if (playerState.swingProgress01 > 0.0f) {
                    const f32 p = std::clamp(playerState.swingProgress01, 0.0f, 1.0f);
                    auto sampleCurve = [](f32 t, const std::array<glm::vec3, 6>& pts, std::size_t count, f32& outA, f32& outB) noexcept {
                        if (t <= pts[0].x) { outA = pts[0].y; outB = pts[0].z; return; }
                        for (std::size_t i = 0U; i + 1U < count; ++i) {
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
                            {0.00f,   0.0f, 20.0f}, {0.436f, -14.0f, 56.0f}, {0.513f,   8.0f, 64.0f},
                            {0.590f,  20.0f, 68.0f}, {0.692f,  12.0f, 58.0f}, {1.00f,    0.0f,  0.0f},
                        }};
                        sampleCurve(p, kChopWrist, 6U, wristPitchDeg, wristRollDeg);
                    } else if (playerState.actionAnim == PlayerActionAnim::AxeAttack) {
                        constexpr std::array<glm::vec3, 6> kAtkWrist{{
                            {0.00f,   0.0f,  0.0f}, {0.238f, -18.0f, 12.0f}, {0.524f,  26.0f, 22.0f},
                            {0.714f,  18.0f, 14.0f}, {1.00f,   0.0f,  0.0f}, {1.00f,   0.0f,  0.0f},
                        }};
                        sampleCurve(p, kAtkWrist, 5U, wristPitchDeg, wristRollDeg);
                    } else if (playerState.actionAnim == PlayerActionAnim::PickaxeMine) {
                        constexpr std::array<glm::vec3, 7> kPickWrist{{
                            {0.000f,   0.0f, 0.0f}, {0.211f, -14.0f, 0.0f}, {0.421f, -28.0f, 0.0f},
                            {0.513f,  12.0f, 0.0f}, {0.566f,  32.0f, 0.0f}, {0.684f,  18.0f, 0.0f},
                            {1.000f,   0.0f, 0.0f},
                        }};
                        if (p <= kPickWrist[0].x) {
                            wristPitchDeg = kPickWrist[0].y;
                        } else {
                            wristPitchDeg = kPickWrist.back().y;
                            for (std::size_t wi = 0U; wi + 1U < kPickWrist.size(); ++wi) {
                                if (p <= kPickWrist[wi + 1U].x) {
                                    const f32 u = std::clamp((p - kPickWrist[wi].x) / std::max(1e-4f, kPickWrist[wi + 1U].x - kPickWrist[wi].x), 0.0f, 1.0f);
                                    const f32 s = u * u * (3.0f - 2.0f * u);
                                    wristPitchDeg = kPickWrist[wi].y + (kPickWrist[wi + 1U].y - kPickWrist[wi].y) * s;
                                    break;
                                }
                            }
                        }
                        wristRollDeg = 0.0f;
                    } else if (playerState.actionAnim == PlayerActionAnim::ShovelDig) {
                        constexpr std::array<glm::vec3, 6> kShovelWrist{{
                            {0.000f,   0.0f,  0.0f}, {0.226f, -62.0f,  0.0f}, {0.484f, -94.0f,  0.0f},
                            {0.726f, -86.0f, 16.0f}, {0.880f, -32.0f,  6.0f}, {1.000f,   0.0f,  0.0f},
                        }};
                        sampleCurve(p, kShovelWrist, 6U, wristPitchDeg, wristRollDeg);
                    } else if (playerState.actionAnim == PlayerActionAnim::HoeTill) {
                        constexpr std::array<glm::vec3, 6> kHoeWrist{{
                            {0.000f,   0.0f, 0.0f}, {0.313f, -18.0f, 0.0f}, {0.516f,  18.0f, 0.0f},
                            {0.719f,  28.0f, 0.0f}, {1.000f,   0.0f, 0.0f}, {1.000f,   0.0f, 0.0f},
                        }};
                        sampleCurve(p, kHoeWrist, 5U, wristPitchDeg, wristRollDeg);
                    } else if (playerState.actionAnim == PlayerActionAnim::KnifeCut) {
                        constexpr std::array<glm::vec3, 6> kKnifeWrist{{
                            {0.000f,  0.0f, 12.0f}, {0.288f, 10.0f, 74.0f}, {0.538f, 16.0f, 82.0f},
                            {0.731f,  8.0f, 52.0f}, {1.000f,  0.0f,  0.0f}, {1.000f,  0.0f,  0.0f},
                        }};
                        sampleCurve(p, kKnifeWrist, 5U, wristPitchDeg, wristRollDeg);
                    }
                }

                glm::mat4 toolMat = playerBoneMatrices_[static_cast<std::size_t>(armLowerRIdx)];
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

                if (playerState.heldItem.tool == ToolKind::FishingRod && fishingRodSegMeshes_[0].indexCount > 0U) {
                    const FishingRenderState& fs = playerState.fishing;
                    const glm::vec2 bendXZ = fs.rodBendLocalXZ;
                    constexpr std::array<f32, 4> kBendWeights{{0.0f, 0.16f, 0.34f, 0.50f}};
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
                            f32 desiredBend = 0.24f;
                            if (fs.state == FishingState::Biting) {
                                desiredBend = 0.58f + 0.24f * std::sin(timeSec * 22.0f);
                            } else if (fs.state == FishingState::Fighting) {
                                const f32 thrash = std::sin(timeSec * 24.0f) * (0.04f + 0.07f * fs.lineTension01);
                                desiredBend = 0.66f + 0.80f * fs.lineTension01 + thrash;
                            } else if (fs.state == FishingState::CatchLanding) {
                                desiredBend = 0.45f;
                            }
                            pullBendRad = std::clamp(desiredBend, 0.0f, std::max(0.18f, angleToLine * 0.94f));
                        }
                    }

                    const f32 baseIdleBow = (fs.state == FishingState::Idle) ? 0.16f : 0.0f;
                    const f32 bendFwdRad = (bendXZ.y + baseIdleBow) * 1.32f;
                    const f32 bendLatRad = bendXZ.x * 0.68f;
                    const std::size_t rodIdx = static_cast<std::size_t>(ToolKind::FishingRod);
                    const VkDescriptorSet rodMat = (rodIdx < toolModels_.size()) ? toolModels_[rodIdx].matSet : matWhiteSet_;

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
                        drawPropMesh(cmd, rodMat, fishingRodSegMeshes_[si], segMat);
                        stats.trianglesDrawn += fishingRodSegMeshes_[si].indexCount / 3U;
                    }
                    lastRodTipWorldPos_ = glm::vec3(segMat * glm::vec4{0.0f, fishingRodTipLenMeters_, 0.0f, 1.0f});
                    hasLastRodTipWorldPos_ = true;
                } else {
                    drawToolItem(
                        cmd,
                        playerState.heldItem.tool,
                        playerState.heldItem.metal,
                        toolMat,
                        playerState.paintBrushTipColor,
                        timeSec,
                        1.0f,
                        &stats.trianglesDrawn);
                }
            }
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeProp_.get());
        }
    }

    // 4b. Floating 3D Fishing Bobber (Casting / Bobbing / Biting)
    if ((playerState.fishing.state == FishingState::Casting ||
         playerState.fishing.state == FishingState::Bobbing ||
         playerState.fishing.state == FishingState::Biting) &&
        fishingBobberMesh_.indexCount > 0U) {
        const f32 wobble = (playerState.fishing.state == FishingState::Biting)
            ? std::sin(timeSec * 24.0f) * 0.42f
            : std::sin(timeSec * 2.8f) * 0.10f;
        glm::mat4 bobMat = glm::translate(glm::mat4{1.0f}, playerState.fishing.lineEndPos);
        bobMat = glm::rotate(bobMat, wobble, glm::vec3{1.0f, 0.0f, 0.5f});
        drawPropMesh(cmd, matBobber_, fishingBobberMesh_, bobMat);
        stats.trianglesDrawn += fishingBobberMesh_.indexCount / 3U;
    }

    // 5. Articulated Skeleton Warriors & Tumbling Bone Debris
    if (!skeletonModel_.bones.empty()) {
        const std::size_t swordIdx = static_cast<std::size_t>(ToolKind::MetalSword);
        const i32 skelHandIdx = skeletonModel_.findBone("hand_r");
        for (const auto& sk : skeletons) {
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
            BbPoseInput pose{};
            pose.rootTransform = skRoot;
            pose.animTimeSec = sk.animTimeSec;
            pose.overrides = skOverrides;
            evaluateBbPose(skeletonModel_, pose, skeletonBoneMatrices_);

            const f32 fl = sk.hitFlash01;
            const glm::vec3 hitTint{1.0f + 0.45f * fl, 1.0f - 0.55f * fl, 1.0f - 0.55f * fl};
            for (std::size_t bi = 0U; bi < skeletonModel_.bones.size(); ++bi) {
                if (bi < skeletonBoneMeshes_.size() && skeletonBoneMeshes_[bi].indexCount > 0U) {
                    drawPropMesh(cmd, matSkeleton_, skeletonBoneMeshes_[bi], skeletonBoneMatrices_[bi], hitTint);
                    stats.trianglesDrawn += skeletonBoneMeshes_[bi].indexCount / 3U;
                }
            }

            // Skeleton's rusty medieval iron sword with gold/crimson telegraph glow
            if (swordIdx < toolModels_.size() && skelHandIdx >= 0 &&
                static_cast<std::size_t>(skelHandIdx) < skeletonBoneMatrices_.size()) {
                const ToolVkModel& sw = toolModels_[swordIdx];
                glm::mat4 swMat = skeletonBoneMatrices_[static_cast<std::size_t>(skelHandIdx)];
                swMat = glm::translate(swMat, glm::vec3{0.0f, -0.10f, -0.04f});
                swMat = glm::rotate(swMat, glm::radians(-70.0f + sk.combatPose.weaponPitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
                swMat = glm::rotate(swMat, glm::radians(180.0f), glm::vec3{0.0f, 1.0f, 0.0f});
                if (std::abs(sk.combatPose.weaponRollDeg) > 1e-3f) {
                    swMat = glm::rotate(swMat, glm::radians(sk.combatPose.weaponRollDeg), glm::vec3{0.0f, 0.0f, 1.0f});
                }
                if (sw.handleMesh.indexCount > 0U) {
                    drawPropMesh(cmd, sw.matSet, sw.handleMesh, swMat, glm::vec3{0.9f, 0.85f, 0.8f});
                    stats.trianglesDrawn += sw.handleMesh.indexCount / 3U;
                }
                if (sw.bladeMesh.indexCount > 0U) {
                    const glm::vec3 baseBlade{0.72f, 0.66f, 0.62f};
                    const glm::vec3 glowTarget = sk.telegraphIsHeavy
                        ? glm::vec3{1.95f, 0.42f, 0.22f}
                        : glm::vec3{1.85f, 1.65f, 0.78f};
                    const glm::vec3 finalBlade = glm::mix(baseBlade, glowTarget, sk.telegraphIntensity01);
                    drawPropMesh(cmd, sw.matSet, sw.bladeMesh, swMat, finalBlade);
                    stats.trianglesDrawn += sw.bladeMesh.indexCount / 3U;
                }
            }
        }
        for (const auto& deb : skeletonDebris) {
            if (deb.boneIndex >= 0 && static_cast<std::size_t>(deb.boneIndex) < skeletonBoneMeshes_.size()) {
                const auto& m = skeletonBoneMeshes_[static_cast<std::size_t>(deb.boneIndex)];
                drawPropMesh(cmd, matSkeleton_, m, deb.modelMatrix, deb.tint);
                stats.trianglesDrawn += m.indexCount / 3U;
            } else if (deb.boneIndex < 0 && swordIdx < toolModels_.size()) {
                const ToolVkModel& sw = toolModels_[swordIdx];
                if (sw.handleMesh.indexCount > 0U) {
                    drawPropMesh(cmd, sw.matSet, sw.handleMesh, deb.modelMatrix, glm::vec3{0.9f, 0.85f, 0.8f} * deb.tint);
                    stats.trianglesDrawn += sw.handleMesh.indexCount / 3U;
                }
                if (sw.bladeMesh.indexCount > 0U) {
                    drawPropMesh(cmd, sw.matSet, sw.bladeMesh, deb.modelMatrix, glm::vec3{0.72f, 0.66f, 0.62f} * deb.tint);
                    stats.trianglesDrawn += sw.bladeMesh.indexCount / 3U;
                }
            }
        }
    }

    // 6. Ghost Blueprints (Translucent preview)
    if (!ghostBlueprints.empty()) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipePropGhost_.get());
        const f32 pulse = 0.42f + 0.12f * std::sin(timeSec * 3.8f);
        for (const auto& g : ghostBlueprints) {
            glm::mat4 mat = glm::translate(glm::mat4{1.0f}, g.worldPos);
            mat = glm::rotate(mat, g.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
            if (g.kind == BlueprintKind::Campfire && campfireMeshes_[0].indexCount > 0U) {
                drawPropMesh(cmd, matCampfire_, campfireMeshes_[0], mat, glm::vec3{0.65f, 0.90f, 1.0f}, 0.0f, 0.0f, pulse);
            }
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeProp_.get());
    }

    // 7. Dynamic Voronoi Fracture Shards (non-indexed ShardVertex stream)
    if (!fractureShards.empty()) {
        static_assert(sizeof(ShardVertex) == sizeof(BbVertex), "ShardVertex/BbVertex layout parity");
        uploadDynamicData(fb.shardVerts, fractureShards.data(), fractureShards.size() * sizeof(ShardVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipePropNoCull_.get());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
        DrawPushConstants pc{};
        pc.model = glm::mat4{1.0f};
        pc.param0 = glm::vec4{0.0f, 0.0f, 1.0f, 0.0f};
        pc.param1 = glm::vec4{1.0f};
        pushConstants(cmd, pc);
        const VkBuffer vbuf = fb.shardVerts.buf.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdDraw(cmd, static_cast<u32>(fractureShards.size()), 1U, 0U, 0U);
        stats.trianglesDrawn += static_cast<u32>(fractureShards.size()) / 3U;
    }

    // 8. Block Mining Crack Overlay (Multiply DST_COLOR * ZERO + DepthBias)
    if (!crackOverlayVerts.empty()) {
        uploadDynamicData(fb.crackVerts, crackOverlayVerts.data(), crackOverlayVerts.size() * sizeof(ShardVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeCrack_.get());
        vkCmdSetDepthBias(cmd, -2.0f, 0.0f, -4.0f);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWhiteSet_, 0U, nullptr);
        DrawPushConstants pc{};
        pc.model = glm::mat4{1.0f};
        pc.param0 = glm::vec4{0.0f, 0.0f, 1.0f, 0.0f};
        pc.param1 = glm::vec4{0.18f, 0.18f, 0.18f, 1.0f};
        pushConstants(cmd, pc);
        const VkBuffer vbuf = fb.crackVerts.buf.get();
        const VkDeviceSize off = 0U;
        vkCmdBindVertexBuffers(cmd, 0U, 1U, &vbuf, &off);
        vkCmdDraw(cmd, static_cast<u32>(crackOverlayVerts.size()), 1U, 0U, 0U);
    }

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 1U, 1U, &matWorldSet_, 0U, nullptr);
}

std::vector<SkeletonBoneSpawnTransform> VkRenderer::captureSkeletonDeathPieces(
    const SkeletonRenderInstance& sk) const {
    std::vector<SkeletonBoneSpawnTransform> out;
    if (skeletonModel_.bones.empty()) {
        return out;
    }
    glm::mat4 root = glm::translate(glm::mat4{1.0f}, sk.worldPos);
    root = glm::rotate(root, sk.yawRad, glm::vec3{0.0f, 1.0f, 0.0f});
    BbPoseInput pose{};
    pose.rootTransform = root;
    pose.animTimeSec = sk.animTimeSec;
    pose.locomotionSpeed01 = sk.moveSpeed01;
    std::vector<glm::mat4> mats(skeletonModel_.bones.size(), glm::mat4{1.0f});
    evaluateBbPose(skeletonModel_, pose, mats);

    out.reserve(skeletonModel_.bones.size());
    for (std::size_t bi = 0U; bi < skeletonModel_.bones.size(); ++bi) {
        if (bi >= skeletonBoneMeshes_.size() || skeletonBoneMeshes_[bi].indexCount == 0U) continue;
        SkeletonBoneSpawnTransform piece{};
        piece.boneIndex = static_cast<i32>(bi);
        piece.localCenter = skeletonBoneLocalCenter_[bi];
        piece.localHalfExtents = skeletonBoneLocalHalfExtents_[bi];
        piece.worldCenter = glm::vec3(mats[bi] * glm::vec4{piece.localCenter, 1.0f});
        piece.worldRot = glm::quat_cast(glm::mat3(mats[bi]));
        piece.isSkull = (skeletonModel_.bones[bi].name == "head");
        out.push_back(piece);
    }
    return out;
}

void VkRenderer::renderCharacterPreview3D(
    VkCommandBuffer cmd,
    u32 slot,
    u32 fbW,
    u32 fbH,
    const UiRect& box,
    BodyType bodyType,
    u8 hairStyleIdx,
    const glm::vec3& hairColor,
    f32 mouseX,
    f32 mouseY,
    f32 timeSec,
    const HotbarItem& heldItem,
    const std::array<BackHolsterSlotRender, 2>& backHolster,
    const glm::vec3& paintTipColor,
    std::optional<f32> overrideYawDeg) {
    const bool useFemale = (bodyType == BodyType::Female) && !playerFemaleModel_.bones.empty();
    const BbModelData& rigModel = useFemale ? playerFemaleModel_ : playerModel_;
    const auto& rigMeshes = useFemale ? playerFemaleBoneMeshes_ : playerBoneMeshes_;
    if (rigModel.bones.empty() || box.w < 16.0f || box.h < 16.0f || fbW == 0U || fbH == 0U) {
        return;
    }

    // Clear ONLY depth inside the preview box so 3D character renders cleanly over live world/UI!
    const i32 clX = std::clamp(static_cast<i32>(std::floor(box.x)), 0, static_cast<i32>(fbW));
    const i32 clY = std::clamp(static_cast<i32>(std::floor(box.y)), 0, static_cast<i32>(fbH));
    const i32 clR = std::clamp(static_cast<i32>(std::ceil(box.x + box.w)), clX, static_cast<i32>(fbW));
    const i32 clB = std::clamp(static_cast<i32>(std::ceil(box.y + box.h)), clY, static_cast<i32>(fbH));
    if (clR <= clX || clB <= clY) {
        return;
    }
    VkClearAttachment clearDepth{};
    clearDepth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    clearDepth.clearValue.depthStencil.depth = 1.0f;
    VkClearRect clearRect{};
    clearRect.rect = VkRect2D{{clX, clY}, {static_cast<u32>(clR - clX), static_cast<u32>(clB - clY)}};
    clearRect.baseArrayLayer = 0U;
    clearRect.layerCount = 1U;
    vkCmdClearAttachments(cmd, 1U, &clearDepth, 1U, &clearRect);

    // Match OpenGL studio camera (30 deg FOV, distance 4.35 / 4.15) + studio lighting inside previewUbo
    const f32 aspect = box.w / std::max(box.h, 1.0f);
    const f32 camDistZ = overrideYawDeg.has_value() ? 4.35f : 4.15f;
    const glm::vec3 eye{0.0f, 1.04f, camDistZ};
    const glm::vec3 target{0.0f, 0.96f, 0.0f};
    const glm::mat4 view = glm::lookAt(eye, target, glm::vec3{0.0f, 1.0f, 0.0f});
    const glm::mat4 proj = perspectiveVk(glm::radians(30.0f), aspect, 0.1f, 30.0f);
    const glm::mat4 noShadowMat = glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, 5.0f});

    FrameGlobalUBO pUbo{};
    pUbo.viewProj = proj * view;
    pUbo.lightViewProj = noShadowMat;
    pUbo.cameraPosTime = glm::vec4{eye, timeSec};
    pUbo.sunDirNightVis = glm::vec4{glm::normalize(glm::vec3{0.38f, 0.66f, 0.64f}), 0.0f};
    pUbo.sunColorFogStart = glm::vec4{1.05f, 1.04f, 1.00f, 1e6f};
    pUbo.ambientGroundFogEnd = glm::vec4{0.34f, 0.34f, 0.36f, 2e6f};
    pUbo.ambientSkyGrassStart = glm::vec4{0.58f, 0.60f, 0.64f, 1e6f};
    pUbo.valleyFogParams = glm::vec4{0.0f, 0.0f, 1.0f, 0.0f};
    pUbo.underwaterParams = glm::vec4{0.0f};
    for (int i = 0; i < 4; ++i) pUbo.skyStops[i] = glm::vec4{0.10f, 0.12f, 0.16f, 1.0f};
    std::memcpy(frameBufs_[slot].previewUbo.mappedData(), &pUbo, sizeof(pUbo));
    vmaFlushAllocation(ctx_.allocator(), frameBufs_[slot].previewUbo.allocation(), 0U, sizeof(pUbo));

    setFlippedViewportRect(cmd, box.x, box.y, box.w, box.h);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipePropNoCull_.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &previewFrameSets_[slot], 0U, nullptr);

    f32 bodyYawDeg = 180.0f;
    f32 headYawDeg = 0.0f;
    f32 headPitchDeg = 0.0f;
    if (overrideYawDeg.has_value()) {
        bodyYawDeg = *overrideYawDeg + std::sin(timeSec * 0.85f) * 1.5f;
    } else {
        const f32 boxCx = box.x + box.w * 0.5f;
        const f32 headCy = box.y + box.h * 0.28f;
        const f32 normX = (mouseX >= 0.0f) ? std::clamp((mouseX - boxCx) / 240.0f, -1.0f, 1.0f) : 0.12f;
        const f32 normY = (mouseY >= 0.0f) ? std::clamp((mouseY - headCy) / 210.0f, -1.0f, 1.0f) : 0.0f;
        bodyYawDeg = 180.0f + normX * 22.0f + std::sin(timeSec * 0.9f) * 2.5f;
        headYawDeg = normX * 36.0f;
        headPitchDeg = -normY * 26.0f;
    }

    const glm::mat4 root = glm::rotate(glm::mat4{1.0f}, glm::radians(bodyYawDeg), glm::vec3{0.0f, 1.0f, 0.0f});
    std::array<BbPoseOverride, 1> overrides{{
        BbPoseOverride{"head", glm::vec3{headPitchDeg, headYawDeg, 0.0f}, glm::vec3{0.0f}},
    }};
    BbPoseInput pose{};
    pose.rootTransform = root;
    pose.animTimeSec = timeSec;
    pose.overrides = overrides;
    evaluateBbPose(rigModel, pose, playerBoneMatrices_);

    for (std::size_t bi = 0U; bi < rigModel.bones.size(); ++bi) {
        if (bi < rigMeshes.size() && rigMeshes[bi].indexCount > 0U) {
            drawPropMesh(cmd, matPlayerSet_, rigMeshes[bi], playerBoneMatrices_[bi]);
        }
    }
    const i32 headIdx = rigModel.findBone("head");
    if (headIdx >= 0 && hairStyleIdx > 0U && hairStyleIdx < kHairStyleCount) {
        const StaticMesh& hm = hairMeshes_[hairStyleIdx];
        if (hm.indexCount > 0U) {
            drawPropMesh(cmd, matHair_, hm, playerBoneMatrices_[static_cast<std::size_t>(headIdx)], hairColor);
        }
    }
    if (const i32 torsoIdx = rigModel.findBone("torso");
        torsoIdx >= 0 && static_cast<std::size_t>(torsoIdx) < playerBoneMatrices_.size()) {
        renderBackHolsteredTools(
            cmd,
            playerBoneMatrices_[static_cast<std::size_t>(torsoIdx)],
            backHolster,
            paintTipColor,
            timeSec,
            nullptr);
    }
    if (heldItem.isTool() || heldItem.isResource()) {
        if (const i32 handIdx = rigModel.findBone("arm_lower_r");
            handIdx >= 0 && static_cast<std::size_t>(handIdx) < playerBoneMatrices_.size()) {
            glm::mat4 toolMat = playerBoneMatrices_[static_cast<std::size_t>(handIdx)];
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
            drawToolItem(cmd, heldItem.tool, heldItem.metal, toolMat, paintTipColor, timeSec);
        }
    }

    // Restore main viewport & FrameGlobalUBO Set 0
    setFlippedViewport(cmd, fbW, fbH);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &frameSets_[slot], 0U, nullptr);
}

void VkRenderer::renderUiToolIcons(
    VkCommandBuffer cmd,
    u32 slot,
    u32 fbW,
    u32 fbH,
    std::span<const UiToolIconDraw> icons) {
    if (icons.empty() || fbW == 0U || fbH == 0U) {
        return;
    }

    const f32 wf = static_cast<f32>(fbW);
    const f32 hf = static_cast<f32>(fbH);

    // Clear ONLY depth attachment inside the active Dynamic Rendering pass so 3D icons depth-test cleanly over UI panels!
    VkClearAttachment clearDepth{};
    clearDepth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    clearDepth.clearValue.depthStencil.depth = 1.0f;
    VkClearRect clearRect{};
    clearRect.rect = VkRect2D{{0, 0}, {fbW, fbH}};
    clearRect.baseArrayLayer = 0U;
    clearRect.layerCount = 1U;
    vkCmdClearAttachments(cmd, 1U, &clearDepth, 1U, &clearRect);

    // Standard right-handed orthographic projection (bottom-left origin, +Z toward viewer, Vulkan [0..1] depth)
    const glm::mat4 uiOrtho = orthoVk(0.0f, wf, 0.0f, hf, -250.0f, 250.0f);
    const glm::mat4 noShadowMat = glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.0f, 5.0f});

    FrameGlobalUBO iconUbo{};
    iconUbo.viewProj = uiOrtho;
    iconUbo.lightViewProj = noShadowMat;
    iconUbo.cameraPosTime = glm::vec4{wf * 0.5f, hf * 0.5f, 200.0f, 0.0f};
    iconUbo.sunDirNightVis = glm::vec4{glm::normalize(glm::vec3{0.42f, 0.68f, 0.60f}), 0.0f};
    iconUbo.sunColorFogStart = glm::vec4{1.08f, 1.06f, 1.00f, 1e6f};
    iconUbo.ambientGroundFogEnd = glm::vec4{0.36f, 0.36f, 0.38f, 2e6f};
    iconUbo.ambientSkyGrassStart = glm::vec4{0.62f, 0.64f, 0.68f, 1e6f};
    iconUbo.valleyFogParams = glm::vec4{0.0f, 0.0f, 1.0f, 0.0f};
    iconUbo.underwaterParams = glm::vec4{0.0f};
    std::memcpy(frameBufs_[slot].iconUbo.mappedData(), &iconUbo, sizeof(iconUbo));
    vmaFlushAllocation(ctx_.allocator(), frameBufs_[slot].iconUbo.allocation(), 0U, sizeof(iconUbo));

    setFlippedViewport(cmd, fbW, fbH);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeProp_.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &iconFrameSets_[slot], 0U, nullptr);

    for (const UiToolIconDraw& ic : icons) {
        if (ic.isScaffoldBlock) {
            const ToolVkModel& sm = scaffoldIconModel_;
            if (sm.handleMesh.indexCount == 0U) continue;
            glm::mat4 rot{1.0f};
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
                const glm::vec3 rc = glm::vec3(rot * glm::vec4{corner, 1.0f});
                rMin = glm::min(rMin, rc);
                rMax = glm::max(rMax, rc);
            }
            const glm::vec3 rotCenter = (rMin + rMax) * 0.5f;
            const f32 maxProj = std::max({rMax.x - rMin.x, rMax.y - rMin.y, 0.05f});
            const f32 scale = (ic.radius * 2.02f) / maxProj;
            const f32 glY = hf - ic.center.y;
            glm::mat4 model{1.0f};
            model = glm::translate(model, glm::vec3{ic.center.x, glY, 0.0f});
            model = glm::scale(model, glm::vec3{scale});
            model = glm::translate(model, -rotCenter);
            model = model * rot;
            drawPropMesh(cmd, sm.matSet, sm.handleMesh, model, glm::vec3{1.0f});
            continue;
        }

        const std::size_t tIdx = static_cast<std::size_t>(ic.tool);
        if (ic.tool == ToolKind::None || tIdx >= toolModels_.size()) continue;
        const ToolVkModel& tm = toolModels_[tIdx];
        if (tm.handleMesh.indexCount == 0U && tm.bladeMesh.indexCount == 0U) continue;

        f32 yawDeg = (ic.tool == ToolKind::MetalShovel) ? 24.0f : -70.0f;
        f32 pitchDeg = (ic.tool == ToolKind::MetalShovel) ? 16.0f : 14.0f;
        f32 tiltDeg = -42.0f;
        if (ic.tool == ToolKind::Cobblestone || ic.tool == ToolKind::Flint || ic.tool == ToolKind::CopperNugget) {
            yawDeg = 32.0f;
            pitchDeg = 28.0f;
            tiltDeg = 0.0f;
        } else if (ic.tool == ToolKind::Stick) {
            yawDeg = 18.0f;
            pitchDeg = 24.0f;
            tiltDeg = -34.0f;
        }

        glm::mat4 rot{1.0f};
        rot = glm::rotate(rot, glm::radians(tiltDeg), glm::vec3{0.0f, 0.0f, 1.0f});
        rot = glm::rotate(rot, glm::radians(pitchDeg), glm::vec3{1.0f, 0.0f, 0.0f});
        rot = glm::rotate(rot, glm::radians(yawDeg), glm::vec3{0.0f, 1.0f, 0.0f});

        glm::vec3 rMin{1e9f};
        glm::vec3 rMax{-1e9f};
        for (int mask = 0; mask < 8; ++mask) {
            const glm::vec3 corner{
                (mask & 1) ? tm.boundsMax.x : tm.boundsMin.x,
                (mask & 2) ? tm.boundsMax.y : tm.boundsMin.y,
                (mask & 4) ? tm.boundsMax.z : tm.boundsMin.z,
            };
            const glm::vec3 rc = glm::vec3(rot * glm::vec4{corner, 1.0f});
            rMin = glm::min(rMin, rc);
            rMax = glm::max(rMax, rc);
        }
        const glm::vec3 rotCenter = (rMin + rMax) * 0.5f;
        const f32 maxProj = std::max({rMax.x - rMin.x, rMax.y - rMin.y, 0.05f});
        const f32 scale = (ic.radius * 2.02f) / maxProj;

        const f32 glY = hf - ic.center.y;
        glm::mat4 model{1.0f};
        model = glm::translate(model, glm::vec3{ic.center.x, glY, 0.0f});
        model = glm::scale(model, glm::vec3{scale});
        model = glm::translate(model, -rotCenter);
        model = model * rot;

        const bool hasTex = static_cast<bool>(tm.tex);
        const MetalMaterialInfo mi = metalMaterialInfo(isFlintOnlyTool(ic.tool) ? MetalType::Flint : ic.metal);

        if (tm.handleMesh.indexCount > 0U) {
            const glm::vec3 hTint = hasTex ? glm::vec3{1.0f} : glm::vec3{0.46f, 0.30f, 0.16f};
            drawPropMesh(cmd, tm.matSet, tm.handleMesh, model, hTint);
        }
        if (tm.bladeMesh.indexCount > 0U) {
            glm::vec3 bTint = mi.bladeColor;
            if (ic.tool == ToolKind::TorchLit) {
                bTint = glm::vec3{1.95f, 1.05f, 0.28f};
            } else if (ic.tool == ToolKind::TorchUnlit) {
                bTint = glm::vec3{0.30f, 0.25f, 0.22f};
            } else if (ic.tool == ToolKind::Paintbrush) {
                bTint = ic.paintTipColor;
            }
            drawPropMesh(cmd, tm.matSet, tm.bladeMesh, model, bTint);
        }
    }

    // Restore main FrameGlobalUBO Set 0
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_.get(), 0U, 1U, &frameSets_[slot], 0U, nullptr);
}

} // namespace voxel::vk
