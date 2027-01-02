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
uniform vec4 u_SeasonParams;  // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost
uniform vec4 u_SeasonWeights; // x=springW, y=summerW, z=autumnW, w=winterW

out vec3 v_WorldPos;
out vec2 v_Uv;
out vec3 v_Tint;
out float v_Shade;
out float v_Layer;
out float v_TipFactor;
out float v_Glow;
out float v_IsLand;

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

    // Terrestrial grass & wildflowers respond to Spring emergence & Winter frost (aquatic flora untouched!)
    bool isLandFlora = (a_WaterFlow.z < 0.05);
    if (isLandFlora) {
        bool isFlower = (abs(layer - 7.0) < 0.5) || (a_WaterFlow.z < -0.5 && a_WaterFlow.z > -1.5);
        bool isHardy = (a_WaterFlow.z <= -1.5);
        if (u_SeasonWeights.x > 0.05 && !isHardy) {
            float emerge = mix(1.0, 0.70 + 0.30 * a_HeightYawVar.w, u_SeasonWeights.x * 0.42);
            distScale *= emerge;
        }
        if (u_SeasonParams.w > 0.01) {
            if (isFlower) {
                distScale *= mix(1.0, 0.16, u_SeasonParams.w);
            } else if (isHardy) {
                distScale *= mix(1.0, 0.90, u_SeasonParams.w);
            } else {
                distScale *= mix(1.0, 0.78, u_SeasonParams.w);
            }
        }
    }

    float c = cos(yaw);
    float s = sin(yaw);
    vec3 local = vec3(
        (c * a_Pos.x + s * a_Pos.z) * widthScale * distScale,
        a_Pos.y * height * distScale,
        (-s * a_Pos.x + c * a_Pos.z) * widthScale * distScale);

    // Real-time directional wind wave anchored at roots (a_Pos.y == 0), strongest at tips
    // Precision-safe fixed-axis wrapped phase (zero whipping when windDir drifts at far world XZ!)
    const float kTwoPi = 6.28318530718;
    const vec2 kW0 = vec2( 0.8660,  0.5000);
    const vec2 kW1 = vec2(-0.5000,  0.8660);
    vec2 windDir = (length(u_WindDirAndSpeed.xy) > 1e-4) ? normalize(u_WindDirAndSpeed.xy) : vec2(1.0, 0.0);
    vec2 windPerp = vec2(-windDir.y, windDir.x);
    float windScale = clamp(u_WindDirAndSpeed.z / 8.5, 0.06, 2.3);

    float tipW = a_Pos.y * a_Pos.y;
    float p0 = dot(basePos.xz, kW0);
    float travelPhase = (p0 - 24.0 * floor(p0 / 24.0)) * (kTwoPi / 24.0) - mod(u_TimeSec * 1.95, kTwoPi) + phase;
    float p1 = dot(basePos.xz, kW1);
    float gust = 0.65 + 0.35 * sin((p1 - 76.0 * floor(p1 / 76.0)) * (kTwoPi / 76.0) - mod(u_TimeSec * 0.85, kTwoPi));
    float baseAmp = (0.065 + 0.070 * height) * windScale * gust * tipW * distScale;

    float lean = baseAmp * 0.62;
    float osc = sin(travelPhase) * baseAmp;
    float crossOsc = cos(travelPhase * 0.83) * baseAmp * 0.38;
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
        // Unified ocean/river current direction: real river flow, or coherent wind-driven ocean drift (NEVER random per-plant!)
        vec2 rawFlow = a_WaterFlow.xy;
        float flowSpd = length(rawFlow);
        vec2 driftDir = windDir;
        float driftSpd = clamp(u_WindDirAndSpeed.z * 0.075, 0.24, 0.95);
        float flowBlend = smoothstep(0.02, 0.14, flowSpd);
        vec2 flowDir = normalize(mix(driftDir, (flowSpd > 1e-4) ? (rawFlow / flowSpd) : driftDir, flowBlend));
        vec2 flowPerp = vec2(-flowDir.y, flowDir.x);
        float effSpd = mix(driftSpd, flowSpd, flowBlend);

        float worldY = basePos.y + a_Pos.y * height;
        float phaseJit = 0.25 * sin(phase);
        float pk = dot(basePos.xz, kW0);
        float kPhase = (pk - 34.0 * floor(pk / 34.0)) * (kTwoPi / 34.0) + worldY * 0.65 - mod(u_TimeSec * 1.85, kTwoPi) + phaseJit;
        float steadyLean = (0.30 + 0.28 * (1.0 - exp(-effSpd * 1.1))) * distScale;
        float swayA = sin(kPhase) * 0.22 * distScale;
        float swayB = cos(kPhase * 0.72 + 1.1) * 0.07 * distScale;
        bendXZ = flowDir * (steadyLean + swayA) + flowPerp * swayB;
    } else if (waterW >= 1.90) {
        // Calcified Reef Corals (2.0 = zero sway) & Flexible Sea Fans (2.2 = subtle current-aligned shimmer)
        if (waterW >= 2.10) {
            vec2 rawFlow = a_WaterFlow.xy;
            float flowSpd = length(rawFlow);
            vec2 flowDir = (flowSpd > 0.03) ? (rawFlow / flowSpd) : windDir;
            float pf = dot(basePos.xz, kW0);
            float fanWave = 0.55 + 0.45 * sin((pf - 25.0 * floor(pf / 25.0)) * (kTwoPi / 25.0) - mod(u_TimeSec * 1.45, kTwoPi) + 0.20 * sin(phase));
            bendXZ = flowDir * (0.065 * fanWave * tipW * distScale);
        } else {
            bendXZ = vec2(0.0);
        }
    } else if (waterW > 0.01) {
        // Unified coherent underwater current:
        // - Rivers & streams: lean strictly along true hydraulic flow vector `a_WaterFlow.xy`
        // - Lakes, swamps & oceans: lean together along the wind-driven water drift `windDir` (ZERO random scatter!)
        vec2 rawFlow = a_WaterFlow.xy;
        float flowSpd = length(rawFlow);
        vec2 driftDir = windDir;
        float driftSpd = clamp(u_WindDirAndSpeed.z * 0.075, 0.26, 0.95);
        float flowBlend = smoothstep(0.02, 0.14, flowSpd);
        vec2 flowDir = normalize(mix(driftDir, (flowSpd > 1e-4) ? (rawFlow / flowSpd) : driftDir, flowBlend));
        vec2 flowPerp = vec2(-flowDir.y, flowDir.x);

        float effSpd = mix(driftSpd, flowSpd, flowBlend);
        float flowNorm = clamp(effSpd / 1.15, 0.28, 2.35);
        float stalkCurve = a_Pos.y * (0.38 + 0.62 * a_Pos.y);

        // Coherent steady downstream drag lean (every plant streams cleanly in the same current direction!)
        float downstreamLean = (0.26 + 0.44 * height) * (1.0 - exp(-effSpd * 1.25)) * stalkCurve * distScale;

        // Synchronized traveling current pulses (constant frequency -> zero phase whip when wind changes!)
        float phaseJit = 0.22 * sin(phase);
        float pc = dot(basePos.xz, kW0);
        float cPhase = (pc - 18.0 * floor(pc / 18.0)) * (kTwoPi / 18.0) - mod(u_TimeSec * 2.25, kTwoPi) + phaseJit;
        float frondWave = sin(cPhase - a_Pos.y * 2.2);
        float eddyWave = cos(cPhase * 0.78 + a_Pos.y * 1.6 + 1.1);
        float ps = dot(basePos.xz, kW1);
        float surge = 0.78 + 0.22 * sin((ps - 52.0 * floor(ps / 52.0)) * (kTwoPi / 52.0) - mod(u_TimeSec * 1.05, kTwoPi));

        float oscAmp = (0.075 + 0.115 * height) * flowNorm * surge * stalkCurve * distScale;
        vec2 waterBendXZ = flowDir * (downstreamLean + frondWave * oscAmp * 0.85)
                         + flowPerp * (eddyWave * oscAmp * 0.22);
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
    v_IsLand = isLandFlora ? 1.0 : 0.0;

    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
