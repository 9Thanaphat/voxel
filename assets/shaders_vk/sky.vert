#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"


layout(location = 0) out vec3 v_RayDir;
layout(location = 1) out vec2 v_ScreenUv;

void main() {
    const vec2 kVerts[3] = vec2[3](
        vec2(-1.0, -1.0),
        vec2( 3.0, -1.0),
        vec2(-1.0,  3.0)
    );
    vec2 ndc = kVerts[gl_VertexIndex];
    v_ScreenUv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    vec4 wp = u_InvRotViewProj * vec4(ndc, 1.0, 1.0);
    v_RayDir = wp.xyz / wp.w;
    gl_Position = vec4(ndc, 1.0, 1.0);
}
