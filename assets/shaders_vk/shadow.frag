#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec2 v_Uv;
layout(location = 1) in float v_Layer;
layout(location = 2) in float v_AlphaCut;

layout(set = 1, binding = 2) uniform sampler2DArray u_FoliageArray;

void main() {
    if (u_IsFoliage == 1 || v_AlphaCut > 0.5) {
        ivec2 leafPx = ivec2(floor(v_Uv * 64.0));
        vec2 ps1Uv = (vec2(leafPx) + 0.5) / 64.0;
        float a = texture(u_FoliageArray, vec3(ps1Uv, v_Layer)).a;
        if (a < 0.45) {
            discard;
        }
    }
}
