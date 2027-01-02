#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(set = 1, binding = 0) uniform sampler2D u_PropTex;
layout(set = 1, binding = 4) uniform sampler2DShadow u_ShadowMap;


layout(location = 0) in vec3 v_WorldPos;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec2 v_Uv;
layout(location = 3) in vec4 v_LightSpacePos;
layout(location = 4) in vec3 v_Tint;
layout(location = 5) in float v_Glow;
layout(location = 6) in float v_FruitMode;

layout(location = 0) out vec4 o_Color;

vec3 evalSkyGradient(vec3 viewDir) {
    float t = clamp(viewDir.y * 0.5 + 0.5, 0.0, 1.0);
    if (t <= u_SkyStopPos.x) return vkSkyStop(0);
    if (t <= u_SkyStopPos.y) return mix(vkSkyStop(0), vkSkyStop(1), (t - u_SkyStopPos.x) / max(u_SkyStopPos.y - u_SkyStopPos.x, 1e-5));
    if (t <= u_SkyStopPos.z) return mix(vkSkyStop(1), vkSkyStop(2), (t - u_SkyStopPos.y) / max(u_SkyStopPos.z - u_SkyStopPos.y, 1e-5));
    if (t <= u_SkyStopPos.w) return mix(vkSkyStop(2), vkSkyStop(3), (t - u_SkyStopPos.z) / max(u_SkyStopPos.w - u_SkyStopPos.z, 1e-5));
    return vkSkyStop(3);
}

float sampleShadow(vec4 lsPos, vec3 nrm, vec3 sDir) {
    vec3 proj = vkShadowProject(lsPos);
    if (proj.z < 0.0 || proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
        return 1.0;
    }
    float bias = max(0.0012 * (1.0 - max(dot(nrm, sDir), 0.0)), 0.0005);
    vec2 texelSize = 1.0 / vec2(textureSize(u_ShadowMap, 0));
    float vis = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vis += texture(u_ShadowMap, vec3(proj.xy + vec2(x, y) * texelSize, proj.z - bias));
        }
    }
    return vis / 9.0;
}

vec3 evalPointLights(vec3 worldPos, vec3 n, float wrapFactor) {
    vec3 total = vec3(0.0);
    int cnt = min(u_PointLightCount, 8);
    for (int i = 0; i < cnt; ++i) {
        vec3 toL = u_PointLightPosRadius[i].xyz - worldPos;
        float dist = length(toL);
        float radius = max(u_PointLightPosRadius[i].w, 0.1);
        if (dist < radius) {
            vec3 lDir = toL / max(dist, 1e-4);
            float ndl = max(dot(n, lDir), 0.0) * (1.0 - wrapFactor) + wrapFactor;
            float falloff = clamp(1.0 - dist / radius, 0.0, 1.0);
            float att = (falloff * falloff) / (1.0 + 0.14 * dist * dist);
            total += u_PointLightColor[i].rgb * (ndl * att);
        }
    }
    return total;
}

void main() {
    if (v_FruitMode > 0.5 && v_FruitMode < 1.5 && v_Uv.x >= 0.501) {
        discard;
    }
    vec4 tex = texture(u_PropTex, v_Uv);
    if (tex.a < 0.1) {
        discard;
    }
    vec3 nrm = normalize(v_Normal);
    vec3 baseRgb = tex.rgb * v_Tint;
    if (v_FruitMode >= 0.5) {
        if (v_Uv.x < 0.501) {
            // Left UV half = natural green foliage / cactus / stem (untinted by berry color!)
            baseRgb = tex.rgb;
            if (u_SeasonParams.y > 0.02) {
                vec3 autumnLeaf = vec3(baseRgb.r * 1.38 + 0.08, baseRgb.g * 0.94, baseRgb.b * 0.56);
                baseRgb = mix(baseRgb, autumnLeaf, u_SeasonParams.y * 0.45);
            }
            if (u_SeasonParams.w > 0.02) {
                float frostMask = clamp(max(nrm.y, 0.0) * 0.85 + 0.15, 0.0, 1.0) * u_SeasonParams.w * 0.55;
                baseRgb = mix(baseRgb, vec3(0.86, 0.90, 0.95), frostMask);
            }
        } else if (v_FruitMode < 2.5) {
            // Flowering stage (mode 2): delicate creamy-white / pastel species blossoms!
            vec3 blossom = mix(vec3(0.98, 0.96, 0.90), clamp(v_Tint * 1.20, 0.0, 1.0), 0.36);
            baseRgb = tex.rgb * blossom;
        } else {
            // Ripe stage (mode 3): plump vivid species berries / ripe grain / cactus fruit!
            baseRgb = tex.rgb * v_Tint * 1.18;
        }
    }

    vec3 sDir = normalize(u_SunDir);
    float ndotl = max(dot(nrm, sDir), 0.0);
    float shadow = (ndotl > 0.001) ? sampleShadow(v_LightSpacePos, nrm, sDir) : 0.0;

    float hemi = clamp(nrm.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
    vec3 pointLight = evalPointLights(v_WorldPos, nrm, 0.30) * 0.72;
    vec3 litCol = baseRgb * (ambient + u_SunColor * (ndotl * shadow * 0.85) + pointLight);
    if (v_Glow > 0.01) {
        float pulse = 0.78 + 0.22 * sin(u_TimeSec * 2.1 + v_WorldPos.x * 0.8 + v_WorldPos.z * 0.7);
        float nightBoost = mix(0.28, 1.0, clamp(-sDir.y * 2.6 + 0.55, 0.0, 1.0));
        litCol += baseRgb * (v_Glow * nightBoost * pulse * 1.15);
    }

    vec3 toFrag = v_WorldPos - u_CameraPos;
    float dist = length(toFrag);
    vec3 viewDir = toFrag / max(dist, 1e-4);
    vec3 fogColor = evalSkyGradient(viewDir);
    float distFog = clamp((dist - u_FogStart) / max(u_FogEnd - u_FogStart, 1.0), 0.0, 1.0);
    distFog = distFog * distFog;

    float vDens = u_ValleyFogParams.x;
    float vBaseY = u_ValleyFogParams.y;
    float vFall = u_ValleyFogParams.z;
    float hFactor = exp(-max(0.0, v_WorldPos.y - vBaseY) * vFall);
    float valleyFog = (1.0 - exp(-dist * vDens * hFactor)) * smoothstep(10.0, 55.0, dist);
    float totalFog = clamp(max(distFog, valleyFog * 0.85), 0.0, 1.0);

    vec3 finalRgb = mix(litCol, fogColor, totalFog);
    float subDepth = u_UnderwaterParams.x;
    if (subDepth > 0.005) {
        float uwFog = 1.0 - exp(-dist * (0.048 + min(subDepth, 18.0) * 0.003));
        finalRgb = mix(finalRgb, u_UnderwaterParams.yzw * 0.85, clamp(uwFog, 0.0, 0.94));
    }
    o_Color = vec4(finalRgb, 1.0);
}
