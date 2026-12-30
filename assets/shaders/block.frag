#version 460 core

// PURE OPAQUE TERRAIN SHADER (ZERO discard -> 100% Hardware Early-Z & Hi-Z enabled!)
in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_Uv;
in vec3 v_BiomeColor;
in float v_TintMode;
in float v_Ao;

layout(binding = 0) uniform sampler2D u_BlockAtlas;
layout(binding = 4) uniform sampler2DShadow u_ShadowMap;
uniform mat4 u_LightViewProj;
uniform vec3 u_SunDir;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientGround;
uniform vec3 u_AmbientSky;
uniform vec3 u_CameraPos;
uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec4 u_ValleyFogParams;
uniform vec4 u_UnderwaterParams;
uniform float u_TimeSec;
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

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float valueNoise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float sampleSunShadow(vec3 worldPos, vec3 n, vec3 sunDir) {
    vec3 biasedPos = worldPos + n * 0.14 + sunDir * 0.08;
    vec4 ls = u_LightViewProj * vec4(biasedPos, 1.0);
    vec3 proj = ls.xyz / ls.w;
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) {
        return 1.0;
    }
    vec2 texel = 1.0 / vec2(textureSize(u_ShadowMap, 0));
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            sum += texture(u_ShadowMap, vec3(proj.xy + vec2(x, y) * texel * 1.25, proj.z));
        }
    }
    vec2 edge = abs(proj.xy * 2.0 - 1.0);
    float edgeFade = 1.0 - smoothstep(0.84, 0.99, max(edge.x, edge.y));
    return mix(1.0, sum / 9.0, edgeFade);
}

float sampleCloudShadow(vec2 xz) {
    vec2 p = xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float c = valueNoise2D(p) * 0.65 + valueNoise2D(p * 2.1 + 11.4) * 0.35;
    return mix(1.0, 0.72, smoothstep(0.56, 0.78, c));
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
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
    vec3 albedo = texture(u_BlockAtlas, v_Uv).rgb;
    if (v_TintMode > 1.5) {
        vec4 overlay = texture(u_BlockAtlas, v_Uv + vec2(1.0 / 44.0, 0.0));
        albedo = mix(albedo, overlay.rgb * v_BiomeColor, overlay.a);
    } else if (v_TintMode > 0.5) {
        albedo *= v_BiomeColor;
    }

    vec2 macroCoord = floor(v_WorldPos.xz * 4.0) / 4.0;
    float macroPatch = valueNoise2D(macroCoord * 0.14) * 0.65 + valueNoise2D(macroCoord * 0.42 + 17.3) * 0.35;
    albedo *= mix(0.89, 1.11, macroPatch);

    vec3 n = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    float ndotl = max(dot(n, sunDir), 0.0);
    float shadow = (ndotl > 0.01) ? sampleSunShadow(v_WorldPos, n, sunDir) : 0.0;
    float cloud = sampleCloudShadow(v_WorldPos.xz);
    float directVis = shadow * cloud;

    float hemi = n.y * 0.5 + 0.5;
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
    vec3 sunLight = u_SunColor * (ndotl * directVis * 1.12);
    vec3 fillBounce = u_AmbientGround * max(dot(n, -sunDir), 0.0) * 0.42;
    vec3 pointLight = evalPointLights(v_WorldPos, n, 0.28);

    vec3 lit = filmicTone(albedo * ((ambient + sunLight + fillBounce) * v_Ao + pointLight * mix(0.55, 1.0, v_Ao)) * 1.06);

    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);
    vec3 rayDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 0.0, 1.0);
    vec3 skyCol = evalSkyGradient(rayDir);

    // Dynamic exponential valley & moisture mist + drifting wispy patches + golden sun in-scattering
    float hCam = max(u_CameraPos.y - u_ValleyFogParams.y, -18.0);
    float hFrag = max(v_WorldPos.y - u_ValleyFogParams.y, -18.0);
    float dh = hFrag - hCam;
    float hf = u_ValleyFogParams.z;
    float hInt = (abs(dh) > 0.01) ? (exp(-hCam * hf) - exp(-hFrag * hf)) / (dh * hf) : exp(-hCam * hf);
    vec2 mistUv = v_WorldPos.xz * 0.0085 + vec2(u_TimeSec * 0.009, u_TimeSec * 0.005);
    float mistPatch = valueNoise2D(mistUv) * 0.65 + valueNoise2D(mistUv * 2.15 + 7.3) * 0.35;
    float valleyFog = clamp(1.0 - exp(-dist * u_ValleyFogParams.x * hInt * mix(0.45, 1.45, smoothstep(0.28, 0.78, mistPatch))), 0.0, 0.86);
    float sunScatter = pow(max(dot(rayDir, sunDir), 0.0), 5.0) * u_ValleyFogParams.w;
    vec3 mistCol = mix(skyCol, u_SunColor * 0.85 + skyCol * 0.35, clamp(sunScatter, 0.0, 0.72));

    vec3 withMist = mix(lit, mistCol, valleyFog);
    float fog = clamp((dist - u_FogStart) / max(u_FogEnd - u_FogStart, 1.0), 0.0, 1.0);
    vec3 finalCol = mix(withMist, skyCol, fog * fog);

    // Physical Underwater Vision: caustics in shallows, Beer-Lambert depth darkening & dense underwater fog!
    float subDepth = u_UnderwaterParams.x;
    if (subDepth > 0.005) {
        float dayFac = clamp(u_SunDir.y * 2.2 + 0.35, 0.08, 1.0);
        float depthLight = mix(0.045, 1.0, exp(-subDepth * 0.015)) * dayFac;
        // Shimmering sunlight caustics on upward-facing seabed surfaces (< 38m deep)
        if (subDepth < 38.0 && n.y > 0.15) {
            vec2 cUv1 = v_WorldPos.xz * 0.38 + vec2(u_TimeSec * 0.42, u_TimeSec * 0.28);
            vec2 cUv2 = v_WorldPos.xz * 0.54 - vec2(u_TimeSec * 0.31, -u_TimeSec * 0.37);
            float c1 = valueNoise2D(cUv1);
            float c2 = valueNoise2D(cUv2);
            float caustic = pow(clamp(1.0 - abs(c1 - c2) * 3.2, 0.0, 1.0), 3.0);
            float shallowFade = 1.0 - smoothstep(4.0, 38.0, subDepth);
            lit += u_SunColor * (caustic * shallowFade * n.y * 0.48 * dayFac);
        }
        vec3 uwTint = u_UnderwaterParams.yzw;
        vec3 uwFogCol = uwTint * (0.28 + 1.35 * depthLight) + vec3(0.005, 0.014, 0.028);
        float uwDensity = mix(0.032, 0.056, smoothstep(10.0, 180.0, subDepth));
        float uwFog = 1.0 - exp(-dist * uwDensity);
        vec3 uwLit = lit * mix(vec3(1.0), uwTint * 2.2 + vec3(0.18), 0.45) * max(depthLight, 0.06);
        finalCol = mix(uwLit, uwFogCol, clamp(uwFog, 0.0, 0.99));
    }
    o_Color = vec4(finalCol, 1.0);
}
