#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_FlowVel;
layout(location = 3) in float a_Depth;
layout(location = 4) in float a_Foam;
layout(location = 5) in vec3 a_WaterTint;
layout(location = 6) in vec4 a_OceanWaveMeta; // xy=smoothShoreDirXZ, z=oceanExposure, w=signedMacroDepth (>0 sea, <0 beach)


layout(location = 0) out vec3 v_WorldPos;
layout(location = 1) out vec3 v_Normal;
layout(location = 2) out vec2 v_FlowVel;
layout(location = 3) out float v_Depth;
layout(location = 4) out float v_Foam;
layout(location = 5) out vec3 v_WaterTint;
layout(location = 6) out float v_CrestFoam;
layout(location = 7) out float v_ShoreProx;
layout(location = 8) out float v_ShorePhase;
layout(location = 9) out float v_WaveHeight;
layout(location = 10) out float v_SwashDepth;
layout(location = 11) out float v_CrestGlow;
layout(location = 12) out vec2 v_ShoreDir;

const float kTwoPi = 6.28318530718;

// Precision-safe 3D Gerstner wave using FIXED world direction `dir` (so shifting wind direction
// modulates wave HEIGHT smoothly without ever whipping phase across far coordinates!).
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
    if (amp <= 0.0002) {
        return;
    }
    float k = kTwoPi / wavelength;
    float proj = dot(dir, worldXZ);
    float wrappedProj = proj - wavelength * floor(proj / wavelength);
    float f = wrappedProj * k - mod(u_TimeSec * speed, kTwoPi);
    float s = sin(f);
    float c = cos(f);
    float q = clamp(steepness, 0.0, 0.44);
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

float windDirWeight(vec2 waveDir, vec2 windDir) {
    float align = clamp(dot(waveDir, windDir) * 0.5 + 0.5, 0.0, 1.0);
    return 0.28 + 0.72 * align * align;
}

void main() {
    vec3 pos = a_Pos;
    vec3 nrm = normalize(a_Normal);
    float oceanExp = a_OceanWaveMeta.z;
    float dMacro = a_OceanWaveMeta.w; // Continuous signed macro depth (>0 offshore sea, 0 shoreline, <0 beach sand)
    float shoreProx = (oceanExp > 0.01) ? ((1.0 - smoothstep(0.6, 14.0, dMacro)) * oceanExp) : 0.0;
    vec2 shoreDir = (length(a_OceanWaveMeta.xy) > 0.05) ? normalize(a_OceanWaveMeta.xy) : vec2(0.0, 1.0);
    float crestFoam = 0.0;
    float crestGlow = 0.0;
    float shorePhase = 0.0;
    float waveHeight = 0.0;
    float swashDepth = 1.0;

    if (abs(a_Normal.y) > 0.5) {
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4)
            ? normalize(u_WindDirAndSpeed.xy)
            : vec2(0.85, 0.52);
        float windSpeed = max(u_WindDirAndSpeed.z, 0.0);
        float windScale = clamp(windSpeed / 10.0, 0.30, 1.75);

        vec3 disp = vec3(0.0);
        vec3 tangent = vec3(1.0, 0.0, 0.0);
        vec3 binormal = vec3(0.0, 0.0, 1.0);

        if (oceanExp > 0.01) {
            // C1 continuous shoaling dispersion coordinate (compresses wavelength naturally in shallow water
            // and wraps smoothly around curved bays, coves & islands with ZERO coordinate-precision zigzags!)
            float sCoord = (dMacro >= 0.0)
                ? (2.6 * sqrt(dMacro + 0.18) - 2.6 * sqrt(0.18))
                : (dMacro * 3.05);

            // Precision-safe organic along-shore peel modulation + wave-set beat (bigger sets & calmer lulls!)
            vec2 wMod = mod(a_Pos.xz, 256.0);
            float peelWarp = sin(wMod.x * 0.052 + wMod.y * 0.041) * 0.48
                           + sin(wMod.x * 0.105 - wMod.y * 0.088) * 0.24;
            float setBeat = 0.76 + 0.30 * sin(mod(u_TimeSec * 0.34, kTwoPi) - sCoord * 0.20 + peelWarp * 0.35);
            float surfStrength = oceanExp * setBeat * clamp(0.68 + windScale * 0.52, 0.55, 1.50);

            // Increasing time shifts constant-phase wave crests strictly INWARD toward shore (decreasing sCoord)!
            float surfPhase = sCoord * 3.55 + peelWarp + mod(u_TimeSec * 1.42, kTwoPi);
            shorePhase = surfPhase;

            if (a_Depth < -0.001) {
                // Dry coastal beach swash run-up skirt: razor-thin foaming film surging onto the wet sand edge
                // and receding cleanly back down (never pooling thick over dry beach or grass!)
                float swashPhase = sCoord * 0.95 + peelWarp + mod(u_TimeSec * 1.42, kTwoPi) - 0.55;
                float swashPulse = pow(0.5 + 0.5 * sin(swashPhase), 2.15);
                float maxRunup = (0.16 + 0.24 * clamp(surfStrength, 0.55, 1.25)) * swashPulse;
                float elevAboveSea = -a_Depth;
                swashDepth = maxRunup - elevAboveSea;
                disp.y = clamp(swashDepth * 0.06, 0.0, 0.025);
                crestFoam = smoothstep(-0.01, 0.08, swashDepth) * (1.0 - smoothstep(0.08, 0.20, swashDepth));
            } else {
                // 1. Open Ocean & Outer Coast: 4 fixed-compass 3D Gerstner swells damped gently into the surf zone
                float shoalDamp = smoothstep(0.75, 16.0, a_Depth);
                float ampScale = oceanExp * windScale * shoalDamp;

                if (ampScale > 0.002) {
                    const vec2 d0 = vec2( 0.9239,  0.3827);
                    const vec2 d1 = vec2(-0.3827,  0.9239);
                    const vec2 d2 = vec2(-0.8315, -0.5556);
                    const vec2 d3 = vec2( 0.5556, -0.8315);
                    addGerstnerWave(a_Pos.xz, d0, 38.0, 0.58 * ampScale * windDirWeight(d0, windDir), 0.36, 1.20, disp, tangent, binormal);
                    addGerstnerWave(a_Pos.xz, d1, 23.0, 0.34 * ampScale * windDirWeight(d1, windDir), 0.32, 1.48, disp, tangent, binormal);
                    addGerstnerWave(a_Pos.xz, d2, 12.5, 0.18 * ampScale * windDirWeight(d2, windDir), 0.28, 1.82, disp, tangent, binormal);
                    addGerstnerWave(a_Pos.xz, d3,  6.8, 0.09 * ampScale * windDirWeight(d3, windDir), 0.24, 2.25, disp, tangent, binormal);
                }

                // 2. True Shoaling & Curling Shore-Breaking 3D Wave Train rolling straight onto the beach!
                float surfZoneEnv = (1.0 - smoothstep(5.5, 15.0, dMacro)) * smoothstep(-0.25, 0.22, dMacro);
                if (surfZoneEnv > 0.005) {
                    float s1 = sin(surfPhase);
                    float c1 = cos(surfPhase);
                    float s2 = sin(2.0 * surfPhase - 0.62);
                    float c2 = cos(2.0 * surfPhase - 0.62);
                    // Sharp-crested, steep-fronted curling breaking wave profile
                    float asym = s1 + 0.42 * s2;
                    float asymDeriv = c1 + 0.84 * c2;

                    float breakerBand = smoothstep(0.28, 1.25, dMacro) * (1.0 - smoothstep(2.8, 9.2, dMacro));
                    float shoreSurge = 1.0 - smoothstep(0.0, 1.35, dMacro);
                    float surfAmp = (0.24 + 0.46 * breakerBand) * surfZoneEnv * surfStrength;

                    // Damp horizontal curl & vertical lift cleanly to ZERO right at the dry shoreline (a_Depth -> 0)
                    // so breaking rollers NEVER shove water sideways or upward OVER dry sand slabs or grass!
                    float shoreHorizMask = smoothstep(0.45, 2.20, a_Depth);
                    float shoreVertMask  = smoothstep(0.12, 1.05, a_Depth);

                    // Horizontal shoreward crest curl + vertical shoaling rise
                    float horizPush = (0.62 * c1 + 0.36 * (0.5 + 0.5 * s1) * breakerBand) * surfAmp * shoreHorizMask;
                    disp.x += shoreDir.x * horizPush;
                    disp.z += shoreDir.y * horizPush;
                    float surfY = (asym * 0.78 + 0.26 * breakerBand + 0.16 * shoreSurge * (0.5 + 0.5 * s1)) * surfAmp * shoreVertMask;
                    disp.y += surfY;

                    // Analytic curling wave-face normal tilt so sunlit specular & sky reflections roll down the wave wall!
                    float slopeTilt = clamp(-asymDeriv * surfAmp * 1.85, -0.92, 0.92);
                    tangent.y += shoreDir.x * slopeTilt;
                    binormal.y += shoreDir.y * slopeTilt;

                    // Tight crisp breaking whitewater lip right at the sharp curling crest (never a flat milky band!)
                    float breakCrest = smoothstep(0.66, 1.24, asym) * smoothstep(0.08, 0.68, dMacro) * (1.0 - smoothstep(2.8, 6.8, dMacro));
                    float boreRoll = smoothstep(0.54, 1.08, asym) * shoreSurge;
                    crestFoam = max(crestFoam, max(breakCrest, boreRoll * 0.92) * clamp(0.75 + 0.30 * surfStrength, 0.55, 1.0));
                    crestGlow = smoothstep(0.24, 1.12, asym) * breakerBand * clamp(surfStrength, 0.45, 1.35);
                }

                float whitecap = smoothstep(0.62, 1.42, disp.y) * smoothstep(0.60, 1.35, windScale) * shoalDamp;
                crestFoam = max(crestFoam, whitecap * 0.80);

                // Prevent shallow wave troughs from ever dipping below submerged sand slab steps!
                disp.y = max(disp.y, -max(a_Depth - 0.34, 0.0));
            }
        } else {
            // Inland Rivers, Lakes & Swamps: silky, aperiodic low-amplitude 3D swells (zero checkerboard grid!)
            // Gently damp vertical wave bob on steep sloped water cascades so ramps stay silky & watertight!
            float shoal = smoothstep(0.08, 1.85, a_Depth);
            float slopeDamp = smoothstep(0.55, 0.96, abs(a_Normal.y));
            float flowSpd = length(a_FlowVel);
            float calmRiverDamp = mix(1.0, 0.48, smoothstep(0.25, 1.6, flowSpd));
            float ampScale = shoal * slopeDamp * calmRiverDamp * (0.36 + 0.52 * clamp(windSpeed / 12.0, 0.0, 1.30));

            const vec2 w0 = vec2( 0.2588,  0.9659);
            const vec2 w1 = vec2( 0.8660,  0.5000);
            const vec2 w2 = vec2(-0.7071,  0.7071);
            const vec2 w3 = vec2( 0.9659, -0.2588);
            addGerstnerWave(a_Pos.xz, w0, 11.3, 0.036 * ampScale * windDirWeight(w0, windDir), 0.24, 1.15, disp, tangent, binormal);
            addGerstnerWave(a_Pos.xz, w1,  6.7, 0.024 * ampScale * windDirWeight(w1, windDir), 0.22, 1.48, disp, tangent, binormal);
            addGerstnerWave(a_Pos.xz, w2,  4.1, 0.015 * ampScale * windDirWeight(w2, windDir), 0.20, 1.84, disp, tangent, binormal);
            addGerstnerWave(a_Pos.xz, w3,  2.7, 0.009 * ampScale * windDirWeight(w3, windDir), 0.18, 2.22, disp, tangent, binormal);

            // Only wide wind-whipped lakes in strong gales get faint whitecaps (never checkerboard dots on rivers!)
            float lakeWindMask = (1.0 - smoothstep(0.20, 0.95, flowSpd)) * smoothstep(11.5, 17.5, windSpeed);
            float chopCrest = smoothstep(0.055, 0.105, disp.y) * lakeWindMask * shoal;
            crestFoam = max(crestFoam, chopCrest * 0.32);
        }

        // Physical 3D water surface bob from player body collar & expanding ripple wake rings
        if (a_Depth >= 0.0 && u_PlayerWaterRing.w > 0.01) {
            vec2 toP = a_Pos.xz - u_PlayerWaterRing.xz;
            float pDist = length(toP);
            if (pDist < 2.8) {
                float collarEnv = smoothstep(0.12, 0.36, pDist) * exp(-pDist * 1.45) * u_PlayerWaterRing.w;
                float ph = pDist * 9.0 - mod(u_TimeSec * 4.8, kTwoPi);
                disp.y += sin(ph) * 0.026 * collarEnv;
            }
        }
        if (a_Depth >= 0.0) {
            int ripCnt = min(u_WaterRippleCount, 12);
            for (int i = 0; i < ripCnt; ++i) {
                vec4 rp = u_WaterRipples[i];
                float age = u_TimeSec - rp.z;
                if (age > 0.0 && age < 3.8 && rp.w > 0.01) {
                    float rDist = length(a_Pos.xz - rp.xy);
                    float dr = rDist - (0.22 + age * 1.65);
                    if (abs(dr) < 1.35) {
                        float fade = (1.0 - smoothstep(0.25, 3.8, age)) * exp(-rDist * 0.24) * rp.w;
                        float gauss = exp(-dr * dr * 3.8);
                        disp.y += sin(dr * 8.5) * 0.040 * gauss * fade;
                    }
                }
            }
        }

        pos += disp;
        waveHeight = disp.y;
        vec3 waveN = normalize(cross(binormal, tangent));
        nrm = normalize(vec3(waveN.x + nrm.x, waveN.y, waveN.z + nrm.z));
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
    v_WaveHeight = waveHeight;
    v_SwashDepth = swashDepth;
    v_CrestGlow = crestGlow;
    v_ShoreDir = shoreDir;
    gl_Position = u_ViewProj * vec4(pos, 1.0);
}
