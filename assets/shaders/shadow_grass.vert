#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec2 a_Uv;

layout(location = 2) in vec4 a_PosScale;
layout(location = 3) in vec4 a_HeightYawVar;
layout(location = 4) in vec4 a_TintShade;
layout(location = 5) in vec4 a_WaterFlow;

uniform mat4 u_LightViewProj;
uniform float u_TimeSec;
uniform vec3 u_CameraPos;
uniform float u_GrassFadeStart;
uniform float u_GrassFadeEnd;
uniform vec4 u_PlayerBendPos;

out vec2 v_Uv;
out float v_Layer;

void main() {
    vec3 basePos = a_PosScale.xyz;
    float widthScale = a_PosScale.w;
    float height = a_HeightYawVar.x;
    float yaw = a_HeightYawVar.y;
    float layer = a_HeightYawVar.z;
    float phase = a_HeightYawVar.w * 6.2831853;

    float camDist = length(basePos - u_CameraPos);
    float distScale = 1.0 - smoothstep(u_GrassFadeStart, u_GrassFadeEnd, camDist);

    float c = cos(yaw);
    float s = sin(yaw);
    vec3 local = vec3(
        (c * a_Pos.x + s * a_Pos.z) * widthScale * distScale,
        a_Pos.y * height * distScale,
        (-s * a_Pos.x + c * a_Pos.z) * widthScale * distScale);

    float tipW = a_Pos.y * a_Pos.y;
    float wavePhase = u_TimeSec * 1.85 + basePos.x * 0.22 + basePos.z * 0.17 + phase;
    float gust = 0.65 + 0.35 * sin(u_TimeSec * 0.65 + basePos.x * 0.05 - basePos.z * 0.04);
    float swayAmp = (0.08 + 0.08 * height) * gust * tipW * distScale;
    vec2 airBendXZ = vec2(sin(wavePhase) * swayAmp, cos(wavePhase * 0.83) * swayAmp * 0.72);
    vec2 bendXZ = airBendXZ;
    float waterW = a_WaterFlow.z;
    if (waterW >= 2.85) {
        vec2 rawFlow = a_WaterFlow.xy;
        float flowSpd = length(rawFlow);
        vec2 driftDir = vec2(0.85, 0.52);
        float flowBlend = smoothstep(0.02, 0.14, flowSpd);
        vec2 flowDir = normalize(mix(driftDir, (flowSpd > 1e-4) ? (rawFlow / flowSpd) : driftDir, flowBlend));
        vec2 flowPerp = vec2(-flowDir.y, flowDir.x);
        float effSpd = mix(0.45, flowSpd, flowBlend);
        float worldY = basePos.y + a_Pos.y * height;
        float kPhase = dot(basePos.xz, flowDir) * 0.18 + worldY * 0.65 - u_TimeSec * (1.35 + min(effSpd, 1.8) * 0.70) + 0.25 * sin(phase);
        float steadyLean = (0.30 + 0.28 * (1.0 - exp(-effSpd * 1.1))) * distScale;
        bendXZ = flowDir * (steadyLean + sin(kPhase) * 0.22 * distScale) + flowPerp * (cos(kPhase * 0.72 + 1.1) * 0.07 * distScale);
    } else if (waterW >= 1.90) {
        bendXZ = vec2(0.0);
    } else if (waterW > 0.01) {
        vec2 rawFlow = a_WaterFlow.xy;
        float flowSpd = length(rawFlow);
        vec2 driftDir = vec2(0.85, 0.52);
        float flowBlend = smoothstep(0.02, 0.14, flowSpd);
        vec2 flowDir = normalize(mix(driftDir, (flowSpd > 1e-4) ? (rawFlow / flowSpd) : driftDir, flowBlend));
        vec2 flowPerp = vec2(-flowDir.y, flowDir.x);
        float effSpd = mix(0.45, flowSpd, flowBlend);
        float flowNorm = clamp(effSpd / 1.15, 0.28, 2.35);
        float stalkCurve = a_Pos.y * (0.38 + 0.62 * a_Pos.y);
        float downstreamLean = (0.26 + 0.44 * height) * (1.0 - exp(-effSpd * 1.25)) * stalkCurve * distScale;
        float waveRate = 1.55 + effSpd * 1.75;
        float cPhase = dot(basePos.xz, flowDir) * 0.34 - u_TimeSec * waveRate + 0.22 * sin(phase);
        float frondWave = sin(cPhase - a_Pos.y * 2.2);
        float eddyWave = cos(cPhase * 0.78 + a_Pos.y * 1.6 + 1.1);
        float oscAmp = (0.075 + 0.115 * height) * flowNorm * stalkCurve * distScale;
        vec2 waterBendXZ = flowDir * (downstreamLean + frondWave * oscAmp * 0.85)
                         + flowPerp * (eddyWave * oscAmp * 0.22);
        bendXZ = mix(airBendXZ, waterBendXZ, clamp(waterW, 0.0, 1.0));
    }
    local.x += bendXZ.x;
    local.z += bendXZ.y;
    local.y -= min(length(bendXZ) * 0.22, height * 0.35 * distScale);

    float bendRad = u_PlayerBendPos.w;
    if (bendRad > 0.01) {
        vec2 awayXZ = basePos.xz - u_PlayerBendPos.xz;
        float distXZ = length(awayXZ);
        float dy = basePos.y - (u_PlayerBendPos.y - 0.85);
        float vertMask = smoothstep(-1.4, -0.3, dy) * (1.0 - smoothstep(1.2, 2.2, dy));
        float pushFactor = (1.0 - smoothstep(0.16, bendRad, distXZ)) * vertMask * distScale;
        if (pushFactor > 0.001) {
            vec2 pushDir = (distXZ > 1e-4) ? (awayXZ / distXZ) : vec2(c, s);
            float stalkW = a_Pos.y * (0.42 + 0.58 * a_Pos.y);
            float pushMag = pushFactor * min(0.92, 0.44 + height * 0.34);
            local.x += pushDir.x * pushMag * stalkW;
            local.z += pushDir.y * pushMag * stalkW;
            local.y -= pushFactor * pushFactor * 0.42 * height * stalkW;
        }
    }

    vec3 worldPos = basePos + local;
    v_Uv = a_Uv;
    v_Layer = layer;
    gl_Position = u_LightViewProj * vec4(worldPos, 1.0);
}
