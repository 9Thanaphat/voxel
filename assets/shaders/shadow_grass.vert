#version 460 core

layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec2 a_Uv;

layout(location = 2) in vec4 a_PosScale;
layout(location = 3) in vec4 a_HeightYawVar;
layout(location = 4) in vec4 a_TintShade;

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
    local.x += sin(wavePhase) * swayAmp;
    local.z += cos(wavePhase * 0.83) * swayAmp * 0.72;
    local.y -= abs(sin(wavePhase)) * swayAmp * 0.16;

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
