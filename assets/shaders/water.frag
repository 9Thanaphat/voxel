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
in float v_WaveHeight;
in float v_SwashDepth;
in float v_CrestGlow;
in vec2 v_ShoreDir;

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
uniform vec4 u_PlayerWaterRing; // xyz = player world pos, w = collar intensity [0..1]
uniform int u_WaterRippleCount;
uniform vec4 u_WaterRipples[12]; // xy = worldXZ, z = spawnTimeSec, w = strength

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
    // Integer-grid safe hash (zero float moiré / swirling contour artifacts even at X/Z = 100,000m!)
    p = mod(p, 256.0);
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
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

float evalFluidHeight(vec2 p, float t) {
    // Gentle, precision-safe 3D micro-capillary detail layered over the real 3D Gerstner mesh waves.
    // Wrapped to [0, 128) so detail stays razor-clean at any world coordinate (no swirling contour rings!).
    vec2 wp = mod(p, 128.0);
    float tt = mod(t, 256.0);
    float h = 0.0;
    h += valueNoise(wp * 0.65 + vec2( tt * 0.14,  tt * 0.09)) * 0.56;
    vec2 p1 = vec2(wp.x * 0.80 - wp.y * 0.60, wp.x * 0.60 + wp.y * 0.80);
    h += valueNoise(p1 * 1.45 + vec2(-tt * 0.22,  tt * 0.17)) * 0.30;
    vec2 p2 = vec2(wp.x * 0.50 + wp.y * 0.866, -wp.x * 0.866 + wp.y * 0.50);
    h += valueNoise(p2 * 2.85 + vec2( tt * 0.30, -tt * 0.24)) * 0.14;
    return h;
}

void main() {
    vec3 baseN = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    vec3 viewVec = u_CameraPos - v_WorldPos;
    float dist = length(viewVec);
    vec3 viewDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 1.0, 0.0);

    float shadow = sampleSunShadow(v_WorldPos, baseN, sunDir);
    vec2 cloudP = mod(v_WorldPos.xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006), 256.0);
    float cloudC = valueNoise(cloudP) * 0.65 + valueNoise(cloudP * 2.1 + 11.4) * 0.35;
    shadow *= mix(1.0, 0.70, smoothstep(0.56, 0.78, cloudC));

    float speed = length(v_FlowVel);
    bool isWaterfall = (abs(baseN.y) < 0.5);

    float wavePattern = 0.5;
    vec3 n = baseN;
    if (isWaterfall) {
        vec2 wfCoord = mod(vec2((v_WorldPos.x + v_WorldPos.z) * 1.35, v_WorldPos.y * 1.55 + u_TimeSec * 5.2), 256.0);
        wavePattern = valueNoise(wfCoord) * 0.60 + valueNoise(wfCoord * 2.3 + vec2(4.1, mod(u_TimeSec * 2.6, 256.0))) * 0.40;
    } else {
        // Calm dual-phase river flow advection + subtle micro-capillary detail over the true 3D Gerstner surface
        const float kFlowCycle = 4.6;
        float ph0 = fract(u_TimeSec / kFlowCycle);
        float ph1 = fract(u_TimeSec / kFlowCycle + 0.5);
        float phBlend = abs(2.0 * ph0 - 1.0);
        vec2 advect = clamp(v_FlowVel, vec2(-2.2), vec2(2.2)) * 0.85;

        vec2 localXZ = mod(v_WorldPos.xz, 128.0);
        vec2 uv0 = localXZ - advect * ph0;
        vec2 uv1 = localXZ - advect * ph1 + vec2(17.3, 9.7);

        const float eps = 0.11;
        float h0C = evalFluidHeight(uv0, u_TimeSec);
        float h0X = evalFluidHeight(uv0 + vec2(eps, 0.0), u_TimeSec);
        float h0Z = evalFluidHeight(uv0 + vec2(0.0, eps), u_TimeSec);

        float h1C = evalFluidHeight(uv1, u_TimeSec);
        float h1X = evalFluidHeight(uv1 + vec2(eps, 0.0), u_TimeSec);
        float h1Z = evalFluidHeight(uv1 + vec2(0.0, eps), u_TimeSec);

        // Blend 3D physical crest height with subtle micro-detail so lighting follows the real 3D waves!
        float crestNorm = clamp(v_WaveHeight * 3.2 + 0.5, 0.0, 1.0);
        wavePattern = mix(mix(h0C, h1C, phBlend), crestNorm, 0.45);
        float dHx = mix(h0C - h0X, h1C - h1X, phBlend) / eps;
        float dHz = mix(h0C - h0Z, h1C - h1Z, phBlend) / eps;

        // Subtle micro-ripple normal perturbation (the 3D Gerstner mesh `baseN` carries the primary waves!)
        float distFade = 1.0 - smoothstep(24.0, 100.0, dist);
        float rippleStr = (0.075 + min(speed, 2.5) * 0.018) * (0.25 + 0.75 * distFade);
        n = normalize(baseN + vec3(dHx * rippleStr, 0.0, dHz * rippleStr));
    }

    // Interactive concentric ripple rings & V-wake around the player in water!
    float playerRippleFoam = 0.0;
    if (!isWaterfall) {
        vec2 ripGrad = vec2(0.0);
        if (u_PlayerWaterRing.w > 0.01) {
            vec2 toP = v_WorldPos.xz - u_PlayerWaterRing.xz;
            float pDist = length(toP);
            if (pDist < 3.4) {
                vec2 rDir = (pDist > 0.005) ? (toP / pDist) : vec2(1.0, 0.0);
                float collarEnv = smoothstep(0.12, 0.34, pDist) * exp(-pDist * 1.15) * u_PlayerWaterRing.w;
                float ph = pDist * 9.5 - u_TimeSec * 4.8;
                ripGrad += rDir * (cos(ph) * 0.34 * collarEnv);
                float bodyCollar = exp(-pow((pDist - 0.34) * 5.0, 2.0)) * u_PlayerWaterRing.w;
                float collarCrest = smoothstep(0.32, 0.94, sin(ph)) * collarEnv * 0.38;
                playerRippleFoam = max(playerRippleFoam, bodyCollar * 0.56 + collarCrest);
            }
        }
        int ripCnt = min(u_WaterRippleCount, 12);
        for (int i = 0; i < ripCnt; ++i) {
            vec4 rp = u_WaterRipples[i];
            float age = u_TimeSec - rp.z;
            if (age <= 0.0 || age > 3.8 || rp.w <= 0.01) {
                continue;
            }
            vec2 toR = v_WorldPos.xz - rp.xy;
            float rDist = length(toR);
            float ringR = 0.22 + age * 1.65;
            float dr = rDist - ringR;
            if (abs(dr) > 1.45) {
                continue;
            }
            vec2 rDir = (rDist > 0.005) ? (toR / rDist) : vec2(1.0, 0.0);
            float fade = (1.0 - smoothstep(0.25, 3.8, age)) * exp(-rDist * 0.24) * rp.w;
            float gauss = exp(-dr * dr * 4.2);
            float wave = sin(dr * 9.5);
            float dWave = cos(dr * 9.5) * 0.64;
            ripGrad += rDir * (dWave * gauss * fade);
            float ringCrest = smoothstep(0.28, 0.92, wave) * gauss * fade;
            playerRippleFoam = max(playerRippleFoam, ringCrest * 0.64);
        }
        if (dot(ripGrad, ripGrad) > 1e-6) {
            n = normalize(n + vec3(-ripGrad.x * 0.68, 0.0, -ripGrad.y * 0.68));
        }
    }

    // Detect geothermal Sulfide Acid Pool from its characteristic high yellow-green low-blue water tint
    float acidMask = clamp((v_WaterTint.g - v_WaterTint.b - 0.20) * 3.5, 0.0, 1.0) *
                     clamp((v_WaterTint.r - v_WaterTint.b - 0.12) * 4.0, 0.0, 1.0);

    // Smooth Beer-Lambert depth absorption preserving each biome's true water hue (synced with underwater camera tint!)
    float depthT = clamp(1.0 - exp(-max(v_Depth, 0.0) * mix(0.42, 0.85, acidMask)), 0.0, 1.0);
    vec3 shallowCol = v_WaterTint * mix(1.08, 1.24, acidMask);
    vec3 deepCol    = v_WaterTint * mix(vec3(0.36, 0.44, 0.50), vec3(0.68, 0.78, 0.34), acidMask);
    vec3 bodyCol = mix(shallowCol, deepCol, depthT);

    // Subtle sunlit underwater caustics glimmer in shallow sunlit rivers/beaches + geothermal sulfur glow
    float shallowCausticMask = (1.0 - smoothstep(0.35, 3.2, max(v_Depth, 0.0))) * smoothstep(0.02, 0.28, max(v_Depth, 0.0)) * shadow;
    float cWave = pow(clamp(1.0 - abs(wavePattern * 2.0 - 1.0), 0.0, 1.0), 3.0);
    bodyCol += u_SunColor * (cWave * shallowCausticMask * 0.16);
    // Sunlit translucent turquoise/emerald subsurface glow inside curling breaking beach wave crests!
    if (v_CrestGlow > 0.005 && !isWaterfall) {
        float sunThrough = 0.42 + 0.58 * pow(max(dot(-viewDir, sunDir), 0.0), 2.0);
        bodyCol += vec3(0.05, 0.40, 0.42) * (v_CrestGlow * sunThrough * mix(0.45, 1.0, shadow) * (1.0 - acidMask) * 0.92);
    }
    bodyCol *= mix(0.92, 1.08, wavePattern) * mix(0.54, 1.02, shadow);
    bodyCol += vec3(0.14, 0.18, 0.02) * acidMask * (0.75 + 0.25 * wavePattern);

    // Physical Schlick Fresnel: clear looking down so biome water color reads clearly, sky reflection at grazing angles
    float ndotv = max(dot(n, viewDir), 0.0);
    float fresnel = 0.03 + 0.97 * pow(1.0 - ndotv, 4.4);
    vec3 reflDir = reflect(-viewDir, n);
    vec3 skySample = evalSkyGradient(vec3(reflDir.x, abs(reflDir.y), reflDir.z));
    vec3 skyRefl = mix(skySample * 0.72, skySample * 1.00, wavePattern) * mix(0.75, 1.04, shadow);
    vec3 reflCol = mix(bodyCol * (u_AmbientSky * 1.42 + 0.26), skyRefl, clamp(fresnel * 0.76, 0.0, 0.86));

    // Dual-lobe liquid sun specular (soft sun sheen + crisp sparkling water glints)
    vec3 halfVec = normalize(sunDir + viewDir);
    float ndoth = max(dot(n, halfVec), 0.0);
    float specSharp = pow(ndoth, 180.0) * 1.35;
    float specBroad = pow(ndoth, 28.0) * 0.16;
    reflCol += u_SunColor * (specSharp + specBroad) * shadow;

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
            float ptSpec = pow(max(dot(n, ptHalf), 0.0), 48.0) * (0.45 + 0.55 * wavePattern);
            float ptDiff = max(dot(n, lDir), 0.0) * 0.55 + 0.20;
            reflCol += u_PointLightColor[i].rgb * (bodyCol * ptDiff * 0.65 + vec3(ptSpec * 0.55)) * att;
        }
    }

    // Soft feathered organic foam (rapids + ocean whitecaps + real breaking beach rollers + lacy swash run-up!)
    float rapidFoam = clamp((speed - 2.4) / 4.2, 0.0, 0.80) * smoothstep(0.42, 0.78, wavePattern);
    bool isBeachSwash = (v_Depth < -0.001 && !isWaterfall);
    float swashAlphaMask = 1.0;
    float swashFoam = 0.0;

    if (isBeachSwash) {
        // Organic scalloped edge tongues + crisp lacy bubbly foam webbing washing up & receding on wet beach sand!
        vec2 sPos = mod(v_WorldPos.xz, 128.0);
        vec2 sDir = (length(v_ShoreDir) > 0.05) ? normalize(v_ShoreDir) : vec2(0.0, 1.0);
        vec2 advP = mod(sPos - sDir * mod(u_TimeSec * 0.85, 64.0), 128.0);
        float scallop = (valueNoise(sPos * 0.38) * 0.62 + valueNoise(sPos * 1.10 + 7.3) * 0.38 - 0.5) * 0.14;
        float sd = v_SwashDepth + scallop;
        if (sd < -0.06) {
            discard;
        }
        float laceFine = valueNoise(advP * 2.4) * 0.48 + valueNoise(advP * 5.8 + 13.7) * 0.34 + valueNoise(advP * 11.5 + 3.1) * 0.18;
        // Crisp bubbly white leading surge ridge rushing up the sand
        float frontLip = exp(-pow((sd - 0.030) * 16.0, 2.0)) * smoothstep(-0.020, 0.015, sd) * (0.65 + 0.35 * laceFine);
        // Thin clear glassy water film behind the lip + lacy foam spiderwebs (lets wet sand show through!)
        float sheetWater = smoothstep(0.0, 0.10, sd);
        float lacyWeb = smoothstep(0.56, 0.82, laceFine) * smoothstep(0.0, 0.12, sd) * 0.68;
        // Delicate dissolving foam bubbles left briefly on wet sand as water pulls back
        float recedingLace = smoothstep(-0.06, 0.012, sd) * (1.0 - sheetWater) * smoothstep(0.60, 0.86, laceFine) * 0.62;
        swashFoam = clamp(max(max(frontLip * 1.00, lacyWeb), recedingLace), 0.0, 1.0);
        swashAlphaMask = clamp(max(sheetWater * 0.38, swashFoam * 0.86), 0.0, 0.88);
    } else if (v_ShoreProx > 0.04 && !isWaterfall) {
        // Real ocean surf zone: crisp textured breaking roller lips + delicate lacy trailing foam (no flat milky bands!)
        vec2 sPos = mod(v_WorldPos.xz, 128.0);
        vec2 sDir = (length(v_ShoreDir) > 0.05) ? normalize(v_ShoreDir) : vec2(0.0, 1.0);
        vec2 surfAdv = mod(sPos - sDir * mod(u_TimeSec * 1.25, 64.0), 128.0);
        float surfLace = valueNoise(surfAdv * 1.85) * 0.46 + valueNoise(surfAdv * 4.60 + 9.1) * 0.34 + valueNoise(surfAdv * 9.80 + 2.7) * 0.20;
        float shallowMask = 1.0 - smoothstep(0.45, 3.6, v_Depth);
        // Crisp narrow foaming lip right along the curling breaking crest (sin > 0.65)
        float waveArg = v_ShorePhase + (surfLace - 0.5) * 0.85;
        float rollerLip = smoothstep(0.66, 0.96, sin(waveArg)) * shallowMask * (0.58 + 0.42 * surfLace);
        // Trailing lacy foam veins drifting behind the passing breaker (broken up by high-freq lace!)
        float trailingVeins = smoothstep(0.15, 0.82, sin(waveArg - 0.95)) *
                              smoothstep(0.54, 0.82, surfLace) * (1.0 - smoothstep(0.25, 2.6, v_Depth)) * 0.68;
        // Thin frothy contact line right where shallow water laps onto the sand apron
        float edgeLap = (1.0 - smoothstep(0.04, 0.32, v_Depth)) * smoothstep(0.44, 0.78, surfLace) * 0.74;
        swashFoam = clamp(max(max(rollerLip * 0.95, trailingVeins), edgeLap) * v_ShoreProx, 0.0, 0.96);
    }
    float crestBubbles = valueNoise(mod(v_WorldPos.xz, 128.0) * 3.4) * 0.55 + wavePattern * 0.45;
    float whitecapFoam = v_CrestFoam * smoothstep(0.32, 0.74, crestBubbles);
    float totalFoam = clamp(max(max(v_Foam * smoothstep(0.30, 0.74, wavePattern), rapidFoam), max(whitecapFoam, swashFoam)), 0.0, 1.0);
    totalFoam = clamp(max(totalFoam, playerRippleFoam * (0.68 + 0.32 * wavePattern)), 0.0, 1.0);
    if (isWaterfall) {
        totalFoam = max(totalFoam, smoothstep(0.18, 0.68, wavePattern) * 0.88);
    }
    float softFoam = isBeachSwash ? smoothstep(0.20, 0.72, totalFoam) : smoothstep(0.34, 0.78, totalFoam);
    vec3 baseFoamTint = mix(vec3(0.93, 0.96, 0.98), vec3(0.86, 0.90, 0.36), acidMask);
    vec3 foamCol = baseFoamTint * (u_AmbientSky * 1.12 + u_SunColor * 0.42) * mix(0.70, 1.06, shadow);
    vec3 lit = mix(reflCol, foamCol, softFoam * (isBeachSwash ? 0.90 : 0.86));
    lit = filmicTone(lit * 1.05);

    vec3 rayDir = -viewDir;
    vec3 skyCol = evalSkyGradient(rayDir);
    float hCam = max(u_CameraPos.y - u_ValleyFogParams.y, -18.0);
    float hFrag = max(v_WorldPos.y - u_ValleyFogParams.y, -18.0);
    float dh = hFrag - hCam;
    float hf = u_ValleyFogParams.z;
    float hInt = (abs(dh) > 0.01) ? (exp(-hCam * hf) - exp(-hFrag * hf)) / (dh * hf) : exp(-hCam * hf);
    vec2 mistUv = mod(v_WorldPos.xz * 0.0085 + vec2(u_TimeSec * 0.009, u_TimeSec * 0.005), 256.0);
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
        vec3 snellCol = mix(tirCol, upSky * (0.72 + 0.28 * wavePattern) + u_SunColor * (specSharp * 0.45), snell * depthLight);
        float uwFog = 1.0 - exp(-dist * 0.036);
        vec3 uwFogCol = uwTint * (0.28 + 1.35 * depthLight) + vec3(0.005, 0.014, 0.028);
        o_Color = vec4(mix(snellCol, uwFogCol, clamp(uwFog, 0.0, 0.96)), mix(0.72, 0.42, snell));
        return;
    }

    // Feathered shoreline edge alpha -> crystal-clear seamless blend where water meets sand/riverbanks!
    if (isBeachSwash) {
        o_Color = vec4(finalCol, swashAlphaMask);
        return;
    }
    float shoreFeather = smoothstep(0.02, 0.28, v_Depth);
    float baseAlpha = mix(0.28, 0.86, depthT) * (0.45 + 0.55 * shoreFeather);
    float alpha = clamp(max(baseAlpha, fresnel * 0.82 * (0.55 + 0.45 * shoreFeather)), 0.16, 0.94);
    alpha = mix(alpha, 0.94, softFoam);
    o_Color = vec4(finalCol, alpha);
}
