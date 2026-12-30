#version 460 core

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_FlowVel;
in float v_Depth;
in float v_Foam;
in vec3 v_WaterTint;
in float v_CrestFoam;
in float v_ShoreProx;
in float v_ShorePhase;

layout(binding = 4) uniform sampler2DShadow u_ShadowMap;
uniform mat4 u_LightViewProj;
uniform vec3 u_CameraPos;
uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec4 u_ValleyFogParams;
uniform vec4 u_UnderwaterParams;
uniform vec3 u_SunDir;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientSky;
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

float valueNoise(vec2 p) {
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
    int idx = ((p.y & 3) << 2) | (p.x & 3);
    const float m[16] = float[16](
         0.0,  8.0,  2.0, 10.0,
        12.0,  4.0, 14.0,  6.0,
         3.0, 11.0,  1.0,  9.0,
        15.0,  7.0, 13.0,  5.0
    );
    return (m[idx] + 0.5) / 16.0 - 0.5;
}

float sampleSunShadow(vec3 worldPos, vec3 n, vec3 sunDir) {
    vec3 biasedPos = worldPos + n * 0.18 + sunDir * 0.12;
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
    return mix(1.0, pcf, edgeFade);
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec3 baseN = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    vec3 viewVec = u_CameraPos - v_WorldPos;
    float dist = length(viewVec);
    vec3 viewDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 1.0, 0.0);

    float shadow = sampleSunShadow(v_WorldPos, baseN, sunDir);
    vec2 cloudP = v_WorldPos.xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float cloudC = valueNoise(cloudP) * 0.65 + valueNoise(cloudP * 2.1 + 11.4) * 0.35;
    shadow *= mix(1.0, 0.70, smoothstep(0.56, 0.78, cloudC));

    float speed = length(v_FlowVel);
    bool isWaterfall = (abs(baseN.y) < 0.5);
    vec2 baseCoord = isWaterfall
        ? vec2(v_WorldPos.x + v_WorldPos.z, v_WorldPos.y * 1.4 + u_TimeSec * 7.5)
        : (v_WorldPos.xz - v_FlowVel * u_TimeSec * 0.68);
    vec2 pxCoord = floor(baseCoord * 8.0) / 8.0;
    vec2 pxCoord2 = floor((baseCoord * 1.75 - vec2(u_TimeSec * 0.38, -u_TimeSec * 0.30)) * 8.0) / 8.0;

    float r0 = valueNoise(pxCoord * 1.35);
    float rX = valueNoise((pxCoord + vec2(0.18, 0.0)) * 1.35);
    float rZ = valueNoise((pxCoord + vec2(0.0, 0.18)) * 1.35);
    float ripple2 = valueNoise(pxCoord2 * 2.3);
    float wavePattern = r0 * 0.62 + ripple2 * 0.38;

    // Subtle perturbed wave normal for realistic broken sky reflections & crisp sun glints
    vec3 n = baseN;
    if (!isWaterfall) {
        vec3 rippleOffset = vec3((r0 - rX) * 0.45, 0.0, (r0 - rZ) * 0.45);
        n = normalize(baseN + rippleOffset);
    }

    // Biome-blended realistic river, swamp, glacial lake & ocean absorption
    float depthT = clamp(v_Depth / 6.5, 0.0, 1.0);
    vec3 shallowCol = v_WaterTint;
    vec3 deepCol    = v_WaterTint * vec3(0.32, 0.42, 0.56);
    vec3 bodyCol = mix(shallowCol, deepCol, smoothstep(0.0, 1.0, depthT));
    bodyCol *= mix(0.88, 1.12, wavePattern) * mix(0.50, 1.02, shadow);

    // Physical Schlick Fresnel: transparent straight down, reflective sky/horizon at grazing angles
    float ndotv = max(dot(n, viewDir), 0.0);
    float fresnel = 0.04 + 0.96 * pow(1.0 - ndotv, 4.2);
    // Reflect the actual dynamic sky gradient along the reflected ray!
    vec3 reflDir = reflect(-viewDir, n);
    vec3 skySample = evalSkyGradient(vec3(reflDir.x, abs(reflDir.y), reflDir.z));
    vec3 skyRefl = mix(skySample * 0.66, skySample * 0.96, wavePattern) * mix(0.72, 1.05, shadow);
    vec3 reflCol = mix(bodyCol * (u_AmbientSky * 1.45 + 0.25), skyRefl, clamp(fresnel * 0.88, 0.0, 0.92));

    // Crisp sun specular sparkle on wave crests
    vec3 halfVec = normalize(sunDir + viewDir);
    float spec = pow(max(dot(n, halfVec), 0.0), 96.0) * smoothstep(0.35, 0.80, wavePattern) * shadow;
    reflCol += u_SunColor * spec * 1.15;

    // Warm flickering firelight reflection & shimmer on nearby water surfaces
    int ptCnt = min(u_PointLightCount, 8);
    for (int i = 0; i < ptCnt; ++i) {
        vec3 toL = u_PointLightPosRadius[i].xyz - v_WorldPos;
        float ptDist = length(toL);
        float ptRadius = max(u_PointLightPosRadius[i].w, 0.1);
        if (ptDist < ptRadius) {
            vec3 lDir = toL / max(ptDist, 1e-4);
            float falloff = clamp(1.0 - ptDist / ptRadius, 0.0, 1.0);
            float att = (falloff * falloff) / (1.0 + 0.14 * ptDist * ptDist);
            vec3 ptHalf = normalize(lDir + viewDir);
            float ptSpec = pow(max(dot(n, ptHalf), 0.0), 42.0) * (0.45 + 0.55 * wavePattern);
            float ptDiff = max(dot(n, lDir), 0.0) * 0.55 + 0.20;
            reflCol += u_PointLightColor[i].rgb * (bodyCol * ptDiff * 0.65 + vec3(ptSpec * 0.55)) * att;
        }
    }

    // Natural off-white aerated foam: rapids + ocean whitecaps + 2-3 rhythmic shore swash bands!
    float rapidFoam = clamp((speed - 2.4) / 4.2, 0.0, 0.82) * smoothstep(0.44, 0.80, wavePattern);
    float swashFoam = 0.0;
    if (v_ShoreProx > 0.05 && !isWaterfall) {
        // 2-3 lacy rhythmic foam bands pulsing up onto the beach in shallow water (depth < 4.0m)
        float shallowMask = 1.0 - smoothstep(0.3, 4.2, v_Depth);
        float band1 = smoothstep(0.52, 0.92, sin(v_ShorePhase + wavePattern * 1.6)) * shallowMask;
        float band2 = smoothstep(0.60, 0.94, sin(v_ShorePhase * 2.0 - 0.8 + wavePattern * 2.2)) * (1.0 - smoothstep(0.2, 2.2, v_Depth));
        float edgeWash = (1.0 - smoothstep(0.15, 0.85, v_Depth)) * smoothstep(0.28, 0.72, wavePattern);
        swashFoam = clamp(max(max(band1 * 0.78, band2 * 0.65), edgeWash * 0.82) * v_ShoreProx, 0.0, 0.92);
    }
    float whitecapFoam = v_CrestFoam * smoothstep(0.34, 0.78, wavePattern);
    float totalFoam = clamp(max(max(v_Foam * smoothstep(0.30, 0.74, wavePattern), rapidFoam), max(whitecapFoam, swashFoam)), 0.0, 1.0);
    if (isWaterfall) {
        totalFoam = max(totalFoam, smoothstep(0.18, 0.66, wavePattern) * 0.90);
    }
    float dither = bayer4(ivec2(gl_FragCoord.xy * 0.5));
    float qFoam = step(0.44, totalFoam + dither * 0.24);
    vec3 foamCol = vec3(0.86, 0.88, 0.89) * (u_AmbientSky * 1.1 + u_SunColor * 0.35) * mix(0.65, 1.05, shadow);
    vec3 lit = mix(reflCol, foamCol, qFoam * 0.86);
    lit = filmicTone(lit * 1.05);

    vec3 rayDir = -viewDir;
    vec3 skyCol = evalSkyGradient(rayDir);
    float hCam = max(u_CameraPos.y - u_ValleyFogParams.y, -18.0);
    float hFrag = max(v_WorldPos.y - u_ValleyFogParams.y, -18.0);
    float dh = hFrag - hCam;
    float hf = u_ValleyFogParams.z;
    float hInt = (abs(dh) > 0.01) ? (exp(-hCam * hf) - exp(-hFrag * hf)) / (dh * hf) : exp(-hCam * hf);
    vec2 mistUv = v_WorldPos.xz * 0.0085 + vec2(u_TimeSec * 0.009, u_TimeSec * 0.005);
    float mistPatch = valueNoise(mistUv) * 0.65 + valueNoise(mistUv * 2.15 + 7.3) * 0.35;
    float valleyFog = clamp(1.0 - exp(-dist * u_ValleyFogParams.x * hInt * mix(0.45, 1.45, smoothstep(0.28, 0.78, mistPatch))), 0.0, 0.86);
    float sunScatter = pow(max(dot(rayDir, sunDir), 0.0), 5.0) * u_ValleyFogParams.w;
    vec3 mistCol = mix(skyCol, u_SunColor * 0.85 + skyCol * 0.35, clamp(sunScatter, 0.0, 0.72));

    vec3 withMist = mix(lit, mistCol, valleyFog);
    float fog = clamp((dist - u_FogStart) / max(u_FogEnd - u_FogStart, 1.0), 0.0, 1.0);
    vec3 finalCol = mix(withMist, skyCol, fog * fog);

    // Looking UP at the water surface from underneath -> luminous Snell's Window + total internal reflection!
    if (u_UnderwaterParams.x > 0.005 && !isWaterfall) {
        float upDot = clamp(-viewDir.y, 0.0, 1.0); // > 0 when looking up toward surface
        float snell = smoothstep(0.18, 0.72, upDot);
        float dayFac = clamp(sunDir.y * 2.2 + 0.35, 0.08, 1.0);
        float depthLight = mix(0.05, 1.0, exp(-u_UnderwaterParams.x * 0.015)) * dayFac;
        vec3 upSky = evalSkyGradient(vec3(-viewDir.x, max(-viewDir.y, 0.05), -viewDir.z));
        vec3 uwTint = u_UnderwaterParams.yzw;
        vec3 tirCol = uwTint * (0.35 + 1.15 * depthLight);
        vec3 snellCol = mix(tirCol, upSky * (0.72 + 0.28 * wavePattern) + u_SunColor * (spec * 0.55), snell * depthLight);
        float uwFog = 1.0 - exp(-dist * 0.036);
        vec3 uwFogCol = uwTint * (0.28 + 1.35 * depthLight) + vec3(0.005, 0.014, 0.028);
        o_Color = vec4(mix(snellCol, uwFogCol, clamp(uwFog, 0.0, 0.96)), mix(0.72, 0.42, snell));
        return;
    }

    // Clearer in the shallows so riverbed stones/sand show through; opaque at grazing angles & deep water
    float baseAlpha = mix(0.38, 0.86, smoothstep(0.0, 1.0, depthT));
    float alpha = clamp(max(baseAlpha, fresnel * 0.85), 0.35, 0.94);
    alpha = mix(alpha, 0.95, qFoam);
    o_Color = vec4(finalCol, alpha);
}
