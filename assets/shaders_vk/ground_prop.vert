#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;
layout(location = 3) in vec4 i_PosAndYaw;   // xyz = world pos, w = yawRad
layout(location = 4) in vec4 i_ScaleAndPad; // xyz = non-uniform scale
layout(location = 5) in vec4 i_TintAndPad;  // xyz = RGB tint


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec2 v_Uv;
layout(location = 3) out vec4 v_LightSpacePos;
layout(location = 4) out vec3 v_Tint;

void main() {
    float c = cos(i_PosAndYaw.w);
    float s = sin(i_PosAndYaw.w);
    vec3 sc = max(i_ScaleAndPad.xyz, vec3(0.05));
    vec3 p = a_Pos * sc;
    vec3 rotPos = vec3(p.x * c + p.z * s, p.y, -p.x * s + p.z * c);
    vec3 nScaled = normalize(a_Normal / sc);
    vec3 rotNrm = normalize(vec3(nScaled.x * c + nScaled.z * s, nScaled.y, -nScaled.x * s + nScaled.z * c));

    vec3 worldPos = i_PosAndYaw.xyz + rotPos;
    v_WorldPos = worldPos;
    v_Normal = rotNrm;
    v_Uv = a_Uv;
    v_LightSpacePos = u_LightViewProj * vec4(worldPos, 1.0);
    v_Tint = i_TintAndPad.xyz;
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
