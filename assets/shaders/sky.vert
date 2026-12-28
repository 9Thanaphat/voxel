#version 460 core

uniform mat4 u_InvRotViewProj;

out vec3 v_RayDir;
out vec2 v_ScreenUv;

void main() {
    const vec2 kVerts[3] = vec2[3](
        vec2(-1.0, -1.0),
        vec2( 3.0, -1.0),
        vec2(-1.0,  3.0)
    );
    vec2 ndc = kVerts[gl_VertexID];
    v_ScreenUv = ndc * 0.5 + 0.5;
    vec4 wp = u_InvRotViewProj * vec4(ndc, 1.0, 1.0);
    v_RayDir = wp.xyz / wp.w;
    gl_Position = vec4(ndc, 1.0, 1.0);
}
