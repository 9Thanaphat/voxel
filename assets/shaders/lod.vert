#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec3 a_Color;
layout(location = 3) in vec3 a_WaterMeta;  // x = isWater, y = waterDepth, z = waterFoam
layout(location = 4) in vec4 a_DetailMeta; // x = forestDensity, y = temperature, z = slope01, w = isAcidWater

uniform mat4 u_ViewProj;

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec3 v_Color;
out vec3 v_WaterMeta;
out vec4 v_DetailMeta;

void main() {
    v_WorldPos = a_Pos;
    v_Normal = a_Normal;
    v_Color = a_Color;
    v_WaterMeta = a_WaterMeta;
    v_DetailMeta = a_DetailMeta;
    gl_Position = u_ViewProj * vec4(a_Pos, 1.0);
}
