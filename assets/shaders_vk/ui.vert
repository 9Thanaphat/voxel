#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec2 a_Pos;
layout(location = 1) in vec4 a_Color;
layout(location = 2) in vec2 a_Uv;


layout(location = 0) out vec4 v_Color;
layout(location = 1) out vec2 v_Uv;

void main() {
    vec2 ndc = (a_Pos / u_Viewport) * 2.0 - 1.0;
    ndc.y = -ndc.y; // Top-left pixel origin (0, 0)
    v_Color = a_Color;
    v_Uv = a_Uv;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
