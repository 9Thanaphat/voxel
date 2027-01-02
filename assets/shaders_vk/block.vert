#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;
layout(location = 3) in vec3 a_BiomeColor;
layout(location = 4) in float a_TintMode; // 0 = untinted, 1 = full biome tint (top), 2 = biome-tinted overlay (side)
layout(location = 5) in float a_Ao;       // Per-vertex voxel ambient occlusion


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec2 v_Uv;
layout(location = 3) out vec3 v_BiomeColor;
layout(location = 4) out float v_TintMode;
layout(location = 5) out float v_Ao;

void main() {
    vec4 worldPos = (g_Push.param0.w > 0.5)
        ? vec4(a_Pos + g_ChunkOrigins.origins[gl_BaseInstance].xyz, 1.0)
        : (u_Model * vec4(a_Pos, 1.0));
    v_WorldPos = worldPos.xyz;
    v_Normal = (g_Push.param0.w > 0.5) ? a_Normal : normalize(mat3(u_Model) * a_Normal);
    v_Uv = a_Uv;
    v_BiomeColor = a_BiomeColor;
    v_TintMode = a_TintMode;
    v_Ao = a_Ao;
    gl_Position = u_ViewProj * worldPos;
}
