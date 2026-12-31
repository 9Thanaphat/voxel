#version 460 core

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec3 v_Color;
in vec3 v_WaterMeta;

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
    vec2 p = xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float c = valueNoise2D(p) * 0.65 + valueNoise2D(p * 2.1 + 11.4) * 0.35;
    return mix(1.0, 0.70, smoothstep(0.56, 0.78, c));
}

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    ivec2 col = ivec2(floor(v_WorldPos.xz / 16.0)) - u_LoadedOrigin;
    if (col.x >= 0 && col.x < 64 && col.y >= 0 && col.y < 64) {
        if (texelFetch(u_LoadedColumns, col, 0).r > 0.5) {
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
        // Exact same realistic Fresnel + wave ripple + specular shading as water.frag
        // so Near Water -> Distant LOD Water transition is 100% invisible!
        float shadow = sampleSunShadow(v_WorldPos, n, sunDir) * sampleCloudShadow(v_WorldPos.xz);
        float depthT = clamp(v_WaterMeta.y / 6.5, 0.0, 1.0);
        float foam = v_WaterMeta.z;

        vec2 baseCoord = v_WorldPos.xz - vec2(0.24, 0.12) * u_TimeSec;
        float r0 = valueNoise2D(baseCoord * 0.95);
        float rX = valueNoise2D((baseCoord + vec2(0.22, 0.0)) * 0.95);
        float rZ = valueNoise2D((baseCoord + vec2(0.0, 0.22)) * 0.95);
        float ripple2 = valueNoise2D(baseCoord * 1.85 - vec2(u_TimeSec * 0.30, -u_TimeSec * 0.24));
        float wavePattern = r0 * 0.62 + ripple2 * 0.38;

        vec3 wn = n;
        if (abs(n.y) > 0.5) {
            wn = normalize(n + vec3((r0 - rX) * 0.44, 0.0, (r0 - rZ) * 0.44));
        }

        // Match near translucent water over sandy seabed & preserve special water colors (e.g. Sulfide Acid Pools)!
        vec3 shallowBed = vec3(0.58, 0.54, 0.42) * mix(0.42, 1.08, shadow);
        vec3 shallowWater = mix(vec3(0.16, 0.21, 0.18), v_Color, 0.78);
        vec3 deepWater = v_Color * vec3(0.42, 0.50, 0.58);
        vec3 waterBody = mix(shallowWater, deepWater, smoothstep(0.0, 1.0, depthT));
        waterBody *= mix(0.88, 1.12, wavePattern) * mix(0.50, 1.02, shadow);
        float baseAlpha = mix(0.38, 0.86, smoothstep(0.0, 1.0, depthT));
        vec3 bodyCol = mix(shallowBed, waterBody, baseAlpha);

        float ndotv = max(dot(wn, viewDir), 0.0);
        float fresnel = 0.04 + 0.96 * pow(1.0 - ndotv, 4.2);
        vec3 reflDir = reflect(-viewDir, wn);
        vec3 skySample = evalSkyGradient(vec3(reflDir.x, abs(reflDir.y), reflDir.z));
        vec3 skyRefl = mix(skySample * 0.66, skySample * 0.96, wavePattern) * mix(0.72, 1.05, shadow);
        vec3 reflCol = mix(bodyCol * (u_AmbientSky * 1.45 + 0.25), skyRefl, clamp(fresnel * 0.88, 0.0, 0.92));

        vec3 halfVec = normalize(sunDir + viewDir);
        float spec = pow(max(dot(wn, halfVec), 0.0), 96.0) * smoothstep(0.35, 0.80, wavePattern) * shadow;
        reflCol += u_SunColor * spec * 1.15;

        vec3 foamCol = vec3(0.86, 0.88, 0.89) * (u_AmbientSky * 1.1 + u_SunColor * 0.35) * mix(0.65, 1.05, shadow);
        float qFoam = smoothstep(0.38, 0.72, foam * wavePattern);
        lit = filmicTone(mix(reflCol, foamCol, qFoam * 0.82) * 1.05);
    } else {
        vec2 macroCoord = floor(v_WorldPos.xz * 0.5) * 0.5;
        float macroPatch = valueNoise2D(macroCoord * 0.09) * 0.65 + valueNoise2D(macroCoord * 0.28 + 17.3) * 0.35;
        float microGrain = (hash21(floor(v_WorldPos.xz + v_WorldPos.y * 0.5)) - 0.5) * 0.09;
        vec3 albedo = v_Color * (mix(0.88, 1.12, macroPatch) + microGrain);

        float ndotl = max(dot(n, sunDir), 0.0);
        float shadow = (ndotl > 0.01) ? sampleSunShadow(v_WorldPos, n, sunDir) : 0.0;
        float cloud = sampleCloudShadow(v_WorldPos.xz);

        float hemi = n.y * 0.5 + 0.5;
        vec3 ambient = mix(u_AmbientGround, u_AmbientSky, hemi);
        vec3 sunLight = u_SunColor * (ndotl * shadow * cloud * 1.12);
        vec3 fillBounce = u_AmbientGround * max(dot(n, -sunDir), 0.0) * 0.42;
        lit = filmicTone(albedo * (ambient + sunLight + fillBounce) * 1.06);
    }

    vec3 rayDir = -viewDir;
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
    float haze = clamp((dist - u_FogStart * 0.35) / max(u_FogEnd - u_FogStart * 0.35, 1.0), 0.0, 1.0);
    vec3 aerialColor = mix(withMist, skyCol, haze * 0.42);
    float fog = clamp((dist - u_FogStart) / max(u_FogEnd - u_FogStart, 1.0), 0.0, 1.0);
    vec3 finalCol = mix(aerialColor, skyCol, fog * fog);
    o_Color = vec4(finalCol, 1.0);
}
