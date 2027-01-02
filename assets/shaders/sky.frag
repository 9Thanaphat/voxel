#version 460 core

// Full procedural sky shader ported from bevy_sky_gradient (gradient + sun + stars + aurora)
in vec3 v_RayDir;
in vec2 v_ScreenUv;

layout(binding = 5) uniform sampler3D u_Noise3D;
layout(binding = 6) uniform sampler3D u_Voronoi3D;
layout(binding = 7) uniform sampler2D u_AuroraTex;

uniform vec3 u_SkyStops[4];
uniform vec4 u_SkyStopPos;
uniform vec3 u_SunDir;
uniform vec3 u_SunDiskColor;
uniform vec3 u_SunColor;
uniform vec3 u_AmbientSky;
uniform vec3 u_CameraPos;
uniform float u_SunDiskStrength;
uniform float u_SunDiskSharpness;
uniform float u_NightVis;
uniform float u_TimeSec;
uniform vec2 u_CloudDriftXZ;
uniform vec4 u_UnderwaterParams;
uniform vec4 u_WeatherParams;

out vec4 o_Color;

vec3 evalSkyGradient(vec3 viewDir) {
    float t = clamp(viewDir.y * 0.5 + 0.5, 0.0, 1.0);
    if (t <= u_SkyStopPos.x) {
        return u_SkyStops[0];
    }
    if (t <= u_SkyStopPos.y) {
        return mix(u_SkyStops[0], u_SkyStops[1], (t - u_SkyStopPos.x) / max(u_SkyStopPos.y - u_SkyStopPos.x, 1e-5));
    }
    if (t <= u_SkyStopPos.z) {
        return mix(u_SkyStops[1], u_SkyStops[2], (t - u_SkyStopPos.y) / max(u_SkyStopPos.z - u_SkyStopPos.y, 1e-5));
    }
    if (t <= u_SkyStopPos.w) {
        return mix(u_SkyStops[2], u_SkyStops[3], (t - u_SkyStopPos.z) / max(u_SkyStopPos.w - u_SkyStopPos.z, 1e-5));
    }
    return u_SkyStops[3];
}

vec3 evalSun(vec3 viewDir) {
    vec3 sDir = normalize(u_SunDir);
    float d = max(dot(viewDir, sDir), 0.0);
    float disk = pow(d, u_SunDiskSharpness) * u_SunDiskStrength;
    float halo = pow(d, 22.0) * 0.14;
    return u_SunDiskColor * (disk + halo);
}

float evalStars(vec3 viewDir) {
    // Rotating starfield & twinkling parameters from bevy_sky_gradient/assets/sky_presets/default.ron
    const float kRotSpeed = 0.008;
    const float kSampleScale = 9.0;
    const float kStarThreshold = 0.89;
    const float kStarThresholdBlink = 0.012;
    const float kBlinkSpeed = 8.0;
    const float kMaskScale = 1.0;
    const float kMaskThreshold = 0.42;
    const float kBlinkVarScale = 0.03;

    float rot = u_TimeSec * kRotSpeed;
    float c = cos(rot);
    float s = sin(rot);
    mat3 rotMat = mat3(
        vec3( c, -s, 0.0),
        vec3( s,  c, 0.0),
        vec3(0.0, 0.0, 1.0)
    );
    vec3 dir = rotMat * viewDir;

    float starNoise = 1.0 - texture(u_Voronoi3D, dir * kSampleScale).r;
    float mask = texture(u_Noise3D, dir * kMaskScale).r;
    float blinkVar = texture(u_Noise3D, dir * kBlinkVarScale).r;

    starNoise *= (1.0 - smoothstep(kMaskThreshold, 1.0, mask));

    float speedVar = 1.0 + sin(blinkVar * 6.2831853) * 0.5;
    float blink = cos(u_TimeSec * kBlinkSpeed * speedVar + blinkVar * 6.2831853);
    float blinkOffset = blink * kStarThresholdBlink;

    float horizonFade = smoothstep(-0.02, 0.14, viewDir.y);
    return smoothstep(kStarThreshold + blinkOffset, 1.0, starNoise) * horizonFade;
}

float hash21(vec2 p) {
    // Integer-grid safe hash (zero float32 jitter/shimmer at large cloud world coordinates!)
    p = mod(p, 256.0);
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float cloudNoise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

const mat2 kCloudRot = mat2(0.80, -0.60, 0.60, 0.80);

float cloudFbm(vec2 p) {
    float v = 0.0;
    float amp = 0.52;
    for (int i = 0; i < 5; ++i) {
        v += amp * cloudNoise2D(p);
        p = kCloudRot * p * 2.04 + vec2(13.7, 29.3);
        amp *= 0.48;
    }
    return v;
}

float sampleCumulusField(vec2 worldXZ) {
    vec2 p = mod((worldXZ - u_CloudDriftXZ) * 0.00095, 256.0);

    // Gentle organic domain warp so clouds billow into natural non-repeating shapes
    vec2 warp = vec2(
        cloudNoise2D(p * 0.85 + vec2(3.1, 7.4)),
        cloudNoise2D(p * 0.85 + vec2(19.2, 5.8))
    ) * 0.95;

    float baseShape = cloudFbm(p + warp * 0.55);
    // Low-frequency weather macro mask creates wide blue sky clearings between cloud banks
    float macroMask = cloudNoise2D(p * 0.28 + vec2(41.0, 17.0));
    float combined = baseShape * 0.78 + macroMask * 0.22;

    // Crisp fluffy cumulus threshold — lowers smoothly into a dense overcast storm blanket as cloudCover increases!
    float lo = mix(0.52, 0.24, clamp(u_WeatherParams.x, 0.0, 1.0));
    float hi = mix(0.82, 0.62, clamp(u_WeatherParams.x, 0.0, 1.0));
    return smoothstep(lo, hi, combined);
}

vec4 evalClouds(vec3 viewDir, vec3 skyHorizonCol) {
    if (viewDir.y <= 0.015) {
        return vec4(0.0);
    }

    // Curved Earth atmosphere dome intersection -> clouds arc naturally to the horizon with zero stretching!
    const float kEarthR = 64000.0;
    const float kCloudH = 950.0;
    float rPlusH = kEarthR + kCloudH;
    float b = kEarthR * viewDir.y;
    float t = sqrt(b * b + (rPlusH * rPlusH - kEarthR * kEarthR)) - b;
    vec2 worldXZ = u_CameraPos.xz * 0.55 + viewDir.xz * t;

    float density = sampleCumulusField(worldXZ);
    if (density <= 0.002) {
        return vec4(0.0);
    }

    // 3-tap directional sun light-march for rich 3D billowy shading & crisp sunlit cloud rims!
    vec3 sunDir = normalize(u_SunDir);
    vec2 sunStepXZ = sunDir.xz / max(abs(sunDir.y) + 0.35, 0.35);
    float occ1 = sampleCumulusField(worldXZ + sunStepXZ * 55.0);
    float occ2 = sampleCumulusField(worldXZ + sunStepXZ * 135.0);
    float occ3 = sampleCumulusField(worldXZ + sunStepXZ * 250.0);
    float opticalDepth = occ1 * 0.50 + occ2 * 0.32 + occ3 * 0.18;

    // Beer-Lambert + powder-effect approximation for bright puffy cumulus tops & soft shadowed bases
    float transmittance = exp(-opticalDepth * 2.15);
    float powder = 1.0 - exp(-density * 2.4);
    float directLight = clamp(mix(0.28, 1.0, transmittance) * (0.65 + 0.35 * powder), 0.14, 1.0);

    float sunDot = max(dot(viewDir, sunDir), 0.0);
    float dayVis = smoothstep(-0.12, 0.18, sunDir.y);
    float golden = (1.0 - smoothstep(0.04, 0.34, abs(sunDir.y))) * smoothstep(-0.16, 0.06, sunDir.y);

    // Dynamic day / golden hour / starry night cloud palette
    vec3 litDay = mix(vec3(0.99, 0.99, 0.97), vec3(1.0, 0.64, 0.34), golden * 0.88);
    vec3 litNight = vec3(0.13, 0.19, 0.32);
    vec3 cloudLitCol = mix(litNight, litDay, dayVis);

    vec3 shadeDay = mix(u_AmbientSky * 1.05 + vec3(0.18, 0.21, 0.27), vec3(0.42, 0.25, 0.32), golden * 0.78);
    vec3 shadeNight = vec3(0.04, 0.06, 0.13);
    vec3 cloudShadeCol = mix(shadeNight, shadeDay, dayVis);

    vec3 cloudRgb = mix(cloudShadeCol, cloudLitCol, directLight);
    // Moody slate-grey storm cloud darkening + dramatic lightning illumination inside thunderclouds
    float stormDark = clamp(u_WeatherParams.x * 0.55 + u_WeatherParams.y * 0.35, 0.0, 0.85);
    cloudRgb = mix(cloudRgb, cloudRgb * vec3(0.56, 0.60, 0.66), stormDark);
    cloudRgb += vec3(0.75, 0.82, 1.0) * (u_WeatherParams.w * (0.45 + 0.55 * density));
    // Silver-lining forward scatter around the sun
    float silverLining = pow(sunDot, 9.0) * 0.45 * dayVis * (1.0 - opticalDepth * 0.65) * (1.0 - u_WeatherParams.x * 0.85);
    cloudRgb += u_SunDiskColor * silverLining;

    // Softly blend distant horizon clouds into sky gradient
    float horizonFade = smoothstep(0.015, 0.16, viewDir.y);
    cloudRgb = mix(skyHorizonCol, cloudRgb, smoothstep(0.02, 0.22, viewDir.y));
    float finalAlpha = clamp(density * 0.92 * horizonFade, 0.0, 0.92);
    return vec4(cloudRgb, finalAlpha);
}

void main() {
    vec3 viewDir = normalize(v_RayDir);
    vec3 skyBase = evalSkyGradient(viewDir);
    vec3 finalColor = skyBase;

    // Sun visible during day (fades smoothly at night)
    float dayVis = max(1.0 - u_NightVis, 0.04) * smoothstep(-0.14, 0.02, u_SunDir.y);
    finalColor += evalSun(viewDir) * dayVis;

    if (u_NightVis > 0.002) {
        float star = evalStars(viewDir);
        finalColor += vec3(star) * u_NightVis;
        // Aurora disabled for now
    }

    // Blend volumetric-style clouds naturally in front of sun/stars/aurora!
    vec4 clouds = evalClouds(viewDir, skyBase);
    finalColor = mix(finalColor, clouds.rgb, clouds.a);

    // When camera is submerged underwater, replace distant sky with deep underwater gradient!
    float subDepth = u_UnderwaterParams.x;
    if (subDepth > 0.005) {
        float dayFac = clamp(u_SunDir.y * 2.2 + 0.35, 0.08, 1.0);
        float depthLight = mix(0.045, 1.0, exp(-subDepth * 0.015)) * dayFac;
        vec3 uwTint = u_UnderwaterParams.yzw;
        vec3 uwDeep = uwTint * (0.16 + 0.75 * depthLight) + vec3(0.003, 0.010, 0.022);
        vec3 uwUp = uwTint * (0.48 + 1.65 * depthLight) + vec3(0.01, 0.03, 0.05);
        float upGrad = smoothstep(-0.35, 0.85, viewDir.y);
        finalColor = mix(uwDeep, uwUp, upGrad);
    }

    o_Color = vec4(clamp(finalColor, 0.0, 1.0), 1.0);
}
