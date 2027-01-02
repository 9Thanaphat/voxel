#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 v_Normal;
layout(location = 1) in vec4 v_Color;
layout(location = 2) in vec3 v_LocalPos;

layout(location = 0) out vec4 o_Color;

void main() {
    // Subtle directional face shading + soft voxel-cell border highlight so 3D depth reads clearly
    float faceShade = 0.82 + 0.18 * clamp(v_Normal.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 edgeDist = abs(v_LocalPos);
    float maxAxis = max(edgeDist.x, max(edgeDist.y, edgeDist.z));
    float midAxis = edgeDist.x + edgeDist.y + edgeDist.z - maxAxis - min(edgeDist.x, min(edgeDist.y, edgeDist.z));
    float border = smoothstep(0.44, 0.495, midAxis) * 0.07;

    vec3 rgb = clamp(v_Color.rgb * faceShade + vec3(border), 0.0, 1.0);
    o_Color = vec4(rgb, v_Color.a);
}
