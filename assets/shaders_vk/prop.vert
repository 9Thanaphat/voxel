#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_LocalPos;
layout(location = 2) out vec3 v_Normal;
layout(location = 3) out vec2 v_Uv;
layout(location = 4) out vec4 v_LightSpacePos;

void main() {
    vec4 worldPos4 = u_Model * vec4(a_Pos, 1.0);
    vec3 worldPos = worldPos4.xyz;
    vec3 rotNrm = normalize(mat3(u_Model) * a_Normal);

    v_WorldPos = worldPos;
    v_LocalPos = a_Pos;
    v_Normal = rotNrm;
    v_Uv = a_Uv;
    v_LightSpacePos = u_LightViewProj * worldPos4;
    gl_Position = u_ViewProj * worldPos4;
}
