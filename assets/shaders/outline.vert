#version 460 core

layout(location = 0) in vec3 a_Pos; // Unit cube corner in [0..1]^3

uniform mat4 u_ViewProj;
uniform vec3 u_BoxMin;
uniform vec3 u_BoxMax;

void main() {
    vec3 worldPos = mix(u_BoxMin, u_BoxMax, a_Pos);
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
