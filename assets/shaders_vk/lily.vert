#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;   // x in [-0.5..0.5], y = 0, z in [-0.5..0.5]
layout(location = 1) in vec2 a_Uv;

layout(location = 2) in vec4 a_PosScale;     // xyz = water surface pos, w = pad size
layout(location = 3) in vec4 a_HeightYawVar; // x = unused, y = yawRad, z = texLayer (0..1), w = bobPhase
layout(location = 4) in vec4 a_TintShade;    // rgb = slight green tint variation, a = shade
layout(location = 5) in vec4 a_WaterFlow;    // xy = local river current (m/s), z = water weight, w = depth


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec2 v_Uv;
layout(location = 2) out vec3 v_Tint;
layout(location = 3) out float v_Shade;
layout(location = 4) out float v_Layer;

void main() {
    vec3 basePos = a_PosScale.xyz;
    float padScale = a_PosScale.w;
    float yaw = a_HeightYawVar.y;
    float layer = a_HeightYawVar.z;
    float phase = a_HeightYawVar.w * 6.2831853;

    float camDist = length(basePos - u_CameraPos);
    float distScale = 1.0 - smoothstep(u_FadeStart, u_FadeEnd, camDist);

    float c = cos(yaw);
    float s = sin(yaw);
    vec3 local = vec3(
        (c * a_Pos.x + s * a_Pos.z) * padScale * distScale,
        0.0,
        (-s * a_Pos.x + c * a_Pos.z) * padScale * distScale);

    // Gentle floating bob + current-driven surge on rivers, calm ponds & ocean sargassum rafts!
    float flowSpd = length(a_WaterFlow.xy);
    vec2 flowDir = (flowSpd > 0.03) ? (a_WaterFlow.xy / flowSpd) : vec2(1.0, 0.0);
    float oceanMul = (layer >= 6.5) ? 2.1 : 1.0;
    float wavePhase = u_TimeSec * (1.9 + flowSpd * 1.1) + basePos.x * 0.45 + basePos.z * 0.38 + phase;
    float bob = sin(wavePhase) * (0.018 + min(flowSpd * 0.016, 0.025)) * oceanMul;
    vec2 driftXZ = flowDir * (sin(wavePhase * 0.85) * min(0.065, 0.015 + flowSpd * 0.045) * distScale);
    vec3 worldPos = basePos + local + vec3(driftXZ.x, bob, driftXZ.y);

    v_WorldPos = worldPos;
    v_Uv = a_Uv;
    v_Tint = a_TintShade.rgb;
    v_Shade = a_TintShade.a;
    v_Layer = layer;

    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
