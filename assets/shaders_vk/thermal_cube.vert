#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;      // Unit cube in [-0.5 .. 0.5]^3
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_PosScale; // xyz = world center, w = cube size
layout(location = 3) in vec4 a_Color;    // rgba = thermal color & alpha


layout(location = 0) out vec3 v_Normal;
layout(location = 1) out vec4 v_Color;
layout(location = 2) out vec3 v_LocalPos;

void main() {
    vec3 worldPos = a_PosScale.xyz + a_Pos * a_PosScale.w;
    v_Normal = a_Normal;
    v_Color = a_Color;
    v_LocalPos = a_Pos;
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
