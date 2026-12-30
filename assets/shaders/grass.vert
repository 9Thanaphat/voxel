#version 460 core

layout(location = 0) in vec3 a_Pos;   // x in [-0.5..0.5], y in [0..1], z in [-0.5..0.5]
layout(location = 1) in vec2 a_Uv;    // u in [0..1], v in [0..1] (0=root, 1=tip)

// Per-instance attributes
layout(location = 2) in vec4 a_PosScale;     // xyz = world base pos, w = width scale
layout(location = 3) in vec4 a_HeightYawVar; // x = height (m), y = yawRad, z = texLayer (0..3), w = windPhase
layout(location = 4) in vec4 a_TintShade;    // rgb = biome tint, a = ambient shade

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
    vec2 bendXZ = windDir * (lean + osc) + windPerp * crossOsc;

    // Interactive player parting: grass, cattails & reeds bend smoothly away from player body!
    float bendRad = u_PlayerBendPos.w;
    if (bendRad > 0.01) {
        vec2 awayXZ = basePos.xz - u_PlayerBendPos.xz;
        float distXZ = length(awayXZ);
        float playerFeetY = u_PlayerBendPos.y - 0.85;
        float dy = basePos.y - playerFeetY;
        float vertMask = smoothstep(-1.4, -0.3, dy) * (1.0 - smoothstep(1.2, 2.2, dy));
        float pushFactor = (1.0 - smoothstep(0.16, bendRad, distXZ)) * vertMask * distScale;
        if (pushFactor > 0.001) {
            vec2 pushDir = (distXZ > 1e-4) ? (awayXZ / distXZ) : vec2(c, s);
            float stalkW = a_Pos.y * (0.42 + 0.58 * a_Pos.y);
            float pushMag = pushFactor * min(0.92, 0.44 + height * 0.34);
            bendXZ += pushDir * (pushMag * stalkW);
            local.y -= pushFactor * pushFactor * 0.42 * height * stalkW;
        }
    }

    local.x += bendXZ.x;
    local.z += bendXZ.y;
    // Slight downward arc when bending so tall blades don't stretch unnaturally
    local.y -= min(length(bendXZ) * 0.22, height * 0.35 * distScale);

    vec3 worldPos = basePos + local;

    v_WorldPos = worldPos;
    v_Uv = a_Uv;
    v_Tint = a_TintShade.rgb;
    v_Shade = a_TintShade.a;
    v_Layer = layer;
    v_TipFactor = a_Pos.y;

    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
}
