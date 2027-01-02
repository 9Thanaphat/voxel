#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos; // Unit cube corner in [0..1]^3


void main() {
    vec3 worldPos = mix(u_BoxMin, u_BoxMax, a_Pos);
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
