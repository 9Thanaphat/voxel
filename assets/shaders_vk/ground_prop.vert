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
layout(location = 5) out float v_Glow;
layout(location = 6) out float v_FruitMode;

void main() {
    float c = cos(i_PosAndYaw.w);
    float s = sin(i_PosAndYaw.w);
    float fruitMode = floor(i_ScaleAndPad.w + 1e-4);
    float swayW = fract(i_ScaleAndPad.w);
    vec3 sc = max(i_ScaleAndPad.xyz, vec3(0.05));
    vec3 p = a_Pos * sc;
    // Hide 3D berry/blossom/grain studs cleanly (u >= 0.501) during Sprout/Growing/Leafy/Harvested/Dormant
    if (fruitMode > 0.5 && fruitMode < 1.5 && a_Uv.x >= 0.501) {
        p = vec3(0.0);
    }
    // Gentle directional wind sway for 3D bushes, shrubs & wild crops (swayW > 0)
    if (swayW > 0.001) {
        vec2 wDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        float wSpd = clamp(u_WindDirAndSpeed.z / 9.0, 0.15, 2.0);
        float ph = dot(i_PosAndYaw.xz, vec2(0.35, 0.27)) - mod(u_TimeSec * 2.1, 6.2831853);
        float tip = max(0.0, p.y) * max(0.0, p.y);
        vec2 off = wDir * (sin(ph) * 0.045 + 0.025) * swayW * wSpd * tip;
        p.x += off.x;
        p.z += off.y;
    }
    vec3 rotPos = vec3(p.x * c + p.z * s, p.y, -p.x * s + p.z * c);
    vec3 nScaled = normalize(a_Normal / sc);
    vec3 rotNrm = normalize(vec3(nScaled.x * c + nScaled.z * s, nScaled.y, -nScaled.x * s + nScaled.z * c));

    vec3 worldPos = i_PosAndYaw.xyz + rotPos;
    v_WorldPos = worldPos;
    v_Normal = rotNrm;
    v_Uv = a_Uv;
    v_LightSpacePos = u_LightViewProj * vec4(worldPos, 1.0);
    v_Tint = i_TintAndPad.xyz;
    v_Glow = max(0.0, i_TintAndPad.w - 1.0);
    v_FruitMode = fruitMode;
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
