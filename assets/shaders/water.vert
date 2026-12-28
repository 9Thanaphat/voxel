#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_FlowVel;
layout(location = 3) in float a_Depth;
layout(location = 4) in float a_Foam;

uniform mat4 u_ViewProj;
uniform float u_TimeSec;

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_FlowVel;
out float v_Depth;
out float v_Foam;

void main() {
    vec3 pos = a_Pos;
    // Gentle vertical wave ripple on open water surfaces (flat on vertical waterfalls)
    float speed = length(a_FlowVel);
    float waveAmp = (abs(a_Normal.y) > 0.5) ? (0.035 + min(speed, 4.0) * 0.008) : 0.0;
    pos.y += sin(pos.x * 1.4 - a_FlowVel.x * u_TimeSec * 1.8 + pos.z * 1.1 - a_FlowVel.y * u_TimeSec * 1.8) * waveAmp;

    v_WorldPos = pos;
    v_Normal = normalize(a_Normal);
    v_FlowVel = a_FlowVel;
    v_Depth = a_Depth;
    v_Foam = a_Foam;
    gl_Position = u_ViewProj * vec4(pos, 1.0);
}
