#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_Uv;

// Per-instance attributes (48 bytes = BirdRenderInstance)
layout(location = 3) in vec4 a_WorldPosScale;       // xyz = world pos, w = uniform scale
layout(location = 4) in vec4 a_YawPitchRollPhase;   // x = yawRad, y = pitchRad, z = bankRollRad, w = flapPhase
layout(location = 5) in vec4 a_SpeciesPostureFlags; // x = texLayer (0..11), y = flapAmp, z = postureMode (0..4), w = shoulderX


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec2 v_Uv;
layout(location = 3) out float v_Layer;

void main() {
    vec3 worldCenter = a_WorldPosScale.xyz;
    float scale = a_WorldPosScale.w;
    float yaw = a_YawPitchRollPhase.x;
    float pitch = a_YawPitchRollPhase.y;
    float roll = a_YawPitchRollPhase.z;
    float flapPhase = a_YawPitchRollPhase.w;
    float texLayer = a_SpeciesPostureFlags.x;
    float flapAmp = a_SpeciesPostureFlags.y;
    float posture = a_SpeciesPostureFlags.z;
    float shX = a_SpeciesPostureFlags.w * scale;
    float shY = 0.015 * scale;

    vec3 local = a_Pos * scale;
    vec3 nLocal = a_Normal;

    float absX = abs(local.x);
    float side = (local.x >= 0.0) ? 1.0 : -1.0;

    if (posture < 0.5) {
        // Mode 0: Active Wing-Flapping Flight (with outer feather phase lag + subtle body heave!)
        if (absX > shX + 0.001) {
            float dx = absX - shX;
            float dy = local.y - shY;
            float spanNorm = clamp(dx / max(shX * 6.0, 0.16), 0.0, 1.0);
            float ang = sin(flapPhase - spanNorm * 0.55) * flapAmp;
            float ca = cos(ang);
            float sa = sin(ang);
            float rx = dx * ca - dy * sa;
            float ry = dx * sa + dy * ca;
            local.x = side * (shX + rx);
            local.y = shY + ry;
            float nxSide = nLocal.x * side;
            nLocal.x = side * (nxSide * ca - nLocal.y * sa);
            nLocal.y = nxSide * sa + nLocal.y * ca;
        }
        // Subtle aerodynamic body heave counter-phase to downstroke
        local.y -= cos(flapPhase) * (0.025 * scale);
    } else if (posture < 1.5) {
        // Mode 1: Majestic Thermal Soar / Glide (gentle upward dihedral + subtle thermal ripple)
        if (absX > shX + 0.001) {
            float dx = absX - shX;
            float dy = local.y - shY;
            float spanNorm = clamp(dx / max(shX * 6.0, 0.16), 0.0, 1.0);
            float ang = 0.17 + sin(flapPhase + spanNorm * 0.8) * 0.045;
            float ca = cos(ang);
            float sa = sin(ang);
            float rx = dx * ca - dy * sa;
            float ry = dx * sa + dy * ca;
            local.x = side * (shX + rx);
            local.y = shY + ry;
            float nxSide = nLocal.x * side;
            nLocal.x = side * (nxSide * ca - nLocal.y * sa);
            nLocal.y = nxSide * sa + nLocal.y * ca;
        }
    } else {
        // Mode 2 (Perched/Sleep), Mode 3 (GroundForage), Mode 4 (WaterFloat): Fold wings neatly flush against flanks!
        if (absX > shX + 0.001) {
            float dx = absX - shX;
            float dy = local.y - shY;
            local.x = side * (shX + 0.010 * scale + dx * 0.13);
            local.y = shY - dx * 0.16 + dy * 0.85;
            local.z -= dx * 0.42;
        }
        if (posture > 2.5 && posture < 3.5) {
            // Mode 3: Ground hopping & periodic pecking bob!
            float hop = abs(sin(flapPhase)) * (0.038 * scale);
            local.y += hop;
            float peck = pow(max(0.0, sin(flapPhase * 0.45)), 4.0) * 0.34;
            pitch += peck;
        } else if (posture >= 3.5) {
            // Mode 4: Mallard Duck water floating (tuck feet smoothly below waterline + calm bob!)
            if (local.y < -0.075 * scale) {
                local.y = -0.075 * scale;
            }
            local.y += sin(flapPhase) * (0.016 * scale);
            roll += sin(flapPhase * 0.7) * 0.04;
        } else {
            // Mode 2: Subtle calm breathing while perched/sleeping
            local.y += sin(flapPhase) * (0.006 * scale);
        }
    }

    // 1) Aerodynamic Bank Roll around Z
    float cr = cos(roll);
    float sr = sin(roll);
    vec3 rolled = vec3(local.x * cr - local.y * sr, local.x * sr + local.y * cr, local.z);
    vec3 nRolled = vec3(nLocal.x * cr - nLocal.y * sr, nLocal.x * sr + nLocal.y * cr, nLocal.z);

    // 2) Pitch around X
    float cp = cos(pitch);
    float sp = sin(pitch);
    vec3 pitched = vec3(rolled.x, rolled.y * cp - rolled.z * sp, rolled.y * sp + rolled.z * cp);
    vec3 nPitched = vec3(nRolled.x, nRolled.y * cp - nRolled.z * sp, nRolled.y * sp + nRolled.z * cp);

    // 3) Yaw around Y (+Z forward matching atan2(vx, vz))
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

    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
