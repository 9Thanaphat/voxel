#version 460 core

layout(location = 0) in vec3 a_Pos;   // x in [-0.5..0.5], y in [0..1], z in [-0.5..0.5]
layout(location = 1) in vec2 a_Uv;    // u in [0..1], v in [0..1] (0=root, 1=tip)

// Per-instance attributes
layout(location = 2) in vec4 a_PosScale;     // xyz = world base pos, w = width scale
layout(location = 3) in vec4 a_HeightYawVar; // x = height (m), y = yawRad, z = texLayer (0..7), w = windPhase
layout(location = 4) in vec4 a_TintShade;    // rgb = biome tint, a = ambient shade
layout(location = 5) in vec4 a_WaterFlow;    // xy = river current (m/s), z = water sway weight (0..1), w = depth (m)

uniform mat4 u_ViewProj;
uniform float u_TimeSec;
uniform vec3 u_CameraPos;
uniform float u_GrassFadeStart;
uniform float u_GrassFadeEnd;
uniform vec3 u_WindDirAndSpeed;
uniform vec4 u_PlayerBendPos; // xyz = player waist world pos, w = bend radius (m)

out vec3 v_WorldPos;
out vec2 v_Uv;
out vec3 v_Tint;
out float v_Shade;
out float v_Layer;
out float v_TipFactor;
out float v_Glow;

void main() {
    vec3 basePos = a_PosScale.xyz;
    float widthScale = a_PosScale.w;
    float height = a_HeightYawVar.x;
    float yaw = a_HeightYawVar.y;
    float layer = a_HeightYawVar.z;
    float phase = a_HeightYawVar.w * 6.2831853;

    // Smooth distance shrink so tufts disappear gently into the terrain with zero pop-in
    float camDist = length(basePos - u_CameraPos);
    float distScale = 1.0 - smoothstep(u_GrassFadeStart, u_GrassFadeEnd, camDist);

    float c = cos(yaw);
    float s = sin(yaw);
    vec3 local = vec3(
        (c * a_Pos.x + s * a_Pos.z) * widthScale * distScale,
        a_Pos.y * height * distScale,
        (-s * a_Pos.x + c * a_Pos.z) * widthScale * distScale);

    // Real-time directional wind wave anchored at roots (a_Pos.y == 0), strongest at tips
    vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
    vec2 windPerp = vec2(-windDir.y, windDir.x);
    float windScale = clamp(u_WindDirAndSpeed.z / 8.5, 0.06, 2.5);

    float tipW = a_Pos.y * a_Pos.y;
    float travelPhase = dot(basePos.xz, windDir) * 0.24 - u_TimeSec * 2.15 + phase;
    float gust = 0.65 + 0.35 * sin(dot(basePos.xz, windDir) * 0.055 - u_TimeSec * 0.95);
    float baseAmp = (0.07 + 0.075 * height) * windScale * gust * tipW * distScale;

    float lean = baseAmp * 0.62;
    float osc = sin(travelPhase) * baseAmp;
    float crossOsc = cos(travelPhase * 0.83) * baseAmp * 0.42;
    vec2 airBendXZ = windDir * (lean + osc) + windPerp * crossOsc;

    // Underwater & river-rooted flora sway modes via a_WaterFlow.z:
    //   0.0  = Land wind
    //   0.45 = Emergent shoreline (blend air + water)
    //   1.0  = Soft submerged plant / seagrass / anemone (full current S-wave)
    //   2.0  = Rigid calcified stone coral (0% wind, 0% sway)
    //   2.2  = Flexible Gorgonian Sea Fan (0% wind, 14% subtle underwater shimmer)
    //   3.0  = Multi-segment Giant Kelp / Deep Pondweed (seamless continuous world-Y S-wave!)
    vec2 bendXZ = airBendXZ;
    float waterW = a_WaterFlow.z;
    bool isKelpStack = (waterW >= 2.85);
    if (isKelpStack) {
        vec2 rawFlow = a_WaterFlow.xy;
        float flowSpd = length(rawFlow);
        vec2 flowDir = (flowSpd > 0.03)
            ? (rawFlow / flowSpd)
            : vec2(cos(phase + basePos.x * 0.13), sin(phase + basePos.z * 0.13));
        vec2 flowPerp = vec2(-flowDir.y, flowDir.x);
        float worldY = basePos.y + a_Pos.y * height;
        float kPhase = worldY * 0.85 - u_TimeSec * (1.35 + min(flowSpd, 1.5) * 0.65) + phase;
        float swayA = sin(kPhase) * 0.24 * distScale;
        float swayB = cos(kPhase * 0.72 + 1.3) * 0.16 * distScale;
        bendXZ = flowDir * swayA + flowPerp * swayB;
    } else if (waterW >= 1.90) {
        // Calcified Reef Corals (2.0 = zero sway) & Flexible Sea Fans (2.2 = subtle 14% current shimmer)
        if (waterW >= 2.10) {
            vec2 rawFlow = a_WaterFlow.xy;
            float flowSpd = length(rawFlow);
            vec2 flowDir = (flowSpd > 0.03) ? (rawFlow / flowSpd) : vec2(cos(phase), sin(phase));
            float fanOsc = sin(u_TimeSec * 1.45 + phase + basePos.x * 0.25) * 0.045 * tipW * distScale;
            bendXZ = flowDir * fanOsc;
        } else {
            bendXZ = vec2(0.0);
        }
    } else if (waterW > 0.01) {
        vec2 rawFlow = a_WaterFlow.xy;
        float flowSpd = length(rawFlow);
        vec2 flowDir = (flowSpd > 0.03)
            ? (rawFlow / flowSpd)
            : vec2(cos(phase * 1.3 + basePos.x * 0.17), sin(phase * 1.3 + basePos.z * 0.17));
        vec2 flowPerp = vec2(-flowDir.y, flowDir.x);

        float effSpd = max(flowSpd, 0.18);
        float flowNorm = clamp(effSpd / 1.35, 0.16, 2.45);
        float stalkCurve = a_Pos.y * (0.35 + 0.65 * a_Pos.y);

        // Steady downstream drag bend (stronger in faster river rapids, zero flattening)
        float downstreamLean = (0.14 + 0.36 * height) * (1.0 - exp(-flowSpd * 0.95)) * tipW * distScale;

        // Traveling underwater S-wave ripples + perpendicular turbulent vortex flutter
        float waveRate = 1.65 + effSpd * 1.80;
        float cPhase = dot(basePos.xz, flowDir) * 0.48 - u_TimeSec * waveRate + phase;
        float frondWave = sin(cPhase - a_Pos.y * 2.7);
        float eddyWave = cos(cPhase * 0.78 + a_Pos.y * 1.9 + 1.1);
        float surge = 0.74 + 0.26 * sin(dot(basePos.xz, flowDir) * 0.14 - u_TimeSec * (0.85 + effSpd * 0.45));

        float oscAmp = (0.095 + 0.135 * height) * flowNorm * surge * stalkCurve * distScale;
        vec2 waterBendXZ = flowDir * (downstreamLean + frondWave * oscAmp * 0.78)
                         + flowPerp * (eddyWave * oscAmp * 0.68);
        bendXZ = mix(airBendXZ, waterBendXZ, clamp(waterW, 0.0, 1.0));
    }

    // Interactive player parting: soft grass, cattails, reeds & seaweeds bend away (rigid corals stay firm!)
    float bendRad = u_PlayerBendPos.w;
    if (bendRad > 0.01 && !(waterW >= 1.90 && waterW < 2.10)) {
        vec2 awayXZ = basePos.xz - u_PlayerBendPos.xz;
        float distXZ = length(awayXZ);
        float playerFeetY = u_PlayerBendPos.y - 0.85;
        float dy = basePos.y - playerFeetY;
        float vertMask = smoothstep(-1.4, -0.3, dy) * (1.0 - smoothstep(1.2, 2.2, dy));
        float pushFactor = (1.0 - smoothstep(0.16, bendRad, distXZ)) * vertMask * distScale;
        if (pushFactor > 0.001) {
            vec2 pushDir = (distXZ > 1e-4) ? (awayXZ / distXZ) : vec2(c, s);
            float stalkW = isKelpStack ? 0.55 : (a_Pos.y * (0.42 + 0.58 * a_Pos.y));
            float pushMag = pushFactor * min(0.92, 0.44 + height * 0.34);
            bendXZ += pushDir * (pushMag * stalkW);
            if (!isKelpStack) {
                local.y -= pushFactor * pushFactor * 0.42 * height * stalkW;
            }
        }
    }

    local.x += bendXZ.x;
    local.z += bendXZ.y;
    // Slight downward arc when bending so tall blades don't stretch unnaturally (skip on stacked kelp to keep seams airtight!)
    if (!isKelpStack) {
        local.y -= min(length(bendXZ) * 0.22, height * 0.35 * distScale);
    }

    vec3 worldPos = basePos + local;

    v_WorldPos = worldPos;
    v_Uv = a_Uv;
    v_Tint = a_TintShade.rgb;
    v_Shade = a_TintShade.a;
    v_Layer = layer;
    v_TipFactor = isKelpStack ? 0.72 : a_Pos.y;
    v_Glow = (a_WaterFlow.w < -0.5) ? 1.0 : 0.0;

    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
