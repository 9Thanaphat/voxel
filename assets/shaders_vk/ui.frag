#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec4 v_Color;
layout(location = 1) in vec2 v_Uv;

layout(set = 1, binding = 0) uniform sampler2D u_AtlasTex;

layout(location = 0) out vec4 o_Color;

void main() {
    if (v_Uv.x >= 0.0) {
        vec4 tex = texture(u_AtlasTex, v_Uv);
        if (tex.a < 0.01) {
            discard;
        }
        o_Color = vec4(tex.rgb * v_Color.rgb, tex.a * v_Color.a);
    } else {
        o_Color = v_Color;
    }
}
