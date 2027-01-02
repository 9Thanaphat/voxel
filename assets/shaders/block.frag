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
uniform vec4 u_SeasonParams;  // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost
uniform vec4 u_SeasonWeights; // x=springW, y=summerW, z=autumnW, w=winterW
uniform vec4 u_WeatherParams; // x=cloudCover, y=precipIntensity, z=wetness, w=thunderFlash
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
    vec3 seasonBiomeCol = v_BiomeColor;
    if (v_TintMode > 0.5) {
        // Real-time seasonal grass-ground coloration synced with grass.frag (zero chunk re-meshing!)
        seasonBiomeCol = mix(seasonBiomeCol, seasonBiomeCol * vec3(0.98, 1.09, 0.91) + vec3(0.01, 0.02, 0.0), u_SeasonWeights.x * 0.32);
        vec3 autGround = vec3(seasonBiomeCol.r * 1.24 + 0.07, seasonBiomeCol.g * 0.93 + 0.02, seasonBiomeCol.b * 0.58);
        seasonBiomeCol = mix(seasonBiomeCol, autGround, u_SeasonParams.y * 0.60);
        vec3 winGround = mix(seasonBiomeCol * vec3(0.84, 0.82, 0.78) + vec3(0.10, 0.11, 0.12), vec3(0.85, 0.89, 0.93), 0.38);
        seasonBiomeCol = mix(seasonBiomeCol, winGround, u_SeasonParams.w * 0.72);
    }
    if (v_TintMode > 1.5) {
        vec4 overlay = texture(u_BlockAtlas, v_Uv + vec2(1.0 / 60.0, 0.0));
        albedo = mix(albedo, overlay.rgb * seasonBiomeCol, overlay.a);
    } else if (v_TintMode > 0.5) {
        albedo *= seasonBiomeCol;
    }

    vec2 macroCoord = floor(v_WorldPos.xz * 4.0) / 4.0;
    float macroPatch = valueNoise2D(macroCoord * 0.14) * 0.65 + valueNoise2D(macroCoord * 0.42 + 17.3) * 0.35;
    albedo *= mix(0.89, 1.11, macroPatch);

    vec3 n = normalize(v_Normal);
    // Organic winter snow & frost blanket creeping over grass-tinted tops (never covers hot sandy deserts!)
    if (v_TintMode > 0.5 && v_TintMode < 1.5 && u_SeasonParams.w > 0.04 && n.y > 0.65 && v_WorldPos.y > 1.0) {
        float frostNoise = valueNoise2D(v_WorldPos.xz * 0.08) * 0.65 + valueNoise2D(v_WorldPos.xz * 0.28 + 13.7) * 0.35;
        float snowCover = smoothstep(0.18, 0.78, u_SeasonParams.w * 1.15 - (1.0 - frostNoise) * 0.48);
        albedo = mix(albedo, vec3(0.88, 0.91, 0.95) * mix(0.94, 1.04, macroPatch), snowCover * 0.86);
    }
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

    // Glistening wet beach sand in the sea-level coastal swash zone (darkens damp sand + soft wet sky/sun sheen!)
    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);
    vec3 rayDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 0.0, 1.0);
    vec3 wetSpec = vec3(0.0);
    if (n.y > 0.65 && v_WorldPos.y > -0.30 && v_WorldPos.y < 1.65) {
        vec2 wUv = mod(v_WorldPos.xz, 256.0);
        float tideNoise = valueNoise2D(wUv * 0.18) * 0.34 + valueNoise2D(wUv * 0.52 + 7.1) * 0.14;
        float wetBand = (1.0 - smoothstep(0.45, 1.30 + tideNoise, v_WorldPos.y)) *
                        smoothstep(-0.30, 0.12, v_WorldPos.y);
        float nonGrass = 1.0 - smoothstep(1.03, 1.13, albedo.g / max(albedo.r, 0.001));
        float wetSand = wetBand * nonGrass;
        if (wetSand > 0.01) {
            albedo *= mix(1.0, 0.66, wetSand * 0.90);
            vec3 viewDir = -rayDir;
            vec3 halfVec = normalize(sunDir + viewDir);
            float ndoth = max(dot(n, halfVec), 0.0);
            float fres = pow(1.0 - max(dot(n, viewDir), 0.0), 4.0);
            wetSpec = (u_SunColor * pow(ndoth, 46.0) * directVis * 0.42 + u_AmbientSky * fres * 0.22) * wetSand;
        }
    }

    // Rain-dampened outdoor surfaces (darkens stone/wood/soil + soft sky Fresnel sheen, preserves bright snow!)
    float rainWet = clamp(u_WeatherParams.z, 0.0, 1.0);
    if (rainWet > 0.02 && n.y > 0.35) {
        float lum = dot(albedo, vec3(0.299, 0.587, 0.114));
        float nonSnow = 1.0 - smoothstep(0.76, 0.88, lum);
        float puddleNoise = valueNoise2D(mod(v_WorldPos.xz, 256.0) * 0.32);
        float dampW = rainWet * nonSnow * smoothstep(0.35, 0.80, n.y) * mix(0.65, 1.0, puddleNoise);
        albedo *= mix(1.0, 0.78, dampW);
        vec3 viewDir = -rayDir;
        float fres = pow(1.0 - max(dot(n, viewDir), 0.0), 4.0);
        vec3 halfVec = normalize(sunDir + viewDir);
        float ndoth = max(dot(n, halfVec), 0.0);
        wetSpec += (u_AmbientSky * fres * 0.26 + u_SunColor * pow(ndoth, 40.0) * directVis * 0.24) * dampW;
    }

    vec3 lit = filmicTone((albedo * ((ambient + sunLight + fillBounce) * v_Ao + pointLight * mix(0.55, 1.0, v_Ao)) + wetSpec) * 1.06);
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
