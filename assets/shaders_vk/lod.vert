#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec3 a_Color;
layout(location = 3) in vec3 a_WaterMeta;  // x = isWater, y = waterDepth, z = waterFoam
layout(location = 4) in vec4 a_DetailMeta; // x = forestDensity, y = temperature, z = slope01, w = isAcidWater


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec3 v_Color;
layout(location = 3) out vec3 v_WaterMeta;
layout(location = 4) out vec4 v_DetailMeta;

void main() {
    v_WorldPos = a_Pos;
    v_Normal = a_Normal;
    v_Color = a_Color;
    v_WaterMeta = a_WaterMeta;
    v_DetailMeta = a_DetailMeta;
    gl_Position = u_ViewProj * vec4(a_Pos, 1.0);
}
