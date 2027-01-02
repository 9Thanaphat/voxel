#version 460 core

layout(binding = 0) uniform sampler2D u_PropTex;
layout(binding = 4) uniform sampler2DShadow u_ShadowMap;

uniform vec3 u_SunDir;
uniform vec3 u_CameraPos;
uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientGround;
uniform vec3 u_AmbientSky;
uniform vec4 u_ValleyFogParams;
uniform vec4 u_UnderwaterParams;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform int u_PointLightCount;
uniform vec4 u_PointLightPosRadius[8];
uniform vec4 u_PointLightColor[8];

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_Uv;
in vec4 v_LightSpacePos;
in vec3 v_Tint;
in float v_Glow;
in float v_FruitMode;

out vec4 o_Color;

vec3 evalSkyGradient(vec3 viewDir) {
    float t = clamp(viewDir.y * 0.5 + 0.5, 0.0, 1.0);
    if (t <= u_SkyStopPos.x) return u_SkyStops[0];
    if (t <= u_SkyStopPos.y) return mix(u_SkyStops[0], u_SkyStops[1], (t - u_SkyStopPos.x) / max(u_SkyStopPos.y - u_SkyStopPos.x, 1e-5));
    if (t <= u_SkyStopPos.z) return mix(u_SkyStops[1], u_SkyStops[2], (t - u_SkyStopPos.y) / max(u_SkyStopPos.z - u_SkyStopPos.y, 1e-5));
    if (t <= u_SkyStopPos.w) return mix(u_SkyStops[2], u_SkyStops[3], (t - u_SkyStopPos.z) / max(u_SkyStopPos.w - u_SkyStopPos.z, 1e-5));
    return u_SkyStops[3];
}

float sampleShadow(vec4 lsPos, vec3 nrm, vec3 sDir) {
    vec3 proj = lsPos.xyz / lsPos.w;
    proj = proj * 0.5 + 0.5;
    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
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
            baseRgb = tex.rgb;
        } else if (v_FruitMode < 2.5) {
            vec3 blossom = mix(vec3(0.98, 0.96, 0.90), clamp(v_Tint * 1.20, 0.0, 1.0), 0.36);
            baseRgb = tex.rgb * blossom;
        } else {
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
        float nightBoost = mix(0.28, 1.0, clamp(-sDir.y * 2.6 + 0.55, 0.0, 1.0));
        litCol += baseRgb * (v_Glow * nightBoost * 1.05);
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
