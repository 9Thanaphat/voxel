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

        float phase = a_I2.w * 6.28318530718;
        float thinness = clamp(1.0 - a_I0.w * 2.6, 0.0, 1.0);
        float tipWeight = max(a_Pos.y, 0.0) * thinness;
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        vec2 windPerp = vec2(-windDir.y, windDir.x);
        float windSpd = max(u_WindDirAndSpeed.z, 0.0);
        float windScale = clamp(windSpd / 7.5, 0.06, 2.8);
        float strongT = smoothstep(4.5, 14.0, windSpd);
        float gustWave = 0.52 + 0.48 * sin(dot(rawStart.xz, windDir) * 0.048 - u_TimeSec * (1.05 + windSpd * 0.095));
        float gustPulse = 0.72 + 0.28 * sin(dot(rawStart.xz, windDir) * 0.11 - u_TimeSec * (1.95 + windSpd * 0.13) + 1.3);
        float gustEnv = mix(0.65, gustWave * gustPulse * 1.45, strongT);
        float travelPhase = dot(rawStart.xz, windDir) * 0.14 - u_TimeSec * (1.45 + windSpd * 0.13) + phase * 0.55;
        float bLean = (0.025 + 0.20 * strongT * gustEnv) * windScale * tipWeight;
        float bAmp = (0.042 + 0.11 * strongT * gustEnv) * windScale * tipWeight;
        vec2 bSway = windDir * (bLean + bAmp * sin(travelPhase)) + windPerp * (bAmp * 0.32 * cos(travelPhase * 0.81 + phase * 0.9));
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

        float phase = a_I3.x * 6.28318530718;
        float heightWeight = clamp((center.y - crown.y) * 0.18 + 1.0, 0.50, 1.55);
        vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
        vec2 windPerp = vec2(-windDir.y, windDir.x);
        float windSpd = max(u_WindDirAndSpeed.z, 0.0);
        float windScale = clamp(windSpd / 7.5, 0.06, 2.8);
        float strongT = smoothstep(4.5, 14.0, windSpd);
        float gustWave = 0.52 + 0.48 * sin(dot(crown.xz, windDir) * 0.048 - u_TimeSec * (1.05 + windSpd * 0.095));
        float gustPulse = 0.72 + 0.28 * sin(dot(crown.xz, windDir) * 0.11 - u_TimeSec * (1.95 + windSpd * 0.13) + 1.3);
        float gustEnv = mix(0.65, gustWave * gustPulse * 1.45, strongT);
        float steadyLean = (0.045 + 0.34 * strongT * gustEnv) * windScale * heightWeight;
        float travelPhase = dot(center.xz, windDir) * 0.16 - u_TimeSec * (1.55 + windSpd * 0.14) + phase * 0.65;
        float swayAmp = (0.065 + 0.18 * strongT * gustEnv) * windScale * heightWeight;
        vec2 fSway = windDir * (steadyLean + swayAmp * sin(travelPhase)) +
                     windPerp * (swayAmp * 0.32 * cos(travelPhase * 0.79 + phase * 0.9));
        float leafTip = clamp(length(a_Pos.xyz), 0.25, 1.25);
        float flutterFreq = 3.2 + windSpd * 0.42;
        float fPhase = u_TimeSec * flutterFreq + phase * 2.3 + dot(center.xz, windDir) * 0.45 + dot(a_Pos.xyz, vec3(2.9, 2.1, 2.6));
        float flutterMag = (0.022 + 0.115 * strongT * gustEnv) * windScale * leafTip;
        vec2 flutterXZ = windDir * (sin(fPhase) * flutterMag) + windPerp * (cos(fPhase * 1.27) * flutterMag * 0.55);
        float flutterY = sin(fPhase * 0.91 + 0.7) * flutterMag * 0.48 - steadyLean * 0.15 * strongT;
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
