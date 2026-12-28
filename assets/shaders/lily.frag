#version 460 core

in vec3 v_WorldPos;
in vec2 v_Uv;
in vec3 v_Tint;
in float v_Shade;
in float v_Layer;

layout(binding = 3) uniform sampler2DArray u_LilyArray;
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

float sampleSunShadow(vec3 worldPos, vec3 sunDir) {
    vec3 biasedPos = worldPos + vec3(0.0, 0.16, 0.0) + sunDir * 0.10;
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

vec3 filmicTone(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    ivec2 px = ivec2(floor(v_Uv * 16.0));
    vec2 ps1Uv = (vec2(px) + 0.5) / 16.0;
    vec4 texel = texture(u_LilyArray, vec3(ps1Uv, v_Layer));
    if (texel.a < 0.45) {
        discard;
    }

    vec3 sunDir = normalize(u_SunDir);
    float shadow = sampleSunShadow(v_WorldPos, sunDir);
    vec2 cloudP = v_WorldPos.xz * 0.0055 + vec2(u_TimeSec * 0.012, u_TimeSec * 0.006);
    float cloudC = valueNoise2D(cloudP) * 0.65 + valueNoise2D(cloudP * 2.1 + 11.4) * 0.35;
    float directVis = shadow * mix(1.0, 0.72, smoothstep(0.56, 0.78, cloudC));

    float ndotl = max(sunDir.y, 0.0);
    vec3 ambient = mix(u_AmbientGround, u_AmbientSky, 0.85);
    vec3 sunLight = u_SunColor * (ndotl * directVis * 1.12);
    vec3 lit = filmicTone(texel.rgb * v_Tint * v_Shade * (ambient + sunLight) * 1.06);

    vec3 viewVec = v_WorldPos - u_CameraPos;
    float dist = length(viewVec);
    vec3 rayDir = (dist > 0.001) ? (viewVec / dist) : vec3(0.0, 0.0, 1.0);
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
