#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Extra;
layout(location = 2) in vec3 a_Normal;

// Branch:  I0=start+r0, I1=end+r1, I2=barkColor+phase
// Foliage: I0=center+radius, I1=crownCenter+rotation, I2=tint+shade, I3=phase+layer+variant+species
layout(location = 3) in vec4 a_I0;
layout(location = 4) in vec4 a_I1;
layout(location = 5) in vec4 a_I2;
layout(location = 6) in vec4 a_I3;

uniform mat4 u_ViewProj;
uniform float u_TimeSec;
uniform int u_IsFoliage;
uniform vec3 u_WindDirAndSpeed;
uniform vec4 u_PlayerBendPos; // xyz = player torso world pos, w = bush parting radius (m)
uniform vec4 u_SeasonParams;  // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost
uniform vec4 u_SeasonWeights; // x=springW, y=summerW, z=autumnW, w=winterW

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec3 v_Color;
out vec2 v_Uv;
out float v_Shade;
out float v_Layer;

const float kTwoPi = 6.28318530718;

// Precision-safe, zero-whip traveling wind phase using FIXED world compass direction `fixedDir`
// and CONSTANT frequency `freqRad` (windDir steers displacement; windSpd modulates amplitude smoothly!)
float windWavePhase(vec2 worldXZ, vec2 fixedDir, float wavelength, float freqRad, float phaseOff) {
    float proj = dot(worldXZ, fixedDir);
    float wrapped = proj - wavelength * floor(proj / wavelength);
    return wrapped * (kTwoPi / wavelength) - mod(u_TimeSec * freqRad, kTwoPi) + phaseOff;
}

void main() {
    vec3 worldPos;
    vec3 worldNormal;

    if (u_IsFoliage == 0) {
        vec3 rawStart = a_I0.xyz;
        vec3 end = a_I1.xyz;
        vec3 axis = end - rawStart;
        float rawLen = length(axis);
        vec3 up = (rawLen > 1e-4) ? (axis / rawLen) : vec3(0.0, 1.0, 0.0);

        // Sink branch base slightly into parent joint so angled bends stay seamless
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

        // Smooth macro gust roll + weighty branch sway (zero phase-whipping at any coordinate or uptime!)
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
        worldNormal = normalize(right * a_Extra.x + up * a_Extra.y + forward * a_Extra.z);
        v_Color = a_I2.rgb;
        v_Uv = vec2(a_Pos.x, a_Pos.y);
        v_Shade = clamp(0.78 + 0.22 * tAxis, 0.75, 1.0);
        v_Layer = 0.0;
    } else {
        vec3 center = a_I0.xyz;
        float radius = max(a_I0.w, 1e-4);
        vec3 crown = a_I1.xyz;
        float rotation = a_I1.w;
        float variant = a_I3.z;
        int species = int(floor(a_I3.w + 0.5));

        // Per-tree deterministic hash so adjacent trees bloom, turn autumn & shed leaves organically
        float hTree = fract(sin(dot(floor(crown.xz * 0.5), vec2(127.1, 311.7))) * 43758.5453);
        float hTree2 = fract(hTree * 17.31 + 0.19);
        bool isDeciduous = (species == 0 || species == 2 || species == 3 || species == 4 || species == 6);

        // Deciduous Winter Leaf Drop: clusters shed progressively -> bare branches in deep Winter!
        float leafKeep = 1.0;
        if (isDeciduous && u_SeasonParams.z > 0.005) {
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

        // 1. Smooth macro gust roll sweeping across the entire forest canopy (fixed compass axes -> zero coordinate whip!)
        const vec2 kG0 = vec2( 0.8660,  0.5000);
        const vec2 kG1 = vec2(-0.5000,  0.8660);
        float gustA = 0.56 + 0.44 * sin(windWavePhase(crown.xz, kG0, 96.0, 0.68, 0.0));
        float gustB = 0.72 + 0.28 * sin(windWavePhase(crown.xz, kG1, 62.0, 1.04, 1.3));
        float gustEnv = mix(0.68, gustA * gustB * 1.32, strongT);

        // 2. Fluid, weighty canopy sway synchronized with branch motion
        float swayP0 = windWavePhase(crown.xz, kG0, 36.0, 1.28, phase * 0.45);
        float swayP1 = windWavePhase(crown.xz, kG1, 27.0, 0.86, phase * 0.80 + 0.9);
        float mainWave = sin(swayP0) * 0.72 + sin(swayP1) * 0.28;
        float crossWave = cos(swayP1 * 0.92 + 0.6);

        float steadyLean = (0.036 + 0.22 * strongT * gustEnv) * windScale * heightWeight;
        float swayAmp    = (0.048 + 0.115 * strongT * gustEnv) * windScale * heightWeight;
        vec2 fSway = windDir * (steadyLean + swayAmp * mainWave) + windPerp * (swayAmp * 0.30 * crossWave);

        // 3. Soft, organic leaf-edge shimmer (constant smooth frequency -> gentle breathing rustle, zero jitter!)
        float leafTip = clamp(length(a_Pos.xyz), 0.25, 1.15);
        float fPhase = windWavePhase(center.xz, kG0, 14.0, 2.55, phase * 1.7 + dot(a_Pos.xyz, vec3(1.4, 1.1, 1.3)));
        float flutterMag = (0.012 + 0.038 * strongT * gustEnv) * windScale * leafTip;
        vec2 flutterXZ = windDir * (sin(fPhase) * flutterMag) + windPerp * (cos(fPhase * 1.17 + 0.8) * flutterMag * 0.50);
        float flutterY = sin(fPhase * 0.85 + 0.7) * flutterMag * 0.40 - steadyLean * 0.12 * strongT;
        vec3 sway = vec3(fSway.x + flutterXZ.x, flutterY, fSway.y + flutterXZ.y);

        worldPos = center + local + sway;

        // Interactive bush / low canopy parting when player brushes through tree foliage!
        float bendRad = u_PlayerBendPos.w;
        if (bendRad > 0.01) {
            vec3 away = worldPos - u_PlayerBendPos.xyz;
            float dist = length(away);
            float push = 1.0 - smoothstep(0.22, bendRad, dist);
            if (push > 0.001) {
                vec3 pushDir = normalize(vec3(away.x, away.y * 0.35, away.z) + vec3(1e-4));
                worldPos += pushDir * (push * push * 0.58);
            }
        }

        // Spherical whole-crown + local puff normal hides X-card seams for lush volumetric foliage
        vec3 crownDir = (worldPos - crown) + vec3(0.0, 0.55, 0.0);
        vec3 puffDir = local + vec3(0.0, radius * 0.45, 0.0);
        worldNormal = normalize(normalize(crownDir + 1e-4) * 0.62 + normalize(puffDir + 1e-4) * 0.38);

        vec2 uv = a_Extra.xy;
        if (mod(variant, 2.0) >= 0.9) {
            uv.x = 1.0 - uv.x;
        }

        // Real-time GPU Seasonal Foliage Color Transformation per TreeSpecies!
        vec3 col = a_I2.rgb;
        if (species == 4) {
            // Sakura (Cherry Tree): Pastel Pink blossoms EXCLUSIVELY in Spring, green in Summer, peach-crimson in Autumn!
            float bloomT = clamp((u_SeasonParams.x - (hTree - 0.5) * 0.14) * 1.15, 0.0, 1.0);
            vec3 sakuraPink = mix(vec3(0.96, 0.72, 0.80), vec3(0.91, 0.57, 0.70), hTree2);
            // Delicate sunlit blush highlight near outer upper crown
            float crownTip = clamp((center.y - crown.y) * 0.18 + 0.5, 0.0, 1.0);
            sakuraPink = mix(sakuraPink, vec3(0.99, 0.86, 0.90), crownTip * 0.25);
            col = mix(col, sakuraPink, bloomT);

            float autT = clamp((u_SeasonParams.y - (hTree - 0.5) * 0.22) * 1.25, 0.0, 1.0);
            vec3 sakAut = mix(vec3(0.84, 0.42, 0.22), vec3(0.74, 0.26, 0.20), hTree2);
            col = mix(col, sakAut, autT);
        } else if (isDeciduous) {
            // Fresh tender spring shoots on Oak, Birch, Maple, Willow
            vec3 springFresh = col * vec3(1.06, 1.14, 0.92) + vec3(0.03, 0.05, 0.01);
            col = mix(col, springFresh, u_SeasonWeights.x * 0.52);

            float autT = clamp((u_SeasonParams.y - (hTree - 0.5) * 0.26) * 1.28, 0.0, 1.0);
            if (autT > 0.001) {
                vec3 autCol = col;
                if (species == 0) {
                    // Oak -> Warm Golden-Ochre & Burnt Bronze
                    autCol = mix(vec3(0.74, 0.49, 0.18), vec3(0.56, 0.31, 0.14), hTree2);
                } else if (species == 2) {
                    // Birch -> Luminous Butter-Yellow & Bright Gold
                    autCol = mix(vec3(0.93, 0.78, 0.20), vec3(0.84, 0.62, 0.18), hTree2);
                } else if (species == 3) {
                    // Maple -> Fiery Scarlet, Crimson & Tangerine
                    if (hTree2 < 0.45) autCol = vec3(0.84, 0.21, 0.14);
                    else if (hTree2 < 0.78) autCol = vec3(0.89, 0.43, 0.14);
                    else autCol = vec3(0.88, 0.66, 0.18);
                } else if (species == 6) {
                    // Willow -> Soft Pale Lemon-Gold
                    autCol = mix(vec3(0.76, 0.68, 0.24), vec3(0.66, 0.54, 0.20), hTree2);
                }
                col = mix(col, autCol, autT);
            }
        } else if (species == 1 || species == 7 || species == 8) {
            // Evergreens (Pine, Redwood, Cypress): slightly deeper cool winter green
            col = mix(col, col * vec3(0.88, 0.94, 0.98), u_SeasonParams.w * 0.45);
        }

        v_Color = col;
        v_Uv = uv;
        v_Shade = a_I2.a;
        v_Layer = a_I3.y;
    }

    v_WorldPos = worldPos;
    v_Normal = normalize(worldNormal);
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
