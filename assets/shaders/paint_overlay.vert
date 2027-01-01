#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Color;

uniform mat4 u_ViewProj;
uniform vec3 u_CameraPos;

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec4 v_Color;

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
