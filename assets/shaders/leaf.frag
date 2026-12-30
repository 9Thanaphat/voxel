#version 460 core

// Dedicated Alpha-Cutout Fluffy Crossed-X Leaf Shader (Pass 1B, drawn AFTER Early-Z opaque terrain!)
in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_Uv;
in vec3 v_BiomeColor;
in float v_TintMode;
in float v_Ao;

layout(binding = 2) uniform sampler2DArray u_FoliageArray;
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

const vec3 kLuma = vec3(0.2126, 0.7152, 0.0722);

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
    int idx = ((p.y & 3) << 2) | (p.x & 3);
    const float m[16] = float[16](
         0.0,  8.0,  2.0, 10.0,
        12.0,  4.0, 14.0,  6.0,
         3.0, 11.0,  1.0,  9.0,
        15.0,  7.0, 13.0,  5.0
    );
    return (m[idx] + 0.5) / 16.0 - 0.5;
}

float sampleSunShadowFast(vec3 worldPos, vec3 n, vec3 sunDir) {
    vec3 biasedPos = worldPos + n * 0.28 + sunDir * 0.12;
    vec4 ls = u_LightViewProj * vec4(biasedPos, 1.0);
    vec3 proj = ls.xyz / ls.w;
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) {
        return 1.0;
    }
    // Single hardware bilinear PCF tap for fast leaf shading
    float s = texture(u_ShadowMap, vec3(proj.xy, proj.z));
    vec2 edge = abs(proj.xy * 2.0 - 1.0);
    float edgeFade = 1.0 - smoothstep(0.84, 0.99, max(edge.x, edge.y));
    return mix(1.0, max(s, 0.25), edgeFade);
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
    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);

    // Camera-proximity see-through opacity fade when standing inside placed voxel leaf blocks!
    if (dist < 2.35) {
        float leafOpacity = smoothstep(0.50, 2.25, dist);
        float ditherThresh = bayer4(ivec2(gl_FragCoord.xy)) + 0.5;
        if (leafOpacity <= ditherThresh) {
            discard;
        }
    }

    ivec2 leafPx = ivec2(floor(v_Uv * 64.0));
    vec2 ps1Uv = (vec2(leafPx) + 0.5) / 64.0;
    float layer = (v_TintMode > 3.5) ? 1.0 : 0.0;
    vec4 texel = texture(u_FoliageArray, vec3(ps1Uv, layer));
    float alphaCut = mix(0.46, 0.26, smoothstep(100.0, 300.0, dist));
    if (texel.a < alphaCut) {
        discard;
    }

    float dither = bayer4(leafPx);
    float texShade = dot(texel.rgb, kLuma);
    float qLeaf = clamp(floor(clamp(texShade + dither * 0.14, 0.0, 1.0) * 6.0 + 0.5) / 6.0, 0.0, 1.0);
    vec3 deepLeaf = v_BiomeColor * vec3(0.46, 0.54, 0.60);
    vec3 brightLeaf = v_BiomeColor * vec3(1.18, 1.14, 0.92);
    vec3 albedo = mix(deepLeaf, brightLeaf, qLeaf);

    vec3 n = normalize(v_Normal);
    vec3 sunDir = normalize(u_SunDir);
    float ndotl = smoothstep(-0.25, 0.88, dot(n, sunDir));
    float shadow = sampleSunShadowFast(v_WorldPos, n, sunDir);
    vec2 cp = v_WorldPos.xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float cloud = mix(1.0, 0.72, smoothstep(0.56, 0.78, valueNoise2D(cp) * 0.65 + valueNoise2D(cp * 2.1 + 11.4) * 0.35));
    float directVis = shadow * cloud;

    float hemi = n.y * 0.5 + 0.5;
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
    vec3 sunLight = u_SunColor * (ndotl * directVis * 1.12);
    vec3 pointLight = evalPointLights(v_WorldPos, n, 0.42);
    vec3 lit = albedo * ((ambient + sunLight) * v_Ao + pointLight * mix(0.60, 1.0, v_Ao));
    vec3 rayDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 0.0, 1.0);
    if (dist > 0.001) {
        float backlit = pow(max(dot(rayDir, sunDir), 0.0), 3.0) * directVis;
        lit += albedo * u_SunColor * backlit * (0.14 + 0.18 * qLeaf);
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
    o_Color = vec4(mix(withMist, skyCol, fog * fog), 1.0);
}
