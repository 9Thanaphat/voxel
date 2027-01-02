#version 460 core

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec3 v_Color;
in vec3 v_WaterMeta;
in vec4 v_DetailMeta; // x = forestDensity, y = temperature, z = slope01, w = isAcidWater

layout(binding = 1) uniform sampler2D u_LoadedColumns;
layout(binding = 4) uniform sampler2DShadow u_ShadowMap;
uniform mat4 u_LightViewProj;
uniform ivec2 u_LoadedOrigin;
uniform vec3 u_SunDir;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientGround;
uniform vec3 u_AmbientSky;
uniform vec3 u_CameraPos;
uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec4 u_ValleyFogParams;
uniform float u_TimeSec;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform vec4 u_SeasonParams;  // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost
uniform vec4 u_SeasonWeights; // x=springW, y=summerW, z=autumnW, w=winterW

out vec4 o_Color;

vec3 evalSkyGradient(vec3 viewDir) {
    float t = clamp(viewDir.y * 0.5 + 0.5, 0.0, 1.0);
    if (t <= u_SkyStopPos.x) return u_SkyStops[0];
    if (t <= u_SkyStopPos.y) return mix(u_SkyStops[0], u_SkyStops[1], (t - u_SkyStopPos.x) / max(u_SkyStopPos.y - u_SkyStopPos.x, 1e-5));
    if (t <= u_SkyStopPos.z) return mix(u_SkyStops[1], u_SkyStops[2], (t - u_SkyStopPos.y) / max(u_SkyStopPos.z - u_SkyStopPos.y, 1e-5));
    if (t <= u_SkyStopPos.w) return mix(u_SkyStops[2], u_SkyStops[3], (t - u_SkyStopPos.z) / max(u_SkyStopPos.w - u_SkyStopPos.z, 1e-5));
    return u_SkyStops[3];
}

// Precision-safe integer-wrapped hash (razor-clean even at X/Z = 100,000m on connected supercontinents!)
float hash21(vec2 p) {
    p = mod(p, 256.0);
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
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
    int idx = ((p.y & 3) << 2) | (p.x & 3);
    const float m[16] = float[16](
         0.0,  8.0,  2.0, 10.0,
        12.0,  4.0, 14.0,  6.0,
         3.0, 11.0,  1.0,  9.0,
        15.0,  7.0, 13.0,  5.0
    );
    return (m[idx] + 0.5) / 16.0;
}

float sampleSunShadow(vec3 worldPos, vec3 n, vec3 sunDir) {
    vec3 biasedPos = worldPos + n * 0.35 + sunDir * 0.25;
    vec4 ls = u_LightViewProj * vec4(biasedPos, 1.0);
    vec3 proj = ls.xyz / ls.w;
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) {
        return 1.0;
    }
    float s = texture(u_ShadowMap, vec3(proj.xy, proj.z));
    vec2 edge = abs(proj.xy * 2.0 - 1.0);
    float edgeFade = 1.0 - smoothstep(0.80, 0.98, max(edge.x, edge.y));
    return mix(1.0, s, edgeFade);
}

float sampleCloudShadow(vec2 xz) {
    vec2 p = mod(xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006), 256.0);
    float c = valueNoise2D(p) * 0.65 + valueNoise2D(p * 2.1 + 11.4) * 0.35;
    return mix(1.0, 0.70, smoothstep(0.56, 0.78, c));
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    // Seamless exact-column discard where near 1m voxel chunks are already loaded,
    // plus soft 4x4 Bayer edge dither right at the outer 1-chunk fringe for invisible handoff!
    vec2 colF = v_WorldPos.xz / 16.0 - vec2(u_LoadedOrigin);
    ivec2 col = ivec2(floor(colF));
    if (col.x >= 0 && col.x < 64 && col.y >= 0 && col.y < 64) {
        if (texelFetch(u_LoadedColumns, col, 0).r > 0.5) {
            discard;
        }
        // Subtle 2.5m dither feather right next to loaded columns so near-to-LOD seams dissolve smoothly
        vec2 fracC = fract(colF);
        float nearLoaded = 0.0;
        if (fracC.x < 0.18 && col.x > 0 && texelFetch(u_LoadedColumns, col + ivec2(-1, 0), 0).r > 0.5) {
            nearLoaded = max(nearLoaded, 1.0 - fracC.x / 0.18);
        }
        if (fracC.x > 0.82 && col.x < 63 && texelFetch(u_LoadedColumns, col + ivec2(1, 0), 0).r > 0.5) {
            nearLoaded = max(nearLoaded, (fracC.x - 0.82) / 0.18);
        }
        if (fracC.y < 0.18 && col.y > 0 && texelFetch(u_LoadedColumns, col + ivec2(0, -1), 0).r > 0.5) {
            nearLoaded = max(nearLoaded, 1.0 - fracC.y / 0.18);
        }
        if (fracC.y > 0.82 && col.y < 63 && texelFetch(u_LoadedColumns, col + ivec2(0, 1), 0).r > 0.5) {
            nearLoaded = max(nearLoaded, (fracC.y - 0.82) / 0.18);
        }
        if (nearLoaded > 0.01 && bayer4(ivec2(gl_FragCoord.xy)) < nearLoaded * 0.45) {
            discard;
        }
    }

    vec3 viewVec = u_CameraPos - v_WorldPos;
    float dist = length(viewVec);
    vec3 viewDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 1.0, 0.0);
    vec3 n = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);

    vec3 lit;
    if (v_WaterMeta.x > 0.5) {
        // Exact Beer-Lambert + Fresnel + Specular shading synced with water.frag (including Sulfide Acid pools!)
        float shadow = sampleSunShadow(v_WorldPos, n, sunDir) * sampleCloudShadow(v_WorldPos.xz);
        float depth = max(v_WaterMeta.y, 0.0);
        float foam = v_WaterMeta.z;
        float acidMask = v_DetailMeta.w;

        vec2 localXZ = mod(v_WorldPos.xz, 128.0);
        float tWrap = mod(u_TimeSec, 256.0);
        vec2 baseCoord = localXZ - vec2(0.22, 0.11) * tWrap;
        float r0 = valueNoise2D(baseCoord * 0.55);
        float rX = valueNoise2D((baseCoord + vec2(0.32, 0.0)) * 0.55);
        float rZ = valueNoise2D((baseCoord + vec2(0.0, 0.32)) * 0.55);
        float ripple2 = valueNoise2D(baseCoord * 1.25 - vec2(tWrap * 0.24, -tWrap * 0.18));
        float wavePattern = r0 * 0.62 + ripple2 * 0.38;

        // Damp fine wave normal noise gently at multi-kilometer distance to eliminate distant water shimmering
        float distCalm = 1.0 - smoothstep(400.0, 2600.0, dist);
        vec3 wn = n;
        if (abs(n.y) > 0.5) {
            wn = normalize(n + vec3((r0 - rX) * (0.28 * distCalm + 0.06), 0.0, (r0 - rZ) * (0.28 * distCalm + 0.06)));
        }

        float depthT = clamp(1.0 - exp(-depth * mix(0.42, 0.85, acidMask)), 0.0, 1.0);
        vec3 shallowBed = vec3(0.62, 0.58, 0.44) * mix(0.45, 1.06, shadow);
        vec3 shallowWater = v_Color * mix(1.06, 1.22, acidMask);
        vec3 deepWater = v_Color * mix(vec3(0.36, 0.44, 0.52), vec3(0.68, 0.78, 0.34), acidMask);
        vec3 waterBody = mix(shallowWater, deepWater, depthT);
        waterBody *= mix(0.92, 1.08, wavePattern) * mix(0.54, 1.02, shadow);
        waterBody += vec3(0.14, 0.18, 0.02) * acidMask * (0.75 + 0.25 * wavePattern);
        float baseAlpha = mix(0.42, 0.94, depthT);
        vec3 bodyCol = mix(shallowBed, waterBody, baseAlpha);

        float ndotv = max(dot(wn, viewDir), 0.0);
        float fresnel = 0.04 + 0.96 * pow(1.0 - ndotv, 3.8);
        vec3 reflDir = reflect(-viewDir, wn);
        vec3 skySample = evalSkyGradient(vec3(reflDir.x, abs(reflDir.y), reflDir.z));
        vec3 skyRefl = mix(skySample * 0.84, skySample * 1.06, wavePattern) * mix(0.76, 1.04, shadow);
        vec3 reflCol = mix(bodyCol * (u_AmbientSky * 1.38 + 0.26), skyRefl, clamp(fresnel * 0.84, 0.0, 0.90));

        vec3 halfVec = normalize(sunDir + viewDir);
        float ndoth = max(dot(wn, halfVec), 0.0);
        float specSharp = pow(ndoth, 160.0) * 1.25 * (0.35 + 0.65 * distCalm);
        float specBroad = pow(ndoth, 26.0) * 0.18;
        reflCol += u_SunColor * (specSharp + specBroad) * shadow;

        vec3 baseFoamTint = mix(vec3(0.95, 0.96, 0.97), vec3(0.86, 0.90, 0.36), acidMask);
        vec3 horizonSky = evalSkyGradient(vec3(0.0, 0.16, 0.0));
        vec3 foamCol = baseFoamTint * (u_AmbientSky * 0.56 + horizonSky * 0.44 + u_SunColor * 0.56) * mix(0.68, 1.04, shadow);
        float qFoam = smoothstep(0.42, 0.78, foam * (0.48 + 0.52 * wavePattern));
        lit = filmicTone(mix(reflCol, foamCol, qFoam * 0.58) * 1.05);
    } else {
        // High-Craft Sculpted Distant Terrain:
        // - Precision-safe macro landscape patches + rock strata bands on steep mountain cliffs
        // - Forest canopy micro-dapple + true 4-Season Autumn gold & Winter snow blanket sync!
        vec2 pWrap = mod(v_WorldPos.xz, 512.0);
        float macroPatch = valueNoise2D(pWrap * 0.032) * 0.58 + valueNoise2D(pWrap * 0.095 + 17.3) * 0.42;
        float canopyDapple = valueNoise2D(pWrap * 0.24 + 5.7);
        float microGrain = (hash21(floor(v_WorldPos.xz * 0.5 + v_WorldPos.y * 0.25)) - 0.5) * 0.065;

        float forestDens = v_DetailMeta.x;
        float temp01 = v_DetailMeta.y;
        float slopeAmt = max(v_DetailMeta.z, 1.0 - max(n.y, 0.0));

        vec3 baseLodCol = v_Color;

        // 1. Distant Forest Canopy Texture: dappled dark-and-sunlit woodland relief on hills > 600m
        float forestBlend = smoothstep(0.28, 0.72, forestDens) * (1.0 - smoothstep(0.35, 0.65, slopeAmt));
        if (forestBlend > 0.02) {
            float dappleShade = mix(0.80, 1.12, canopyDapple);
            baseLodCol *= mix(1.0, dappleShade, forestBlend * 0.65);
        }

        // 2. Slope-Aware Mountain Cliff Strata & Alpine Snow Crests
        float cliffMask = smoothstep(0.26, 0.58, slopeAmt);
        if (cliffMask > 0.02) {
            float strata = sin(v_WorldPos.y * 0.26 + macroPatch * 4.5) * 0.5 + 0.5;
            vec3 rockTint = mix(vec3(0.30, 0.32, 0.35), vec3(0.46, 0.46, 0.48), strata);
            // Preserve warm terracotta rock on Badlands cliffs
            float redRock = smoothstep(0.08, 0.22, baseLodCol.r - baseLodCol.b);
            rockTint = mix(rockTint, baseLodCol * mix(0.76, 1.08, strata), redRock * 0.75);
            baseLodCol = mix(baseLodCol, rockTint, cliffMask * 0.68);
        }

        // 3. Synchronized 4-Season Palette (Autumn golden-amber hills + Winter snow blanket)
        float greenMask = smoothstep(0.01, 0.07, baseLodCol.g - max(baseLodCol.r, baseLodCol.b));
        if (greenMask > 0.01) {
            // Autumn warm golden/amber foliage shift
            vec3 autLod = vec3(baseLodCol.r * 1.35 + 0.09, baseLodCol.g * 0.90 + 0.02, baseLodCol.b * 0.54);
            baseLodCol = mix(baseLodCol, autLod, greenMask * u_SeasonParams.y * (0.45 + 0.35 * forestDens));
        }
        // Winter snow dusting on flat/gently sloped temperate & cold terrain (never hot desert!)
        if (u_SeasonParams.w > 0.04 && temp01 < 0.68 && v_WorldPos.y > 1.5) {
            float snowFlat = 1.0 - smoothstep(0.32, 0.62, slopeAmt);
            float snowCover = smoothstep(0.18, 0.78, u_SeasonParams.w * 1.15 - (1.0 - macroPatch) * 0.40) * snowFlat;
            baseLodCol = mix(baseLodCol, vec3(0.86, 0.90, 0.95), snowCover * 0.84);
        }

        vec3 albedo = baseLodCol * (mix(0.90, 1.10, macroPatch) + microGrain);

        // Subtle macro normal perturbation for rocky distant ridges
        float epsN = 0.06;
        float hC = macroPatch;
        float hX = valueNoise2D((pWrap + vec2(3.0, 0.0)) * 0.095 + 17.3);
        float hZ = valueNoise2D((pWrap + vec2(0.0, 3.0)) * 0.095 + 17.3);
        vec3 nLit = normalize(n + vec3((hC - hX) * (0.20 + cliffMask * 0.35), 0.0, (hC - hZ) * (0.20 + cliffMask * 0.35)) * epsN * 4.0);

        float ndotl = max(dot(nLit, sunDir), 0.0);
        float shadow = (ndotl > 0.01) ? sampleSunShadow(v_WorldPos, nLit, sunDir) : 0.0;
        float cloud = sampleCloudShadow(v_WorldPos.xz);

        float hemi = nLit.y * 0.5 + 0.5;
        vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
        vec3 sunLight = u_SunColor * (ndotl * shadow * cloud * 1.12);
        vec3 fillBounce = u_AmbientGround * max(dot(nLit, -sunDir), 0.0) * 0.42;
        lit = filmicTone(albedo * (ambient + sunLight + fillBounce) * 1.06);
    }

    // Layered Atmospheric Perspective + Height-Aware Valley Mist + Horizon Aerial Fade
    vec3 rayDir = -viewDir;
    vec3 skyCol = evalSkyGradient(rayDir);
    float hCam = max(u_CameraPos.y - u_ValleyFogParams.y, -18.0);
    float hFrag = max(v_WorldPos.y - u_ValleyFogParams.y, -18.0);
    float dh = hFrag - hCam;
    float hf = u_ValleyFogParams.z;
    float hInt = (abs(dh) > 0.01) ? (exp(-hCam * hf) - exp(-hFrag * hf)) / (dh * hf) : exp(-hCam * hf);
    vec2 mistUv = mod(v_WorldPos.xz * 0.0085 + vec2(u_TimeSec * 0.009, u_TimeSec * 0.005), 256.0);
    float mistPatch = valueNoise2D(mistUv) * 0.65 + valueNoise2D(mistUv * 2.15 + 7.3) * 0.35;
    float valleyFog = clamp(1.0 - exp(-dist * u_ValleyFogParams.x * hInt * mix(0.45, 1.45, smoothstep(0.28, 0.78, mistPatch))), 0.0, 0.84);
    float sunScatter = pow(max(dot(rayDir, sunDir), 0.0), 5.0) * u_ValleyFogParams.w;
    vec3 mistCol = mix(skyCol, u_SunColor * 0.85 + skyCol * 0.35, clamp(sunScatter, 0.0, 0.72));

    vec3 withMist = mix(lit, mistCol, valleyFog);

    // Subtle Rayleigh blue aerial perspective so multi-kilometer mountain ranges stack in crisp depth layers!
    float aerialT = clamp((dist - u_FogStart * 0.28) / max(u_FogEnd - u_FogStart * 0.28, 1.0), 0.0, 1.0);
    vec3 aerialTint = mix(skyCol, skyCol * vec3(0.92, 0.96, 1.04), 0.35);
    vec3 aerialColor = mix(withMist, aerialTint, smoothstep(0.0, 1.0, aerialT) * 0.50);

    float fog = clamp((dist - u_FogStart) / max(u_FogEnd - u_FogStart, 1.0), 0.0, 1.0);
    vec3 finalCol = mix(aerialColor, skyCol, fog * fog);
    o_Color = vec4(finalCol, 1.0);
}
