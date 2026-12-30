#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_FlowVel;
layout(location = 3) in float a_Depth;
layout(location = 4) in float a_Foam;
layout(location = 5) in vec3 a_WaterTint;
layout(location = 6) in vec4 a_OceanWaveMeta; // xy=shoreDirXZ, z=oceanExposure, w=shoreProximity

uniform mat4 u_ViewProj;
uniform float u_TimeSec;
uniform vec3 u_WindDirAndSpeed;

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_FlowVel;
out float v_Depth;
out float v_Foam;
out vec3 v_WaterTint;
out float v_CrestFoam;
out float v_ShoreProx;
out float v_ShorePhase;

const float kTwoPi = 6.28318530718;

vec2 rotate2D(vec2 v, float rad) {
    float c = cos(rad);
    float s = sin(rad);
    return vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}

void addGerstnerWave(
    vec2 worldXZ,
    vec2 dir,
    float wavelength,
    float amp,
    float steepness,
    float speed,
    inout vec3 disp,
    inout vec3 tangent,
    inout vec3 binormal) {
    float k = kTwoPi / wavelength;
    float f = dot(dir, worldXZ) * k - u_TimeSec * speed;
    float s = sin(f);
    float c = cos(f);
    float q = clamp(steepness, 0.0, 0.42);
    float wa = k * amp;

    disp.x += dir.x * (q * amp * c);
    disp.y += amp * s;
    disp.z += dir.y * (q * amp * c);

    tangent += vec3(
        -dir.x * dir.x * (q * wa * s),
        dir.x * (wa * c),
        -dir.x * dir.y * (q * wa * s));
    binormal += vec3(
        -dir.x * dir.y * (q * wa * s),
        dir.y * (wa * c),
        -dir.y * dir.y * (q * wa * s));
}

void main() {
    vec3 pos = a_Pos;
    vec3 nrm = normalize(a_Normal);
    float oceanExp = a_OceanWaveMeta.z;
    float shoreProx = a_OceanWaveMeta.w;
    float crestFoam = 0.0;
    float shorePhase = 0.0;

    if (abs(a_Normal.y) > 0.5) {
        if (oceanExp > 0.01) {
            // 1. Multi-Octave 3D Gerstner Swells in Open Ocean & Deep Ocean (wind-driven!)
            vec2 baseWind = (length(u_WindDirAndSpeed.xy) > 1e-4)
                ? normalize(u_WindDirAndSpeed.xy)
                : vec2(0.85, 0.52);
            float windScale = clamp(u_WindDirAndSpeed.z / 9.5, 0.35, 2.25);
            float shoalDamp = smoothstep(0.45, 18.0, a_Depth);
            float ampScale = oceanExp * windScale * shoalDamp;

            vec3 disp = vec3(0.0);
            vec3 tangent = vec3(1.0, 0.0, 0.0);
            vec3 binormal = vec3(0.0, 0.0, 1.0);

            if (ampScale > 0.002) {
                addGerstnerWave(a_Pos.xz, rotate2D(baseWind,  0.00), 38.0, 0.62 * ampScale, 0.36, 1.35, disp, tangent, binormal);
                addGerstnerWave(a_Pos.xz, rotate2D(baseWind,  0.49), 23.0, 0.36 * ampScale, 0.32, 1.65, disp, tangent, binormal);
                addGerstnerWave(a_Pos.xz, rotate2D(baseWind, -0.61), 12.5, 0.19 * ampScale, 0.28, 2.05, disp, tangent, binormal);
                addGerstnerWave(a_Pos.xz, rotate2D(baseWind,  1.08),  6.8, 0.09 * ampScale, 0.24, 2.55, disp, tangent, binormal);
            }

            // 2. Directional Shore-Breaking Wave Train rolling straight INTO the beach!
            vec2 shoreDir = a_OceanWaveMeta.xy;
            float hasShoreDir = step(0.1, length(shoreDir));
            if (shoreProx > 0.01 && hasShoreDir > 0.5) {
                vec2 sDir = normalize(shoreDir);
                float surfBand = smoothstep(0.25, 1.8, a_Depth) * (1.0 - smoothstep(4.2, 12.0, a_Depth));
                float sAmp = (0.14 + 0.18 * clamp(windScale, 0.4, 1.4)) * surfBand * oceanExp;
                float sk = kTwoPi / 9.2;
                float sf = dot(sDir, a_Pos.xz) * sk - u_TimeSec * 2.25;
                shorePhase = sf;
                if (sAmp > 0.002) {
                    addGerstnerWave(a_Pos.xz, sDir, 9.2, sAmp, 0.40, 2.25, disp, tangent, binormal);
                }
                // Crest breaking foam peaks on shallow approaching surf waves
                float breakCrest = smoothstep(0.38, 0.92, sin(sf)) * surfBand;
                crestFoam = max(crestFoam, breakCrest * 0.92);
            } else if (shoreProx > 0.01) {
                shorePhase = dot(baseWind, a_Pos.xz) * (kTwoPi / 9.2) - u_TimeSec * 2.25;
            }

            pos += disp;
            nrm = normalize(cross(binormal, tangent));
            // Open-ocean whitecaps on tall wind-driven wave crests!
            float whitecap = smoothstep(0.58, 1.45, disp.y) * smoothstep(0.55, 1.25, windScale) * shoalDamp;
            crestFoam = max(crestFoam, whitecap * 0.85);
        } else {
            // Calm inland rivers, lakes & swamps keep gentle subtle current ripples
            float speed = length(a_FlowVel);
            float waveAmp = 0.035 + min(speed, 4.0) * 0.008;
            pos.y += sin(pos.x * 1.4 - a_FlowVel.x * u_TimeSec * 1.8 + pos.z * 1.1 - a_FlowVel.y * u_TimeSec * 1.8) * waveAmp;
        }
    }

    v_WorldPos = pos;
    v_Normal = nrm;
    v_FlowVel = a_FlowVel;
    v_Depth = a_Depth;
    v_Foam = a_Foam;
    v_WaterTint = a_WaterTint;
    v_CrestFoam = crestFoam;
    v_ShoreProx = shoreProx;
    v_ShorePhase = shorePhase;
    gl_Position = u_ViewProj * vec4(pos, 1.0);
}
