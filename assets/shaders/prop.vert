#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;

uniform mat4 u_ViewProj;
uniform mat4 u_LightViewProj;
uniform vec3 u_WorldPos;
uniform float u_YawRad;

out vec3 v_WorldPos;
out vec3 v_LocalPos;
out vec3 v_Normal;
out vec2 v_Uv;
out vec4 v_LightSpacePos;

void main() {
    float c = cos(u_YawRad);
    float s = sin(u_YawRad);
    vec3 rotPos = vec3(
        c * a_Pos.x + s * a_Pos.z,
        a_Pos.y,
        -s * a_Pos.x + c * a_Pos.z);
    vec3 rotNrm = normalize(vec3(
        c * a_Normal.x + s * a_Normal.z,
        a_Normal.y,
        -s * a_Normal.x + c * a_Normal.z));

    vec3 worldPos = u_WorldPos + rotPos;
    v_WorldPos = worldPos;
    v_LocalPos = a_Pos;
    v_Normal = rotNrm;
    v_Uv = a_Uv;
    v_LightSpacePos = u_LightViewProj * vec4(worldPos, 1.0);
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
