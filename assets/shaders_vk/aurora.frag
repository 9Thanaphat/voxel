#version 460
#extension GL_GOOGLE_include_directive : require
#include "common_ubo.glsl"

// Procedural volumetric-style Aurora shader ported from bevy_sky_gradient/assets/shaders/aurora.wgsl
// Rendered into a 25% resolution offscreen FBO only during night for maximum performance!
layout(location = 0) in vec3 v_RayDir;
layout(location = 1) in vec2 v_ScreenUv;

layout(set = 1, binding = 5) uniform sampler3D u_Noise3D;

layout(location = 0) out vec4 o_Color;

float makeStripe(float x, float halfSizeNorm) {
    float baseVal = fract(x);
    float left = smoothstep(0.5 - halfSizeNorm, 0.5, baseVal);
    float right = smoothstep(0.5 + halfSizeNorm, 0.5, baseVal);
    return left * right;
}

void main() {
    vec3 viewDir = normalize(v_RayDir);
    if (viewDir.y < 0.01) {
        o_Color = vec4(0.0);
        return;
    }

    // Default aurora preset parameters from bevy_sky_gradient/assets/sky_presets/default.ron
    const vec3 kBottomColor = vec3(0.0, 1.0, 0.2);
    const vec3 kTopColor = vec3(0.0, 1.0, 0.8);
    const float kAlpha = 0.72;
    const float kDensity = 0.05;
    const float kSharpness = 1.56;
    const int kSamples = 40;
    const float kStartHeight = 3.1;
    const float kEndHeight = 4.8;
    const float kFlowScale = 0.002;
    const float kFlowStrength = 4.3;
    const float kFlowSpeed = 0.005;
    const float kFlowXSpeed = -0.6;
    const float kWiggleScale = 0.03;
    const float kWiggleStrength = 1.05;
    const float kWiggleSpeed = 0.1;
    const vec3 kSparklePrimary = vec3(0.0, 2.3, 0.0);
    const vec3 kSparkleSecondary = vec3(6.3, 0.2, 4.0);
    const float kSparkleScale = 0.004;
    const float kSparkleSpeed = 0.02;
    const float kSparkleThreshold = 0.3;
    const float kSparkleMaxHeight = 0.3;
    const float kOpacityPerSample = 0.22;

    vec3 accumulatedColor = vec3(0.0);
    float accumulatedAlpha = 0.0;

    float flowTime = u_TimeSec * kFlowSpeed;
    float wiggleTime = u_TimeSec * kWiggleSpeed;

    for (int i = 0; i < kSamples; ++i) {
        float heightFactor = float(i) / float(kSamples - 1);
        float height = mix(kStartHeight, kEndHeight, heightFactor);
        float t = height / viewDir.y;
        vec2 worldPos = (viewDir * t).xz;

        // Global band warping
        vec2 swp = worldPos * kFlowScale;
        vec2 flow = vec2(
            texture(u_Noise3D, vec3(swp.x, swp.y, flowTime)).r,
            texture(u_Noise3D, vec3(swp.x, swp.y, 0.5 + flowTime)).r
        );
        vec2 flowDir = normalize(flow + vec2(1e-4));

        // Desynchronized curtain wiggle
        vec2 wwo = worldPos * kWiggleScale;
        float timeOffset = wwo.x + wwo.y;
        vec2 wiggleNoise = vec2(
            texture(u_Noise3D, vec3(wwo.x, wwo.y, wiggleTime + timeOffset)).r,
            texture(u_Noise3D, vec3(wwo.x, wwo.y, 0.5 + wiggleTime + timeOffset)).r
        );
        vec2 wiggle = wiggleNoise * kWiggleStrength;

        vec2 warpedPos = worldPos + flowDir * kFlowStrength + wiggle + vec2(kFlowXSpeed * u_TimeSec);

        // Two overlapping ribbon bands
        float largeBands = makeStripe(warpedPos.x * kDensity, 0.2);
        float smallerBands = makeStripe(warpedPos.x * kDensity * 1.7, 0.1);
        float baseBands = pow(max(largeBands, smallerBands), kSharpness);

        // Vertical curtain falloff (bright bottom edge, soft top fade)
        float verticalIntensity = smoothstep(0.0, 0.15, heightFactor) *
                                  smoothstep(1.0, 0.5, heightFactor);

        // Shimmering undersparkle along lower curtain rim
        float undersparkleIntensity = 1.0 - smoothstep(0.0, kSparkleMaxHeight, heightFactor);
        vec2 sn = warpedPos * kSparkleScale;
        float k = u_TimeSec * kSparkleSpeed;
        float sparkleNoise = smoothstep(
            kSparkleThreshold,
            1.0,
            1.0 - texture(u_Noise3D, vec3(sn.x + k, sn.y + k, k * 0.3)).r);
        float sparkleColorNoise = texture(u_Noise3D, vec3(sn.x * 0.3 + 10.0, sn.y * 0.3 + 10.0, 0.0)).r;
        vec3 sparkleColor = mix(kSparklePrimary, kSparkleSecondary, smoothstep(0.4, 1.0, sparkleColorNoise));
        float sparkleVis = smoothstep(0.5, 1.0, baseBands);
        vec3 sparkle = sparkleVis * undersparkleIntensity * sparkleColor * sparkleNoise;

        float curtain = baseBands * verticalIntensity;
        float sampleAlpha = curtain * kOpacityPerSample;
        float sampleWeight = sampleAlpha * (1.0 - accumulatedAlpha);

        vec3 selectedColor = mix(kBottomColor, kTopColor, heightFactor);
        accumulatedColor += selectedColor * curtain * sampleWeight + sparkle * verticalIntensity * sampleWeight;
        accumulatedAlpha += sampleWeight;

        if (accumulatedAlpha > 0.95) {
            break;
        }
    }

    float upFactor = smoothstep(0.05, 0.65, viewDir.y);
    float finalAlpha = accumulatedAlpha * upFactor * kAlpha;
    o_Color = vec4(accumulatedColor * upFactor * kAlpha, finalAlpha);
}
