#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;

// Per-instance attributes (48 bytes = FishRenderInstance)
layout(location = 3) in vec4 a_WorldPosScale;      // xyz = world pos, w = uniform scale
layout(location = 4) in vec4 a_YawPitchPhaseSpeed; // x = yawRad, y = pitchRad, z = wagPhase, w = wagSpeedMul
layout(location = 5) in vec4 a_SpeciesWagFlags;    // x = texLayer (0..23), y = wagAmp, z = animMode (0..3), w = halfLen


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec2 v_Uv;
layout(location = 3) out float v_Layer;
layout(location = 4) out float v_Biolum;

void main() {
    vec3 worldCenter = a_WorldPosScale.xyz;
    float scale = a_WorldPosScale.w;
    float yaw = a_YawPitchPhaseSpeed.x;
    float pitch = a_YawPitchPhaseSpeed.y;
    float wagPhase = a_YawPitchPhaseSpeed.z;
    float texLayer = a_SpeciesWagFlags.x;
    float wagAmp = a_SpeciesWagFlags.y;
    float animMode = a_SpeciesWagFlags.z;
    float halfLen = max(a_SpeciesWagFlags.w, 0.10);

    vec3 local = a_Pos * scale;
    float scaledHalf = halfLen * scale;

    // Sinusoidal spine-wag anchored at nose (+Z) and sweeping smoothly through tail (-Z)!
    float tailT = clamp((scaledHalf - local.z) / max(scaledHalf * 2.0, 0.08), 0.0, 1.0);
    float bendW = tailT * tailT;
    float waveK = 4.6 / max(scaledHalf, 0.10);
    float wag = sin(wagPhase - local.z * waveK) * (wagAmp * scale) * bendW;

    if (animMode > 0.5 && animMode < 1.5) {
        // Mode 1: Sand Flounder vertical undulating glide!
        local.y += wag * 0.85;
    } else if (animMode >= 1.5 && animMode < 2.5) {
        // Mode 2: Spotted Eagle Ray graceful sinusoidal wing-flapping + gentle whip-tail wave!
        float wingT = clamp(abs(local.x) / max(scaledHalf * 0.85, 0.10), 0.0, 1.0);
        float flap = sin(wagPhase - wingT * 1.55 - local.z * 2.0) * (wagAmp * scale) * (wingT * wingT);
        local.y += flap + wag * 0.18;
    } else {
        // Mode 0 & 3: Classic lateral fish tail-swish
        local.x += wag;
    }

    // Apply pitch around X, then yaw around Y (matching FishSystem yaw = atan2(vx, vz) where +Z is forward!)
    float cp = cos(pitch);
    float sp = sin(pitch);
    vec3 pitched = vec3(
        local.x,
        local.y * cp - local.z * sp,
        local.y * sp + local.z * cp);

    vec3 nPitched = vec3(
        a_Normal.x,
        a_Normal.y * cp - a_Normal.z * sp,
        a_Normal.y * sp + a_Normal.z * cp);

    float cy = cos(yaw);
    float sy = sin(yaw);
    vec3 worldOffset = vec3(
        pitched.x * cy + pitched.z * sy,
        pitched.y,
        -pitched.x * sy + pitched.z * cy);

    vec3 worldNormal = normalize(vec3(
        nPitched.x * cy + nPitched.z * sy,
        nPitched.y,
        -nPitched.x * sy + nPitched.z * cy));

    vec3 worldPos = worldCenter + worldOffset;
    v_WorldPos = worldPos;
    v_Normal = worldNormal;
    v_Uv = a_Uv;
    v_Layer = texLayer;
    v_Biolum = (animMode >= 2.5) ? 1.0 : 0.0;

    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
