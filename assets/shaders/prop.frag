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
uniform float u_TimeSec;
uniform float u_Lit;
uniform float u_CharAmount;
uniform float u_GhostAlpha;
uniform vec3 u_TintColor;
uniform int u_PointLightCount;
uniform vec4 u_PointLightPosRadius[8];
uniform vec4 u_PointLightColor[8];

in vec3 v_WorldPos;
in vec3 v_LocalPos;
in vec3 v_Normal;
in vec2 v_Uv;
in vec4 v_LightSpacePos;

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
    vec4 tex = texture(u_PropTex, v_Uv);
    if (tex.a < 0.1) {
        discard;
    }
    tex.rgb *= u_TintColor;

    // Progressive wood charring: inner firewood logs darken from fresh brown -> blackened charcoal as fuel burns!
    vec3 baseRgb = tex.rgb;
    float radialDist = length(v_LocalPos.xz);
    if (u_CharAmount > 0.01) {
        float woodMask = (1.0 - smoothstep(0.24, 0.42, radialDist)) * smoothstep(0.05, 0.09, v_LocalPos.y);
        float charFactor = clamp(u_CharAmount * 1.15 - radialDist * 0.65, 0.0, 0.94) * woodMask;
        baseRgb = mix(baseRgb, vec3(0.07, 0.06, 0.06), charFactor);
    }

    vec3 nrm = normalize(v_Normal);
    vec3 sDir = normalize(u_SunDir);
    float ndotl = max(dot(nrm, sDir), 0.0);
    float shadow = (ndotl > 0.001) ? sampleShadow(v_LightSpacePos, nrm, sDir) : 0.0;

    float hemi = clamp(nrm.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
    vec3 pointLight = evalPointLights(v_WorldPos, nrm, 0.28) * 0.72;
    vec3 litCol = baseRgb * (ambient + u_SunColor * (ndotl * shadow * 0.85) + pointLight);

    // Subtle warm flickering ember glow on inner logs/charcoal when Campfire is LIT!
    if (u_Lit > 0.5) {
        float centerMask = 1.0 - smoothstep(0.08, 0.34, radialDist);
        float flicker = 0.82 + 0.18 * sin(u_TimeSec * 13.5 + v_WorldPos.x * 3.1) * cos(u_TimeSec * 9.2 + v_WorldPos.z * 2.7);
        vec3 fireGlow = vec3(1.15, 0.42, 0.08) * (centerMask * flicker * 0.95);
        // Warm bounce light on surrounding stones too
        float stoneRim = (1.0 - smoothstep(0.20, 0.52, radialDist)) * max(-dot(normalize(vec3(v_LocalPos.x, 0.0, v_LocalPos.z) + 1e-4), nrm), 0.15);
        litCol += fireGlow + baseRgb * vec3(1.0, 0.48, 0.14) * (stoneRim * flicker * 0.65);
    }

    // Monochrome Translucent Ghost Blueprint mode (u_GhostAlpha < 0.99)
    if (u_GhostAlpha < 0.99) {
        vec3 toCam = normalize(u_CameraPos - v_WorldPos);
        float fresnel = pow(1.0 - clamp(abs(dot(nrm, toCam)), 0.0, 1.0), 2.0);
        float luma = dot(baseRgb, vec3(0.299, 0.587, 0.114));
        float pulse = 0.88 + 0.12 * sin(u_TimeSec * 3.0);
        vec3 monoGhost = vec3(0.76, 0.78, 0.80) * (0.48 + 0.48 * luma + 0.20 * ndotl) + vec3(0.28) * fresnel;
        o_Color = vec4(clamp(monoGhost, 0.0, 1.0), clamp(u_GhostAlpha * pulse, 0.08, 0.85));
        return;
    }

    // Horizon & dynamic valley fog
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
        float dayFac = clamp(sDir.y * 2.2 + 0.35, 0.08, 1.0);
        float depthLight = mix(0.045, 1.0, exp(-subDepth * 0.015)) * dayFac;
        vec3 uwTint = u_UnderwaterParams.yzw;
        vec3 uwFogCol = uwTint * (0.28 + 1.35 * depthLight) + vec3(0.005, 0.014, 0.028);
        float uwDensity = mix(0.032, 0.056, smoothstep(10.0, 180.0, subDepth));
        float uwFog = 1.0 - exp(-dist * uwDensity);
        finalRgb = mix(litCol * max(depthLight, 0.08), uwFogCol, clamp(uwFog, 0.0, 0.99));
    }
    o_Color = vec4(clamp(finalRgb, 0.0, 1.0), 1.0);
}
