#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 2) in vec2 a_Uv;
layout(location = 4) in float a_TintMode;

uniform mat4 u_LightViewProj;
uniform mat4 u_Model;

out vec2 v_Uv;
out float v_Layer;
out float v_AlphaCut;

void main() {
    v_Uv = a_Uv;
    v_Layer = (a_TintMode > 3.5) ? 1.0 : 0.0;
    v_AlphaCut = (a_TintMode > 2.5) ? 1.0 : 0.0;
    gl_Position = u_LightViewProj * u_Model * vec4(a_Pos, 1.0);
}
