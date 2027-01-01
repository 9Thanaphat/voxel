#version 460 core

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_Uv;
in float v_Layer;

layout(binding = 3) uniform sampler2DArray u_BirdArray;
layout(binding = 4) uniform sampler2DShadow u_ShadowMap;

uniform mat4 u_LightViewProj;
uniform vec3 u_CameraPos;
uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec4 u_ValleyFogParams;
uniform vec4 u_UnderwaterParams;
uniform vec3 u_SunDir;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientGround;
uniform vec3 u_AmbientSky;
uniform float u_NightVis;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform int u_PointLightCount;
uniform vec4 u_PointLightPosRadius[8];
uniform vec4 u_PointLightColor[8];

out vec4 o_Color;

vec3 evalSkyGradient(vec3 viewDir) {
    float t = clamp(viewDir.y * 0.5 + 0.5, 0.0, 1.0);
    if (t <= u_SkyStopPos.x) return u_SkyStops[0];
    if (t <= u_SkyStopPos.y) return mix(u_SkyStops[0], u_SkyStops[1], (t - u_SkyStopPos.x) / max(u_SkyStopPos.y - u_SkyStopPos.x, 1e-5));
    if (t <= u_SkyStopPos.z) return mix(u_SkyStops[1], u_SkyStops[2], (t - u_SkyStopPos.y) / max(u_SkyStopPos.z - u_SkyStopPos.y, 1e-5));
    if (t <= u_SkyStopPos.w) return mix(u_SkyStops[2], u_SkyStops[3], (t - u_SkyStopPos.z) / max(u_SkyStopPos.w - u_SkyStopPos.z, 1e-5));
    return u_SkyStops[3];
}

float sampleSunShadow(vec3 worldPos, vec3 sunDir) {
    vec3 biasedPos = worldPos + vec3(0.0, 0.14, 0.0) + sunDir * 0.10;
    vec4 ls = u_LightViewProj * vec4(biasedPos, 1.0);
    vec3 proj = ls.xyz / ls.w;
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) {
        return 1.0;
    }
    float pcf = texture(u_ShadowMap, vec3(proj.xy, proj.z));
    vec2 edge = abs(proj.xy * 2.0 - 1.0);
    float edgeFade = 1.0 - smoothstep(0.84, 0.99, max(edge.x, edge.y));
    return mix(1.0, max(pcf, 0.34), edgeFade);
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    float layerIdx = floor(v_Layer + 0.5);
    vec4 tex = texture(u_BirdArray, vec3(v_Uv, layerIdx));
    if (tex.a < 0.5) {
        discard;
    }

    vec3 n = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);
    vec3 viewDir = viewVec / max(dist, 1e-4);

    float nDotL = max(dot(n, sunDir), 0.0);
    float sunVis = sampleSunShadow(v_WorldPos, sunDir);
    vec3 hemiAmb = mix(u_AmbientGround * 1.12, u_AmbientSky * 1.08, n.y * 0.5 + 0.5);

    // Subtle soft feather sheen rim in sunlight
    float rim = pow(1.0 - max(dot(n, -viewDir), 0.0), 3.0) * 0.14 * sunVis;
    vec3 lit = tex.rgb * (hemiAmb + u_SunColor * (nDotL * sunVis * 0.94 + rim));

    // Great Horned Owl (layer 11): subtle warm amber eye gleam at dusk/night!
    if (layerIdx > 10.5 && u_NightVis > 0.25) {
        float amberEye = smoothstep(0.88, 0.98, tex.r) * smoothstep(0.66, 0.85, tex.g) * (1.0 - smoothstep(0.25, 0.45, tex.b));
        lit += vec3(1.0, 0.78, 0.16) * amberEye * (1.15 * u_NightVis);
    }

    // Local point lights (campfires/torches)
    int cnt = min(u_PointLightCount, 8);
    for (int i = 0; i < cnt; ++i) {
        vec3 toL = u_PointLightPosRadius[i].xyz - v_WorldPos;
        float dL = length(toL);
        float rL = max(u_PointLightPosRadius[i].w, 0.1);
        if (dL < rL) {
            float f = clamp(1.0 - dL / rL, 0.0, 1.0);
            lit += tex.rgb * u_PointLightColor[i].rgb * ((f * f) / (1.0 + 0.16 * dL * dL));
        }
    }

    // Distance atmospheric fog (so distant soaring eagles fade gracefully into horizon haze!)
    float fogFactor = smoothstep(u_FogStart, u_FogEnd, dist);
    vec3 fogCol = evalSkyGradient(viewDir);
    vec3 finalCol = mix(lit, fogCol, fogFactor * 0.82);

    if (u_UnderwaterParams.x > 0.001) {
        float uwDensity = 0.055 + clamp(u_UnderwaterParams.x * 0.004, 0.0, 0.035);
        float uwFog = 1.0 - exp(-dist * uwDensity);
        vec3 uwTint = u_UnderwaterParams.yzw * (0.45 + 0.55 * clamp(u_SunDir.y * 1.8 + 0.25, 0.12, 1.0));
        finalCol = mix(finalCol, uwTint, clamp(uwFog, 0.0, 0.92));
    }

    o_Color = vec4(filmicTone(finalCol), 1.0);
}
