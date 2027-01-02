#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec2 v_Uv;
layout(location = 1) in float v_Layer;

layout(set = 1, binding = 3) uniform sampler2DArray u_GrassArray;

void main() {
    ivec2 px = ivec2(floor(v_Uv.x * 16.0), floor((1.0 - v_Uv.y) * 32.0));
    vec2 ps1Uv = vec2((float(px.x) + 0.5) / 16.0, (float(px.y) + 0.5) / 32.0);
    float a = texture(u_GrassArray, vec3(ps1Uv, v_Layer)).a;
    if (a < 0.45) {
        discard;
    }
}
