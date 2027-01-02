#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

layout(location = 0) in vec3 v_WorldPos;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec2 v_Uv;
layout(location = 3) in float v_Layer;
layout(location = 4) in float v_Biolum;

layout(set = 1, binding = 3) uniform sampler2DArray u_FishArray;
layout(set = 1, binding = 4) uniform sampler2DShadow u_ShadowMap;


layout(location = 0) out vec4 o_Color;

vec3 evalSkyGradient(vec3 viewDir) {
    float t = clamp(viewDir.y * 0.5 + 0.5, 0.0, 1.0);
    if (t <= u_SkyStopPos.x) return vkSkyStop(0);
    if (t <= u_SkyStopPos.y) return mix(vkSkyStop(0), vkSkyStop(1), (t - u_SkyStopPos.x) / max(u_SkyStopPos.y - u_SkyStopPos.x, 1e-5));
    if (t <= u_SkyStopPos.z) return mix(vkSkyStop(1), vkSkyStop(2), (t - u_SkyStopPos.y) / max(u_SkyStopPos.z - u_SkyStopPos.y, 1e-5));
    if (t <= u_SkyStopPos.w) return mix(vkSkyStop(2), vkSkyStop(3), (t - u_SkyStopPos.z) / max(u_SkyStopPos.w - u_SkyStopPos.z, 1e-5));
    return vkSkyStop(3);
}

float sampleSunShadow(vec3 worldPos, vec3 sunDir) {
    vec3 biasedPos = worldPos + vec3(0.0, 0.14, 0.0) + sunDir * 0.10;
    vec4 ls = u_LightViewProj * vec4(biasedPos, 1.0);
    vec3 proj = vkShadowProject(ls);
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z < 0.0 || proj.z > 1.0) {
        return 1.0;
    }
    float pcf = texture(u_ShadowMap, vec3(proj.xy, proj.z));
    vec2 edge = abs(proj.xy * 2.0 - 1.0);
    float edgeFade = 1.0 - smoothstep(0.84, 0.99, max(edge.x, edge.y));
    return mix(1.0, max(pcf, 0.28), edgeFade);
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec4 tex = texture(u_FishArray, vec3(v_Uv, floor(v_Layer + 0.5)));
    if (tex.a < 0.5) {
        discard;
    }

    vec3 n = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);
    vec3 viewDir = viewVec / max(dist, 1e-4);

    // Subtle animated underwater sun-caustic shimmer across fish backs!
    float caust1 = sin(v_WorldPos.x * 2.4 + u_TimeSec * 2.1) * cos(v_WorldPos.z * 2.1 - u_TimeSec * 1.7);
    float caust2 = sin((v_WorldPos.x - v_WorldPos.z) * 1.8 - u_TimeSec * 1.5);
    float caustic = (0.5 + 0.5 * (caust1 * 0.6 + caust2 * 0.4)) * max(n.y, 0.0) * 0.26;

    float nDotL = max(dot(n, sunDir), 0.0);
    float sunVis = sampleSunShadow(v_WorldPos, sunDir);
    vec3 hemiAmb = mix(u_AmbientGround * 1.15, u_AmbientSky * 1.05, n.y * 0.5 + 0.5);

    // Subtle silvery scale specular glint when turning in sunlight
    vec3 halfV = normalize(sunDir - viewDir);
    float spec = pow(max(dot(n, halfV), 0.0), 22.0) * 0.34 * sunVis;

    vec3 lit = tex.rgb * (hemiAmb + u_SunColor * (nDotL * sunVis * 0.92 + caustic * sunVis))
             + u_SunColor * spec;

    // Soft cyan photophore bioluminescence for deep-sea Abyssal Lanternfish!
    if (v_Biolum > 0.5) {
        float cyanSpot = smoothstep(0.62, 0.90, tex.b) * smoothstep(0.48, 0.85, tex.g);
        float pulse = 0.85 + 0.25 * sin(u_TimeSec * 3.1 + v_WorldPos.x * 0.7 + v_WorldPos.z * 0.7);
        lit += vec3(0.22, 0.95, 1.00) * cyanSpot * (1.35 * pulse);
    }

    // Local point lights (torches/campfires near shore)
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

    // Distance fog + Underwater clarity haze (when camera is submerged!)
    float fogFactor = smoothstep(u_FogStart, u_FogEnd, dist);
    vec3 fogCol = evalSkyGradient(viewDir);
    vec3 finalCol = mix(lit, fogCol, fogFactor * 0.72);

    if (u_UnderwaterParams.x > 0.001) {
        float uwDensity = 0.055 + clamp(u_UnderwaterParams.x * 0.004, 0.0, 0.035);
        float uwFog = 1.0 - exp(-dist * uwDensity);
        vec3 uwTint = u_UnderwaterParams.yzw * (0.45 + 0.55 * clamp(u_SunDir.y * 1.8 + 0.25, 0.12, 1.0));
        finalCol = mix(finalCol, uwTint, clamp(uwFog, 0.0, 0.92));
    }

    o_Color = vec4(filmicTone(finalCol), 1.0);
}
