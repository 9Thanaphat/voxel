#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 2) in vec2 a_Uv;
layout(location = 4) in float a_TintMode;


layout(location = 0) out vec2 v_Uv;
layout(location = 1) out float v_Layer;
layout(location = 2) out float v_AlphaCut;

void main() {
    v_Uv = a_Uv;
    v_Layer = (a_TintMode > 3.5) ? 1.0 : 0.0;
    v_AlphaCut = (a_TintMode > 2.5) ? 1.0 : 0.0;
    vec4 worldPos = (g_Push.param0.w > 0.5)
        ? vec4(a_Pos + g_ChunkOrigins.origins[gl_BaseInstance].xyz, 1.0)
        : (u_Model * vec4(a_Pos, 1.0));
    gl_Position = u_LightViewProj * worldPos;
}
