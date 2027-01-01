#version 460 core

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec3 v_Color;
in vec2 v_Uv;
in float v_Shade;
in float v_Layer;

layout(binding = 2) uniform sampler2DArray u_FoliageArray;
layout(binding = 4) uniform sampler2DShadow u_ShadowMap;
uniform mat4 u_LightViewProj;
uniform vec3 u_CameraPos;
uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec4 u_ValleyFogParams;
uniform vec3 u_SunDir;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientGround;
uniform vec3 u_AmbientSky;
uniform float u_TimeSec;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform int u_IsFoliage;
uniform vec4 u_PlayerBendPos; // xyz = player torso world pos, w = bush parting radius (m)
uniform vec4 u_SeasonParams;  // x=sakuraBloom, y=autumnColor, z=leafDrop, w=winterFrost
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

const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);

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

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm2(vec2 p) {
    float v = 0.0;
    float amp = 0.55;
    for (int i = 0; i < 3; ++i) {
        v += amp * valueNoise(p);
        p *= 2.03;
        amp *= 0.45;
    }
    return v;
}

float sampleSunShadow(vec3 worldPos, vec3 n, vec3 sunDir) {
    float bias = (u_IsFoliage == 1) ? 0.35 : 0.16;
    vec3 biasedPos = worldPos + n * bias + sunDir * 0.14;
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
    // Soften self-shadow slightly inside tree crowns so leaves stay lush
    float minLeafVis = (u_IsFoliage == 1) ? 0.22 : 0.0;
    return mix(1.0, max(pcf, minLeafVis), edgeFade);
}

float sampleCloudShadow(vec2 xz) {
    vec2 p = xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float c = valueNoise(p) * 0.65 + valueNoise(p * 2.1 + 11.4) * 0.35;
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
    vec3 n = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    vec3 voxPos = floor(v_WorldPos * 8.0 + 0.0005) * 0.125;

    vec3 baseColor = v_Color;
    float leafHighlight = 0.5;

    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);

    if (u_IsFoliage == 0) {
        ivec2 barkPx = ivec2(floor((v_WorldPos.x + v_WorldPos.z) * 10.0), floor(v_WorldPos.y * 10.0));
        float bDither = bayer4(barkPx);
        float grain = fbm2(vec2(voxPos.x * 3.0 + voxPos.z * 3.0, voxPos.y * 2.2));
        float qGrain = clamp(floor(clamp(grain + bDither * 0.26, 0.0, 1.0) * 4.0 + 0.5) / 4.0, 0.0, 1.0);
        vec3 bark = v_Color * mix(0.76, 1.12, qGrain);
        if (v_Color.r > 0.72 && v_Color.g > 0.70) {
            float bandFreq = valueNoise(vec2(voxPos.x * 1.6 + voxPos.z * 1.6, voxPos.y * 7.5));
            float knot = valueNoise(vec2(voxPos.x * 4.5 + voxPos.z * 4.5, voxPos.y * 12.0));
            float darkBand = step(0.68, bandFreq + bDither * 0.14) * step(0.42, knot);
            bark = mix(bark, vec3(0.18, 0.16, 0.15), darkBand * 0.84);
        }
        baseColor = bark * v_Shade;
        // Delicate winter frost/snow accumulation on upward-facing winter branches!
        if (u_SeasonParams.w > 0.02 && n.y > 0.46) {
            float frostN = valueNoise(v_WorldPos.xz * 0.45 + v_WorldPos.y * 0.25);
            float snowCap = smoothstep(0.46, 0.84, n.y) * u_SeasonParams.w * smoothstep(0.25, 0.72, frostN);
            baseColor = mix(baseColor, vec3(0.88, 0.92, 0.96), snowCap * 0.72);
        }
    } else {
        // Camera-proximity & TPS line-of-sight see-through fade when standing inside leaves/bushes!
        float foliageOpacity = smoothstep(0.55, 2.35, dist);
        if (u_PlayerBendPos.w > 0.05) {
            vec3 targetPos = u_PlayerBendPos.xyz + vec3(0.0, 0.35, 0.0);
            vec3 camToPlayer = targetPos - u_CameraPos;
            float camToPlayerDist = length(camToPlayer);
            if (camToPlayerDist > 1.25 && dist < camToPlayerDist + 0.35) {
                vec3 segDir = camToPlayer / camToPlayerDist;
                float proj = dot(viewVec, segDir);
                if (proj > 0.0 && proj < camToPlayerDist + 0.25) {
                    float perpDist = length(viewVec - segDir * proj);
                    float losOpacity = mix(0.16, 1.0, smoothstep(0.35, 1.25, perpDist));
                    foliageOpacity = min(foliageOpacity, losOpacity);
                }
            }
        }
        if (foliageOpacity < 0.99) {
            float ditherThresh = bayer4(ivec2(gl_FragCoord.xy)) + 0.5;
            if (foliageOpacity <= ditherThresh) {
                discard;
            }
        }

        ivec2 leafPx = ivec2(floor(v_Uv * 64.0));
        vec2 ps1Uv = (vec2(leafPx) + 0.5) / 64.0;
        vec4 texel = texture(u_FoliageArray, vec3(ps1Uv, v_Layer));
        // Distance-adaptive alpha cutoff keeps distant forest canopies lush & full without sparse pixel holes
        float alphaCut = mix(0.45, 0.24, smoothstep(140.0, 680.0, dist));
        if (texel.a < alphaCut) {
            discard;
        }
        float bDither = bayer4(leafPx);
        float texShade = dot(texel.rgb, kLuma);
        float qLeaf = clamp(floor(clamp(texShade + bDither * 0.14, 0.0, 1.0) * 6.0 + 0.5) / 6.0, 0.0, 1.0);
        leafHighlight = qLeaf;

        vec3 deepLeaf = v_Color * vec3(0.46, 0.54, 0.60);
        vec3 brightLeaf = v_Color * vec3(1.18, 1.14, 0.92);
        baseColor = mix(deepLeaf, brightLeaf, qLeaf) * v_Shade;
        // Winter snow dusting on top-facing evergreen conifers (Pine, Redwood, Cypress -> v_Layer > 0.5)
        if (u_SeasonParams.w > 0.02 && v_Layer > 0.5 && n.y > 0.30) {
            float fPatch = valueNoise(v_WorldPos.xz * 0.32 + v_WorldPos.y * 0.18);
            float pineSnow = smoothstep(0.30, 0.76, n.y) * u_SeasonParams.w * mix(0.55, 1.0, fPatch);
            baseColor = mix(baseColor, vec3(0.90, 0.93, 0.97), pineSnow * 0.78);
        }
    }

    float rawDot = dot(n, sunDir);
    float ndl = (u_IsFoliage == 1) ? smoothstep(-0.25, 0.88, rawDot) : max(rawDot, 0.0);
    float shadow = sampleSunShadow(v_WorldPos, n, sunDir);
    float cloud = sampleCloudShadow(v_WorldPos.xz);
    float directVis = shadow * cloud;

    float hemi = 0.5 * n.y + 0.5;
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
    vec3 sunLight = u_SunColor * (ndl * directVis * 1.12);
    vec3 pointLight = evalPointLights(v_WorldPos, n, (u_IsFoliage == 1) ? 0.45 : 0.25);
    vec3 lit = baseColor * (ambient + sunLight + pointLight);

    vec3 rayDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 0.0, 1.0);
    if (u_IsFoliage == 1 && dist > 0.001) {
        float backlit = pow(max(dot(rayDir, sunDir), 0.0), 3.0) * directVis;
        lit += baseColor * u_SunColor * backlit * (0.14 + 0.18 * leafHighlight);
    }
    lit = filmicTone(lit * 1.06);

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
    float haze = clamp((dist - u_FogStart * 0.35) / max(u_FogEnd - u_FogStart * 0.35, 1.0), 0.0, 1.0);
    vec3 aerialColor = mix(withMist, skyCol, haze * 0.42);
    float fog = clamp((dist - u_FogStart) / max(u_FogEnd - u_FogStart, 1.0), 0.0, 1.0);
    vec3 finalCol = mix(aerialColor, skyCol, fog * fog);
    o_Color = vec4(finalCol, 1.0);
}
