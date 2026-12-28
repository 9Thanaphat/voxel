#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;
layout(location = 3) in vec3 a_BiomeColor;
layout(location = 4) in float a_TintMode; // 0 = untinted, 1 = full biome tint (top), 2 = biome-tinted overlay (side)
layout(location = 5) in float a_Ao;       // Per-vertex voxel ambient occlusion

uniform mat4 u_ViewProj;
uniform mat4 u_Model;

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_Uv;
out vec3 v_BiomeColor;
out float v_TintMode;
out float v_Ao;

void main() {
    vec4 worldPos = u_Model * vec4(a_Pos, 1.0);
    v_WorldPos = worldPos.xyz;
    v_Normal = normalize(mat3(u_Model) * a_Normal);
    v_Uv = a_Uv;
    v_BiomeColor = a_BiomeColor;
    v_TintMode = a_TintMode;
    v_Ao = a_Ao;
    gl_Position = u_ViewProj * worldPos;
}
