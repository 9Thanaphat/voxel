#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Color;


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec4 v_Color;

void main() {
    vec3 n = normalize(a_Normal);
    vec3 toCam = u_CameraPos - a_Pos;
    float dist = length(toCam);
    // Tiny view-aligned pull eliminates float32 Z-fighting at large world coords without protruding past block corners!
    vec3 viewPull = (dist > 0.05) ? (toCam / dist) * min(0.0075, dist * 0.0016) : vec3(0.0);
    vec3 worldPos = a_Pos + viewPull;
    v_WorldPos = worldPos;
    v_Normal = n;
    v_Color = a_Color;
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
