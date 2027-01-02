#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Extra;
layout(location = 2) in vec3 a_Normal;

layout(location = 3) in vec4 a_I0;
layout(location = 4) in vec4 a_I1;
layout(location = 5) in vec4 a_I2;
layout(location = 6) in vec4 a_I3;

uniform mat4 u_LightViewProj;
uniform float u_TimeSec;
uniform int u_IsFoliage;
uniform vec3 u_WindDirAndSpeed;
uniform vec4 u_SeasonParams; // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost

out vec2 v_Uv;
out float v_Layer;
out float v_AlphaCut;

const float kTwoPi = 6.28318530718;

float windWavePhase(vec2 worldXZ, vec2 fixedDir, float wavelength, float freqRad, float phaseOff) {
    float proj = dot(worldXZ, fixedDir);
    float wrapped = proj - wavelength * floor(proj / wavelength);
    return wrapped * (kTwoPi / wavelength) - mod(u_TimeSec * freqRad, kTwoPi) + phaseOff;
}

void main() {
    vec3 worldPos;
    if (u_IsFoliage == 0) {
        vec3 rawStart = a_I0.xyz;
        vec3 end = a_I1.xyz;
        vec3 axis = end - rawStart;
        float rawLen = length(axis);
        vec3 up = (rawLen > 1e-4) ? (axis / rawLen) : vec3(0.0, 1.0, 0.0);

        float jointSink = a_I0.w * 0.45;
        vec3 start = rawStart - up * jointSink;
        float len = rawLen + jointSink;

        vec3 helper = (abs(up.y) > 0.92) ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
        vec3 right = normalize(cross(up, helper));
        vec3 forward = normalize(cross(right, up));

        float tAxis = clamp(a_Pos.y, 0.0, 1.0);
        float radial = mix(a_I0.w, a_I1.w, tAxis);
        vec3 local = right * (a_Pos.x * radial) +
                     up * (a_Pos.y * len) +
                     forward * (a_Pos.z * radial);

        float phase = a_I2.w * kTwoPi;
        float thinness = clamp(1.0 - a_I0.w * 2.6, 0.0, 1.0);
        float tipWeight = max(a_Pos.y, 0.0) * thinness;
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        vec2 windPerp = vec2(-windDir.y, windDir.x);
        float windSpd = max(u_WindDirAndSpeed.z, 0.0);
        float windScale = clamp(windSpd / 8.5, 0.08, 2.2);
        float strongT = smoothstep(4.5, 14.5, windSpd);

        const vec2 kG0 = vec2( 0.8660,  0.5000);
        const vec2 kG1 = vec2(-0.5000,  0.8660);
        float gustA = 0.56 + 0.44 * sin(windWavePhase(rawStart.xz, kG0, 96.0, 0.68, 0.0));
        float gustB = 0.72 + 0.28 * sin(windWavePhase(rawStart.xz, kG1, 62.0, 1.04, 1.3));
        float gustEnv = mix(0.68, gustA * gustB * 1.32, strongT);

        float swayP0 = windWavePhase(rawStart.xz, kG0, 36.0, 1.28, phase * 0.50);
        float swayP1 = windWavePhase(rawStart.xz, kG1, 27.0, 0.86, phase * 0.85 + 0.9);
        float mainWave = sin(swayP0) * 0.72 + sin(swayP1) * 0.28;
        float crossWave = cos(swayP1 * 0.92 + 0.6);

        float bLean = (0.022 + 0.145 * strongT * gustEnv) * windScale * tipWeight;
        float bAmp  = (0.030 + 0.078 * strongT * gustEnv) * windScale * tipWeight;
        vec2 bSway = windDir * (bLean + bAmp * mainWave) + windPerp * (bAmp * 0.30 * crossWave);
        local.x += bSway.x;
        local.z += bSway.y;

        worldPos = start + local;
        v_Uv = vec2(0.0);
        v_Layer = 0.0;
    } else {
        vec3 center = a_I0.xyz;
        float radius = max(a_I0.w, 1e-4);
        vec3 crown = a_I1.xyz;
        float rotation = a_I1.w;
        float variant = a_I3.z;
        int species = int(floor(a_I3.w + 0.5));
        bool isDeciduous = (species == 0 || species == 2 || species == 3 || species == 4 || species == 6);
        float leafKeep = 1.0;
        if (isDeciduous && u_SeasonParams.z > 0.005) {
            float hTree = fract(sin(dot(floor(crown.xz * 0.5), vec2(127.1, 311.7))) * 43758.5453);
            float clusterRand = fract(a_I3.x * 3.73 + hTree * 0.41 + variant * 0.13);
            leafKeep = 1.0 - smoothstep(clusterRand * 0.80, clusterRand * 0.80 + 0.15, u_SeasonParams.z);
        }

        vec3 aspect = (a_I3.y > 0.5) ? vec3(2.05, 1.65, 2.05) : vec3(1.92, 1.72, 1.92);
        vec3 local = a_Pos * (radius * aspect * leafKeep);

        float tilt = (mod(variant, 3.0) - 1.0) * 0.14;
        float ct = cos(tilt);
        float st = sin(tilt);
        local = vec3(local.x, ct * local.y - st * local.z, st * local.y + ct * local.z);

        float c = cos(rotation);
        float s = sin(rotation);
        local = vec3(c * local.x + s * local.z, local.y, -s * local.x + c * local.z);

        float phase = a_I3.x * kTwoPi;
        float heightWeight = clamp((center.y - crown.y) * 0.18 + 1.0, 0.50, 1.55);
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        vec2 windPerp = vec2(-windDir.y, windDir.x);
        float windSpd = max(u_WindDirAndSpeed.z, 0.0);
        float windScale = clamp(windSpd / 8.5, 0.08, 2.2);
        float strongT = smoothstep(4.5, 14.5, windSpd);

        const vec2 kG0 = vec2( 0.8660,  0.5000);
        const vec2 kG1 = vec2(-0.5000,  0.8660);
        float gustA = 0.56 + 0.44 * sin(windWavePhase(crown.xz, kG0, 96.0, 0.68, 0.0));
        float gustB = 0.72 + 0.28 * sin(windWavePhase(crown.xz, kG1, 62.0, 1.04, 1.3));
        float gustEnv = mix(0.68, gustA * gustB * 1.32, strongT);

        float swayP0 = windWavePhase(crown.xz, kG0, 36.0, 1.28, phase * 0.45);
        float swayP1 = windWavePhase(crown.xz, kG1, 27.0, 0.86, phase * 0.80 + 0.9);
        float mainWave = sin(swayP0) * 0.72 + sin(swayP1) * 0.28;
        float crossWave = cos(swayP1 * 0.92 + 0.6);

        float steadyLean = (0.036 + 0.22 * strongT * gustEnv) * windScale * heightWeight;
        float swayAmp    = (0.048 + 0.115 * strongT * gustEnv) * windScale * heightWeight;
        vec2 fSway = windDir * (steadyLean + swayAmp * mainWave) + windPerp * (swayAmp * 0.30 * crossWave);

        float leafTip = clamp(length(a_Pos.xyz), 0.25, 1.15);
        float fPhase = windWavePhase(center.xz, kG0, 14.0, 2.55, phase * 1.7 + dot(a_Pos.xyz, vec3(1.4, 1.1, 1.3)));
        float flutterMag = (0.012 + 0.038 * strongT * gustEnv) * windScale * leafTip;
        vec2 flutterXZ = windDir * (sin(fPhase) * flutterMag) + windPerp * (cos(fPhase * 1.17 + 0.8) * flutterMag * 0.50);
        float flutterY = sin(fPhase * 0.85 + 0.7) * flutterMag * 0.40 - steadyLean * 0.12 * strongT;
        vec3 sway = vec3(fSway.x + flutterXZ.x, flutterY, fSway.y + flutterXZ.y);

        worldPos = center + local + sway;
        vec2 uv = a_Extra.xy;
        if (mod(variant, 2.0) >= 0.9) {
            uv.x = 1.0 - uv.x;
        }
        v_Uv = uv;
        v_Layer = a_I3.y;
    }

    v_AlphaCut = (u_IsFoliage == 1) ? 1.0 : 0.0;
    gl_Position = u_LightViewProj * vec4(worldPos, 1.0);
}
