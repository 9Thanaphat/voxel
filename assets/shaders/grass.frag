#version 460 core

in vec3 v_WorldPos;
in vec2 v_Uv;
in vec3 v_Tint;
in float v_Shade;
in float v_Layer;
in float v_TipFactor;
in float v_Glow;
in float v_IsLand;

layout(binding = 3) uniform sampler2DArray u_GrassArray;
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
uniform float u_TimeSec;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform vec4 u_PlayerBendPos; // xyz = player waist world pos, w = bend radius (m)
uniform vec4 u_SeasonParams;  // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost
uniform vec4 u_SeasonWeights; // x=springW, y=summerW, z=autumnW, w=winterW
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

float bayer4(ivec2 p) {
    int x = p.x & 3;
    int y = p.y & 3;
    int idx = (y << 2) | x;
    const float m[16] = float[16](
         0.0,  8.0,  2.0, 10.0,
        12.0,  4.0, 14.0,  6.0,
         3.0, 11.0,  1.0,  9.0,
        15.0,  7.0, 13.0,  5.0
    );
    return (m[idx] + 0.5) / 16.0 - 0.5;
}

float sampleSunShadow(vec3 worldPos, vec3 sunDir) {
    vec3 biasedPos = worldPos + vec3(0.0, 0.20, 0.0) + sunDir * 0.12;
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
    float pcf = sum / 9.0;
    vec2 edge = abs(proj.xy * 2.0 - 1.0);
    float edgeFade = 1.0 - smoothstep(0.84, 0.99, max(edge.x, edge.y));
    // Slight self-shadow lift so grass tufts cast crisp shadows on ground without blacking out themselves
    return mix(1.0, max(pcf, 0.18), edgeFade);
}

float sampleCloudShadow(vec2 xz) {
    vec2 p = xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float c = valueNoise2D(p) * 0.65 + valueNoise2D(p * 2.1 + 11.4) * 0.35;
    return mix(1.0, 0.72, smoothstep(0.56, 0.78, c));
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 evalPointLightsGrass(vec3 worldPos) {
    vec3 total = vec3(0.0);
    int cnt = min(u_PointLightCount, 8);
    for (int i = 0; i < cnt; ++i) {
        vec3 toL = u_PointLightPosRadius[i].xyz - worldPos;
        float dist = length(toL);
        float radius = max(u_PointLightPosRadius[i].w, 0.1);
        if (dist < radius) {
            float falloff = clamp(1.0 - dist / radius, 0.0, 1.0);
            float att = (falloff * falloff) / (1.0 + 0.14 * dist * dist);
            total += u_PointLightColor[i].rgb * (0.85 * att);
        }
    }
    return total;
}

void main() {
    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);

    // Camera-proximity & TPS line-of-sight see-through fade when standing inside tall bushes/cattails!
    float bushOpacity = smoothstep(0.32, 1.45, dist);
    if (u_PlayerBendPos.w > 0.05) {
        vec3 targetPos = u_PlayerBendPos.xyz + vec3(0.0, 0.30, 0.0);
        vec3 camToPlayer = targetPos - u_CameraPos;
        float camToPlayerDist = length(camToPlayer);
        if (camToPlayerDist > 1.25 && dist < camToPlayerDist + 0.25) {
            vec3 segDir = camToPlayer / camToPlayerDist;
            float proj = dot(viewVec, segDir);
            if (proj > 0.0 && proj < camToPlayerDist + 0.15) {
                float perpDist = length(viewVec - segDir * proj);
                float losOpacity = mix(0.22, 1.0, smoothstep(0.25, 0.90, perpDist));
                bushOpacity = min(bushOpacity, losOpacity);
            }
        }
    }
    if (bushOpacity < 0.99) {
        float ditherThresh = bayer4(ivec2(gl_FragCoord.xy)) + 0.5;
        if (bushOpacity <= ditherThresh) {
            discard;
        }
    }

    ivec2 px = ivec2(floor(v_Uv.x * 16.0), floor((1.0 - v_Uv.y) * 32.0));
    vec2 ps1Uv = vec2((float(px.x) + 0.5) / 16.0, (float(px.y) + 0.5) / 32.0);
    vec4 texel = texture(u_GrassArray, vec3(ps1Uv, v_Layer));
    if (texel.a < 0.45) {
        discard;
    }

    float dither = bayer4(px);
    float lum = clamp(floor(clamp(texel.r + dither * 0.16, 0.0, 1.0) * 4.0 + 0.5) / 4.0, 0.25, 1.0);
    // Hybrid tinting: grayscale stems/blades inherit biome grass tint, while colored accents
    // (brown cattail heads, golden reed plumes, wildflowers) preserve their natural RGB hue!
    float sat = max(texel.r, max(texel.g, texel.b)) - min(texel.r, min(texel.g, texel.b));
    float colorMask = smoothstep(0.04, 0.14, sat);
    vec3 seasonTint = v_Tint;
    if (v_IsLand > 0.5) {
        // Spring fresh emerald, Autumn warm golden-hay, Winter frosty straw-silver
        seasonTint = mix(seasonTint, seasonTint * vec3(0.98, 1.10, 0.90) + vec3(0.01, 0.03, 0.0), u_SeasonWeights.x * 0.35);
        vec3 autGrass = vec3(seasonTint.r * 1.28 + 0.08, seasonTint.g * 0.94 + 0.02, seasonTint.b * 0.56);
        seasonTint = mix(seasonTint, autGrass, u_SeasonParams.y * 0.65);
        vec3 dryWinter = vec3(seasonTint.r * 0.92 + 0.12, seasonTint.g * 0.84 + 0.12, seasonTint.b * 0.80 + 0.10);
        vec3 frostTip = mix(dryWinter, vec3(0.84, 0.88, 0.92), 0.30 + 0.45 * v_TipFactor);
        seasonTint = mix(seasonTint, frostTip, u_SeasonParams.w * 0.78);
    }
    vec3 tintedStem = seasonTint * lum;
    vec3 rawAccent = texel.rgb * ((v_Layer >= 31.5) ? v_Tint : vec3(1.0)) * (0.94 + dither * 0.12);
    float rootAo = mix(0.52, 1.10, smoothstep(0.0, 0.85, v_TipFactor));
    vec3 baseCol = mix(tintedStem, rawAccent, colorMask) * rootAo * v_Shade;

    vec3 sunDir = normalize(u_SunDir);
    float shadow = sampleSunShadow(v_WorldPos, sunDir);
    float cloud = sampleCloudShadow(v_WorldPos.xz);
    float directVis = shadow * cloud;

    float sunTerm = clamp(0.45 + 0.55 * max(sunDir.y, 0.0), 0.35, 1.0);
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, 0.65);
    vec3 sunLight = u_SunColor * (0.98 * sunTerm * directVis);
    vec3 pointLight = evalPointLightsGrass(v_WorldPos);
    vec3 lit = baseCol * (ambient + sunLight + pointLight);
    if (v_Glow > 0.5) {
        float pulse = 0.72 + 0.28 * sin(u_TimeSec * 1.9 + v_WorldPos.x * 0.65 + v_WorldPos.z * 0.55);
        lit += texel.rgb * (0.58 * pulse * (0.45 + 0.55 * v_TipFactor));
    }

    vec3 rayDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 0.0, 1.0);
    if (dist > 0.001) {
        float backlit = pow(max(dot(rayDir, sunDir), 0.0), 3.0) * directVis;
        lit += baseCol * u_SunColor * backlit * (0.36 * v_TipFactor);
    }
    lit = filmicTone(lit * 1.06);

    vec3 skyCol = evalSkyGradient(rayDir);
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
    float subDepth = u_UnderwaterParams.x;
    if (subDepth > 0.005) {
        float dayFac = clamp(u_SunDir.y * 2.2 + 0.35, 0.08, 1.0);
        float depthLight = mix(0.045, 1.0, exp(-subDepth * 0.015)) * dayFac;
        vec3 uwTint = u_UnderwaterParams.yzw;
        vec3 uwFogCol = uwTint * (0.28 + 1.35 * depthLight) + vec3(0.005, 0.014, 0.028);
        float uwDensity = mix(0.032, 0.056, smoothstep(10.0, 180.0, subDepth));
        float uwFog = 1.0 - exp(-dist * uwDensity);
        vec3 uwLit = lit * max(depthLight, 0.08);
        if (v_Glow > 0.5) {
            float pulse = 0.74 + 0.26 * sin(u_TimeSec * 1.9 + v_WorldPos.x * 0.65 + v_WorldPos.z * 0.55);
            uwLit += texel.rgb * (0.72 * pulse * (0.40 + 0.60 * v_TipFactor));
        }
        finalCol = mix(uwLit, uwFogCol, clamp(uwFog, 0.0, 0.985));
    }
    o_Color = vec4(finalCol, 1.0);
}
