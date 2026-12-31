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
uniform vec4 u_PlayerWaterRing; // xyz = player world pos, w = collar intensity [0..1]
uniform int u_WaterRippleCount;
uniform vec4 u_WaterRipples[12]; // xy = worldXZ, z = spawnTimeSec, w = strength

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_FlowVel;
out float v_Depth;
out float v_Foam;
out vec3 v_WaterTint;
out float v_CrestFoam;
out float v_ShoreProx;
out float v_ShorePhase;
out float v_WaveHeight;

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
    // Wrap spatial projection to [0, wavelength) -> exact float precision even at X/Z = 100,000m!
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
    float shoreProx = a_OceanWaveMeta.w;
    float crestFoam = 0.0;
    float shorePhase = 0.0;
    float waveHeight = 0.0;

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
            // 1. Open Ocean & Coast: 4 fixed-compass 3D Gerstner swells whose heights respond to wind!
            float shoalDamp = smoothstep(0.35, 16.0, a_Depth);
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

            // 2. Directional Shore-Breaking 3D Wave Train rolling into the beach (static terrain-baked direction!)
            vec2 shoreDir = a_OceanWaveMeta.xy;
            float hasShoreDir = step(0.1, length(shoreDir));
            if (shoreProx > 0.01 && hasShoreDir > 0.5) {
                vec2 sDir = normalize(shoreDir);
                float surfBand = smoothstep(0.25, 1.8, a_Depth) * (1.0 - smoothstep(4.2, 12.0, a_Depth));
                float sAmp = (0.12 + 0.16 * clamp(windScale, 0.4, 1.4)) * surfBand * oceanExp;
                float projS = dot(sDir, a_Pos.xz);
                float sf = (projS - 9.2 * floor(projS / 9.2)) * (kTwoPi / 9.2) - mod(u_TimeSec * 2.05, kTwoPi);
                shorePhase = sf;
                addGerstnerWave(a_Pos.xz, sDir, 9.2, sAmp, 0.38, 2.05, disp, tangent, binormal);
                float breakCrest = smoothstep(0.38, 0.92, sin(sf)) * surfBand;
                crestFoam = max(crestFoam, breakCrest * 0.88);
            } else if (shoreProx > 0.01) {
                float projB = dot(vec2(0.85, 0.52), a_Pos.xz);
                shorePhase = (projB - 9.2 * floor(projB / 9.2)) * (kTwoPi / 9.2) - mod(u_TimeSec * 2.05, kTwoPi);
            }

            float whitecap = smoothstep(0.55, 1.35, disp.y) * smoothstep(0.60, 1.35, windScale) * shoalDamp;
            crestFoam = max(crestFoam, whitecap * 0.82);
        } else {
            // Inland Rivers, Lakes & Swamps: True 3D wind-driven Gerstner swells & chop!
            // Smoothly flattens to 0 right at shallow shorelines so water hugs banks seamlessly.
            float shoal = smoothstep(0.08, 1.85, a_Depth);
            float flowBoost = 1.0 + min(length(a_FlowVel), 3.0) * 0.12;
            float ampScale = shoal * (0.42 + 0.58 * clamp(windSpeed / 12.0, 0.0, 1.35)) * flowBoost;

            // 4 fixed-compass 3D wave trains -> shifting wind smoothly grows windward crests with calm steady wave speed!
            const vec2 w0 = vec2( 0.2588,  0.9659); // ~N->S
            const vec2 w1 = vec2( 0.8660,  0.5000); // ~WNW->ESE
            const vec2 w2 = vec2(-0.7071,  0.7071); // ~NE->SW
            const vec2 w3 = vec2( 0.9659, -0.2588); // ~W->E
            addGerstnerWave(a_Pos.xz, w0, 13.0, 0.095 * ampScale * windDirWeight(w0, windDir), 0.34, 1.25, disp, tangent, binormal);
            addGerstnerWave(a_Pos.xz, w1,  8.4, 0.068 * ampScale * windDirWeight(w1, windDir), 0.32, 1.55, disp, tangent, binormal);
            addGerstnerWave(a_Pos.xz, w2,  5.5, 0.044 * ampScale * windDirWeight(w2, windDir), 0.30, 1.90, disp, tangent, binormal);
            addGerstnerWave(a_Pos.xz, w3,  3.8, 0.028 * ampScale * windDirWeight(w3, windDir), 0.28, 2.25, disp, tangent, binormal);

            // Gentle sunlit crest foam when strong winds build steep 3D lake chop!
            float chopCrest = smoothstep(0.11, 0.22, disp.y) * smoothstep(7.5, 14.5, windSpeed) * shoal;
            crestFoam = max(crestFoam, chopCrest * 0.48);
        }

        // Physical 3D water surface bob from player body collar & expanding ripple wake rings
        if (u_PlayerWaterRing.w > 0.01) {
            vec2 toP = a_Pos.xz - u_PlayerWaterRing.xz;
            float pDist = length(toP);
            if (pDist < 2.8) {
                float collarEnv = smoothstep(0.12, 0.36, pDist) * exp(-pDist * 1.45) * u_PlayerWaterRing.w;
                float ph = pDist * 9.0 - mod(u_TimeSec * 4.8, kTwoPi);
                disp.y += sin(ph) * 0.026 * collarEnv;
            }
        }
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

        pos += disp;
        waveHeight = disp.y;
        // Blend exact analytic 3D Gerstner normal with any sloped riverbed base normal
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
    gl_Position = u_ViewProj * vec4(pos, 1.0);
}
